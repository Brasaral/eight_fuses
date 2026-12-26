// Writes the game's icon as a Windows .ico file:
//   cmake --build build/cmake --target make_icon && build/cmake/make_icon res/eightfuses.ico
#include <cstdio>
#include <fstream>
#include <string>

#include "render/fuse_art.hpp"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: make_icon FILE.ico\n");
        return 1;
    }
    constexpr int sizes[] = {16, 24, 32, 48, 256};
    std::string head, body;
    const auto put = [](std::string& s, unsigned v, int bytes) {
        for (int i = 0; i < bytes; ++i) s.push_back(static_cast<char>(v >> (8 * i) & 0xff));
    };
    put(head, 0, 2), put(head, 1, 2), put(head, std::size(sizes), 2);
    for (const int n : sizes) {
        md::Picture p = md::fuse_icon(n);
        std::string dib;  // a header, 32-bit rows from the bottom, then an unused 1-bit mask
        put(dib, 40, 4), put(dib, n, 4), put(dib, 2 * n, 4), put(dib, 1, 2), put(dib, 32, 2);
        for (int i = 0; i < 6; ++i) put(dib, 0, 4);
        for (int y = n - 1; y >= 0; --y)
            for (int x = 0; x < n; ++x) {
                const md::Rgba c = p.at(x, y);
                for (const std::uint8_t v : {c.b, c.g, c.r, c.a}) dib.push_back(static_cast<char>(v));
            }
        dib.append(static_cast<std::size_t>((n + 31) / 32 * 4 * n), '\0');
        put(head, n % 256, 1), put(head, n % 256, 1), put(head, 0, 2), put(head, 1, 2), put(head, 32, 2);
        put(head, static_cast<unsigned>(dib.size()), 4);
        put(head, static_cast<unsigned>(6 + 16 * std::size(sizes) + body.size()), 4);
        body += dib;
    }
    std::ofstream out(argv[1], std::ios::binary);
    out << head << body;
    return out.good() ? 0 : 1;
}
