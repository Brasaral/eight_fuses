#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

// Readers for the original game's sound files. Nothing here plays sound.
//
//   DIGI.DAT   several Creative Voice Files (VOC) back to back: the effects
//   MUSIC.DAT  several Creative Music Files (CMF, AdLib FM) back to back
//   MUSIC      one 4-channel ProTracker module (M.K.)
namespace md {

// Mono 16-bit PCM.
struct Pcm {
    int rate = 0;
    std::vector<std::int16_t> samples;
};

// Every VOC file found in `data`, in order.
std::vector<Pcm> parse_voc_bank(const std::vector<std::uint8_t>& data);

struct CmfSong {
    // 16 bytes each: modulator/carrier characteristics, levels, attack/decay,
    // sustain/release, waveforms, feedback/connection, padding.
    std::vector<std::array<std::uint8_t, 16>> instruments;
    std::vector<std::uint8_t> events;  // MIDI-like stream with delta times
    int ticks_per_second = 96;
};

// Every CMF song found in `data`, in order.
std::vector<CmfSong> parse_cmf_bank(const std::vector<std::uint8_t>& data);

struct ModSample {
    std::vector<std::int8_t> pcm;
    int volume = 64;  // 0-64
    int finetune = 0;
    std::size_t loop_start = 0, loop_length = 0;  // loop_length > 2 means it loops
};

struct ModCell {
    std::uint16_t period = 0;
    std::uint8_t sample = 0;  // 1-based, 0 = none
    std::uint8_t effect = 0, param = 0;
};

struct ModSong {
    std::array<ModSample, 31> samples;
    std::vector<std::uint8_t> order;
    std::vector<std::array<ModCell, 64 * 4>> patterns;  // [row * 4 + channel]
};

// Throws AssetError for anything but a 4-channel M.K. module.
ModSong parse_mod(const std::vector<std::uint8_t>& data);

// The three files of a copy of the game (missing ones stay empty).
struct GameSounds {
    std::vector<Pcm> effects;
    std::vector<CmfSong> adlib;
    ModSong mod;
    bool has_mod = false;
};

GameSounds load_game_sounds(const std::filesystem::path& game_dir);

}  // namespace md
