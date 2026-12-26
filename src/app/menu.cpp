#include <algorithm>
#include <cstdio>
#include <fstream>

#include <nlohmann/json.hpp>

#include "app/app.hpp"

namespace md {

namespace {
constexpr Item kToggleItems[6] = {Item::Fire, Item::Bomb, Item::Speed, Item::Kick, Item::Invuln, Item::Curse};
constexpr int kRepeatDelay = 18, kRepeatEvery = 5;

int wrap(int v, int n) { return ((v % n) + n) % n; }

constexpr const char* kWorldNames[kWorlds] = {"STONE MAZE",    "ROCKS",        "RIVER",       "FOREST",
                                              "MOUNTAINS",     "GROUND FLOOR", "FIRST FLOOR", "CASTLE ROOF"};
constexpr const char* kKindIcons[6] = {"fire", "bomb", "speed", "remote", "heart", "skull"};
}  // namespace

const char* MenuModel::row_label(int row) const {
    switch (row) {
        case Mode: return "GAME";
        case Pace: return "GAME SPEED";
        case BombColor: return "BOMB COLOR";
        case Wins: return coop ? "TEAM LIVES" : "WINS TO WIN";
        case LivesRule: return "LIFE LOST";
        case Respawn: return "RESPAWN";
        case World: return coop ? "START WORLD" : "WORLD";
        case ArenaSize: return "ARENA";
        case Time: return "TIME LIMIT";
        case TimeUp: return coop ? "FRIENDLY FIRE" : "AT TIME UP";
        case Items: return "POWER-UPS";
        case Fire: return "FIRE";
        case Bomb: return "BOMB";
        case Speed: return "SPEED";
        case Kick: return "KICK";
        case Shield: return "SHIELD";
        case Curse: return "CURSE";
        case Start: return coop ? "START CO-OP" : "START BATTLE";
        default: return "";
    }
}

std::string MenuModel::value_text(int r) const {
    char buf[32];
    switch (r) {
        case Mode: return coop ? "CO-OP" : "BATTLE";
        case Pace: return fast ? "FAST" : "NORMAL";
        case BombColor: return own_bomb_colors ? "OWN" : "BLACK";
        case Wins: return std::to_string(coop ? lives : wins);
        case LivesRule: return lives_per_player ? "EACH DEATH" : "ALL DOWN";
        case Respawn:
            if (respawn == 0) return "OFF";
            if (lives_per_player) return "FOR 1 LIFE";
            return "FOR " + std::to_string(kRespawnCosts[static_cast<std::size_t>(respawn)]) + " SEC";
        case World: {
            const int w = coop ? std::max(world, 1) : world;  // co-op starts at 1 rather than at random
            return w == 0 ? "RANDOM" : std::to_string(w) + " " + kWorldNames[w - 1];
        }
        case ArenaSize: {
            if (arena < 0) {
                const char* name = arena == -2 ? "AUTO LARGE" : arena == -3 ? "AUTO NOSCROLL" : "AUTO";
                // battle: the size for the players here (a network game may have more)
                if (coop) return name;
                const ArenaParams p = sized_for({}, kRoomPerPlayer * players, arena == -2, arena == -3);
                std::snprintf(buf, sizeof buf, "%s %dx%d", name, p.w, p.h);
                return buf;
            }
            auto [w, h] = kArenaSizes[static_cast<std::size_t>(arena)];
            std::snprintf(buf, sizeof buf, "%dx%d", w, h);
            return buf;
        }
        case Time: {
            int t = kTimes[static_cast<std::size_t>(time)];
            if (t == 0) return "NONE";
            std::snprintf(buf, sizeof buf, "%d:%02d", t / 60, t % 60);
            return buf;
        }
        case TimeUp:
            if (coop) return friendly_fire ? "ON" : "OFF";
            return kTimes[static_cast<std::size_t>(time)] == 0 ? "-" : (sudden_death ? "SUDDEN DEATH" : "DRAW");
        case Items:
            if (coop) return items == 0 ? "STAGE BONUS" : "BONUS + " + std::to_string(items);
            return kItemFrequencies[static_cast<std::size_t>(items)];
        case Fire:
        case Bomb:
        case Speed:
        case Kick:
        case Shield:
        case Curse: return enabled[static_cast<std::size_t>(r - Fire)] ? "ON" : "OFF";
        default: return "";
    }
}

void MenuModel::move(int d) {
    const bool from_kinds = is_kind(row);
    do row = wrap(row + d, RowCount);
    while (!shown(row) || (from_kinds && is_kind(row)));
    if (is_kind(row)) row = Fire + kind;
}

void MenuModel::confirm() {
    if (is_kind(row)) {
        enabled[static_cast<std::size_t>(row - Fire)] = !enabled[static_cast<std::size_t>(row - Fire)];
    } else if (row == Respawn) {  // off, or on at the usual price
        respawn = respawn ? 0 : kRespawnDefault;
    } else if (row == Mode || row == TimeUp || row == Pace || row == BombColor || row == LivesRule) {
        change(1);
    } else {
        row = Start;
    }
}

std::array<std::string, 3> MenuModel::help() const {
    switch (row) {
        case Mode:
            if (coop) return {"THE TEAM AGAINST MONSTERS:", "FOUR STAGES IN EACH OF 8 WORLDS."};
            return {"EVERYONE AGAINST EVERYONE.", "THE LAST ONE STANDING WINS."};
        case World:
            if (coop) return {"LATER WORLDS START WITH THE FIRE,", "BOMBS AND SPEED FOUND BEFORE THEM."};
            return {"HOW THE ARENA LOOKS."};
        case ArenaSize:
            if (arena == -3) return {"SIZED FOR THE PLAYERS, NEVER", "LARGER THAN THE SCREEN."};
            if (arena == -2) return {"TWICE THE ROOM OF AUTO.", "LARGE ARENAS SCROLL."};
            if (arena == -1) return {"SIZED FOR THE PLAYERS. SCROLLS", "ONLY WHEN THEY NEED MORE ROOM."};
            if (const auto& [w, h] = kArenaSizes[static_cast<std::size_t>(arena)]; scrolls_x(w) || scrolls_y(h))
                return {"ALWAYS THIS SIZE.", "LARGER THAN THE SCREEN: SCROLLS."};
            return {"ALWAYS THIS SIZE."};
        case Pace:
            return fast ? std::array<std::string, 3>{"A THIRD FASTER THAN NORMAL,", coop ? "MONSTERS TOO." : ""}
                        : std::array<std::string, 3>{"THE CLASSIC SPEED."};
        case Time:
            if (coop) return {"FOR EACH STAGE. WHEN IT RUNS OUT,", "FAST COINS COME AFTER YOU."};
            return {"FOR EACH ROUND."};
        case BombColor:
            return own_bomb_colors ? std::array<std::string, 3>{"BOMBS IN THEIR OWNER'S COLOR."}
                                   : std::array<std::string, 3>{"ALL BOMBS LOOK THE SAME."};
        case Wins:
            if (coop) return {"WITH NONE LEFT, THE NEXT LOSS", "ENDS THE GAME."};
            return {"ROUNDS TO WIN THE MATCH."};
        case LivesRule:
            if (lives_per_player) return {"EACH FALLEN PLAYER COSTS A LIFE", "TO COME BACK NEXT STAGE."};
            return {"A LIFE IS LOST ONLY WHEN THE WHOLE", "TEAM FALLS. ONE SURVIVOR TAKES", "EVERYONE TO THE NEXT STAGE."};
        case Respawn:
            if (respawn == 0) return {"THE FALLEN WAIT FOR THE NEXT STAGE."};
            if (lives_per_player) return {"THE FALLEN PRESS BOMB TO COME BACK", "BESIDE A TEAMMATE, FOR A TEAM LIFE."};
            if (kTimes[static_cast<std::size_t>(time)] == 0)
                return {"THE FALLEN PRESS BOMB TO COME BACK", "BESIDE A TEAMMATE. FREE, AS THERE", "IS NO TIME LIMIT."};
            return {"THE FALLEN PRESS BOMB TO COME BACK", "BESIDE A TEAMMATE. IT TAKES THIS", "MUCH OFF THE STAGE'S TIME."};
        case TimeUp:
            if (coop) return friendly_fire ? std::array<std::string, 3>{"FLAMES HURT PLAYERS TOO."}
                                           : std::array<std::string, 3>{"FLAMES HURT ONLY MONSTERS."};
            return sudden_death ? std::array<std::string, 3>{"BLOCKS CLOSE IN UNTIL ONE", "PLAYER IS LEFT."}
                                : std::array<std::string, 3>{"NOBODY WINS THE ROUND."};
        case Items:
            if (coop) return {"EACH STAGE HIDES ITS OWN POWER-UP", "AND THIS MANY RANDOM ONES."};
            return {"HOW OFTEN BRICKS HIDE ONE."};
        case Fire:
        case Bomb:
        case Speed:
        case Kick:
        case Shield:
        case Curse: {
            static constexpr const char* kWhat[6] = {"LONGER FLAMES.",          "ONE MORE BOMB AT A TIME.",
                                                     "WALK FASTER.",            "WALK INTO BOMBS TO KICK THEM.",
                                                     "PROTECTS FOR 10 SECONDS.", "BAD LUCK. TOUCH SOMEONE TO SHARE."};
            const auto k = static_cast<std::size_t>(row - Fire);
            const char* what = coop && row == Shield ? "TAKES ONE HIT FOR YOU." : kWhat[k];
            return {std::string(row_label(row)) + (enabled[k] ? ": ON" : ": OFF"), what,
                    coop ? "ONLY FOR THE RANDOM ONES." : ""};
        }
        case Start: return {"OTHERS AT THIS COMPUTER JOIN WITH", "THEIR BOMB BUTTON."};
        default: return {};
    }
}

void MenuModel::change(int d) {
    if (is_kind(row)) {  // along the icons; the bomb button switches one
        kind = wrap(row - Fire + d, 6);
        row = Fire + kind;
        return;
    }
    switch (row) {
        case Mode: coop = !coop; break;
        case Pace: fast = !fast; break;
        case BombColor: own_bomb_colors = !own_bomb_colors; break;
        case LivesRule: lives_per_player = !lives_per_player; break;
        case Respawn:
            if (lives_per_player) {
                respawn = respawn ? 0 : kRespawnDefault;
            } else {
                respawn = std::clamp(respawn + d, 0, static_cast<int>(kRespawnCosts.size()) - 1);
            }
            break;
        case Wins:
            if (coop) {
                lives = std::clamp(lives + d, 0, 9);
            } else {
                wins = std::clamp(wins + d, 1, 9);
            }
            break;
        case World: world = coop ? wrap(std::max(world, 1) - 1 + d, 8) + 1 : wrap(world + d, 9); break;  // 0 = random
        case ArenaSize: {
            // shown in order: AUTO NOSCROLL, AUTO, AUTO LARGE, then the sizes
            auto pos = [](int a) { return a == -3 ? 0 : a == -1 ? 1 : a == -2 ? 2 : a + 3; };
            const int p = std::clamp(pos(arena) + d, 0, static_cast<int>(kArenaSizes.size()) + 2);
            arena = p == 0 ? -3 : p == 1 ? -1 : p == 2 ? -2 : p - 3;
            break;
        }
        case Time: time = std::clamp(time + d, 0, static_cast<int>(kTimes.size()) - 1); break;
        case TimeUp:
            if (coop) {
                friendly_fire = !friendly_fire;
            } else {
                sudden_death = !sudden_death;
            }
            break;
        case Items: items = std::clamp(items + d, 0, static_cast<int>(kItemFrequencies.size()) - 1); break;
        default: break;
    }
}

MatchSettings MenuModel::to_settings(const Rules& base, std::uint64_t seed) const {
    MatchSettings s;
    s.rules = base;
    auto [w, h] = kArenaSizes[static_cast<std::size_t>(std::max(arena, 0))];
    s.rules.arena.w = w;
    s.rules.arena.h = h;
    s.rules.arena.auto_size = arena < 0;
    s.rules.arena.auto_large = arena == -2;
    s.rules.arena.auto_fit = arena == -3;
    s.rules.arena = sanitize(s.rules.arena);
    s.rules.time_limit_ticks = kTimes[static_cast<std::size_t>(time)] * kTicksPerSecond;
    s.rules.sudden_death = sudden_death;
    s.rules.drop_permille = kItemPermille[static_cast<std::size_t>(items)];
    s.rules.enabled_items = 0;
    for (Item i : {Item::Life, Item::FlamePass, Item::Revive})  // co-op only, no menu toggle
        s.rules.enabled_items |= base.enabled_items & static_cast<std::uint16_t>(1u << static_cast<int>(i));
    for (std::size_t i = 0; i < enabled.size(); ++i)
        if (enabled[i]) s.rules.enabled_items |= static_cast<std::uint16_t>(1u << static_cast<int>(kToggleItems[i]));
    s.rules.mode = coop ? GameMode::Coop : GameMode::Battle;
    if (coop) {
        s.rules.start_range = base.coop_start_range;
        s.rules.speed_step = base.coop_speed_step;
    }
    s.rules.friendly_fire = friendly_fire;
    s.rules.speed_percent = fast ? 100 : 75;
    s.own_bomb_colors = own_bomb_colors;
    s.rules.coop_extra_items = items;  // co-op: NONE..HIGH reads as 0..3 random power-ups per stage
    s.team_lives = lives;
    s.rules.coop_lives_per_player = lives_per_player;
    s.rules.coop_respawn = respawn > 0;
    s.rules.coop_respawn_ticks = kRespawnCosts[static_cast<std::size_t>(respawn)] * kTicksPerSecond;
    s.wins_needed = wins;
    s.world = world;
    s.players = static_cast<std::uint8_t>((1u << players) - 1u);
    s.seed = seed;
    return s;
}

std::vector<std::uint8_t> MenuModel::lobby_blob() const {
    std::vector<std::uint8_t> b{static_cast<std::uint8_t>(wins),  static_cast<std::uint8_t>(world),
                                static_cast<std::uint8_t>(arena + 3), static_cast<std::uint8_t>(time),
                                static_cast<std::uint8_t>(sudden_death), static_cast<std::uint8_t>(items)};
    for (bool e : enabled) b.push_back(e);
    b.push_back(coop);
    b.push_back(static_cast<std::uint8_t>(lives));
    b.push_back(friendly_fire);
    b.push_back(fast);
    b.push_back(own_bomb_colors);
    b.push_back(lives_per_player);
    b.push_back(static_cast<std::uint8_t>(respawn));
    return b;
}

void MenuModel::apply_lobby_blob(const std::vector<std::uint8_t>& b) {
    if (b.size() < 9 + enabled.size()) return;
    wins = std::clamp<int>(b[0], 1, 9);
    world = std::clamp<int>(b[1], 0, 8);
    arena = std::clamp<int>(b[2] - 3, -3, static_cast<int>(kArenaSizes.size()) - 1);
    time = std::clamp<int>(b[3], 0, static_cast<int>(kTimes.size()) - 1);
    sudden_death = b[4] != 0;
    items = std::clamp<int>(b[5], 0, static_cast<int>(kItemFrequencies.size()) - 1);
    for (std::size_t i = 0; i < enabled.size(); ++i) enabled[i] = b[6 + i] != 0;
    coop = b[6 + enabled.size()] != 0;
    lives = std::clamp<int>(b[7 + enabled.size()], 0, 9);
    friendly_fire = b[8 + enabled.size()] != 0;
    if (b.size() > 9 + enabled.size()) fast = b[9 + enabled.size()] != 0;
    if (b.size() > 10 + enabled.size()) own_bomb_colors = b[10 + enabled.size()] != 0;
    if (b.size() > 11 + enabled.size()) lives_per_player = b[11 + enabled.size()] != 0;
    if (b.size() > 12 + enabled.size())
        respawn = std::clamp<int>(b[12 + enabled.size()], 0, static_cast<int>(kRespawnCosts.size()) - 1);
}

void MenuModel::load(const std::filesystem::path& file) {
    std::ifstream f(file);
    if (!f) return;
    try {
        auto j = nlohmann::json::parse(f);
        players = std::clamp(j.value("players", players), 1, kMaxPlayers);
        wins = std::clamp(j.value("wins", wins), 1, 9);
        world = std::clamp(j.value("world", world), 0, 8);
        // "arena_size" (-1 = AUTO) replaced "arena", so older settings start on AUTO
        arena = std::clamp(j.value("arena_size", arena), -3, static_cast<int>(kArenaSizes.size()) - 1);
        time = std::clamp(j.value("time", time), 0, static_cast<int>(kTimes.size()) - 1);
        items = std::clamp(j.value("items", items), 0, static_cast<int>(kItemFrequencies.size()) - 1);
        sudden_death = j.value("sudden_death", sudden_death);
        coop = j.value("coop", coop);
        lives = std::clamp(j.value("lives", lives), 0, 9);
        lives_per_player = j.value("lives_per_player", lives_per_player);
        respawn = std::clamp(j.value("respawn", respawn), 0, static_cast<int>(kRespawnCosts.size()) - 1);
        friendly_fire = j.value("friendly_fire", friendly_fire);
        fast = j.value("fast", fast);
        own_bomb_colors = j.value("own_bomb_colors", own_bomb_colors);
        address = j.value("address", address);
        music_volume = std::clamp(j.value("music_volume", music_volume), 0, 10);
        effects_volume = std::clamp(j.value("effects_volume", effects_volume), 0, 10);
        if (j.contains("enabled")) {
            auto e = j["enabled"].get<std::vector<bool>>();
            for (std::size_t i = 0; i < enabled.size() && i < e.size(); ++i) enabled[i] = e[i];
        }
    } catch (const nlohmann::json::exception&) {
        // a broken settings file just means defaults
    }
}

void MenuModel::save(const std::filesystem::path& file) const {
    nlohmann::json j = {{"players", players}, {"wins", wins},   {"world", world},
                        {"arena_size", arena},     {"time", time},   {"items", items},     {"sudden_death", sudden_death},
                        {"coop", coop},       {"lives", lives}, {"lives_per_player", lives_per_player}, {"respawn", respawn}, {"friendly_fire", friendly_fire},
                        {"fast", fast},
                        {"own_bomb_colors", own_bomb_colors},
                        {"address", address},
                        {"music_volume", music_volume},
                        {"effects_volume", effects_volume},
                        {"enabled", std::vector<bool>(enabled.begin(), enabled.end())}};
    std::ofstream(file) << j.dump(2);
}

Input App::nav(Input any) {
    const Input pressed = any & static_cast<Input>(~menu_prev);
    const Input dirs = in::Up | in::Down | in::Left | in::Right;
    Input act = pressed;
    if ((any & dirs) && (any & dirs) == (menu_prev & dirs)) {
        if (++menu_repeat >= kRepeatDelay && (menu_repeat - kRepeatDelay) % kRepeatEvery == 0) act |= any & dirs;
    } else {
        menu_repeat = 0;
    }
    menu_prev = any;
    return act;
}

void App::menu_tick() {
    const Input act = nav(input->poll_menu(true, true));
    seat_tick();
    if (act & btn::Back) {
        back();
        return;
    }
    if (act & in::Up) menu.move(-1);
    if (act & in::Down) menu.move(+1);
    if (act & in::Left) menu.change(-1);
    if (act & in::Right) menu.change(+1);
    // a gamepad's Start begins from any row; Enter (Start and confirm) confirms like a bomb key
    const bool pad_start = (act & btn::Start) && !(act & in::Bomb);
    if (act & in::Bomb || pad_start) {
        if (menu.row == MenuModel::Start || pad_start) {
            menu.save(menu_file);
            start_match(SDL_GetTicksNS() ^ 0x9e3779b97f4a7c15ULL);
            return;
        }
        menu.confirm();
    }
    if (net) {
        net->set_local_players(menu.players);
        net->set_lobby_blob(menu.lobby_blob());
        if (autostart) {
            int total = 0;
            for (const auto& p : net->peers()) total += p.local_players;
            if (total >= *autostart) start_match(SDL_GetTicksNS());
        }
    }
}

// The settings in groups, with the selected one explained below; a guest sees
// the host's, without the cursor.
void App::draw_settings(const MenuModel& m, bool editing) {
    constexpr float kX = 24, kY = 44, kW = 300, kH = 290, kStep = 15, kGap = 6;
    fill({kX, kY, kW, kH}, {34, 44, 84, 255});
    float y = kY + 10;
    for (int r = 0; r < MenuModel::RowCount; ++r) {
        if (!m.shown(r) || (r == MenuModel::Start && !editing)) continue;
        if (r == MenuModel::World || r == MenuModel::Wins || r == MenuModel::Items || r == MenuModel::Start) y += kGap;
        const bool sel = editing && (r == m.row || (r == MenuModel::Fire && MenuModel::is_kind(m.row)));
        if (r == MenuModel::Fire) {  // which power-ups are in, as icons
            const SpriteGrid& icons = map.grid("01", "powerups");
            if (sel) fill({kX + 4, y - 4, kW - 8, 24}, {60, 80, 140, 255});
            text->draw(kX + 16, y + 4, "KINDS", sel ? color::Yellow : color::Dim);
            const bool none = m.items == 0;
            for (int k = 0; k < 6; ++k) {
                const float ix = kX + kW - 16 - static_cast<float>(6 - k) * 24 + 8;
                if (sel && r + k == m.row) fill({ix - 2, y - 2, 20, 20}, color::Yellow);
                const bool on = m.enabled[static_cast<std::size_t>(k)] && !none;
                tex->draw_ex(icons, icons.index_of(kKindIcons[k]), ix, y,
                             on ? color::White : SDL_Color{60, 60, 80, 255});
            }
            y += 24;
            r = MenuModel::Curse;
            continue;
        }
        if (sel) fill({kX + 4, y - 4, kW - 8, kStep}, {60, 80, 140, 255});
        const char* label = m.row_label(r);
        if (r == MenuModel::Start) {
            text->draw_centered(kX + kW / 2, y, label, sel ? color::Yellow : color::White);
            y += kStep;
            continue;
        }
        text->draw(kX + 16, y, label, sel ? color::Yellow : color::White);
        std::string v = m.value_text(r);
        const SDL_Color vc = v == "OFF" ? color::Red : v == "ON" ? color::Green : color::White;
        if (sel) v = "< " + v + " >";
        text->draw(kX + kW - 16 - Text::width(v), y, v, sel ? color::Yellow : vc);
        y += kStep;
    }
    if (!editing) return;
    fill({kX + 8, kY + kH - 45, kW - 16, 1}, {70, 85, 140, 255});
    float hy = kY + kH - 37;
    for (const std::string& h : m.help()) {
        text->draw(kX + 12, hy, h, color::Dim);
        hy += 11;
    }
}

void App::draw_menu() {
    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    const char* title = net ? (menu.coop ? "HOST NETWORK CO-OP" : "HOST NETWORK BATTLE")
                            : (menu.coop ? "CO-OP SETUP" : "BATTLE SETUP");
    text->draw_centered(kScreenW / 2.0f, 14, title, color::Yellow, 2);

    draw_settings(menu, true);
    draw_slots(340, 44, 276, 290);

    if (net) {
        char line[64];
        std::snprintf(line, sizeof line, "HOSTING ON PORT %u   START BEGINS   BACK CLOSES THE GAME", port);
        text->draw_centered(kScreenW / 2.0f, 342, line, color::Dim);
    } else {
        text->draw_centered(kScreenW / 2.0f, 342, MenuModel::is_kind(menu.row) ? "LEFT/RIGHT SELECT   BOMB SWITCHES ON OR OFF   B / ESC BACK"
                                                             : "UP/DOWN SELECT   LEFT/RIGHT CHANGE   START BEGINS   B / ESC BACK",
                            color::Dim);
    }
}

}  // namespace md
