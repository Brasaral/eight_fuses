#pragma once
#include <array>
#include <cstdint>
#include <utility>

#include "core/rng.hpp"

namespace md {

inline constexpr int kMaxPlayers = 8;
inline constexpr int kMaxArenaW = 51;  // playfield, border not included
inline constexpr int kMaxArenaH = 25;

// The screen shows this many cells of the arena (border included); a larger
// arena scrolls. Players at one machine share a screen, so the game keeps
// them within a leash of this many cells (between their centres) on every
// axis where the arena is larger than the screen.
inline constexpr int kViewCellsW = 27;
inline constexpr int kViewCellsH = 20;
inline constexpr int kLeashCellsW = 21;
inline constexpr int kLeashCellsH = 13;
constexpr bool scrolls_x(int w) { return w + 2 > kViewCellsW; }
constexpr bool scrolls_y(int h) { return h + 2 > kViewCellsH; }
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
    bool auto_large = false;     // automatic size: twice the room
    bool auto_fit = false;       // automatic size: only sizes that fit the screen (AUTO NOSCROLL)

    bool operator==(const ArenaParams&) const = default;
};

// The arena sizes offered, smallest first; automatic sizing picks one of these.
// Up to 25x17 the arena fits on the screen; the larger ones scroll, wider
// than tall like the screen.
inline constexpr std::array<std::pair<int, int>, 13> kArenaSizes{{{13, 11}, {15, 11}, {15, 13}, {17, 13}, {19, 13},
                                                                 {21, 15}, {23, 15}, {25, 17}, {29, 17}, {33, 19},
                                                                 {39, 21}, {45, 23}, {51, 25}}};

// Automatic size: every player wants this many open cells; in co-op a little
// less per player, and each unit of monster weight (see monster_room) adds more.
inline constexpr int kRoomPerPlayer = 40;
inline constexpr int kCoopRoomPerPlayer = 32;
inline constexpr int kRoomPerMonster = 10;

// Cells that are not hard blocks.
constexpr int open_cells(int w, int h) { return w * h - (w / 2) * (h / 2); }

// p with the smallest of kArenaSizes that has at least `room` open cells
// (the largest allowed if none has). AUTO LARGE (`large`) wants
// kLargeRoomPercent of the room; AUTO NOSCROLL (`fit`) stays within the
// sizes that fit the screen.
inline constexpr int kLargeRoomPercent = 200;
ArenaParams sized_for(ArenaParams p, int room, bool large = false, bool fit = false);

// Spawn point for player slot 0-7: the 4 corners, then the 4 edge midpoints.
CellPos spawn_point(int w, int h, int slot);

// Where each slot in `players` starts. On an arena that fits the screen, its
// spawn_point. On a larger one, the players of each group (`group[slot]`: the
// machine they play at; the same for all in co-op) start within one screen:
// at the spawn points of a leash-sized box, the first group's box in the
// arena's top-left corner, the next ones at the next spawn points.
std::array<CellPos, kMaxPlayers> start_cells(int w, int h, std::uint8_t players,
                                             const std::array<std::uint8_t, kMaxPlayers>& group);

// Clamp to the allowed range and round down to odd numbers.
ArenaParams sanitize(ArenaParams p);

// Bricks everywhere but on hard-block cells and near the spawns: the first
// params.players spawn points, or `starts` (the slots in `players`) if given.
Arena generate_arena(const ArenaParams& params, Rng& rng, const std::array<CellPos, kMaxPlayers>* starts = nullptr,
                     std::uint8_t players = 0);

}  // namespace md
