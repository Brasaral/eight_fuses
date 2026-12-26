#include "net/protocol.hpp"

#include <algorithm>

namespace md::net {

void Writer::u16(std::uint16_t v) {
    u8(static_cast<std::uint8_t>(v));
    u8(static_cast<std::uint8_t>(v >> 8));
}
void Writer::u32(std::uint32_t v) {
    u16(static_cast<std::uint16_t>(v));
    u16(static_cast<std::uint16_t>(v >> 16));
}
void Writer::u64(std::uint64_t v) {
    u32(static_cast<std::uint32_t>(v));
    u32(static_cast<std::uint32_t>(v >> 32));
}
void Writer::bytes(const std::vector<std::uint8_t>& b) {
    u16(static_cast<std::uint16_t>(b.size()));
    buf_.insert(buf_.end(), b.begin(), b.end());
}
void Writer::str(const std::string& s) { bytes(std::vector<std::uint8_t>(s.begin(), s.end())); }

std::uint8_t Reader::u8() {
    if (p_ >= end_) {
        ok_ = false;
        return 0;
    }
    return *p_++;
}
std::uint16_t Reader::u16() {
    const std::uint16_t lo = u8();
    return static_cast<std::uint16_t>(lo | (u8() << 8));
}
std::uint32_t Reader::u32() {
    const std::uint32_t lo = u16();
    return lo | (std::uint32_t{u16()} << 16);
}
std::uint64_t Reader::u64() {
    const std::uint64_t lo = u32();
    return lo | (std::uint64_t{u32()} << 32);
}
std::vector<std::uint8_t> Reader::bytes() {
    const std::size_t n = u16();
    if (static_cast<std::size_t>(end_ - p_) < n) {
        ok_ = false;
        p_ = end_;
        return {};
    }
    std::vector<std::uint8_t> out(p_, p_ + n);
    p_ += n;
    return out;
}
std::string Reader::str() {
    auto b = bytes();
    return {b.begin(), b.end()};
}

void write_settings(Writer& w, const MatchSettings& s) {
    const Rules& r = s.rules;
    for (int v : {r.start_bombs, r.start_range, r.max_bombs, r.max_range, r.base_speed, r.speed_step,
                  r.max_speed_steps, r.fuse_ticks, r.flame_ticks, r.brick_break_ticks, r.die_ticks, r.drop_permille})
        w.i32(v);
    for (int v : r.drop_weights) w.i32(v);
    w.u16(r.enabled_items);
    for (int v : {r.kick_speed, r.invuln_ticks, r.curse_ticks}) w.i32(v);
    w.u8(r.enabled_curses);
    w.i32(r.time_limit_ticks);
    w.u8(r.sudden_death);
    w.i32(r.sudden_death_interval);
    w.u8(r.scatter_on_death);
    w.u8(r.flames_destroy_items);
    for (int v : {r.arena.w, r.arena.h, r.arena.brick_percent, r.arena.spawn_clear_radius, r.arena.players}) w.i32(v);
    w.u8(r.arena.auto_size);
    w.u8(r.arena.auto_large);
    w.u8(r.arena.auto_fit);
    w.u8(static_cast<std::uint8_t>(r.mode));
    w.u8(r.friendly_fire);
    w.i32(r.coop_extra_items);
    w.u8(r.coop_lives_per_player);
    w.u8(r.coop_respawn);
    w.i32(r.coop_respawn_ticks);
    for (std::uint8_t m : r.machine) w.u8(m);
    w.i32(r.speed_percent);
    w.i32(s.team_lives);
    w.u8(s.own_bomb_colors);
    w.i32(s.wins_needed);
    w.i32(s.world);
    w.i32(s.world_count);
    w.u8(s.players);
    w.u64(s.seed);
}

MatchSettings read_settings(Reader& rd) {
    MatchSettings s;
    Rules& r = s.rules;
    for (int* v : {&r.start_bombs, &r.start_range, &r.max_bombs, &r.max_range, &r.base_speed, &r.speed_step,
                   &r.max_speed_steps, &r.fuse_ticks, &r.flame_ticks, &r.brick_break_ticks, &r.die_ticks,
                   &r.drop_permille})
        *v = rd.i32();
    for (int& v : r.drop_weights) v = rd.i32();
    r.enabled_items = rd.u16();
    for (int* v : {&r.kick_speed, &r.invuln_ticks, &r.curse_ticks}) *v = rd.i32();
    r.enabled_curses = rd.u8();
    r.time_limit_ticks = rd.i32();
    r.sudden_death = rd.u8() != 0;
    r.sudden_death_interval = rd.i32();
    r.scatter_on_death = rd.u8() != 0;
    r.flames_destroy_items = rd.u8() != 0;
    for (int* v : {&r.arena.w, &r.arena.h, &r.arena.brick_percent, &r.arena.spawn_clear_radius, &r.arena.players})
        *v = rd.i32();
    r.arena.auto_size = rd.u8() != 0;
    r.arena.auto_large = rd.u8() != 0;
    r.arena.auto_fit = rd.u8() != 0;
    r.arena = sanitize(r.arena);  // never trust sizes from the wire
    r.mode = rd.u8() == static_cast<std::uint8_t>(GameMode::Coop) ? GameMode::Coop : GameMode::Battle;
    r.friendly_fire = rd.u8() != 0;
    r.coop_extra_items = std::clamp(rd.i32(), 0, 8);
    r.coop_lives_per_player = rd.u8() != 0;
    r.coop_respawn = rd.u8() != 0;
    r.coop_respawn_ticks = std::clamp(rd.i32(), 0, 3600 * kTicksPerSecond);
    for (std::uint8_t& m : r.machine) m = rd.u8();
    r.speed_percent = std::clamp(rd.i32(), 25, 200);
    s.team_lives = std::clamp(rd.i32(), 0, 99);
    s.own_bomb_colors = rd.u8() != 0;
    s.wins_needed = rd.i32();
    s.world = rd.i32();
    s.world_count = rd.i32();
    s.players = rd.u8();
    s.seed = rd.u64();
    return s;
}

std::array<std::uint8_t, kMaxPlayers> assign_slots(const std::vector<LobbyPeer>& peers) {
    std::array<std::uint8_t, kMaxPlayers> owner;
    owner.fill(kNoOwner);
    std::vector<LobbyPeer> sorted = peers;
    std::sort(sorted.begin(), sorted.end(), [](const LobbyPeer& a, const LobbyPeer& b) { return a.id < b.id; });
    std::size_t slot = 0;
    for (const auto& p : sorted)
        for (int i = 0; i < p.local_players && slot < owner.size(); ++i) owner[slot++] = p.id;
    return owner;
}

std::vector<std::uint8_t> encode(const InputsMsg& m) {
    Writer w(Msg::Inputs);
    w.u8(m.match_id);
    w.u32(m.frame);
    w.u8(static_cast<std::uint8_t>(m.acks.size()));
    for (auto [peer, next] : m.acks) {
        w.u8(peer);
        w.u32(next);
    }
    w.u8(static_cast<std::uint8_t>(m.streams.size()));
    for (const auto& s : m.streams) {
        w.u8(s.peer);
        w.u32(s.first);
        w.u8(s.slots);
        const std::size_t ticks = s.slots ? s.data.size() / s.slots : 0;
        w.u8(static_cast<std::uint8_t>(ticks));
        for (Input v : s.data) w.u8(v);
    }
    return w.data();
}

std::optional<InputsMsg> decode_inputs(Reader& r) {
    InputsMsg m;
    m.match_id = r.u8();
    m.frame = r.u32();
    const int nacks = r.u8();
    for (int i = 0; i < nacks && r.ok(); ++i) {
        const std::uint8_t peer = r.u8();
        m.acks.emplace_back(peer, r.u32());
    }
    const int nstreams = r.u8();
    for (int i = 0; i < nstreams && r.ok(); ++i) {
        InputStream s;
        s.peer = r.u8();
        s.first = r.u32();
        s.slots = r.u8();
        const int ticks = r.u8();
        if (s.slots > kMaxPlayers) return std::nullopt;
        s.data.resize(static_cast<std::size_t>(ticks) * s.slots);
        for (auto& v : s.data) v = r.u8();
        m.streams.push_back(std::move(s));
    }
    if (!r.ok()) return std::nullopt;
    return m;
}

}  // namespace md::net
