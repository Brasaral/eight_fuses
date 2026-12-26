#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

#include "core/arena.hpp"

namespace md {

// Sub-pixel units: positions and speeds in the core are integers in 1/16 px.
inline constexpr int kSubPerPx = 16;
inline constexpr int kCellSub = 16 * kSubPerPx;  // one 16 px tile
inline constexpr int kTicksPerSecond = 60;

enum class Item : std::uint8_t { None, Fire, Bomb, Speed, Kick, Invuln, Curse, Life, FlamePass, Revive };
inline constexpr int kItemKinds = 10;  // including None
inline constexpr bool coop_only(Item i) { return i == Item::Life || i == Item::FlamePass || i == Item::Revive; }

// Co-op: ticks of invulnerability after a shield took a hit, and after a revival.
inline constexpr int kShieldGraceTicks = 2 * kTicksPerSecond;
inline constexpr int kReviveTicks = 3 * kTicksPerSecond;

enum class GameMode : std::uint8_t { Battle, Coop };

enum class Curse : std::uint8_t { None, Slow, Reverse, NoBombs, AutoDrop, MinRange };
inline constexpr int kCurseKinds = 5;  // excluding None

// Everything tunable, already converted to integers (ticks, sub-pixels,
// permille). Built from data/rules.json outside the core; every peer in a
// match must use identical Rules.
struct Rules {
    int start_bombs = 1;
    int start_range = 2;
    int max_bombs = 8;
    int max_range = 8;
    int base_speed = 16;  // sub-pixels per tick (16 = 1 px/tick)
    int speed_step = 4;
    int max_speed_steps = 4;
    // Co-op uses these instead (closer to the original, where you start with
    // a short flame and speed bonuses are small). Applied when a match is set
    // up, so they never travel over the network themselves.
    int coop_start_range = 1;
    int coop_speed_step = 2;

    int fuse_ticks = 150;
    int flame_ticks = 30;
    int brick_break_ticks = 30;
    int die_ticks = 60;

    int drop_permille = 300;
    std::array<int, kItemKinds> drop_weights{0, 30, 30, 15, 10, 5, 10, 5, 5, 5};  // by Item
    std::uint16_t enabled_items = 0x3fe;  // bit per Item

    int kick_speed = 64;  // sub-pixels per tick
    int invuln_ticks = 600;
    int curse_ticks = 900;
    std::uint8_t enabled_curses = 0x3e;  // bit per Curse

    int time_limit_ticks = 180 * kTicksPerSecond;  // 0 = no limit
    bool sudden_death = true;      // at time up: closing walls instead of a draw
    int sudden_death_interval = 9;  // ticks between falling blocks
    bool scatter_on_death = true;
    bool flames_destroy_items = true;

    ArenaParams arena;

    // Co-op: the team against monsters, stage by stage.
    GameMode mode = GameMode::Battle;
    bool friendly_fire = true;  // co-op: flames hurt players too
    int coop_extra_items = 1;   // co-op: random power-ups hidden per stage besides the stage's bonus
    // Co-op lives. false (the default): while anyone survives a stage, the whole
    // team plays the next one; a life is lost only when everyone falls (then
    // the stage is played again), and with none left the game is over. An
    // extra-life power-up adds one life. true: each fallen player costs a life
    // to come back next stage, and an extra life adds one per player.
    bool coop_lives_per_player = false;
    // Co-op: a fallen player may come back beside a living teammate with the
    // bomb button. It costs a team life with lives per player, else this much
    // of the stage's time (nothing without a time limit).
    bool coop_respawn = false;
    int coop_respawn_ticks = 20 * kTicksPerSecond;

    // The machine each slot plays at (the host is 0). Players at one machine
    // share its screen: on an arena larger than the screen they start together
    // and are kept within a leash (kLeashCellsW/H). A local game is all 0.
    std::array<std::uint8_t, kMaxPlayers> machine{};

    // Game speed: every walking speed (players, monsters, kicked bombs) in
    // percent of the values above. The menu offers NORMAL (75, the original's
    // pace: 13 cells in about 4.6 s without a speed bonus) and FAST (100).
    int speed_percent = 100;

    int scaled(int speed) const { return std::max((speed * speed_percent + 50) / 100, 1); }
    bool item_enabled(Item i) const { return enabled_items & (1u << static_cast<int>(i)); }
    bool operator==(const Rules&) const = default;
};

}  // namespace md
