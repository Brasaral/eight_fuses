#include "render/game_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <array>

#include <nlohmann/json.hpp>

namespace md {

ArenaLayout ArenaLayout::centered(const Arena& a) {
    const int bw = (a.w + 2) * kTile;
    const int bh = (a.h + 2) * kTile;
    return {(kScreenW - bw) / 2 + kTile, kTopBarH + (kScreenH - kTopBarH - bh) / 2 + kTile};
}

void ArenaLayout::clamp_camera(const Arena& a, float& cam_x, float& cam_y) {
    auto clamp = [](float v, int cells, int view) {
        const float lo = static_cast<float>(view / 2 - kTile);                // left border at the view's edge
        const float hi = static_cast<float>((cells + 1) * kTile - view / 2);  // right border at the other
        return lo > hi ? (lo + hi) / 2 : std::clamp(v, lo, hi);
    };
    cam_x = clamp(cam_x, a.w, kViewW);
    cam_y = clamp(cam_y, a.h, kViewH);
}

ArenaLayout ArenaLayout::following(const Arena& a, float cam_x, float cam_y) {
    ArenaLayout l = centered(a);
    clamp_camera(a, cam_x, cam_y);
    if (scrolls_x(a.w)) l.x = kViewX + kViewW / 2 - static_cast<int>(cam_x + 0.5f);
    if (scrolls_y(a.h)) l.y = kViewY + kViewH / 2 - static_cast<int>(cam_y + 0.5f);
    return l;
}

void GameRenderer::draw(const GameState& s, const Rules& r, int world, const ArenaLayout& lay, int cheer_slot,
                        std::uint8_t item_view, bool own_bomb_colors) {
    draw_border(world, s.arena, lay);
    draw_cells(s, r, world, lay, item_view);
    draw_bombs(s, world, lay, own_bomb_colors);
    draw_monsters(s, world, lay);
    draw_snakes(s, world, lay);
    draw_players(s, r, lay, cheer_slot);
    draw_shields(s, world, lay);
}

// Devils' force fields, over walls and players alike.
void GameRenderer::draw_shields(const GameState& s, int world, const ArenaLayout& lay) {
    for (const Monster& m : s.monsters) {
        if (m.state != MonsterState::Alive || !devil_shielded(m.kind, m.shield)) continue;
        const SpriteGrid g = map_.tile(boss_sprite_world(Devil, world), "devil_shield");
        const float x = static_cast<float>(lay.x + m.x / kSubPerPx - g.w / 2);
        const float y = static_cast<float>(lay.y + m.y / kSubPerPx - g.h / 2);
        tex_.draw(g, static_cast<int>(s.tick / 3 % 2), x, y);
    }
}

void GameRenderer::draw_border(int world, const Arena& a, const ArenaLayout& lay) {
    const SpriteGrid border = map_.tile(world, "border");
    auto piece = [&](const std::string& name, int cx, int cy) {
        tex_.draw(border, border.index_of(name), static_cast<float>(lay.x + cx * kTile),
                  static_cast<float>(lay.y + cy * kTile));
    };
    // Corners, then edges cycling through their variants in order.
    piece("corner_tl", -1, -1);
    piece("corner_tr", a.w, -1);
    piece("corner_bl", -1, a.h);
    piece("corner_br", a.w, a.h);
    const int nt = map_.edge_variants(world, "top"), nb = map_.edge_variants(world, "bottom");
    const int nl = map_.edge_variants(world, "left"), nr = map_.edge_variants(world, "right");
    for (int x = 0; x < a.w; ++x) {
        piece("top_" + std::to_string(x % nt + 1), x, -1);
        piece("bottom_" + std::to_string(x % nb + 1), x, a.h);
    }
    for (int y = 0; y < a.h; ++y) {
        piece("left_" + std::to_string(y % nl + 1), -1, y);
        piece("right_" + std::to_string(y % nr + 1), a.w, y);
    }
}

namespace {

// Flame tiles are 4-frame groups, frame 0 the biggest. Grow, hold, shrink.
int flame_frame(int left, int total) {
    static constexpr int seq[8] = {2, 1, 0, 0, 0, 1, 2, 3};
    const int age = std::clamp(total - left, 0, total - 1);
    return seq[age * 8 / std::max(total, 1)];
}

const char* flame_group(std::uint8_t shape) {
    const bool v = shape & (flame::Up | flame::Down);
    const bool h = shape & (flame::Left | flame::Right);
    if ((shape & flame::Origin) || (v && h)) return "flame_center";
    if (h) {
        if ((shape & flame::Left) && (shape & flame::Right)) return "flame_mid_h";
        return (shape & flame::Left) ? "flame_end_right" : "flame_end_left";
    }
    if ((shape & flame::Up) && (shape & flame::Down)) return "flame_mid_v";
    return (shape & flame::Up) ? "flame_end_down" : "flame_end_up";
}

const char* item_icon(Item i) {
    switch (i) {
        case Item::Fire: return "fire";
        case Item::Bomb: return "bomb";
        case Item::Speed: return "speed";
        case Item::Kick: return "remote";
        case Item::Invuln: return "heart";
        case Item::Curse: return "skull";
        case Item::Life:
        case Item::Revive: return "extra_life";  // revive: with a cross, see draw_cells
        case Item::FlamePass: return "bonus_09";
        default: return nullptr;
    }
}

}  // namespace

namespace {
// A boss with more hit points for a bigger team changes colour as often as
// with one player: hits taken, counted as the one-player equivalent.
int colour_hits(const Monster& m, int hits) {
    return hits * kMonsterKinds[m.kind].hp / std::max(m.max_hp, 1);
}
}  // namespace

// Marker colour per slot for personal power-ups, matching the bombers.
constexpr SDL_Color kSlotColors[kMaxPlayers] = {{255, 255, 255, 255}, {40, 40, 40, 255},  {230, 50, 40, 255},
                                                {60, 110, 255, 255},  {60, 200, 70, 255}, {250, 220, 40, 255},
                                                {190, 80, 230, 255},  {40, 220, 220, 255}};

void GameRenderer::draw_cells(const GameState& s, const Rules& r, int world, const ArenaLayout& lay,
                              std::uint8_t item_view) {
    const SpriteGrid floor = map_.tile(world, "floor");
    const SpriteGrid brick = map_.tile(world, "brick");
    const SpriteGrid hard = map_.tile(world, "hard_block");
    const SpriteGrid breaking = map_.tile(world, "brick_destroy");
    const SpriteGrid& icons = map_.grid("01", "powerups");
    const int floor_plain = floor.index_of("floor");
    const int floor_shadow = floor.index_of("floor_shadow");
    const bool all_dead = monsters_left(s) == 0;

    for (int y = 0; y < s.arena.h; ++y) {
        for (int x = 0; x < s.arena.w; ++x) {
            const float px = static_cast<float>(lay.x + x * kTile);
            const float py = static_cast<float>(lay.y + y * kTile);
            const CellState& c = s.cell(x, y);
            switch (s.arena.at(x, y)) {
                case Cell::Hard: tex_.draw(hard, 0, px, py); continue;
                case Cell::Brick:
                    if (c.breaking) {
                        const int t = std::max(r.brick_break_ticks, 1);
                        const int f = std::clamp((t - c.breaking) * breaking.count / t, 0, breaking.count - 1);
                        tex_.draw(breaking, f, px, py);
                    } else {
                        // as in the original, once the last monster is dead a brick
                        // still hiding a co-op power-up blinks: it alternates with the
                        // first frame of the brick breaking
                        const bool lit = c.hidden != Item::None && all_dead && (s.tick / 15) % 2;
                        tex_.draw(lit ? breaking : brick, 0, px, py);
                    }
                    continue;
                case Cell::Floor: break;
            }
            if (c.flame) {
                const SpriteGrid g = map_.tile(world, flame_group(c.flame_shape));
                tex_.draw(g, flame_frame(c.flame, r.flame_ticks), px, py);
                continue;
            }
            const bool shaded = y == 0 || s.arena.at(x, y - 1) != Cell::Floor;
            tex_.draw(floor, shaded ? floor_shadow : floor_plain, px, py);
            const bool personal = c.owner != kAnyone;
            const char* icon = item_icon(c.item);
            if (icon && (!personal || (item_view >> c.owner) & 1)) {
                tex_.draw(icons, icons.index_of(icon), px, py);
                if (c.item == Item::Revive) {  // our own mark: a green cross in the corner
                    SDL_Renderer* ren = tex_.renderer();
                    const SDL_FRect back{px + 8, py + 8, 8, 8}, bars[] = {{px + 11, py + 9, 2, 6}, {px + 9, py + 11, 6, 2}};
                    SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
                    SDL_RenderFillRect(ren, &back);
                    SDL_SetRenderDrawColor(ren, 20, 160, 50, 255);
                    SDL_RenderFillRects(ren, bars, 2);
                }
                if (personal && item_view != (1u << c.owner)) {
                    // several players on this screen: a corner in the owner's colour
                    SDL_Renderer* ren = tex_.renderer();
                    const SDL_Color k = kSlotColors[c.owner % kMaxPlayers];
                    const SDL_FRect outer{px, py, 6, 6}, inner{px + 1, py + 1, 4, 4};
                    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
                    SDL_RenderFillRect(ren, &outer);
                    SDL_SetRenderDrawColor(ren, k.r, k.g, k.b, 255);
                    SDL_RenderFillRect(ren, &inner);
                }
            }
            // the exit is dark blue, and shimmers between two blues once every
            // monster is gone (palettes registered at start-up)
            if (s.exit_shown && s.exit == CellPos{x, y})
                tex_.draw(icons, icons.index_of("exit"), px, py,
                          monsters_left(s) == 0 && (s.tick / 8) % 2 ? "exit_1" : "exit_0");
        }
    }
}

void GameRenderer::draw_bombs(const GameState& s, int world, const ArenaLayout& lay, bool own_colors) {
    const SpriteGrid bomb = map_.tile(world, "bomb");
    static constexpr int pulse[4] = {0, 1, 2, 1};
    for (const Bomb& b : s.bombs) {
        if (!b.active) continue;
        const int f = pulse[(b.fuse / 10) % 4];
        tex_.draw(bomb, f, static_cast<float>(lay.x + b.x / kSubPerPx - kTile / 2),
                  static_cast<float>(lay.y + b.y / kSubPerPx - kTile / 2),
                  own_colors ? bomb_palette_key(bomb.sheet, b.owner) : std::string{});
    }
}

int GameRenderer::bomber_frame(const Player& p, const Rules& r) {
    if (p.state == PlayerState::Dying) {
        const int t = std::max(r.die_ticks, 1);
        return 15 + std::clamp((t - p.die_timer) * 5 / t, 0, 4);
    }
    int base = 0;
    switch (p.facing) {
        case Dir::Right: base = 3; break;
        case Dir::Left: base = 6; break;
        case Dir::Up: base = 9; break;
        default: base = 0;
    }
    if (!p.moving) return base;
    static constexpr int cycle[4] = {0, 1, 0, 2};
    return base + cycle[(p.walk / (4 * kSubPerPx)) % 4];
}

namespace {
// Shield blink: a calm flicker while it lasts, then faster and faster in the
// last kShieldWarnTicks so everyone can see it is about to run out.
constexpr int kShieldWarnTicks = 3 * kTicksPerSecond;
bool shield_hidden(int left, std::uint32_t tick) {
    if (left > kShieldWarnTicks) return tick % 16 < 3;               // brief dip every 16 ticks
    if (left > kTicksPerSecond) return (tick / 4) % 2;                // 3..1 s: fast blink
    return (tick / 2) % 2;                                            // last second: frantic
}
}  // namespace

void GameRenderer::draw_monsters(const GameState& s, int world, const ArenaLayout& lay) {
    for (const Monster& m : s.monsters) {
        if (m.state == MonsterState::Absent) continue;
        if (m.state == MonsterState::Alive && m.hurt > 0 && (s.tick / 3) % 2) continue;  // hit: blink
        const std::string name = std::string("monster_") + kMonsterKinds[m.kind].name;
        int frame = 0;
        const SpriteGrid* g = nullptr;
        SpriteGrid world_grid;  // boss-stage kinds live on the world's sheet
        const int step = m.walk / (6 * kSubPerPx);
        if (monster_on_world_sheet(m.kind)) {
            const int sw = boss_sprite_world(m.kind, world);
            const std::string base = kMonsterKinds[m.kind].name;
            if (m.state == MonsterState::Dying) {
                world_grid = map_.tile(sw, base + "_die");
                frame = std::clamp((kMonsterDieTicks - m.timer) * world_grid.count / kMonsterDieTicks, 0,
                                   world_grid.count - 1);
            } else if (m.born > 0) {
                world_grid = map_.tile(sw, base + "_birth");
                frame = std::clamp((kFluffyBirthTicks - m.born) * world_grid.count / kFluffyBirthTicks, 0,
                                   world_grid.count - 1);
            } else if (m.kind == Rabbit) {
                static const char* const kColour[3] = {"_blue", "_yellow", "_red"};
                const int c = std::clamp((m.max_hp - m.hp) * 3 / std::max(m.max_hp, 1), 0, 2);
                world_grid = map_.tile(sw, base + kColour[c]);
                frame = step % world_grid.count;
            } else if (m.kind == Devil) {
                // blue, yellow, red; while hit, the open-mouth frame of the colour it had
                static const char* const kColour[3] = {"_blue", "_yellow", "_red"};
                const int hits = colour_hits(m, m.max_hp - m.hp);
                if (m.hurt > 0 && m.hp < m.max_hp) {
                    world_grid = map_.tile(sw, base + kColour[std::clamp(colour_hits(m, m.max_hp - m.hp - 1), 0, 1)] + "_hit");
                    frame = 0;
                } else {
                    world_grid = map_.tile(sw, base + kColour[std::clamp(hits, 0, 2)]);
                    static constexpr int cycle[4] = {0, 1, 2, 1};
                    frame = cycle[step % 4];
                }
            } else if (m.kind == Cyclops || m.kind == Giant) {
                // colour by hits taken; the giant's last two hits are both red
                static const char* const kSmall[2] = {"_purple", "_red"};
                static const char* const kLarge[4] = {"_blue", "_green", "_yellow", "_red"};
                const int hits = colour_hits(m, m.max_hp - m.hp);
                world_grid = map_.tile(sw, base + (m.kind == Cyclops ? kSmall[std::clamp(hits, 0, 1)]
                                                                         : kLarge[std::clamp(hits, 0, 3)]));
                static constexpr int cycle[4] = {0, 1, 2, 1};
                frame = cycle[step % 4];
                if (m.kind == Giant) {
                    int d = 0;  // down, right, up, left
                    switch (m.facing) {
                        case Dir::Right: d = 1; break;
                        case Dir::Up: d = 2; break;
                        case Dir::Left: d = 3; break;
                        default: break;
                    }
                    frame += d * 3;
                }
            } else {
                world_grid = map_.tile(sw, base);
                static constexpr int cycle[4] = {0, 1, 2, 1};
                frame = cycle[step % 4];
            }
            g = &world_grid;
        } else if (m.state == MonsterState::Dying) {
            // its own death frames, then the shared shrinking puff
            const SpriteGrid& own = map_.grid("04", name + "_die");
            const SpriteGrid& tail = map_.grid("04", "monster_die_tail");
            const int total = own.count + tail.count;
            const int f = std::clamp((kMonsterDieTicks - m.timer) * total / kMonsterDieTicks, 0, total - 1);
            g = f < own.count ? &own : &tail;
            frame = f < own.count ? f : f - own.count;
        } else {
            const char* dir = "";
            if (monster_faces(m.kind)) {
                switch (m.facing) {
                    case Dir::Up: dir = "_up"; break;
                    case Dir::Left: dir = "_left"; break;
                    case Dir::Right: dir = "_right"; break;
                    default: dir = "_down"; break;
                }
            }
            g = &map_.grid("04", name + dir);
            static constexpr int cycle[4] = {0, 1, 2, 1};
            frame = g->count == 3 ? cycle[step % 4] : step % g->count;
        }
        // bottom (shadow) on the cell's bottom edge
        const float x = static_cast<float>(lay.x + m.x / kSubPerPx - g->w / 2);
        const float y = static_cast<float>(lay.y + m.y / kSubPerPx + kTile / 2 - g->h + 1);
        tex_.draw(*g, frame, x, y);
    }
}

void GameRenderer::draw_snakes(const GameState& s, int world, const ArenaLayout& lay) {
    static const char* const kColour[3] = {"blue", "yellow", "violet"};
    auto dir_name = [](Dir d) {
        switch (d) {
            case Dir::Up: return "up";
            case Dir::Left: return "left";
            case Dir::Right: return "right";
            default: return "down";
        }
    };
    const int sw = boss_sprite_world(kSnakeSprites, world);
    for (const Snake& sn : s.snakes) {
        if (sn.state == MonsterState::Absent) continue;
        if (sn.state == MonsterState::Alive && sn.hurt > 0 && (s.tick / 3) % 2) continue;  // hit: blink
        const int step = sn.walk / (6 * kSubPerPx);
        const int gone = sn.state == MonsterState::Dying ? kSnakeDieTicks - sn.timer : -1;
        // back to front: lower parts cover the shadows of those above them
        std::array<int, kMaxSnakeParts> order{};
        for (int k = 0; k < sn.parts; ++k) order[static_cast<std::size_t>(k)] = sn.parts - 1 - k;
        auto part_y = [&](int k) {
            int x, y;
            snake_part_pos(sn, k, x, y);
            return y;
        };
        std::stable_sort(order.begin(), order.begin() + sn.parts, [&](int a, int b) { return part_y(a) < part_y(b); });
        for (int i = 0; i < sn.parts; ++i) {
            const int k = order[static_cast<std::size_t>(i)];
            int x, y;
            snake_part_pos(sn, k, x, y);
            SpriteGrid g;
            int frame = 0;
            const int burst = gone < 0 ? -1 : (gone - k * 4) / 6;  // bursts run head to tail
            if (burst >= 0) {
                if (burst >= 7) continue;
                g = map_.tile(sw, "boss_burst");
                frame = std::min(burst, g.count - 1);
            } else {
                const Dir d = snake_part_dir(sn, k);
                const std::string col = std::string("snake_") + kColour[snake_part_colour(sn, k)] + "_";
                if (k == 0)
                    g = map_.tile(sw, col + "head_" + dir_name(d));
                else if (k == sn.parts - 1)
                    g = map_.tile(sw, col + "tail_" + dir_name(d));
                else
                    g = map_.tile(sw, col + "body_" + dir_name(d));
                frame = (step + k) % g.count;
            }
            tex_.draw(g, frame, static_cast<float>(lay.x + x / kSubPerPx - g.w / 2),
                      static_cast<float>(lay.y + y / kSubPerPx + kTile / 2 - g.h + 1));
        }
    }
}

void GameRenderer::draw_players(const GameState& s, const Rules& r, const ArenaLayout& lay, int cheer_slot) {
    const auto& pp = map_.player_palette();
    const SpriteGrid& bomber = map_.grid(pp.at("sheet"), pp.at("group"));

    // Draw back to front so lower players overlap the ones above them.
    std::array<int, kMaxPlayers> order{};
    for (int i = 0; i < kMaxPlayers; ++i) order[static_cast<std::size_t>(i)] = i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return s.players[static_cast<std::size_t>(a)].y < s.players[static_cast<std::size_t>(b)].y;
    });

    for (int i : order) {
        const Player& p = s.players[static_cast<std::size_t>(i)];
        if (p.state != PlayerState::Alive && p.state != PlayerState::Dying) continue;
        if (p.invuln > 0 && shield_hidden(p.invuln, s.tick)) continue;
        const bool cursed = p.curse != Curse::None && (s.tick / 6) % 2;
        // feet on the cell's bottom edge, centred horizontally
        const float x = static_cast<float>(lay.x + p.x / kSubPerPx - bomber.w / 2);
        const float y = static_cast<float>(lay.y + p.y / kSubPerPx + kTile / 2 - bomber.h + 1);
        int frame = bomber_frame(p, r);
        if (i == cheer_slot && p.state == PlayerState::Alive) frame = 13 + static_cast<int>((SDL_GetTicks() / 200) % 2);
        tex_.draw(bomber, frame, x, y, player_palette_key(i, cursed));
        if (p.shield && p.state == PlayerState::Alive) {  // co-op shield: a ring round the player
            constexpr int kPoints = 24;
            std::array<SDL_FPoint, kPoints + 1> ring{};
            for (int k = 0; k <= kPoints; ++k) {
                const float a = static_cast<float>(k % kPoints) * 6.2831853f / kPoints;
                ring[static_cast<std::size_t>(k)] = {x + static_cast<float>(bomber.w) / 2 + std::cos(a) * 12,
                                                     y + static_cast<float>(bomber.h) / 2 + std::sin(a) * 12};
            }
            SDL_Renderer* ren = tex_.renderer();
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 130, 220, 255, (s.tick / 20) % 2 ? 230 : 150);
            SDL_RenderLines(ren, ring.data(), kPoints + 1);
        }
    }
}

}  // namespace md
