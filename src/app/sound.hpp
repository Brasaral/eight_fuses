#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL.h>

#include "assets/sound_files.hpp"
#include "audio/mixer.hpp"
#include "core/match.hpp"

namespace md {

// A piece of music from the original game.
struct Track {
    enum class Kind { AdLib, Mod } kind = Kind::AdLib;
    int index = 0;
    bool operator==(const Track&) const = default;
};

enum class Cue { None, Title, Battle, SuddenDeath, RoundStart, RoundWin, Draw, Scoreboard, Champion, GameOver };

// Plays the player's own copy of the game's sounds through SDL. Silent (but
// harmless to call) when there is no audio device or no sound files.
class Sound {
public:
    // sounds_json: the text of data/sounds.json (origin names it in errors).
    Sound(const std::filesystem::path& game_dir, std::string_view sounds_json, const std::string& origin);
    ~Sound();
    Sound(const Sound&) = delete;
    Sound& operator=(const Sound&) = delete;

    bool available() const { return stream_ != nullptr; }
    const GameSounds& files() const { return files_; }

    void set_volumes(int music, int effects);  // 0-10 each

    void effect(const std::string& name, float pan = 0.0f);
    void effect_index(int index);  // sound test

    // Switches music when the cue (or battle round) changes; same cue keeps playing.
    void cue(Cue c, int round = 0);
    void play_track(std::optional<Track> t, bool loop);  // sound test
    void stop_music();

    // What sounds.json uses an effect or track for (sound test labels).
    std::vector<std::string> uses_of_effect(int index) const;
    std::vector<std::string> uses_of_track(const Track& t) const;

    // Turns what changed between two consecutive displayed states into effects.
    void match_effects(const MatchState& prev, const MatchState& cur);

private:
    static void SDLCALL feed(void* self, SDL_AudioStream* s, int additional, int total);

    GameSounds files_;
    std::map<std::string, int> effects_;
    std::map<std::string, std::vector<std::optional<Track>>> music_;
    SDL_AudioStream* stream_ = nullptr;
    std::mutex mutex_;
    Mixer mixer_;
    std::vector<float> buffer_;
    Cue cue_ = Cue::None;
    int cue_round_ = -1;
};

}  // namespace md
