#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace md {

// The game's version (CMake's project version) and a fingerprint of the
// simulation code (src/core), generated at build time. Network players must
// match on both: any change to the core can make games drift apart.
const char* game_version();
std::uint32_t sim_fingerprint();

// "0.1.0 1A2B3C4D", as shown on the title screen and in mismatch messages.
inline std::string version_label(const char* version, std::uint32_t fingerprint) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s %08X", version, static_cast<unsigned>(fingerprint));
    return buf;
}
inline std::string version_label() { return version_label(game_version(), sim_fingerprint()); }

}  // namespace md
