#pragma once
#include <cstdint>

namespace md {

// Deterministic PRNG (PCG32). Lives inside the game state so every peer draws
// the same numbers in the same order. Never use <random> in the core: its
// distributions are implementation-defined and differ between compilers.
struct Rng {
    std::uint64_t state = 0x853c49e6748fea9bULL;
    std::uint64_t inc = 0xda3e39cb94b95bdbULL;

    static Rng seeded(std::uint64_t seed, std::uint64_t stream = 54);

    std::uint32_t next();
    // Uniform in [0, bound). bound must be > 0. Unbiased (rejection sampling).
    std::uint32_t below(std::uint32_t bound);
    // True with probability num/den.
    bool chance(std::uint32_t num, std::uint32_t den);

    bool operator==(const Rng&) const = default;
};

}  // namespace md
