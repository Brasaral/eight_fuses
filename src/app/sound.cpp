#include "app/sound.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>

#include <nlohmann/json.hpp>

namespace md {

namespace {

constexpr int kRate = 48000;

std::optional<Track> parse_track(const nlohmann::json& j) {
    if (j.is_object()) {
        if (j.contains("adlib")) return Track{Track::Kind::AdLib, j["adlib"].get<int>()};
        if (j.value("mod", false)) return Track{Track::Kind::Mod, 0};
    }
    return std::nullopt;
}

const char* cue_name(Cue c) {
    switch (c) {
        case Cue::Title: return "title";
        case Cue::Battle: return "battle";
        case Cue::SuddenDeath: return "sudden_death";
        case Cue::RoundStart: return "round_start";
        case Cue::RoundWin: return "round_win";
        case Cue::Draw: return "draw";
        case Cue::Scoreboard: return "scoreboard";
        case Cue::Champion: return "champion";
        case Cue::GameOver: return "game_over";
        default: return "";
    }
}

bool cue_loops(Cue c) { return c != Cue::RoundStart && c != Cue::RoundWin && c != Cue::Draw && c != Cue::GameOver; }

}  // namespace

Sound::Sound(const std::filesystem::path& game_dir, std::string_view sounds_json, const std::string& origin)
    : mixer_(kRate) {
    try {
        files_ = load_game_sounds(game_dir);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "eightfuses: sound files: %s\n", e.what());
    }
    try {
        {
            const auto j = nlohmann::json::parse(sounds_json);
            const nlohmann::json effects = j.value("effects", nlohmann::json::object());
            const nlohmann::json music = j.value("music", nlohmann::json::object());
            for (auto& [name, v] : effects.items()) effects_[name] = v.get<int>();
            for (auto& [name, v] : music.items()) {
                auto& list = music_[name];
                if (v.is_array()) {
                    for (const auto& t : v) list.push_back(parse_track(t));
                } else {
                    list.push_back(parse_track(v));
                }
            }
        }
    } catch (const nlohmann::json::exception& e) {
        std::fprintf(stderr, "eightfuses: %s: %s\n", origin.c_str(), e.what());
    }
    mixer_.set_effects(files_.effects);

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return;
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, kRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Sound::feed, this);
    if (!stream_) {
        std::fprintf(stderr, "eightfuses: no audio: %s\n", SDL_GetError());
        return;
    }
    SDL_ResumeAudioStreamDevice(stream_);
}

Sound::~Sound() {
    if (stream_) SDL_DestroyAudioStream(stream_);
}

void SDLCALL Sound::feed(void* self, SDL_AudioStream* s, int additional, int) {
    auto* me = static_cast<Sound*>(self);
    const int frames = additional / static_cast<int>(2 * sizeof(float));
    if (frames <= 0) return;
    me->buffer_.resize(static_cast<std::size_t>(frames) * 2);
    {
        std::lock_guard lock(me->mutex_);
        me->mixer_.render(me->buffer_.data(), frames);
    }
    SDL_PutAudioStreamData(s, me->buffer_.data(), frames * static_cast<int>(2 * sizeof(float)));
}

void Sound::set_volumes(int music, int effects) {
    std::lock_guard lock(mutex_);
    // Balanced so music and effects sound about equally loud at the defaults.
    mixer_.set_volumes(static_cast<float>(std::clamp(music, 0, 10)) * 0.1f,
                       static_cast<float>(std::clamp(effects, 0, 10)) * 0.05f);
}

void Sound::effect(const std::string& name, float pan) {
    auto it = effects_.find(name);
    if (it == effects_.end()) return;
    std::lock_guard lock(mutex_);
    mixer_.play_effect(it->second, 1.0f, pan * 0.6f);
}

void Sound::effect_index(int index) {
    std::lock_guard lock(mutex_);
    mixer_.play_effect(index);
}

void Sound::play_track(std::optional<Track> t, bool loop) {
    std::unique_ptr<MusicSource> src;
    if (t && t->kind == Track::Kind::AdLib && t->index >= 0 && static_cast<std::size_t>(t->index) < files_.adlib.size())
        src = make_cmf_player(files_.adlib[static_cast<std::size_t>(t->index)], kRate, loop);
    else if (t && t->kind == Track::Kind::Mod && files_.has_mod)
        src = make_mod_player(files_.mod, kRate, loop);
    std::lock_guard lock(mutex_);
    mixer_.play_music(std::move(src));
}

void Sound::stop_music() {
    std::lock_guard lock(mutex_);
    mixer_.stop_music();
    cue_ = Cue::None;
}

void Sound::cue(Cue c, int round) {
    // Sudden death without its own music keeps the battle music going.
    if (c == Cue::SuddenDeath && !music_.contains(cue_name(c))) c = Cue::Battle;
    if (c == Cue::GameOver && !music_.contains(cue_name(c))) c = Cue::Draw;
    if (c == cue_ && (c != Cue::Battle || round == cue_round_)) return;
    cue_ = c;
    cue_round_ = round;
    auto it = music_.find(cue_name(c));
    std::optional<Track> t;
    if (it != music_.end() && !it->second.empty())
        t = it->second[static_cast<std::size_t>(std::max(round - 1, 0)) % it->second.size()];
    play_track(t, cue_loops(c));
}

std::vector<std::string> Sound::uses_of_effect(int index) const {
    std::vector<std::string> out;
    for (const auto& [name, i] : effects_)
        if (i == index) out.push_back(name);
    return out;
}

std::vector<std::string> Sound::uses_of_track(const Track& t) const {
    std::vector<std::string> out;
    for (const auto& [name, list] : music_)
        for (const auto& entry : list)
            if (entry && *entry == t) {
                out.push_back(name);
                break;
            }
    return out;
}

void Sound::match_effects(const MatchState& prev, const MatchState& cur) {
    if (prev.round != cur.round || cur.game.tick == prev.game.tick) return;
    const GameState& a = prev.game;
    const GameState& b = cur.game;
    const float width = static_cast<float>(std::max(b.arena.w, 1) * kCellSub);
    auto pan = [&](int x) { return static_cast<float>(x) / width * 2.0f - 1.0f; };

    bool exploded = false, placed = false, kicked = false;
    float explosion_pan = 0, place_pan = 0, kick_pan = 0;
    for (std::size_t i = 0; i < b.bombs.size(); ++i) {
        const Bomb& pb = a.bombs[i];
        const Bomb& cb = b.bombs[i];
        if (cb.active && (!pb.active || cb.fuse > pb.fuse)) {
            placed = true;
            place_pan = pan(cb.x);
        }
        if (pb.active && !cb.active) {
            exploded = true;
            explosion_pan = pan(pb.x);
        }
        if (pb.active && cb.active && pb.slide == Dir::None && cb.slide != Dir::None) {
            kicked = true;
            kick_pan = pan(cb.x);
        }
    }
    // One of each per tick: a chain reaction is one big bang.
    if (exploded) effect("explosion", explosion_pan);
    if (placed) effect("bomb_place", place_pan);
    if (kicked) effect("kick", kick_pan);

    bool monster_died = false;
    float monster_pan = 0;
    for (std::size_t i = 0; i < b.monsters.size(); ++i) {
        if (a.monsters[i].state == MonsterState::Alive && b.monsters[i].state == MonsterState::Dying) {
            monster_died = true;
            monster_pan = pan(b.monsters[i].x);
        }
    }
    if (monster_died) effect("monster_death", monster_pan);
    if (b.exit_shown && !a.exit_shown) effect("exit", pan(b.exit.x * kCellSub + kCellSub / 2));

    for (std::size_t i = 0; i < b.players.size(); ++i) {
        const Player& pa = a.players[i];
        const Player& pc = b.players[i];
        if (pa.state == PlayerState::Alive && pc.state == PlayerState::Dying) effect("death", pan(pc.x));
        if (pc.state == PlayerState::Alive && pa.state != PlayerState::Alive) effect("pickup", pan(pc.x));  // revived
        if (pc.state != PlayerState::Alive || pa.state != PlayerState::Alive) continue;
        if (pa.shield && !pc.shield) {  // the shield took a hit
            effect("kick", pan(pc.x));
            continue;
        }
        if (pc.curse != Curse::None && pa.curse == Curse::None) {
            effect("curse", pan(pc.x));
        } else if (pc.bombs > pa.bombs || pc.range > pa.range || pc.speed_steps > pa.speed_steps ||
                   (pc.kick && !pa.kick) || (pc.shield && !pa.shield) || (pc.flame_pass && !pa.flame_pass) || pc.invuln > pa.invuln) {
            effect("pickup", pan(pc.x));
        }
    }
}

}  // namespace md
