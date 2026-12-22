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

std::array<CellPos, kMaxPlayers> start_cells(int w, int h, std::uint8_t players,
                                             const std::array<std::uint8_t, kMaxPlayers>& group) {
    std::array<CellPos, kMaxPlayers> out{};
    if (!scrolls_x(w) && !scrolls_y(h)) {
        for (int i = 0; i < kMaxPlayers; ++i) out[static_cast<std::size_t>(i)] = spawn_point(w, h, i);
        return out;
    }
    // a box the size of the leash (odd sides, even origin: its corners are floor)
    const int bw = std::min(w, kLeashCellsW % 2 ? kLeashCellsW : kLeashCellsW - 1);
    const int bh = std::min(h, kLeashCellsH % 2 ? kLeashCellsH : kLeashCellsH - 1);
    std::array<int, 256> group_index{};
    group_index.fill(-1);
    int groups = 0;
    std::array<int, kMaxPlayers> members{};  // per group index
    for (int i = 0; i < kMaxPlayers; ++i) {
        const auto b = static_cast<std::uint8_t>(1u << i);
        const int g = group[static_cast<std::size_t>(i)];
        if (group_index[static_cast<std::size_t>(g)] < 0) group_index[static_cast<std::size_t>(g)] = groups++;
        const int gi = group_index[static_cast<std::size_t>(g)];
        const CellPos home = spawn_point(w, h, gi % kMaxPlayers);
        auto origin = [](int at, int size, int box) {
            if (at == 0) return 0;
            if (at == size - 1) return size - box;
            int o = (size - box) / 2;
            return o % 2 ? o - 1 : o;
        };
        const int x0 = origin(home.x, w, bw), y0 = origin(home.y, h, bh);
        const int k = (players & b) ? members[static_cast<std::size_t>(gi % kMaxPlayers)]++ : i;
        const CellPos in_box = spawn_point(bw, bh, k % kMaxPlayers);
        out[static_cast<std::size_t>(i)] = {x0 + in_box.x, y0 + in_box.y};
    }
    return out;
}

ArenaParams sanitize(ArenaParams p) {
    p.w = clamp_odd(p.w, kMinArenaW, kMaxArenaW);
    p.h = clamp_odd(p.h, kMinArenaH, kMaxArenaH);
    p.brick_percent = std::clamp(p.brick_percent, 0, 100);
    p.spawn_clear_radius = std::clamp(p.spawn_clear_radius, 0, 4);
    p.players = std::clamp(p.players, 1, kMaxPlayers);
    return p;
}

ArenaParams sized_for(ArenaParams p, int room, bool large, bool fit) {
    if (large) room = room * kLargeRoomPercent / 100;
    for (const auto& [w, h] : kArenaSizes) {
        if (fit && (scrolls_x(w) || scrolls_y(h))) break;
        p.w = w;
        p.h = h;
        if (open_cells(w, h) >= room) break;
    }
    return p;
}

Arena generate_arena(const ArenaParams& in, Rng& rng, const std::array<CellPos, kMaxPlayers>* starts,
                     std::uint8_t players) {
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
            for (int s = 0; s < (starts ? kMaxPlayers : p.players); ++s) {
                if (starts && !(players & (1u << s))) continue;
                const CellPos sp = starts ? (*starts)[static_cast<std::size_t>(s)] : spawn_point(a.w, a.h, s);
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
