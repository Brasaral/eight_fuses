#pragma once
#include <array>
#include <memory>
#include <vector>

#include "assets/sound_files.hpp"
#include "audio/music.hpp"

namespace md {

// Mixes sound effects and one music source into interleaved stereo floats.
// Not thread-safe: the caller serialises render() against the other calls.
class Mixer {
public:
    explicit Mixer(int rate) : rate_(rate) {}
    int rate() const { return rate_; }

    void set_effects(std::vector<Pcm> effects) { effects_ = std::move(effects); }
    std::size_t effect_count() const { return effects_.size(); }

    // pan: -1 left .. 1 right
    void play_effect(int id, float volume = 1.0f, float pan = 0.0f);
    void stop_effects();

    void play_music(std::unique_ptr<MusicSource> music);
    void stop_music() { music_.reset(); }
    bool music_playing() const { return music_ && !music_->finished(); }

    void set_volumes(float music, float effects) {
        music_volume_ = music;
        effect_volume_ = effects;
    }

    void render(float* out, int frames);

private:
    struct Voice {
        const Pcm* pcm = nullptr;
        double pos = 0, step = 0;
        float left = 0, right = 0;
    };

    int rate_;
    std::vector<Pcm> effects_;
    std::array<Voice, 16> voices_{};
    std::unique_ptr<MusicSource> music_;
    float music_volume_ = 0.6f, effect_volume_ = 0.8f;
};

}  // namespace md
