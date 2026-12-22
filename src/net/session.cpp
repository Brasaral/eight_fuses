#include "net/session.hpp"

#include <algorithm>
#include <cstdio>

#include <enet/enet.h>

#include "net/enet_init.hpp"
#include "net/version.hpp"

namespace md::net {

namespace {

constexpr int kChannelReliable = 0;
constexpr int kChannelInputs = 1;
constexpr std::uint32_t kMaxTicksPerStream = 64;  // per packet; more is never outstanding
constexpr double kMsPerTick = 1000.0 / kTicksPerSecond;

std::vector<std::uint8_t> simple(Msg m, std::uint8_t v) {
    Writer w(m);
    w.u8(v);
    return w.data();
}

}  // namespace

namespace {
int g_enet_users = 0;
}  // namespace

bool enet_acquire() {
    if (g_enet_users == 0 && enet_initialize() != 0) return false;
    ++g_enet_users;
    return true;
}

void enet_release() {
    if (--g_enet_users == 0) enet_deinitialize();
}

// ---------------------------------------------------------------- lifetime

std::unique_ptr<Session> Session::host(std::uint16_t port, int local_players, std::string& error,
                                       std::uint16_t discovery_port) {
    if (!enet_acquire()) {
        error = "NETWORK INIT FAILED";
        return nullptr;
    }
    std::unique_ptr<Session> s(new Session());
    s->is_host_ = true;
    s->connected_ = true;
    ENetAddress addr{};
    addr.host = ENET_HOST_ANY;
    addr.port = port;
    s->enet_ = enet_host_create(&addr, kMaxPlayers + 2, 2, 0, 0);  // spare connections get a polite reject
    if (!s->enet_) {
        error = "PORT " + std::to_string(port) + " IS IN USE";
        return nullptr;  // destructor releases ENet
    }
    s->local_players_ = std::clamp(local_players, 0, kMaxPlayers);
    s->peers_.push_back({0, static_cast<std::uint8_t>(s->local_players_)});
    if (discovery_port) {
        s->lan_ = LanResponder::open(discovery_port);
        if (!s->lan_) std::fprintf(stderr, "eightfuses: LAN discovery port %u unavailable\n", discovery_port);
        s->lan_info_.name = machine_name();
        s->lan_info_.game_port = port;
    }
    return s;
}

std::unique_ptr<Session> Session::join(const std::string& address, std::uint16_t port, int local_players,
                                       std::string& error) {
    if (!enet_acquire()) {
        error = "NETWORK INIT FAILED";
        return nullptr;
    }
    std::unique_ptr<Session> s(new Session());
    s->local_players_ = std::clamp(local_players, 0, kMaxPlayers);
    s->enet_ = enet_host_create(nullptr, 1, 2, 0, 0);
    if (!s->enet_) {
        error = "NETWORK INIT FAILED";
        return nullptr;
    }
    ENetAddress addr{};
    if (enet_address_set_host(&addr, address.c_str()) != 0) {
        error = "UNKNOWN HOST " + address;
        return nullptr;
    }
    addr.port = port;
    ENetPeer* p = enet_host_connect(s->enet_, &addr, 2, kProtocolVersion);
    if (!p) {
        error = "CONNECT FAILED";
        return nullptr;
    }
    enet_peer_timeout(p, 32, 3000, 8000);
    s->conns_.push_back({p});
    s->conns_.back().id = 0;  // the host
    return s;
}

Session::~Session() {
    if (enet_) {
        for (auto& c : conns_) enet_peer_disconnect_now(c.peer, 0);
        enet_host_flush(enet_);
        enet_host_destroy(enet_);
    }
    enet_release();
}

int Session::ping_ms() const {
    return !is_host_ && !conns_.empty() ? static_cast<int>(conns_[0].peer->roundTripTime) : 0;
}

std::vector<Event> Session::take_events() { return std::exchange(events_, {}); }

// ---------------------------------------------------------------- transport

void Session::send(ENetPeer* p, const std::vector<std::uint8_t>& data, bool reliable) {
    ENetPacket* pk = enet_packet_create(data.data(), data.size(), reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
    enet_peer_send(p, reliable ? kChannelReliable : kChannelInputs, pk);
}

void Session::broadcast(const std::vector<std::uint8_t>& data) {
    for (auto& c : conns_)
        if (c.id != kNoOwner) send(c.peer, data, true);
}

Session::Conn* Session::conn_of(ENetPeer* p) {
    for (auto& c : conns_)
        if (c.peer == p) return &c;
    return nullptr;
}

void Session::service() {
    if (!enet_ || closed_) return;
    ENetEvent ev;
    while (!closed_ && enet_host_service(enet_, &ev, 0) > 0) {
        switch (ev.type) {
            case ENET_EVENT_TYPE_CONNECT:
                if (is_host_) {
                    enet_peer_timeout(ev.peer, 32, 3000, 8000);
                    conns_.push_back({ev.peer});
                } else {
                    Writer w(Msg::Hello);
                    w.u32(kProtocolVersion);
                    w.u8(static_cast<std::uint8_t>(local_players_));
                    w.u32(sim_fingerprint());
                    w.str(game_version());
                    send(ev.peer, w.data(), true);
                }
                break;
            case ENET_EVENT_TYPE_RECEIVE:
                if (Conn* c = conn_of(ev.peer)) handle_receive(*c, ev.packet->data, ev.packet->dataLength);
                enet_packet_destroy(ev.packet);
                break;
            case ENET_EVENT_TYPE_DISCONNECT: handle_disconnect(ev.peer); break;
            default: break;
        }
    }
    enet_host_flush(enet_);
    if (lan_) {
        int players = 0;
        for (const auto& p : peers_) players += p.local_players;
        lan_info_.players = static_cast<std::uint8_t>(std::min(players, 255));
        lan_info_.in_match = rb_ != nullptr;
        lan_->poll(lan_info_);
    }
}

void Session::handle_disconnect(ENetPeer* p) {
    if (!is_host_) {
        events_.push_back({Event::Kind::Disconnected, connected_ ? "CONNECTION TO HOST LOST" : "NO ANSWER FROM HOST"});
        closed_ = true;
        connected_ = false;
        rb_.reset();
        conns_.clear();
        return;
    }
    auto it = std::find_if(conns_.begin(), conns_.end(), [&](const Conn& c) { return c.peer == p; });
    if (it == conns_.end()) return;
    const std::uint8_t id = it->id;
    const bool in_match = it->in_match;
    conns_.erase(it);
    if (id == kNoOwner) return;  // never got past Hello
    std::erase_if(peers_, [&](const LobbyPeer& lp) { return lp.id == id; });
    if (rb_ && in_match) {
        adopted_.insert(id);
        broadcast(simple(Msg::PeerLeft, id));
    }
    events_.push_back({Event::Kind::PeerLeft, {}, id});
    broadcast_lobby();
}

void Session::handle_receive(Conn& c, const std::uint8_t* data, std::size_t size) {
    Reader r(data, size);
    const auto type = static_cast<Msg>(r.u8());
    if (!r.ok()) return;
    if (type == Msg::Inputs) {
        if (auto m = decode_inputs(r)) on_inputs(c, *m);
        return;
    }
    if (is_host_) {
        host_receive(c, type, r);
    } else {
        client_receive(type, r);
    }
}

// ---------------------------------------------------------------- lobby

void Session::broadcast_lobby() {
    if (!is_host_) return;
    Writer w(Msg::Lobby);
    w.bytes(blob_);
    w.u8(static_cast<std::uint8_t>(peers_.size()));
    for (const auto& p : peers_) {
        w.u8(p.id);
        w.u8(p.local_players);
    }
    broadcast(w.data());
    events_.push_back({Event::Kind::LobbyChanged});
}

void Session::set_lobby_blob(const std::vector<std::uint8_t>& blob) {
    if (!is_host_ || blob == blob_) return;
    blob_ = blob;
    broadcast_lobby();
}

void Session::set_local_players(int n) {
    n = std::clamp(n, 0, kMaxPlayers);
    if (n == local_players_) return;
    local_players_ = n;
    if (is_host_) {
        for (auto& p : peers_)
            if (p.id == 0) p.local_players = static_cast<std::uint8_t>(n);
        broadcast_lobby();
    } else if (connected_) {
        send(conns_[0].peer, simple(Msg::SetLocal, static_cast<std::uint8_t>(n)), true);
    }
}

void Session::host_receive(Conn& c, Msg type, Reader& r) {
    switch (type) {
        case Msg::Hello: {
            if (c.id != kNoOwner) return;
            const std::uint32_t version = r.u32();
            const int local = std::clamp<int>(r.u8(), 0, kMaxPlayers);
            std::string reason;
            if (version != kProtocolVersion) {
                reason = "VERSION MISMATCH";
            } else {
                const std::uint32_t fingerprint = r.u32();
                const std::string theirs = r.str();
                if (!r.ok() || fingerprint != sim_fingerprint() || theirs != game_version())
                    reason = "HOST HAS VERSION " + version_label();
            }
            std::uint8_t id = 1;
            while (id < kMaxPlayers && std::any_of(peers_.begin(), peers_.end(), [&](auto& p) { return p.id == id; })) ++id;
            if (reason.empty() && id >= kMaxPlayers) reason = "GAME IS FULL";
            if (!reason.empty()) {
                Writer w(Msg::Reject);
                w.str(reason);
                send(c.peer, w.data(), true);
                enet_peer_disconnect_later(c.peer, 0);
                return;
            }
            c.id = id;
            c.local_players = local;
            peers_.push_back({id, static_cast<std::uint8_t>(local)});
            send(c.peer, simple(Msg::Welcome, id), true);
            broadcast_lobby();
            break;
        }
        case Msg::SetLocal:
            if (c.id == kNoOwner) return;
            c.local_players = std::clamp<int>(r.u8(), 0, kMaxPlayers);
            for (auto& p : peers_)
                if (p.id == c.id) p.local_players = static_cast<std::uint8_t>(c.local_players);
            broadcast_lobby();
            break;
        case Msg::Hash: {
            const std::uint8_t mid = r.u8();
            const std::uint32_t tick = r.u32();
            const std::uint64_t hash = r.u64();
            if (r.ok() && rb_ && mid == match_id_ && c.in_match) record_hash(c.id, tick, hash);
            break;
        }
        default: break;
    }
}

void Session::client_receive(Msg type, Reader& r) {
    switch (type) {
        case Msg::Welcome:
            self_ = r.u8();
            connected_ = true;
            events_.push_back({Event::Kind::Connected});
            break;
        case Msg::Reject:
            events_.push_back({Event::Kind::Rejected, r.str()});
            break;
        case Msg::Lobby: {
            auto blob = r.bytes();
            const int n = r.u8();
            std::vector<LobbyPeer> peers;
            for (int i = 0; i < n; ++i) {
                LobbyPeer p;
                p.id = r.u8();
                p.local_players = r.u8();
                peers.push_back(p);
            }
            if (!r.ok()) return;
            blob_ = std::move(blob);
            peers_ = std::move(peers);
            events_.push_back({Event::Kind::LobbyChanged});
            break;
        }
        case Msg::Start: {
            const std::uint8_t id = r.u8();
            const MatchSettings s = read_settings(r);
            std::array<std::uint8_t, kMaxPlayers> owner{};
            for (auto& o : owner) o = r.u8();
            if (!r.ok()) return;
            begin_match(s, owner, id);
            events_.push_back({Event::Kind::MatchStarted});
            break;
        }
        case Msg::Abort:
            if (r.u8() == match_id_ && rb_) {
                rb_.reset();
                events_.push_back({Event::Kind::MatchAborted});
            }
            break;
        case Msg::PeerLeft: events_.push_back({Event::Kind::PeerLeft, {}, r.u8()}); break;
        case Msg::Desync: {
            const std::uint8_t mid = r.u8();
            const std::uint32_t tick = r.u32();
            if (mid == match_id_) events_.push_back({Event::Kind::Desync, {}, 0, tick});
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------- match

void Session::start_match(MatchSettings s) {
    if (!is_host_) return;
    const auto owner = lobby_slots();
    s.players = 0;
    for (std::size_t i = 0; i < owner.size(); ++i)
        if (owner[i] != kNoOwner) s.players |= static_cast<std::uint8_t>(1u << i);
    s.rules.machine = owner;  // who shares a screen (scrolling arenas)
    const std::uint8_t id = static_cast<std::uint8_t>(match_id_ + 1);
    Writer w(Msg::Start);
    w.u8(id);
    write_settings(w, s);
    for (auto o : owner) w.u8(o);
    broadcast(w.data());
    begin_match(s, owner, id);
    for (auto& c : conns_) c.in_match = c.id != kNoOwner;
    enet_host_flush(enet_);
}

void Session::abort_match() {
    if (!is_host_ || !rb_) return;
    broadcast(simple(Msg::Abort, match_id_));
    rb_.reset();
    for (auto& c : conns_) c.in_match = false;
    enet_host_flush(enet_);
}

void Session::begin_match(const MatchSettings& s, const std::array<std::uint8_t, kMaxPlayers>& owner,
                          std::uint8_t id) {
    rb_ = std::make_unique<Rollback>(s);
    match_id_ = id;
    owner_ = owner;
    local_slots_ = slots_of(self_);
    match_peers_.clear();
    for (auto& p : peers_) match_peers_.insert(p.id);
    for (auto o : owner)
        if (o != kNoOwner) match_peers_.insert(o);
    adopted_.clear();
    for (auto& c : conns_) c.acked.fill(0);
    host_frame_ = 0;
    host_frame_ms_ = enet_time_get();
    advantage_ = 0;
    own_hashes_.clear();
    pending_hashes_.clear();
    desynced_ = false;
    hash_log_.clear();
    // The first `input_delay` ticks have no local input yet: stand still.
    next_local_ = 0;
    for (; next_local_ < static_cast<std::uint32_t>(input_delay); ++next_local_)
        for (int slot : local_slots_) rb_->add_input(slot, next_local_, 0);
}

std::vector<int> Session::slots_of(std::uint8_t peer) const {
    std::vector<int> out;
    for (int i = 0; i < kMaxPlayers; ++i)
        if (owner_[static_cast<std::size_t>(i)] == peer) out.push_back(i);
    return out;
}

std::uint32_t Session::have(std::uint8_t peer) const {
    std::uint32_t h = UINT32_MAX;
    for (int slot : slots_of(peer)) h = std::min(h, rb_->known_until(slot));
    return h == UINT32_MAX ? 0 : h;
}

bool Session::tick(const Inputs& local, bool advance) {
    if (!rb_) return false;
    if (is_host_) {
        // Departed peers stand still from wherever their inputs ran out.
        const std::uint32_t until = rb_->frame() + static_cast<std::uint32_t>(input_delay) + 1;
        for (std::uint8_t p : adopted_)
            for (int slot : slots_of(p))
                for (std::uint32_t t = rb_->known_until(slot); t < until; ++t) rb_->add_input(slot, t, 0);
    }
    bool advanced = false;
    if (advance && rb_->can_advance()) {
        for (std::size_t i = 0; i < local_slots_.size(); ++i) rb_->add_input(local_slots_[i], next_local_, local[i]);
        ++next_local_;
        rb_->advance();
        advanced = true;
    }
    for (auto [t, h] : rb_->take_confirmed_hashes()) {
        hash_log_[t] = h;
        if (hash_log_.size() > 128) hash_log_.erase(hash_log_.begin());
        if (is_host_) {
            record_hash(0, t, h);
        } else if (!conns_.empty()) {
            Writer w(Msg::Hash);
            w.u8(match_id_);
            w.u32(t);
            w.u64(h);
            send(conns_[0].peer, w.data(), true);
        }
    }
    for (auto& c : conns_)
        if (is_host_ ? c.in_match : connected_) send_inputs(c);
    enet_host_flush(enet_);
    if (adjust_cooldown_ > 0) --adjust_cooldown_;
    return advanced;
}

void Session::send_inputs(Conn& c) {
    InputsMsg m;
    m.match_id = match_id_;
    m.frame = rb_->frame();
    std::vector<std::uint8_t> streams;  // whose streams this remote needs from us
    if (is_host_) {
        m.acks.emplace_back(c.id, have(c.id));
        for (std::uint8_t p : match_peers_)
            if (p != c.id) streams.push_back(p);
    } else {
        for (std::uint8_t p : match_peers_)
            if (p != self_) m.acks.emplace_back(p, have(p));
        streams.push_back(self_);
    }
    for (std::uint8_t p : streams) {
        const auto slots = slots_of(p);
        if (slots.empty()) continue;
        const std::uint32_t from = c.acked[p];
        const std::uint32_t to = std::min(have(p), from + kMaxTicksPerStream);
        if (to <= from) continue;
        InputStream s;
        s.peer = p;
        s.first = from;
        s.slots = static_cast<std::uint8_t>(slots.size());
        for (std::uint32_t t = from; t < to; ++t)
            for (int slot : slots) s.data.push_back(rb_->input(slot, t).value_or(0));
        m.streams.push_back(std::move(s));
    }
    send(c.peer, encode(m), false);
}

void Session::on_inputs(Conn& c, const InputsMsg& m) {
    if (!rb_ || m.match_id != match_id_) return;
    if (is_host_ && !c.in_match) return;
    for (auto [peer, next] : m.acks)
        if (peer < kMaxPlayers) c.acked[peer] = std::max(c.acked[peer], next);
    for (const auto& s : m.streams) {
        if (is_host_ ? s.peer != c.id : s.peer == self_) continue;  // clients speak only for themselves
        const auto slots = slots_of(s.peer);
        if (slots.size() != s.slots || slots.empty()) continue;
        for (std::size_t k = 0; k < s.data.size(); ++k)
            rb_->add_input(slots[k % slots.size()], s.first + static_cast<std::uint32_t>(k / slots.size()), s.data[k]);
    }
    if (!is_host_ && m.frame >= host_frame_) {
        host_frame_ = m.frame;
        host_frame_ms_ = enet_time_get();
    }
}

std::optional<std::uint64_t> Session::confirmed_hash(std::uint32_t tick) const {
    auto it = hash_log_.find(tick);
    if (it == hash_log_.end()) return std::nullopt;
    return it->second;
}

int Session::tick_adjust() {
    if (is_host_ || !rb_ || !connected_ || host_frame_ == 0) return 0;
    const double since = static_cast<double>(enet_time_get() - host_frame_ms_);
    const double host_now = host_frame_ + (since + ping_ms() / 2.0) / kMsPerTick;
    advantage_ = advantage_ * 0.95 + (static_cast<double>(rb_->frame()) - host_now) * 0.05;
    if (adjust_cooldown_ > 0) return 0;
    if (advantage_ > 1.0) {
        adjust_cooldown_ = 6;
        return -1;
    }
    if (advantage_ < -1.0) {
        adjust_cooldown_ = 6;
        return 1;
    }
    return 0;
}

void Session::record_hash(std::uint8_t from, std::uint32_t tick, std::uint64_t hash) {
    auto mismatch = [&](std::uint32_t t) {
        if (desynced_) return;
        desynced_ = true;
        Writer w(Msg::Desync);
        w.u8(match_id_);
        w.u32(t);
        broadcast(w.data());
        events_.push_back({Event::Kind::Desync, {}, 0, t});
        std::fprintf(stderr, "eightfuses: desync at tick %u\n", t);
    };
    if (from == 0) {
        own_hashes_[tick] = hash;
        auto [b, e] = pending_hashes_.equal_range(tick);
        for (auto it = b; it != e; ++it)
            if (it->second.second != hash) mismatch(tick);
        pending_hashes_.erase(b, e);
        while (own_hashes_.size() > 256) own_hashes_.erase(own_hashes_.begin());
    } else if (auto it = own_hashes_.find(tick); it != own_hashes_.end()) {
        if (it->second != hash) mismatch(tick);
    } else if (own_hashes_.empty() || tick > own_hashes_.rbegin()->first) {
        pending_hashes_.emplace(tick, std::make_pair(from, hash));
    }
}

}  // namespace md::net
