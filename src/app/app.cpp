#include "app/app.hpp"

#include <algorithm>
#include <cstdio>

#include <nlohmann/json.hpp>

namespace md {

Inputs DemoBots::next() {
    Inputs out{};
    static constexpr Input dirs[4] = {in::Up, in::Down, in::Left, in::Right};
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (left[k]-- <= 0) {
            held[k] = dirs[rng.below(4)];
            left[k] = 10 + static_cast<int>(rng.below(40));
        }
        out[k] = held[k] | (rng.chance(1, 90) ? in::Bomb : 0);
    }
    return out;
}

void App::start_match(std::uint64_t seed) {
    settings = menu.to_settings(base_rules, seed);
    settings.world_count = map.world_count();
    if (time_override_seconds) settings.rules.time_limit_ticks = *time_override_seconds * kTicksPerSecond;
    paused = false;
    if (net) {
        net->start_match(settings);
        settings = net->match()->settings();
        match = net->match()->state();
    } else {
        settings.start_stage = start_stage;
        match = match_start(settings);
    }
    mode = Mode::Match;
    desync_tick.reset();
    stall_ticks = 0;
}

std::vector<int> App::local_slots() const {
    if (net) return net->local_slots();
    std::vector<int> mine;
    for (int i = 0; i < kMaxPlayers; ++i)
        if (settings.players & (1u << i)) mine.push_back(i);
    return mine;
}

int App::exit_warmth() const {
    const GameState& g = match.game;
    if (settings.rules.mode != GameMode::Coop || g.exit_shown || g.exit.x < 0 || monsters_left(g) > 0) return -1;
    // walking distance in cells from the nearest of this machine's living
    // players (if all of them are down, from anyone still standing)
    auto nearest = [&](bool mine_only) {
        int best = -1;
        const std::vector<int> mine = local_slots();
        for (int i = 0; i < kMaxPlayers; ++i) {
            const Player& p = g.players[static_cast<std::size_t>(i)];
            if (p.state != PlayerState::Alive) continue;
            if (mine_only && std::find(mine.begin(), mine.end(), i) == mine.end()) continue;
            const int d = std::abs(cell_of(p.x) - g.exit.x) + std::abs(cell_of(p.y) - g.exit.y);
            if (best < 0 || d < best) best = d;
        }
        return best;
    };
    int d = nearest(true);
    if (d < 0) d = nearest(false);
    if (d < 0) return -1;
    return d <= 3 ? 3 : d <= 7 ? 2 : d <= 13 ? 1 : 0;
}

void App::update_camera() {
    const GameState& g = match.game;
    if (!scrolls_x(g.arena.w) && !scrolls_y(g.arena.h)) return;
    const std::vector<int> mine = local_slots();
    float lo_x = 1e9f, hi_x = -1e9f, lo_y = 1e9f, hi_y = -1e9f;
    for (int i : mine) {
        const Player& p = g.players[static_cast<std::size_t>(i)];
        if (p.state != PlayerState::Alive) continue;
        const float x = static_cast<float>(p.x) / kSubPerPx, y = static_cast<float>(p.y) / kSubPerPx;
        lo_x = std::min(lo_x, x), hi_x = std::max(hi_x, x), lo_y = std::min(lo_y, y), hi_y = std::max(hi_y, y);
    }
    const int key = match.round * 100 + match.stage;
    const bool fresh = key != cam_round;
    if (lo_x <= hi_x) {
        // between this machine's players (the leash keeps them on screen)
        const float tx = (lo_x + hi_x) / 2, ty = (lo_y + hi_y) / 2;
        const float k = fresh ? 1.0f : 0.2f;
        cam_x += (tx - cam_x) * k;
        cam_y += (ty - cam_y) * k;
    } else if (!fresh) {
        // nobody here alive: their keys look around the arena
        Input held = 0;
        const Inputs in = input->poll();
        for (int s = 0; s < input->players(); ++s) held |= in[static_cast<std::size_t>(s)];
        constexpr float kLook = 4;  // pixels per tick
        if (held & in::Left) cam_x -= kLook;
        if (held & in::Right) cam_x += kLook;
        if (held & in::Up) cam_y -= kLook;
        if (held & in::Down) cam_y += kLook;
    }
    cam_round = key;
    ArenaLayout::clamp_camera(g.arena, cam_x, cam_y);
}

void App::end_match() {
    mode = net && !net->is_host() ? Mode::Lobby : Mode::Menu;
    menu_prev = 0xff;  // ignore the button that closed the champion screen
}

void App::tick() {
    if (notice_ticks > 0) --notice_ticks;
    if (net) {
        net->service();
        net_events();
    }
    switch (mode) {
        case Mode::Title: title_tick(); break;
        case Mode::Menu: menu_tick(); break;
        case Mode::Lobby: lobby_tick(); break;
        case Mode::SoundTest: sound_test_tick(); break;
        case Mode::Browse: browse_tick(); break;
        case Mode::Match: {
            const bool pause_now = input->pause_pressed();
            const bool pause_edge = pause_now && !pause_prev;
            pause_prev = pause_now;
            if (paused) {
                pause_tick(pause_edge ? btn::Back : nav(input->poll_menu()));
                if (mode != Mode::Match) break;
            } else if (pause_edge && !demo) {
                paused = true;
                pause_row = 0;
                menu_prev = 0xff;  // the button that opened it
            }
            if (net) {
                net_match_tick();
                break;
            }
            if (paused) break;  // a local match stands still
            match_step(match, settings, demo ? bots.next() : local_inputs());
            if (match.phase == MatchPhase::Finished) {
                if (demo) {
                    start_match(settings.seed + 1);
                } else {
                    end_match();
                }
            }
            break;
        }
    }
    update_sound();
    if (mode == Mode::Match) update_camera();

    // A finished match keeps running out of sight: others may still need
    // their inputs relayed or confirmed before they reach the end.
    if (net && mode != Mode::Match && net->match()) net->tick(Inputs{});

    if (net && exit_after) {
        if (exit_countdown < 0) {
            if (auto h = net->confirmed_hash(*exit_after)) {
                std::printf("confirmed tick %u hash %016llx\n", *exit_after, static_cast<unsigned long long>(*h));
                std::fflush(stdout);
                exit_countdown = 2 * kTicksPerSecond;  // keep relaying a little for the others
            }
        } else if (--exit_countdown == 0) {
            quit = true;
        }
    }
}

void App::key(SDL_Keycode k) {
    switch (k) {
        case SDLK_BACKSPACE:
            if (mode == Mode::Browse && joining.dialog) {
                joining.fresh = false;
                if (!menu.address.empty()) menu.address.pop_back();
            }
            break;
        case SDLK_F11: {
            const bool full = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
            SDL_SetWindowFullscreen(window, !full);
            break;
        }
        default: break;
    }
}

// Back button / Esc on each screen (in a match the pause menu handles it).
void App::back() {
    menu_prev = 0xff;
    switch (mode) {
        case Mode::Title:
            if (title.row != TitleModel::Quit) {
                title.row = TitleModel::Quit;  // once more quits
            } else {
                menu.save(menu_file);
                quit = true;
            }
            break;
        case Mode::Menu:
            net.reset();  // hosting: closes the game
            mode = Mode::Title;
            break;
        case Mode::Lobby: back_to_title({}); break;
        case Mode::Browse:
            if (joining.keypad) {
                joining.keypad = false;
                break;
            }
            if (joining.dialog) {
                close_dialog();
                break;
            }
            browser.reset();
            status.clear();
            mode = Mode::Title;
            break;
        case Mode::SoundTest:
            if (sound) sound->stop_music();
            mode = Mode::Title;
            break;
        case Mode::Match: break;
    }
}

Inputs App::local_inputs() {
    Inputs in = paused ? Inputs{} : input->poll();
    if (swallow_bomb) {
        bool held = false;
        for (Input& v : in) {
            held = held || (v & in::Bomb);
            v &= static_cast<Input>(~in::Bomb);
        }
        swallow_bomb = held;
    }
    return in;
}

// Pause menu: the local match stands still; a network match runs on (this
// machine's players stand idle meanwhile).
void App::pause_tick(Input act) {
    const int rows = 2;
    if (act & in::Up) pause_row = (pause_row + rows - 1) % rows;
    if (act & in::Down) pause_row = (pause_row + 1) % rows;
    // (a pad's Start and Esc arrive here as Back; Enter is confirm)
    const bool resume = (act & btn::Back) || ((act & in::Bomb) && pause_row == 0);
    if (resume) {
        paused = false;
        swallow_bomb = true;
        return;
    }
    if (!(act & in::Bomb)) return;
    paused = false;
    if (net && !net->is_host()) {
        back_to_title("YOU LEFT THE GAME");
    } else {
        if (net) net->abort_match();
        end_match();
    }
}

void App::draw_pause() {
    const float cx = kScreenW / 2.0f;
    fill({cx - 120, 120, 240, 104}, {10, 14, 34, 230});
    text->draw_centered(cx, 132, "PAUSED", color::Yellow, 2);
    if (net) text->draw_centered(cx, 154, "THE GAME RUNS ON", color::Dim);
    const char* quit_label = !net ? "QUIT MATCH" : net->is_host() ? "END MATCH FOR ALL" : "LEAVE GAME";
    const char* labels[2] = {"CONTINUE", quit_label};
    for (int r = 0; r < 2; ++r) {
        const float y = 174.0f + static_cast<float>(r) * 20.0f;
        if (r == pause_row) fill({cx - 110, y - 5, 220, 18}, {60, 80, 140, 255});
        text->draw_centered(cx, y, labels[r], r == pause_row ? color::Yellow : color::White);
    }
}

void App::fill(SDL_FRect r, SDL_Color c) {
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(ren, &r);
}

void App::draw_bomber(int slot, int frame, float x, float y, int scale) {
    const auto& pp = map.player_palette();
    const SpriteGrid& bomber = map.grid(pp.at("sheet"), pp.at("group"));
    tex->draw_ex(bomber, frame, x, y, color::White, scale, player_palette_key(slot, false));
}

void App::draw() {
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    switch (mode) {
        case Mode::Title: draw_title(); break;
        case Mode::Menu: draw_menu(); break;
        case Mode::Lobby: draw_lobby(); break;
        case Mode::SoundTest: draw_sound_test(); break;
        case Mode::Browse: draw_browse(); break;
        case Mode::Match: {
            draw_match();
            if (paused) draw_pause();
            const float cx = kScreenW / 2.0f;
            if (stall_ticks > 20) {
                fill({cx - 120, 160, 240, 30}, {0, 0, 0, 190});
                text->draw_centered(cx, 171, "WAITING FOR OTHER PLAYERS", color::White);
            }
            if (desync_tick) {
                char line[48];
                std::snprintf(line, sizeof line, "DESYNC AT TICK %u", *desync_tick);
                fill({cx - 100, 336, 200, 18}, {0, 0, 0, 200});
                text->draw_centered(cx, 341, line, color::Red);
            }
            break;
        }
    }
    if (notice_ticks > 0) {
        const float w = Text::width(notice) + 20;
        fill({(kScreenW - w) / 2, 312, w, 20}, {0, 0, 0, 200});
        text->draw_centered(kScreenW / 2.0f, 318, notice, color::Yellow);
    }
}

void App::draw_match() {
    switch (match.phase) {
        case MatchPhase::Scoreboard: draw_scoreboard(); return;
        case MatchPhase::MatchOver:
        case MatchPhase::Finished:
            if (settings.rules.mode == GameMode::Coop) {
                draw_coop_end();
            } else {
                draw_champion();
            }
            return;
        default: break;
    }

    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    const ArenaLayout lay = ArenaLayout::following(match.game.arena, cam_x, cam_y);
    const bool coop = settings.rules.mode == GameMode::Coop;
    const int cheer = match.phase == MatchPhase::RoundOver && !coop ? match.round_winner : -1;
    std::uint8_t view = 0xff;  // every local player's power-ups; a client sees only its own
    if (net) {
        view = 0;
        for (int sl : net->local_slots()) view |= static_cast<std::uint8_t>(1u << sl);
    }
    const SDL_Rect clip{kViewX, kViewY, kViewW, kViewH};
    SDL_SetRenderClipRect(ren, &clip);
    renderer->draw(match.game, settings.rules, match.world, lay, cheer, view, settings.own_bomb_colors);
    SDL_SetRenderClipRect(ren, nullptr);
    draw_hud();

    const float cx = kScreenW / 2.0f;
    const float cy = scrolls_y(match.game.arena.h)
                         ? static_cast<float>(kViewY + kViewH / 2)
                         : static_cast<float>(lay.y) + static_cast<float>(match.game.arena.h * kTile) / 2.0f;
    char line[48];
    if (match.phase == MatchPhase::Countdown) {
        if (match.timer > kGoTicks) {
            fill({cx - 90, cy - 26, 180, 52}, {0, 0, 0, 170});
            if (coop) {
                std::snprintf(line, sizeof line, "STAGE %d-%d", match.world, stage_in_world(match.stage));
            } else {
                std::snprintf(line, sizeof line, "ROUND %d", match.round);
            }
            text->draw_centered(cx, cy - 18, line, color::Yellow, 2);
            text->draw_centered(cx, cy + 6, "READY?", color::White);
        } else {
            const SpriteGrid& go = map.grid("14", "go");
            tex->draw_ex(go, 0, cx - static_cast<float>(go.w), cy - static_cast<float>(go.h), color::White, 2);
        }
    } else if (match.phase == MatchPhase::RoundOver && coop) {
        fill({cx - 130, cy - 20, 260, 40}, {0, 0, 0, 170});
        text->draw_centered(cx, cy - 8, match.round_winner == 0 ? "STAGE CLEAR!" : "TEAM DOWN",
                            match.round_winner == 0 ? color::Yellow : color::Red, 2);
    } else if (match.phase == MatchPhase::RoundOver) {
        if (match.round_winner >= 0) {
            fill({cx - 130, cy - 20, 260, 40}, {0, 0, 0, 170});
            std::snprintf(line, sizeof line, "P%d %s WINS!", match.round_winner + 1,
                          player_names[static_cast<std::size_t>(match.round_winner)].c_str());
            text->draw_centered(cx, cy - 8, line, color::Yellow, 2);
        } else {
            const SpriteGrid& dg = map.grid("15", "text_draw_game");
            tex->draw_ex(dg, 0, cx - static_cast<float>(dg.w), cy - static_cast<float>(dg.h), color::White, 2);
        }
    }
}

void App::draw_hud() {
    // Fixed frame as wide as the view so the HUD does not move.
    constexpr float kCentreW = kViewW;
    constexpr float kSideX = (kScreenW - kCentreW) / 2;
    const GameState& g = match.game;
    char line[64];

    const SDL_FRect bar{kSideX, 6, kCentreW, kTopBarH - 12};
    fill(bar, {40, 60, 110, 255});
    const bool coop = settings.rules.mode == GameMode::Coop;
    if (coop && g.hurry) {
        if ((SDL_GetTicks() / 300) % 2) text->draw_centered(bar.x + bar.w / 2, bar.y + 10, "HURRY UP!", color::Red);
    } else if (g.sudden_death) {
        if ((SDL_GetTicks() / 300) % 2) text->draw_centered(bar.x + bar.w / 2, bar.y + 10, "SUDDEN DEATH", color::Red);
    } else if (settings.rules.time_limit_ticks > 0) {
        const int secs = std::max(0, (g.time_left + kTicksPerSecond - 1) / kTicksPerSecond);
        std::snprintf(line, sizeof line, "%d:%02d", secs / 60, secs % 60);
        text->draw_centered(bar.x + bar.w / 2, bar.y + 10, line, secs <= 10 ? color::Red : color::White, 1);
    }
    if (coop) {
        std::snprintf(line, sizeof line, "STAGE %d-%d", match.world, stage_in_world(match.stage));
        text->draw(bar.x + 8, bar.y + 4, line, color::Yellow);
        std::snprintf(line, sizeof line, "LIVES %d", match.lives + g.lives_won - g.lives_spent);
        text->draw(bar.x + 8, bar.y + 15, line, color::Dim);
        std::snprintf(line, sizeof line, "SCORE %d", match.score + g.score);
        text->draw(bar.x + bar.w - 8 - Text::width(line), bar.y + 4, line, color::Yellow);
        const int left = monsters_left(g);
        if (const int warm = exit_warmth(); warm >= 0) {
            // warmer / colder: four segments, lit up to how close (the last blinks)
            static constexpr SDL_Color kHeat[] = {
                {80, 150, 255, 255}, {250, 210, 60, 255}, {255, 130, 30, 255}, {255, 50, 40, 255}};
            constexpr float kSegW = 10, kStep = 12;
            const float seg_x = bar.x + bar.w - 8 - 3 * kStep - kSegW;
            for (int i = 0; i < 4; ++i) {
                const bool lit = i <= warm && (warm < 3 || (SDL_GetTicks() / 150) % 2 || i < 3);
                fill({seg_x + static_cast<float>(i) * kStep, bar.y + 16, kSegW, 6},
                     lit ? kHeat[i] : SDL_Color{25, 35, 70, 255});
            }
        } else {
            std::snprintf(line, sizeof line, left ? "MONSTERS %d" : "TO THE EXIT", left);
            text->draw(bar.x + bar.w - 8 - Text::width(line), bar.y + 15, line, left ? color::Dim : color::Green);
        }
    } else {
        std::snprintf(line, sizeof line, "ROUND %d", match.round);
        text->draw(bar.x + 8, bar.y + 10, line, color::Dim);
        std::snprintf(line, sizeof line, "FIRST TO %d", settings.wins_needed);
        text->draw(bar.x + bar.w - 8 - Text::width(line), bar.y + 10, line, color::Dim);
    }

    const SpriteGrid& trophy = map.grid("15", "trophy");
    const float panel_w = kSideX - 12;
    const float panel_h = (kScreenH - 12.0f) / 4.0f;
    for (int s = 0; s < kMaxPlayers; ++s) {
        const Player& p = g.players[static_cast<std::size_t>(s)];
        const float px = s >= 4 ? kScreenW - kSideX + 6 : 6.0f;
        const float py = 6.0f + static_cast<float>(s % 4) * panel_h;
        const bool present = p.state != PlayerState::Absent;
        fill({px, py, panel_w, panel_h - 6}, present ? SDL_Color{40, 60, 110, 255} : SDL_Color{30, 34, 60, 255});
        if (!present) {
            if (coop && (settings.players & (1u << s))) {  // out of lives
                draw_bomber(s, 19, px + 4, py + 4);
                text->draw(px + 32, py + 6, "OUT", color::Red);
            }
            continue;
        }

        const bool dead = p.state == PlayerState::Dead || p.state == PlayerState::Dying;
        draw_bomber(s, dead ? 19 : 0, px + 4, py + 4);
        std::snprintf(line, sizeof line, "P%d", s + 1);
        text->draw(px + 32, py + 6, line, color::Yellow);
        text->draw(px + 32, py + 16, player_names[static_cast<std::size_t>(s)].substr(0, 7));

        // wins: small trophies, or a count when they do not fit
        const int wins = match.wins[static_cast<std::size_t>(s)];
        if (coop) {
            // no wins in co-op
        } else if (settings.wins_needed <= 4) {
            for (int w = 0; w < settings.wins_needed; ++w)
                tex->draw_ex(trophy, 0, px + 4 + static_cast<float>(w) * 18, py + 30,
                             w < wins ? color::White : SDL_Color{50, 55, 80, 255});
        } else {
            std::snprintf(line, sizeof line, "WINS %d/%d", wins, settings.wins_needed);
            text->draw(px + 4, py + 36, line, color::Yellow);
        }

        if (dead) {
            text->draw(px + 4, py + 56, "DEAD", color::Red);
            const std::vector<int> mine = local_slots();
            const bool standing = std::any_of(g.players.begin(), g.players.end(),
                                              [](const Player& q) { return q.state == PlayerState::Alive; });
            if (g.phase == Phase::Playing && standing && std::find(mine.begin(), mine.end(), s) != mine.end()) {
                switch (respawn_state(g, settings.rules)) {  // how this machine's fallen come back
                    case Respawn::Off: break;
                    case Respawn::NoTime: text->draw(px + 4, py + 67, "NO TIME", color::Dim); break;
                    case Respawn::NoLives: text->draw(px + 4, py + 67, "NO LIVES", color::Dim); break;
                    case Respawn::Ready:
                        if ((SDL_GetTicks() / 400) % 3 == 2) break;
                        text->draw(px + 4, py + 67, "PRESS BOMB", color::Green);
                        if (settings.rules.coop_lives_per_player) {
                            text->draw(px + 40, py + 56, "1 LIFE", color::Yellow);
                        } else if (settings.rules.time_limit_ticks > 0) {
                            std::snprintf(line, sizeof line, "-%dS", settings.rules.coop_respawn_ticks / kTicksPerSecond);
                            text->draw(px + 40, py + 56, line, color::Yellow);
                        }
                        break;
                }
            }
            continue;
        }
        std::snprintf(line, sizeof line, "B%d F%d S%d", p.bombs, p.range, p.speed_steps);
        text->draw(px + 4, py + 56, line);
        if (coop) {  // what the player carries, as icons
            const SpriteGrid& icons = map.grid("01", "powerups");
            float ix = px + 4;
            auto icon = [&](bool has, const char* name) {
                if (!has) return;
                tex->draw(icons, icons.index_of(name), ix, py + 65);
                ix += 18;
            };
            icon(p.shield, "heart");
            icon(p.flame_pass, "bonus_09");
            icon(p.kick, "remote");
            icon(p.curse != Curse::None, "skull");
        } else {
            std::string status = p.kick ? "KICK " : "";
            if (p.curse != Curse::None) status += "CURSE";
            text->draw(px + 4, py + 66, status, color::Green);
        }
        if (p.invuln) {
            // shield seconds left beside the player number; red and blinking for the last three
            const int secs = (p.invuln + kTicksPerSecond - 1) / kTicksPerSecond;
            std::snprintf(line, sizeof line, "SH%d", secs);
            const bool warn = secs <= 3;
            if (!warn || (match.game.tick / 8) % 2 == 0)
                text->draw(px + panel_w - 4 - Text::width(line), py + 6, line, warn ? color::Red : color::Green);
        }
    }
}

void App::draw_scoreboard() {
    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    char line[64];
    std::snprintf(line, sizeof line, "AFTER ROUND %d", match.round);
    text->draw_centered(kScreenW / 2.0f, 16, line, color::Yellow, 2);
    std::snprintf(line, sizeof line, "FIRST TO %d WINS", settings.wins_needed);
    text->draw_centered(kScreenW / 2.0f, 40, line, color::Dim);

    const SpriteGrid& trophy = map.grid("15", "trophy");
    int row = 0;
    for (int s = 0; s < kMaxPlayers; ++s) {
        if (!(settings.players & (1u << s))) continue;
        const float x = row < 4 ? 32.0f : 332.0f;
        const float y = 64.0f + static_cast<float>(row % 4) * 66.0f;
        ++row;
        const bool won = s == match.round_winner;
        fill({x, y, 276, 58}, won ? SDL_Color{70, 90, 150, 255} : SDL_Color{34, 44, 84, 255});
        const int frame = won ? 13 + static_cast<int>((SDL_GetTicks() / 200) % 2) : 0;
        draw_bomber(s, frame, x + 4, y + 6, 2);
        std::snprintf(line, sizeof line, "P%d %s", s + 1, player_names[static_cast<std::size_t>(s)].c_str());
        text->draw(x + 56, y + 6, line, color::Yellow);
        const int wins = match.wins[static_cast<std::size_t>(s)];
        if (settings.wins_needed <= 9) {
            for (int w = 0; w < settings.wins_needed; ++w)
                tex->draw_ex(trophy, 0, x + 56 + static_cast<float>(w) * 18, y + 24,
                             w < wins ? color::White : SDL_Color{50, 55, 80, 255});
        }
    }
    if (match.round_winner < 0) text->draw_centered(kScreenW / 2.0f, 330, "DRAW - NOBODY SCORES", color::Dim);
    if (match.timer >= kScoreboardMinTicks && (SDL_GetTicks() / 400) % 2)
        text->draw_centered(kScreenW / 2.0f, 344, "PRESS BOMB TO CONTINUE", color::White);
}

void App::draw_coop_end() {
    draw_castle();
    const float cx = kScreenW / 2.0f;
    const bool won = match.champion == 0;
    fill({cx - 220, 40, 440, 260}, {16, 22, 48, 210});
    text->draw_centered(cx, 60, won ? "ALL STAGES CLEARED!" : "GAME OVER", won ? color::Yellow : color::Red, 3);
    char line[64];
    std::snprintf(line, sizeof line, "REACHED STAGE %d-%d", match.world, stage_in_world(match.stage));
    text->draw_centered(cx, 110, line, color::White, 2);
    std::snprintf(line, sizeof line, "TEAM SCORE %d", match.score);
    text->draw_centered(cx, 140, line, color::Yellow, 2);
    int n = 0;
    for (int s = 0; s < kMaxPlayers; ++s) n += (settings.players >> s) & 1;
    float x = cx - static_cast<float>(n) * 18.0f;
    const int frame = won ? 13 + static_cast<int>((SDL_GetTicks() / 250) % 2) : 19;
    for (int s = 0; s < kMaxPlayers; ++s) {
        if (!(settings.players & (1u << s))) continue;
        draw_bomber(s, frame, x, 190, 2);
        x += 36;
    }
    if (match.timer >= kMatchOverMinTicks && (SDL_GetTicks() / 400) % 2)
        text->draw_centered(cx, 336, "PRESS BOMB", color::White);
}

void App::draw_champion() {
    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    const float cx = kScreenW / 2.0f;
    const SpriteGrid& very = map.grid("15", "text_very_good");
    const SpriteGrid& you = map.grid("15", "text_you_are_the");
    const SpriteGrid& champ = map.grid("15", "text_bomber_champ");
    const SpriteGrid& hand = map.grid("15", "victory_hand");
    tex->draw_ex(very, 0, cx - static_cast<float>(very.w), 20, color::White, 2);
    tex->draw_ex(you, 0, cx - static_cast<float>(you.w), 60, color::White, 2);
    tex->draw_ex(champ, 0, cx - static_cast<float>(champ.w), 100, color::White, 2);

    const int c = std::max(match.champion, 0);
    const int frame = 13 + static_cast<int>((SDL_GetTicks() / 250) % 2);
    draw_bomber(c, frame, cx - 46, 150, 4);
    tex->draw_ex(hand, 0, cx - 150, 190, color::White, 2);
    tex->draw_ex(hand, 0, cx + 104, 190, color::White, 2);
    char line[48];
    std::snprintf(line, sizeof line, "PLAYER %d  %s", c + 1, player_names[static_cast<std::size_t>(c)].c_str());
    text->draw_centered(cx, 252, line, color::Yellow, 2);
    if (match.timer >= kMatchOverMinTicks && (SDL_GetTicks() / 400) % 2)
        text->draw_centered(cx, 336, "PRESS BOMB", color::White);
}

}  // namespace md
