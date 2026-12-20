#include <doctest/doctest.h>

#include "input/local_input.hpp"

using namespace md;

namespace {
using S = LocalInput::Source;
S kb(int k) { return {S::Kind::Keyboard, k, 0}; }
}  // namespace

TEST_CASE("input seats: devices join in order, once each, and leave") {
    LocalInput in;  // no gamepads without SDL's gamepad subsystem
    CHECK(in.players() == 0);
    CHECK(in.join(kb(2)) == 0);
    CHECK(in.join(kb(0)) == 1);
    CHECK(in.join(kb(2)) == -1);  // already seated
    CHECK(in.source(0) == kb(2));
    CHECK(in.seat_of(kb(0)) == 1);
    in.leave(0);  // later seats move up
    CHECK(in.players() == 1);
    CHECK(in.source(0) == kb(0));
    CHECK(in.source(5).kind == S::Kind::None);
}

TEST_CASE("input seats: remembered between runs; a gamepad seat waits for a pad") {
    LocalInput in;
    in.restore_seats({"k1", "pad", "k3", "k1", "junk"});
    REQUIRE(in.players() == 3);  // k1 twice counts once
    CHECK(in.source(0) == kb(1));
    CHECK(in.source(1).vacant());  // no pad connected
    CHECK(in.source(2) == kb(3));
    CHECK(in.save_seats() == std::vector<std::string>{"k1", "pad", "k3"});
    in.compact();  // continuing without the pad drops its seat
    CHECK(in.save_seats() == std::vector<std::string>{"k1", "k3"});
}

TEST_CASE("input seats: at most eight") {
    LocalInput in;
    in.restore_seats({"pad", "pad", "pad", "pad", "pad", "pad", "pad", "pad", "pad"});
    CHECK(in.players() == kMaxPlayers);
    CHECK(in.join(kb(0)) == -1);
}
