// Title screen, client lobby and the network side of a match.
#include <algorithm>
#include <cstdio>

#include "app/app.hpp"
#include "net/version.hpp"

namespace md {

namespace {
int wrap(int v, int n) { return ((v % n) + n) % n; }
constexpr std::size_t kMaxAddress = 40;
}  // namespace

// ---------------------------------------------------------------- sessions

bool App::host_game() {
    std::string err;
    net = net::Session::host(port, menu.players, err);
    if (!net) {
        status = err;
        return false;
    }
    net->input_delay = input_delay;
    net->set_lobby_blob(menu.lobby_blob());
    status.clear();
    mode = Mode::Menu;
    menu.row = MenuModel::Start;
    menu_prev = 0xff;
    return true;
}

bool App::join_game(const std::string& addr) {
    std::string host = addr;
    std::uint16_t p = net::kDefaultPort;
    if (auto colon = addr.rfind(':'); colon != std::string::npos) {
        host = addr.substr(0, colon);
        try {
            p = static_cast<std::uint16_t>(std::stoi(addr.substr(colon + 1)));
        } catch (...) {
            status = "BAD PORT IN ADDRESS";
            return false;
        }
    }
    if (host.empty()) {
        status = "TYPE THE HOST ADDRESS FIRST";
        return false;
    }
    std::string err;
    status.clear();
    net = net::Session::join(host, p, menu.players, err);
    if (!net) {
        status = err;
        return false;
    }
    net->input_delay = input_delay;
    menu.address = addr;
    menu.save(menu_file);
    mode = Mode::Lobby;
    menu_prev = 0xff;
    return true;
}

void App::back_to_title(std::string why) {
    net.reset();
    status = std::move(why);
    mode = Mode::Title;
    menu_prev = 0xff;
}

void App::net_events() {
    for (auto& e : net->take_events()) {
        using K = net::Event::Kind;
        switch (e.kind) {
            case K::Connected:
            case K::LobbyChanged:
                if (!net->is_host()) host_menu.apply_lobby_blob(net->lobby_blob());
                break;
            case K::Rejected: status = e.text; break;
            case K::Disconnected: back_to_title(status.empty() ? e.text : status); return;
            case K::MatchStarted:
                paused = false;
                settings = net->match()->settings();
                match = net->match()->state();
                desync_tick.reset();
                stall_ticks = 0;
                mode = Mode::Match;
                break;
            case K::MatchAborted:
                if (mode == Mode::Match) end_match();
                notice = "THE HOST CANCELLED THE MATCH";
                notice_ticks = 3 * kTicksPerSecond;
                break;
            case K::PeerLeft: {
                if (mode != Mode::Match) break;
                notice.clear();
                const auto& owner = net->match_slots();
                for (int s = 0; s < kMaxPlayers; ++s)
                    if (owner[static_cast<std::size_t>(s)] == e.peer) notice += "P" + std::to_string(s + 1) + " ";
                notice += notice.empty() ? "A SPECTATOR LEFT" : "LEFT THE GAME";
                notice_ticks = 4 * kTicksPerSecond;
                break;
            }
            case K::Desync:
                desync_tick = e.tick;
                std::fprintf(stderr, "eightfuses: desync at tick %u\n", e.tick);
                break;
        }
    }
}

void App::net_match_tick() {
    const Inputs local = demo ? bots.next() : local_inputs();
    const int adjust = net->tick_adjust();
    if (adjust >= 0) {
        bool advanced = net->tick(local);
        if (adjust > 0) advanced = net->tick(local) || advanced;
        stall_ticks = advanced ? 0 : stall_ticks + 1;
    }
    const Rollback* rb = net->match();
    if (!rb) {
        end_match();
        return;
    }
    match = rb->state();
    settings = rb->settings();
    // Leave only once the end is confirmed: a predicted ending could still be undone.
    if (match.phase == MatchPhase::Finished && rb->confirmed_frame() >= rb->frame()) {
        end_match();
        if (demo && net->is_host()) start_match(settings.seed + 1);
    }
}

// ---------------------------------------------------------------- title

void App::title_tick() {
    if (updater && updater->state() == Updater::State::Ready) {  // the new version is in place
        menu.save(menu_file);
        const bool started = updater->restart();
        updater.reset();  // start it once, whatever happens next
        if (started) {
            quit = true;
        } else {
            status = "UPDATED: PLEASE START THE GAME AGAIN";
        }
        return;
    }
    const Input act = nav(input->poll_menu());
    if (act & btn::Back) {
        back();
        return;
    }
    if (act & in::Up) title.row = wrap(title.row - 1, TitleModel::RowCount);
    if (act & in::Down) title.row = wrap(title.row + 1, TitleModel::RowCount);
    if (title.row == TitleModel::Update && !update_offered())  // hidden: skip it
        title.row = (act & in::Up) ? TitleModel::Quit : TitleModel::Local;

    if (act & (in::Left | in::Right)) {
        const int d = (act & in::Left) ? -1 : 1;
        if (title.row == TitleModel::Music) menu.music_volume = std::clamp(menu.music_volume + d, 0, 10);
        if (title.row == TitleModel::Effects) {
            menu.effects_volume = std::clamp(menu.effects_volume + d, 0, 10);
            if (sound) sound->effect("pickup");
        }
        if (sound) sound->set_volumes(menu.music_volume, menu.effects_volume);
    }
    if (!(act & in::Bomb)) return;
    switch (title.row) {
        case TitleModel::Update:
            if (updater && updater->state() != Updater::State::Working) updater->install();
            break;
        case TitleModel::Local:
            seat_first();
            status.clear();
            mode = Mode::Menu;
            break;
        case TitleModel::Host:
            seat_first();
            if (!host_game()) mode = Mode::Title;  // status says why
            break;
        case TitleModel::Join:
            seat_first();
            open_browser();
            break;
        case TitleModel::Quit:
            menu.save(menu_file);
            quit = true;
            break;
        default: break;
    }
}

bool App::update_offered() const {
    if (!updater) return false;
    const auto st = updater->state();
    return st == Updater::State::Available || st == Updater::State::Working || st == Updater::State::Failed;
}

// The on-screen keypad, for typing the address with a gamepad.
void App::keypad_tick(Input act) {
    constexpr int kCols = 5, kRows = 3;
    int col = joining.key % kCols, row = joining.key / kCols;
    if (act & in::Left) col = wrap(col - 1, kCols);
    if (act & in::Right) col = wrap(col + 1, kCols);
    if (act & in::Up) row = wrap(row - 1, kRows);
    if (act & in::Down) row = wrap(row + 1, kRows);
    joining.key = row * kCols + col;
    if (!(act & in::Bomb)) return;
    const std::string k = kKeypad[static_cast<std::size_t>(joining.key)];
    if (k == "JOIN") {
        joining.keypad = false;
        join_from_browser(menu.address);
    } else if (k == "DEL") {
        joining.fresh = false;
        if (!menu.address.empty()) menu.address.pop_back();
    } else if (k == "CLEAR") {
        menu.address.clear();
    } else {
        type_address(k[0]);
    }
}

void App::draw_keypad() {
    const float cx = kScreenW / 2.0f;
    constexpr float kW = 56, kH = 22;
    const float x0 = cx - 2.5f * kW, y0 = 190;
    fill({x0 - 10, y0 - 10, 5 * kW + 20, 3 * kH + 16}, {10, 14, 34, 255});
    for (int i = 0; i < static_cast<int>(kKeypad.size()); ++i) {
        const float x = x0 + static_cast<float>(i % 5) * kW, y = y0 + static_cast<float>(i / 5) * kH;
        const bool sel = i == joining.key;
        fill({x + 2, y, kW - 4, kH - 4}, sel ? SDL_Color{60, 80, 140, 255} : SDL_Color{34, 44, 84, 255});
        text->draw_centered(x + kW / 2, y + 5, kKeypad[static_cast<std::size_t>(i)], sel ? color::Yellow : color::White);
    }
}

void App::type_address(char c) {
    if (joining.fresh) menu.address.clear();  // a new address, not more of the old one
    joining.fresh = false;
    if (menu.address.size() < kMaxAddress) menu.address.push_back(c);
}

void App::text_input(const char* utf8) {
    if (mode != Mode::Browse || !joining.dialog) return;
    for (const char* c = utf8; *c; ++c) {
        const char ch = *c;
        if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '.' ||
            ch == ':' || ch == '-')
            type_address(ch);
    }
}

void App::draw_castle() {
    // The original title picture's castle, 256x144 scaled 2.5x to fill the screen.
    const SpriteGrid& castle = map.grid("19", "castle");
    const SDL_FRect src{static_cast<float>(castle.x), static_cast<float>(castle.y), static_cast<float>(castle.w),
                        static_cast<float>(castle.h)};
    const SDL_FRect dst{0, 0, kScreenW, kScreenH};
    SDL_RenderTexture(ren, tex->texture(castle), &src, &dst);
}

void App::draw_logo() {
    if (!logo) {
        logo = std::make_unique<FuseLogo>();
        logo_texture = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, FuseLogo::kWidth,
                                         FuseLogo::kHeight);
        SDL_SetTextureScaleMode(logo_texture, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(logo_texture, SDL_BLENDMODE_BLEND);
    }
    const Picture& p = logo->draw(static_cast<double>(SDL_GetTicks()) / 1000);
    SDL_UpdateTexture(logo_texture, nullptr, p.px.data(), p.w * static_cast<int>(sizeof(Rgba)));
    const SDL_FRect dst{(kScreenW - static_cast<float>(p.w)) / 2, 0, static_cast<float>(p.w), static_cast<float>(p.h)};
    SDL_RenderTexture(ren, logo_texture, nullptr, &dst);
}

void App::draw_title() {
    draw_castle();

    const float cx = kScreenW / 2.0f;
    draw_logo();
    text->draw_centered(cx + 1, 84, "UP TO 8 BOMBERS", {0, 0, 0, 255});
    text->draw_centered(cx, 83, "UP TO 8 BOMBERS", color::White);

    // a row of bombers in all colours
    for (int s = 0; s < kMaxPlayers; ++s)
        draw_bomber(s, static_cast<int>((SDL_GetTicks() / 180 + static_cast<std::uint64_t>(s)) % 3),
                    cx - 4 * 30 + static_cast<float>(s) * 30, 100);

    static constexpr const char* labels[TitleModel::RowCount] = {
        "UPDATE", "LOCAL GAME", "HOST NETWORK GAME", "JOIN NETWORK GAME", "MUSIC", "EFFECTS", "QUIT"};
    const bool offer = update_offered();
    const float step = offer ? 22.0f : 26.0f;  // one row more fits in the same box
    fill({cx - 170, 132, 340, 166}, {16, 22, 48, 200});
    for (int r = offer ? 0 : 1, line = 0; r < TitleModel::RowCount; ++r, ++line) {
        const float y = 145.0f + static_cast<float>(line) * step;
        const bool sel = r == title.row;
        if (sel) fill({cx - 166, y - 5, 332, 18}, {60, 80, 140, 255});
        const SDL_Color c = sel ? color::Yellow : color::White;
        if (r == TitleModel::Update) {
            const bool working = updater->state() == Updater::State::Working;
            const std::string label = working ? "DOWNLOADING V" + updater->version() + "..."
                                              : "UPDATE TO V" + updater->version();
            text->draw_centered(cx, y, label, sel ? color::Yellow : SDL_Color{120, 255, 120, 255});
        } else if (r == TitleModel::Music || r == TitleModel::Effects) {
            text->draw(cx - 150, y, labels[r], sel ? color::Yellow : color::Dim);
            const int v = r == TitleModel::Music ? menu.music_volume : menu.effects_volume;
            for (int k = 0; k < 10; ++k)
                fill({cx - 70 + static_cast<float>(k) * 14, y, 10, 8},
                     k < v ? (sel ? SDL_Color{255, 220, 80, 255} : SDL_Color{200, 200, 220, 255})
                           : SDL_Color{60, 70, 110, 255});
            if (!sound || !sound->available()) text->draw(cx + 80, y, "NO AUDIO", color::Red);
        } else {
            text->draw_centered(cx, y, labels[r], c);
        }
    }
    std::string why = status;
    if (why.empty() && updater && updater->state() == Updater::State::Failed)
        why = "UPDATE FAILED: " + updater->message();
    if (!why.empty()) {
        fill({0, 320, kScreenW, 14}, {0, 0, 0, 160});
        text->draw_centered(cx, 324, why, color::Red);
    }
    // players must have the same version to play together over the network
    const std::string version = "V" + version_label();
    text->draw(static_cast<float>(kScreenW) - 8.0f * static_cast<float>(version.size()) - 4.0f, 4, version, color::Dim);
    fill({0, 338, kScreenW, 14}, {0, 0, 0, 160});
    char line[96];
    switch (title.row) {  // what the selected row does
        case TitleModel::Local: std::snprintf(line, sizeof line, "BATTLE OR CO-OP AT THIS COMPUTER"); break;
        case TitleModel::Host:
            std::snprintf(line, sizeof line, "OTHERS FIND YOUR GAME ON THE LAN OR JOIN YOUR ADDRESS   PORT %u", port);
            break;
        case TitleModel::Join: std::snprintf(line, sizeof line, "FINDS GAMES ON THE LAN, OR JOINS AN IP ADDRESS"); break;
        case TitleModel::Music:
        case TitleModel::Effects: std::snprintf(line, sizeof line, "LEFT/RIGHT CHANGES THE VOLUME"); break;
        default: std::snprintf(line, sizeof line, "UP/DOWN SELECT   A / ENTER CHOOSES"); break;
    }
    text->draw_centered(cx, 342, line, color::White);
}

// ---------------------------------------------------------------- joining a game

void App::open_browser() {
    browser = net::LanBrowser::open();
    joining = {};
    status = browser ? "" : "CANNOT SEARCH THE NETWORK";
    mode = Mode::Browse;
    menu_prev = 0xff;
}

void App::join_from_browser(const std::string& addr) {
    if (!join_game(addr)) return;  // stay here; status says why
    SDL_StopTextInput(window);
    browser.reset();
}

void App::browse_tick() {
    if (browser) browser->poll(static_cast<std::uint32_t>(SDL_GetTicks()));
    const Input act = nav(input->poll_menu(!joining.dialog));  // in the dialog letters type
    if (act & btn::Back) {
        back();
        return;
    }
    if (joining.keypad) {
        keypad_tick(act);
        return;
    }
    if (joining.dialog) {
        dialog_tick(act);
        return;
    }
    const std::vector<net::LanGame> games = browser ? browser->games() : std::vector<net::LanGame>{};
    const int n = static_cast<int>(games.size());
    joining.row = std::clamp(joining.row, 0, std::max(n - 1, 0));
    // the games, then DIRECT JOIN, which is never selected by itself
    if (act & (in::Up | in::Down)) {
        const int at = n == 0 ? 0 : wrap((joining.direct ? n : joining.row) + ((act & in::Up) ? -1 : 1), n + 1);
        joining.direct = at == n;
        if (!joining.direct) joining.row = at;
    }
    if (!(act & in::Bomb)) return;
    if (joining.direct) {
        joining.dialog = joining.fresh = true;
        joining.on_join = false;
        status.clear();
        open_typing();
        return;
    }
    if (n == 0) return;
    const net::LanGame& g = games[static_cast<std::size_t>(joining.row)];
    if (!g.compatible) return;
    join_from_browser(g.address + (g.info.game_port == net::kDefaultPort ? std::string()
                                                                         : ":" + std::to_string(g.info.game_port)));
}

// Text input on: SDL brings up the system's keyboard where there is one to
// bring up (always on a Steam Deck, else with no keyboard attached). Where it
// does not, a gamepad gets our own keypad.
void App::open_typing() {
    SDL_StopTextInput(window);  // off and on again: reopens a keyboard the player closed
    SDL_StartTextInput(window);
    const char* deck = SDL_getenv("SteamDeck");
    const bool system = SDL_HasScreenKeyboardSupport() && ((deck && std::string(deck) == "1") || !SDL_HasKeyboard());
    joining.keypad = !system && input->last_menu_source().kind == LocalInput::Source::Kind::Gamepad;
    joining.key = 0;
}

void App::close_dialog() {
    SDL_StopTextInput(window);
    joining.dialog = joining.keypad = false;
    status.clear();
}

void App::dialog_tick(Input act) {
    if (act & (in::Up | in::Down)) joining.on_join = !joining.on_join;
    if (!(act & (in::Bomb | btn::Start))) return;
    // Enter (the on-screen keyboard's too) and Start join from either row
    const bool pad = input->last_menu_source().kind == LocalInput::Source::Kind::Gamepad;
    if (pad && !joining.on_join && !(act & btn::Start)) {
        open_typing();
    } else {
        join_from_browser(menu.address);
    }
}

void App::draw_dialog() {
    const float cx = kScreenW / 2.0f;
    fill({0, 0, kScreenW, kScreenH}, {0, 0, 0, 130});
    // near the top: an on-screen keyboard covers the lower half
    constexpr float kX = 130, kY = 52, kW = 380;
    fill({kX, kY, kW, 104}, {34, 44, 84, 255});
    text->draw_centered(cx, kY + 10, "DIRECT JOIN BY IP ADDRESS", color::Yellow);
    const bool on_address = !joining.on_join;
    fill({kX + 20, kY + 30, kW - 40, 20}, on_address ? SDL_Color{60, 80, 140, 255} : SDL_Color{24, 26, 48, 255});
    std::string a = menu.address;
    if (on_address && (SDL_GetTicks() / 400) % 2) a += "_";
    text->draw(kX + 30, kY + 36, a, on_address ? color::Yellow : color::White);
    if (joining.on_join) fill({cx - 60, kY + 58, 120, 18}, {60, 80, 140, 255});
    text->draw_centered(cx, kY + 63, "JOIN", joining.on_join ? color::Yellow : color::White);
    if (!status.empty()) text->draw_centered(cx, kY + 86, status, color::Red);
    if (joining.keypad) draw_keypad();
}

void App::draw_browse() {
    draw_castle();
    const float cx = kScreenW / 2.0f;
    for (int d = 1; d <= 2; ++d)
        text->draw_centered(cx + static_cast<float>(d), 20.0f + static_cast<float>(d), "JOIN NETWORK GAME", {0, 0, 0, 255}, 2);
    text->draw_centered(cx, 20, "JOIN NETWORK GAME", color::Yellow, 2);

    constexpr float kX = 70, kW = 500, kTop = 48, kRowH = 26;
    constexpr int kShown = 8;
    fill({kX, kTop, kW, kRowH * kShown + 12}, {16, 22, 48, 210});
    const auto& games = browser ? browser->games() : std::vector<net::LanGame>{};
    if (games.empty() && browser) {
        std::string dots(static_cast<std::size_t>(SDL_GetTicks() / 400 % 4), '.');
        text->draw_centered(cx, kTop + 90, "SEARCHING THE LOCAL NETWORK" + dots, color::White);
        text->draw_centered(cx, kTop + 110, "GAMES APPEAR HERE ONCE SOMEONE HOSTS", color::Dim);
    }
    const int first = std::clamp(joining.row - kShown + 1, 0, std::max(static_cast<int>(games.size()) - kShown, 0));
    char line[96];
    for (int i = 0; i < kShown && first + i < static_cast<int>(games.size()); ++i) {
        const int r = first + i;
        const net::LanGame& g = games[static_cast<std::size_t>(r)];
        const float y = kTop + 8 + static_cast<float>(i) * kRowH;
        const bool sel = r == joining.row && !joining.direct;
        if (sel) fill({kX + 4, y - 3, kW - 8, kRowH - 4}, {60, 80, 140, 255});
        const SDL_Color c = !g.compatible ? color::Dim : sel ? color::Yellow : color::White;
        text->draw(kX + 14, y, g.info.name, c);
        std::snprintf(line, sizeof line, "%s:%u", g.address.c_str(), g.info.game_port);
        text->draw(kX + 14, y + 10, line, color::Dim);
        if (!g.compatible) {
            text->draw(kX + 330, y + (g.version.empty() ? 4 : 0), "OTHER VERSION", color::Red);
            if (!g.version.empty()) text->draw(kX + 330, y + 10, g.version, color::Dim);
            continue;
        }
        std::snprintf(line, sizeof line, "%u/%d", g.info.players, kMaxPlayers);
        text->draw(kX + 250, y + 4, line, g.info.players >= kMaxPlayers ? color::Red : c);
        text->draw(kX + 330, y + 4, g.info.in_match ? "MATCH RUNNING" : "IN LOBBY",
                   g.info.in_match ? color::Dim : color::Green);
    }

    constexpr float kDirectY = kTop + kRowH * kShown + 18;
    fill({kX, kDirectY, kW, 26}, {16, 22, 48, 210});
    if (joining.direct) fill({kX + 4, kDirectY + 4, kW - 8, 18}, {60, 80, 140, 255});
    text->draw_centered(cx, kDirectY + 9, "DIRECT JOIN BY IP ADDRESS", joining.direct ? color::Yellow : color::White);

    if (!status.empty() && !joining.dialog) {
        fill({0, 312, kScreenW, 14}, {0, 0, 0, 160});
        text->draw_centered(cx, 316, status, color::Red);
    }
    if (joining.dialog) draw_dialog();
    fill({0, 338, kScreenW, 14}, {0, 0, 0, 160});
    const bool pad = input->last_menu_source().kind == LocalInput::Source::Kind::Gamepad;
    const char* hint = joining.keypad   ? "A TYPES   B CLOSES THE KEYPAD"
                       : joining.dialog ? (pad ? "A TYPES OR JOINS   B BACK" : "TYPE THE HOST'S ADDRESS   ENTER JOINS   ESC BACK")
                       : joining.direct ? "A / ENTER TYPES AN ADDRESS   B / ESC BACK"
                       : games.empty()  ? "DOWN FOR DIRECT JOIN   B / ESC BACK"
                                        : "UP/DOWN SELECT   A / ENTER JOINS   B / ESC BACK";
    text->draw_centered(cx, 342, hint, color::White);
}

// ---------------------------------------------------------------- client lobby

void App::lobby_tick() {
    const Input act = nav(input->poll_menu(true, true));
    seat_tick();
    if (act & btn::Back) back();
}

// ---------------------------------------------------------------- local players

void App::seat_first() {
    input->seat_only(input->last_menu_source());
    menu.players = std::max(input->players(), 1);
    // buttons down now (the one that chose) count once released
    join_held.clear();
    for (const auto& d : input->devices())
        if (input->join_pressed(d) || input->leave_pressed(d)) join_held.push_back(d);
}

// Any other keyboard layout or gamepad joins with its bomb button and leaves
// with its leave button; player 1 stays (Back leaves the screen instead).
void App::seat_tick() {
    std::vector<LocalInput::Source> held;
    for (const auto& d : input->devices()) {
        const bool j = input->join_pressed(d), l = input->leave_pressed(d);
        if (!j && !l) continue;
        held.push_back(d);
        if (std::find(join_held.begin(), join_held.end(), d) != join_held.end()) continue;  // same press
        const int seat = input->seat_of(d);
        if (j && seat < 0) {
            if (input->join(d) >= 0) {
                if (sound) sound->effect("pickup");
                menu_prev = 0xff;  // its bomb press is not also a menu confirm
            }
        } else if (l && seat > 0) {
            input->leave(seat);
        }
    }
    join_held = std::move(held);
    menu.players = std::max(input->players(), 1);
    if (net) net->set_local_players(menu.players);
}

void App::draw_lobby() {
    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    const bool on = net->connected();
    text->draw_centered(kScreenW / 2.0f, 14, !on ? "NETWORK GAME" : host_menu.coop ? "NETWORK CO-OP" : "NETWORK BATTLE",
                        color::Yellow, 2);
    if (on) {
        draw_settings(host_menu, false);
        text->draw_centered(174, 316, "THE HOST CHOOSES THE SETTINGS", color::Dim);
    } else {
        fill({24, 44, 300, 290}, {34, 44, 84, 255});
    }
    char line[96];

    draw_slots(340, 44, 276, 290);

    if (net->connected()) {
        std::snprintf(line, sizeof line, "WAITING FOR THE HOST TO START   PING %d MS   B / ESC LEAVES THE GAME", net->ping_ms());
    } else {
        std::snprintf(line, sizeof line, "CONNECTING TO %s ...", menu.address.c_str());
    }
    text->draw_centered(kScreenW / 2.0f, 342, line, color::Dim);
}

// Who plays which colour: this machine's players with their controllers,
// remote ones by the machine they sit at.
void App::draw_slots(float x, float y, float w, float h) {
    fill({x, y, w, h}, {34, 44, 84, 255});
    text->draw(x + 12, y + 10, "PLAYERS", color::Yellow);

    std::array<std::uint8_t, kMaxPlayers> owner;
    owner.fill(net::kNoOwner);
    std::uint8_t self = 0;
    if (net) {
        if (!net->connected()) return;
        owner = net->lobby_slots();
        self = net->self();
    } else {
        for (int s = 0; s < input->players(); ++s) owner[static_cast<std::size_t>(s)] = 0;
    }
    int local = 0;
    char line[32];
    for (int s = 0; s < kMaxPlayers; ++s) {
        const float ry = y + 28 + static_cast<float>(s) * 32;
        const std::uint8_t o = owner[static_cast<std::size_t>(s)];
        const bool on = o != net::kNoOwner;
        if (on) draw_bomber(s, 0, x + 12, ry);
        std::snprintf(line, sizeof line, "P%d", s + 1);
        text->draw(x + 44, ry + 2, line, on ? color::Yellow : color::Dim);
        text->draw(x + 76, ry + 2, player_names[static_cast<std::size_t>(s)], on ? color::White : color::Dim);
        if (!on) {
            const bool first_free = s == 0 || owner[static_cast<std::size_t>(s - 1)] != net::kNoOwner;
            if (first_free && (SDL_GetTicks() / 500) % 2)
                text->draw(x + 44, ry + 13, "PRESS BOMB TO JOIN", color::Green);
            continue;
        }
        if (o == self) {
            const auto& src = input->source(local++);
            const bool none = src.kind == LocalInput::Source::Kind::None;
            text->draw(x + 44, ry + 13, none ? "NO CONTROLLER" : src.label(), none ? color::Red : color::Dim);
        } else {
            if (o == 0) {
                std::snprintf(line, sizeof line, "AT THE HOST");
            } else {
                std::snprintf(line, sizeof line, "AT GUEST %d", o);
            }
            text->draw(x + 44, ry + 13, line, color::Green);
        }
    }
}

}  // namespace md
