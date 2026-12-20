// Music cues, match sound effects and the sound test screen.
#include <algorithm>
#include <cstdio>

#include "app/app.hpp"

namespace md {

namespace {

int wrap(int v, int n) { return n > 0 ? ((v % n) + n) % n : 0; }

std::string upper(std::string s) {
    for (auto& c : s) c = c == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string join(const std::vector<std::string>& v) {
    std::string out;
    for (const auto& s : v) out += (out.empty() ? "" : ", ") + upper(s);
    return out;
}

}  // namespace

void App::update_sound() {
    if (!sound) return;
    switch (mode) {
        case Mode::Title:
        case Mode::Menu:
        case Mode::Lobby:
        case Mode::Browse:
        case Mode::Join: sound->cue(Cue::Title); break;
        case Mode::SoundTest: break;
        case Mode::Match: {
            Cue c = Cue::Battle;
            switch (match.phase) {
                case MatchPhase::Countdown: c = Cue::RoundStart; break;
                case MatchPhase::Playing: c = match.game.sudden_death ? Cue::SuddenDeath : Cue::Battle; break;
                case MatchPhase::RoundOver: c = match.round_winner >= 0 ? Cue::RoundWin : Cue::Draw; break;
                case MatchPhase::Scoreboard: c = Cue::Scoreboard; break;
                case MatchPhase::MatchOver:
                case MatchPhase::Finished:
                    c = settings.rules.mode == GameMode::Coop && match.champion < 0 ? Cue::GameOver : Cue::Champion;
                    break;
            }
            sound->cue(c, match.round);
            sound->match_effects(sound_prev_, match);
            break;
        }
    }
    sound_prev_ = match;
}

// Rows: the effects, then the AdLib songs, then the module.
void App::sound_test_tick() {
    const int effects = sound ? static_cast<int>(sound->files().effects.size()) : 0;
    const int songs = sound ? static_cast<int>(sound->files().adlib.size()) : 0;
    const int rows = effects + songs + (sound && sound->files().has_mod ? 1 : 0);
    const Input act = nav(input->poll_menu());
    if (act & btn::Back) {
        back();
        return;
    }
    if (act & in::Up) sound_test_row = wrap(sound_test_row - 1, rows);
    if (act & in::Down) sound_test_row = wrap(sound_test_row + 1, rows);
    if (act & in::Left) sound_test_row = std::max(0, sound_test_row - 11);
    if (act & in::Right) sound_test_row = std::min(rows - 1, sound_test_row + 11);
    if (!(act & in::Bomb) || !sound) return;
    if (sound_test_row < effects) {
        sound->effect_index(sound_test_row);
    } else if (sound_test_row < effects + songs) {
        sound->play_track(Track{Track::Kind::AdLib, sound_test_row - effects}, false);
    } else {
        sound->play_track(Track{Track::Kind::Mod, 0}, false);
    }
}

void App::draw_sound_test() {
    fill({0, 0, kScreenW, kScreenH}, {24, 26, 48, 255});
    text->draw_centered(kScreenW / 2.0f, 14, "SOUND TEST", color::Yellow, 2);
    if (!sound) return;
    const auto& f = sound->files();
    const int effects = static_cast<int>(f.effects.size());
    const int songs = static_cast<int>(f.adlib.size());
    const int rows = effects + songs + (f.has_mod ? 1 : 0);
    if (rows == 0) {
        text->draw_centered(kScreenW / 2.0f, 160, "NO SOUND FILES FOUND IN THE GAME FOLDER", color::Red);
        return;
    }
    fill({24, 40, 592, 292}, {34, 44, 84, 255});
    char line[96];
    for (int r = 0; r < rows; ++r) {
        const float x = r < 11 ? 36.0f : 330.0f;
        const float y = 50.0f + static_cast<float>(r % 11) * 25.0f;
        const bool sel = r == sound_test_row;
        if (sel) fill({x - 6, y - 4, 286, 24}, {60, 80, 140, 255});
        std::vector<std::string> uses;
        if (r < effects) {
            const auto& e = f.effects[static_cast<std::size_t>(r)];
            std::snprintf(line, sizeof line, "EFFECT %d  %.1fS", r,
                          static_cast<double>(e.samples.size()) / std::max(e.rate, 1));
            uses = sound->uses_of_effect(r);
        } else if (r < effects + songs) {
            std::snprintf(line, sizeof line, "ADLIB %d", r - effects);
            uses = sound->uses_of_track({Track::Kind::AdLib, r - effects});
        } else {
            std::snprintf(line, sizeof line, "MODULE");
            uses = sound->uses_of_track({Track::Kind::Mod, 0});
        }
        text->draw(x, y, line, sel ? color::Yellow : color::White);
        std::string u = join(uses);
        if (u.size() > 34) u = u.substr(0, 33) + ".";
        text->draw(x, y + 10, u.empty() ? "UNUSED" : u, u.empty() ? color::Dim : color::Green);
    }
    text->draw_centered(kScreenW / 2.0f, 342, "ARROWS SELECT   BOMB PLAYS   ESC BACK   USES: DATA/SOUNDS.JSON",
                        color::Dim);
}

}  // namespace md
