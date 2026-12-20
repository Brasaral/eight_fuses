#include "net/discovery.hpp"

#include <algorithm>
#include <cctype>
#include <random>

#include <enet/enet.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "net/enet_init.hpp"
#include "net/version.hpp"
#include "net/protocol.hpp"

namespace md::net {

namespace {

constexpr std::uint32_t kMagic = 0x53554645;  // "EFUS"
constexpr std::uint32_t kQueryEveryMs = 1000;
constexpr std::uint32_t kForgetAfterMs = 3500;
constexpr std::size_t kMaxName = 20;

ENetSocket sock(std::uintptr_t s) { return static_cast<ENetSocket>(s); }

// A UDP socket bound to `port` (0: any), non-blocking. False if it fails.
bool open_socket(std::uint16_t port, bool listen, std::uintptr_t& out) {
    if (!enet_acquire()) return false;
    const ENetSocket s = enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);
    if (s == ENET_SOCKET_NULL) {
        enet_release();
        return false;
    }
    enet_socket_set_option(s, ENET_SOCKOPT_NONBLOCK, 1);
    enet_socket_set_option(s, ENET_SOCKOPT_BROADCAST, 1);
    // Several hosts on one machine can all listen; broadcasts reach each.
    if (listen) enet_socket_set_option(s, ENET_SOCKOPT_REUSEADDR, 1);
    ENetAddress a{};
    a.host = ENET_HOST_ANY;
    a.port = port;
    if (enet_socket_bind(s, &a) != 0) {
        enet_socket_destroy(s);
        enet_release();
        return false;
    }
    out = static_cast<std::uintptr_t>(s);
    return true;
}

void close_socket(std::uintptr_t s) {
    enet_socket_destroy(sock(s));
    enet_release();
}

void send_to(std::uintptr_t s, const ENetAddress& to, const std::vector<std::uint8_t>& data) {
    ENetBuffer b;
    b.data = const_cast<std::uint8_t*>(data.data());
    b.dataLength = data.size();
    enet_socket_send(sock(s), &to, &b, 1);
}

// Next datagram, or 0 bytes when nothing is waiting.
int receive(std::uintptr_t s, ENetAddress& from, std::uint8_t* buf, std::size_t size) {
    ENetBuffer b;
    b.data = buf;
    b.dataLength = size;
    return enet_socket_receive(sock(s), &from, &b, 1);
}

std::string clean_name(std::string s) {
    std::string out;
    for (char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-' || c == '_' || c == ' ' || c == '.')
            out.push_back(static_cast<char>(std::toupper(u)));
        if (out.size() >= kMaxName) break;
    }
    return out.empty() ? "EIGHT FUSES" : out;
}

bool is_loopback(const std::string& ip) { return ip.rfind("127.", 0) == 0; }

}  // namespace

std::string machine_name() {
    char buf[256] = {};
    if (!enet_acquire()) return clean_name({});
    const int rc = ::gethostname(buf, sizeof buf - 1);
    enet_release();
    return clean_name(rc == 0 ? std::string(buf) : std::string());
}

// ---------------------------------------------------------------- responder

std::unique_ptr<LanResponder> LanResponder::open(std::uint16_t port) {
    std::unique_ptr<LanResponder> r(new LanResponder());
    if (!open_socket(port, true, r->socket_)) {
        r->socket_ = 0;
        return nullptr;
    }
    r->id_ = std::random_device{}() | 1u;
    return r;
}

LanResponder::~LanResponder() { close_socket(socket_); }

void LanResponder::poll(const LanInfo& info) {
    std::uint8_t buf[64];
    ENetAddress from{};
    for (int n; (n = receive(socket_, from, buf, sizeof buf)) > 0;) {
        Reader r(buf, static_cast<std::size_t>(n));
        if (static_cast<Msg>(r.u8()) != Msg::LanQuery || r.u32() != kMagic || !r.ok()) continue;
        // The reply starts with magic, version, id and port in every version, so
        // browsers can at least tell an incompatible game apart.
        Writer w(Msg::LanReply);
        w.u32(kMagic);
        w.u32(kProtocolVersion);
        w.u32(id_);
        w.u16(info.game_port);
        w.u8(info.players);
        w.u8(info.in_match ? 1 : 0);
        w.str(clean_name(info.name));
        w.u32(sim_fingerprint());
        w.str(game_version());
        send_to(socket_, from, w.data());
    }
}

// ---------------------------------------------------------------- browser

std::unique_ptr<LanBrowser> LanBrowser::open(std::uint16_t port) {
    std::unique_ptr<LanBrowser> b(new LanBrowser());
    if (!open_socket(0, false, b->socket_)) {
        b->socket_ = 0;
        return nullptr;
    }
    b->port_ = port;
    return b;
}

LanBrowser::~LanBrowser() { close_socket(socket_); }

void LanBrowser::query() {
    Writer w(Msg::LanQuery);
    w.u32(kMagic);
    ENetAddress to{};
    to.port = port_;
    to.host = ENET_HOST_BROADCAST;
    send_to(socket_, to, w.data());
    // Broadcasts do not always loop back, so ask this machine directly too.
    enet_address_set_host_ip(&to, "127.0.0.1");
    send_to(socket_, to, w.data());
}

void LanBrowser::poll(std::uint32_t now_ms) {
    if (!queried_ || static_cast<std::int32_t>(now_ms - next_query_ms_) >= 0) {
        query();
        queried_ = true;
        next_query_ms_ = now_ms + kQueryEveryMs;
    }
    std::uint8_t buf[256];
    ENetAddress from{};
    for (int n; (n = receive(socket_, from, buf, sizeof buf)) > 0;) {
        Reader r(buf, static_cast<std::size_t>(n));
        if (static_cast<Msg>(r.u8()) != Msg::LanReply || r.u32() != kMagic) continue;
        LanGame g;
        const std::uint32_t version = r.u32();
        g.id = r.u32();
        g.info.game_port = r.u16();
        if (!r.ok()) continue;
        g.compatible = version == kProtocolVersion;
        if (g.compatible) {
            g.info.players = r.u8();
            g.info.in_match = r.u8() != 0;
            g.info.name = clean_name(r.str());
            const std::uint32_t fingerprint = r.u32();
            g.version = version_label(r.str().c_str(), fingerprint);
            if (!r.ok()) continue;
            g.compatible = fingerprint == sim_fingerprint() && g.version == version_label();
        }
        char ip[64] = {};
        enet_address_get_host_ip(&from, ip, sizeof ip);
        g.address = ip;
        g.last_seen_ms = now_ms;

        auto it = std::find_if(games_.begin(), games_.end(), [&](const LanGame& e) { return e.id == g.id; });
        if (it == games_.end()) {
            games_.push_back(g);
        } else {
            // A game on this machine answers on loopback and the LAN: show the LAN address.
            if (is_loopback(g.address) && !is_loopback(it->address)) g.address = it->address;
            *it = g;
        }
    }
    std::erase_if(games_, [&](const LanGame& g) { return now_ms - g.last_seen_ms > kForgetAfterMs; });
    std::sort(games_.begin(), games_.end(), [](const LanGame& a, const LanGame& b) {
        return std::tie(a.info.name, a.address, a.info.game_port) < std::tie(b.info.name, b.address, b.info.game_port);
    });
}

}  // namespace md::net
