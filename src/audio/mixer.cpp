#include "audio/mixer.hpp"

#include <algorithm>
#include <cmath>

namespace md {

void Mixer::play_effect(int id, float volume, float pan) {
    if (id < 0 || static_cast<std::size_t>(id) >= effects_.size()) return;
    const Pcm& p = effects_[static_cast<std::size_t>(id)];
    // A free voice, or else the one closest to finishing.
    Voice* v = &voices_[0];
    double best = -1;
    for (auto& cand : voices_) {
        if (!cand.pcm) {
            v = &cand;
            break;
        }
        const double progress = cand.pos / static_cast<double>(cand.pcm->samples.size());
        if (progress > best) {
            best = progress;
            v = &cand;
        }
    }
    pan = std::clamp(pan, -1.0f, 1.0f);
    *v = {&p, 0.0, static_cast<double>(p.rate) / rate_, volume * (1.0f - std::max(pan, 0.0f)),
          volume * (1.0f + std::min(pan, 0.0f))};
}

void Mixer::stop_effects() {
    for (auto& v : voices_) v.pcm = nullptr;
}

void Mixer::play_music(std::unique_ptr<MusicSource> music) { music_ = std::move(music); }

void Mixer::render(float* out, int frames) {
    std::fill(out, out + 2 * frames, 0.0f);
    if (music_ && !music_->finished()) music_->render(out, frames, music_volume_);

    for (auto& v : voices_) {
        if (!v.pcm) continue;
        const auto& s = v.pcm->samples;
        for (int i = 0; i < frames; ++i) {
            const auto k = static_cast<std::size_t>(v.pos);
            if (k + 1 >= s.size()) {
                v.pcm = nullptr;
                break;
            }
            const double f = v.pos - static_cast<double>(k);
            const float x = static_cast<float>((s[k] + (s[k + 1] - s[k]) * f) / 32768.0) * effect_volume_;
            out[2 * i] += x * v.left;
            out[2 * i + 1] += x * v.right;
            v.pos += v.step;
        }
    }
    // Soft limit so a pile of explosions does not clip harshly.
    for (int i = 0; i < 2 * frames; ++i) out[i] = std::tanh(out[i]);
}

}  // namespace md
