#include <doctest/doctest.h>

#include <cstdlib>

#include "core/arena.hpp"

using namespace md;

static Arena make(ArenaParams p, std::uint64_t seed) {
    Rng r = Rng::seeded(seed);
    return generate_arena(p, r);
}

TEST_CASE("arena: same seed and params give the same arena") {
    ArenaParams p;
    CHECK(make(p, 99) == make(p, 99));
    CHECK_FALSE(make(p, 99) == make(p, 100));
}

TEST_CASE("arena: hard blocks on odd/odd cells only") {
    Arena a = make({}, 5);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x)
            CHECK((a.at(x, y) == Cell::Hard) == (x % 2 == 1 && y % 2 == 1));
}

TEST_CASE("arena: spawns are on free cells and their surroundings are clear") {
    for (auto [w, h] : {std::pair{7, 7}, {19, 13}, {25, 17}, {21, 15}}) {
        ArenaParams p;
        p.w = w;
        p.h = h;
        p.brick_percent = 100;
        Arena a = make(p, 3);
        for (int s = 0; s < kMaxPlayers; ++s) {
            CellPos sp = spawn_point(a.w, a.h, s);
            REQUIRE(a.inside(sp.x, sp.y));
            CHECK(a.at(sp.x, sp.y) == Cell::Floor);
            for (int y = 0; y < a.h; ++y)
                for (int x = 0; x < a.w; ++x)
                    if (std::abs(x - sp.x) + std::abs(y - sp.y) <= p.spawn_clear_radius)
                        CHECK(a.at(x, y) != Cell::Brick);
        }
    }
}

TEST_CASE("arena: spawn points are distinct") {
    for (int s = 0; s < kMaxPlayers; ++s)
        for (int t = s + 1; t < kMaxPlayers; ++t) CHECK_FALSE(spawn_point(19, 13, s) == spawn_point(19, 13, t));
}

TEST_CASE("arena: sizes are clamped to odd values") {
    ArenaParams p;
    p.w = 100;
    p.h = 2;
    p = sanitize(p);
    CHECK(p.w == kMaxArenaW);
    CHECK(p.h == kMinArenaH);
    p.w = 20;
    CHECK(sanitize(p).w == 19);
}

TEST_CASE("arena: automatic size is the smallest offered size with enough room") {
    CHECK(open_cells(13, 11) == 113);
    ArenaParams p = sized_for({}, 1);
    CHECK((p.w == 13 && p.h == 11));
    p = sized_for({}, 114);
    CHECK((p.w == 15 && p.h == 11));
    p = sized_for({}, 100000);  // AUTO: as large as needed
    CHECK((p.w == kMaxArenaW && p.h == kMaxArenaH));
    p = sized_for({}, 100000, false, true);  // AUTO NOSCROLL: never larger than the screen
    CHECK((p.w == 25 && p.h == 17));
    p = sized_for({}, 100000, true, true);
    CHECK((p.w == 25 && p.h == 17));
    p = sized_for({}, 100000, true);  // AUTO LARGE: up to the largest
    CHECK((p.w == kMaxArenaW && p.h == kMaxArenaH));
    p = sized_for({}, open_cells(25, 17), true);  // twice the room
    CHECK(open_cells(p.w, p.h) >= 2 * open_cells(25, 17));
    for (const auto& [w, h] : kArenaSizes) CHECK(sanitize(sized_for({}, open_cells(w, h) / 2, true)).w >= w);
}
