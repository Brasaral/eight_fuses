#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "net/discovery.hpp"
#include "net/protocol.hpp"
#include "net/rollback.hpp"

struct _ENetHost;
struct _ENetPeer;

namespace md::net {

struct Event {
    enum class Kind {
        Connected,     // client: the host accepted us
        Rejected,      // client: the host refused (text says why)
        Disconnected,  // client: connection lost or failed; the session is closed
        LobbyChanged,
        MatchStarted,
        MatchAborted,
        PeerLeft,  // peer: who; their slots stand idle for the rest of the match
        Desync,    // tick: where the hashes first differed
    } kind;
    std::string text;
    std::uint8_t peer = 0;
    std::uint32_t tick = 0;

    Event(Kind k, std::string t = {}, std::uint8_t p = 0, std::uint32_t at = 0)
        : kind(k), text(std::move(t)), peer(p), tick(at) {}
};

// One machine's side of a network game: the host (peer 0), which relays every
// peer's inputs to the others, or a client connected to it. Each machine runs
// the whole match itself through Rollback; only inputs travel.
class Session {
public:
    // The host also answers LAN game searches on discovery_port (0: not at all).
    static std::unique_ptr<Session> host(std::uint16_t port, int local_players, std::string& error,
                                         std::uint16_t discovery_port = kDiscoveryPort);
    static std::unique_ptr<Session> join(const std::string& address, std::uint16_t port, int local_players,
                                         std::string& error);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    bool is_host() const { return is_host_; }
    std::uint8_t self() const { return self_; }
    bool connected() const { return connected_; }  // client: welcomed by the host
    bool closed() const { return closed_; }
    int ping_ms() const;  // client: round trip to the host

    // Receives everything waiting. Call every frame, in or out of a match.
    void service();
    std::vector<Event> take_events();

    // ---- lobby ----
    const std::vector<LobbyPeer>& peers() const { return peers_; }
    const std::vector<std::uint8_t>& lobby_blob() const { return blob_; }
    void set_lobby_blob(const std::vector<std::uint8_t>& blob);  // host: settings to show clients
    void set_local_players(int n);
    std::array<std::uint8_t, kMaxPlayers> lobby_slots() const { return assign_slots(peers_); }

    // ---- match ----
    void start_match(MatchSettings s);  // host; s.players comes from the lobby
    void abort_match();                 // host
    void leave_match() { rb_.reset(); }  // stop simulating locally (connection stays)
    Rollback* match() { return rb_.get(); }
    const Rollback* match() const { return rb_.get(); }
    const std::array<std::uint8_t, kMaxPlayers>& match_slots() const { return owner_; }
    const std::vector<int>& local_slots() const { return local_slots_; }

    // One 60 Hz tick: queues this machine's inputs (indexed like local_slots)
    // and advances unless that would predict too far ahead. Sends inputs either
    // way. Returns false while waiting for other peers.
    // `advance` false only sends (tests use it to stop at a given frame).
    bool tick(const Inputs& local, bool advance = true);

    // Client time sync, asked once per tick: -1 skip this tick, +1 run an extra
    // one, 0 normal. Keeps clients on the host's clock.
    int tick_adjust();

    // State hash at a confirmed tick (every Rollback::kHashEvery), recent ones only.
    std::optional<std::uint64_t> confirmed_hash(std::uint32_t tick) const;

    int input_delay = 2;  // ticks; local inputs take effect this much later

private:
    struct Conn {
        _ENetPeer* peer = nullptr;
        std::uint8_t id = kNoOwner;  // assigned on Hello
        int local_players = 0;
        bool in_match = false;
        std::array<std::uint32_t, kMaxPlayers> acked{};  // per stream peer: what the remote has
    };

    Session() = default;
    void handle_receive(Conn& c, const std::uint8_t* data, std::size_t size);
    void handle_disconnect(_ENetPeer* p);
    void host_receive(Conn& c, Msg type, Reader& r);
    void client_receive(Msg type, Reader& r);
    void on_inputs(Conn& c, const InputsMsg& m);
    void send(_ENetPeer* p, const std::vector<std::uint8_t>& data, bool reliable);
    void broadcast(const std::vector<std::uint8_t>& data);  // host: to every welcomed client
    void broadcast_lobby();
    void begin_match(const MatchSettings& s, const std::array<std::uint8_t, kMaxPlayers>& owner, std::uint8_t id);
    void send_inputs(Conn& c);
    std::uint32_t have(std::uint8_t peer) const;  // contiguous ticks known of a peer's stream
    std::vector<int> slots_of(std::uint8_t peer) const;
    void record_hash(std::uint8_t from, std::uint32_t tick, std::uint64_t hash);
    Conn* conn_of(_ENetPeer* p);

    bool is_host_ = false;
    bool connected_ = false;
    bool closed_ = false;
    std::uint8_t self_ = 0;
    _ENetHost* enet_ = nullptr;
    std::vector<Conn> conns_;  // host: clients; client: just the host
    std::vector<Event> events_;

    std::vector<LobbyPeer> peers_;
    std::vector<std::uint8_t> blob_;
    int local_players_ = 1;

    std::unique_ptr<LanResponder> lan_;  // host: answers LAN game searches
    LanInfo lan_info_;

    std::unique_ptr<Rollback> rb_;
    std::uint8_t match_id_ = 0;
    std::array<std::uint8_t, kMaxPlayers> owner_{};
    std::vector<int> local_slots_;
    std::uint32_t next_local_ = 0;
    std::set<std::uint8_t> match_peers_;  // everyone with a stream in this match
    std::set<std::uint8_t> adopted_;      // host: departed peers whose slots it now fills

    // time sync (client)
    std::uint32_t host_frame_ = 0;
    std::uint32_t host_frame_ms_ = 0;
    double advantage_ = 0;
    int adjust_cooldown_ = 0;

    // desync detection (host)
    std::map<std::uint32_t, std::uint64_t> own_hashes_;
    std::multimap<std::uint32_t, std::pair<std::uint8_t, std::uint64_t>> pending_hashes_;
    bool desynced_ = false;
    std::map<std::uint32_t, std::uint64_t> hash_log_;
};

}  // namespace md::net
