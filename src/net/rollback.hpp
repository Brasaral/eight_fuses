#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "core/match.hpp"

namespace md {

// Rollback netcode for one match, independent of any transport.
//
// Every slot's inputs arrive per tick, local ones a few ticks ahead (input
// delay) and remote ones late. The match is simulated with the inputs known so
// far; a missing input is predicted by repeating that slot's last confirmed
// one. When a late input differs from what was predicted, the state is
// restored from the snapshot of that tick and re-simulated up to the present.
class Rollback {
public:
    static constexpr int kMaxPrediction = 15;  // ticks we may run ahead of confirmed inputs
    static constexpr int kHistory = 256;       // input ring per slot (ticks)
    static constexpr int kSnapshots = 32;      // > kMaxPrediction
    static constexpr int kHashEvery = 30;      // ticks between desync checks

    explicit Rollback(const MatchSettings& settings);

    const MatchSettings& settings() const { return settings_; }
    const MatchState& state() const { return cur_; }

    // Next tick to simulate (= ticks simulated so far).
    std::uint32_t frame() const { return frame_; }

    // All inputs of all slots are known for every tick before this.
    std::uint32_t confirmed_frame() const;

    // Every tick before this has a known input for the slot.
    std::uint32_t known_until(int slot) const { return known_until_[static_cast<std::size_t>(slot)]; }
    std::optional<Input> input(int slot, std::uint32_t tick) const;

    // Records an input. Duplicates and inputs older than known_until are ignored;
    // inputs too far ahead (beyond the history ring) are dropped and false is returned.
    bool add_input(int slot, std::uint32_t tick, Input in);

    bool can_advance() const {
        const std::uint32_t c = confirmed_frame();
        return c >= frame_ || frame_ - c < kMaxPrediction;
    }

    // Re-simulates from a mispredicted tick, then steps one tick forward.
    void advance();

    // Re-simulates from a mispredicted tick, if any.
    void resolve();

    // Hashes of the state at the start of every kHashEvery-th tick once all
    // inputs before it are confirmed: (tick, hash). Each is returned once.
    std::vector<std::pair<std::uint32_t, std::uint64_t>> take_confirmed_hashes();

    int rollback_count() const { return rollbacks_; }
    int resimulated_ticks() const { return resimulated_; }

private:
    struct Slot {
        std::array<Input, kHistory> value{};
        std::array<std::uint32_t, kHistory> tick{};  // tick stored at that ring position, +1 (0 = empty)
        std::array<Input, kHistory> used{};          // what the simulation used for that tick
    };

    Input predicted(std::size_t slot, std::uint32_t tick) const;
    void simulate(std::uint32_t tick);

    MatchSettings settings_;
    MatchState cur_;
    std::uint32_t frame_ = 0;
    std::array<Slot, kMaxPlayers> slots_{};
    std::array<std::uint32_t, kMaxPlayers> known_until_{};
    std::array<MatchState, kSnapshots> snaps_{};
    std::uint32_t rollback_from_ = UINT32_MAX;
    std::uint32_t next_hash_ = kHashEvery;
    int rollbacks_ = 0;
    int resimulated_ = 0;
};

}  // namespace md
