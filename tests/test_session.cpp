#include <doctest/doctest.h>

#include <chrono>
#include <functional>
#include <thread>

#include "net/session.hpp"

using namespace md;
using namespace md::net;

namespace {

constexpr std::uint16_t kTestPort = 37531;

using Nodes = std::vector<Session*>;

bool pump_until(const Nodes& nodes, const std::function<bool()>& done, int max_ms = 3000) {
    for (int ms = 0; ms < max_ms; ++ms) {
        for (Session* n : nodes) n->service();
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

Inputs scripted(const Session& s, std::uint32_t frame) {
    Inputs in{};
    for (std::size_t i = 0; i < s.local_slots().size(); ++i) {
        const int slot = s.local_slots()[i];
        Rng r = Rng::seeded((std::uint64_t{frame / 15} << 8) | static_cast<std::uint64_t>(slot), 9);
        static constexpr Input dirs[5] = {0, in::Up, in::Down, in::Left, in::Right};
        in[i] = dirs[r.below(5)] | (r.chance(1, 6) ? in::Bomb : 0);
    }
    return in;
}

// Confirmed inputs as the host saw them, collected while the match runs
// (the rollback only keeps a short history).
struct Recorder {
    std::vector<Inputs> ticks;
    void pull(const Rollback& rb) {
        while (ticks.size() < rb.confirmed_frame()) {
            const auto t = static_cast<std::uint32_t>(ticks.size());
            Inputs in{};
            for (int slot = 0; slot < kMaxPlayers; ++slot) in[static_cast<std::size_t>(slot)] = rb.input(slot, t).value_or(0);
            ticks.push_back(in);
        }
    }
    // The match replayed without any networking.
    MatchState replay(const MatchSettings& s, std::uint32_t frames) const {
        MatchState m = match_start(s);
        for (std::uint32_t t = 0; t < frames; ++t) match_step(m, s, ticks.at(t));
        return m;
    }
};

// Ticks every node about once per millisecond until all reach `frame` with
// every input confirmed.
bool run_to(const Nodes& nodes, std::uint32_t frame, Recorder& rec) {
    return pump_until(
        nodes,
        [&] {
            bool all = true;
            for (Session* n : nodes) {
                Rollback* rb = n->match();
                if (!rb) return false;
                n->tick(scripted(*n, rb->frame()), rb->frame() < frame);
                if (rb->frame() < frame || rb->confirmed_frame() < frame) all = false;
            }
            rec.pull(*nodes[0]->match());
            return all;
        },
        20000);
}

bool has_event(std::vector<Event>& seen, Session& s, Event::Kind k) {
    for (auto& e : s.take_events()) seen.push_back(e);
    return std::any_of(seen.begin(), seen.end(), [&](const Event& e) { return e.kind == k; });
}

}  // namespace

TEST_CASE("session: host and two clients play the same match over localhost") {
    std::string err;
    auto host = Session::host(kTestPort, 1, err);
    REQUIRE_MESSAGE(host, err);
    auto c1 = Session::join("127.0.0.1", kTestPort, 2, err);
    auto c2 = Session::join("127.0.0.1", kTestPort, 1, err);
    REQUIRE(c1);
    REQUIRE(c2);
    Nodes all{host.get(), c1.get(), c2.get()};

    REQUIRE(pump_until(all, [&] { return c1->connected() && c2->connected() && host->peers().size() == 3; }));
    CHECK(c1->self() != c2->self());

    host->set_lobby_blob({7, 8, 9});
    REQUIRE(pump_until(all, [&] { return c2->lobby_blob() == std::vector<std::uint8_t>{7, 8, 9} && c2->peers().size() == 3; }));

    MatchSettings s;
    s.rules.arena.w = 15;
    s.rules.arena.h = 11;
    s.wins_needed = 9;
    s.seed = 2024;
    host->start_match(s);
    REQUIRE(pump_until(all, [&] { return c1->match() && c2->match(); }));
    CHECK(host->match()->settings().players == 0b1111);
    CHECK(c1->match()->settings() == host->match()->settings());
    CHECK(c1->local_slots().size() == 2);
    CHECK(c2->local_slots() == std::vector<int>{3});

    const std::uint32_t n = 900;
    Recorder rec;
    REQUIRE(run_to(all, n, rec));
    const MatchState ref = rec.replay(host->match()->settings(), n);
    for (Session* node : all) CHECK(node->match()->state() == ref);

    std::vector<Event> seen;
    CHECK_FALSE(has_event(seen, *host, Event::Kind::Desync));

    SUBCASE("a client leaving mid-match: the host keeps its slot idle and the rest stay in sync") {
        c2.reset();
        Nodes left{host.get(), c1.get()};
        std::vector<Event> h_events;
        REQUIRE(pump_until(left, [&] {
            for (Session* node : left) node->tick(scripted(*node, node->match()->frame()), false);
            rec.pull(*host->match());
            return has_event(h_events, *host, Event::Kind::PeerLeft);
        }, 10000));
        REQUIRE(run_to(left, n + 600, rec));
        const MatchState ref2 = rec.replay(host->match()->settings(), n + 600);
        CHECK(host->match()->state() == ref2);
        CHECK(c1->match()->state() == ref2);
        std::vector<Event> c_events;
        CHECK(has_event(c_events, *c1, Event::Kind::PeerLeft));
    }

    SUBCASE("abort sends everyone back to the lobby") {
        host->abort_match();
        std::vector<Event> c_events;
        REQUIRE(pump_until(all, [&] { return has_event(c_events, *c1, Event::Kind::MatchAborted); }));
        CHECK_FALSE(c1->match());
        CHECK_FALSE(host->match());
    }
}

TEST_CASE("session: a ninth machine is told the game is full") {
    std::string err;
    auto host = Session::host(kTestPort + 1, 1, err);
    REQUIRE(host);
    auto c = Session::join("127.0.0.1", kTestPort + 1, 1, err);
    REQUIRE(c);
    std::vector<std::unique_ptr<Session>> extra;
    for (int i = 0; i < 7; ++i) extra.push_back(Session::join("127.0.0.1", kTestPort + 1, 1, err));
    Nodes nodes{host.get(), c.get()};
    for (auto& e : extra) nodes.push_back(e.get());
    std::vector<Event> seen;
    REQUIRE(pump_until(nodes, [&] {
        for (auto& e : extra) {
            for (auto& ev : e->take_events()) seen.push_back(ev);
        }
        return std::any_of(seen.begin(), seen.end(), [](const Event& e) { return e.kind == Event::Kind::Rejected; });
    }));
    CHECK(host->peers().size() == 8);
    auto rej = std::find_if(seen.begin(), seen.end(), [](const Event& e) { return e.kind == Event::Kind::Rejected; });
    CHECK(rej->text == "GAME IS FULL");
}
