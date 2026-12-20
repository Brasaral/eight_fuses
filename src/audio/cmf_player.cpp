// CMF playback on an emulated YM3812, following what Creative's SBFMDRV does:
// MIDI channel n drives OPL channel n; with rhythm mode on, channels 11-15 are
// the five percussion voices (bass drum, snare, tom, cymbal, hi-hat).
#include <array>
#include <cmath>
#include <utility>
#include <vector>

#include <ymfm_opl.h>

#include "audio/music.hpp"

namespace md {

namespace {

constexpr std::uint32_t kOplClock = 3'579'545;
constexpr std::array<std::uint8_t, 9> kModulatorSlot{0x00, 0x01, 0x02, 0x08, 0x09, 0x0a, 0x10, 0x11, 0x12};

// Percussion: OPL channel giving the pitch, operator slot, 0xBD key bit.
struct Drum {
    int channel;
    std::uint8_t slot;
    std::uint8_t bit;
};
constexpr std::array<Drum, 5> kDrums{{
    {6, 0x10, 0x10},  // 11 bass drum (both operators of channel 6)
    {7, 0x14, 0x08},  // 12 snare
    {8, 0x12, 0x04},  // 13 tom-tom
    {8, 0x15, 0x02},  // 14 top cymbal
    {7, 0x11, 0x01},  // 15 hi-hat
}};

class CmfPlayer final : public MusicSource, private ymfm::ymfm_interface {
public:
    CmfPlayer(const CmfSong& song, int rate, bool loop)
        : song_(song), chip_(*this), loop_(loop), out_rate_(rate) {
        chip_.reset();
        native_rate_ = chip_.sample_rate(kOplClock);
        samples_per_tick_ = static_cast<double>(native_rate_) / song_.ticks_per_second;
        step_ = static_cast<double>(native_rate_) / out_rate_;
        restart();
    }

    bool finished() const override { return done_; }

    void render(float* out, int frames, float gain) override {
        for (int i = 0; i < frames; ++i) {
            pos_ += step_;
            while (pos_ >= 1.0) {
                pos_ -= 1.0;
                prev_ = cur_;
                cur_ = next_native();
            }
            const float v = static_cast<float>(prev_ + (cur_ - prev_) * pos_) * gain;
            out[2 * i] += v;
            out[2 * i + 1] += v;
        }
    }

private:
    void write(int reg, int value) {
        chip_.write_address(static_cast<std::uint8_t>(reg));
        chip_.write_data(static_cast<std::uint8_t>(value));
    }

    void restart() {
        for (int r = 0x20; r <= 0xf5; ++r) write(r, 0);
        write(0x01, 0x20);  // allow waveform select
        write(0x08, 0x00);
        for (int c = 0; c < 9; ++c) write(0xb0 + c, 0);
        bd_ = 0;
        write(0xbd, 0);
        program_.fill(0);
        note_.fill(-1);
        pending_.clear();
        p_ = 0;
        wait_ = read_delta();
        tick_ = 0;
    }

    double next_native() {
        tick_ += 1.0;
        while (!done_ && tick_ >= samples_per_tick_) {
            tick_ -= samples_per_tick_;
            advance_tick();
        }
        ymfm::ym3812::output_data o;
        chip_.generate(&o);
        // Key-ons wait one chip sample after their key-off, or the envelope
        // never sees the key released and the new note does not restart.
        for (auto [reg, value] : pending_) write(reg, value);
        pending_.clear();
        return o.data[0] / 32768.0;
    }

    std::uint32_t read_delta() {
        std::uint32_t v = 0;
        while (p_ < song_.events.size()) {
            const std::uint8_t b = song_.events[p_++];
            v = (v << 7) | (b & 0x7f);
            if (!(b & 0x80)) break;
        }
        return v;
    }

    void advance_tick() {
        if (wait_ > 0) --wait_;
        while (!done_ && wait_ == 0) {
            if (!event()) {  // end of song
                if (loop_) {
                    restart();
                } else {
                    done_ = true;
                    for (int c = 0; c < 9; ++c) write(0xb0 + c, 0);
                    write(0xbd, 0);
                }
                return;
            }
            wait_ = read_delta();
        }
    }

    std::uint8_t byte() { return p_ < song_.events.size() ? song_.events[p_++] : 0; }

    // Runs one event; false at the end of the song.
    bool event() {
        if (p_ >= song_.events.size()) return false;
        if (song_.events[p_] & 0x80) status_ = song_.events[p_++];
        const int ch = status_ & 0x0f;
        switch (status_ & 0xf0) {
            case 0x80: {
                const int n = byte();
                byte();
                note_off(ch, n);
                break;
            }
            case 0x90: {
                const int n = byte(), vel = byte();
                if (vel) {
                    note_on(ch, n);
                } else {
                    note_off(ch, n);
                }
                break;
            }
            case 0xa0:
            case 0xe0: byte(), byte(); break;
            case 0xb0: {
                const int c = byte(), v = byte();
                if (c == 0x67) {  // rhythm mode
                    bd_ = v ? 0x20 : 0;
                    write(0xbd, bd_);
                }
                break;
            }
            case 0xc0: program_[static_cast<std::size_t>(ch)] = byte(); break;
            case 0xd0: byte(); break;
            default:
                if (status_ == 0xff) {
                    const int type = byte();
                    const std::uint32_t len = read_delta();
                    if (type == 0x2f) return false;
                    p_ += len;
                } else {  // sysex
                    p_ += read_delta();
                }
                break;
        }
        return true;
    }

    const std::array<std::uint8_t, 16>* instrument(int ch) const {
        const std::size_t i = program_[static_cast<std::size_t>(ch)];
        return i < song_.instruments.size() ? &song_.instruments[i] : nullptr;
    }

    // Operator registers from instrument half `src` (0 modulator, 1 carrier).
    void write_operator(std::uint8_t slot, const std::array<std::uint8_t, 16>& ins, int src) {
        write(0x20 + slot, ins[static_cast<std::size_t>(0 + src)]);
        write(0x40 + slot, ins[static_cast<std::size_t>(2 + src)]);
        write(0x60 + slot, ins[static_cast<std::size_t>(4 + src)]);
        write(0x80 + slot, ins[static_cast<std::size_t>(6 + src)]);
        write(0xe0 + slot, ins[static_cast<std::size_t>(8 + src)]);
    }

    static void frequency(int note, int& block, int& fnum) {
        const double hz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
        block = 0;
        double f = hz * (1 << 20) / 49716.0;  // F-number at block 0
        while (f >= 1024.0 && block < 7) {
            f /= 2.0;
            ++block;
        }
        fnum = static_cast<int>(std::lround(std::min(f, 1023.0)));
    }

    void set_pitch(int channel, int note, bool key_on) {
        int block, fnum;
        frequency(note, block, fnum);
        write(0xa0 + channel, fnum & 0xff);
        const int b0 = (block << 2) | (fnum >> 8);
        write(0xb0 + channel, b0);
        if (key_on) pending_.emplace_back(0xb0 + channel, 0x20 | b0);
    }

    void note_on(int ch, int note) {
        const auto* ins = instrument(ch);
        if (!ins) return;
        if (bd_ && ch >= 11) {
            const Drum& d = kDrums[static_cast<std::size_t>(ch - 11)];
            if (ch == 11) {
                write_operator(0x10, *ins, 0);
                write_operator(0x13, *ins, 1);
                write(0xc6, (*ins)[10]);
            } else {
                write_operator(d.slot, *ins, 0);
            }
            set_pitch(d.channel, note, false);
            bd_ &= ~d.bit;
            write(0xbd, bd_);
            bd_ |= d.bit;
            pending_.emplace_back(0xbd, bd_);
            return;
        }
        if (ch >= (bd_ ? 6 : 9)) return;
        const std::uint8_t mod = kModulatorSlot[static_cast<std::size_t>(ch)];
        write_operator(mod, *ins, 0);
        write_operator(static_cast<std::uint8_t>(mod + 3), *ins, 1);
        write(0xc0 + ch, (*ins)[10]);
        set_pitch(ch, note, true);
        note_[static_cast<std::size_t>(ch)] = note;
    }

    void note_off(int ch, int note) {
        if (bd_ && ch >= 11) {
            bd_ &= ~kDrums[static_cast<std::size_t>(ch - 11)].bit;
            write(0xbd, bd_);
            return;
        }
        if (ch >= 9 || note_[static_cast<std::size_t>(ch)] != note) return;
        set_pitch(ch, note, false);
        note_[static_cast<std::size_t>(ch)] = -1;
    }

    const CmfSong& song_;
    ymfm::ym3812 chip_;
    bool loop_;
    int out_rate_;
    std::uint32_t native_rate_ = 49716;
    double samples_per_tick_ = 0, step_ = 1, pos_ = 0, tick_ = 0;
    double prev_ = 0, cur_ = 0;

    std::size_t p_ = 0;
    std::uint32_t wait_ = 0;
    std::uint8_t status_ = 0;
    int bd_ = 0;
    std::array<int, 16> program_{};
    std::array<int, 9> note_{};
    bool done_ = false;
    std::vector<std::pair<int, int>> pending_;  // register writes after the next sample
};

}  // namespace

std::unique_ptr<MusicSource> make_cmf_player(const CmfSong& song, int rate, bool loop) {
    return std::make_unique<CmfPlayer>(song, rate, loop);
}

}  // namespace md
