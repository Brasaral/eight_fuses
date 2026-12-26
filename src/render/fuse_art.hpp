#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

// The game's own artwork, drawn in code: EIGHT FUSES written in fuse cord with
// eight sparks running along the letters, and the icon. Plain pixels, no SDL.
namespace md {

struct Rgba {
    std::uint8_t r = 0, g = 0, b = 0, a = 0;
};

struct Picture {
    int w = 0, h = 0;
    std::vector<Rgba> px;  // rows from the top, straight alpha
    Picture() = default;
    Picture(int width, int height) : w(width), h(height), px(static_cast<std::size_t>(width) * height) {}
    Rgba& at(int x, int y) { return px[static_cast<std::size_t>(y) * w + x]; }
};

struct Vec {
    double x = 0, y = 0;
};

class FuseLogo {
public:
    static constexpr int kWidth = 480, kHeight = 92;  // the letters with room for the sparks
    static constexpr int kSparks = 8;

    FuseLogo();
    // The logo `seconds` after it was lit (any time >= 0; it repeats).
    const Picture& draw(double seconds);

private:
    struct Point {  // a point of the sparks' way over all letters
        Vec pos;
        double time;
    };
    struct LetterPixel {
        int x, y;
        std::int8_t tone;  // 0-3 dark to light, -1 the outline
        double time;       // when a spark lit at 0 passes
    };
    std::optional<Vec> position(double time) const;  // nothing while between two strokes

    std::vector<Point> way_;
    std::vector<LetterPixel> letters_;
    double period_ = 1;  // seconds from one spark to the next
    Picture picture_;
};

// The icon: an 8 of fuse cord around a bomb. Square, any size.
Picture fuse_icon(int size);

}  // namespace md
