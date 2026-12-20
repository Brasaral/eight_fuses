#include "assets/sound_files.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

#include "assets/iff.hpp"

namespace md {

namespace {

std::uint16_t le16(const std::vector<std::uint8_t>& d, std::size_t p) {
    return p + 1 < d.size() ? static_cast<std::uint16_t>(d[p] | (d[p + 1] << 8)) : 0;
}
std::uint16_t be16(const std::vector<std::uint8_t>& d, std::size_t p) {
    return p + 1 < d.size() ? static_cast<std::uint16_t>((d[p] << 8) | d[p + 1]) : 0;
}

std::vector<std::size_t> find_all(const std::vector<std::uint8_t>& d, const char* tag) {
    std::vector<std::size_t> out;
    const std::size_t n = std::strlen(tag);
    for (std::size_t i = 0; i + n <= d.size(); ++i)
        if (std::memcmp(&d[i], tag, n) == 0) out.push_back(i);
    return out;
}

// One VOC file starting at `h`.
Pcm parse_voc(const std::vector<std::uint8_t>& d, std::size_t h, std::size_t end) {
    Pcm pcm;
    std::size_t p = h + le16(d, h + 0x14);
    while (p + 4 <= end) {
        const std::uint8_t type = d[p];
        if (type == 0) break;
        const std::size_t len = d[p + 1] | (d[p + 2] << 8) | (static_cast<std::size_t>(d[p + 3]) << 16);
        const std::size_t body = p + 4;
        if (body + len > end) break;
        if (type == 1 && len >= 2) {  // sound data: rate byte, codec, 8-bit unsigned samples
            if (pcm.rate == 0) pcm.rate = 1'000'000 / (256 - d[body]);
            if (d[body + 1] == 0)
                for (std::size_t i = body + 2; i < body + len; ++i)
                    pcm.samples.push_back(static_cast<std::int16_t>((d[i] - 128) * 256));
        } else if (type == 2) {  // continuation
            for (std::size_t i = body; i < body + len; ++i)
                pcm.samples.push_back(static_cast<std::int16_t>((d[i] - 128) * 256));
        } else if (type == 3 && len >= 3) {  // silence
            pcm.samples.insert(pcm.samples.end(), le16(d, body) + 1u, 0);
        }
        p = body + len;
    }
    return pcm;
}

}  // namespace

std::vector<Pcm> parse_voc_bank(const std::vector<std::uint8_t>& data) {
    auto heads = find_all(data, "Creative Voice File\x1a");
    std::vector<Pcm> out;
    for (std::size_t i = 0; i < heads.size(); ++i) {
        const std::size_t end = i + 1 < heads.size() ? heads[i + 1] : data.size();
        Pcm p = parse_voc(data, heads[i], end);
        if (p.rate > 0 && !p.samples.empty()) out.push_back(std::move(p));
    }
    return out;
}

std::vector<CmfSong> parse_cmf_bank(const std::vector<std::uint8_t>& data) {
    auto heads = find_all(data, "CTMF");
    std::vector<CmfSong> out;
    for (std::size_t i = 0; i < heads.size(); ++i) {
        const std::size_t h = heads[i];
        const std::size_t end = i + 1 < heads.size() ? heads[i + 1] : data.size();
        if (h + 0x28 > end) continue;
        const std::size_t instr_off = le16(data, h + 6), music_off = le16(data, h + 8);
        const int clock = le16(data, h + 12);
        const int count = le16(data, h + 0x24);
        CmfSong s;
        s.ticks_per_second = clock > 0 ? clock : 96;
        for (int k = 0; k < count && h + instr_off + (k + 1) * 16u <= end; ++k) {
            std::array<std::uint8_t, 16> ins{};
            std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(h + instr_off + k * 16u), 16, ins.begin());
            s.instruments.push_back(ins);
        }
        if (h + music_off < end)
            s.events.assign(data.begin() + static_cast<std::ptrdiff_t>(h + music_off),
                            data.begin() + static_cast<std::ptrdiff_t>(end));
        out.push_back(std::move(s));
    }
    return out;
}

ModSong parse_mod(const std::vector<std::uint8_t>& d) {
    if (d.size() < 1084 || std::memcmp(&d[1080], "M.K.", 4) != 0) throw AssetError("not a 4-channel MOD");
    ModSong m;
    const int song_len = std::min<int>(d[950], 128);
    m.order.assign(d.begin() + 952, d.begin() + 952 + song_len);
    int patterns = 0;
    for (int i = 0; i < 128; ++i) patterns = std::max(patterns, d[952 + static_cast<std::size_t>(i)] + 1);

    std::size_t p = 1084;
    m.patterns.resize(static_cast<std::size_t>(patterns));
    for (auto& pat : m.patterns)
        for (auto& c : pat) {
            if (p + 4 > d.size()) throw AssetError("MOD patterns truncated");
            c.sample = static_cast<std::uint8_t>((d[p] & 0xf0) | (d[p + 2] >> 4));
            c.period = static_cast<std::uint16_t>(((d[p] & 0x0f) << 8) | d[p + 1]);
            c.effect = d[p + 2] & 0x0f;
            c.param = d[p + 3];
            p += 4;
        }
    for (std::size_t i = 0; i < 31; ++i) {
        const std::size_t h = 20 + i * 30;
        ModSample& s = m.samples[i];
        const std::size_t len = be16(d, h + 22) * 2u;
        s.finetune = static_cast<int>(d[h + 24] & 0x0f);
        if (s.finetune > 7) s.finetune -= 16;
        s.volume = std::min<int>(d[h + 25], 64);
        s.loop_start = be16(d, h + 26) * 2u;
        s.loop_length = be16(d, h + 28) * 2u;
        const std::size_t n = std::min(len, d.size() - std::min(p, d.size()));
        s.pcm.resize(n);
        for (std::size_t k = 0; k < n; ++k) s.pcm[k] = static_cast<std::int8_t>(d[p + k]);
        p += len;
        if (s.loop_start + s.loop_length > s.pcm.size()) s.loop_length = 0;
    }
    return m;
}

namespace {
std::vector<std::uint8_t> read_ci(const std::filesystem::path& dir, const std::string& name) {
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        std::string f = e.path().filename().string();
        std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (f == name && e.is_regular_file()) return read_file(e.path());
    }
    return {};
}
}  // namespace

GameSounds load_game_sounds(const std::filesystem::path& game_dir) {
    GameSounds g;
    g.effects = parse_voc_bank(read_ci(game_dir, "DIGI.DAT"));
    g.adlib = parse_cmf_bank(read_ci(game_dir, "MUSIC.DAT"));
    auto mod = read_ci(game_dir, "MUSIC");
    if (!mod.empty()) {
        try {
            g.mod = parse_mod(mod);
            g.has_mod = true;
        } catch (const AssetError&) {
        }
    }
    return g;
}

}  // namespace md
