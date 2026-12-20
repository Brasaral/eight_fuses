#pragma once
#include <array>
#include <cstdint>

#include "core/game.hpp"

namespace md {

// Everything the host decides before a match; sent to every peer.
struct MatchSettings {
    Rules rules;
    int wins_needed = 3;
    int world = 1;        // 1..world_count, or 0 = random world each round
    int start_stage = 1;  // co-op: stage within the world to start on (local testing; not sent over the network)
    int world_count = 8;
    std::uint8_t players = 0b11;  // bit per slot
    int team_lives = 3;   // co-op: shared extra lives
    bool own_bomb_colors = false;  // display only: each player's bombs in their colour
    std::uint64_t seed = 1;

    bool operator==(const MatchSettings&) const = default;
};

enum class MatchPhase : std::uint8_t {
    Countdown,   // arena shown, players frozen, then "GO!"
    Playing,
    RoundOver,   // the finished arena stays visible for a moment
    Scoreboard,  // wins so far; any bomb button continues
    MatchOver,   // champion screen; any bomb button finishes
    Finished,    // back to the menu
};

// Phase lengths in ticks.
inline constexpr int kCountdownTicks = 100;
inline constexpr int kGoTicks = 40;  // last part of the countdown shows GO!
inline constexpr int kRoundOverTicks = 150;
inline constexpr int kScoreboardMaxTicks = 10 * kTicksPerSecond;
inline constexpr int kScoreboardMinTicks = kTicksPerSecond;
inline constexpr int kMatchOverMinTicks = 2 * kTicksPerSecond;

// Whole match state. Like GameState it is a plain value advanced only by
// match_step, so peers stay in sync by exchanging inputs alone.
struct MatchState {
    MatchPhase phase = MatchPhase::Countdown;
    int timer = 0;  // ticks: counts down in timed phases, up in Scoreboard
    int round = 0;  // 1-based once started
    std::array<int, kMaxPlayers> wins{};
    int round_winner = -1;  // -1: draw
    int champion = -1;  // co-op: 0 when the team cleared the last stage
    int world = 1;
    Rng rng;
    GameState game;
    // co-op
    int stage = 1;            // 1-based over all worlds: world (stage-1)/kStagesPerWorld+1
    int lives = 0;            // team lives left
    int score = 0;            // finished stages; the current one is game.score
    std::uint8_t team = 0;    // slots still playing
    Loadout carry;            // the team's power-ups kept into the next stage

    std::uint8_t bomb_prev = 0;  // bomb buttons held last tick (for presses)
    std::uint8_t bomb_lock = 0;  // bomb ignored until released (round start)

    bool operator==(const MatchState&) const = default;
};

// Co-op: stage within its world, 1-kStagesPerWorld.
inline int stage_in_world(int stage) { return (stage - 1) % kStagesPerWorld + 1; }

MatchState match_start(const MatchSettings& s);
void match_step(MatchState& m, const MatchSettings& s, const Inputs& inputs);
std::uint64_t match_hash(const MatchState& m);

}  // namespace md
