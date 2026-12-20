#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <filesystem>

#include "audio/mixer.hpp"
#include "audio/music.hpp"

using namespace md;

namespace {

std::vector<std::uint8_t> voc(std::uint8_t rate_byte, const std::vector<std::uint8_t>& samples) {
    std::vector<std::uint8_t> d(26, 0);
    std::memcpy(d.data(), "Creative Voice File\x1a", 20);
    d[0x14] = 26;
    d[0x16] = 0x0a;
    d[0x17] = 0x01;
    const std::size_t len = samples.size() + 2;
    d.insert(d.end(), {1, static_cast<std::uint8_t>(len), static_cast<std::uint8_t>(len >> 8), 0, rate_byte, 0});
    d.insert(d.end(), samples.begin(), samples.end());
    d.push_back(0);
    return d;
}

double rms(const std::vector<float>& v) {
    double s = 0;
    for (float x : v) s += static_cast<double>(x) * x;
    return std::sqrt(s / static_cast<double>(v.size()));
}

std::filesystem::path game_dir() { return std::filesystem::path(EIGHTFUSES_SOURCE_DIR) / "dyna"; }

}  // namespace

TEST_CASE("sound files: VOC files packed back to back are all found") {
    auto bank = voc(206, {128, 255, 0, 128});
    auto second = voc(156, {128, 128});
    bank.insert(bank.end(), second.begin(), second.end());
    const auto effects = parse_voc_bank(bank);
    REQUIRE(effects.size() == 2);
    CHECK(effects[0].rate == 20000);
    CHECK(effects[0].samples == std::vector<std::int16_t>{0, 127 * 256, -128 * 256, 0});
    CHECK(effects[1].rate == 10000);
    CHECK(effects[1].samples.size() == 2);
}

TEST_CASE("sound files: CMF songs are split and their header read") {
    auto song = [](std::uint8_t note) {
        std::vector<std::uint8_t> d(0x28 + 16, 0);
        std::memcpy(d.data(), "CTMF", 4);
        d[6] = 0x28;            // instruments
        d[8] = 0x28 + 16;       // music
        d[12] = 96;             // ticks per second
        d[0x24] = 1;            // one instrument
        d[0x28 + 10] = 0x0e;    // feedback/connection of instrument 0
        for (int b : {0x00, 0x90, int{note}, 0x7f, 0x30, 0x90, int{note}, 0x00, 0x00, 0xff, 0x2f, 0x00}) d.push_back(static_cast<std::uint8_t>(b));
        return d;
    };
    auto bank = song(60);
    auto b2 = song(72);
    bank.insert(bank.end(), b2.begin(), b2.end());
    const auto songs = parse_cmf_bank(bank);
    REQUIRE(songs.size() == 2);
    CHECK(songs[0].instruments.size() == 1);
    CHECK(songs[0].instruments[0][10] == 0x0e);
    CHECK(songs[0].ticks_per_second == 96);
    CHECK(songs[1].events[2] == 72);
}

TEST_CASE("mixer: an effect plays once at the right length, panned") {
    Mixer m(10000);
    Pcm p;
    p.rate = 5000;
    p.samples.assign(100, 16384);
    m.set_effects({p});
    m.set_volumes(0, 1);
    m.play_effect(0, 1.0f, -1.0f);  // hard left
    std::vector<float> out(2 * 400);
    m.render(out.data(), 400);
    CHECK(out[0] > 0.4f);
    CHECK(out[1] == doctest::Approx(0.0f));
    CHECK(out[2 * 150] > 0.4f);                       // still playing at 150 (100 samples at half rate = 200 frames)
    CHECK(out[2 * 250] == doctest::Approx(0.0f));     // done after 200
}

TEST_CASE("sound files: the game's own sound files" * doctest::skip(!std::filesystem::exists(game_dir() / "DIGI.DAT"))) {
    const GameSounds g = load_game_sounds(game_dir());
    REQUIRE(g.effects.size() == 5);
    for (const auto& e : g.effects) {
        CHECK(e.rate == 20000);
        CHECK(e.samples.size() > 5000);
    }
    REQUIRE(g.adlib.size() == 15);
    REQUIRE(g.has_mod);
    CHECK(g.mod.order.size() == 13);
    CHECK(g.mod.patterns.size() == 7);

    SUBCASE("AdLib song 0 makes sound, the same every time") {
        auto render = [&] {
            auto p = make_cmf_player(g.adlib[0], 22050, false);
            std::vector<float> out(2 * 22050 * 2, 0.0f);
            p->render(out.data(), 22050 * 2, 1.0f);
            return out;
        };
        const auto a = render();
        CHECK(rms(a) > 0.01);
        CHECK(a == render());
    }
    SUBCASE("a short AdLib jingle ends when not looping") {
        auto p = make_cmf_player(g.adlib[3], 22050, false);  // about 2 s
        std::vector<float> out(2 * 22050);
        for (int s = 0; s < 5 && !p->finished(); ++s) p->render(out.data(), 22050, 1.0f);
        CHECK(p->finished());
    }
    SUBCASE("the module makes sound") {
        auto p = make_mod_player(g.mod, 22050, true);
        std::vector<float> out(2 * 22050 * 3, 0.0f);
        p->render(out.data(), 22050 * 3, 1.0f);
        CHECK(rms(out) > 0.01);
        CHECK_FALSE(p->finished());
    }
}

TEST_CASE("CMF player: a note comes out of the OPL chip at the right pitch") {
    for (int note : {57, 69, 81}) {  // A3, A4, A5
        CmfSong s;
        std::array<std::uint8_t, 16> sine{};
        sine[0] = 0x21;  // modulator: sustain, multiple 1
        sine[1] = 0x21;  // carrier: sustain, multiple 1
        sine[2] = 0x3f;  // modulator silent: the carrier stays a pure sine
        sine[3] = 0x00;  // carrier full volume
        sine[4] = sine[5] = 0xf0;  // instant attack
        s.instruments.push_back(sine);
        s.events = {0x00, 0xc0, 0x00, 0x00, 0x90, static_cast<std::uint8_t>(note), 0x7f, 0x60, 0xff, 0x2f, 0x00};
        auto p = make_cmf_player(s, 44100, false);
        std::vector<float> out(2 * 22050, 0.0f);
        p->render(out.data(), 22050, 1.0f);
        int crossings = 0;
        for (std::size_t i = 2 * 2205; i + 2 < out.size(); i += 2)  // skip the attack
            if ((out[i] < 0) != (out[i + 2] < 0)) ++crossings;
        const double seconds = (22050 - 2205) / 44100.0;
        const double hz = crossings / 2.0 / seconds;
        const double expected = 440.0 * std::pow(2.0, (note - 69) / 12.0);
        CHECK(hz == doctest::Approx(expected).epsilon(0.02));
    }
}

TEST_CASE("CMF player: a new note on a busy channel attacks again instead of fading on") {
    CmfSong s;
    std::array<std::uint8_t, 16> pluck{};
    pluck[0] = pluck[1] = 0x01;  // decaying (no sustain), multiple 1
    pluck[2] = 0x3f;             // silent modulator
    pluck[4] = pluck[5] = 0xf4;  // instant attack, medium decay
    pluck[6] = pluck[7] = 0xf4;
    s.instruments.push_back(pluck);
    // note at 0, another at 48 ticks (0.5 s), no note-off in between
    s.events = {0x00, 0xc0, 0x00, 0x00, 0x90, 69, 0x7f, 0x30, 0x90, 72, 0x7f, 0x30, 0xff, 0x2f, 0x00};
    auto p = make_cmf_player(s, 44100, false);
    std::vector<float> out(2 * 44100, 0.0f);
    p->render(out.data(), 44100, 1.0f);
    auto peak = [&](double from, double to) {
        float m = 0;
        for (auto i = static_cast<std::size_t>(from * 44100); i < static_cast<std::size_t>(to * 44100); ++i)
            m = std::max(m, std::fabs(out[2 * i]));
        return m;
    };
    const float first = peak(0.0, 0.05);
    REQUIRE(first > 0.05f);
    CHECK(peak(0.45, 0.5) < first * 0.5f);   // the first note has faded
    CHECK(peak(0.5, 0.55) > first * 0.8f);   // the second starts loud again
}
