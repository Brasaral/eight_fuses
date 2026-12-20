#include "input/local_input.hpp"

#include <algorithm>

namespace md {

namespace {

struct KeyLayout {
    SDL_Scancode up, down, left, right, bomb, bomb2, leave;
};

constexpr KeyLayout kLayouts[4] = {
    {SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D, SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL,
     SDL_SCANCODE_Q},
    {SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_RCTRL,
     SDL_SCANCODE_RETURN, SDL_SCANCODE_RSHIFT},
    {SDL_SCANCODE_I, SDL_SCANCODE_K, SDL_SCANCODE_J, SDL_SCANCODE_L, SDL_SCANCODE_O, SDL_SCANCODE_O,
     SDL_SCANCODE_U},
    {SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_0,
     SDL_SCANCODE_KP_0, SDL_SCANCODE_KP_ENTER},
};

constexpr const char* kLayoutNames[4] = {"WASD+SPACE", "ARROWS+RCTRL", "IJKL+O", "NUMPAD+0"};

constexpr Sint16 kStickDeadzone = 12000;

const LocalInput::Source kNone{};

const bool* g_fake_keys = nullptr;

const bool* keys() { return g_fake_keys ? g_fake_keys : SDL_GetKeyboardState(nullptr); }

}  // namespace

std::string LocalInput::Source::label() const {
    switch (kind) {
        case Kind::Keyboard: return kLayoutNames[keyboard];
        case Kind::Gamepad: {
            if (gamepad == 0) return "GAMEPAD GONE";
            const char* n = SDL_GetGamepadNameForID(gamepad);
            return n ? n : "GAMEPAD";
        }
        default: return "-";
    }
}

LocalInput::LocalInput() {
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; ++i)
            if (SDL_Gamepad* g = SDL_OpenGamepad(ids[i])) pads_.push_back(g);
        SDL_free(ids);
    }
}

LocalInput::~LocalInput() {
    for (SDL_Gamepad* g : pads_) SDL_CloseGamepad(g);
}

void LocalInput::handle_event(const SDL_Event& e) {
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
        for (SDL_Gamepad* g : pads_)
            if (SDL_GetGamepadID(g) == e.gdevice.which) return;  // opened at start-up already
        SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which);
        if (!g) return;
        pads_.push_back(g);
        // a pad coming back takes over a seat left by one that went away
        for (Source& s : seats_)
            if (s.vacant()) {
                s.gamepad = e.gdevice.which;
                break;
            }
    } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
        auto it = std::find_if(pads_.begin(), pads_.end(),
                               [&](SDL_Gamepad* g) { return SDL_GetGamepadID(g) == e.gdevice.which; });
        if (it != pads_.end()) {
            SDL_CloseGamepad(*it);
            pads_.erase(it);
        }
        // the seat stays (a match may be running): it waits for a pad
        for (Source& s : seats_)
            if (s.kind == Source::Kind::Gamepad && s.gamepad == e.gdevice.which) s.gamepad = 0;
    }
}

// ---------------------------------------------------------------- seats

const LocalInput::Source& LocalInput::source(int seat) const {
    return seat >= 0 && seat < players() ? seats_[static_cast<std::size_t>(seat)] : kNone;
}

int LocalInput::seat_of(const Source& s) const {
    for (int i = 0; i < players(); ++i)
        if (seats_[static_cast<std::size_t>(i)] == s) return i;
    return -1;
}

int LocalInput::join(const Source& s) {
    if (s.kind == Source::Kind::None || seat_of(s) >= 0) return -1;
    if (s.kind == Source::Kind::Gamepad)  // a pad first takes back a seat whose pad went away
        for (int i = 0; i < players(); ++i)
            if (seats_[static_cast<std::size_t>(i)].vacant()) {
                seats_[static_cast<std::size_t>(i)] = s;
                return i;
            }
    if (players() >= kMaxPlayers) return -1;
    seats_.push_back(s);
    return players() - 1;
}

void LocalInput::leave(int seat) {
    if (seat >= 0 && seat < players()) seats_.erase(seats_.begin() + seat);
}

void LocalInput::compact() {
    std::erase_if(seats_, [](const Source& s) { return s.vacant(); });
}

void LocalInput::seat_default(int n) {
    seats_.clear();
    for (SDL_Gamepad* g : pads_) seats_.push_back({Source::Kind::Gamepad, 0, SDL_GetGamepadID(g)});
    for (int k = 0; k < 4; ++k) seats_.push_back({Source::Kind::Keyboard, k, 0});
    seats_.resize(static_cast<std::size_t>(std::clamp(std::min(n, static_cast<int>(seats_.size())), 0, kMaxPlayers)));
}

std::vector<std::string> LocalInput::save_seats() const {
    std::vector<std::string> out;
    for (const Source& s : seats_)
        out.push_back(s.kind == Source::Kind::Keyboard ? "k" + std::to_string(s.keyboard) : "pad");
    return out;
}

void LocalInput::restore_seats(const std::vector<std::string>& saved) {
    seats_.clear();
    std::size_t next_pad = 0;
    for (const std::string& v : saved) {
        if (players() >= kMaxPlayers) break;
        if (v.size() == 2 && v[0] == 'k' && v[1] >= '0' && v[1] <= '3') {
            const Source s{Source::Kind::Keyboard, v[1] - '0', 0};
            if (seat_of(s) < 0) seats_.push_back(s);
        } else if (v == "pad") {
            // no pad (yet) for it: a vacant seat that the next pad to join or connect takes
            const SDL_JoystickID id = next_pad < pads_.size() ? SDL_GetGamepadID(pads_[next_pad++]) : 0;
            seats_.push_back({Source::Kind::Gamepad, 0, id});
        }
    }
}

// ---------------------------------------------------------------- devices

std::vector<LocalInput::Source> LocalInput::devices() const {
    std::vector<Source> out;
    for (int k = 0; k < 4; ++k) out.push_back({Source::Kind::Keyboard, k, 0});
    for (SDL_Gamepad* g : pads_) out.push_back({Source::Kind::Gamepad, 0, SDL_GetGamepadID(g)});
    return out;
}

Input LocalInput::read_game(const Source& s) const {
    Input v = 0;
    if (s.kind == Source::Kind::Keyboard) {
        const bool* k = keys();
        const KeyLayout& l = kLayouts[s.keyboard];
        if (k[l.up]) v |= in::Up;
        if (k[l.down]) v |= in::Down;
        if (k[l.left]) v |= in::Left;
        if (k[l.right]) v |= in::Right;
        if (k[l.bomb] || k[l.bomb2]) v |= in::Bomb;
    } else if (s.kind == Source::Kind::Gamepad) {
        SDL_Gamepad* g = s.gamepad ? SDL_GetGamepadFromID(s.gamepad) : nullptr;
        if (!g) return 0;
        const Sint16 ax = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX);
        const Sint16 ay = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP) || ay < -kStickDeadzone) v |= in::Up;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ay > kStickDeadzone) v |= in::Down;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || ax < -kStickDeadzone) v |= in::Left;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || ax > kStickDeadzone) v |= in::Right;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST))
            v |= in::Bomb;
    }
    return v;
}

bool LocalInput::join_pressed(const Source& s) const {
    if (s.kind == Source::Kind::Keyboard) return keys()[kLayouts[s.keyboard].bomb];
    SDL_Gamepad* g = s.kind == Source::Kind::Gamepad && s.gamepad ? SDL_GetGamepadFromID(s.gamepad) : nullptr;
    return g && SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH);
}

bool LocalInput::leave_pressed(const Source& s) const {
    if (s.kind == Source::Kind::Keyboard) return keys()[kLayouts[s.keyboard].leave];
    SDL_Gamepad* g = s.kind == Source::Kind::Gamepad && s.gamepad ? SDL_GetGamepadFromID(s.gamepad) : nullptr;
    return g && SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST);
}

void LocalInput::fake_keyboard(const bool* k) { g_fake_keys = k; }
bool LocalInput::key_down(SDL_Scancode k) { return keys()[k]; }

bool LocalInput::pause_pressed() const {
    if (keys()[SDL_SCANCODE_ESCAPE]) return true;
    for (SDL_Gamepad* g : pads_)
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_START)) return true;
    return false;
}

Inputs LocalInput::poll() const {
    Inputs out{};
    for (int i = 0; i < players() && i < kMaxPlayers; ++i)
        out[static_cast<std::size_t>(i)] = read_game(seats_[static_cast<std::size_t>(i)]);
    return out;
}

Input LocalInput::poll_menu(bool letters) const {
    Input any = 0;
    for (int k = 0; k < 4; ++k)
        if (letters || k == 1) any |= read_game({Source::Kind::Keyboard, k, 0});
    const bool* k = keys();
    if (k[SDL_SCANCODE_ESCAPE]) any |= btn::Back;
    if (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER]) any |= btn::Start | in::Bomb;
    for (SDL_Gamepad* g : pads_) {
        // a pad's B is Back in menus, not confirm
        Input v = read_game({Source::Kind::Gamepad, 0, SDL_GetGamepadID(g)}) & ~in::Bomb;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH)) v |= in::Bomb;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_BACK))
            v |= btn::Back;
        if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_START)) v |= btn::Start;
        any |= static_cast<Input>(v);
    }
    return any;
}

}  // namespace md
