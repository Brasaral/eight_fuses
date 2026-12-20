#pragma once
#include <array>
#include <string>

#include "assets/iff.hpp"
#include "assets/sprite_map.hpp"

namespace md {

struct PlayerLook {
    std::string name;
    std::array<Rgb, 256> palette{};  // sheet palette with this player's colours swapped in
};

// Builds the recoloured palette of the bomber sheet for player slot 0-7.
// base: palette of the sheet named in sprites.json player_palette.sheet.
PlayerLook player_look(const SpriteMap& map, const std::array<Rgb, 256>& base, int slot);

// Palette of a world sheet with the bomb recoloured in this player's colour
// (sprites.json player_palette.bomb). sheet_pal: that world sheet's palette.
std::array<Rgb, 256> bomb_palette(const SpriteMap& map, const PlayerLook& look, const std::string& sheet,
                                  std::array<Rgb, 256> sheet_pal);

Rgb parse_hex_color(const std::string& s);

}  // namespace md
