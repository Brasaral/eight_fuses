#include <doctest/doctest.h>

#include "net/version.hpp"
#include "net/protocol.hpp"

using namespace md;
using namespace md::net;

TEST_CASE("protocol: integers are little-endian and round-trip") {
    Writer w(Msg::Hash);
    w.u16(0x1234);
    w.u32(0xdeadbeef);
    w.u64(0x0102030405060708ULL);
    w.i32(-5);
    w.str("hello");
    const auto& d = w.data();
    CHECK(d[0] == static_cast<std::uint8_t>(Msg::Hash));
    CHECK(d[1] == 0x34);
    CHECK(d[2] == 0x12);
    Reader r(d.data(), d.size());
    CHECK(r.u8() == static_cast<std::uint8_t>(Msg::Hash));
    CHECK(r.u16() == 0x1234);
    CHECK(r.u32() == 0xdeadbeef);
    CHECK(r.u64() == 0x0102030405060708ULL);
    CHECK(r.i32() == -5);
    CHECK(r.str() == "hello");
    CHECK(r.ok());
    CHECK(r.at_end());
    r.u8();
    CHECK_FALSE(r.ok());
}

TEST_CASE("protocol: match settings round-trip") {
    MatchSettings s;
    s.rules.arena.w = 21;
    s.rules.arena.h = 15;
    s.rules.time_limit_ticks = 1234;
    s.rules.sudden_death = false;
    s.rules.drop_weights[3] = 77;
    s.rules.enabled_items = 0x216;
    s.rules.kick_speed = 50;
    s.rules.mode = GameMode::Coop;
    s.rules.friendly_fire = false;
    s.rules.speed_percent = 75;
    s.own_bomb_colors = true;
    s.rules.arena.auto_size = true;
    s.rules.arena.auto_large = true;
    s.rules.arena.auto_fit = true;
    s.team_lives = 7;
    s.rules.coop_extra_items = 3;
    s.rules.coop_lives_per_player = true;
    s.rules.coop_respawn = true;
    s.rules.coop_respawn_ticks = 1800;
    s.rules.machine = {0, 0, 1, 2, 2, 0xff, 0xff, 3};
    s.wins_needed = 5;
    s.world = 0;
    s.players = 0b10110111;
    s.seed = 0xabcdef0123456789ULL;
    Writer w(Msg::Start);
    write_settings(w, s);
    Reader r(w.data().data(), w.data().size());
    r.u8();
    CHECK(read_settings(r) == s);
    CHECK(r.ok());
    CHECK(r.at_end());
}

TEST_CASE("protocol: inputs round-trip and truncated packets are rejected") {
    InputsMsg m;
    m.match_id = 3;
    m.frame = 999;
    m.acks = {{0, 100}, {2, 98}};
    m.streams.push_back({1, 90, 2, {1, 2, 3, 4, 5, 6}});
    m.streams.push_back({2, 95, 1, {16, 0}});
    const auto bytes = encode(m);
    Reader r(bytes.data(), bytes.size());
    CHECK(r.u8() == static_cast<std::uint8_t>(Msg::Inputs));
    auto back = decode_inputs(r);
    REQUIRE(back);
    CHECK(*back == m);

    Reader cut(bytes.data(), bytes.size() - 3);
    cut.u8();
    CHECK_FALSE(decode_inputs(cut));
}

TEST_CASE("protocol: slots go to the host first, then clients by id, eight at most") {
    auto owner = assign_slots({{3, 2}, {0, 2}, {1, 3}, {2, 4}});
    CHECK(owner == std::array<std::uint8_t, 8>{0, 0, 1, 1, 1, 2, 2, 2});
    owner = assign_slots({{0, 1}});
    CHECK(owner[0] == 0);
    CHECK(owner[1] == kNoOwner);
}

TEST_CASE("version label: version and fingerprint, as shown to players") {
    CHECK(md::version_label("1.2.3", 0x00ab12cdu) == "1.2.3 00AB12CD");
    CHECK(md::version_label().rfind(md::game_version(), 0) == 0);
}
