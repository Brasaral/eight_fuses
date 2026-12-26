#pragma once
#include <array>
#include <cstdint>

#include "core/arena.hpp"
#include "core/monsters.hpp"
#include "core/rng.hpp"
#include "core/rules.hpp"

namespace md {

// One player's buttons for one tick. This is all that travels over the network.
using Input = std::uint8_t;
namespace in {
inline constexpr Input Up = 1, Down = 2, Left = 4, Right = 8, Bomb = 16;
}
using Inputs = std::array<Input, kMaxPlayers>;

enum class Dir : std::uint8_t { None, Up, Down, Left, Right };

enum class PlayerState : std::uint8_t { Absent, Alive, Dying, Dead };

struct Player {
    PlayerState state = PlayerState::Absent;
    int x = 0, y = 0;  // centre, sub-pixels, relative to playfield cell (0,0) top-left
    Dir facing = Dir::Down;
    bool moving = false;
    int walk = 0;  // distance walked, drives the walk animation

    int bombs = 1;  // max bombs at once
    int range = 2;
    int speed_steps = 0;
    bool kick = false;
    bool bomb_held = false;  // bomb button down last tick
    int held_walk = 0;       // distance walked with the button held since the last bomb (or press)

    int invuln = 0;  // ticks left
    bool shield = false;      // co-op: takes one hit, however long that takes to come
    bool flame_pass = false;  // co-op: flames do not hurt
    Curse curse = Curse::None;
    int curse_left = 0;
    int die_timer = 0;

    bool operator==(const Player&) const = default;
};

struct Bomb {
    bool active = false;
    std::uint8_t owner = 0;
    int x = 0, y = 0;  // centre, sub-pixels
    int fuse = 0;
    int range = 0;
    Dir slide = Dir::None;
    std::uint8_t pass_mask = 0;  // players still standing on it may walk through

    bool operator==(const Bomb&) const = default;
};

// Flame shape bits per cell.
namespace flame {
inline constexpr std::uint8_t Up = 1, Down = 2, Left = 4, Right = 8, Origin = 16;
}

inline constexpr std::uint8_t kAnyone = 0xff;

struct CellState {
    Item item = Item::None;
    Item hidden = Item::None;  // revealed when the brick finishes breaking
    // Co-op personal power-up: only this slot sees it, picks it up, and can
    // burn it with their own bombs; everyone else's flames pass over it.
    std::uint8_t owner = kAnyone;
    std::uint8_t flame = 0;    // ticks left
    std::uint8_t flame_shape = 0;
    std::uint8_t breaking = 0;  // ticks left of the brick break animation

    bool operator==(const CellState&) const = default;
};

// Co-op opponents. Monsters walk the centre lines like players but do not
// block each other or the players; touching one kills.
enum class MonsterState : std::uint8_t { Absent, Alive, Dying };

struct Monster {
    MonsterState state = MonsterState::Absent;
    std::uint8_t kind = 0;  // index into kMonsterKinds
    int x = 0, y = 0;       // centre, sub-pixels
    Dir dir = Dir::None;
    Dir facing = Dir::Down;  // last direction walked, for drawing
    int hp = 1;
    int hurt = 0;  // ticks of invulnerability after a hit that did not kill
    int timer = 0;  // dying: ticks left
    int walk = 0;
    int born = 0;  // ticks left of being born (stands still, can kill and be killed)
    int max_hp = 1;
    int shield = 0;  // devil: ticks into its force-field cycle

    bool operator==(const Monster&) const = default;
};

inline constexpr int kMaxMonsters = 40;

// A boss snake. The head walks from trail[0] towards the next cell (`prog`
// sub-pixels so far); part k sits between trail[k] and trail[k-1] at the same
// progress, so the body follows the head's path exactly.
struct Snake {
    MonsterState state = MonsterState::Absent;
    std::uint8_t parts = 6;
    std::uint8_t max_hits = kSnakeHits;  // hits until all violet (boss_hits); the next one kills
    std::uint8_t hits = 0;
    Dir dir = Dir::None;
    int prog = 0;
    int hurt = 0;
    int timer = 0;  // dying: ticks left
    int walk = 0;
    std::array<std::int8_t, kMaxSnakeParts> tx{}, ty{};  // trail cells, head first

    bool operator==(const Snake&) const = default;
};
inline constexpr int kSnakeDieTicks = 90;

// Where part k of a snake is drawn and touches, in sub-pixels.
void snake_part_pos(const Snake& sn, int k, int& x, int& y);
// Which way part k is heading (the head's direction while folded up).
Dir snake_part_dir(const Snake& sn, int k);
// 0 blue, 1 yellow, 2 violet.
int snake_part_colour(const Snake& sn, int k);
inline constexpr int kMonsterDieTicks = 60;
inline constexpr int kMonsterHurtTicks = 60;
// Co-op: what the team keeps from one stage to the next. Fire, bomb and speed
// power-ups raise everyone's level (steps over the rules' start values) and
// are never lost; kick, the shield and the flame pass are everyone's too, but a
// player loses them on dying.
struct Loadout {
    int bombs = 0, range = 0, speed_steps = 0;
    std::uint8_t kicks = 0;  // bit per slot, like the next two
    std::uint8_t shields = 0;
    std::uint8_t flame_passes = 0;
    bool operator==(const Loadout&) const = default;
};

enum class Phase : std::uint8_t { Playing, Over };

inline constexpr int kMaxBombs = kMaxPlayers * 10;

struct GameState {
    std::uint32_t tick = 0;
    Rng rng;
    Arena arena;
    std::array<CellState, kMaxArenaW * kMaxArenaH> cells{};
    std::array<Player, kMaxPlayers> players{};
    std::array<Bomb, kMaxBombs> bombs{};
    int time_left = 0;
    // Sudden death: after the time limit, blocks fill the arena in a spiral
    // from the outside in, crushing whoever stands there.
    bool sudden_death = false;
    int sd_next = 0;   // next position in the spiral
    int sd_timer = 0;  // ticks until the next block
    Phase phase = Phase::Playing;
    int winner = -1;  // slot, or -1 for a draw (valid when phase == Over)
                      // co-op: 0 stage cleared, -1 the team died

    // co-op
    std::array<Monster, kMaxMonsters> monsters{};
    std::array<Snake, kMaxSnakes> snakes{};
    CellPos exit{-1, -1};  // under a brick until it breaks
    bool exit_shown = false;
    int exit_bats = 0;    // bombed exit: bats waiting for its flame to go out
    int calm_ticks = 0;   // ticks with no monster left
    Loadout boost;        // the team's power-up levels (the per-slot bits are unused here)
    int lives_won = 0;    // team lives from extra-life power-ups this stage
    int team_lives = 0;   // the team's lives when the stage began
    int lives_spent = 0;  // on coming back during the stage
    bool hurry = false;   // time ran out: the extra monsters have come
    int score = 0;        // points earned this stage
    int world = 1;        // which world's monsters a time-up horde uses

    CellState& cell(int x, int y) { return cells[static_cast<std::size_t>(y * kMaxArenaW + x)]; }
    const CellState& cell(int x, int y) const { return cells[static_cast<std::size_t>(y * kMaxArenaW + x)]; }

    bool operator==(const GameState&) const = default;
};

// players: bit per slot taking part in this round.
GameState new_round(const Rules& rules, std::uint64_t seed, std::uint8_t players);

// A co-op stage: the arena of `rules`, monsters for world/stage (1-based,
// stage within the world), the exit under a random brick. Players listed in
// `players` start with the team's levels; those in carry.kicks
// with kick, and likewise the shield and the flame pass.
GameState new_stage(const Rules& rules, std::uint64_t seed, std::uint8_t players,
                    const Loadout& carry, int world, int stage);

// Monsters still to beat (alive or dying).
int monsters_left(const GameState& s);

// Co-op: whether a fallen player could come back now (Rules::coop_respawn).
enum class Respawn : std::uint8_t { Off, Ready, NoTime, NoLives };
Respawn respawn_state(const GameState& s, const Rules& r);

// Advances one tick. Pure function of (state, rules, inputs).
void step(GameState& s, const Rules& rules, const Inputs& inputs);

// Cell k (0-based) of the sudden-death spiral: clockwise from the top-left,
// ring by ring towards the centre. Returns false past the last cell.
bool spiral_cell(int w, int h, int k, CellPos& out);

// Checksum for desync detection.
std::uint64_t state_hash(const GameState& s);

// Helpers shared with the renderer.
inline int cell_of(int sub) { return sub >= 0 ? sub / kCellSub : -1; }
inline int cell_center(int c) { return c * kCellSub + kCellSub / 2; }

}  // namespace md
