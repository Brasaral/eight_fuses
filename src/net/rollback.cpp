#include "net/rollback.hpp"

#include <algorithm>

namespace md {

namespace {
constexpr std::size_t ring(std::uint32_t tick, int size) { return tick % static_cast<std::uint32_t>(size); }
}  // namespace

Rollback::Rollback(const MatchSettings& settings) : settings_(settings), cur_(match_start(settings)) {}

std::uint32_t Rollback::confirmed_frame() const {
    std::uint32_t c = UINT32_MAX;
    for (int s = 0; s < kMaxPlayers; ++s)
        if (settings_.players & (1u << s)) c = std::min(c, known_until_[static_cast<std::size_t>(s)]);
    return c == UINT32_MAX ? frame_ + kMaxPrediction : c;  // no players: nothing to wait for
}

std::optional<Input> Rollback::input(int slot, std::uint32_t tick) const {
    if (!(settings_.players & (1u << slot))) return Input{0};
    const Slot& sl = slots_[static_cast<std::size_t>(slot)];
    const std::size_t i = ring(tick, kHistory);
    if (sl.tick[i] != tick + 1) return std::nullopt;
    return sl.value[i];
}

bool Rollback::add_input(int slot, std::uint32_t tick, Input in) {
    if (slot < 0 || slot >= kMaxPlayers || !(settings_.players & (1u << slot))) return true;
    const auto s = static_cast<std::size_t>(slot);
    std::uint32_t& known = known_until_[s];
    if (tick < known) return true;
    // Keep inputs within the ring and never overwrite one the simulation may still need.
    const std::uint32_t oldest_needed = std::min(known, frame_ > kSnapshots ? frame_ - kSnapshots : 0u);
    if (tick - oldest_needed >= static_cast<std::uint32_t>(kHistory)) return false;

    Slot& sl = slots_[s];
    const std::size_t i = ring(tick, kHistory);
    if (sl.tick[i] == tick + 1) return true;  // duplicate
    sl.tick[i] = tick + 1;
    sl.value[i] = in;
    while (sl.tick[ring(known, kHistory)] == known + 1) ++known;

    // Already simulated with a guess? Then the past must be redone if the guess was wrong.
    if (tick < frame_ && sl.used[i] != in) rollback_from_ = std::min(rollback_from_, tick);
    return true;
}

Input Rollback::predicted(std::size_t s, std::uint32_t tick) const {
    const Slot& sl = slots_[s];
    const std::size_t i = ring(tick, kHistory);
    if (sl.tick[i] == tick + 1) return sl.value[i];
    // Repeat the last confirmed input.
    const std::uint32_t known = known_until_[s];
    if (known == 0) return 0;
    return sl.value[ring(known - 1, kHistory)];
}

void Rollback::simulate(std::uint32_t tick) {
    Inputs in{};
    for (std::size_t s = 0; s < kMaxPlayers; ++s) {
        if (!(settings_.players & (1u << s))) continue;
        in[s] = predicted(s, tick);
        slots_[s].used[ring(tick, kHistory)] = in[s];
    }
    match_step(cur_, settings_, in);
}

void Rollback::resolve() {
    if (rollback_from_ >= frame_) {
        rollback_from_ = UINT32_MAX;
        return;
    }
    // The prediction limit keeps every mispredicted tick within the snapshot ring.
    const std::uint32_t from = rollback_from_;
    rollback_from_ = UINT32_MAX;
    cur_ = snaps_[ring(from, kSnapshots)];
    for (std::uint32_t t = from; t < frame_; ++t) {
        snaps_[ring(t, kSnapshots)] = cur_;
        simulate(t);
        ++resimulated_;
    }
    ++rollbacks_;
}

void Rollback::advance() {
    resolve();
    snaps_[ring(frame_, kSnapshots)] = cur_;
    simulate(frame_);
    ++frame_;
}

std::vector<std::pair<std::uint32_t, std::uint64_t>> Rollback::take_confirmed_hashes() {
    resolve();
    std::vector<std::pair<std::uint32_t, std::uint64_t>> out;
    const std::uint32_t limit = std::min(confirmed_frame(), frame_);
    while (next_hash_ <= limit) {
        if (next_hash_ + kSnapshots > frame_) {  // still in the snapshot ring
            const MatchState& st = next_hash_ == frame_ ? cur_ : snaps_[ring(next_hash_, kSnapshots)];
            out.emplace_back(next_hash_, match_hash(st));
        }
        next_hash_ += kHashEvery;
    }
    return out;
}

}  // namespace md
