// eightfuses — local and network battles.
//
// Usage: eightfuses [--game-files PATH] [--demo] [--coop] [--speed normal|fast] [--bomb-color black|own] [--players N] [--wins N] [--world N] [--stage N] [--time SECONDS] [--respawn SECONDS]
//                  [--host | --join ADDRESS[:PORT]] [--port N] [--delay TICKS]
//                  [--autostart PLAYERS] [--exit-after TICK]
//                  [--fullscreen] [--no-update] [--version]
//                  [--sound-test] [--browse] [--screenshot FILE.bmp [--ticks N] [--menu | --title] [--press TICK:KEY:TICKS,...]]
// Keys:  Esc back / quit · F11 fullscreen
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "app/app.hpp"
#include "app/win_console.hpp"
#include "net/version.hpp"
#include "assets/data_files.hpp"
#include "assets/player_palette.hpp"
#include "assets/rules_loader.hpp"

namespace fs = std::filesystem;
using namespace md;

namespace {

struct Options {
    std::optional<fs::path> dyna;
    std::optional<int> players, wins, world, time, stage;
    bool demo = false;
    bool coop = false;
    std::optional<bool> fast, own_bombs;
    std::optional<fs::path> screenshot;
    int ticks = 0;
    bool menu = false;   // screenshot the setup menu instead of a match
    bool title = false;  // screenshot the title screen
    std::string press;  // screenshot runs: scripted key presses "tick:key:ticks,..." (SDL key names)
    bool sound_test = false;
    bool browse = false;
    bool host = false;
    std::optional<std::string> join;
    std::optional<int> port, delay, autostart, exit_after;
    bool version = false;
    std::optional<std::string> expect_version;  // updater: exit 0 if this is that version
    bool no_update = false;
    std::optional<int> respawn;  // co-op: seconds a respawn costs
    bool fullscreen = false;
};

Options parse_args(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("missing value for " + a);
            return argv[++i];
        };
        if (a == "--game-files") o.dyna = next();
        else if (a == "--players") o.players = std::stoi(next());
        else if (a == "--wins") o.wins = std::stoi(next());
        else if (a == "--world") o.world = std::stoi(next());
        else if (a == "--stage") o.stage = std::stoi(next());
        else if (a == "--time") o.time = std::stoi(next());
        else if (a == "--respawn") o.respawn = std::stoi(next());
        else if (a == "--demo") o.demo = true;
        else if (a == "--coop") o.coop = true;
        else if (a == "--speed") {
            const std::string v = next();
            if (v != "normal" && v != "fast") throw std::runtime_error("--speed takes normal or fast");
            o.fast = v == "fast";
        } else if (a == "--bomb-color") {
            const std::string v = next();
            if (v != "black" && v != "own") throw std::runtime_error("--bomb-color takes black or own");
            o.own_bombs = v == "own";
        }
        else if (a == "--screenshot") o.screenshot = next();
        else if (a == "--ticks") o.ticks = std::stoi(next());
        else if (a == "--menu") o.menu = true;
        else if (a == "--press") o.press = next();
        else if (a == "--title") o.title = true;
        else if (a == "--sound-test") o.sound_test = true;
        else if (a == "--browse") o.browse = true;
        else if (a == "--host") o.host = true;
        else if (a == "--join") o.join = next();
        else if (a == "--port") o.port = std::stoi(next());
        else if (a == "--delay") o.delay = std::stoi(next());
        else if (a == "--autostart") o.autostart = std::stoi(next());
        else if (a == "--exit-after") o.exit_after = std::stoi(next());
        else if (a == "--version") o.version = true;
        else if (a == "--expect-version") o.expect_version = next();
        else if (a == "--no-update") o.no_update = true;
        else if (a == "--fullscreen") o.fullscreen = true;
        else throw std::runtime_error("unknown option " + a);
    }
    return o;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Finds an entry in dir ignoring case (copies of the game differ in case).
std::optional<fs::path> find_ci(const fs::path& dir, const std::string& name) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return std::nullopt;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (lower(e.path().filename().string()) == lower(name)) return e.path();
    return std::nullopt;
}

fs::path exe_dir() {
    const char* base = SDL_GetBasePath();
    return base ? fs::path(base) : fs::current_path();
}

fs::path find_gfx(const Options& o) {
    std::vector<fs::path> candidates;
    if (o.dyna) candidates.push_back(*o.dyna);
    if (const char* env = SDL_getenv("EIGHTFUSES_GAME_FILES")) candidates.emplace_back(env);
    for (const auto& base : {fs::current_path(), exe_dir(), exe_dir() / "..", exe_dir() / "../.."})
        for (const char* name : {"game-files", "dyna"}) candidates.push_back(base / name);
    for (const auto& c : candidates)
        if (auto gfx = find_ci(c, "GFX"); gfx && find_ci(*gfx, "06.IMG")) return *gfx;
    throw std::runtime_error(
        "Original game files not found. Copy the original game's folder (the one with GFX/,\n"
        "DIGI.DAT and MUSIC.DAT) next to the game as game-files/, pass --game-files PATH\n"
        "or set EIGHTFUSES_GAME_FILES.");
}

// A data/ folder on disk, which takes precedence over the built-in copies:
// next to the executable, in the current folder, or (for development builds
// in build/<dir>/) the source tree's.
std::optional<fs::path> find_data() {
    for (const auto& base : {exe_dir(), fs::current_path(), exe_dir() / "..", exe_dir() / "../.."}) {
        std::error_code ec;
        if (fs::is_regular_file(base / "data" / "sprites.json", ec)) return base / "data";
    }
    return std::nullopt;
}

fs::path settings_dir() {
    if (char* p = SDL_GetPrefPath("eightfuses", "eightfuses")) {
        fs::path dir(p);
        SDL_free(p);
        return dir;
    }
    return fs::current_path();
}

bool save_screenshot(SDL_Renderer* ren, const fs::path& path) {
    SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr);
    if (!s) return false;
    bool ok = SDL_SaveBMP(s, path.string().c_str());
    SDL_DestroySurface(s);
    return ok;
}

// Cursed look: body, suit and accents turn a sickly green.
std::array<Rgb, 256> cursed_palette(const SpriteMap& map, std::array<Rgb, 256> pal) {
    const auto& pp = map.player_palette();
    for (const char* key : {"body", "suit", "accent"})
        for (int idx : pp.at(key).get<std::vector<int>>()) {
            Rgb& c = pal[static_cast<std::size_t>(idx)];
            const int lum = (c.r * 3 + c.g * 6 + c.b) / 10;
            c = {static_cast<std::uint8_t>(lum / 3), static_cast<std::uint8_t>(std::min(255, lum + 40)),
                 static_cast<std::uint8_t>(lum / 3)};
        }
    return pal;
}

constexpr std::uint64_t kTickNs = 1'000'000'000ULL / kTicksPerSecond;

}  // namespace

int main(int argc, char** argv) {
    // before anything else: the updater runs a downloaded copy with this
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--expect-version") return std::string(argv[i + 1]) == game_version() ? 0 : 3;
    md::attach_parent_console();
    try {
        Options opt = parse_args(argc, argv);
        if (opt.version) {
            std::printf("eightfuses %s\n", version_label().c_str());
            return 0;
        }
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
            throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());

        App app;
        const std::optional<fs::path> data = find_data();
        const fs::path gfx = find_gfx(opt);
        {
            const DataFile sprites = read_data_file(data, "sprites.json");
            app.map = SpriteMap::parse(sprites.text, sprites.origin);
            const DataFile rules = read_data_file(data, "rules.json");
            app.base_rules = parse_rules(rules.text, rules.origin);
        }
        app.menu_file = settings_dir() / "menu.json";
        if (!opt.screenshot) app.menu.load(app.menu_file);
        if (opt.players) app.menu.players = std::clamp(*opt.players, 1, kMaxPlayers);
        if (opt.wins) app.menu.wins = std::clamp(*opt.wins, 1, 9);
        if (opt.world) app.menu.world = std::clamp(*opt.world, 0, 8);
        if (opt.stage) app.start_stage = *opt.stage;
        app.demo = opt.demo;
        if (opt.coop) app.menu.coop = true;
        if (opt.respawn) {  // the nearest price offered, 0 = off
            const auto& costs = MenuModel::kRespawnCosts;
            app.menu.respawn = static_cast<int>(std::min_element(costs.begin(), costs.end(), [&](int x, int y) {
                                   return std::abs(x - *opt.respawn) < std::abs(y - *opt.respawn);
                               }) - costs.begin());
        }
        if (opt.fast) app.menu.fast = *opt.fast;
        if (opt.own_bombs) app.menu.own_bomb_colors = *opt.own_bombs;
        app.time_override_seconds = opt.time;
        if (opt.demo && !opt.players) app.menu.players = kMaxPlayers;

        const int scale = opt.screenshot ? 1 : 2;
        if (!SDL_CreateWindowAndRenderer("Eight Fuses", kScreenW * scale, kScreenH * scale, SDL_WINDOW_RESIZABLE,
                                         &app.window, &app.ren))
            throw std::runtime_error(std::string("SDL_CreateWindowAndRenderer: ") + SDL_GetError());
        {
            Picture icon = fuse_icon(64);
            SDL_Surface* s = SDL_CreateSurfaceFrom(icon.w, icon.h, SDL_PIXELFORMAT_RGBA32, icon.px.data(),
                                                   icon.w * static_cast<int>(sizeof(Rgba)));
            SDL_SetWindowIcon(app.window, s);  // not every system shows one
            SDL_DestroySurface(s);
        }
        SDL_SetRenderLogicalPresentation(app.ren, kScreenW, kScreenH, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
        // Steam sets SteamDeck=1 on the Deck: full screen there (F11 toggles anywhere)
        const char* deck = SDL_getenv("SteamDeck");
        if (!opt.screenshot && (opt.fullscreen || (deck && std::string(deck) == "1")))
            SDL_SetWindowFullscreen(app.window, true);
        SDL_SetRenderVSync(app.ren, 1);

        app.tex = std::make_unique<TextureCache>(app.ren, gfx);
        app.renderer = std::make_unique<GameRenderer>(*app.tex, app.map);
        app.text = std::make_unique<Text>(*app.tex, app.map);
        app.input = std::make_unique<LocalInput>();
        if (!opt.screenshot || opt.sound_test) {
            const DataFile sounds = read_data_file(data, "sounds.json");
            app.sound = std::make_unique<Sound>(gfx.parent_path(), sounds.text, sounds.origin);
            app.sound->set_volumes(app.menu.music_volume, app.menu.effects_volume);
        }

        const auto& pp = app.map.player_palette();
        const auto& base = app.tex->sheet(pp.at("sheet")).palette;
        for (int s = 0; s < kMaxPlayers; ++s) {
            PlayerLook look = player_look(app.map, base, s);
            for (auto& ch : look.name) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            app.tex->add_palette(player_palette_key(s, false), look.palette);
            app.tex->add_palette(player_palette_key(s, true), cursed_palette(app.map, look.palette));
            app.player_names.push_back(look.name);
            for (int w = 1; w <= app.map.world_count(); ++w) {
                const std::string sheet = app.map.tile(w, "bomb").sheet;
                app.tex->add_palette(bomb_palette_key(sheet, s),
                                     bomb_palette(app.map, look, sheet, app.tex->sheet(sheet).palette));
            }
        }
        {
            // The exit's yellow (index 33 on sheet 01) is a palette-cycled colour in the
            // original: on screen it alternates between two blues.
            auto pal = app.tex->sheet("01").palette;
            pal[33] = {0, 97, 255};
            app.tex->add_palette("exit_0", pal);
            pal[33] = {0, 142, 255};
            app.tex->add_palette("exit_1", pal);
        }
        // Seats filled in for testing (--players,
        // --demo, screenshots, --host/--join), gamepads first.
        if (opt.players || opt.demo || opt.screenshot || opt.host || opt.join) {
            app.input->seat_default(app.menu.players);
            if (!opt.demo) app.menu.players = std::max(app.input->players(), 1);
        }  // otherwise the device that picks a game on the title screen is player 1
        // release builds look for a newer version (not in test and network runs)
        if (!opt.no_update && !opt.screenshot && !opt.demo && !opt.host && !opt.join && !opt.autostart) {
            Updater::clean_up();
            app.updater = Updater::start(std::vector<std::string>(argv, argv + argc));
        }
        if (opt.port) app.port = static_cast<std::uint16_t>(std::clamp(*opt.port, 1, 65535));
        if (opt.delay) app.input_delay = std::clamp(*opt.delay, 0, 8);
        app.autostart = opt.autostart;
        if (opt.exit_after) app.exit_after = static_cast<std::uint32_t>(*opt.exit_after);
        if (opt.host) {
            if (!app.host_game()) throw std::runtime_error("cannot host: " + app.status_text());
        } else if (opt.join) {
            if (!app.join_game(*opt.join)) throw std::runtime_error("cannot join: " + app.status_text());
        } else if (opt.menu) {
            app.mode = App::Mode::Menu;
        } else if (opt.sound_test) {
            app.mode = App::Mode::SoundTest;
        } else if (opt.browse) {
            app.open_browser();
        } else if (opt.demo || (opt.screenshot && !opt.title)) {
            app.start_match(1);
        }

        if (opt.screenshot) {
            struct Press {
                int at, len;
                SDL_Scancode key;
            };
            std::vector<Press> presses;
            for (std::size_t pos = 0; pos < opt.press.size();) {
                std::size_t end = opt.press.find(',', pos);
                if (end == std::string::npos) end = opt.press.size();
                const std::string item = opt.press.substr(pos, end - pos);
                const auto c1 = item.find(':'), c2 = item.rfind(':');
                if (c1 == std::string::npos || c2 == c1) throw std::runtime_error("--press: bad item " + item);
                const SDL_Scancode k = SDL_GetScancodeFromName(item.substr(c1 + 1, c2 - c1 - 1).c_str());
                if (k == SDL_SCANCODE_UNKNOWN) throw std::runtime_error("--press: unknown key in " + item);
                presses.push_back({std::stoi(item.substr(0, c1)), std::stoi(item.substr(c2 + 1)), k});
                pos = end + 1;
            }
            static bool fake[SDL_SCANCODE_COUNT];
            if (!presses.empty()) LocalInput::fake_keyboard(fake);
            for (int t = 0; t < opt.ticks; ++t) {
                for (bool& k : fake) k = false;
                for (const Press& p : presses)
                    if (t >= p.at && t < p.at + p.len) fake[p.key] = true;
                app.tick();
                if (app.net || app.browser) SDL_Delay(16);  // let the network happen in real time
            }
            app.draw();
            if (!save_screenshot(app.ren, *opt.screenshot)) throw std::runtime_error(SDL_GetError());
            std::printf("mode %d players %d paused %d\n", static_cast<int>(app.mode), app.input->players(),
                        app.paused ? 1 : 0);
            if (app.mode == App::Mode::Match)
                std::printf("round %d phase %d tick %u hash %016llx\n", app.match.round,
                            static_cast<int>(app.match.phase), app.match.game.tick,
                            static_cast<unsigned long long>(match_hash(app.match)));
            if (app.mode == App::Mode::Match) {
                std::printf("time %d arena %dx%d camera %.0f %.0f players", app.match.game.time_left, app.match.game.arena.w, app.match.game.arena.h,
                            static_cast<double>(app.cam_x), static_cast<double>(app.cam_y));
                for (const Player& p : app.match.game.players)
                    if (p.state != PlayerState::Absent)
                        std::printf(" %d,%d%s", p.x / kSubPerPx, p.y / kSubPerPx, p.state == PlayerState::Alive ? "" : "x");
                std::printf("\n");
            }
        } else {
            std::uint64_t last = SDL_GetTicksNS(), acc = 0;
            while (!app.quit) {
                SDL_Event e;
                while (SDL_PollEvent(&e)) {
                    if (e.type == SDL_EVENT_QUIT) app.quit = true;
                    else if (e.type == SDL_EVENT_KEY_DOWN && (!e.key.repeat || e.key.key == SDLK_BACKSPACE)) app.key(e.key.key);
                    else if (e.type == SDL_EVENT_TEXT_INPUT) app.text_input(e.text.text);
                    app.input->handle_event(e);
                }
                const std::uint64_t now = SDL_GetTicksNS();
                acc += std::min<std::uint64_t>(now - last, 250'000'000ULL);  // no spiral after a stall
                last = now;
                while (acc >= kTickNs) {
                    app.tick();
                    acc -= kTickNs;
                }
                app.draw();
                SDL_RenderPresent(app.ren);
            }
            app.menu.save(app.menu_file);
        }
        app.sound.reset();
        app.renderer.reset();
        app.text.reset();
        app.input.reset();
        app.tex.reset();
        SDL_DestroyRenderer(app.ren);
        SDL_DestroyWindow(app.window);
        SDL_Quit();
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "eightfuses: %s\n", e.what());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Eight Fuses", e.what(), nullptr);
        SDL_Quit();
        return 1;
    }
}
