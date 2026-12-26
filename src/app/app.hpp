#pragma once
#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "assets/sprite_map.hpp"
#include "core/match.hpp"
#include "input/local_input.hpp"
#include "net/session.hpp"
#include "render/fuse_art.hpp"
#include "render/game_renderer.hpp"
#include "render/text.hpp"
#include "render/textures.hpp"
#include "app/sound.hpp"
#include "app/updater.hpp"

namespace md {

// Match setup choices (battle or co-op). Saved between runs.
struct MenuModel {
    // In co-op, Wins is the team's lives and TimeUp is friendly fire.
    // In the order shown. Fire..Curse (which power-ups are in) are one line of icons.
    enum Row { Mode, World, ArenaSize, Pace, Time, BombColor, Wins, LivesRule, Respawn, TimeUp, Items, Fire, Bomb, Speed, Kick, Shield, Curse, Start, RowCount };
    static bool is_kind(int row) { return row >= Fire && row <= Curse; }

    bool coop = false;
    int players = 1;  // seats taken (LocalInput): the device that chose the game, then whoever joins
    int lives = 3;  // co-op team lives
    bool lives_per_player = false;  // co-op: a life per fallen player (else only when all fall)
    bool shown(int row) const { return (row != LivesRule && row != Respawn) || coop; }  // co-op only rows
    int respawn = 0;  // co-op: index into kRespawnCosts (with EACH DEATH only on or off: it costs a life)
    bool friendly_fire = true;
    bool fast = false;  // game speed: NORMAL (the original's pace) or FAST
    bool own_bomb_colors = false;  // BOMB COLOR: all BLACK or each player's OWN
    int wins = 3;
    int world = 1;  // 0 = random
    int arena = -1;  // index into kArenaSizes, -1 = AUTO, -2 = AUTO LARGE, -3 = AUTO NOSCROLL
    int time = 5;   // index into kTimes
    bool sudden_death = true;
    int items = 2;  // index into kItemFrequencies
    std::array<bool, 6> enabled{true, true, true, true, true, true};  // Fire..Curse
    int row = Start;
    int kind = 0;  // the power-up icon last selected
    std::string address = "127.0.0.1";  // last address joined
    int music_volume = 4, effects_volume = 8;  // 0-10; the 90s music is best kept in the background

    static constexpr std::array<int, 8> kTimes{0, 60, 90, 120, 150, 180, 240, 300};  // seconds, 0 = none
    static constexpr std::array<int, 7> kRespawnCosts{0, 10, 15, 20, 30, 45, 60};  // seconds, 0 = off
    static constexpr int kRespawnDefault = 3;
    static constexpr std::array<const char*, 4> kItemFrequencies{"NONE", "LOW", "NORMAL", "HIGH"};
    static constexpr std::array<int, 4> kItemPermille{0, 150, 300, 500};

    void move(int delta);    // up/down
    void change(int delta);  // left/right on the current row
    void confirm();          // the bomb button on the current row (not on Start)
    std::array<std::string, 3> help() const;  // what the current row does, lines of up to 35 characters
    std::string value_text(int row) const;
    const char* row_label(int row) const;

    MatchSettings to_settings(const Rules& base, std::uint64_t seed) const;

    // The host's choices as shown to clients in the lobby (everything but players).
    std::vector<std::uint8_t> lobby_blob() const;
    void apply_lobby_blob(const std::vector<std::uint8_t>& blob);

    void load(const std::filesystem::path& file);
    void save(const std::filesystem::path& file) const;
};

// Random-walking bots for --demo: hold a direction for a while, sometimes bomb.
struct DemoBots {
    Rng rng = Rng::seeded(12345);
    std::array<Input, kMaxPlayers> held{};
    std::array<int, kMaxPlayers> left{};
    Inputs next();
};

// First screen: local or network play.
struct TitleModel {
    // Update is shown only while a newer version is offered.
    enum Row { Update, Local, Host, Join, Music, Effects, Quit, RowCount };
    int row = Local;
};

// JOIN NETWORK GAME: the games found on the LAN, below them DIRECT JOIN, which
// opens a dialog for an address (MenuModel::address). Text input, and with it
// the system's on-screen keyboard, is only on while that dialog is open.
struct JoinModel {
    int row = 0;          // the selected game
    bool direct = false;  // DIRECT JOIN is selected instead
    bool dialog = false;  // the address dialog is open
    bool on_join = false;  // in the dialog: JOIN is selected rather than the address
    bool fresh = true;    // the next character typed replaces the old address
    bool keypad = false;  // our own keypad is open (a gamepad and no system keyboard)
    int key = 0;          // its selected key
};

// On-screen keypad for the address: 3 rows of 5 keys.
inline constexpr std::array<const char*, 15> kKeypad{"1", "2", "3", "4", "5", "6", "7", "8", "9", "0",
                                                     ".", ":", "DEL", "CLEAR", "JOIN"};

class App {
public:
    enum class Mode {
        Title,
        Menu,   // battle setup: local, or hosting (then it is also the lobby)
        Lobby,  // client: waiting for the host
        Match,
        SoundTest,  // --sound-test only
        Browse,  // joining: games found on the local network, or an address
    };

    SDL_Window* window = nullptr;
    SDL_Renderer* ren = nullptr;
    std::unique_ptr<FuseLogo> logo;  // made when the title is first shown
    SDL_Texture* logo_texture = nullptr;
    SpriteMap map;
    Rules base_rules;
    std::unique_ptr<TextureCache> tex;
    std::unique_ptr<GameRenderer> renderer;
    std::unique_ptr<Text> text;
    std::unique_ptr<LocalInput> input;
    std::unique_ptr<Sound> sound;  // null in screenshot runs
    std::unique_ptr<Updater> updater;  // null if this build does not update itself
    std::vector<std::string> player_names;
    std::filesystem::path menu_file;

    Mode mode = Mode::Title;
    TitleModel title;
    MenuModel menu;
    MatchSettings settings;
    MatchState match;
    bool demo = false;
    std::optional<int> time_override_seconds;  // --time, for testing
    int start_stage = 1;                       // --stage: co-op stage within the world, for testing
    DemoBots bots;
    bool quit = false;
    // The camera on a scrolling arena (playfield pixels at the view's centre):
    // follows this machine's living players; with none alive their keys move it.
    float cam_x = 0, cam_y = 0;
    int cam_round = -1;  // the round / stage the camera was placed for
    void update_camera();
    std::vector<int> local_slots() const;  // this machine's player slots
    // Co-op, once every monster is beaten and the exit is still hidden: how
    // close this machine's nearest living player is (0 cold .. 3 burning),
    // else -1. Only shown, never part of the game.
    int exit_warmth() const;
    bool paused = false;  // the pause menu is open over the match
    int pause_row = 0;
    bool pause_prev = false;   // pause button down last tick
    bool swallow_bomb = false;  // after the pause menu: bomb buttons count once released
    std::vector<LocalInput::Source> join_held;  // setup / lobby: devices whose join/leave was down
    Inputs local_inputs();      // this machine's players, with the pause rules applied

    // ---- network ----
    std::unique_ptr<net::Session> net;  // set while hosting or joined
    std::uint16_t port = net::kDefaultPort;
    int input_delay = 2;
    std::optional<int> autostart;            // host: start once this many players are in (testing)
    std::optional<std::uint32_t> exit_after;  // print the confirmed hash at this tick, then quit (testing)
    MenuModel host_menu;                     // client: the host's settings, for display
    std::unique_ptr<net::LanBrowser> browser;  // while the join screen is open (null: cannot search)
    JoinModel joining;

    void start_match(std::uint64_t seed);
    bool host_game();                        // false: see status
    bool join_game(const std::string& addr);  // "host" or "host:port"
    void open_browser();                     // the join screen
    void seat_first();                       // the device that chose on the title screen is player 1
    void tick();                             // one 60 Hz step of whatever is on screen
    void draw();
    void key(SDL_Keycode k);
    void text_input(const char* utf8);  // typed characters (address field)
    const std::string& status_text() const { return status; }

private:
    // menu navigation with key repeat
    Input menu_prev = 0;
    int menu_repeat = 0;
    Input nav(Input held);  // presses plus auto-repeat of held directions

    // messages
    std::string status;  // title screen: why we are back here
    std::string notice;  // in game: someone left, desync
    int notice_ticks = 0;
    std::optional<std::uint32_t> desync_tick;
    int stall_ticks = 0;
    int exit_countdown = -1;

    // sound
    MatchState sound_prev_;
    int sound_test_row = 0;
    void update_sound();
    void sound_test_tick();
    void draw_sound_test();

    void seat_tick();   // setup / lobby: other local players join and leave
    void back();        // Back button / Esc on the current screen
    void pause_tick(Input act);
    void draw_pause();
    void keypad_tick(Input act);
    void type_address(char c);
    void join_from_browser(const std::string& addr);
    void open_typing();   // the system's on-screen keyboard, or our keypad for a gamepad
    void close_dialog();
    void dialog_tick(Input act);
    void draw_dialog();
    void draw_keypad();
    void menu_tick();
    void draw_menu();
    void draw_settings(const MenuModel& m, bool editing);
    void title_tick();
    bool update_offered() const;  // the title screen shows the UPDATE row
    void draw_title();
    void draw_castle();  // the title picture as a full-screen background
    void draw_logo();    // EIGHT FUSES in burning fuse cord
    void browse_tick();
    void draw_browse();
    void lobby_tick();
    void draw_lobby();
    void draw_slots(float x, float y, float w, float h);
    void net_events();
    void net_match_tick();
    void back_to_title(std::string why);
    void end_match();  // back to the setup / lobby screen
    void draw_match();
    void draw_hud();
    void draw_scoreboard();
    void draw_champion();
    void draw_coop_end();  // game over, or every stage cleared
    void draw_bomber(int slot, int frame, float x, float y, int scale = 1);
    void fill(SDL_FRect r, SDL_Color c);
};

}  // namespace md
