#include "update/update.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <vector>

#include <nlohmann/json.hpp>

namespace md::update {

std::optional<std::array<int, 3>> parse_version(std::string_view s) {
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.remove_prefix(1);
    std::array<int, 3> v{};
    for (int i = 0; i < 3; ++i) {
        if (s.empty() || s[0] < '0' || s[0] > '9') return std::nullopt;
        int n = 0;
        while (!s.empty() && s[0] >= '0' && s[0] <= '9') {
            n = n * 10 + (s[0] - '0');
            if (n > 1'000'000) return std::nullopt;
            s.remove_prefix(1);
        }
        v[static_cast<std::size_t>(i)] = n;
        if (i < 2) {
            if (s.empty() || s[0] != '.') return std::nullopt;
            s.remove_prefix(1);
        }
    }
    if (!s.empty()) return std::nullopt;  // pre-releases ("1.2.3-rc1") are not offered
    return v;
}

bool is_newer(std::string_view latest, std::string_view current) {
    const auto l = parse_version(latest), c = parse_version(current);
    return l && c && *l > *c;
}

std::string platform_asset() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "eightfuses-windows-x86_64.exe";
#elif defined(__linux__) && defined(__x86_64__)
    return "eightfuses-linux-x86_64";
#else
    return "";
#endif
}

std::optional<Release> parse_release(std::string_view text, const std::string& asset) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("tag_name") || !j["tag_name"].is_string()) return std::nullopt;
    if (j.value("draft", false) || j.value("prerelease", false)) return std::nullopt;
    Release r;
    const std::string tag = j["tag_name"];
    if (!parse_version(tag)) return std::nullopt;
    r.version = tag[0] == 'v' || tag[0] == 'V' ? tag.substr(1) : tag;
    if (!j.contains("assets") || !j["assets"].is_array()) return std::nullopt;
    for (const auto& a : j["assets"]) {
        if (!a.is_object() || !a.contains("name") || !a.contains("browser_download_url")) continue;
        if (!a["name"].is_string() || !a["browser_download_url"].is_string()) continue;
        const std::string name = a["name"], url = a["browser_download_url"];
        if (url.rfind("https://", 0) != 0) continue;
        if (name == asset) r.exe_url = url;
        if (name == "SHA256SUMS") r.sums_url = url;
    }
    if (r.exe_url.empty() || r.sums_url.empty()) return std::nullopt;
    return r;
}

std::optional<std::string> find_sum(std::string_view sums, std::string_view file) {
    while (!sums.empty()) {
        const auto nl = sums.find('\n');
        std::string_view line = sums.substr(0, nl);
        sums = nl == std::string_view::npos ? std::string_view{} : sums.substr(nl + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() < 66) continue;
        std::string hex(line.substr(0, 64));
        bool ok = true;
        for (char& c : hex) {
            if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
            ok = ok && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
        }
        if (!ok || line[64] != ' ') continue;
        std::string_view name = line.substr(65);
        if (!name.empty() && (name[0] == ' ' || name[0] == '*')) name.remove_prefix(1);
        if (name == file) return hex;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)

namespace {
constexpr std::array<std::uint32_t, 64> kK{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

constexpr std::uint32_t rotr(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
}  // namespace

Sha256::Sha256()
    : h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19} {}

void Sha256::block(const std::uint8_t* p) {
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16; ++i)
        w[i] = (std::uint32_t{p[4 * i]} << 24) | (std::uint32_t{p[4 * i + 1]} << 16) |
               (std::uint32_t{p[4 * i + 2]} << 8) | std::uint32_t{p[4 * i + 3]};
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    auto [a, b, c, d, e, f, g, h] = h_;
    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
        const std::uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    const std::array<std::uint32_t, 8> add{a, b, c, d, e, f, g, h};
    for (std::size_t i = 0; i < 8; ++i) h_[i] += add[i];
}

void Sha256::add(const void* data, std::size_t n) {
    const auto* p = static_cast<const std::uint8_t*>(data);
    bits_ += static_cast<std::uint64_t>(n) * 8;
    while (n > 0) {
        const std::size_t take = std::min(n, 64 - used_);
        std::copy(p, p + take, buf_.begin() + static_cast<std::ptrdiff_t>(used_));
        used_ += take;
        p += take;
        n -= take;
        if (used_ == 64) {
            block(buf_.data());
            used_ = 0;
        }
    }
}

std::string Sha256::hex() {
    const std::uint64_t bits = bits_;
    const std::uint8_t one = 0x80, zero = 0;
    add(&one, 1);
    while (used_ != 56) add(&zero, 1);
    std::array<std::uint8_t, 8> len{};
    for (std::size_t i = 0; i < 8; ++i) len[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
    add(len.data(), len.size());
    std::string out;
    char b[9];
    for (std::uint32_t v : h_) {
        std::snprintf(b, sizeof b, "%08x", static_cast<unsigned>(v));
        out += b;
    }
    return out;
}

std::string sha256_hex(std::string_view data) {
    Sha256 s;
    s.add(data.data(), data.size());
    return s.hex();
}

std::optional<std::string> sha256_file(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    Sha256 s;
    std::vector<char> buf(1 << 16);
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        s.add(buf.data(), static_cast<std::size_t>(in.gcount()));
    }
    if (in.bad()) return std::nullopt;
    return s.hex();
}

}  // namespace md::update
