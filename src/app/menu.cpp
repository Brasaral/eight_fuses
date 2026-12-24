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
}  // namespace

const char* MenuModel::row_label(int row) const {
    switch (row) {
        case Mode: return "GAME";
        case Pace: return "GAME SPEED";
        case BombColor: return "BOMB COLOR";
        case Wins: return coop ? "TEAM LIVES" : "WINS TO WIN";
        case LivesRule: return "LIFE LOST";
        case World: return coop ? "START WORLD" : "WORLD";
        case ArenaSize: return "ARENA";
        case Time: return "TIME LIMIT";
        case TimeUp: return coop ? "FRIENDLY FIRE" : "AT TIME UP";
        case Items: return "POWER-UPS";
        case Fire: return "  FIRE";
        case Bomb: return "  BOMB";
        case Speed: return "  SPEED";
        case Kick: return "  KICK";
        case Shield: return "  SHIELD";
        case Curse: return "  CURSE";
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
        case World: return world == 0 ? (coop ? "1" : "RANDOM") : std::to_string(world);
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

void MenuModel::change(int d) {
    switch (row) {
        case Mode: coop = !coop; break;
        case Pace: fast = !fast; break;
        case BombColor: own_bomb_colors = !own_bomb_colors; break;
        case LivesRule: lives_per_player = !lives_per_player; break;
        case Wins:
            if (coop) {
                lives = std::clamp(lives + d, 0, 9);
            } else {
                wins = std::clamp(wins + d, 1, 9);
            }
            break;
        case World: world = wrap(world + d, 9); break;  // 0 = random, 1..8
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
        case Fire:
        case Bomb:
        case Speed:
        case Kick:
        case Shield:
        case Curse: enabled[static_cast<std::size_t>(row - Fire)] = !enabled[static_cast<std::size_t>(row - Fire)]; break;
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
                        {"coop", coop},       {"lives", lives}, {"lives_per_player", lives_per_player}, {"friendly_fire", friendly_fire},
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
    for (const int d : {-1, 1})
        if (act & (d < 0 ? in::Up : in::Down))
            do menu.row = wrap(menu.row + d, MenuModel::RowCount);
            while (!menu.shown(menu.row));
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
        if (menu.row >= MenuModel::Fire || menu.row == MenuModel::Mode || menu.row == MenuModel::TimeUp ||
            menu.row == MenuModel::Pace || menu.row == MenuModel::BombColor || menu.row == MenuModel::LivesRule) {
            menu.change(1);
        } else {
            menu.row = MenuModel::Start;
        }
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

void App::draw_menu() {
    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    const char* title = net ? (menu.coop ? "HOST NETWORK CO-OP" : "HOST NETWORK BATTLE")
                            : (menu.coop ? "CO-OP SETUP" : "BATTLE SETUP");
    text->draw_centered(kScreenW / 2.0f, 14, title, color::Yellow, 2);

    // settings
    fill({24, 44, 300, 290}, {34, 44, 84, 255});
    const float step = menu.coop ? 15.0f : 16.0f;  // co-op has one row more
    for (int r = 0, line = 0; r < MenuModel::RowCount; ++r) {
        if (!menu.shown(r)) continue;
        const float y = 52.0f + static_cast<float>(line++) * step + (r == MenuModel::Start ? 6.0f : 0.0f);
        const bool sel = r == menu.row;
        if (sel) fill({28, y - 4, 292, step}, {60, 80, 140, 255});
        const SDL_Color lc = sel ? color::Yellow : (r >= MenuModel::Fire && r < MenuModel::Start ? color::Dim : color::White);
        text->draw(40, y, menu.row_label(r), lc);
        if (r == MenuModel::Start) continue;
        std::string v = menu.value_text(r);
        if (sel) v = "< " + v + " >";
        SDL_Color vc = color::White;
        if (v.find("OFF") != std::string::npos) vc = color::Red;
        if (v.find("ON") != std::string::npos && v.find("NONE") == std::string::npos) vc = color::Green;
        text->draw(308 - Text::width(v), y, v, sel ? color::Yellow : vc);
    }

    draw_slots(340, 44, 276, 290);

    if (net) {
        char line[64];
        std::snprintf(line, sizeof line, "HOSTING ON PORT %u   START BEGINS   BACK CLOSES THE GAME", port);
        text->draw_centered(kScreenW / 2.0f, 342, line, color::Dim);
    } else {
        text->draw_centered(kScreenW / 2.0f, 342, "UP/DOWN SELECT   LEFT/RIGHT CHANGE   START BEGINS   B / ESC BACK",
                            color::Dim);
    }
}

}  // namespace md
