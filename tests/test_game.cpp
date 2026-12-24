#include <doctest/doctest.h>

#include <filesystem>
#include <vector>

#include "assets/rules_loader.hpp"
#include "core/game.hpp"

using namespace md;

namespace {

Rules open_rules() {
    Rules r;
    r.arena.w = 11;
    r.arena.h = 9;
    r.arena.brick_percent = 0;
    r.drop_permille = 0;
    return r;
}

Inputs none() { return Inputs{}; }

Inputs only(int slot, Input in) {
    Inputs i{};
    i[static_cast<std::size_t>(slot)] = in;
    return i;
}

void run(GameState& s, const Rules& r, int ticks, const Inputs& in = Inputs{}) {
    for (int i = 0; i < ticks; ++i) step(s, r, in);
}

int bomb_count(const GameState& s) {
    int n = 0;
    for (const Bomb& b : s.bombs) n += b.active;
    return n;
}

bool bomb_on(const GameState& s, int cx, int cy) {
    for (const Bomb& b : s.bombs)
        if (b.active && cell_of(b.x) == cx && cell_of(b.y) == cy) return true;
    return false;
}

Player& P(GameState& s, int i) { return s.players[static_cast<std::size_t>(i)]; }

void put_player(GameState& s, int i, int cx, int cy) {
    P(s, i).x = cell_center(cx);
    P(s, i).y = cell_center(cy);
}

}  // namespace

TEST_CASE("game: players start on their spawn points") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0xff);
    for (int i = 0; i < kMaxPlayers; ++i) {
        CellPos sp = spawn_point(s.arena.w, s.arena.h, i);
        CHECK(cell_of(P(s, i).x) == sp.x);
        CHECK(cell_of(P(s, i).y) == sp.y);
        CHECK(P(s, i).state == PlayerState::Alive);
    }
}

TEST_CASE("game: walking moves by speed and stops at hard blocks") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b1);
    const int x0 = P(s, 0).x;
    step(s, r, only(0, in::Right));
    CHECK(P(s, 0).x == x0 + r.base_speed);
    CHECK(P(s, 0).facing == Dir::Right);
    // moving down from (1,0) is blocked by the hard block at (1,1): walk back to (0,0) first
    put_player(s, 0, 1, 0);
    const int y0 = P(s, 0).y;
    step(s, r, only(0, in::Down));
    CHECK(P(s, 0).y == y0);
}

TEST_CASE("game: NORMAL game speed walks at the original's pace") {
    Rules r = open_rules();
    r.speed_percent = 75;
    CHECK(r.scaled(r.base_speed) == 12);
    GameState s = new_round(r, 1, 0b1);
    const int x0 = P(s, 0).x;
    step(s, r, only(0, in::Right));
    CHECK(P(s, 0).x == x0 + 12);
    // 13 cells in about 4.6 s, as in the original (FAST: about 3.5 s)
    const int ticks = 13 * kCellSub / r.scaled(r.base_speed);
    CHECK(ticks >= 4 * kTicksPerSecond + 30);
    CHECK(ticks <= 4 * kTicksPerSecond + 40);
}

TEST_CASE("game: corner assist slides onto the lane") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b1);
    put_player(s, 0, 0, 0);
    P(s, 0).x += 3 * kSubPerPx;  // 3 px right of the column centre, still in cell 0
    step(s, r, only(0, in::Down));
    CHECK(P(s, 0).x == cell_center(0) + 3 * kSubPerPx - r.base_speed);
    run(s, r, 10, only(0, in::Down));
    CHECK(P(s, 0).x == cell_center(0));
    CHECK(P(s, 0).y > cell_center(0));
}

TEST_CASE("game: holding two directions walks a staircase, never back and forth") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b1);
    put_player(s, 0, 0, 0);
    int px = P(s, 0).x, py = P(s, 0).y;
    for (int t = 0; t < 200; ++t) {
        step(s, r, only(0, in::Right | in::Down));
        REQUIRE(P(s, 0).x >= px);  // no step backwards on either axis
        REQUIRE(P(s, 0).y >= py);
        px = P(s, 0).x;
        py = P(s, 0).y;
    }
    CHECK(cell_of(P(s, 0).x) >= 3);
    CHECK(cell_of(P(s, 0).y) >= 3);
}

TEST_CASE("game: pushing into a wall near a corner goes round it") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b1);
    put_player(s, 0, 0, 1);         // column 0, row 1: a hard block at (1,1) to the right
    P(s, 0).y -= 6 * kSubPerPx;     // 6 px up, 10 px from row 0's centre
    run(s, r, 40, only(0, in::Right));
    CHECK(P(s, 0).y == cell_center(0));
    CHECK(P(s, 0).x > cell_center(1));
}

TEST_CASE("game: a press drops one bomb; held, the next after a whole tile walked") {
    Rules r = open_rules();
    r.start_bombs = 5;
    GameState s = new_round(r, 1, 0b1);
    const Input hold = in::Right | in::Bomb;
    const int tile = kCellSub / r.base_speed;  // ticks to walk one tile
    run(s, r, tile, only(0, hold));  // a press held across a cell boundary
    CHECK(bomb_count(s) == 1);
    step(s, r, only(0, hold));  // a whole tile walked since the first bomb: the next one, on the next cell
    CHECK(bomb_count(s) == 2);
    CHECK(bomb_on(s, 1, 0));
    run(s, r, tile, only(0, hold));  // and one per tile after that
    CHECK(bomb_count(s) == 3);
    CHECK(bomb_on(s, 2, 0));
    // standing still with the button held drops nothing more
    run(s, r, 60, only(0, in::Bomb));
    CHECK(bomb_count(s) == 3);
    step(s, r, none());  // released...
    step(s, r, only(0, in::Bomb));  // ...and pressed again: the player now stands on a bomb, so nothing
    CHECK(bomb_count(s) == 3);
}

TEST_CASE("game: bomb explodes after the fuse and kills a player in range") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b11);
    put_player(s, 0, 0, 0);
    put_player(s, 1, 2, 0);  // range 2 to the right
    step(s, r, only(0, in::Bomb));
    CHECK(bomb_count(s) == 1);
    run(s, r, r.fuse_ticks - 2);
    CHECK(bomb_count(s) == 1);
    CHECK(P(s, 1).state == PlayerState::Alive);
    run(s, r, 1);
    CHECK(bomb_count(s) == 0);
    CHECK(s.cell(0, 0).flame > 0);
    CHECK(s.cell(2, 0).flame > 0);
    CHECK(s.cell(3, 0).flame == 0);
    CHECK(P(s, 1).state == PlayerState::Dying);
    CHECK(P(s, 0).state == PlayerState::Dying);  // stood on its own bomb
}

TEST_CASE("game: the round ends when one player is left") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b11);
    put_player(s, 0, 6, 0);  // out of range of the bomb at (2,0)
    put_player(s, 1, 2, 0);
    step(s, r, only(1, in::Bomb));
    run(s, r, r.fuse_ticks + r.die_ticks + 2);
    CHECK(s.phase == Phase::Over);
    CHECK(s.winner == 0);
}

TEST_CASE("game: flames stop at hard blocks and at the first brick") {
    Rules r = open_rules();
    r.start_range = 5;
    GameState s = new_round(r, 1, 0b1);
    s.arena.set(4, 0, Cell::Brick);
    s.arena.set(5, 0, Cell::Brick);
    put_player(s, 0, 2, 0);
    P(s, 0).invuln = 1000;
    step(s, r, only(0, in::Bomb));
    run(s, r, r.fuse_ticks);
    CHECK(s.cell(3, 0).flame > 0);
    CHECK(s.cell(4, 0).breaking > 0);
    CHECK(s.cell(5, 0).breaking == 0);  // shielded by the first brick
    CHECK(s.cell(2, 5).flame > 0);  // range 5 down the open column
    CHECK(s.cell(2, 6).flame == 0);
    run(s, r, r.brick_break_ticks);
    CHECK(s.arena.at(4, 0) == Cell::Floor);
    CHECK(s.arena.at(5, 0) == Cell::Brick);
}

TEST_CASE("game: bombs set each other off in a chain") {
    Rules r = open_rules();
    r.start_bombs = 2;
    GameState s = new_round(r, 1, 0b11);
    put_player(s, 0, 0, 0);
    put_player(s, 1, 10, 8);
    step(s, r, only(0, in::Bomb));
    run(s, r, 40);
    put_player(s, 0, 2, 0);  // second bomb inside the first one's range
    step(s, r, only(0, in::Bomb));
    REQUIRE(bomb_count(s) == 2);
    run(s, r, r.fuse_ticks - 42);
    // first bomb has exploded and took the second with it, long before its own fuse
    CHECK(bomb_count(s) == 0);
}

TEST_CASE("game: you can walk off your own bomb but not back onto it") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b1);
    put_player(s, 0, 2, 0);
    step(s, r, only(0, in::Bomb));
    run(s, r, 20, only(0, in::Right));
    CHECK(cell_of(P(s, 0).x) == 3);
    run(s, r, 40, only(0, in::Left));
    // stopped at the edge of cell 3, the bomb at cell 2 blocks
    CHECK(P(s, 0).x == cell_center(3));
}

TEST_CASE("game: kick sends a bomb sliding until it hits something") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b1);
    P(s, 0).kick = true;
    put_player(s, 0, 2, 0);
    step(s, r, only(0, in::Bomb));
    run(s, r, 20, only(0, in::Left));  // step off to the left
    run(s, r, 20, only(0, in::Right)); // walk back into it -> kick
    int b = -1;
    for (int i = 0; i < kMaxBombs; ++i)
        if (s.bombs[static_cast<std::size_t>(i)].active) b = i;
    REQUIRE(b >= 0);
    run(s, r, 60);
    // slid to the right wall: arena is 11 wide, last cell 10
    CHECK(cell_of(s.bombs[static_cast<std::size_t>(b)].x) == 10);
    CHECK(s.bombs[static_cast<std::size_t>(b)].slide == Dir::None);
}

TEST_CASE("game: power-ups apply and are capped") {
    Rules r = open_rules();
    r.max_range = 3;
    GameState s = new_round(r, 1, 0b1);
    s.cell(1, 0).item = Item::Fire;
    s.cell(2, 0).item = Item::Fire;
    s.cell(3, 0).item = Item::Fire;
    s.cell(4, 0).item = Item::Bomb;
    run(s, r, 70, only(0, in::Right));
    CHECK(P(s, 0).range == 3);
    CHECK(P(s, 0).bombs == 2);
    CHECK(s.cell(1, 0).item == Item::None);
}

TEST_CASE("game: invulnerability survives flames") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b11);
    P(s, 0).invuln = 1000;
    step(s, r, only(0, in::Bomb));
    run(s, r, r.fuse_ticks);
    CHECK(P(s, 0).state == PlayerState::Alive);
}

TEST_CASE("game: curse spreads on contact") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b11);
    put_player(s, 0, 4, 0);
    put_player(s, 1, 4, 0);
    P(s, 0).curse = Curse::Slow;
    P(s, 0).curse_left = 100;
    step(s, r, none());
    CHECK(P(s, 1).curse == Curse::Slow);
    CHECK(P(s, 1).curse_left == 99);
}

TEST_CASE("game: scattered power-ups on death") {
    Rules r = open_rules();
    GameState s = new_round(r, 1, 0b11);
    put_player(s, 1, 10, 8);
    P(s, 0).bombs = 3;
    P(s, 0).range = 4;
    P(s, 0).kick = true;
    step(s, r, only(0, in::Bomb));
    run(s, r, r.fuse_ticks);
    int items = 0;
    for (const CellState& c : s.cells) items += c.item != Item::None;
    CHECK(items == 2 + 2 + 1);
}

TEST_CASE("game: identical inputs give identical games (determinism)") {
    Rules r;  // defaults: bricks and drops on
    auto play = [&](std::uint64_t seed) {
        GameState s = new_round(r, seed, 0xff);
        Rng input_rng = Rng::seeded(seed ^ 0xabcdef);
        std::array<Input, kMaxPlayers> held{};
        for (int t = 0; t < 3000; ++t) {
            if (t % 20 == 0)
                for (auto& h : held) h = static_cast<Input>(input_rng.below(32));
            step(s, r, held);
        }
        return s;
    };
    GameState a = play(5), b = play(5), c = play(6);
    CHECK(a == b);
    CHECK(state_hash(a) == state_hash(b));
    CHECK(state_hash(a) != state_hash(c));
}

TEST_CASE("game: copying the state and replaying gives the same result (rollback)") {
    Rules r;
    GameState s = new_round(r, 9, 0xff);
    Rng in_rng = Rng::seeded(1);
    std::array<Inputs, 200> log{};
    for (auto& i : log)
        for (auto& v : i) v = static_cast<Input>(in_rng.below(32));
    for (int t = 0; t < 100; ++t) step(s, r, log[static_cast<std::size_t>(t)]);
    GameState snapshot = s;
    for (int t = 100; t < 200; ++t) step(s, r, log[static_cast<std::size_t>(t)]);
    for (int t = 100; t < 200; ++t) step(snapshot, r, log[static_cast<std::size_t>(t)]);
    CHECK(snapshot == s);
}

TEST_CASE("rules: data/rules.json loads into integer units") {
    Rules r = load_rules(std::filesystem::path(EIGHTFUSES_SOURCE_DIR) / "data" / "rules.json");
    CHECK(r.fuse_ticks == 150);
    CHECK(r.flame_ticks == 30);
    CHECK(r.base_speed == 16);
    CHECK(r.speed_step == 4);
    CHECK(r.coop_start_range == 1);
    CHECK(r.coop_speed_step == 2);
    CHECK(r.kick_speed == 64);
    CHECK(r.drop_permille == 300);
    CHECK(r.invuln_ticks == 600);
    CHECK(r.curse_ticks == 900);
    CHECK(r.time_limit_ticks == 180 * 60);
    CHECK(r.sudden_death);
    CHECK(r.sudden_death_interval == 9);
    CHECK(r.item_enabled(Item::Kick));
    CHECK(r.arena.w == 19);
    CHECK(r.arena.brick_percent == 75);
}

TEST_CASE("sudden death: the spiral visits every cell once, outside in") {
    for (auto [w, h] : {std::pair{1, 1}, {1, 5}, {5, 1}, {2, 3}, {7, 7}, {19, 13}, {25, 17}}) {
        CAPTURE(w);
        CAPTURE(h);
        std::vector<int> seen(static_cast<std::size_t>(w * h), 0);
        CellPos c;
        int k = 0;
        for (; spiral_cell(w, h, k, c); ++k) {
            REQUIRE(c.x >= 0);
            REQUIRE(c.y >= 0);
            REQUIRE(c.x < w);
            REQUIRE(c.y < h);
            ++seen[static_cast<std::size_t>(c.y * w + c.x)];
        }
        CHECK(k == w * h);
        for (int v : seen) CHECK(v == 1);
    }
    CellPos c;
    REQUIRE(spiral_cell(19, 13, 0, c));
    CHECK(c == CellPos{0, 0});
    REQUIRE(spiral_cell(19, 13, 18, c));
    CHECK(c == CellPos{18, 0});  // end of the top row
    REQUIRE(spiral_cell(19, 13, 19, c));
    CHECK(c == CellPos{18, 1});  // then down the right side
}

TEST_CASE("sudden death: time up without it is a draw") {
    Rules r = open_rules();
    r.time_limit_ticks = 10;
    r.sudden_death = false;
    GameState s = new_round(r, 1, 0b11);
    run(s, r, 10);
    CHECK(s.phase == Phase::Over);
    CHECK(s.winner == -1);
}

TEST_CASE("sudden death: blocks close in and crush players, even shielded ones") {
    Rules r = open_rules();
    r.time_limit_ticks = 10;
    r.sudden_death = true;
    r.sudden_death_interval = 20;  // slow enough that player 2's corner is not reached
    GameState s = new_round(r, 1, 0b11);
    P(s, 0).invuln = 100000;
    run(s, r, 10);
    CHECK(s.phase == Phase::Playing);
    CHECK(s.sudden_death);
    run(s, r, 1);
    CHECK(s.arena.at(0, 0) == Cell::Hard);       // first block lands top-left...
    CHECK(P(s, 0).state == PlayerState::Dying);  // ...on player 1's spawn
    run(s, r, r.die_ticks + 1);
    CHECK(s.phase == Phase::Over);
    CHECK(s.winner == 1);
}

TEST_CASE("sudden death: blocks remove bombs and items under them") {
    Rules r = open_rules();
    r.time_limit_ticks = 5;
    r.sudden_death_interval = 1;
    GameState s = new_round(r, 1, 0b11);
    put_player(s, 0, 4, 4);
    put_player(s, 1, 6, 4);
    s.cell(1, 0).item = Item::Fire;
    put_player(s, 0, 2, 0);
    step(s, r, only(0, in::Bomb));  // bomb at (2,0)
    put_player(s, 0, 4, 4);
    run(s, r, 8);
    CHECK(s.arena.at(1, 0) == Cell::Hard);
    CHECK(s.cell(1, 0).item == Item::None);
    CHECK(s.arena.at(2, 0) == Cell::Hard);
    int bombs = 0;
    for (const Bomb& b : s.bombs) bombs += b.active;
    CHECK(bombs == 0);
}

TEST_CASE("game: extra life, flame pass and revive are co-op power-ups and never drop in battle") {
    Rules r;
    r.enabled_items = (1u << static_cast<int>(Item::Life)) | (1u << static_cast<int>(Item::FlamePass)) |
                      (1u << static_cast<int>(Item::Revive));
    r.drop_permille = 1000;
    GameState s = new_round(r, 9, 0xff);
    Rng input_rng = Rng::seeded(99);
    std::array<Input, kMaxPlayers> held{};
    int broken = 0;
    for (int t = 0; t < 3000; ++t) {
        if (t % 20 == 0)
            for (auto& h : held) h = static_cast<Input>(input_rng.below(32));
        step(s, r, held);
        for (const CellState& c : s.cells) {
            REQUIRE(c.item == Item::None);
            REQUIRE(c.hidden == Item::None);
            broken += c.breaking > 0;
        }
    }
    CHECK(broken > 0);  // bricks did break
}

TEST_CASE("scrolling arena: players at one machine start within one screen, machines apart") {
    std::array<std::uint8_t, kMaxPlayers> machine{0, 0, 1, 1, 0, 0, 0, 0};
    const auto c = start_cells(45, 23, 0b1111, machine);
    auto span = [](CellPos a, CellPos b) { return std::pair{std::abs(a.x - b.x), std::abs(a.y - b.y)}; };
    for (auto [a, b] : {std::pair{0, 1}, std::pair{2, 3}}) {
        const auto [dx, dy] = span(c[static_cast<std::size_t>(a)], c[static_cast<std::size_t>(b)]);
        CHECK(dx <= kLeashCellsW);
        CHECK(dy <= kLeashCellsH);
        CHECK(dx + dy >= 8);  // spread out in their screen
    }
    CHECK(span(c[0], c[2]).first > kLeashCellsW);  // the other machine is elsewhere
    for (const CellPos& p : c) CHECK_FALSE((p.x % 2 == 1 && p.y % 2 == 1));  // never in a hard block
    // an arena that fits the screen: the usual spawn points
    const auto small = start_cells(25, 17, 0b1111, machine);
    for (int i = 0; i < kMaxPlayers; ++i) CHECK(small[static_cast<std::size_t>(i)] == spawn_point(25, 17, i));
}

TEST_CASE("scrolling arena: the leash keeps players at one machine within one screen") {
    Rules r;
    r.arena.w = 45;
    r.arena.h = 11;  // scrolls along x only
    r.arena.brick_percent = 0;
    r.drop_permille = 0;
    r.machine[2] = 2;  // a third player elsewhere keeps the round going
    GameState s = new_round(r, 1, 0b111);
    REQUIRE(scrolls_x(s.arena.w));
    s.players[2].x = cell_center(20);
    s.players[2].y = cell_center(10);
    // both on the top row, player 2 walks right as far as it can
    s.players[0].x = cell_center(0);
    s.players[0].y = cell_center(0);
    s.players[1].x = cell_center(2);
    s.players[1].y = cell_center(0);
    run(s, r, 600, only(1, in::Right));
    const int span = s.players[1].x - s.players[0].x;
    CHECK(span <= kLeashCellsW * kCellSub);
    CHECK(span > (kLeashCellsW - 1) * kCellSub);
    // walking back is always allowed
    const int x = s.players[1].x;
    run(s, r, 10, only(1, in::Left));
    CHECK(s.players[1].x < x);
    // a player at another machine is not held back
    r.machine[1] = 1;
    run(s, r, 600, only(1, in::Right));
    CHECK(cell_of(s.players[1].x) == s.arena.w - 1);
    // nor is anyone once the other is dead
    r.machine[1] = 0;
    s.players[1].x = cell_center(2);
    s.players[0].state = PlayerState::Dead;
    run(s, r, 900, only(1, in::Right));
    CHECK(cell_of(s.players[1].x) == s.arena.w - 1);
}
