// Join screen: every keyboard layout and gamepad takes a seat by pressing its
// bomb button, and leaves with its own leave button. Seat N plays player N+1.
#include <algorithm>
#include <cstdio>

#include "app/app.hpp"

namespace md {

void App::open_join(After next) {
    after_join = next;
    mode = Mode::Join;
    menu_prev = 0xff;
    join_notice = 0;
    // buttons already down (the one that opened this screen) count once released
    join_held.clear();
    for (const auto& d : input->devices())
        if (input->join_pressed(d) || input->leave_pressed(d)) join_held.push_back(d);
}

void App::join_tick() {
    if (join_notice > 0) --join_notice;
    const Input act = nav(input->poll_menu());

    // Back: Esc, or B on a pad without a seat (a seated pad's B leaves its seat)
    bool back_now = false;
    if (act & btn::Back) {
        back_now = LocalInput::key_down(SDL_SCANCODE_ESCAPE);
        for (const auto& d : input->devices())
            if (d.kind == LocalInput::Source::Kind::Gamepad && input->leave_pressed(d) && input->seat_of(d) < 0)
                back_now = true;
    }

    std::vector<LocalInput::Source> held;
    for (const auto& d : input->devices()) {
        const bool j = input->join_pressed(d), l = input->leave_pressed(d);
        if (!j && !l) continue;
        held.push_back(d);
        if (std::find(join_held.begin(), join_held.end(), d) != join_held.end()) continue;  // still the same press
        const int seat = input->seat_of(d);
        if (j && seat < 0) {
            if (input->join(d) >= 0 && sound) sound->effect("pickup");
        } else if (l && seat >= 0) {
            input->leave(seat);
        }
    }
    join_held = std::move(held);

    if (back_now) {
        back();
        return;
    }
    if (act & btn::Start) leave_join();
}

void App::leave_join() {
    input->compact();
    if (input->players() == 0) {
        join_notice = 2 * kTicksPerSecond;
        return;
    }
    menu.players = input->players();
    menu.seats = input->save_seats();
    menu.save(menu_file);
    menu_prev = 0xff;
    switch (after_join) {
        case After::Local:
            status.clear();
            mode = Mode::Menu;
            break;
        case After::Host:
            if (!host_game()) mode = Mode::Title;  // status says why
            break;
        case After::Find: open_browser(); break;
        case After::JoinAddress:
            if (!join_game(menu.address)) mode = Mode::Title;
            break;
    }
}

void App::draw_join() {
    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    const float cx = kScreenW / 2.0f;
    text->draw_centered(cx, 14, "WHO PLAYS?", color::Yellow, 2);

    // 8 cards, 4 by 2
    constexpr float kCardW = 146, kCardH = 112, kGap = 8;
    const float x0 = (kScreenW - 4 * kCardW - 3 * kGap) / 2;
    const int next_free = input->players();
    char line[48];
    for (int s = 0; s < kMaxPlayers; ++s) {
        const float x = x0 + static_cast<float>(s % 4) * (kCardW + kGap);
        const float y = 44 + static_cast<float>(s / 4) * (kCardH + kGap);
        const bool on = s < input->players();
        fill({x, y, kCardW, kCardH}, on ? SDL_Color{50, 70, 130, 255} : SDL_Color{34, 44, 84, 255});
        std::snprintf(line, sizeof line, "P%d %s", s + 1, player_names[static_cast<std::size_t>(s)].c_str());
        text->draw(x + 8, y + 8, line, on ? color::Yellow : color::Dim);
        if (on) {
            const auto& src = input->source(s);
            const int frame = static_cast<int>((SDL_GetTicks() / 220 + static_cast<std::uint64_t>(s)) % 3);
            draw_bomber(s, frame, x + kCardW / 2 - 23, y + 24, 2);
            const std::string label = src.label();
            text->draw_centered(x + kCardW / 2, y + 80, label.substr(0, 17), src.vacant() ? color::Red : color::White);
            text->draw_centered(x + kCardW / 2, y + 94, src.vacant() ? "PRESS A ON A PAD" : "READY",
                                src.vacant() ? color::Dim : color::Green);
        } else if (s == next_free && (SDL_GetTicks() / 500) % 2) {
            text->draw_centered(x + kCardW / 2, y + 50, "PRESS BOMB", color::White);
            text->draw_centered(x + kCardW / 2, y + 62, "TO JOIN", color::White);
        }
    }

    // how to join and leave, per device
    const float ly = 290;
    fill({x0, ly - 6, 4 * kCardW + 3 * kGap, 44}, {16, 22, 48, 255});
    text->draw(x0 + 8, ly, "GAMEPAD   A JOINS   B LEAVES", color::White);
    text->draw(x0 + 8, ly + 11, "KEYS      SPACE / RCTRL / O / NUM 0 JOIN", color::White);
    text->draw(x0 + 8, ly + 22, "          Q / RSHIFT / U / NUM ENTER LEAVE", color::White);
    int pads = 0;
    for (const auto& d : input->devices()) pads += d.kind == LocalInput::Source::Kind::Gamepad;
    std::snprintf(line, sizeof line, "GAMEPADS: %d", pads);
    text->draw(x0 + 4 * kCardW + 3 * kGap - 8 - Text::width(line), ly, line, color::Dim);

    if (join_notice > 0) {
        fill({cx - 150, 150, 300, 24}, {0, 0, 0, 220});
        text->draw_centered(cx, 158, "PRESS BOMB TO JOIN FIRST", color::Red);
    }
    text->draw_centered(cx, 342, "START / ENTER CONTINUES   ESC BACK", color::Dim);
}

}  // namespace md
