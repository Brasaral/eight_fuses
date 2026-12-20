#include "core/arena.hpp"

#include <algorithm>
#include <cstdlib>

namespace md {

namespace {
int clamp_odd(int v, int lo, int hi) {
    v = std::clamp(v, lo, hi);
    if (v % 2 == 0) --v;
    return v;
}

// Midpoints must land on an even coordinate so they are never inside a hard
// block column/row (x or y odd + the other odd = hard block).
int even_mid(int n) {
    int m = n / 2;
    return (m % 2 == 0) ? m : m - 1;
}
}  // namespace

CellPos spawn_point(int w, int h, int slot) {
    switch (slot) {
        case 0: return {0, 0};
        case 1: return {w - 1, h - 1};
        case 2: return {w - 1, 0};
        case 3: return {0, h - 1};
        case 4: return {even_mid(w), 0};
        case 5: return {even_mid(w), h - 1};
        case 6: return {0, even_mid(h)};
        default: return {w - 1, even_mid(h)};
    }
}

ArenaParams sanitize(ArenaParams p) {
    p.w = clamp_odd(p.w, kMinArenaW, kMaxArenaW);
    p.h = clamp_odd(p.h, kMinArenaH, kMaxArenaH);
    p.brick_percent = std::clamp(p.brick_percent, 0, 100);
    p.spawn_clear_radius = std::clamp(p.spawn_clear_radius, 0, 4);
    p.players = std::clamp(p.players, 1, kMaxPlayers);
    return p;
}

ArenaParams sized_for(ArenaParams p, int room) {
    for (const auto& [w, h] : kArenaSizes) {
        p.w = w;
        p.h = h;
        if (open_cells(w, h) >= room) break;
    }
    return p;
}

Arena generate_arena(const ArenaParams& in, Rng& rng) {
    const ArenaParams p = sanitize(in);
    Arena a;
    a.w = p.w;
    a.h = p.h;

    // Iterate in a fixed order so the RNG is consumed identically everywhere.
    for (int y = 0; y < a.h; ++y) {
        for (int x = 0; x < a.w; ++x) {
            if (x % 2 == 1 && y % 2 == 1) {
                a.set(x, y, Cell::Hard);
                continue;
            }
            bool near_spawn = false;
            for (int s = 0; s < p.players; ++s) {
                CellPos sp = spawn_point(a.w, a.h, s);
                if (std::abs(sp.x - x) + std::abs(sp.y - y) <= p.spawn_clear_radius) {
                    near_spawn = true;
                    break;
                }
            }
            // Draw even when near a spawn, so changing the player count does
            // not reshuffle the bricks everywhere else.
            bool brick = rng.chance(static_cast<std::uint32_t>(p.brick_percent), 100);
            a.set(x, y, (brick && !near_spawn) ? Cell::Brick : Cell::Floor);
        }
    }
    return a;
}

}  // namespace md
