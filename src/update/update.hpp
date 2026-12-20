#pragma once
// Pure pieces of the automatic update, no SDL or network: versions, the GitHub
// release description, the release's SHA256SUMS and SHA-256 itself.
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace md::update {

// "1.2.3" or "v1.2.3" -> {1, 2, 3}; anything else -> nullopt.
std::optional<std::array<int, 3>> parse_version(std::string_view s);
// True if `latest` is a valid version newer than `current`.
bool is_newer(std::string_view latest, std::string_view current);

// The release file for this system: "eightfuses-linux-x86_64" or
// "eightfuses-windows-x86_64.exe" (empty where no release is built).
std::string platform_asset();

// What the updater needs from GitHub's "latest release" JSON.
struct Release {
    std::string version;   // without the leading v
    std::string exe_url;   // the asset for this system
    std::string sums_url;  // SHA256SUMS
};
std::optional<Release> parse_release(std::string_view json, const std::string& asset);

// The lowercase hex SHA-256 listed for `file` in a SHA256SUMS text
// ("<hex>  <name>" or "<hex> *<name>" per line).
std::optional<std::string> find_sum(std::string_view sums, std::string_view file);

class Sha256 {
public:
    Sha256();
    void add(const void* data, std::size_t n);
    std::string hex();  // finishes; lowercase

private:
    void block(const std::uint8_t* p);
    std::array<std::uint32_t, 8> h_;
    std::array<std::uint8_t, 64> buf_{};
    std::size_t used_ = 0;
    std::uint64_t bits_ = 0;
};
std::string sha256_hex(std::string_view data);
std::optional<std::string> sha256_file(const std::filesystem::path& file);

}  // namespace md::update
