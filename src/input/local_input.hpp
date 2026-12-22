#pragma once
#include <array>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "core/game.hpp"

namespace md {

// Menu buttons beside the game's bits (in::Up .. in::Bomb). in::Bomb doubles
// as "confirm". Never sent to the game.
namespace btn {
inline constexpr Input Back = 32, Start = 64;
inline constexpr Input Game = 31;  // the bits the game sees
}  // namespace btn

// Keyboards and gamepads, and which one plays which player ("seats").
//
// Keyboard layouts (several players can share one keyboard):
//   K1: W A S D + Space (or Left Ctrl), Q leaves
//   K2: arrows + Right Ctrl (or Enter), Right Shift leaves
//   K3: I J K L + O, U leaves
//   K4: numpad 8 4 5 6 + numpad 0, numpad Enter leaves
// Gamepads: d-pad or left stick + A (B also bombs in a match); in menus
// A confirms, B goes back, Start starts / pauses.
// Esc is Back and Enter is Start (and confirm) for menus.
//
// Menus are driven by W A S D, the arrows and gamepads. Choosing a game on the
// title screen seats the device that chose it as player 1; the others join in
// the setup menu or lobby with their bomb button. Seat N plays player N+1.
class LocalInput {
public:
    struct Source {
        enum class Kind { Keyboard, Gamepad, None } kind = Kind::None;
        int keyboard = 0;           // 0-3
        SDL_JoystickID gamepad = 0;  // 0 for a gamepad seat whose pad is gone
        std::string label() const;
        bool vacant() const { return kind == Kind::Gamepad && gamepad == 0; }
        bool operator==(const Source&) const = default;
    };

    LocalInput();
    ~LocalInput();

    void handle_event(const SDL_Event& e);  // gamepad hot-plug

    // ---- seats
    int players() const { return static_cast<int>(seats_.size()); }
    const Source& source(int seat) const;
    int seat_of(const Source& s) const;  // -1 if not seated
    int join(const Source& s);           // the seat taken, or -1 (full, or already seated)
    void leave(int seat);                // later seats move up
    void compact();                      // drop gamepad seats whose pad is gone
    void seat_default(int n);            // gamepads first, then keyboard layouts (testing, demo)
    void seat_only(const Source& s);     // s alone plays (player 1)

    // ---- devices
    std::vector<Source> devices() const;  // keyboard layouts, then connected gamepads
    Input read_game(const Source& s) const;
    // Setup menu and lobby: the device's own join (bomb) and leave buttons.
    bool join_pressed(const Source& s) const;
    bool leave_pressed(const Source& s) const;

    Inputs poll() const;  // the game's bits per seat
    // Menus: directions, confirm, Back and Start from W A S D (+ Space), the
    // arrows (+ Right Ctrl / Enter) and every gamepad together; Esc is Back and
    // Enter is Start and confirm. letters = false leaves out W A S D (a text
    // field is open). seated_only: only seated devices, and only player 1's
    // gamepad B is Back (another seated pad's B leaves its seat).
    Input poll_menu(bool letters = true, bool seated_only = false);
    // The device that last moved or pressed something in poll_menu (W A S D by default).
    const Source& last_menu_source() const { return last_menu_; }
    // During a match: Esc or a gamepad's Start (Enter and B are bomb buttons there).
    bool pause_pressed() const;

    // Testing (--press): read this keyboard state instead of the real one.
    static void fake_keyboard(const bool* keys);
    static bool key_down(SDL_Scancode k);

private:
    std::vector<SDL_Gamepad*> pads_;
    std::vector<Source> seats_;
    Source last_menu_{Source::Kind::Keyboard, 0, 0};
};

}  // namespace md
