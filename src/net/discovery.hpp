#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Finding games on the local network. A browsing machine broadcasts a small
// UDP query to kDiscoveryPort every second; every hosting machine listens on
// that port and answers with its game port, name and how full it is. This is
// separate from the ENet game traffic, so hosts on any game port are found.
namespace md::net {

inline constexpr std::uint16_t kDiscoveryPort = 7532;

// What a host tells browsers about itself.
struct LanInfo {
    std::string name;  // the host machine's name
    std::uint16_t game_port = 0;
    std::uint8_t players = 0;  // players already in the lobby
    bool in_match = false;
};

// One game found by LanBrowser.
struct LanGame {
    std::string address;  // host IP, as typed in the address box
    std::uint32_t id = 0;  // random per hosting session: one machine answering twice is one game
    LanInfo info;
    bool compatible = true;  // same protocol and game version as ours
    std::string version;     // its version_label(), when the protocol matches
    std::uint32_t last_seen_ms = 0;
};

// Host side: answers queries. Lives inside a hosting Session.
class LanResponder {
public:
    // Null if the port cannot be opened; the game itself still works then.
    static std::unique_ptr<LanResponder> open(std::uint16_t port = kDiscoveryPort);
    ~LanResponder();
    LanResponder(const LanResponder&) = delete;
    LanResponder& operator=(const LanResponder&) = delete;

    void poll(const LanInfo& info);  // answers everything waiting; never blocks

private:
    LanResponder() = default;
    std::uintptr_t socket_ = 0;
    std::uint32_t id_ = 0;
};

// Browser side: the "find LAN games" screen.
class LanBrowser {
public:
    static std::unique_ptr<LanBrowser> open(std::uint16_t port = kDiscoveryPort);
    ~LanBrowser();
    LanBrowser(const LanBrowser&) = delete;
    LanBrowser& operator=(const LanBrowser&) = delete;

    // Call every frame with a millisecond clock: sends a query every second,
    // collects answers and forgets games not heard from for a few seconds.
    void poll(std::uint32_t now_ms);
    const std::vector<LanGame>& games() const { return games_; }

private:
    LanBrowser() = default;
    void query();
    std::uintptr_t socket_ = 0;
    std::uint16_t port_ = kDiscoveryPort;
    std::uint32_t next_query_ms_ = 0;
    bool queried_ = false;
    std::vector<LanGame> games_;
};

// This computer's name, upper case, for LanInfo::name.
std::string machine_name();

}  // namespace md::net
