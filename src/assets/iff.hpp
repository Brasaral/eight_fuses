#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <vector>

namespace md {

struct Rgb {
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb&) const = default;
};

// 8-bit indexed image with its 256-colour palette.
struct IndexedImage {
    int w = 0, h = 0;
    std::vector<std::uint8_t> pixels;  // w*h palette indices, row-major
    std::array<Rgb, 256> palette{};

    std::uint8_t at(int x, int y) const { return pixels[static_cast<std::size_t>(y * w + x)]; }
};

struct AssetError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Decodes a Deluxe Paint IFF ILBM (as used by GFX/*.IMG). The FORM/ILBM/BMHD
// tags may be masked with 'X', so chunks are read from offset 12 and the
// first chunk is taken as BMHD. Supports ByteRun1 and uncompressed bodies.
IndexedImage decode_ilbm(std::span<const std::uint8_t> data);

std::vector<std::uint8_t> read_file(const std::filesystem::path& path);

}  // namespace md
