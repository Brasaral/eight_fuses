#include "render/fuse_art.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace md {
namespace {

using Path = std::vector<Vec>;
using Ramp = std::array<Rgba, 4>;  // dark to light

constexpr Rgba kOutline{24, 14, 18, 255};
constexpr Ramp kRope{{{118, 72, 38, 255}, {176, 118, 62, 255}, {222, 172, 100, 255}, {250, 220, 156, 255}}};
constexpr Ramp kChar{{{16, 12, 16, 255}, {28, 20, 24, 255}, {42, 32, 34, 255}, {60, 46, 46, 255}}};
constexpr Ramp kEmber{{{150, 34, 10, 255}, {226, 76, 16, 255}, {255, 146, 36, 255}, {255, 222, 120, 255}}};

// Seconds: the glow behind a spark, the black, and the return to rope.
constexpr double kGlow = 0.45, kBlack = 0.90, kReturn = 1.20;
constexpr double kSpeed = 22;      // pixels per second along the cord
constexpr double kHopSpeed = 55;  // unseen, from one stroke to the next

double distance(Vec a, Vec b) { return std::hypot(a.x - b.x, a.y - b.y); }

Rgba mix(Rgba a, Rgba b, double k) {
    k = std::clamp(k, 0.0, 1.0);
    const auto m = [k](int p, int q) { return static_cast<std::uint8_t>(std::lround(p + (q - p) * k)); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

// Paints c over the picture with the given opacity.
void paint(Picture& p, int x, int y, Rgba c, double alpha = 1) {
    if (x < 0 || y < 0 || x >= p.w || y >= p.h || alpha <= 0) return;
    Rgba& d = p.at(x, y);
    const double under = d.a / 255.0 * (1 - alpha), all = alpha + under;
    const auto m = [&](int s, int t) { return static_cast<std::uint8_t>(std::lround((s * alpha + t * under) / all)); };
    d = {m(c.r, d.r), m(c.g, d.g), m(c.b, d.b), static_cast<std::uint8_t>(std::lround(all * 255))};
}
void paint(Picture& p, Vec at, Rgba c, double alpha = 1) {
    paint(p, static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y)), c, alpha);
}

// Repeatable random numbers in [0, 1).
struct Noise {
    std::uint32_t s;
    explicit Noise(std::uint32_t seed) : s(seed * 2654435761u + 1013904223u) { next(); }
    double next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return (s >> 8) / 16777216.0;
    }
    double range(double a, double b) { return a + (b - a) * next(); }
};

Path rounded(const Path& p, double radius) {
    Path out{p.front()};
    for (std::size_t i = 1; i + 1 < p.size(); ++i) {
        const Vec a = p[i - 1], b = p[i], c = p[i + 1];
        const double ab = distance(a, b), bc = distance(b, c), k = std::min({radius, ab / 2, bc / 2});
        const Vec u{b.x + (a.x - b.x) / ab * k, b.y + (a.y - b.y) / ab * k};
        const Vec v{b.x + (c.x - b.x) / bc * k, b.y + (c.y - b.y) / bc * k};
        for (int j = 0; j <= 8; ++j) {
            const double t = j / 8.0, s = 1 - t;
            out.push_back({s * s * u.x + 2 * t * s * b.x + t * t * v.x, s * s * u.y + 2 * t * s * b.y + t * t * v.y});
        }
    }
    out.push_back(p.back());
    return out;
}

// A smooth curve through all the points (Catmull-Rom).
Path smooth(Path p) {
    const std::size_t n = p.size();
    p.insert(p.begin(), {2 * p[0].x - p[1].x, 2 * p[0].y - p[1].y});
    p.push_back({2 * p[n].x - p[n - 1].x, 2 * p[n].y - p[n - 1].y});
    Path out;
    for (std::size_t i = 1; i + 2 < p.size(); ++i)
        for (int j = 0; j < 16; ++j) {
            const double t = j / 16.0;
            const auto f = [&](double a, double b, double c, double d) {
                return 0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t +
                              (3 * b - 3 * c + d - a) * t * t * t);
            };
            out.push_back({f(p[i - 1].x, p[i].x, p[i + 1].x, p[i + 2].x), f(p[i - 1].y, p[i].y, p[i + 1].y, p[i + 2].y)});
        }
    out.push_back(p[p.size() - 2]);
    return out;
}

Path resampled(const Path& p, double step) {
    Path out{p.front()};
    double left = step;
    for (std::size_t i = 1; i < p.size(); ++i) {
        const double d = distance(p[i - 1], p[i]);
        double at = left;
        for (; at <= d; at += step)
            out.push_back({p[i - 1].x + (p[i].x - p[i - 1].x) * at / d, p[i - 1].y + (p[i].y - p[i - 1].y) * at / d});
        left = at - d;
    }
    return out;
}

// Lays a twisted cord along the path: calls put(x, y, tone, along) for each of
// its pixels, tone -1 being the outline. Laid piece by piece, so where a cord
// crosses itself the later part lies on top.
template <class Put>
void lay_cord(const Path& path, double r, int w, int h, Put put) {
    const double step = r / 10;
    const Path p = resampled(path, step);
    const int n = static_cast<int>(p.size());
    constexpr int kPiece = 12;
    const auto piece = [&](int from, bool outline) {
        const int to = std::min(n, from + kPiece + 1);
        double x0 = p[from].x, x1 = x0, y0 = p[from].y, y1 = y0;
        for (int i = from; i < to; ++i) {
            x0 = std::min(x0, p[i].x), x1 = std::max(x1, p[i].x);
            y0 = std::min(y0, p[i].y), y1 = std::max(y1, p[i].y);
        }
        const double edge = r * 1.32;
        for (int y = std::max(0, static_cast<int>(y0 - edge)); y <= std::min(h - 1, static_cast<int>(y1 + edge) + 1); ++y)
            for (int x = std::max(0, static_cast<int>(x0 - edge)); x <= std::min(w - 1, static_cast<int>(x1 + edge) + 1); ++x) {
                int k = from;
                double d = 1e9;
                for (int i = from; i < to; ++i)
                    if (const double e = distance(p[i], {double(x), double(y)}); e < d) d = e, k = i;
                if (outline) {
                    if (d <= edge) put(x, y, -1, k * step);
                    continue;
                }
                if (d > r) continue;
                const Vec a = p[std::max(k - 1, 0)], b = p[std::min(k + 1, n - 1)];
                const double len = std::max(distance(a, b), 1e-9);
                const double dx = x - p[k].x, dy = y - p[k].y;
                const double side = (dy * (b.x - a.x) - dx * (b.y - a.y)) / len;
                const double light = -(dx * 0.5 + dy * 0.86) / r;  // from the upper left
                double twist = (k * step + side * 1.1) / (r * 1.25);
                twist -= std::floor(twist);
                const int tone = 1 + (light > 0.3) - (light < -0.5) + (twist > 0.45 && twist < 0.8) - (twist < 0.2);
                put(x, y, std::clamp(tone, 0, 3), k * step);
            }
    };
    for (int from = 0; from < n; from += kPiece) {
        piece(from, true);
        for (int f = std::max(0, from - 2 * kPiece); f <= from; f += kPiece) piece(f, false);  // over the new outline
    }
}

// The burning point itself; flying embers are up to the caller.
void draw_spark(Picture& p, Vec at, double size, std::uint32_t seed, int dot = 1) {
    Noise noise(seed);
    const double glow = size * 2;
    for (int y = static_cast<int>(at.y - glow); y <= static_cast<int>(at.y + glow) + 1; ++y)
        for (int x = static_cast<int>(at.x - glow); x <= static_cast<int>(at.x + glow) + 1; ++x)
            if (const double d = distance(at, {double(x), double(y)}); d < glow)
                paint(p, x, y, {255, 150, 40, 255}, 0.45 * std::pow(1 - d / glow, 1.5));
    for (int i = 0; i < 9; ++i) {
        const double angle = noise.range(0, 6.2832), length = size * noise.range(0.55, 1.2);
        for (double k = 0; k < length; k += 0.5)
            for (int j = 0; j < dot * dot; ++j)
                paint(p, {at.x + std::cos(angle) * k + j % dot, at.y + std::sin(angle) * k + j / dot},
                      k < length * 0.45   ? Rgba{255, 250, 210, 255}
                      : k < length * 0.75 ? Rgba{255, 210, 70, 255}
                                          : Rgba{255, 120, 30, 255});
    }
    const double core = size * (dot > 1 ? 0.17 : 0.28);
    for (int y = static_cast<int>(at.y - core); y <= static_cast<int>(at.y + core) + 1; ++y)
        for (int x = static_cast<int>(at.x - core); x <= static_cast<int>(at.x + core) + 1; ++x)
            if (distance(at, {double(x), double(y)}) <= core) paint(p, x, y, {255, 255, 240, 255});
}

// Letters as strokes on a unit square, in the order a spark takes them.
struct Letter {
    char c;
    int width;
    std::vector<Path> strokes;
};
const std::vector<Letter>& alphabet() {
    static const std::vector<Letter> letters{
        {'E', 26, {{{1, 0}, {0, 0}, {0, 1}, {1, 1}}, {{.85, .5}, {0, .5}}}},
        {'I', 0, {{{0, 0}, {0, 1}}}},
        {'G', 29, {{{1, .2}, {1, 0}, {0, 0}, {0, 1}, {1, 1}, {1, .55}, {.55, .55}}}},
        {'H', 27, {{{0, 0}, {0, 1}}, {{0, .5}, {1, .5}}, {{1, 0}, {1, 1}}}},
        {'T', 30, {{{0, 0}, {1, 0}}, {{.5, 0}, {.5, 1}}}},
        {'F', 25, {{{1, 0}, {0, 0}, {0, 1}}, {{0, .5}, {.8, .5}}}},
        {'U', 27, {{{0, 0}, {0, 1}, {1, 1}, {1, 0}}}},
        {'S', 27, {{{1, .14}, {1, 0}, {0, 0}, {0, .5}, {1, .5}, {1, 1}, {0, 1}, {0, .86}}}},
    };
    return letters;
}

}  // namespace

FuseLogo::FuseLogo() : picture_(kWidth, kHeight) {
    constexpr int kTop = 26, kTall = 44, kGap = 15, kSpace = 24;
    constexpr double kThick = 4.15;  // a little over 4, or straight edges come out dotted
    const std::string_view name = "EIGHT FUSES";
    const auto letter = [](char c) -> const Letter& {
        return *std::find_if(alphabet().begin(), alphabet().end(), [c](const Letter& l) { return l.c == c; });
    };
    int wide = -kGap;
    for (const char c : name) wide += c == ' ' ? kSpace : letter(c).width + kGap;

    std::vector<int> index(static_cast<std::size_t>(kWidth) * kHeight, -1);
    double clock = 0;
    int x = (kWidth - wide) / 2;
    for (const char c : name) {
        if (c == ' ') {
            x += kSpace;
            continue;
        }
        const Letter& l = letter(c);
        for (const Path& unit : l.strokes) {
            Path corners;  // on whole pixels, for clean edges
            for (const Vec& u : unit) corners.push_back({std::round(x + u.x * l.width), std::round(kTop + u.y * kTall)});
            const Path path = resampled(rounded(corners, 9), 0.5);
            if (!way_.empty()) clock += distance(way_.back().pos, path.front()) / kHopSpeed;
            const double start = clock;
            for (std::size_t i = 0; i < path.size(); ++i) way_.push_back({path[i], start + static_cast<double>(i) * 0.5 / kSpeed});
            clock = way_.back().time;
            lay_cord(path, kThick, kWidth, kHeight, [&](int px, int py, int tone, double along) {
                int& at = index[static_cast<std::size_t>(py) * kWidth + px];
                if (at < 0) {
                    at = static_cast<int>(letters_.size());
                    letters_.push_back({px, py, 0, 0});
                }
                letters_[at].tone = static_cast<std::int8_t>(tone);
                letters_[at].time = start + along / kSpeed;
            });
        }
        x += l.width + kGap;
    }
    period_ = clock / kSparks;
}

std::optional<Vec> FuseLogo::position(double time) const {
    const auto next = std::lower_bound(way_.begin(), way_.end(), time, [](const Point& p, double t) { return p.time < t; });
    if (next == way_.begin()) return way_.front().pos;
    if (next == way_.end()) return way_.back().pos;
    const Point &a = *(next - 1), &b = *next;
    if (distance(a.pos, b.pos) > 1) return std::nullopt;  // points of one stroke are half a pixel apart
    const double k = (time - a.time) / std::max(b.time - a.time, 1e-9);
    return Vec{a.pos.x + (b.pos.x - a.pos.x) * k, a.pos.y + (b.pos.y - a.pos.y) * k};
}

const Picture& FuseLogo::draw(double seconds) {
    std::fill(picture_.px.begin(), picture_.px.end(), Rgba{});
    for (const LetterPixel& l : letters_) {
        if (l.tone < 0) {
            picture_.at(l.x, l.y) = kOutline;
            continue;
        }
        // The sparks follow each other every period_: how long ago was the last one here?
        double ago = std::fmod(seconds - l.time, period_);
        if (ago < 0) ago += period_;
        const Rgba rope = kRope[l.tone], black = kChar[l.tone];
        picture_.at(l.x, l.y) = ago < kGlow ? mix(kEmber[l.tone], black, std::pow(ago / kGlow, 2))
                                            : mix(black, rope, (ago - kGlow - kBlack) / kReturn);
    }

    const double whole = period_ * kSparks;
    const auto flicker = static_cast<std::uint32_t>(seconds * 12);
    for (int s = 0; s < kSparks; ++s) {
        const double t = std::fmod(seconds + s * period_, whole);
        // Embers thrown off on the way, falling where the spark has been.
        constexpr double kEvery = 0.06, kLife = 0.6;
        const double first = std::floor(t / kEvery);
        for (int i = 0; i < static_cast<int>(kLife / kEvery); ++i) {
            const double thrown = (first - i) * kEvery, age = t - thrown;
            if (thrown < 0) break;
            Noise noise(static_cast<std::uint32_t>(first - i) * 8 + static_cast<std::uint32_t>(s));
            const double angle = noise.range(-3.0, -0.14), speed = noise.range(18, 48), life = kLife * noise.range(0.4, 1);
            if (age > life) continue;
            const std::optional<Vec> from = position(thrown);
            if (!from) continue;
            paint(picture_, {from->x + std::cos(angle) * speed * age, from->y + std::sin(angle) * speed * age + 60 * age * age},
                  age < life * 0.35 ? Rgba{255, 236, 140, 255} : age < life * 0.7 ? Rgba{255, 170, 50, 255} : Rgba{240, 90, 24, 255});
        }
        // lit at the first letter, burnt out after the last
        const double strength = std::clamp(std::min(t, whole - t) / 0.2, 0.15, 1.0);
        if (const std::optional<Vec> at = position(t))
            draw_spark(picture_, *at, 7 * strength, flicker * 8 + static_cast<std::uint32_t>(s));
    }
    return picture_;
}

Picture fuse_icon(int size) {
    constexpr int kFine = 4;  // drawn larger, then averaged down
    const int n = size * kFine;
    const bool tiny = size < 24;  // no room for the bomb: only a bold 8 and its spark
    const double k = n / (tiny ? 106.0 : 112.0), cx = n * 0.56, cy = n * 0.47;
    Picture big(n, n);
    const double corner = n * 0.18;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const double dx = std::max({corner - x, x - (n - 1 - corner), 0.0}), dy = std::max({corner - y, y - (n - 1 - corner), 0.0});
            if (std::hypot(dx, dy) <= corner) big.at(x, y) = mix({62, 82, 152, 255}, {32, 42, 88, 255}, double(y) / n);
        }
    if (!tiny) {
        const Vec c{cx, cy + 25 * k};
        const double r = 14.5 * k;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const double d = distance(c, {double(x), double(y)}) / r;
                if (d > 1.08) continue;
                const double shine = distance({c.x - r * 0.4, c.y - r * 0.42}, {double(x), double(y)}) / r;
                big.at(x, y) = d > 1         ? Rgba{12, 10, 18, 255}
                               : shine < 0.2 ? Rgba{150, 160, 190, 255}
                               : shine < 0.42 ? Rgba{84, 90, 116, 255}
                               : shine < 0.9 ? Rgba{52, 54, 74, 255}
                                             : Rgba{32, 32, 48, 255};
            }
    }
    Path eight{{0, 10},   {1, 2},   {12, -7},  {18, -20}, {12, -36}, {0, -41},  {-12, -36}, {-18, -20}, {-11, -6},
               {4, 3},    {18, 11}, {24, 26},  {17, 41},  {0, 48},   {-17, 41}, {-24, 26},  {-19, 10},  {-30, 0}};
    if (tiny) eight = {{4, 1}, {15, -8}, {19, -21}, {13, -36}, {0, -41}, {-13, -36}, {-19, -21}, {-14, -8}, {2, 1},
                       {18, 11}, {24, 26}, {17, 41}, {0, 47}, {-17, 41}, {-24, 26}, {-19, 11}, {-28, 0}};
    for (Vec& v : eight) v = {cx + v.x * k, cy + v.y * k};
    lay_cord(smooth(eight), (tiny ? 7.0 : 5.2) * k, n, n, [&](int x, int y, int tone, double) {
        big.at(x, y) = tone < 0 ? kOutline : tiny ? kRope[std::clamp(tone, 1, 2)] : kRope[tone];
    });
    const Vec tip = eight.back();
    draw_spark(big, tip, 14 * k, 4, std::max(1, static_cast<int>(1.2 * k)));
    if (!tiny) {
        Noise noise(11);
        for (int i = 0; i < 12; ++i) {
            const double angle = noise.range(-3.0, -0.6), far = 13 * k * noise.range(1.2, 2.2);
            const Rgba c = noise.next() < 0.5 ? Rgba{255, 220, 90, 255} : Rgba{255, 140, 36, 255};
            const int dot = std::max(1, static_cast<int>(1.3 * k));
            for (int y = 0; y < dot; ++y)
                for (int x = 0; x < dot; ++x) paint(big, {tip.x + std::cos(angle) * far + x, tip.y + std::sin(angle) * far + y}, c);
        }
    }

    Picture out(size, size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            int r = 0, g = 0, b = 0, a = 0;
            for (int j = 0; j < kFine; ++j)
                for (int i = 0; i < kFine; ++i) {
                    const Rgba c = big.at(x * kFine + i, y * kFine + j);
                    r += c.r * c.a, g += c.g * c.a, b += c.b * c.a, a += c.a;
                }
            if (a) out.at(x, y) = {static_cast<std::uint8_t>(r / a), static_cast<std::uint8_t>(g / a),
                                   static_cast<std::uint8_t>(b / a), static_cast<std::uint8_t>(a / (kFine * kFine))};
        }
    return out;
}

}  // namespace md
