#include "core/rng.hpp"

namespace md {

Rng Rng::seeded(std::uint64_t seed, std::uint64_t stream) {
    Rng r;
    r.state = 0;
    r.inc = (stream << 1u) | 1u;
    r.next();
    r.state += seed;
    r.next();
    return r;
}

std::uint32_t Rng::next() {
    std::uint64_t old = state;
    state = old * 6364136223846793005ULL + inc;
    auto xorshifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
    auto rot = static_cast<std::uint32_t>(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

std::uint32_t Rng::below(std::uint32_t bound) {
    std::uint32_t threshold = (0u - bound) % bound;
    for (;;) {
        std::uint32_t r = next();
        if (r >= threshold) return r % bound;
    }
}

bool Rng::chance(std::uint32_t num, std::uint32_t den) {
    return below(den) < num;
}

}  // namespace md
