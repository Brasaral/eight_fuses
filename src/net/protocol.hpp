#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/match.hpp"

// Wire format: little-endian, every message starts with its Msg byte.
// Channel 0 is reliable (lobby, start, hashes); channel 1 is unreliable and
// carries only Inputs, which repeat everything not yet acknowledged.
namespace md::net {

inline constexpr std::uint16_t kDefaultPort = 7531;
inline constexpr std::uint32_t kProtocolVersion = 9;  // 4: extra-life power-up in the rules; 5: game speed, bomb colours, automatic arena size; 6: co-op lives rule; 7: scrolling arenas (machines in the rules); 8: flame pass and revive; 9: respawning
inline constexpr std::uint8_t kNoOwner = 0xff;

enum class Msg : std::uint8_t {
    Hello = 1,  // client -> host: version, local players
    Welcome,    // host -> client: your peer id
    Reject,     // host -> client: reason, then disconnect
    Lobby,      // host -> all: settings blob and who is here
    SetLocal,   // client -> host: my local player count
    Start,      // host -> all: match settings and slot owners
    Inputs,     // both ways, unreliable
    Hash,       // client -> host: state hash at a confirmed tick
    Desync,     // host -> all: hashes differ at a tick
    PeerLeft,   // host -> all: a peer disconnected (host plays their slots as idle)
    Abort,      // host -> all: match cancelled, back to the lobby

    // LAN discovery (plain UDP on kDiscoveryPort, not ENet)
    LanQuery = 0x40,  // browser -> broadcast: magic
    LanReply,         // host -> browser: magic, version, id, port, players, in match, name
};

class Writer {
public:
    explicit Writer(Msg m) { u8(static_cast<std::uint8_t>(m)); }
    void u8(std::uint8_t v) { buf_.push_back(v); }
    void u16(std::uint16_t v);
    void u32(std::uint32_t v);
    void u64(std::uint64_t v);
    void i32(std::int32_t v) { u32(static_cast<std::uint32_t>(v)); }
    void bytes(const std::vector<std::uint8_t>& b);  // u16 length + data
    void str(const std::string& s);
    const std::vector<std::uint8_t>& data() const { return buf_; }

private:
    std::vector<std::uint8_t> buf_;
};

// Reads past the end yield zeros and clear ok().
class Reader {
public:
    Reader(const std::uint8_t* p, std::size_t n) : p_(p), end_(p + n) {}
    std::uint8_t u8();
    std::uint16_t u16();
    std::uint32_t u32();
    std::uint64_t u64();
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    std::vector<std::uint8_t> bytes();
    std::string str();
    bool ok() const { return ok_; }
    bool at_end() const { return p_ == end_; }

private:
    const std::uint8_t* p_;
    const std::uint8_t* end_;
    bool ok_ = true;
};

void write_settings(Writer& w, const MatchSettings& s);
MatchSettings read_settings(Reader& r);

struct LobbyPeer {
    std::uint8_t id = 0;
    std::uint8_t local_players = 0;
    bool operator==(const LobbyPeer&) const = default;
};

// Slots in peer order: the host's players first, then each client's. Peers
// past eight players get none.
std::array<std::uint8_t, kMaxPlayers> assign_slots(const std::vector<LobbyPeer>& peers);

struct InputStream {
    std::uint8_t peer = 0;
    std::uint32_t first = 0;  // tick of the first entry
    std::uint8_t slots = 0;   // inputs per tick (the peer's slots in order)
    std::vector<Input> data;  // ticks * slots
    bool operator==(const InputStream&) const = default;
};

struct InputsMsg {
    std::uint8_t match_id = 0;
    std::uint32_t frame = 0;  // sender's current frame, for time sync
    // Per peer stream: the sender has every tick before `next` (acknowledgement).
    std::vector<std::pair<std::uint8_t, std::uint32_t>> acks;
    std::vector<InputStream> streams;
    bool operator==(const InputsMsg&) const = default;
};

std::vector<std::uint8_t> encode(const InputsMsg& m);
std::optional<InputsMsg> decode_inputs(Reader& r);  // after the Msg byte

}  // namespace md::net
