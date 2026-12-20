#include <doctest/doctest.h>

#include "core/match.hpp"

using namespace md;

namespace {

MatchSettings settings(int wins_needed) {
    MatchSettings s;
    s.rules.arena.w = 11;
    s.rules.arena.h = 9;
    s.rules.arena.brick_percent = 0;
    s.rules.drop_permille = 0;
    s.wins_needed = wins_needed;
    s.players = 0b11;
    s.seed = 4;
    return s;
}

Inputs bomb(int slot) {
    Inputs i{};
    i[static_cast<std::size_t>(slot)] = in::Bomb;
    return i;
}

void run(MatchState& m, const MatchSettings& s, int ticks, const Inputs& in = Inputs{}) {
    for (int t = 0; t < ticks; ++t) match_step(m, s, in);
}

// Player 0 bombs itself at its spawn; player 1 wins the round.
void play_round_p1_wins(MatchState& m, const MatchSettings& s) {
    REQUIRE(m.phase == MatchPhase::Countdown);
    run(m, s, kCountdownTicks);
    REQUIRE(m.phase == MatchPhase::Playing);
    match_step(m, s, bomb(0));
    run(m, s, s.rules.fuse_ticks + s.rules.die_ticks + 5);
    REQUIRE(m.phase == MatchPhase::RoundOver);
    CHECK(m.round_winner == 1);
}

}  // namespace

TEST_CASE("match: countdown then play") {
    MatchSettings s = settings(3);
    MatchState m = match_start(s);
    CHECK(m.round == 1);
    CHECK(m.phase == MatchPhase::Countdown);
    run(m, s, kCountdownTicks - 1);
    CHECK(m.phase == MatchPhase::Countdown);
    CHECK(m.game.tick == 0);  // frozen during the countdown
    run(m, s, 1);
    CHECK(m.phase == MatchPhase::Playing);
}

TEST_CASE("match: a bomb button held through the countdown is ignored until released") {
    MatchSettings s = settings(3);
    MatchState m = match_start(s);
    run(m, s, kCountdownTicks + 10, bomb(0));
    int bombs = 0;
    for (const Bomb& b : m.game.bombs) bombs += b.active;
    CHECK(bombs == 0);
    match_step(m, s, Inputs{});  // release
    match_step(m, s, bomb(0));   // press again
    bombs = 0;
    for (const Bomb& b : m.game.bombs) bombs += b.active;
    CHECK(bombs == 1);
}

TEST_CASE("match: wins are counted and the next round starts from the scoreboard") {
    MatchSettings s = settings(3);
    MatchState m = match_start(s);
    play_round_p1_wins(m, s);
    CHECK(m.wins[1] == 1);
    CHECK(m.wins[0] == 0);
    run(m, s, kRoundOverTicks);
    REQUIRE(m.phase == MatchPhase::Scoreboard);
    // pressing too early does nothing
    match_step(m, s, bomb(0));
    CHECK(m.phase == MatchPhase::Scoreboard);
    run(m, s, kScoreboardMinTicks);
    match_step(m, s, bomb(1));
    CHECK(m.phase == MatchPhase::Countdown);
    CHECK(m.round == 2);
    CHECK(m.wins[1] == 1);  // wins carry over
}

TEST_CASE("match: the scoreboard moves on by itself") {
    MatchSettings s = settings(3);
    MatchState m = match_start(s);
    play_round_p1_wins(m, s);
    run(m, s, kRoundOverTicks + kScoreboardMaxTicks);
    CHECK(m.phase == MatchPhase::Countdown);
    CHECK(m.round == 2);
}

TEST_CASE("match: reaching the needed wins makes a champion") {
    MatchSettings s = settings(1);
    MatchState m = match_start(s);
    play_round_p1_wins(m, s);
    run(m, s, kRoundOverTicks);
    REQUIRE(m.phase == MatchPhase::MatchOver);
    CHECK(m.champion == 1);
    run(m, s, kMatchOverMinTicks);
    match_step(m, s, bomb(0));
    CHECK(m.phase == MatchPhase::Finished);
}

TEST_CASE("match: absent players cannot advance the scoreboard") {
    MatchSettings s = settings(3);
    MatchState m = match_start(s);
    play_round_p1_wins(m, s);
    run(m, s, kRoundOverTicks + kScoreboardMinTicks);
    match_step(m, s, bomb(5));  // slot 5 is not playing
    CHECK(m.phase == MatchPhase::Scoreboard);
}

TEST_CASE("match: random world per round is deterministic") {
    MatchSettings s = settings(3);
    s.world = 0;
    MatchState a = match_start(s), b = match_start(s);
    CHECK(a.world == b.world);
    CHECK(a.world >= 1);
    CHECK(a.world <= 8);
}

TEST_CASE("match: identical inputs give identical matches") {
    MatchSettings s;
    s.players = 0xff;
    s.wins_needed = 2;
    auto play = [&](std::uint64_t seed) {
        MatchState m = match_start(s);
        Rng r = Rng::seeded(seed);
        Inputs held{};
        for (int t = 0; t < 20000 && m.phase != MatchPhase::Finished; ++t) {
            if (t % 15 == 0)
                for (auto& h : held) h = static_cast<Input>(r.below(32));
            match_step(m, s, held);
        }
        return m;
    };
    MatchState a = play(3), b = play(3);
    CHECK(a == b);
    CHECK(match_hash(a) == match_hash(b));
    CHECK(a.round >= 1);
}
