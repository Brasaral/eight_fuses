#include "assets/iff.hpp"

#include <fstream>
#include <string>

namespace md {

namespace {

std::uint32_t be32(std::span<const std::uint8_t> d, std::size_t o) {
    return (std::uint32_t{d[o]} << 24) | (std::uint32_t{d[o + 1]} << 16) |
           (std::uint32_t{d[o + 2]} << 8) | std::uint32_t{d[o + 3]};
}
std::uint16_t be16(std::span<const std::uint8_t> d, std::size_t o) {
    return static_cast<std::uint16_t>((d[o] << 8) | d[o + 1]);
}

std::vector<std::uint8_t> unpack_byterun1(std::span<const std::uint8_t> src, std::size_t expected) {
    std::vector<std::uint8_t> out;
    out.reserve(expected);
    std::size_t i = 0;
    while (out.size() < expected && i < src.size()) {
        std::uint8_t c = src[i++];
        if (c < 128) {
            std::size_t n = std::size_t{c} + 1;
            if (i + n > src.size()) throw AssetError("ILBM: truncated literal run");
            out.insert(out.end(), src.begin() + static_cast<std::ptrdiff_t>(i),
                       src.begin() + static_cast<std::ptrdiff_t>(i + n));
            i += n;
        } else if (c > 128) {
            if (i >= src.size()) throw AssetError("ILBM: truncated repeat run");
            out.insert(out.end(), std::size_t{257} - c, src[i++]);
        }
    }
    if (out.size() < expected) throw AssetError("ILBM: body too short");
    out.resize(expected);
    return out;
}

}  // namespace

IndexedImage decode_ilbm(std::span<const std::uint8_t> d) {
    if (d.size() < 20) throw AssetError("ILBM: file too small");

    int w = 0, h = 0, planes = 0, compression = 0;
    bool have_header = false;
    std::span<const std::uint8_t> cmap, body;

    std::size_t pos = 12;
    bool first = true;
    while (pos + 8 <= d.size()) {
        std::string name(reinterpret_cast<const char*>(d.data() + pos), 4);
        std::uint32_t size = be32(d, pos + 4);
        if (pos + 8 + size > d.size()) throw AssetError("ILBM: chunk exceeds file");
        auto payload = d.subspan(pos + 8, size);
        if (first) name = "BMHD";  // tag may be masked
        first = false;

        if (name == "BMHD") {
            if (size < 20) throw AssetError("ILBM: short BMHD");
            w = be16(payload, 0);
            h = be16(payload, 2);
            planes = payload[8];
            compression = payload[10];
            have_header = true;
        } else if (name == "CMAP") {
            cmap = payload;
        } else if (name == "BODY") {
            body = payload;
        }
        pos += 8 + size + (size & 1u);
    }
    if (!have_header || body.empty()) throw AssetError("ILBM: missing BMHD or BODY");
    if (w <= 0 || h <= 0 || planes < 1 || planes > 8) throw AssetError("ILBM: unsupported format");

    const std::size_t row_bytes = static_cast<std::size_t>((w + 15) / 16 * 2);
    const std::size_t total = row_bytes * static_cast<std::size_t>(planes * h);
    std::vector<std::uint8_t> raw;
    if (compression == 1) {
        raw = unpack_byterun1(body, total);
    } else if (compression == 0) {
        if (body.size() < total) throw AssetError("ILBM: body too short");
        raw.assign(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(total));
    } else {
        throw AssetError("ILBM: unknown compression");
    }

    IndexedImage img;
    img.w = w;
    img.h = h;
    img.pixels.assign(static_cast<std::size_t>(w * h), 0);
    for (int y = 0; y < h; ++y) {
        const std::size_t base = static_cast<std::size_t>(y) * row_bytes * static_cast<std::size_t>(planes);
        std::uint8_t* row = img.pixels.data() + static_cast<std::size_t>(y * w);
        for (int p = 0; p < planes; ++p) {
            const std::uint8_t* plane = raw.data() + base + static_cast<std::size_t>(p) * row_bytes;
            const auto bit = static_cast<std::uint8_t>(1u << p);
            for (int x = 0; x < w; ++x) {
                if (plane[x >> 3] & (0x80u >> (x & 7))) row[x] |= bit;
            }
        }
    }
    for (std::size_t i = 0; i < 256 && i * 3 + 2 < cmap.size(); ++i) {
        img.palette[i] = {cmap[i * 3], cmap[i * 3 + 1], cmap[i * 3 + 2]};
    }
    return img;
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw AssetError("cannot open " + path.string());
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

}  // namespace md
