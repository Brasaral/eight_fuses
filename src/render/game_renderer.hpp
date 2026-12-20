#pragma once
#include <string>

#include "assets/sprite_map.hpp"
#include "core/game.hpp"
#include "render/textures.hpp"

namespace md {

inline constexpr int kScreenW = 640;
inline constexpr int kScreenH = 360;
inline constexpr int kTile = 16;
inline constexpr int kTopBarH = 40;

// Screen position (logical pixels) of playfield cell (0,0).
struct ArenaLayout {
    int x = 0, y = 0;
    static ArenaLayout centered(const Arena& a);
};

// Palette keys registered in the TextureCache: "p<slot>" and "p<slot>c" (cursed).
inline std::string player_palette_key(int slot, bool cursed) {
    return "p" + std::to_string(slot) + (cursed ? "c" : "");
}

// "b<sheet>_<slot>": a world sheet with the bomb in a player's colour.
inline std::string bomb_palette_key(const std::string& sheet, int slot) {
    return "b" + sheet + "_" + std::to_string(slot);
}

class GameRenderer {
public:
    GameRenderer(TextureCache& tex, const SpriteMap& map) : tex_(tex), map_(map) {}

    // cheer_slot: a player shown cheering (round winner), or -1.
    // item_view: slots whose personal power-ups this screen shows (co-op);
    // a machine shows only its own players' ones.
    // own_bomb_colors: each player's bombs in their colour (else all black).
    void draw(const GameState& s, const Rules& r, int world, const ArenaLayout& lay, int cheer_slot = -1,
              std::uint8_t item_view = 0xff, bool own_bomb_colors = false);

    // Frame of the bomber sheet to show for a player (walk/death animation).
    static int bomber_frame(const Player& p, const Rules& r);

private:
    void draw_border(int world, const Arena& a, const ArenaLayout& lay);
    void draw_cells(const GameState& s, const Rules& r, int world, const ArenaLayout& lay, std::uint8_t item_view);
    void draw_bombs(const GameState& s, int world, const ArenaLayout& lay, bool own_colors);
    void draw_players(const GameState& s, const Rules& r, const ArenaLayout& lay, int cheer_slot);
    void draw_monsters(const GameState& s, int world, const ArenaLayout& lay);
    void draw_snakes(const GameState& s, int world, const ArenaLayout& lay);
    void draw_shields(const GameState& s, int world, const ArenaLayout& lay);

    TextureCache& tex_;
    const SpriteMap& map_;
};

}  // namespace md
