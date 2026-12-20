#include <doctest/doctest.h>

#include <chrono>
#include <thread>

#include "net/discovery.hpp"
#include "net/session.hpp"
#include "net/version.hpp"

using namespace md;
using namespace md::net;

namespace {

constexpr std::uint16_t kGamePort = 37541;
constexpr std::uint16_t kSearchPort = 37552;

// Runs host sessions and a browser for up to max_ms of real time.
template <class Done>
bool search(LanBrowser& b, std::vector<Session*> hosts, std::uint32_t& now, Done done, int max_ms = 3000) {
    for (int ms = 0; ms < max_ms; ++ms, ++now) {
        for (Session* h : hosts) h->service();
        b.poll(now);
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

}  // namespace

TEST_CASE("LAN discovery: a browser finds hosting sessions and forgets them when they close") {
    std::string err;
    auto a = Session::host(kGamePort, 2, err, kSearchPort);
    REQUIRE(a);
    auto b = Session::host(kGamePort + 1, 1, err, kSearchPort);  // second host, same machine
    REQUIRE(b);
    auto browser = LanBrowser::open(kSearchPort);
    REQUIRE(browser);

    std::uint32_t now = 1000;
    REQUIRE(search(*browser, {a.get(), b.get()}, now, [&] { return browser->games().size() == 2; }));
    const auto& games = browser->games();
    CHECK(games[0].info.name == machine_name());
    CHECK(games[0].compatible);
    CHECK(games[0].version == version_label());
    CHECK(games[0].id != games[1].id);
    std::vector<std::uint16_t> ports{games[0].info.game_port, games[1].info.game_port};
    std::sort(ports.begin(), ports.end());
    CHECK(ports == std::vector<std::uint16_t>{kGamePort, static_cast<std::uint16_t>(kGamePort + 1)});
    for (const auto& g : games) {
        CHECK(g.info.players == (g.info.game_port == kGamePort ? 2 : 1));
        CHECK_FALSE(g.info.in_match);
        CHECK_FALSE(g.address.empty());
    }

    // A client joining shows up as more players.
    auto c = Session::join("127.0.0.1", kGamePort, 3, err);
    REQUIRE(c);
    REQUIRE(search(*browser, {a.get(), b.get(), c.get()}, now, [&] {
        for (const auto& g : browser->games())
            if (g.info.game_port == kGamePort && g.info.players == 5) return true;
        return false;
    }));

    // The second host closes: its entry goes stale and disappears.
    b.reset();
    REQUIRE(search(*browser, {a.get(), c.get()}, now, [&] { return browser->games().size() == 1; }, 6000));
    CHECK(browser->games()[0].info.game_port == kGamePort);
}

TEST_CASE("LAN discovery: machine_name is printable upper case") {
    const std::string n = machine_name();
    CHECK_FALSE(n.empty());
    CHECK(n.size() <= 20);
    for (char ch : n) CHECK_FALSE(std::islower(static_cast<unsigned char>(ch)));
}
