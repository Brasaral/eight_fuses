#include <doctest/doctest.h>

#include <deque>
#include <map>
#include <memory>

#include "net/rollback.hpp"

using namespace md;

namespace {

MatchSettings settings4() {
    MatchSettings s;
    s.rules.arena.w = 15;
    s.rules.arena.h = 11;
    s.rules.time_limit_ticks = 40 * kTicksPerSecond;
    s.wins_needed = 2;
    s.players = 0b1111;
    s.seed = 99;
    return s;
}

// Scripted inputs: a pure function of (slot, tick), so a plain simulation can
// replay exactly what the peers pressed.
Input scripted(int slot, std::uint32_t tick) {
    Rng r = Rng::seeded((std::uint64_t{tick / 20} << 8) | static_cast<std::uint64_t>(slot), 3);
    static constexpr Input dirs[5] = {0, in::Up, in::Down, in::Left, in::Right};
    Input v = dirs[r.below(5)];
    Rng b = Rng::seeded((std::uint64_t{tick} << 8) | static_cast<std::uint64_t>(slot), 5);
    if (b.chance(1, 25)) v |= in::Bomb;
    return v;
}

struct Msg {
    int to;
    std::uint32_t arrive;
    int slot;
    std::uint32_t tick;
    Input v;
};

struct Peer {
    std::unique_ptr<Rollback> rb;
    std::vector<int> slots;
    std::uint32_t next_local = 0;
    std::map<std::uint32_t, std::uint64_t> hashes;
};

// Runs peers on a shared clock over a lossy, laggy link. Returns peers after
// every input has been delivered and simulated up to `ticks`.
std::vector<Peer> run_peers(const MatchSettings& s, const std::vector<std::vector<int>>& owners, std::uint32_t ticks,
                            int max_delay, int loss_percent, int input_delay) {
    std::vector<Peer> peers(owners.size());
    for (std::size_t p = 0; p < owners.size(); ++p) {
        peers[p].rb = std::make_unique<Rollback>(s);
        peers[p].slots = owners[p];
    }
    std::deque<Msg> wire;
    Rng net = Rng::seeded(1234);

    for (std::uint32_t clock = 0; clock < ticks * 4; ++clock) {
        bool done = true;
        for (std::size_t p = 0; p < peers.size(); ++p) {
            Peer& me = peers[p];
            Rollback& rb = *me.rb;
            // local inputs, `input_delay` ticks ahead
            while (me.next_local < std::min(ticks, rb.frame() + static_cast<std::uint32_t>(input_delay) + 1)) {
                for (int slot : me.slots) rb.add_input(slot, me.next_local, scripted(slot, me.next_local));
                ++me.next_local;
            }
            if (rb.frame() < ticks && rb.can_advance()) rb.advance();
            for (auto [t, h] : rb.take_confirmed_hashes()) me.hashes[t] = h;
            if (rb.frame() < ticks || rb.confirmed_frame() < ticks) done = false;

            // send everything recent to everyone (redundancy covers losses)
            for (std::size_t q = 0; q < peers.size(); ++q) {
                if (q == p) continue;
                const std::uint32_t from = me.next_local > 40 ? me.next_local - 40 : 0;
                for (std::uint32_t t = from; t < me.next_local; ++t)
                    for (int slot : me.slots) {
                        if (net.below(100) < static_cast<std::uint32_t>(loss_percent)) continue;
                        wire.push_back({static_cast<int>(q), clock + 1 + net.below(static_cast<std::uint32_t>(max_delay) + 1),
                                        slot, t, *rb.input(slot, t)});
                    }
            }
        }
        for (auto it = wire.begin(); it != wire.end();) {
            if (it->arrive <= clock) {
                peers[static_cast<std::size_t>(it->to)].rb->add_input(it->slot, it->tick, it->v);
                it = wire.erase(it);
            } else {
                ++it;
            }
        }
        if (done) break;
    }
    for (auto& p : peers) {
        p.rb->resolve();
        for (auto [t, h] : p.rb->take_confirmed_hashes()) p.hashes[t] = h;
    }
    return peers;
}

MatchState reference(const MatchSettings& s, std::uint32_t ticks) {
    MatchState m = match_start(s);
    for (std::uint32_t t = 0; t < ticks; ++t) {
        Inputs in{};
        for (int slot = 0; slot < kMaxPlayers; ++slot)
            if (s.players & (1u << slot)) in[static_cast<std::size_t>(slot)] = scripted(slot, t);
        match_step(m, s, in);
    }
    return m;
}

}  // namespace

TEST_CASE("rollback: a lone peer with every input known matches a plain simulation") {
    const MatchSettings s = settings4();
    auto peers = run_peers(s, {{0, 1, 2, 3}}, 900, 0, 0, 0);
    CHECK(peers[0].rb->state() == reference(s, 900));
    CHECK(peers[0].rb->rollback_count() == 0);
}

TEST_CASE("rollback: peers over a laggy, lossy link end identical to a plain simulation") {
    const MatchSettings s = settings4();
    const std::uint32_t ticks = 2400;
    auto peers = run_peers(s, {{0}, {1, 2}, {3}}, ticks, 8, 20, 2);
    const MatchState ref = reference(s, ticks);
    for (auto& p : peers) {
        CHECK(p.rb->frame() == ticks);
        CHECK(p.rb->confirmed_frame() >= ticks);
        CHECK(p.rb->state() == ref);
        CHECK(p.rb->rollback_count() > 0);  // the link really did force rollbacks
    }
    // every peer reports the same desync hashes
    REQUIRE(peers[0].hashes.size() > 10);
    CHECK(peers[0].hashes == peers[1].hashes);
    CHECK(peers[0].hashes == peers[2].hashes);
}

TEST_CASE("rollback: prediction stops at the limit without remote inputs") {
    const MatchSettings s = settings4();
    Rollback rb(s);
    for (std::uint32_t t = 0; t < 100; ++t) rb.add_input(0, t, 0);
    int steps = 0;
    while (rb.can_advance() && steps < 100) {
        rb.advance();
        ++steps;
    }
    CHECK(steps == Rollback::kMaxPrediction);
    // inputs of the other slots arriving unblock it
    for (int slot = 1; slot < 4; ++slot)
        for (std::uint32_t t = 0; t < 10; ++t) rb.add_input(slot, t, in::Left);
    CHECK(rb.confirmed_frame() == 10);
    CHECK(rb.can_advance());
}

TEST_CASE("rollback: a late input that differs from the prediction rewrites the past") {
    MatchSettings s = settings4();
    s.players = 0b11;
    Rollback rb(s);
    // skip the countdown with everything known
    for (std::uint32_t t = 0; t < kCountdownTicks + 5; ++t) {
        rb.add_input(0, t, 0);
        rb.add_input(1, t, 0);
        rb.advance();
    }
    const std::uint32_t t0 = rb.frame();
    for (std::uint32_t t = t0; t < t0 + 10; ++t) rb.add_input(0, t, 0);
    for (int i = 0; i < 10; ++i) rb.advance();  // slot 1 predicted: standing still
    const int x_before = rb.state().game.players[1].x;
    for (std::uint32_t t = t0; t < t0 + 10; ++t) rb.add_input(1, t, in::Left);  // slot 1 starts bottom-right
    rb.resolve();
    CHECK(rb.rollback_count() == 1);
    CHECK(rb.state().game.players[1].x < x_before);
}
