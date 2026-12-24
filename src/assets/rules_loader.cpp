#include "assets/rules_loader.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include <nlohmann/json.hpp>

#include "assets/iff.hpp"

namespace md {

using nlohmann::json;

namespace {

int ticks(double seconds) { return static_cast<int>(std::lround(seconds * kTicksPerSecond)); }
int sub(double px_per_tick) { return static_cast<int>(std::lround(px_per_tick * kSubPerPx)); }
int permille(double fraction) { return static_cast<int>(std::lround(fraction * 1000.0)); }

const std::map<std::string, Item>& item_names() {
    static const std::map<std::string, Item> m = {
        {"fire", Item::Fire},   {"bomb", Item::Bomb},          {"speed", Item::Speed},
        {"kick", Item::Kick},   {"invulnerability", Item::Invuln}, {"curse", Item::Curse},
        {"extra_life", Item::Life},   {"flame_pass", Item::FlamePass},   {"revive", Item::Revive},
    };
    return m;
}

const std::map<std::string, Curse>& curse_names() {
    static const std::map<std::string, Curse> m = {
        {"slow", Curse::Slow},          {"reversed_controls", Curse::Reverse}, {"no_bombs", Curse::NoBombs},
        {"auto_drop", Curse::AutoDrop}, {"min_range", Curse::MinRange},
    };
    return m;
}

}  // namespace

Rules load_rules(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw AssetError("cannot open " + path.string());
    const std::string text{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    return parse_rules(text, path.string());
}

Rules parse_rules(std::string_view text, const std::string& origin) {
    json j;
    try {
        j = json::parse(text);
    } catch (const json::exception& e) {
        throw AssetError(origin + ": " + e.what());
    }

    Rules r;
    try {
        if (j.contains("match")) {
            const auto& m = j["match"];
            r.arena.w = m.value("arena_width", r.arena.w);
            r.arena.h = m.value("arena_height", r.arena.h);
            r.arena.brick_percent = static_cast<int>(std::lround(m.value("brick_density", 0.75) * 100.0));
            r.arena.spawn_clear_radius = m.value("spawn_clear_radius", r.arena.spawn_clear_radius);
            r.time_limit_ticks = ticks(m.value("time_limit", 180.0));
            r.sudden_death = m.value("sudden_death", r.sudden_death);
            r.sudden_death_interval = std::max(1, ticks(m.value("sudden_death_interval", 0.15)));
            if (m.contains("enabled_powerups")) {
                r.enabled_items = 0;
                for (const auto& name : m["enabled_powerups"]) {
                    auto it = item_names().find(name.get<std::string>());
                    if (it == item_names().end()) throw AssetError("unknown power-up " + name.dump());
                    r.enabled_items |= static_cast<std::uint16_t>(1u << static_cast<int>(it->second));
                }
            }
        }
        if (j.contains("player")) {
            const auto& p = j["player"];
            r.start_bombs = p.value("start_bombs", r.start_bombs);
            r.start_range = p.value("start_range", r.start_range);
            r.max_bombs = p.value("max_bombs", r.max_bombs);
            r.max_range = p.value("max_range", r.max_range);
            r.base_speed = sub(p.value("start_speed", 1.0));
            r.speed_step = sub(p.value("speed_step", 0.25));
            r.max_speed_steps = p.value("max_speed_steps", r.max_speed_steps);
        }
        if (j.contains("coop")) {
            const auto& c = j["coop"];
            r.coop_start_range = c.value("start_range", r.coop_start_range);
            r.coop_speed_step = sub(c.value("speed_step", 0.125));
        }
        if (j.contains("bomb")) {
            const auto& b = j["bomb"];
            r.fuse_ticks = ticks(b.value("fuse", 2.5));
            r.flame_ticks = ticks(b.value("flame_duration", 0.5));
            r.brick_break_ticks = r.flame_ticks;
        }
        if (j.contains("bricks")) {
            const auto& b = j["bricks"];
            r.drop_permille = permille(b.value("drop_chance", 0.3));
            if (b.contains("drop_weights")) {
                r.drop_weights.fill(0);
                for (auto& [name, w] : b["drop_weights"].items()) {
                    auto it = item_names().find(name);
                    if (it == item_names().end()) throw AssetError("unknown power-up " + name);
                    r.drop_weights[static_cast<std::size_t>(it->second)] = w.get<int>();
                }
            }
        }
        if (j.contains("powerups")) {
            const auto& p = j["powerups"];
            if (p.contains("kick")) r.kick_speed = sub(p["kick"].value("kick_speed", 4.0));
            if (p.contains("invulnerability")) r.invuln_ticks = ticks(p["invulnerability"].value("duration", 10.0));
            if (p.contains("curse")) {
                const auto& c = p["curse"];
                r.curse_ticks = ticks(c.value("duration", 15.0));
                if (c.contains("curses")) {
                    r.enabled_curses = 0;
                    for (const auto& name : c["curses"]) {
                        auto it = curse_names().find(name.get<std::string>());
                        if (it == curse_names().end()) throw AssetError("unknown curse " + name.dump());
                        r.enabled_curses |= static_cast<std::uint8_t>(1u << static_cast<int>(it->second));
                    }
                }
            }
        }
        if (j.contains("on_death")) r.scatter_on_death = j["on_death"].value("scatter_powerups", true);
        r.flames_destroy_items = j.value("flames_destroy_powerups", true);
    } catch (const json::exception& e) {
        throw AssetError(origin + ": " + e.what());
    }
    r.arena = sanitize(r.arena);
    return r;
}

}  // namespace md
