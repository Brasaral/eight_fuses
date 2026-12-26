#include "core/match.hpp"

#include <algorithm>

namespace md {

namespace {

bool coop(const MatchSettings& s) { return s.rules.mode == GameMode::Coop; }

void start_round(MatchState& m, const MatchSettings& s) {
    ++m.round;
    const std::uint64_t seed = (std::uint64_t{m.rng.next()} << 32) | m.rng.next();
    m.round_winner = -1;
    m.phase = MatchPhase::Countdown;
    m.timer = kCountdownTicks;
    if (coop(s)) {
        m.world = (m.stage - 1) / kStagesPerWorld + 1;
        m.game = new_stage(s.rules, seed, m.team, m.carry, m.world, stage_in_world(m.stage));
        m.game.team_lives = m.lives;
        return;
    }
    m.world = s.world > 0 ? std::clamp(s.world, 1, s.world_count)
                          : 1 + static_cast<int>(m.rng.below(static_cast<std::uint32_t>(std::max(s.world_count, 1))));
    m.game = new_round(s.rules, seed, s.players);
}

// Co-op, after a stage: the team keeps its power-up levels and the lives it
// found, survivors keep kick, shield and flame pass. Who plays on: everyone while anyone survived (a
// life gone only when the whole team fell), or with lives per player, the
// fallen come back while team lives last.
// If the whole team died, the levels and lives found in the stage are lost
// (the stage is played again from the levels it started with), so dying
// cannot be used to collect the same power-ups again and again.
// Then the next stage, the same one again, or the end.
void after_stage(MatchState& m, const MatchSettings& s) {
    m.score += m.game.score;
    std::uint8_t survivors = 0;
    std::uint8_t kicks = 0, shields = 0, flame_passes = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        const Player& p = m.game.players[static_cast<std::size_t>(i)];
        if (p.state != PlayerState::Alive) continue;
        survivors |= static_cast<std::uint8_t>(1u << i);
        if (p.kick) kicks |= static_cast<std::uint8_t>(1u << i);
        if (p.shield) shields |= static_cast<std::uint8_t>(1u << i);
        if (p.flame_pass) flame_passes |= static_cast<std::uint8_t>(1u << i);
    }
    const bool cleared = m.round_winner == 0;
    if (survivors != 0 || cleared) {
        m.lives += m.game.lives_won - m.game.lives_spent;
        m.carry = m.game.boost;
    } else {  // lives found are lost, but they were the first to be spent
        m.lives -= std::max(m.game.lives_spent - m.game.lives_won, 0);
    }
    m.carry.kicks = kicks;
    m.carry.shields = shields;
    m.carry.flame_passes = flame_passes;
    std::uint8_t team = m.team & survivors;
    if (s.rules.coop_lives_per_player) {
        for (int i = 0; i < kMaxPlayers; ++i) {
            const auto b = static_cast<std::uint8_t>(1u << i);
            if ((m.team & b) && !(team & b) && m.lives > 0) {
                --m.lives;
                team |= b;
            }
        }
    } else if (team != 0) {
        team = m.team;  // the fallen come back for free
    } else if (m.lives > 0) {
        --m.lives;  // everyone fell: the stage again, all together
        team = m.team;
    }
    m.team = team;
    if (team == 0 || (cleared && m.stage >= kWorlds * kStagesPerWorld)) {
        m.champion = team ? 0 : -1;
        m.phase = MatchPhase::MatchOver;
        m.timer = 0;
        return;
    }
    if (cleared) ++m.stage;
    start_round(m, s);
}

}  // namespace

MatchState match_start(const MatchSettings& s) {
    MatchState m;
    m.rng = Rng::seeded(s.seed, 77);
    if (coop(s)) {
        m.stage = (std::clamp(s.world, 0, kWorlds) == 0 ? 0 : std::clamp(s.world, 1, kWorlds) - 1) * kStagesPerWorld +
                  std::clamp(s.start_stage, 1, kStagesPerWorld);
        m.lives = std::max(s.team_lives, 0);
        m.team = s.players;
        // starting further on: the fire, bomb and speed power-ups of every
        // earlier stage, as if the team had found them all
        const int world = std::clamp(s.world, 1, kWorlds);
        const StageFloor f = stage_floor(world, std::clamp(s.start_stage, 1, kStagesPerWorld));
        m.carry = {f.bombs, f.range, f.speed_steps, 0};
    }
    start_round(m, s);
    return m;
}

void match_step(MatchState& m, const MatchSettings& s, const Inputs& inputs) {
    std::uint8_t held = 0;
    for (int i = 0; i < kMaxPlayers; ++i)
        if (inputs[static_cast<std::size_t>(i)] & in::Bomb) held |= static_cast<std::uint8_t>(1u << i);
    held &= s.players;
    const std::uint8_t pressed = held & static_cast<std::uint8_t>(~m.bomb_prev);
    m.bomb_prev = held;

    switch (m.phase) {
        case MatchPhase::Countdown:
            if (--m.timer <= 0) {
                m.phase = MatchPhase::Playing;
                m.bomb_lock = held;  // a button held through the countdown must be released first
            }
            break;

        case MatchPhase::Playing: {
            m.bomb_lock &= held;
            Inputs in = inputs;
            for (int i = 0; i < kMaxPlayers; ++i)
                if (m.bomb_lock & (1u << i)) in[static_cast<std::size_t>(i)] &= static_cast<Input>(~in::Bomb);
            step(m.game, s.rules, in);
            if (m.game.phase == Phase::Over) {
                m.round_winner = m.game.winner;
                if (m.round_winner >= 0 && !coop(s)) ++m.wins[static_cast<std::size_t>(m.round_winner)];
                m.phase = MatchPhase::RoundOver;
                m.timer = kRoundOverTicks;
            }
            break;
        }

        case MatchPhase::RoundOver:
            if (--m.timer <= 0 && coop(s)) {
                after_stage(m, s);
            } else if (m.timer <= 0) {
                m.champion = -1;
                for (int i = 0; i < kMaxPlayers; ++i)
                    if (m.wins[static_cast<std::size_t>(i)] >= s.wins_needed) m.champion = i;
                if (m.champion >= 0) {
                    m.phase = MatchPhase::MatchOver;
                    m.timer = 0;
                } else {
                    m.phase = MatchPhase::Scoreboard;
                    m.timer = 0;
                }
            }
            break;

        case MatchPhase::Scoreboard:
            ++m.timer;
            if (m.timer >= kScoreboardMaxTicks || (pressed && m.timer >= kScoreboardMinTicks)) start_round(m, s);
            break;

        case MatchPhase::MatchOver:
            ++m.timer;
            if (pressed && m.timer >= kMatchOverMinTicks) m.phase = MatchPhase::Finished;
            break;

        case MatchPhase::Finished: break;
    }
}

std::uint64_t match_hash(const MatchState& m) {
    std::uint64_t h = state_hash(m.game);
    auto mix = [&h](std::int64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= static_cast<std::uint64_t>(v >> (i * 8)) & 0xffu;
            h *= 0x100000001b3ULL;
        }
    };
    mix(static_cast<int>(m.phase));
    mix(m.timer);
    mix(m.round);
    for (int w : m.wins) mix(w);
    mix(m.round_winner);
    mix(m.champion);
    mix(m.world);
    mix(static_cast<std::int64_t>(m.rng.state));
    mix(m.bomb_prev | m.bomb_lock << 8);
    mix(m.stage | m.lives << 8 | m.team << 16);
    mix(m.score);
    mix(m.carry.bombs | m.carry.range << 8 | m.carry.speed_steps << 16 | m.carry.kicks << 24);
    mix(m.carry.shields | m.carry.flame_passes << 8);
    return h;
}

}  // namespace md
