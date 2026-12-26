#include "core/game.hpp"

#include <algorithm>
#include <climits>
#include <cstdlib>

namespace md {

namespace {

constexpr std::uint8_t bit(int slot) { return static_cast<std::uint8_t>(1u << slot); }

void dir_delta(Dir d, int& dx, int& dy) {
    dx = d == Dir::Left ? -1 : d == Dir::Right ? 1 : 0;
    dy = d == Dir::Up ? -1 : d == Dir::Down ? 1 : 0;
}

bool is_floor(const GameState& s, int cx, int cy) {
    return s.arena.inside(cx, cy) && s.arena.at(cx, cy) == Cell::Floor;
}

int bomb_at(const GameState& s, int cx, int cy) {
    for (std::size_t i = 0; i < s.bombs.size(); ++i) {
        const Bomb& b = s.bombs[i];
        if (b.active && cell_of(b.x) == cx && cell_of(b.y) == cy) return static_cast<int>(i);
    }
    return -1;
}

bool overlaps_cell(const Player& p, int cx, int cy) {
    return std::abs(p.x - cell_center(cx)) < kCellSub && std::abs(p.y - cell_center(cy)) < kCellSub;
}

bool passable_for(const GameState& s, int slot, int cx, int cy) {
    if (!is_floor(s, cx, cy)) return false;
    int b = bomb_at(s, cx, cy);
    return b < 0 || (s.bombs[static_cast<std::size_t>(b)].pass_mask & bit(slot));
}

int player_speed(const Rules& r, const Player& p) {
    if (p.curse == Curse::Slow) return r.scaled(std::max(r.base_speed / 2, 4));
    return r.scaled(r.base_speed + p.speed_steps * r.speed_step);
}

int active_bombs_of(const GameState& s, int slot) {
    int n = 0;
    for (const Bomb& b : s.bombs) n += b.active && b.owner == slot;
    return n;
}

// How far from a neighbouring lane's centre a player blocked by a wall still
// gets slid into that lane (sub-pixels): pushing into a wall near a corner
// goes round it.
constexpr int kCornerReach = 13 * kSubPerPx;

// Moves player `slot` one tick in direction d. Returns true if it moved.
// Grid movement: a player walks along the centre line of a row/column. When
// off-centre, walking towards a free cell first slides them onto the line
// (corner assist), so turning into gaps feels forgiving. Blocked by a wall
// but near the next lane over, they slide towards that lane instead.
// `turn_to`: a perpendicular direction also held; walking stops on the next
// cell centre from which that way is open, so the turn happens there cleanly.
bool try_move(GameState& s, const Rules& r, int slot, Dir d, int speed, Dir turn_to = Dir::None) {
    Player& p = s.players[static_cast<std::size_t>(slot)];
    int dx, dy;
    dir_delta(d, dx, dy);
    const int cx = cell_of(p.x), cy = cell_of(p.y);
    int& along = dx ? p.x : p.y;
    int& perp = dx ? p.y : p.x;
    const int centre_along = cell_center(dx ? cx : cy);
    const int off = perp - cell_center(dx ? cy : cx);
    const int nx = cx + dx, ny = cy + dy;
    const bool free = passable_for(s, slot, nx, ny);

    if (off != 0) {
        if (!free) {
            // the lane on the side we lean towards, if near enough and open ahead
            const int side = off > 0 ? 1 : -1;
            const int lx = dx ? cx : cx + side, ly = dx ? cy + side : cy;
            if (kCellSub - std::abs(off) > kCornerReach || !passable_for(s, slot, lx, ly) ||
                !passable_for(s, slot, lx + dx, ly + dy))
                return false;
            perp += side * std::min(speed, kCellSub - std::abs(off));
            return true;
        }
        int m = std::min(speed, std::abs(off));
        perp -= off > 0 ? m : -m;
        return true;
    }

    const int sign = dx ? dx : dy;
    int target = along + sign * speed;
    if (free && turn_to != Dir::None) {
        // the next centre ahead (this cell's if not yet past it)
        const int c = cell_of(along);
        const int next = sign > 0 ? (along < cell_center(c) ? cell_center(c) : cell_center(c + 1))
                                  : (along > cell_center(c) ? cell_center(c) : cell_center(c - 1));
        if (sign > 0 ? target >= next : target <= next) {
            int tx, ty;
            dir_delta(turn_to, tx, ty);
            const int ncx = dx ? cell_of(next) : cx, ncy = dx ? cy : cell_of(next);
            if (passable_for(s, slot, ncx + tx, ncy + ty)) target = next;
        }
    }
    if (!free) {
        target = sign > 0 ? std::min(target, centre_along) : std::max(target, centre_along);
        if (along == centre_along && p.kick) {
            int b = bomb_at(s, nx, ny);
            if (b >= 0) {
                Bomb& bomb = s.bombs[static_cast<std::size_t>(b)];
                if (bomb.slide == Dir::None && !(bomb.pass_mask & bit(slot))) bomb.slide = d;
            }
        }
    }
    (void)r;
    const bool moved = target != along;
    along = target;
    return moved;
}

// Players at one machine share its screen: on an axis where the arena
// scrolls, a step may not take them further apart than the leash (it may
// always bring them closer). `x0, y0`: where `slot` stood before the step.
bool within_leash(const GameState& s, const Rules& r, int slot, int x0, int y0) {
    const bool sx = scrolls_x(s.arena.w), sy = scrolls_y(s.arena.h);
    if (!sx && !sy) return true;
    const Player& me = s.players[static_cast<std::size_t>(slot)];
    const std::uint8_t machine = r.machine[static_cast<std::size_t>(slot)];
    int lo_x = me.x, hi_x = me.x, lo_y = me.y, hi_y = me.y;          // after the step
    int lo_x0 = x0, hi_x0 = x0, lo_y0 = y0, hi_y0 = y0;              // before it
    for (int i = 0; i < kMaxPlayers; ++i) {
        const Player& p = s.players[static_cast<std::size_t>(i)];
        if (i == slot || p.state != PlayerState::Alive || r.machine[static_cast<std::size_t>(i)] != machine) continue;
        lo_x = std::min(lo_x, p.x), hi_x = std::max(hi_x, p.x), lo_y = std::min(lo_y, p.y), hi_y = std::max(hi_y, p.y);
        lo_x0 = std::min(lo_x0, p.x), hi_x0 = std::max(hi_x0, p.x), lo_y0 = std::min(lo_y0, p.y), hi_y0 = std::max(hi_y0, p.y);
    }
    const int span_x = hi_x - lo_x, span_y = hi_y - lo_y;
    if (sx && span_x > kLeashCellsW * kCellSub && span_x > hi_x0 - lo_x0) return false;
    if (sy && span_y > kLeashCellsH * kCellSub && span_y > hi_y0 - lo_y0) return false;
    return true;
}

void move_player(GameState& s, const Rules& r, int slot, Input in) {
    Player& p = s.players[static_cast<std::size_t>(slot)];
    if (p.curse == Curse::Reverse) {
        Input swapped = in & in::Bomb;
        if (in & in::Up) swapped |= in::Down;
        if (in & in::Down) swapped |= in::Up;
        if (in & in::Left) swapped |= in::Right;
        if (in & in::Right) swapped |= in::Left;
        in = swapped;
    }
    Dir v = Dir::None, h = Dir::None;
    if ((in & in::Up) && !(in & in::Down)) v = Dir::Up;
    if ((in & in::Down) && !(in & in::Up)) v = Dir::Down;
    if ((in & in::Left) && !(in & in::Right)) h = Dir::Left;
    if ((in & in::Right) && !(in & in::Left)) h = Dir::Right;

    Dir order[2] = {v != Dir::None ? v : h, Dir::None};
    Dir turn_to = Dir::None;  // with both axes held: where to turn at the next open centre
    if (v != Dir::None && h != Dir::None) {
        // Both axes held: keep going the way we face, and turn as soon as we
        // stand on a centre from which the other way is open. Never switch
        // back and forth within a cell (that looked like wiggling on the spot).
        const bool facing_h = p.facing == Dir::Left || p.facing == Dir::Right;
        const Dir along = facing_h ? h : v, across = facing_h ? v : h;
        int ax, ay;
        dir_delta(across, ax, ay);
        const int cx = cell_of(p.x), cy = cell_of(p.y);
        const bool centred = facing_h ? p.x == cell_center(cx) : p.y == cell_center(cy);
        if (centred && passable_for(s, slot, cx + ax, cy + ay)) {
            order[0] = across;
            order[1] = along;
        } else {
            order[0] = along;
            order[1] = across;
            turn_to = across;
        }
    }

    p.moving = false;
    if (order[0] == Dir::None) return;
    const int speed = player_speed(r, p);
    for (Dir d : order) {
        if (d == Dir::None) break;
        if (try_move(s, r, slot, d, speed, d == order[0] ? turn_to : Dir::None)) {
            p.facing = d;
            p.moving = true;
            p.walk += speed;
            return;
        }
    }
    p.facing = order[0];
}

// moved: distance walked this tick (sub-pixels).
void place_bomb(GameState& s, const Rules& r, int slot, Input in, int moved) {
    Player& p = s.players[static_cast<std::size_t>(slot)];
    // A press drops a bomb. Held, it drops the next one only after a whole
    // tile walked, so a trail has one bomb per cell and a short press across
    // a cell boundary never drops two.
    const bool down = (in & in::Bomb) != 0;
    const bool pressed = down && !p.bomb_held;
    p.bomb_held = down;
    p.held_walk = down && !pressed ? std::min(p.held_walk + moved, kCellSub) : 0;
    bool want = pressed || p.held_walk >= kCellSub || p.curse == Curse::AutoDrop;
    if (p.curse == Curse::NoBombs) want = false;
    if (!want) return;
    const int cx = cell_of(p.x), cy = cell_of(p.y);
    if (!is_floor(s, cx, cy) || bomb_at(s, cx, cy) >= 0) return;
    if (active_bombs_of(s, slot) >= p.bombs) return;
    for (Bomb& b : s.bombs) {
        if (b.active) continue;
        b = Bomb{};
        b.active = true;
        b.owner = static_cast<std::uint8_t>(slot);
        b.x = cell_center(cx);
        b.y = cell_center(cy);
        b.fuse = r.fuse_ticks;
        b.range = p.curse == Curse::MinRange ? 1 : p.range;
        p.held_walk = 0;
        for (int o = 0; o < kMaxPlayers; ++o) {
            const Player& q = s.players[static_cast<std::size_t>(o)];
            if (q.state == PlayerState::Alive && overlaps_cell(q, cx, cy)) b.pass_mask |= bit(o);
        }
        return;
    }
}

bool blocks_sliding_bomb(const GameState& s, int cx, int cy) {
    if (!is_floor(s, cx, cy) || bomb_at(s, cx, cy) >= 0) return true;
    for (const Player& p : s.players)
        if (p.state == PlayerState::Alive && cell_of(p.x) == cx && cell_of(p.y) == cy) return true;
    for (const Monster& m : s.monsters)
        if (m.state == MonsterState::Alive && cell_of(m.x) == cx && cell_of(m.y) == cy) return true;
    return false;
}

void slide_bombs(GameState& s, const Rules& r) {
    for (Bomb& b : s.bombs) {
        if (!b.active || b.slide == Dir::None) continue;
        int dx, dy;
        dir_delta(b.slide, dx, dy);
        int& pos = dx ? b.x : b.y;
        const int sign = dx ? dx : dy;
        const int c = cell_of(pos);
        if (pos == cell_center(c)) {
            const int nx = cell_of(b.x) + dx, ny = cell_of(b.y) + dy;
            // temporarily hide this bomb so it does not block itself
            b.active = false;
            const bool blocked = blocks_sliding_bomb(s, nx, ny);
            b.active = true;
            if (blocked) {
                b.slide = Dir::None;
                continue;
            }
            pos += sign * r.scaled(r.kick_speed);
            const int next_centre = cell_center(c + sign);
            pos = sign > 0 ? std::min(pos, next_centre) : std::max(pos, next_centre);
        } else {
            const int next_centre = sign > 0 ? (pos < cell_center(c) ? cell_center(c) : cell_center(c + 1))
                                             : (pos > cell_center(c) ? cell_center(c) : cell_center(c - 1));
            pos += sign * r.scaled(r.kick_speed);
            pos = sign > 0 ? std::min(pos, next_centre) : std::max(pos, next_centre);
        }
    }
}

Item roll_kind(GameState& s, const Rules& r);

Item roll_item(GameState& s, const Rules& r) {
    if (static_cast<int>(s.rng.below(1000)) >= r.drop_permille) return Item::None;
    return roll_kind(s, r);
}

// Which power-up, by the enabled kinds' weights.
Item roll_kind(GameState& s, const Rules& r) {
    // some only mean something to a co-op team, and a flame pass only where flames hurt
    auto allowed = [&](int i) {
        return r.item_enabled(static_cast<Item>(i)) && (r.mode == GameMode::Coop || !coop_only(static_cast<Item>(i))) &&
               (r.friendly_fire || static_cast<Item>(i) != Item::FlamePass);
    };
    int total = 0;
    for (int i = 1; i < kItemKinds; ++i)
        if (allowed(i)) total += std::max(0, r.drop_weights[static_cast<std::size_t>(i)]);
    if (total <= 0) return Item::None;
    int pick = static_cast<int>(s.rng.below(static_cast<std::uint32_t>(total)));
    for (int i = 1; i < kItemKinds; ++i) {
        if (!allowed(i)) continue;
        pick -= std::max(0, r.drop_weights[static_cast<std::size_t>(i)]);
        if (pick < 0) return static_cast<Item>(i);
    }
    return Item::None;
}

void set_flame(GameState& s, const Rules& r, int cx, int cy, std::uint8_t shape) {
    CellState& c = s.cell(cx, cy);
    c.flame = static_cast<std::uint8_t>(std::min(r.flame_ticks, 255));
    c.flame_shape |= shape;
}

// A flame on the open exit lets out bats once it has gone out (they would die
// in it), standing on the exit and heading off in random directions.
void exit_release(GameState& s) {
    int n = s.exit_bats;
    s.exit_bats = 0;
    for (Monster& m : s.monsters) {
        if (n == 0) break;
        if (m.state != MonsterState::Absent) continue;
        m = Monster{};
        m.state = MonsterState::Alive;
        m.kind = static_cast<std::uint8_t>(kExitKind);
        m.hp = m.max_hp = kMonsterKinds[kExitKind].hp;
        m.x = cell_center(s.exit.x);
        m.y = cell_center(s.exit.y);
        --n;
    }
}

void explode_bombs(GameState& s, const Rules& r) {
    std::array<int, kMaxBombs> queue{};
    int qn = 0;
    for (std::size_t i = 0; i < s.bombs.size(); ++i) {
        Bomb& b = s.bombs[i];
        if (!b.active) continue;
        --b.fuse;
        if (b.fuse <= 0 || s.cell(cell_of(b.x), cell_of(b.y)).flame > 0) {
            b.fuse = 0;
            queue[static_cast<std::size_t>(qn++)] = static_cast<int>(i);
        }
    }
    for (int qi = 0; qi < qn; ++qi) {
        Bomb& b = s.bombs[static_cast<std::size_t>(queue[static_cast<std::size_t>(qi)])];
        if (!b.active) continue;
        b.active = false;
        const int ox = cell_of(b.x), oy = cell_of(b.y);
        set_flame(s, r, ox, oy, flame::Origin);
        bool hit_exit = s.exit_shown && CellPos{ox, oy} == s.exit;

        static constexpr struct { int dx, dy; std::uint8_t out, in; } arms[] = {
            {0, -1, flame::Up, flame::Down},
            {0, 1, flame::Down, flame::Up},
            {-1, 0, flame::Left, flame::Right},
            {1, 0, flame::Right, flame::Left},
        };
        for (const auto& a : arms) {
            int px = ox, py = oy;  // previous flame cell
            for (int d = 1; d <= b.range; ++d) {
                const int x = ox + a.dx * d, y = oy + a.dy * d;
                if (!s.arena.inside(x, y) || s.arena.at(x, y) == Cell::Hard) break;
                CellState& c = s.cell(x, y);
                if (s.arena.at(x, y) == Cell::Brick) {
                    if (c.breaking == 0) {
                        c.breaking = static_cast<std::uint8_t>(std::min(r.brick_break_ticks, 255));
                        // co-op power-ups were hidden when the stage was made
                        if (r.mode == GameMode::Battle) c.hidden = roll_item(s, r);
                    }
                    break;
                }
                set_flame(s, r, px, py, a.out);
                set_flame(s, r, x, y, a.in);
                hit_exit |= s.exit_shown && CellPos{x, y} == s.exit;
                px = x;
                py = y;
                if (c.item != Item::None && (c.owner == kAnyone || c.owner == b.owner)) {
                    if (r.flames_destroy_items) {
                        c.item = Item::None;
                        c.owner = kAnyone;
                    }
                    break;
                }  // someone else's power-up: the flame passes over it
                const int other = bomb_at(s, x, y);
                if (other >= 0) {
                    Bomb& ob = s.bombs[static_cast<std::size_t>(other)];
                    if (ob.fuse > 0) {
                        ob.fuse = 0;
                        queue[static_cast<std::size_t>(qn++)] = other;
                    }
                    break;
                }
            }
        }
        if (hit_exit) s.exit_bats = kExitCount;
    }
}

void scatter_items(GameState& s, const Player& p, const Rules& r) {
    std::array<Item, 32> drop{};
    int n = 0;
    auto add = [&](Item it, int count) {
        for (int i = 0; i < count && n < static_cast<int>(drop.size()); ++i) drop[static_cast<std::size_t>(n++)] = it;
    };
    add(Item::Bomb, p.bombs - r.start_bombs);
    add(Item::Fire, p.range - r.start_range);
    add(Item::Speed, p.speed_steps);
    add(Item::Kick, p.kick ? 1 : 0);
    if (n == 0) return;

    std::array<std::int16_t, kMaxArenaW * kMaxArenaH> free_cells{};
    int nf = 0;
    for (int y = 0; y < s.arena.h; ++y) {
        for (int x = 0; x < s.arena.w; ++x) {
            const CellState& c = s.cell(x, y);
            if (!is_floor(s, x, y) || c.item != Item::None || c.flame || bomb_at(s, x, y) >= 0) continue;
            bool occupied = false;
            for (const Player& q : s.players)
                occupied |= q.state == PlayerState::Alive && cell_of(q.x) == x && cell_of(q.y) == y;
            if (!occupied) free_cells[static_cast<std::size_t>(nf++)] = static_cast<std::int16_t>(y * kMaxArenaW + x);
        }
    }
    for (int i = 0; i < n && nf > 0; ++i) {
        const auto k = static_cast<std::size_t>(s.rng.below(static_cast<std::uint32_t>(nf)));
        s.cells[static_cast<std::size_t>(free_cells[k])].item = drop[static_cast<std::size_t>(i)];
        free_cells[k] = free_cells[static_cast<std::size_t>(--nf)];
    }
}

Curse random_curse(GameState& s, const Rules& r) {
    std::array<Curse, kCurseKinds> list{};
    int n = 0;
    for (int i = 1; i <= kCurseKinds; ++i)
        if (r.enabled_curses & (1u << i)) list[static_cast<std::size_t>(n++)] = static_cast<Curse>(i);
    if (n == 0) return Curse::None;
    return list[s.rng.below(static_cast<std::uint32_t>(n))];
}

// Co-op: player i is back, where player `at` stands, on the team's levels.
void bring_back(GameState& s, const Rules& r, int i, int at) {
    const Player& by = s.players[static_cast<std::size_t>(at)];
    Player& p = s.players[static_cast<std::size_t>(i)];
    p = Player{};
    p.state = PlayerState::Alive;
    p.x = by.x;
    p.y = by.y;
    p.bombs = std::min(r.start_bombs + s.boost.bombs, r.max_bombs);
    p.range = std::min(r.start_range + s.boost.range, r.max_range);
    p.speed_steps = std::min(s.boost.speed_steps, r.max_speed_steps);
    p.bomb_held = true;  // a button already down does not drop a bomb
    p.invuln = kReviveTicks;
    for (Bomb& b : s.bombs)  // may walk off a bomb that is there
        if (b.active && overlaps_cell(p, cell_of(b.x), cell_of(b.y))) b.pass_mask |= bit(i);
}

// Brings all the fallen back to player `at`. False if nobody is down (players
// out of lives are not in the stage at all).
bool revive_fallen(GameState& s, const Rules& r, int at) {
    bool any = false;
    for (int i = 0; i < kMaxPlayers; ++i) {
        const PlayerState st = s.players[static_cast<std::size_t>(i)].state;
        if (st != PlayerState::Dying && st != PlayerState::Dead) continue;
        any = true;
        bring_back(s, r, i, at);
    }
    return any;
}

// The fallen come back with a fresh press of the bomb button, each paying.
// They return beside a teammate at their own machine if one stands (they
// share its screen, see within_leash), else beside any.
void respawn_step(GameState& s, const Rules& r, const Inputs& inputs) {
    for (int i = 0; i < kMaxPlayers; ++i) {
        Player& p = s.players[static_cast<std::size_t>(i)];
        if (p.state != PlayerState::Dying && p.state != PlayerState::Dead) continue;
        const bool held = inputs[static_cast<std::size_t>(i)] & in::Bomb;
        const bool pressed = held && !p.bomb_held;
        p.bomb_held = held;
        if (!pressed || p.state != PlayerState::Dead || respawn_state(s, r) != Respawn::Ready) continue;
        int at = -1;
        for (int k = 0; k < kMaxPlayers; ++k) {
            if (s.players[static_cast<std::size_t>(k)].state != PlayerState::Alive) continue;
            const bool same = r.machine[static_cast<std::size_t>(k)] == r.machine[static_cast<std::size_t>(i)];
            if (at < 0 || (same && r.machine[static_cast<std::size_t>(at)] != r.machine[static_cast<std::size_t>(i)])) at = k;
        }
        if (at < 0) continue;  // the whole team is down
        if (r.coop_lives_per_player) {
            ++s.lives_spent;
        } else if (r.time_limit_ticks > 0) {
            s.time_left -= r.coop_respawn_ticks;
        }
        bring_back(s, r, i, at);
    }
}

// Co-op: fire, bomb and speed raise the team's level and every living
// player's; kick, shield and flame pass go to every living player; an extra
// life gives the team one life, or one per player; a revive brings the fallen
// back, or is a shield when nobody is down. False for the power-ups that stay
// personal. `slot` picked it up.
bool team_pick_up(GameState& s, const Rules& r, Item item, int slot) {
    if (item == Item::Revive) {
        if (revive_fallen(s, r, slot)) return true;
        item = Item::Invuln;
    }
    auto raise = [&](int& level, int start, int max, int Player::*field) {
        if (start + level >= max) return;
        ++level;
        for (Player& p : s.players)
            if (p.state == PlayerState::Alive) p.*field = std::min(p.*field + 1, max);
    };
    switch (item) {
        case Item::Fire: raise(s.boost.range, r.start_range, r.max_range, &Player::range); return true;
        case Item::Bomb: raise(s.boost.bombs, r.start_bombs, r.max_bombs, &Player::bombs); return true;
        case Item::Speed: raise(s.boost.speed_steps, 0, r.max_speed_steps, &Player::speed_steps); return true;
        case Item::Kick:
            for (Player& p : s.players)
                if (p.state == PlayerState::Alive) p.kick = true;
            return true;
        case Item::Invuln:
            for (Player& p : s.players)
                if (p.state == PlayerState::Alive) p.shield = true;
            return true;
        case Item::FlamePass:
            for (Player& p : s.players)
                if (p.state == PlayerState::Alive) p.flame_pass = true;
            return true;
        case Item::Life:
            if (r.coop_lives_per_player) {
                for (const Player& p : s.players) s.lives_won += p.state != PlayerState::Absent;
            } else {
                ++s.lives_won;
            }
            return true;
        default: return false;
    }
}

void pick_up(GameState& s, const Rules& r, int slot) {
    Player& p = s.players[static_cast<std::size_t>(slot)];
    CellState& c = s.cell(cell_of(p.x), cell_of(p.y));
    if (c.owner != kAnyone && c.owner != slot) return;
    if (r.mode == GameMode::Coop && team_pick_up(s, r, c.item, slot)) {
        c.item = Item::None;
        c.owner = kAnyone;
        return;
    }
    switch (c.item) {
        case Item::None: return;
        case Item::Life:
        case Item::FlamePass:
        case Item::Revive: break;  // co-op only
        case Item::Fire: p.range = std::min(p.range + 1, r.max_range); break;
        case Item::Bomb: p.bombs = std::min(p.bombs + 1, r.max_bombs); break;
        case Item::Speed: p.speed_steps = std::min(p.speed_steps + 1, r.max_speed_steps); break;
        case Item::Kick: p.kick = true; break;
        case Item::Invuln: p.invuln = r.invuln_ticks; break;
        case Item::Curse:
            p.curse = random_curse(s, r);
            p.curse_left = p.curse == Curse::None ? 0 : r.curse_ticks;
            break;
    }
    c.item = Item::None;
    c.owner = kAnyone;
}

void sudden_death_step(GameState& s, const Rules& r) {
    if (--s.sd_timer > 0) return;
    s.sd_timer = std::max(r.sudden_death_interval, 1);
    CellPos c;
    // skip cells that are already solid so every drop changes something
    while (spiral_cell(s.arena.w, s.arena.h, s.sd_next, c) && s.arena.at(c.x, c.y) == Cell::Hard) ++s.sd_next;
    if (!spiral_cell(s.arena.w, s.arena.h, s.sd_next, c)) return;
    ++s.sd_next;

    s.arena.set(c.x, c.y, Cell::Hard);
    s.cell(c.x, c.y) = CellState{};
    for (Bomb& b : s.bombs)
        if (b.active && cell_of(b.x) == c.x && cell_of(b.y) == c.y) b.active = false;
    for (Player& p : s.players) {
        if (p.state == PlayerState::Alive && cell_of(p.x) == c.x && cell_of(p.y) == c.y) {
            p.state = PlayerState::Dying;  // crushed: invulnerability does not help
            p.die_timer = r.die_ticks;
            p.moving = false;
        }
    }
}


// ---------------------------------------------------------------- monsters

Dir reverse(Dir d) {
    switch (d) {
        case Dir::Up: return Dir::Down;
        case Dir::Down: return Dir::Up;
        case Dir::Left: return Dir::Right;
        case Dir::Right: return Dir::Left;
        default: return Dir::None;
    }
}

bool monster_can_enter(const GameState& s, const MonsterKind& k, int cx, int cy) {
    if (!s.arena.inside(cx, cy)) return false;
    const Cell c = s.arena.at(cx, cy);
    if (c == Cell::Hard || (c == Cell::Brick && !k.through_bricks)) return false;
    return bomb_at(s, cx, cy) < 0;
}

int nearest_player(const GameState& s, int cx, int cy) {
    int best = INT_MAX;
    for (const Player& p : s.players)
        if (p.state == PlayerState::Alive)
            best = std::min(best, std::abs(cell_of(p.x) - cx) + std::abs(cell_of(p.y) - cy));
    return best;
}

// At a cell centre: which way next.
void monster_think(GameState& s, Monster& m) {
    const MonsterKind& k = kMonsterKinds[m.kind];
    const int cx = cell_of(m.x), cy = cell_of(m.y);
    std::array<Dir, 4> free{};
    int n = 0;
    for (Dir d : {Dir::Up, Dir::Down, Dir::Left, Dir::Right}) {
        int dx, dy;
        dir_delta(d, dx, dy);
        if (monster_can_enter(s, k, cx + dx, cy + dy)) free[static_cast<std::size_t>(n++)] = d;
    }
    if (k.chase_permille > 0 && static_cast<int>(s.rng.below(1000)) < k.chase_permille) {
        Dir best = Dir::None;
        int best_dist = INT_MAX;
        for (int i = 0; i < n; ++i) {
            const Dir d = free[static_cast<std::size_t>(i)];
            int dx, dy;
            dir_delta(d, dx, dy);
            const int dist = nearest_player(s, cx + dx, cy + dy);
            if (dist < best_dist) {
                best_dist = dist;
                best = d;
            }
        }
        if (best != Dir::None) {
            m.dir = best;
            return;
        }
    }
    if (n == 0) {
        m.dir = Dir::None;
        return;
    }
    const bool can_back = std::find(free.begin(), free.begin() + n, reverse(m.dir)) != free.begin() + n;
    if (m.dir != Dir::None && can_back && k.reverse_permille > 0 &&
        static_cast<int>(s.rng.below(1000)) < k.reverse_permille) {
        m.dir = reverse(m.dir);
        return;
    }
    const bool can_keep = std::find(free.begin(), free.begin() + n, m.dir) != free.begin() + n;
    if (can_keep && static_cast<int>(s.rng.below(1000)) >= k.turn_permille) return;
    // a new direction, turning back only from a dead end
    std::array<Dir, 4> pick{};
    int np = 0;
    for (int i = 0; i < n; ++i)
        if (n == 1 || free[static_cast<std::size_t>(i)] != reverse(m.dir)) pick[static_cast<std::size_t>(np++)] = free[static_cast<std::size_t>(i)];
    m.dir = pick[s.rng.below(static_cast<std::uint32_t>(np))];
}

// The rabbit leaves a fluffy on the cell it is passing, if it has room.
void rabbit_plant(GameState& s, const Monster& rabbit) {
    int fluffies = 0;
    for (const Monster& m : s.monsters) {
        fluffies += m.state != MonsterState::Absent && m.kind == Fluffy;
    }
    if (fluffies >= kRabbitFluffies) return;
    const int cx = cell_of(rabbit.x), cy = cell_of(rabbit.y);
    if (!is_floor(s, cx, cy) || bomb_at(s, cx, cy) >= 0 || s.cell(cx, cy).flame) return;
    for (const Monster& m : s.monsters)
        if (m.kind == Fluffy && m.state != MonsterState::Absent && cell_of(m.x) == cx && cell_of(m.y) == cy) return;
    for (const Player& p : s.players)
        if (p.state == PlayerState::Alive && cell_of(p.x) == cx && cell_of(p.y) == cy) return;
    auto slot = std::find_if(s.monsters.begin(), s.monsters.end(),
                             [](const Monster& m) { return m.state == MonsterState::Absent; });
    if (slot == s.monsters.end()) return;
    *slot = Monster{};
    slot->state = MonsterState::Alive;
    slot->kind = Fluffy;
    slot->hp = slot->max_hp = 1;
    slot->x = cell_center(cx);
    slot->y = cell_center(cy);
    slot->born = kFluffyBirthTicks;
}

void move_monster(GameState& s, const Rules& r, Monster& m) {
    const MonsterKind& k = kMonsterKinds[m.kind];
    if (m.born > 0) {  // still being born: stands still
        --m.born;
        return;
    }
    const bool centred = m.x == cell_center(cell_of(m.x)) && m.y == cell_center(cell_of(m.y));
    if (m.kind == Rabbit && centred) rabbit_plant(s, m);
    if (centred) monster_think(s, m);
    if (m.dir == Dir::None) return;
    m.facing = m.dir;
    int dx, dy;
    dir_delta(m.dir, dx, dy);
    int& pos = dx ? m.x : m.y;
    const int sign = dx ? dx : dy;
    const int c = cell_of(pos);
    const int target = sign > 0 ? (pos < cell_center(c) ? cell_center(c) : cell_center(c + 1))
                                : (pos > cell_center(c) ? cell_center(c) : cell_center(c - 1));
    // The cell ahead may have closed since we chose it (a bomb was dropped).
    const int tx = dx ? cell_of(target) : cell_of(m.x), ty = dx ? cell_of(m.y) : cell_of(target);
    if ((tx != cell_of(m.x) || ty != cell_of(m.y)) && !monster_can_enter(s, k, tx, ty)) {
        m.dir = reverse(m.dir);  // a bomb dropped in the way: turn round
        return;
    }
    const int speed = r.scaled(k.speed);
    pos = sign > 0 ? std::min(pos + speed, target) : std::max(pos - speed, target);
    m.walk += speed;
}

// Puts `count` monsters of `kind` on free cells at least `min_dist` cells
// (along x or y, whichever is more) from every point in `away`; closer if the
// arena has no such cells left.
// `place(cell)` puts one there and returns false when there is no room left.
template <class Place>
void spawn_far(GameState& s, int count, const CellPos* away, int n_away, int min_dist, Place place) {
    std::array<std::int16_t, kMaxArenaW * kMaxArenaH> cand{};
    for (int dist = min_dist; dist >= 1 && count > 0; --dist) {
        int nc = 0;
        for (int y = 0; y < s.arena.h; ++y) {
            for (int x = 0; x < s.arena.w; ++x) {
                if (!is_floor(s, x, y) || bomb_at(s, x, y) >= 0 || CellPos{x, y} == s.exit) continue;
                bool far = true;
                for (int i = 0; i < n_away; ++i)
                    far &= std::max(std::abs(away[i].x - x), std::abs(away[i].y - y)) >= dist;
                if (far) cand[static_cast<std::size_t>(nc++)] = static_cast<std::int16_t>(y * kMaxArenaW + x);
            }
        }
        while (count > 0 && nc > 0) {
            const auto k = static_cast<std::size_t>(s.rng.below(static_cast<std::uint32_t>(nc)));
            const int cell = cand[k];
            cand[k] = cand[static_cast<std::size_t>(--nc)];
            if (!place(CellPos{cell % kMaxArenaW, cell / kMaxArenaW})) return;
            --count;
        }
    }
}

void spawn_monsters(GameState& s, int kind, int count, const CellPos* away, int n_away, int min_dist) {
    spawn_far(s, count, away, n_away, min_dist, [&](CellPos c) {
        auto slot = std::find_if(s.monsters.begin(), s.monsters.end(),
                                 [](const Monster& m) { return m.state == MonsterState::Absent; });
        if (slot == s.monsters.end()) return false;
        *slot = Monster{};
        slot->state = MonsterState::Alive;
        slot->kind = static_cast<std::uint8_t>(kind);
        slot->hp = slot->max_hp = kMonsterKinds[static_cast<std::size_t>(kind)].hp;
        slot->x = cell_center(c.x);
        slot->y = cell_center(c.y);
        return true;
    });
}

void kill_player(Player& p, const Rules& r);
void hit_player(Player& p, const Rules& r);

// A snake starts folded up on one cell and unrolls as it walks.
void spawn_snakes(GameState& s, int count, int players, const CellPos* away, int n_away) {
    std::size_t next = 0;
    spawn_far(s, std::min(count, kMaxSnakes), away, n_away, kMonsterStartDist, [&](CellPos c) {
        Snake& sn = s.snakes[next++];
        sn = Snake{};
        sn.state = MonsterState::Alive;
        sn.parts = static_cast<std::uint8_t>(snake_parts(players));
        sn.max_hits = static_cast<std::uint8_t>(boss_hits(kSnakeHits, players));
        sn.tx.fill(static_cast<std::int8_t>(c.x));
        sn.ty.fill(static_cast<std::int8_t>(c.y));
        return next < s.snakes.size();
    });
}

bool snake_can_enter(const GameState& s, int cx, int cy) {
    return is_floor(s, cx, cy) && bomb_at(s, cx, cy) < 0;
}

// At a cell centre: which way next. Never back over its own neck unless stuck.
void snake_think(GameState& s, Snake& sn) {
    const int cx = sn.tx[0], cy = sn.ty[0];
    Dir back = Dir::None;
    if (sn.tx[1] != cx || sn.ty[1] != cy)
        back = sn.tx[1] < cx ? Dir::Left : sn.tx[1] > cx ? Dir::Right : sn.ty[1] < cy ? Dir::Up : Dir::Down;
    std::array<Dir, 4> free{};
    int n = 0;
    for (Dir d : {Dir::Up, Dir::Down, Dir::Left, Dir::Right}) {
        int dx, dy;
        dir_delta(d, dx, dy);
        if (d != back && snake_can_enter(s, cx + dx, cy + dy)) free[static_cast<std::size_t>(n++)] = d;
    }
    if (n == 0) {
        int dx, dy;
        dir_delta(back, dx, dy);
        sn.dir = back != Dir::None && snake_can_enter(s, cx + dx, cy + dy) ? back : Dir::None;
        return;
    }
    if (static_cast<int>(s.rng.below(1000)) < kSnakeChasePermille) {
        int best_dist = INT_MAX;
        for (int i = 0; i < n; ++i) {
            int dx, dy;
            dir_delta(free[static_cast<std::size_t>(i)], dx, dy);
            const int d = nearest_player(s, cx + dx, cy + dy);
            if (d < best_dist) {
                best_dist = d;
                sn.dir = free[static_cast<std::size_t>(i)];
            }
        }
        if (best_dist != INT_MAX) return;
    }
    const bool can_keep = std::find(free.begin(), free.begin() + n, sn.dir) != free.begin() + n;
    if (can_keep && static_cast<int>(s.rng.below(1000)) >= kSnakeTurnPermille) return;
    sn.dir = free[s.rng.below(static_cast<std::uint32_t>(n))];
}

void move_snake(GameState& s, const Rules& r, Snake& sn) {
    if (sn.prog == 0) snake_think(s, sn);
    if (sn.dir == Dir::None) return;
    sn.prog = std::min(sn.prog + r.scaled(kSnakeSpeed), kCellSub);
    sn.walk += r.scaled(kSnakeSpeed);
    if (sn.prog < kCellSub) return;
    // arrived: every part moves up one cell of the trail
    for (std::size_t k = sn.parts - 1u; k > 0; --k) {
        sn.tx[k] = sn.tx[k - 1];
        sn.ty[k] = sn.ty[k - 1];
    }
    int dx, dy;
    dir_delta(sn.dir, dx, dy);
    sn.tx[0] = static_cast<std::int8_t>(sn.tx[0] + dx);
    sn.ty[0] = static_cast<std::int8_t>(sn.ty[0] + dy);
    sn.prog = 0;
}

void snakes_step(GameState& s, const Rules& r) {
    for (Snake& sn : s.snakes) {
        if (sn.state != MonsterState::Alive) continue;
        if (sn.hurt > 0) {
            --sn.hurt;
            continue;
        }
        bool burnt = false;
        for (int k = 0; k < sn.parts && !burnt; ++k) {
            int x, y;
            snake_part_pos(sn, k, x, y);
            burnt = s.cell(cell_of(x), cell_of(y)).flame != 0;
        }
        if (!burnt) continue;
        if (sn.hits >= sn.max_hits) {  // all violet: dead
            sn.state = MonsterState::Dying;
            sn.timer = kSnakeDieTicks;
            s.score += kSnakePoints;
        } else {
            ++sn.hits;
            sn.hurt = kMonsterHurtTicks;
        }
    }
    for (Player& p : s.players) {
        if (p.state != PlayerState::Alive || p.invuln > 0) continue;
        for (const Snake& sn : s.snakes) {
            if (sn.state != MonsterState::Alive) continue;
            bool touch = false;
            for (int k = 0; k < sn.parts && !touch; ++k) {
                int x, y;
                snake_part_pos(sn, k, x, y);
                touch = std::abs(p.x - x) < kCellSub * 3 / 4 && std::abs(p.y - y) < kCellSub * 3 / 4;
            }
            if (touch) {
                hit_player(p, r);
                break;
            }
        }
    }
}

void kill_player(Player& p, const Rules& r) {
    p.state = PlayerState::Dying;
    p.die_timer = r.die_ticks;
    p.moving = false;
}

// A flame or a monster got the player: a shield takes it, with a moment to get
// away, else the player dies.
void hit_player(Player& p, const Rules& r) {
    if (!p.shield) {
        kill_player(p, r);
        return;
    }
    p.shield = false;
    p.invuln = kShieldGraceTicks;
}

void monsters_step(GameState& s, const Rules& r) {
    // flames
    for (Monster& m : s.monsters) {
        if (m.state != MonsterState::Alive || m.hurt > 0 || devil_shielded(m.kind, m.shield)) continue;
        if (!s.cell(cell_of(m.x), cell_of(m.y)).flame) continue;
        if (--m.hp <= 0) {
            m.state = MonsterState::Dying;
            m.timer = kMonsterDieTicks;
            s.score += kMonsterKinds[m.kind].points;
        } else {
            m.hurt = kMonsterHurtTicks;
        }
    }
    // touching a monster kills (a shield protects)
    for (Player& p : s.players) {
        if (p.state != PlayerState::Alive || p.invuln > 0) continue;
        for (const Monster& m : s.monsters) {
            if (m.state != MonsterState::Alive) continue;
            if (std::abs(p.x - m.x) < kCellSub * 3 / 4 && std::abs(p.y - m.y) < kCellSub * 3 / 4) {
                hit_player(p, r);
                break;
            }
        }
    }
}

// Co-op time up: a horde of fast coins.
void hurry_up(GameState& s) {
    s.hurry = true;
    std::array<CellPos, kMaxPlayers> away{};
    int n = 0;
    for (const Player& p : s.players)
        if (p.state == PlayerState::Alive) away[static_cast<std::size_t>(n++)] = {cell_of(p.x), cell_of(p.y)};
    spawn_monsters(s, kHurryKind, kHurryCount, away.data(), n, kMonsterStartDist);
}

void coop_end(GameState& s, const Rules& r) {
    s.calm_ticks = monsters_left(s) == 0 ? s.calm_ticks + 1 : 0;
    // a boss stage's exit (on open floor) appears once everything is dead
    if (!s.exit_shown && s.calm_ticks > 0 && is_floor(s, s.exit.x, s.exit.y)) s.exit_shown = true;
    int alive = 0, dying = 0;
    bool on_exit = false;
    for (const Player& p : s.players) {
        alive += p.state == PlayerState::Alive;
        dying += p.state == PlayerState::Dying;
        on_exit |= p.state == PlayerState::Alive && s.exit_shown && CellPos{cell_of(p.x), cell_of(p.y)} == s.exit;
    }
    if (alive == 0 && dying == 0) {
        s.phase = Phase::Over;
        s.winner = -1;
    } else if (on_exit && monsters_left(s) == 0) {
        s.phase = Phase::Over;
        s.winner = 0;
    } else if (r.time_limit_ticks > 0 && s.time_left <= 0 && !s.hurry) {
        hurry_up(s);
    }
}

void place_players(GameState& s, const Rules& rules, std::uint8_t players, const Loadout* carry,
                   const std::array<CellPos, kMaxPlayers>& starts) {
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (!(players & bit(i))) continue;
        Player& p = s.players[static_cast<std::size_t>(i)];
        const CellPos sp = starts[static_cast<std::size_t>(i)];
        p.state = PlayerState::Alive;
        p.x = cell_center(sp.x);
        p.y = cell_center(sp.y);
        p.bombs = rules.start_bombs;
        p.range = rules.start_range;
        if (carry) {
            p.bombs = std::min(rules.start_bombs + carry->bombs, rules.max_bombs);
            p.range = std::min(rules.start_range + carry->range, rules.max_range);
            p.speed_steps = std::min(carry->speed_steps, rules.max_speed_steps);
            p.kick = carry->kicks & bit(i);
            p.shield = carry->shields & bit(i);
            p.flame_pass = carry->flame_passes & bit(i);
        }
    }
}

}  // namespace

bool spiral_cell(int w, int h, int k, CellPos& out) {
    if (k < 0) return false;
    int x0 = 0, y0 = 0, x1 = w - 1, y1 = h - 1;
    while (x0 <= x1 && y0 <= y1) {
        const int top = x1 - x0 + 1;
        const int right = y1 - y0;
        const int bottom = y1 > y0 ? x1 - x0 : 0;
        const int left = (x1 > x0 && y1 > y0) ? y1 - y0 - 1 : 0;
        if (k < top) { out = {x0 + k, y0}; return true; }
        k -= top;
        if (k < right) { out = {x1, y0 + 1 + k}; return true; }
        k -= right;
        if (k < bottom) { out = {x1 - 1 - k, y1}; return true; }
        k -= bottom;
        if (k < left) { out = {x0, y1 - 1 - k}; return true; }
        k -= left;
        ++x0; ++y0; --x1; --y1;
    }
    return false;
}

static int player_count(std::uint8_t players) {
    int n = 0;
    for (int i = 0; i < kMaxPlayers; ++i) n += (players & bit(i)) != 0;
    return n;
}

// Where the players start, and the arena with room around them. On an arena
// that fits the screen every spawn point is kept clear (so slots can be any
// subset); on a larger one, the players' own starts.
static std::array<CellPos, kMaxPlayers> lay_out(GameState& s, const Rules& rules, ArenaParams ap,
                                                std::uint8_t players) {
    ap.players = kMaxPlayers;
    const ArenaParams sane = sanitize(ap);
    // co-op: the whole team starts together
    const std::array<std::uint8_t, kMaxPlayers> groups =
        rules.mode == GameMode::Coop ? std::array<std::uint8_t, kMaxPlayers>{} : rules.machine;
    const auto starts = start_cells(sane.w, sane.h, players, groups);
    const bool scrolls = scrolls_x(sane.w) || scrolls_y(sane.h);
    s.arena = generate_arena(ap, s.rng, scrolls ? &starts : nullptr, players);
    return starts;
}

GameState new_round(const Rules& rules, std::uint64_t seed, std::uint8_t players) {
    GameState s;
    s.rng = Rng::seeded(seed);
    ArenaParams ap = rules.arena;
    if (ap.auto_size) ap = sized_for(ap, kRoomPerPlayer * player_count(players), ap.auto_large, ap.auto_fit);
    const auto starts = lay_out(s, rules, ap, players);
    s.time_left = rules.time_limit_ticks;
    place_players(s, rules, players, nullptr, starts);
    return s;
}

// Monsters at the start of a stage, by kind (the extra ones for a bigger team
// included), weighed with monster_room: how crowded the stage is.
static int stage_room(const StageSpec& spec, int n_players) {
    int groups = 0, room = 0;
    while (groups < kStageGroups && spec.groups[static_cast<std::size_t>(groups)].count > 0) ++groups;
    for (int g = 0; g < groups; ++g)
        room += spec.groups[static_cast<std::size_t>(g)].count * monster_room(spec.groups[static_cast<std::size_t>(g)].kind);
    const int extra = spec.boss != Boss::None ? (n_players - 1) / 2 : n_players / 2;
    for (int i = 0; i < extra && groups > 0; ++i) room += monster_room(spec.groups[static_cast<std::size_t>(i % groups)].kind);
    switch (spec.boss) {
        case Boss::Snake: room += std::min(spec.boss_count, kMaxSnakes) * kSnakeRoom; break;
        case Boss::Rabbit: room += spec.boss_count * monster_room(Rabbit); break;
        case Boss::Cyclops: room += spec.boss_count * monster_room(Giant); break;
        case Boss::Final: room += std::min(spec.boss_count, kMaxSnakes) * kSnakeRoom + monster_room(Giant); break;
        default: break;
    }
    return room;
}

GameState new_stage(const Rules& rules, std::uint64_t seed, std::uint8_t players,
                    const Loadout& carry, int world, int stage) {
    GameState s;
    s.rng = Rng::seeded(seed);
    s.world = std::clamp(world, 1, kWorlds);
    stage = std::clamp(stage, 1, kStagesPerWorld);
    const StageSpec& spec = stage_spec(s.world, stage);
    ArenaParams ap = rules.arena;
    if (ap.auto_size) {
        const int n = player_count(players);
        ap = sized_for(ap, kCoopRoomPerPlayer * n + kRoomPerMonster * stage_room(spec, n), ap.auto_large, ap.auto_fit);
    }
    const auto starts = lay_out(s, rules, ap, players);
    s.time_left = rules.time_limit_ticks;
    place_players(s, rules, players, &carry, starts);
    s.boost = {carry.bombs, carry.range, carry.speed_steps, 0};
    if (spec.boss != Boss::None) {  // an open arena, the exit in the middle once all is dead
        for (int y = 0; y < s.arena.h; ++y)
            for (int x = 0; x < s.arena.w; ++x)
                if (s.arena.at(x, y) == Cell::Brick) s.arena.set(x, y, Cell::Floor);
        s.exit = {s.arena.w / 2, s.arena.h / 2};
        if (!is_floor(s, s.exit.x, s.exit.y)) ++s.exit.x;
    }

    // the exit hides under a random brick
    std::array<std::int16_t, kMaxArenaW * kMaxArenaH> bricks{};
    int nb = 0;
    for (int y = 0; y < s.arena.h; ++y)
        for (int x = 0; x < s.arena.w; ++x)
            if (s.arena.at(x, y) == Cell::Brick) bricks[static_cast<std::size_t>(nb++)] = static_cast<std::int16_t>(y * kMaxArenaW + x);
    if (spec.boss != Boss::None) {
        // placed above
    } else if (nb > 0) {
        const int c = bricks[s.rng.below(static_cast<std::uint32_t>(nb))];
        s.exit = {c % kMaxArenaW, c / kMaxArenaW};
    } else {
        s.exit = spawn_point(s.arena.w, s.arena.h, 0);
        s.exit_shown = true;
    }

    // the team's power-ups under other bricks: the stage's bonus first
    for (int i = 0; i < nb; ++i) {  // drop the exit's brick from the list
        const int c = bricks[static_cast<std::size_t>(i)];
        if (CellPos{c % kMaxArenaW, c / kMaxArenaW} == s.exit) bricks[static_cast<std::size_t>(i)] = bricks[static_cast<std::size_t>(--nb)];
    }
    for (int k = 0; k <= rules.coop_extra_items && nb > 0; ++k) {
        Item it = k == 0 && spec.bonus != Item::None ? spec.bonus : roll_kind(s, rules);
        if (it == Item::FlamePass && !rules.friendly_fire) it = Item::Invuln;  // flames are harmless anyway
        if (it == Item::None) continue;
        const auto j = static_cast<std::size_t>(s.rng.below(static_cast<std::uint32_t>(nb)));
        s.cells[static_cast<std::size_t>(bricks[j])].hidden = it;
        bricks[j] = bricks[static_cast<std::size_t>(--nb)];
    }

    // the stage's line-up, plus one more for every two players
    std::array<CellPos, kMaxPlayers> away{};
    int n_away = 0, n_players = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (!(players & bit(i))) continue;
        ++n_players;
        away[static_cast<std::size_t>(n_away++)] = starts[static_cast<std::size_t>(i)];
    }
    int groups = 0;
    while (groups < kStageGroups && spec.groups[static_cast<std::size_t>(groups)].count > 0) ++groups;
    for (int g = 0; g < groups; ++g) {
        const MonsterGroup& mg = spec.groups[static_cast<std::size_t>(g)];
        spawn_monsters(s, mg.kind, mg.count, away.data(), n_away, kMonsterStartDist);
    }
    const int extra = spec.boss != Boss::None ? (n_players - 1) / 2 : n_players / 2;
    for (int i = 0; i < extra && groups > 0; ++i)
        spawn_monsters(s, spec.groups[static_cast<std::size_t>(i % groups)].kind, 1, away.data(), n_away, kMonsterStartDist);
    if (spec.boss == Boss::Final) {
        spawn_snakes(s, spec.boss_count, n_players, away.data(), n_away);
        spawn_monsters(s, Giant, 1, away.data(), n_away, kMonsterStartDist);
    }
    if (spec.boss == Boss::Snake) spawn_snakes(s, spec.boss_count, n_players, away.data(), n_away);
    if (spec.boss == Boss::Rabbit) {
        spawn_monsters(s, Rabbit, spec.boss_count, away.data(), n_away, kMonsterStartDist);
    }
    if (spec.boss == Boss::Cyclops) spawn_monsters(s, Giant, spec.boss_count, away.data(), n_away, kMonsterStartDist);
    for (Monster& m : s.monsters)
        if (m.state == MonsterState::Alive && hits_scale_with_team(m.kind))
            m.hp = m.max_hp = boss_hits(kMonsterKinds[m.kind].hp, n_players);
    return s;
}

int monsters_left(const GameState& s) {
    int n = 0;
    for (const Monster& m : s.monsters) n += m.state != MonsterState::Absent;
    for (const Snake& sn : s.snakes) n += sn.state != MonsterState::Absent;
    return n;
}

void snake_part_pos(const Snake& sn, int k, int& x, int& y) {
    const auto i = static_cast<std::size_t>(k);
    int dx = 0, dy = 0;
    if (k == 0) {
        dir_delta(sn.dir, dx, dy);
    } else {
        dx = sn.tx[i - 1] - sn.tx[i];
        dy = sn.ty[i - 1] - sn.ty[i];
    }
    x = cell_center(sn.tx[i]) + dx * sn.prog;
    y = cell_center(sn.ty[i]) + dy * sn.prog;
}

Dir snake_part_dir(const Snake& sn, int k) {
    for (; k > 0; --k) {
        const auto i = static_cast<std::size_t>(k);
        const int dx = sn.tx[i - 1] - sn.tx[i], dy = sn.ty[i - 1] - sn.ty[i];
        if (dx || dy) return dx < 0 ? Dir::Left : dx > 0 ? Dir::Right : dy < 0 ? Dir::Up : Dir::Down;
    }
    return sn.dir == Dir::None ? Dir::Down : sn.dir;
}

int snake_part_colour(const Snake& sn, int k) {
    const int from_tail = sn.parts - 1 - k;
    // colour two passes over the parts (yellow, then violet) across max_hits hits
    const int coloured = sn.hits * 2 * sn.parts / std::max<int>(sn.max_hits, 1);
    if (from_tail < std::clamp(coloured - sn.parts, 0, static_cast<int>(sn.parts))) return 2;
    return from_tail < std::min(coloured, static_cast<int>(sn.parts)) ? 1 : 0;
}

Respawn respawn_state(const GameState& s, const Rules& r) {
    if (r.mode != GameMode::Coop || !r.coop_respawn) return Respawn::Off;
    if (r.coop_lives_per_player)
        return s.team_lives + s.lives_won - s.lives_spent > 0 ? Respawn::Ready : Respawn::NoLives;
    return r.time_limit_ticks <= 0 || s.time_left > r.coop_respawn_ticks ? Respawn::Ready : Respawn::NoTime;
}

void step(GameState& s, const Rules& r, const Inputs& inputs) {
    if (s.phase == Phase::Over) return;
    ++s.tick;
    if (r.time_limit_ticks > 0 && s.time_left > 0) --s.time_left;  // 0 = no time limit

    // timers
    for (int y = 0; y < s.arena.h; ++y) {
        for (int x = 0; x < s.arena.w; ++x) {
            CellState& c = s.cell(x, y);
            if (c.flame && --c.flame == 0) c.flame_shape = 0;
            if (c.breaking && --c.breaking == 0) {
                s.arena.set(x, y, Cell::Floor);
                c.item = c.hidden;
                c.hidden = Item::None;
                if (s.exit == CellPos{x, y}) s.exit_shown = true;
            }
        }
    }
    if (s.exit_bats > 0 && s.cell(s.exit.x, s.exit.y).flame == 0) exit_release(s);
    for (Player& p : s.players) {
        if (p.invuln) --p.invuln;
        if (p.curse_left && --p.curse_left == 0) p.curse = Curse::None;
        if (p.state == PlayerState::Dying && --p.die_timer <= 0) p.state = PlayerState::Dead;
    }
    for (Monster& m : s.monsters) {
        if (m.hurt) --m.hurt;
        if (m.kind == Devil && m.state == MonsterState::Alive) ++m.shield;
        if (m.state == MonsterState::Dying && --m.timer <= 0) m.state = MonsterState::Absent;
    }
    for (Snake& sn : s.snakes) {
        if (sn.state == MonsterState::Dying && --sn.timer <= 0) sn.state = MonsterState::Absent;
    }

    // players act in slot order
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (s.players[static_cast<std::size_t>(i)].state != PlayerState::Alive) continue;
        Player& p = s.players[static_cast<std::size_t>(i)];
        const int x0 = p.x, y0 = p.y;
        move_player(s, r, i, inputs[static_cast<std::size_t>(i)]);
        if (!within_leash(s, r, i, x0, y0)) {  // too far from the others at this machine
            p.x = x0;
            p.y = y0;
            p.moving = false;
        }
        place_bomb(s, r, i, inputs[static_cast<std::size_t>(i)], std::abs(p.x - x0) + std::abs(p.y - y0));
    }

    // players that stepped off a bomb can no longer walk through it
    for (Bomb& b : s.bombs) {
        if (!b.active || !b.pass_mask) continue;
        for (int i = 0; i < kMaxPlayers; ++i) {
            const Player& p = s.players[static_cast<std::size_t>(i)];
            if (p.state != PlayerState::Alive || !overlaps_cell(p, cell_of(b.x), cell_of(b.y)))
                b.pass_mask &= static_cast<std::uint8_t>(~bit(i));
        }
    }

    for (Monster& m : s.monsters)
        if (m.state == MonsterState::Alive) move_monster(s, r, m);
    for (Snake& sn : s.snakes)
        if (sn.state == MonsterState::Alive) move_snake(s, r, sn);

    if (r.mode == GameMode::Coop && r.coop_respawn) respawn_step(s, r, inputs);

    slide_bombs(s, r);
    explode_bombs(s, r);
    if (s.sudden_death) sudden_death_step(s, r);

    for (Player& p : s.players) {
        if (p.state != PlayerState::Alive) continue;
        const bool flames_hurt = r.mode == GameMode::Battle || r.friendly_fire;
        if (flames_hurt && s.cell(cell_of(p.x), cell_of(p.y)).flame && p.invuln == 0 && !p.flame_pass) {
            hit_player(p, r);
            if (r.scatter_on_death && r.mode == GameMode::Battle) scatter_items(s, p, r);
        }
    }
    if (r.mode == GameMode::Coop) {
        monsters_step(s, r);
        snakes_step(s, r);
    }
    for (int i = 0; i < kMaxPlayers; ++i)
        if (s.players[static_cast<std::size_t>(i)].state == PlayerState::Alive) pick_up(s, r, i);

    // curses spread on contact
    for (int a = 0; a < kMaxPlayers; ++a) {
        const Player& pa = s.players[static_cast<std::size_t>(a)];
        if (pa.state != PlayerState::Alive || pa.curse == Curse::None) continue;
        for (int b = 0; b < kMaxPlayers; ++b) {
            Player& pb = s.players[static_cast<std::size_t>(b)];
            if (b == a || pb.state != PlayerState::Alive || pb.curse != Curse::None) continue;
            if (std::abs(pa.x - pb.x) < kCellSub * 3 / 4 && std::abs(pa.y - pb.y) < kCellSub * 3 / 4) {
                pb.curse = pa.curse;
                pb.curse_left = pa.curse_left;
            }
        }
    }

    if (r.mode == GameMode::Coop) {
        coop_end(s, r);
        return;
    }

    // round end
    int present = 0, alive = 0, dying = 0, last = -1;
    for (int i = 0; i < kMaxPlayers; ++i) {
        const Player& p = s.players[static_cast<std::size_t>(i)];
        if (p.state == PlayerState::Absent) continue;
        ++present;
        if (p.state == PlayerState::Alive) {
            ++alive;
            last = i;
        }
        if (p.state == PlayerState::Dying) ++dying;
    }
    const bool decided = present >= 2 ? (alive <= 1 && dying == 0) : (alive == 0 && dying == 0);
    if (decided) {
        s.phase = Phase::Over;
        s.winner = alive == 1 ? last : -1;
    } else if (r.time_limit_ticks > 0 && s.time_left <= 0 && !s.sudden_death) {
        if (r.sudden_death) {
            s.sudden_death = true;
            s.sd_timer = 1;
        } else {
            s.phase = Phase::Over;
            s.winner = -1;
        }
    }
}

std::uint64_t state_hash(const GameState& s) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    auto mix = [&h](std::int64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= static_cast<std::uint64_t>(v >> (i * 8)) & 0xffu;
            h *= 0x100000001b3ULL;
        }
    };
    mix(s.tick);
    mix(static_cast<std::int64_t>(s.rng.state));
    mix(static_cast<std::int64_t>(s.rng.inc));
    mix(s.arena.w);
    mix(s.arena.h);
    for (int y = 0; y < s.arena.h; ++y) {
        for (int x = 0; x < s.arena.w; ++x) {
            const CellState& c = s.cell(x, y);
            mix(static_cast<int>(s.arena.at(x, y)));
            mix(static_cast<int>(c.item) | static_cast<int>(c.hidden) << 8 | c.flame << 16 | c.flame_shape << 24 |
                static_cast<std::int64_t>(c.breaking) << 32 | static_cast<std::int64_t>(c.owner) << 40);
        }
    }
    for (const Player& p : s.players) {
        mix(static_cast<int>(p.state));
        mix(p.x);
        mix(p.y);
        mix(static_cast<int>(p.facing) | (p.moving ? 256 : 0));
        mix(p.walk);
        mix(p.bombs | p.range << 8 | p.speed_steps << 16 | (p.kick ? 1 << 24 : 0) | (p.bomb_held ? 1 << 25 : 0) |
            (p.shield ? 1 << 26 : 0) | (p.flame_pass ? 1 << 27 : 0));
        mix(p.held_walk);
        mix(p.invuln);
        mix(static_cast<int>(p.curse));
        mix(p.curse_left);
        mix(p.die_timer);
    }
    for (const Bomb& b : s.bombs) {
        if (!b.active) continue;
        mix(b.owner);
        mix(b.x);
        mix(b.y);
        mix(b.fuse);
        mix(b.range | static_cast<int>(b.slide) << 8 | b.pass_mask << 16);
    }
    mix(s.time_left);
    mix(s.sudden_death ? 1 : 0);
    mix(s.sd_next);
    mix(s.sd_timer);
    mix(static_cast<int>(s.phase));
    mix(s.winner);
    for (const Monster& m : s.monsters) {
        if (m.state == MonsterState::Absent) continue;
        mix(static_cast<int>(m.state) | m.kind << 8 | static_cast<int>(m.dir) << 16 | static_cast<int>(m.facing) << 24);
        mix(m.x);
        mix(m.y);
        mix(m.hp | m.hurt << 8 | static_cast<std::int64_t>(m.timer) << 24);
        mix(m.walk);
        mix(m.born | static_cast<std::int64_t>(m.max_hp) << 32);
        mix(m.shield);
    }
    for (const Snake& sn : s.snakes) {
        if (sn.state == MonsterState::Absent) continue;
        mix(static_cast<int>(sn.state) | sn.parts << 8 | sn.max_hits << 16 | sn.hits << 24);
        mix(static_cast<int>(sn.dir) | static_cast<std::int64_t>(sn.prog) << 8);
        mix(sn.hurt | static_cast<std::int64_t>(sn.timer) << 16 | static_cast<std::int64_t>(sn.walk) << 32);
        for (std::size_t k = 0; k < kMaxSnakeParts; ++k) mix(sn.tx[k] | sn.ty[k] << 8);
    }
    mix(s.exit.x | s.exit.y << 8 | (s.exit_shown ? 1 << 16 : 0) | (s.hurry ? 1 << 17 : 0) | s.exit_bats << 18);
    mix(s.score);
    mix(s.world);
    mix(s.calm_ticks);
    mix(s.boost.bombs | s.boost.range << 8 | s.boost.speed_steps << 16);
    mix(s.lives_won);
    mix(s.team_lives | static_cast<std::int64_t>(s.lives_spent) << 32);
    return h;
}

}  // namespace md
