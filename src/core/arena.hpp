#pragma once
#include <array>
#include <cstdint>
#include <utility>

#include "core/rng.hpp"

namespace md {

inline constexpr int kMaxPlayers = 8;
inline constexpr int kMaxArenaW = 25;  // playfield, border not included
inline constexpr int kMaxArenaH = 17;
inline constexpr int kMinArenaW = 7;
inline constexpr int kMinArenaH = 7;

enum class Cell : std::uint8_t { Floor, Hard, Brick };

struct CellPos {
    int x = 0, y = 0;
    bool operator==(const CellPos&) const = default;
};

// The playfield inside the border. Coordinates are 0-based; hard blocks sit
// on cells where both x and y are odd, so width and height must be odd.
struct Arena {
    int w = 19, h = 13;
    std::array<Cell, kMaxArenaW * kMaxArenaH> cells{};

    Cell at(int x, int y) const { return cells[static_cast<std::size_t>(y * kMaxArenaW + x)]; }
    void set(int x, int y, Cell c) { cells[static_cast<std::size_t>(y * kMaxArenaW + x)] = c; }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }

    bool operator==(const Arena&) const = default;
};

struct ArenaParams {
    int w = 19, h = 13;
    int brick_percent = 75;      // chance (0-100) that a free cell gets a brick
    int spawn_clear_radius = 2;  // cells within this Manhattan distance of a spawn stay empty
    int players = kMaxPlayers;   // spawns kept clear (always the first N spawn points)
    bool auto_size = false;      // w and h chosen per round/stage for the crowd (see sized_for)

    bool operator==(const ArenaParams&) const = default;
};

// The arena sizes offered, smallest first; automatic sizing picks one of these.
inline constexpr std::array<std::pair<int, int>, 8> kArenaSizes{
    {{13, 11}, {15, 11}, {15, 13}, {17, 13}, {19, 13}, {21, 15}, {23, 15}, {25, 17}}};

// Automatic size: every player wants this many open cells; in co-op a little
// less per player, and each unit of monster weight (see monster_room) adds more.
inline constexpr int kRoomPerPlayer = 40;
inline constexpr int kCoopRoomPerPlayer = 32;
inline constexpr int kRoomPerMonster = 4;

// Cells that are not hard blocks.
constexpr int open_cells(int w, int h) { return w * h - (w / 2) * (h / 2); }

// p with the smallest of kArenaSizes that has at least `room` open cells
// (the largest if none has).
ArenaParams sized_for(ArenaParams p, int room);

// Spawn point for player slot 0-7: the 4 corners, then the 4 edge midpoints.
CellPos spawn_point(int w, int h, int slot);

// Clamp to the allowed range and round down to odd numbers.
ArenaParams sanitize(ArenaParams p);

Arena generate_arena(const ArenaParams& params, Rng& rng);

}  // namespace md
