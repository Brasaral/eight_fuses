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

TEST_CASE("input seats: the device that chose the game plays alone as player 1") {
    LocalInput in;
    CHECK(in.last_menu_source() == kb(0));  // nothing touched yet: W A S D
    in.join(kb(2));
    in.join(kb(3));
    in.seat_only(kb(1));
    REQUIRE(in.players() == 1);
    CHECK(in.source(0) == kb(1));
    CHECK(in.join(kb(0)) == 1);  // the others join after it
}

TEST_CASE("input seats: at most eight") {
    LocalInput in;
    for (int i = 0; i < 4; ++i) in.join(kb(i));
    CHECK(in.players() == 4);
    in.seat_default(kMaxPlayers + 1);  // no gamepads here: the four layouts
    CHECK(in.players() == 4);
}

TEST_CASE("input menus: only W A S D, the arrows and gamepads drive them") {
    static bool keys[SDL_SCANCODE_COUNT];
    LocalInput::fake_keyboard(keys);
    LocalInput in;
    keys[SDL_SCANCODE_DOWN] = true;
    CHECK(in.poll_menu() == in::Down);
    CHECK(in.last_menu_source() == kb(1));
    keys[SDL_SCANCODE_DOWN] = false;
    keys[SDL_SCANCODE_K] = true;  // I J K L: joins with O, never steers menus
    CHECK(in.poll_menu() == 0);
    keys[SDL_SCANCODE_K] = false;
    keys[SDL_SCANCODE_SPACE] = true;
    CHECK(in.poll_menu() == in::Bomb);
    CHECK(in.last_menu_source() == kb(0));
    CHECK(in.poll_menu(false) == 0);  // typing an address: letters and Space type
    in.seat_only(kb(1));
    CHECK(in.poll_menu(true, true) == 0);  // seated only: W A S D has not joined
    keys[SDL_SCANCODE_SPACE] = false;
    keys[SDL_SCANCODE_RETURN] = true;  // Enter confirms for anyone
    CHECK(in.poll_menu(true, true) == (in::Bomb | btn::Start));
    keys[SDL_SCANCODE_RETURN] = false;
    LocalInput::fake_keyboard(nullptr);
}
