#include <doctest/doctest.h>

#include "core/rng.hpp"

using md::Rng;

TEST_CASE("rng: same seed gives the same sequence") {
    Rng a = Rng::seeded(42), b = Rng::seeded(42);
    for (int i = 0; i < 1000; ++i) CHECK(a.next() == b.next());
}

TEST_CASE("rng: different seeds differ") {
    Rng a = Rng::seeded(1), b = Rng::seeded(2);
    int same = 0;
    for (int i = 0; i < 100; ++i) same += a.next() == b.next();
    CHECK(same < 5);
}

TEST_CASE("rng: output is fixed across platforms") {
    // Golden values: if these change, every peer and replay breaks.
    Rng r = Rng::seeded(42);
    CHECK(r.next() == 0xa15c02b7u);
    CHECK(r.next() == 0x7b47f409u);
    CHECK(r.next() == 0xba1d3330u);
}

TEST_CASE("rng: below stays in range") {
    Rng r = Rng::seeded(7);
    for (int i = 0; i < 10000; ++i) CHECK(r.below(13) < 13u);
}
