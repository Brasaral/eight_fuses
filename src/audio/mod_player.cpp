// Minimal ProTracker player: notes, samples with loops, set volume (C),
// position jump (B), pattern break (D) and speed/tempo (F). Enough for the
// game's module, which uses no effects at all.
#include <algorithm>
#include <array>
#include <cmath>

#include "audio/music.hpp"

namespace md {

namespace {

constexpr double kPalClock = 7'093'789.2;

class ModPlayer final : public MusicSource {
public:
    ModPlayer(const ModSong& song, int rate, bool loop) : song_(song), rate_(rate), loop_(loop) {
        done_ = song_.order.empty();
        if (!done_) play_row();
    }

    bool finished() const override { return done_; }

    void render(float* out, int frames, float gain) override {
        const double tick_len = rate_ * 2.5 / tempo_;
        for (int i = 0; i < frames && !done_; ++i) {
            float l = 0, r = 0;
            for (std::size_t c = 0; c < 4; ++c) {
                const float v = voice(chans_[c]);
                if (c == 0 || c == 3) {  // Amiga: 0 and 3 left, 1 and 2 right (softened)
                    l += v * 0.75f;
                    r += v * 0.25f;
                } else {
                    l += v * 0.25f;
                    r += v * 0.75f;
                }
            }
            out[2 * i] += l * gain;
            out[2 * i + 1] += r * gain;
            if (++tick_pos_ >= tick_len) {
                tick_pos_ -= tick_len;
                if (++tick_ >= speed_) {
                    tick_ = 0;
                    next_row();
                }
            }
        }
    }

private:
    struct Chan {
        const ModSample* s = nullptr;
        double pos = 0, step = 0;
        int volume = 0;
        bool on = false;
    };

    float voice(Chan& c) const {
        if (!c.on || !c.s || c.s->pcm.empty()) return 0;
        const auto& pcm = c.s->pcm;
        const auto i = static_cast<std::size_t>(c.pos);
        const double f = c.pos - static_cast<double>(i);
        const std::size_t j = i + 1 < pcm.size() ? i + 1 : i;
        const double v = pcm[i] + (pcm[j] - pcm[i]) * f;
        c.pos += c.step;
        const bool loops = c.s->loop_length > 2;
        if (loops) {
            const double end = static_cast<double>(c.s->loop_start + c.s->loop_length);
            while (c.pos >= end) c.pos -= static_cast<double>(c.s->loop_length);
        } else if (c.pos >= static_cast<double>(pcm.size())) {
            c.on = false;
        }
        return static_cast<float>(v / 128.0 * c.volume / 64.0) * 0.5f;
    }

    void play_row() {
        const auto& pat = song_.patterns[song_.order[order_]];
        jump_ = -1;
        break_row_ = -1;
        for (std::size_t c = 0; c < 4; ++c) {
            const ModCell& cell = pat[static_cast<std::size_t>(row_) * 4 + c];
            Chan& ch = chans_[c];
            if (cell.sample > 0 && cell.sample <= 31) {
                ch.s = &song_.samples[cell.sample - 1u];
                ch.volume = ch.s->volume;
            }
            if (cell.period > 0 && ch.s) {
                const double hz = kPalClock / (cell.period * 2.0) * std::pow(2.0, ch.s->finetune / 96.0);
                ch.step = hz / rate_;
                ch.pos = 0;
                ch.on = true;
            }
            switch (cell.effect) {
                case 0xb: jump_ = cell.param; break;
                case 0xc: ch.volume = std::min<int>(cell.param, 64); break;
                case 0xd: break_row_ = (cell.param >> 4) * 10 + (cell.param & 0xf); break;
                case 0xf:
                    if (cell.param == 0) break;
                    if (cell.param < 32) {
                        speed_ = cell.param;
                    } else {
                        tempo_ = cell.param;
                    }
                    break;
                default: break;
            }
        }
    }

    void next_row() {
        if (jump_ >= 0 || break_row_ >= 0) {
            order_ = jump_ >= 0 ? static_cast<std::size_t>(jump_) : order_ + 1;
            row_ = std::clamp(break_row_, 0, 63);
        } else if (++row_ >= 64) {
            row_ = 0;
            ++order_;
        }
        if (order_ >= song_.order.size()) {
            if (!loop_) {
                done_ = true;
                return;
            }
            order_ = 0;
        }
        play_row();
    }

    const ModSong& song_;
    int rate_;
    bool loop_;
    bool done_ = false;
    std::array<Chan, 4> chans_{};
    std::size_t order_ = 0;
    int row_ = 0, tick_ = 0, speed_ = 6, tempo_ = 125;
    double tick_pos_ = 0;
    int jump_ = -1, break_row_ = -1;
};

}  // namespace

std::unique_ptr<MusicSource> make_mod_player(const ModSong& song, int rate, bool loop) {
    return std::make_unique<ModPlayer>(song, rate, loop);
}

}  // namespace md
