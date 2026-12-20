#include "assets/player_palette.hpp"

#include <algorithm>

#include <nlohmann/json.hpp>

namespace md {

namespace {

std::uint8_t clamp8(int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); }

Rgb scale(Rgb c, int percent) {
    return {clamp8(c.r * percent / 100), clamp8(c.g * percent / 100), clamp8(c.b * percent / 100)};
}

Rgb lighten(Rgb c, int percent) {
    auto l = [&](std::uint8_t v) { return clamp8(v + (255 - v) * percent / 100); };
    return {l(c.r), l(c.g), l(c.b)};
}

}  // namespace

Rgb parse_hex_color(const std::string& s) {
    if (s.size() != 7 || s[0] != '#') throw AssetError("bad colour " + s);
    auto v = std::stoul(s.substr(1), nullptr, 16);
    return {static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v)};
}

PlayerLook player_look(const SpriteMap& map, const std::array<Rgb, 256>& base, int slot) {
    const auto& pp = map.player_palette();
    const auto& players = pp.at("players");
    const auto& p = players.at(static_cast<std::size_t>(slot) % players.size());

    PlayerLook look;
    look.name = p.at("name");
    look.palette = base;
    if (p.value("original", false)) return look;

    auto set = [&](const char* key, auto&& shade) {
        const auto idx = pp.at(key).get<std::vector<int>>();
        const Rgb c = parse_hex_color(p.at(key).get<std::string>());
        for (std::size_t i = 0; i < idx.size(); ++i)
            look.palette[static_cast<std::size_t>(idx[i])] = shade(c, i, idx.size());
    };
    // body: dark -> light, the given colour is the lightest shade
    static constexpr int body_pct[] = {60, 74, 87, 100};
    set("body", [](Rgb c, std::size_t i, std::size_t) { return scale(c, body_pct[std::min<std::size_t>(i, 3)]); });
    // suit: dark, base, light
    set("suit", [](Rgb c, std::size_t i, std::size_t) {
        return i == 0 ? scale(c, 65) : i == 1 ? c : lighten(c, 40);
    });
    set("accent", [](Rgb c, std::size_t, std::size_t) { return c; });
    return look;
}

std::array<Rgb, 256> bomb_palette(const SpriteMap& map, const PlayerLook& look, const std::string& sheet,
                                  std::array<Rgb, 256> pal) {
    const auto& pp = map.player_palette();
    // the player's colour: the lightest body shade
    const Rgb c = look.palette[static_cast<std::size_t>(pp.at("body").back().get<int>())];
    const auto& bomb = pp.at("bomb");
    const std::pair<const char*, Rgb> parts[] = {
        {"shadow", scale(c, 40)}, {"body", scale(c, 72)}, {"shine", lighten(c, 45)}};
    auto paint = [&](const nlohmann::json& set) {
        for (const auto& [key, colour] : parts)
            if (set.contains(key))
                for (int idx : set.at(key).get<std::vector<int>>()) pal[static_cast<std::size_t>(idx & 0xff)] = colour;
    };
    paint(bomb);
    if (bomb.contains("by_sheet") && bomb.at("by_sheet").contains(sheet)) paint(bomb.at("by_sheet").at(sheet));
    return pal;
}

}  // namespace md
