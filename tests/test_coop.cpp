#include <doctest/doctest.h>

#include <cstdlib>

#include "core/match.hpp"

using namespace md;

namespace {

Rules coop_rules() {
    Rules r;
    r.mode = GameMode::Coop;
    r.arena.w = 13;
    r.arena.h = 11;
    r.drop_permille = 0;
    r.time_limit_ticks = 0;
    return r;
}

GameState empty_stage(const Rules& r, std::uint8_t players = 1) {
    GameState s = new_stage(r, 5, players, {}, 1, 1);
    for (Monster& m : s.monsters) m = Monster{};
    for (int y = 0; y < s.arena.h; ++y)
        for (int x = 0; x < s.arena.w; ++x)
            if (s.arena.at(x, y) == Cell::Brick) s.arena.set(x, y, Cell::Floor);
    return s;
}

int count_kind(const GameState& s, int kind) {
    int n = 0;
    for (const Monster& m : s.monsters) n += m.state == MonsterState::Alive && m.kind == kind;
    return n;
}

Monster& put_monster(GameState& s, int kind, int cx, int cy) {
    for (Monster& m : s.monsters) {
        if (m.state != MonsterState::Absent) continue;
        m = Monster{};
        m.state = MonsterState::Alive;
        m.kind = static_cast<std::uint8_t>(kind);
        m.hp = m.max_hp = kMonsterKinds[static_cast<std::size_t>(kind)].hp;
        m.x = cell_center(cx);
        m.y = cell_center(cy);
        return m;
    }
    FAIL("no monster slot");
    return s.monsters[0];
}

void run(GameState& s, const Rules& r, int ticks, const Inputs& in = Inputs{}) {
    for (int i = 0; i < ticks && s.phase == Phase::Playing; ++i) step(s, r, in);
}

}  // namespace

TEST_CASE("co-op stage: monsters away from the players, exit under a brick") {
    const Rules r = coop_rules();
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        const GameState s = new_stage(r, seed, 0b1111, {}, 1, 3);
        CHECK(monsters_left(s) == 6 + 4 / 2);  // 1-7's line-up, one more per two players
        CHECK(s.arena.at(s.exit.x, s.exit.y) == Cell::Brick);
        CHECK_FALSE(s.exit_shown);
        for (const Monster& m : s.monsters) {
            if (m.state == MonsterState::Absent) continue;
            CHECK(s.arena.at(cell_of(m.x), cell_of(m.y)) == Cell::Floor);
            for (int i = 0; i < 4; ++i) {
                const CellPos sp = spawn_point(s.arena.w, s.arena.h, i);
                CHECK(std::abs(sp.x - cell_of(m.x)) + std::abs(sp.y - cell_of(m.y)) >= 3);
            }
        }
    }
}

TEST_CASE("co-op: monsters wander without leaving the floor") {
    const Rules r = coop_rules();
    GameState s = new_stage(r, 9, 0b1, {}, 8, 2);  // six kinds, coins and bats through bricks
    s.players[0].invuln = 1 << 20;                 // keep the stage going
    for (int t = 0; t < 3000; ++t) {
        step(s, r, Inputs{});
        for (const Monster& m : s.monsters) {
            if (m.state != MonsterState::Alive) continue;
            const Cell c = s.arena.at(cell_of(m.x), cell_of(m.y));
            const bool ok = c == Cell::Floor || (c == Cell::Brick && kMonsterKinds[m.kind].through_bricks);
            REQUIRE(ok);
            // always on a centre line
            REQUIRE((m.x == cell_center(cell_of(m.x)) || m.y == cell_center(cell_of(m.y))));
        }
    }
}

TEST_CASE("co-op: flames kill monsters for points, tough ones take several hits") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.players[0].x = cell_center(0);
    s.players[0].y = cell_center(0);
    Monster& weak = put_monster(s, 0, 2, 0);
    weak.dir = Dir::None;
    put_monster(s, Bear, 0, 2).hp = 2;  // as tough as a boss part
    s.cell(2, 0).flame = 10;
    s.cell(0, 2).flame = 10;
    // monsters stand in the flames for the whole tick
    step(s, r, Inputs{});
    int dying = 0, hurt = 0;
    for (const Monster& m : s.monsters) {
        dying += m.state == MonsterState::Dying;
        hurt += m.state == MonsterState::Alive && m.hurt > 0 && m.hp == 1;
    }
    CHECK(dying == 1);
    CHECK(hurt == 1);
    CHECK(s.score == kMonsterKinds[0].points);
}

TEST_CASE("co-op: touching a monster kills, a shield protects") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r, 0b11);
    s.players[0].x = cell_center(4);
    s.players[0].y = cell_center(0);
    s.players[1].x = cell_center(8);
    s.players[1].y = cell_center(0);
    s.players[1].invuln = 600;
    put_monster(s, 0, 4, 0);
    put_monster(s, 0, 8, 0);
    step(s, r, Inputs{});
    CHECK(s.players[0].state == PlayerState::Dying);
    CHECK(s.players[1].state == PlayerState::Alive);
}

TEST_CASE("co-op: friendly fire can be switched off") {
    Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.players[0].x = cell_center(0);
    s.players[0].y = cell_center(0);
    s.cell(0, 0).flame = 10;
    r.friendly_fire = false;
    GameState off = s;
    step(off, r, Inputs{});
    CHECK(off.players[0].state == PlayerState::Alive);
    r.friendly_fire = true;
    step(s, r, Inputs{});
    CHECK(s.players[0].state == PlayerState::Dying);
}

TEST_CASE("co-op: the exit clears the stage only once every monster is gone") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.exit = {2, 0};
    s.exit_shown = true;
    s.players[0].x = cell_center(0);
    s.players[0].y = cell_center(0);
    Monster& m = put_monster(s, 0, 10, 8);
    Inputs right{};
    right[0] = in::Right;
    run(s, r, 32, right);  // two cells: onto the exit
    run(s, r, 30);
    CHECK(cell_of(s.players[0].x) == 2);
    CHECK(s.phase == Phase::Playing);  // standing on the exit, monster still about
    m.state = MonsterState::Absent;
    step(s, r, Inputs{});
    CHECK(s.phase == Phase::Over);
    CHECK(s.winner == 0);
}

TEST_CASE("co-op: breaking the exit brick shows the exit, not an item") {
    Rules r = coop_rules();
    r.drop_permille = 1000;
    GameState s = empty_stage(r);
    s.arena.set(2, 0, Cell::Brick);
    s.exit = {2, 0};
    s.players[0].x = cell_center(0);
    s.players[0].y = cell_center(0);
    Inputs bomb{};
    bomb[0] = in::Bomb;
    step(s, r, bomb);
    s.players[0].invuln = 1 << 20;
    run(s, r, r.fuse_ticks + r.brick_break_ticks + 2);
    CHECK(s.exit_shown);
    CHECK(s.cell(2, 0).item == Item::None);
}

TEST_CASE("co-op match, lives per player: team lives bring fallen players back, then game over") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.rules.coop_lives_per_player = true;
    ms.players = 0b11;
    ms.team_lives = 1;
    ms.seed = 3;
    MatchState m = match_start(ms);
    CHECK(m.stage == 1);
    CHECK(m.lives == 1);
    CHECK(monsters_left(m.game) > 0);

    // the whole team dies in the first stage
    for (Player& p : m.game.players)
        if (p.state == PlayerState::Alive) p.state = PlayerState::Dead;
    for (int t = 0; t < kCountdownTicks + 2; ++t) match_step(m, ms, Inputs{});
    CHECK(m.phase == MatchPhase::RoundOver);
    CHECK(m.round_winner == -1);
    for (int t = 0; t < kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
    // one life: one player back, same stage again
    CHECK(m.phase == MatchPhase::Countdown);
    CHECK(m.stage == 1);
    CHECK(m.lives == 0);
    CHECK(m.team == 0b01);

    for (Player& p : m.game.players)
        if (p.state == PlayerState::Alive) p.state = PlayerState::Dead;
    for (int t = 0; t < kCountdownTicks + 2 + kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
    CHECK(m.phase == MatchPhase::MatchOver);
    CHECK(m.champion == -1);
}

TEST_CASE("co-op match: a cleared stage moves on; the team keeps its power-ups, survivors their kick") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.rules.coop_lives_per_player = true;
    ms.players = 0b11;
    ms.seed = 4;
    ms.world = 2;
    MatchState m = match_start(ms);
    CHECK(m.stage == kStagesPerWorld + 1);
    CHECK(m.world == 2);
    // starting in world 2: world 1's fire, bomb and speed bonuses
    CHECK(m.carry == Loadout{1, 1, 1, 0});
    CHECK(m.game.players[1].range == ms.rules.start_range + 1);
    for (int t = 0; t < kCountdownTicks; ++t) match_step(m, ms, Inputs{});
    // clear it by hand
    for (Monster& mo : m.game.monsters) mo = Monster{};
    m.game.score = 700;
    m.game.exit_shown = true;
    m.game.exit = {cell_of(m.game.players[0].x), cell_of(m.game.players[0].y)};
    m.game.boost.range = 4;
    m.game.lives_won = 2;
    m.game.players[0].kick = true;
    m.game.players[1].kick = true;
    m.game.players[1].state = PlayerState::Dead;  // loses kick, not the team's levels
    const int lives = m.lives;
    match_step(m, ms, Inputs{});
    CHECK(m.phase == MatchPhase::RoundOver);
    CHECK(m.round_winner == 0);
    for (int t = 0; t < kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
    CHECK(m.stage == kStagesPerWorld + 2);
    CHECK(m.score == 700);
    CHECK(m.lives == lives + 2 - 1);  // two found, one spent bringing player 1 back
    for (int i : {0, 1}) CHECK(m.game.players[static_cast<std::size_t>(i)].range == ms.rules.start_range + 4);
    CHECK(m.game.players[0].kick);
    CHECK_FALSE(m.game.players[1].kick);
    CHECK(m.game.score == 0);
}

TEST_CASE("co-op match: when the whole team dies, what it found in the stage is lost") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.rules.coop_lives_per_player = true;
    ms.players = 0b11;
    ms.team_lives = 4;
    ms.seed = 5;
    ms.world = 2;
    MatchState m = match_start(ms);
    const Loadout start = m.carry;
    for (int t = 0; t < kCountdownTicks; ++t) match_step(m, ms, Inputs{});
    // power-ups and an extra life found, then everyone dies
    m.game.boost.range += 3;
    m.game.boost.bombs += 2;
    m.game.lives_won = 2;
    for (Player& p : m.game.players)
        if (p.state == PlayerState::Alive) {
            p.kick = true;
            p.state = PlayerState::Dead;
        }
    for (int t = 0; t < 2 + kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
    CHECK(m.phase == MatchPhase::Countdown);
    CHECK(m.stage == kStagesPerWorld + 1);
    CHECK(m.carry == start);
    CHECK(m.lives == 4 - 2);  // the found lives are gone too; two spent bringing the team back
    for (int i : {0, 1}) {
        const Player& p = m.game.players[static_cast<std::size_t>(i)];
        CHECK(p.range == ms.rules.start_range + start.range);
        CHECK(p.bombs == ms.rules.start_bombs + start.bombs);
        CHECK_FALSE(p.kick);
    }
}

TEST_CASE("co-op match, default lives: one survivor takes the whole team on") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.players = 0b111;
    ms.team_lives = 0;
    ms.seed = 6;
    MatchState m = match_start(ms);
    for (int t = 0; t < kCountdownTicks; ++t) match_step(m, ms, Inputs{});
    // two fall, player 1 clears the stage alone
    for (Monster& mo : m.game.monsters) mo = Monster{};
    m.game.exit_shown = true;
    m.game.exit = {cell_of(m.game.players[0].x), cell_of(m.game.players[0].y)};
    m.game.players[1].state = PlayerState::Dead;
    m.game.players[2].state = PlayerState::Dead;
    for (int t = 0; t < 1 + kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
    CHECK(m.phase == MatchPhase::Countdown);
    CHECK(m.stage == 2);
    CHECK(m.team == 0b111);  // everyone back, no life spent
    CHECK(m.lives == 0);
    for (const Player& p : m.game.players)
        if (p.state != PlayerState::Absent) CHECK(p.state == PlayerState::Alive);
}

TEST_CASE("co-op match, default lives: a life goes when all fall; with none left, game over") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.players = 0b11;
    ms.team_lives = 1;
    ms.seed = 7;
    MatchState m = match_start(ms);
    auto all_fall = [&] {
        for (int t = 0; t < kCountdownTicks; ++t) match_step(m, ms, Inputs{});
        for (Player& p : m.game.players)
            if (p.state == PlayerState::Alive) p.state = PlayerState::Dead;
        for (int t = 0; t < 2 + kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
    };
    all_fall();
    CHECK(m.phase == MatchPhase::Countdown);  // the same stage, both players
    CHECK(m.stage == 1);
    CHECK(m.lives == 0);
    CHECK(m.team == 0b11);
    all_fall();
    CHECK(m.phase == MatchPhase::MatchOver);
    CHECK(m.champion == -1);
}

TEST_CASE("co-op: game speed slows monsters too") {
    for (int pct : {75, 100}) {
        Rules r = coop_rules();
        r.speed_percent = pct;
        GameState s = empty_stage(r);
        s.players[0].invuln = 1 << 20;
        Monster& m = put_monster(s, 0, 6, 5);
        const int x0 = m.x, y0 = m.y;
        step(s, r, Inputs{});
        const int moved = std::abs(m.x - x0) + std::abs(m.y - y0);
        CHECK(moved == r.scaled(kMonsterKinds[0].speed));
    }
}

TEST_CASE("arena AUTO: battle by player count, co-op by team and monsters") {
    Rules r = coop_rules();
    r.arena.auto_size = true;
    r.mode = GameMode::Battle;
    CHECK(new_round(r, 1, 0b11).arena.w == 13);
    CHECK(new_round(r, 1, 0xff).arena.w == 25);
    r.mode = GameMode::Coop;
    auto area = [&](std::uint8_t players, int world, int stage) {
        const GameState s = new_stage(r, 1, players, {}, world, stage);
        return s.arena.w * s.arena.h;
    };
    CHECK(area(0b1, 1, 1) == 13 * 11);           // one player: the original's arena
    CHECK(area(0b1111, 1, 1) > area(0b11, 1, 1));  // a bigger team gets more room
    CHECK(area(0b11, 8, 2) > area(0b11, 1, 1));    // and so does a bigger crowd of monsters
    // every machine picks the same: the seed does not matter, only who plays where
    CHECK(new_stage(r, 1, 0b111, {}, 5, 3).arena.w == new_stage(r, 99, 0b111, {}, 5, 3).arena.w);
}

TEST_CASE("co-op: same inputs, same game") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.rules.time_limit_ticks = 600;  // the time-up horde too
    ms.players = 0b111;
    ms.seed = 11;
    ms.world = 8;
    MatchState a = match_start(ms), b = match_start(ms);
    Rng r = Rng::seeded(1);
    for (int t = 0; t < 3000; ++t) {
        Inputs in{};
        for (int i = 0; i < 3; ++i) in[static_cast<std::size_t>(i)] = static_cast<Input>(r.below(32));
        match_step(a, ms, in);
        match_step(b, ms, in);
    }
    CHECK(match_hash(a) == match_hash(b));
    CHECK(a == b);
}

TEST_CASE("co-op: the stage hides its bonus and some extras for the whole team; their bricks blink") {
    Rules r = coop_rules();
    r.coop_extra_items = 2;
    const GameState s = new_stage(r, 21, 0b1011, {}, 1, 1);
    int found = 0, bonus = 0;
    for (int y = 0; y < s.arena.h; ++y)
        for (int x = 0; x < s.arena.w; ++x) {
            const CellState& c = s.cell(x, y);
            if (c.hidden == Item::None) continue;
            CHECK(s.arena.at(x, y) == Cell::Brick);
            CHECK_FALSE(CellPos{x, y} == s.exit);
            CHECK(c.owner == kAnyone);
            ++found;
            bonus += c.hidden == Item::Fire;
        }
    CHECK(found == 3);
    CHECK(bonus >= 1);  // 1-1's bonus
}

TEST_CASE("co-op: fire, bomb, speed and kick go to the whole team; an extra life to the pool") {
    Rules r = coop_rules();
    r.coop_lives_per_player = true;
    GameState s = empty_stage(r, 0b111);
    s.players[2].state = PlayerState::Dead;
    s.players[0].x = cell_center(2);
    s.players[0].y = cell_center(0);
    auto take = [&](Item it) {
        s.cell(2, 0).item = it;
        step(s, r, Inputs{});
        CHECK(s.cell(2, 0).item == Item::None);
    };
    take(Item::Fire);
    take(Item::Bomb);
    take(Item::Speed);
    take(Item::Kick);
    CHECK(s.boost == Loadout{1, 1, 1, 0});
    for (int i : {0, 1}) {
        const Player& p = s.players[static_cast<std::size_t>(i)];
        CHECK(p.range == r.start_range + 1);
        CHECK(p.bombs == r.start_bombs + 1);
        CHECK(p.speed_steps == 1);
        CHECK(p.kick);
    }
    take(Item::Life);
    CHECK(s.lives_won == 3);  // one per player, the fallen one too
    r.coop_lives_per_player = false;
    take(Item::Life);
    CHECK(s.lives_won == 4);  // the default rule: one life
    take(Item::Invuln);
    take(Item::FlamePass);
    for (int i : {0, 1}) {
        const Player& p = s.players[static_cast<std::size_t>(i)];
        CHECK(p.shield);
        CHECK(p.flame_pass);
        CHECK(p.invuln == 0);  // the shield is not on a timer
    }
}

TEST_CASE("co-op: a shield waits for a hit, takes it, and gives a moment to get away") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    Player& p = s.players[0];
    p.shield = true;
    run(s, r, 60 * 30);
    CHECK(p.shield);  // however long it takes
    // a flame
    s.cell(cell_of(p.x), cell_of(p.y)).flame = 10;
    step(s, r, Inputs{});
    CHECK(p.state == PlayerState::Alive);
    CHECK_FALSE(p.shield);
    CHECK(p.invuln == kShieldGraceTicks);
    run(s, r, kShieldGraceTicks);
    CHECK(p.state == PlayerState::Alive);
    // a monster: the shield goes, and the next touch kills
    p.shield = true;
    for (Monster& m : s.monsters) m = Monster{};
    Monster& m = put_monster(s, Bulb, 0, 0);
    m.x = p.x;
    m.y = p.y;
    step(s, r, Inputs{});
    CHECK(p.state == PlayerState::Alive);
    CHECK_FALSE(p.shield);
    p.invuln = 0;
    m.x = p.x;
    m.y = p.y;
    step(s, r, Inputs{});
    CHECK(p.state == PlayerState::Dying);
}

TEST_CASE("co-op: a flame pass stops flames, not monsters, and does not use up the shield") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    Player& p = s.players[0];
    p.shield = p.flame_pass = true;
    s.cell(cell_of(p.x), cell_of(p.y)).flame = 10;
    run(s, r, 5);
    CHECK(p.state == PlayerState::Alive);
    CHECK(p.shield);
    p.shield = false;
    for (Monster& m : s.monsters) m = Monster{};
    Monster& m = put_monster(s, Bulb, 0, 0);
    m.x = p.x;
    m.y = p.y;
    s.cell(cell_of(p.x), cell_of(p.y)).flame = 0;
    step(s, r, Inputs{});
    CHECK(p.state == PlayerState::Dying);
}

TEST_CASE("co-op: a revive brings the fallen back, or is a shield when nobody is down") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r, 0b111);
    s.boost = Loadout{2, 1, 1, 0};
    s.players[1].state = PlayerState::Dead;
    s.players[1].kick = s.players[1].flame_pass = true;
    s.players[2].state = PlayerState::Dying;
    s.players[2].die_timer = 30;
    const Player by = s.players[0];
    auto take = [&] {
        s.cell(cell_of(by.x), cell_of(by.y)).item = Item::Revive;
        step(s, r, Inputs{});
        CHECK(s.cell(cell_of(by.x), cell_of(by.y)).item == Item::None);
    };
    take();
    for (int i : {1, 2}) {
        const Player& p = s.players[static_cast<std::size_t>(i)];
        CHECK(p.state == PlayerState::Alive);
        CHECK((p.x == by.x && p.y == by.y));
        CHECK(p.bombs == r.start_bombs + 2);
        CHECK(p.range == r.start_range + 1);
        CHECK(p.speed_steps == 1);
        CHECK(p.invuln == kReviveTicks);
        CHECK_FALSE(p.kick);
        CHECK_FALSE(p.flame_pass);
        CHECK_FALSE(p.shield);
    }
    CHECK(s.players[3].state == PlayerState::Absent);  // not in the stage: stays out
    CHECK_FALSE(s.players[0].shield);
    take();
    for (int i : {0, 1, 2}) CHECK(s.players[static_cast<std::size_t>(i)].shield);
}

TEST_CASE("co-op: survivors keep shield and flame pass, the fallen lose them") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.players = 0b11;
    ms.seed = 8;
    MatchState m = match_start(ms);
    for (int t = 0; t < kCountdownTicks; ++t) match_step(m, ms, Inputs{});
    for (Monster& mo : m.game.monsters) mo = Monster{};
    m.game.exit_shown = true;
    m.game.exit = {cell_of(m.game.players[0].x), cell_of(m.game.players[0].y)};
    for (int i : {0, 1}) {
        Player& p = m.game.players[static_cast<std::size_t>(i)];
        p.shield = p.flame_pass = true;
    }
    m.game.players[1].state = PlayerState::Dead;
    for (int t = 0; t < 1 + kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
    REQUIRE(m.stage == 2);
    CHECK(m.game.players[0].shield);
    CHECK(m.game.players[0].flame_pass);
    CHECK_FALSE(m.game.players[1].shield);
    CHECK_FALSE(m.game.players[1].flame_pass);
}

TEST_CASE("co-op: no flame passes when flames are harmless") {
    Rules r = coop_rules();
    r.coop_extra_items = 8;
    auto passes = [&] {
        int n = 0;
        for (std::uint64_t seed = 1; seed <= 20; ++seed) {
            const GameState s = new_stage(r, seed, 0b1, {}, 3, 3);  // its bonus is a flame pass
            for (const CellState& c : s.cells) n += c.hidden == Item::FlamePass;
        }
        return n;
    };
    CHECK(passes() >= 20);
    r.friendly_fire = false;
    CHECK(passes() == 0);
}

TEST_CASE("co-op: a stage starts everyone on the team's levels, kick only for those who kept it") {
    const Rules r = coop_rules();
    const GameState s = new_stage(r, 3, 0b11, Loadout{2, 3, 1, 0b01}, 1, 4);
    CHECK(s.boost == Loadout{2, 3, 1, 0});
    for (int i : {0, 1}) {
        const Player& p = s.players[static_cast<std::size_t>(i)];
        CHECK(p.bombs == r.start_bombs + 2);
        CHECK(p.range == r.start_range + 3);
        CHECK(p.speed_steps == 1);
    }
    CHECK(s.players[0].kick);
    CHECK_FALSE(s.players[1].kick);
    // nothing comes by itself: missed power-ups stay missed
    const GameState t = new_stage(r, 3, 0b1, {}, 1, 4);
    CHECK(t.players[0].range == r.start_range);
}

TEST_CASE("co-op: the stage table sets the line-up and each player's first bonus") {
    Rules r = coop_rules();
    r.coop_extra_items = 0;
    const GameState s = new_stage(r, 3, 0b1, {}, 2, 2);  // 2 crocs, a bat, a bear, a drop
    std::array<int, kMonsterKinds.size()> kinds{};
    for (const Monster& m : s.monsters)
        if (m.state == MonsterState::Alive) ++kinds[m.kind];
    CHECK(kinds[Croc] == 2);
    CHECK(kinds[Dragon] == 1);
    CHECK(kinds[Bear] == 1);
    CHECK(kinds[Drop] == 1);
    CHECK(monsters_left(s) == 5);
    int found = 0;
    for (int y = 0; y < s.arena.h; ++y)
        for (int x = 0; x < s.arena.w; ++x)
            if (s.cell(x, y).hidden != Item::None) {
                CHECK(s.cell(x, y).hidden == Item::Invuln);
                ++found;
            }
    CHECK(found == 1);
}

TEST_CASE("co-op: a bear turns round at a bomb in its way") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.players[0].x = cell_center(12);
    s.players[0].y = cell_center(4);
    s.players[0].invuln = 1 << 20;
    Monster& bear = put_monster(s, Bear, 6, 4);
    bear.dir = Dir::Right;
    bear.x += kCellSub / 4;  // on its way to the next cell
    Bomb& b = s.bombs[0];
    b.active = true;
    b.x = cell_center(7);
    b.y = cell_center(4);
    b.fuse = 1000;
    b.range = 1;
    step(s, r, Inputs{});
    CHECK(bear.dir == Dir::Left);
    for (int t = 0; t < 120; ++t) {
        step(s, r, Inputs{});
        REQUIRE(cell_of(bear.x) != 7);
    }
}

TEST_CASE("co-op: bombing the open exit lets out bats") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.players[0].invuln = 1 << 20;
    s.exit = {6, 4};
    s.exit_shown = true;
    auto boom = [&](bool on_exit) {
        Bomb& b = s.bombs[0];
        b = Bomb{};
        b.active = true;
        b.x = cell_center(on_exit ? 5 : 10);
        b.y = cell_center(4);
        b.fuse = 1;
        b.range = 1;
        step(s, r, Inputs{});
    };
    boom(false);
    CHECK(count_kind(s, Dragon) == 0);
    boom(true);
    CHECK(count_kind(s, Dragon) == 0);  // not into the flame
    run(s, r, r.flame_ticks);
    CHECK(count_kind(s, Dragon) == kExitCount);
    run(s, r, 60);
    CHECK(count_kind(s, Dragon) == kExitCount);
}

TEST_CASE("co-op: time up brings a horde of coins") {
    Rules r = coop_rules();
    r.time_limit_ticks = 2;
    GameState s = new_stage(r, 4, 0b1, {}, 1, 1);
    s.players[0].invuln = 1 << 20;
    const int before = monsters_left(s);
    run(s, r, 5);
    CHECK(s.hurry);
    int coins = 0;
    for (const Monster& m : s.monsters) coins += m.state == MonsterState::Alive && m.kind == Coin;
    CHECK(coins == kHurryCount);
    CHECK(monsters_left(s) == before + kHurryCount);
}

TEST_CASE("co-op boss: the snake stage is open, longer snakes for bigger teams") {
    const Rules r = coop_rules();
    for (const auto& [players, parts, max_hits, sweepers] :
         {std::array{0b1, 6, 6, 2}, std::array{0b11, 6, 9, 2}, std::array{0b1111, 8, 15, 3}, std::array{0xff, 10, 27, 5}}) {
        const GameState s = new_stage(r, 7, static_cast<std::uint8_t>(players), {}, 1, 4);
        for (int y = 0; y < s.arena.h; ++y)
            for (int x = 0; x < s.arena.w; ++x) CHECK(s.arena.at(x, y) != Cell::Brick);
        CHECK_FALSE(s.exit_shown);
        CHECK(s.snakes[0].state == MonsterState::Alive);
        CHECK(s.snakes[1].state == MonsterState::Absent);
        CHECK(s.snakes[0].parts == parts);
        CHECK(s.snakes[0].max_hits == max_hits);
        int sw = 0;
        for (const Monster& m : s.monsters) sw += m.state == MonsterState::Alive && m.kind == Sweeper;
        CHECK(sw == sweepers);
    }
    CHECK(new_stage(r, 7, 0b1, {}, 3, 4).snakes[1].state == MonsterState::Alive);  // two in world 3
}

TEST_CASE("co-op boss: the snake's parts follow the head") {
    const Rules r = coop_rules();
    GameState s = new_stage(r, 11, 0b1, {}, 1, 4);
    for (Monster& m : s.monsters) m = Monster{};
    s.players[0].invuln = 1 << 20;
    const Snake& sn = s.snakes[0];
    int moved = 0;
    for (int t = 0; t < 2000; ++t) {
        const int hx = sn.tx[0], hy = sn.ty[0];
        step(s, r, Inputs{});
        moved += sn.tx[0] != hx || sn.ty[0] != hy;
        for (int k = 0; k < sn.parts; ++k) {
            REQUIRE(s.arena.at(sn.tx[static_cast<std::size_t>(k)], sn.ty[static_cast<std::size_t>(k)]) == Cell::Floor);
            if (k > 0) {
                const int d = std::abs(sn.tx[static_cast<std::size_t>(k)] - sn.tx[static_cast<std::size_t>(k - 1)]) +
                              std::abs(sn.ty[static_cast<std::size_t>(k)] - sn.ty[static_cast<std::size_t>(k - 1)]);
                REQUIRE(d <= 1);
            }
        }
    }
    CHECK(moved > 50);
    // unrolled by now: no two parts on one cell's trail position
    CHECK((sn.tx[5] != sn.tx[4] || sn.ty[5] != sn.ty[4]));
}

TEST_CASE("co-op boss: hits colour the snake from the tail, then it dies") {
    const Rules r = coop_rules();
    GameState s = new_stage(r, 11, 0b1, {}, 1, 4);
    for (Monster& m : s.monsters) m = Monster{};
    s.players[0].invuln = 1 << 20;
    Snake& sn = s.snakes[0];
    auto burn = [&] {
        int x, y;
        snake_part_pos(sn, 0, x, y);
        s.cell(cell_of(x), cell_of(y)).flame = 2;
        step(s, r, Inputs{});
        for (int t = 0; t < kMonsterHurtTicks + 1; ++t) step(s, r, Inputs{});
    };
    burn();
    CHECK(sn.hits == 1);
    CHECK(snake_part_colour(sn, 5) == 1);  // the tail two go yellow
    CHECK(snake_part_colour(sn, 4) == 1);
    CHECK(snake_part_colour(sn, 3) == 0);
    for (int i = 0; i < 3; ++i) burn();
    CHECK(snake_part_colour(sn, 5) == 2);  // all yellow, the tail violet
    CHECK(snake_part_colour(sn, 0) == 1);
    for (int i = 0; i < 2; ++i) burn();
    CHECK(sn.state == MonsterState::Alive);
    CHECK(snake_part_colour(sn, 0) == 2);
    burn();  // the 7th hit
    CHECK(sn.state != MonsterState::Alive);
    CHECK(s.score == kSnakePoints);
    run(s, r, kSnakeDieTicks + 2);
    CHECK(monsters_left(s) == 0);
    CHECK(s.exit_shown);
}

TEST_CASE("co-op boss: touching any part of the snake kills") {
    const Rules r = coop_rules();
    GameState s = new_stage(r, 11, 0b1, {}, 1, 4);
    for (Monster& m : s.monsters) m = Monster{};
    run(s, r, 600);  // let it unroll (and maybe catch the player)
    Snake& sn = s.snakes[0];
    Player& p = s.players[0];
    if (p.state == PlayerState::Alive) {
        int x, y;
        snake_part_pos(sn, sn.parts - 1, x, y);
        p.x = x;
        p.y = y;
        p.invuln = 0;
        step(s, r, Inputs{});
    }
    CHECK(p.state != PlayerState::Alive);
}

TEST_CASE("co-op: the earlier stages' fire, bombs and speed") {
    CHECK(stage_floor(1, 1).range == 0);
    const StageFloor f = stage_floor(1, 4);  // after 1-1 fire, 1-2 bomb, 1-3 speed
    CHECK(f.range == 1);
    CHECK(f.bombs == 1);
    CHECK(f.speed_steps == 1);
    // all four speeds and every bomb up to the most a player can use
    const Rules r;
    const StageFloor last = stage_floor(kWorlds, kStagesPerWorld);
    CHECK(last.speed_steps == r.max_speed_steps);
    CHECK(r.start_bombs + last.bombs == r.max_bombs);
}

TEST_CASE("co-op boss: the rabbit stage") {
    const Rules r = coop_rules();
    const GameState s = new_stage(r, 5, 0b1, {}, 2, 4);
    CHECK(count_kind(s, Rabbit) == 1);
    CHECK(count_kind(s, Sweeper) == 1);
    CHECK(count_kind(s, Dragon) == 1);
    CHECK(count_kind(s, Fluffy) == 0);
    for (const Monster& m : s.monsters)
        if (m.kind == Rabbit && m.state == MonsterState::Alive) CHECK(m.hp == 3);
    CHECK_FALSE(s.exit_shown);
    CHECK(count_kind(new_stage(r, 5, 0b1, {}, 5, 4), Rabbit) == 3);
}

TEST_CASE("co-op boss: the rabbit plants up to 8 fluffies and replants") {
    const Rules r = coop_rules();
    GameState s = new_stage(r, 5, 0b1, {}, 2, 4);
    for (Monster& m : s.monsters)
        if (m.kind != Rabbit) m = Monster{};
    s.players[0].invuln = 1 << 20;
    bool saw_birth = false;
    for (int t = 0; t < 60 * 60 && count_kind(s, Fluffy) < kRabbitFluffies; ++t) {
        step(s, r, Inputs{});
        for (const Monster& m : s.monsters) saw_birth |= m.kind == Fluffy && m.born > 0;
    }
    CHECK(saw_birth);
    CHECK(count_kind(s, Fluffy) == kRabbitFluffies);
    run(s, r, 600);
    CHECK(count_kind(s, Fluffy) == kRabbitFluffies);  // no more than its share
    for (Monster& m : s.monsters)
        if (m.kind == Fluffy && m.state == MonsterState::Alive) {
            m = Monster{};
            break;
        }
    run(s, r, 60 * 20);
    CHECK(count_kind(s, Fluffy) == kRabbitFluffies);  // replanted
}

TEST_CASE("co-op boss: three rabbits share the 8 fluffies") {
    const Rules r = coop_rules();
    GameState s = new_stage(r, 5, 0b1, {}, 5, 4);
    for (Monster& m : s.monsters)
        if (m.kind != Rabbit) m = Monster{};
    REQUIRE(count_kind(s, Rabbit) == 3);
    int most = 0;
    for (int t = 0; t < 60 * 60; ++t) {
        s.players[0].invuln = 100;
        step(s, r, Inputs{});
        most = std::max(most, count_kind(s, Fluffy));
    }
    CHECK(most == kRabbitFluffies);
}

TEST_CASE("co-op boss: the rabbit goes blue, yellow, red, dead") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.players[0].invuln = 1 << 20;
    Monster& rb = put_monster(s, Rabbit, 6, 4);
    rb.hp = rb.max_hp = 3;
    for (int hit = 0; hit < 3; ++hit) {
        s.cell(cell_of(rb.x), cell_of(rb.y)).flame = 2;
        step(s, r, Inputs{});
        run(s, r, kMonsterHurtTicks + 1);
    }
    CHECK(rb.state != MonsterState::Alive);
    CHECK(s.score == kMonsterKinds[Rabbit].points);
}

TEST_CASE("co-op boss: the cyclops stages") {
    const Rules r = coop_rules();
    const GameState s = new_stage(r, 5, 0b1, {}, 4, 4);
    CHECK(count_kind(s, Giant) == 1);
    CHECK(count_kind(s, Cyclops) == 4);
    CHECK(count_kind(s, Sweeper) == 2);
    for (const Monster& m : s.monsters) {
        if (m.kind == Giant && m.state == MonsterState::Alive) CHECK(m.hp == 5);
        if (m.kind == Cyclops && m.state == MonsterState::Alive) CHECK(m.hp == 2);
    }
    CHECK_FALSE(s.exit_shown);
    const GameState s6 = new_stage(r, 5, 0b1, {}, 6, 4);
    CHECK(count_kind(s6, Giant) == 3);
    CHECK(count_kind(s6, Cyclops) == 8);
    CHECK(count_kind(s6, Sweeper) == 2);
}

TEST_CASE("co-op boss: the devils stage") {
    const Rules r = coop_rules();
    const GameState s = new_stage(r, 5, 0b1, {}, 7, 4);
    CHECK(count_kind(s, Devil) == 4);
    for (const Monster& m : s.monsters) {
        if (m.kind != Devil || m.state != MonsterState::Alive) continue;
        CHECK(m.hp == 3);
        CHECK(m.shield == 0);  // all in step
    }
    CHECK(count_kind(new_stage(r, 5, 0b11111, {}, 7, 4), Devil) == 6);  // two more for five players
}

TEST_CASE("co-op boss: a shielded devil shrugs off flames, else takes three hits") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.players[0].invuln = 1 << 20;
    Monster& d = put_monster(s, Devil, 6, 4);
    d.shield = 0;  // shield up for kDevilShieldTicks
    REQUIRE(devil_shielded(Devil, d.shield));
    s.cell(cell_of(d.x), cell_of(d.y)).flame = 2;
    step(s, r, Inputs{});
    CHECK(d.hp == 3);
    for (int hit = 0; hit < 3; ++hit) {
        CHECK(d.state == MonsterState::Alive);
        d.shield = kDevilShieldTicks;  // shield down
        s.cell(cell_of(d.x), cell_of(d.y)).flame = 2;
        step(s, r, Inputs{});
        run(s, r, kMonsterHurtTicks + 1);
    }
    CHECK(d.state != MonsterState::Alive);
}

TEST_CASE("co-op boss: the final stage has them all") {
    const Rules r = coop_rules();
    const GameState s = new_stage(r, 5, 0b1, {}, 8, 4);
    CHECK(count_kind(s, Cyclops) == 3);
    CHECK(count_kind(s, Devil) == 2);
    CHECK(count_kind(s, Giant) == 1);
    int snakes = 0;
    for (const Snake& sn : s.snakes) snakes += sn.state == MonsterState::Alive;
    CHECK(snakes == 1);
    CHECK_FALSE(s.exit_shown);
    for (const Monster& m : s.monsters)
        if (m.kind == Devil && m.state == MonsterState::Alive) CHECK(m.hp == 3);
}

TEST_CASE("co-op boss: bosses take half as many hits again per extra player") {
    CHECK(boss_hits(5, 1) == 5);
    CHECK(boss_hits(5, 2) == 8);   // 7.5 rounded up
    CHECK(boss_hits(3, 2) == 5);   // 4.5 rounded up
    CHECK(boss_hits(3, 3) == 6);
    CHECK(boss_hits(3, 8) == 14);  // 13.5
    const Rules r = coop_rules();
    for (const auto& [players, n] : {std::pair{0b1, 1}, std::pair{0b11, 2}, std::pair{0b1111, 4}, std::pair{0xff, 8}}) {
        const auto team = static_cast<std::uint8_t>(players);
        auto hp_of = [](const GameState& s, int kind) {
            for (const Monster& m : s.monsters)
                if (m.state == MonsterState::Alive && m.kind == kind) return m.max_hp;
            return -1;
        };
        const GameState rabbit = new_stage(r, 5, team, {}, 2, 4);
        CHECK(hp_of(rabbit, Rabbit) == boss_hits(3, n));
        const GameState cyclops = new_stage(r, 5, team, {}, 4, 4);
        CHECK(hp_of(cyclops, Giant) == boss_hits(5, n));
        CHECK(hp_of(cyclops, Cyclops) == 2);  // the small ones stay as they are
        CHECK(hp_of(new_stage(r, 5, team, {}, 7, 4), Devil) == boss_hits(3, n));
        const GameState last = new_stage(r, 5, team, {}, 8, 4);
        CHECK(hp_of(last, Devil) == boss_hits(3, n));
        CHECK(last.snakes[0].max_hits == boss_hits(kSnakeHits, n));
    }
}

TEST_CASE("co-op boss: a two-player snake colours across nine hits, then dies on the tenth") {
    const Rules r = coop_rules();
    GameState s = new_stage(r, 11, 0b11, {}, 1, 4);
    for (Monster& m : s.monsters) m = Monster{};
    for (Player& p : s.players) p.invuln = 1 << 20;
    Snake& sn = s.snakes[0];
    REQUIRE(sn.max_hits == 9);
    for (int i = 0; i < 9; ++i) {
        int x, y;
        snake_part_pos(sn, 0, x, y);
        s.cell(cell_of(x), cell_of(y)).flame = 2;
        run(s, r, kMonsterHurtTicks + 2);
        CHECK(sn.state == MonsterState::Alive);
    }
    for (int k = 0; k < sn.parts; ++k) CHECK(snake_part_colour(sn, k) == 2);
    int x, y;
    snake_part_pos(sn, 0, x, y);
    s.cell(cell_of(x), cell_of(y)).flame = 2;
    step(s, r, Inputs{});
    CHECK(sn.state != MonsterState::Alive);
}

TEST_CASE("co-op boss: the large cyclops takes five hits") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r);
    s.players[0].invuln = 1 << 20;
    Monster& g = put_monster(s, Giant, 6, 4);
    for (int hit = 0; hit < 5; ++hit) {
        CHECK(g.state == MonsterState::Alive);
        s.cell(cell_of(g.x), cell_of(g.y)).flame = 2;
        step(s, r, Inputs{});
        run(s, r, kMonsterHurtTicks + 1);
    }
    CHECK(g.state != MonsterState::Alive);
    CHECK(s.score == kMonsterKinds[Giant].points);
}

TEST_CASE("co-op boss: a fluffy being born kills and can be killed") {
    const Rules r = coop_rules();
    GameState s = empty_stage(r, 0b11);
    Monster& a = put_monster(s, Fluffy, 4, 0);
    a.born = kFluffyBirthTicks;
    s.players[0].x = cell_center(4);
    s.players[0].y = cell_center(0);
    Monster& b = put_monster(s, Fluffy, 8, 4);
    b.born = kFluffyBirthTicks;
    s.players[1].invuln = 1 << 20;
    s.cell(8, 4).flame = 2;
    step(s, r, Inputs{});
    CHECK(s.players[0].state == PlayerState::Dying);
    CHECK(b.state == MonsterState::Dying);
    CHECK(a.x == cell_center(4));  // stands still while being born
}

TEST_CASE("co-op: every stage's monsters start at least 8 cells from every player") {
    // AUTO and AUTO LARGE for any team (on AUTO NOSCROLL, 7-3 with 8 players
    // fills the screen-sized arena and one monster comes a cell closer)
    for (int n : {1, 2, 4, 8})
    for (bool large : {false, true}) {
    Rules r = coop_rules();
    r.arena.auto_size = true;
    r.arena.auto_large = large;
    for (int world = 1; world <= kWorlds; ++world)
        for (int stage = 1; stage <= kStagesPerWorld; ++stage) {
                const GameState s =
                    new_stage(r, 9, static_cast<std::uint8_t>((1u << n) - 1), Loadout{}, world, stage);
                for (const Monster& m : s.monsters) {
                    if (m.state != MonsterState::Alive) continue;
                    for (int i = 0; i < n; ++i) {
                        const Player& p = s.players[static_cast<std::size_t>(i)];
                        const int d = std::max(std::abs(cell_of(m.x) - cell_of(p.x)), std::abs(cell_of(m.y) - cell_of(p.y)));
                        CHECK_MESSAGE(d >= kMonsterStartDist, "stage ", world, "-", stage, " with ", n);
                    }
                }
            }
    }
}

namespace {
// Two players on an open stage, the second one down; `press` taps its bomb button.
struct Fallen {
    Rules r = coop_rules();
    GameState s;
    explicit Fallen(bool lives, std::uint8_t team = 0b11) {
        r.coop_respawn = true;
        r.coop_respawn_ticks = 1200;
        r.time_limit_ticks = 3600;
        r.coop_lives_per_player = lives;
        s = empty_stage(r, team);
        s.boost = Loadout{2, 1, 1, 0};
        s.players[1].state = PlayerState::Dead;
        s.players[1].kick = true;
    }
    void press(int slot = 1) {
        Inputs in{};
        step(s, r, in);
        in[static_cast<std::size_t>(slot)] = in::Bomb;
        step(s, r, in);
    }
    int bombs() const {
        int n = 0;
        for (const Bomb& b : s.bombs) n += b.active;
        return n;
    }
};
}  // namespace

TEST_CASE("co-op respawn: the bomb button brings a fallen player back for some of the time") {
    Fallen f(false);
    const int before = f.s.time_left;
    f.press();
    const Player& p = f.s.players[1];
    CHECK(p.state == PlayerState::Alive);
    CHECK((p.x == f.s.players[0].x && p.y == f.s.players[0].y));
    CHECK(p.bombs == f.r.start_bombs + 2);
    CHECK(p.invuln == kReviveTicks);
    CHECK_FALSE(p.kick);
    CHECK(f.s.time_left == before - 2 - 1200);
    CHECK(f.s.lives_spent == 0);
    Inputs in{};  // the same press does not drop a bomb
    in[1] = in::Bomb;
    step(f.s, f.r, in);
    CHECK(f.bombs() == 0);
    // not enough time left for another
    f.s.players[1].state = PlayerState::Dead;
    f.s.time_left = 1200;
    CHECK(respawn_state(f.s, f.r) == Respawn::NoTime);
    f.press();
    CHECK(f.s.players[1].state == PlayerState::Dead);
    // no time limit: free
    f.r.time_limit_ticks = 0;
    f.s.time_left = 0;
    f.press();
    CHECK(f.s.players[1].state == PlayerState::Alive);
    CHECK(f.s.time_left == 0);
}

TEST_CASE("co-op respawn: with lives per player it costs a team life") {
    Fallen f(true);
    f.s.team_lives = 1;
    const int before = f.s.time_left;
    f.press();
    CHECK(f.s.players[1].state == PlayerState::Alive);
    CHECK(f.s.lives_spent == 1);
    CHECK(f.s.time_left == before - 2);
    f.s.players[1].state = PlayerState::Dead;
    CHECK(respawn_state(f.s, f.r) == Respawn::NoLives);
    f.press();
    CHECK(f.s.players[1].state == PlayerState::Dead);
    f.s.lives_won = 1;  // a life found in the stage counts
    f.press();
    CHECK(f.s.players[1].state == PlayerState::Alive);
    CHECK(f.s.lives_spent == 2);
}

TEST_CASE("co-op respawn: off, held through the death, or nobody standing: no way back") {
    Fallen off(false);
    off.r.coop_respawn = false;
    CHECK(respawn_state(off.s, off.r) == Respawn::Off);
    off.press();
    CHECK(off.s.players[1].state == PlayerState::Dead);

    Fallen held(false);
    held.s.players[1].state = PlayerState::Dying;
    held.s.players[1].die_timer = 30;
    held.s.players[1].bomb_held = true;
    Inputs in{};
    in[1] = in::Bomb;
    run(held.s, held.r, 100, in);
    CHECK(held.s.players[1].state == PlayerState::Dead);

    Fallen all(false);
    all.s.players[0].state = PlayerState::Dead;
    all.press();
    CHECK(all.s.phase == Phase::Over);
    CHECK(all.s.winner == -1);
}

TEST_CASE("co-op respawn: beside a teammate at the same machine when one stands") {
    Fallen f(false, 0b111);
    f.r.machine = {0, 1, 1, 0, 0, 0, 0, 0};
    f.press();
    CHECK(f.s.players[1].x == f.s.players[2].x);
    CHECK(f.s.players[1].y == f.s.players[2].y);
    CHECK((f.s.players[0].x != f.s.players[2].x || f.s.players[0].y != f.s.players[2].y));
}

TEST_CASE("co-op match: lives spent on respawning are gone, found ones first") {
    MatchSettings ms;
    ms.rules = coop_rules();
    ms.rules.coop_lives_per_player = true;
    ms.rules.coop_respawn = true;
    ms.players = 0b11;
    ms.team_lives = 5;
    ms.seed = 9;
    for (const bool cleared : {true, false}) {
        MatchState m = match_start(ms);
        CHECK(m.game.team_lives == 5);
        for (int t = 0; t < kCountdownTicks; ++t) match_step(m, ms, Inputs{});
        m.game.lives_won = 1;
        m.game.lives_spent = 3;
        for (Monster& mo : m.game.monsters) mo = Monster{};
        m.game.exit_shown = true;
        m.game.exit = {cell_of(m.game.players[0].x), cell_of(m.game.players[0].y)};
        if (!cleared)
            for (int i : {0, 1}) m.game.players[static_cast<std::size_t>(i)].state = PlayerState::Dead;
        for (int t = 0; t < 1 + kRoundOverTicks; ++t) match_step(m, ms, Inputs{});
        CHECK(m.lives == 5 + 1 - 3 - (cleared ? 0 : 2));  // two more bring the fallen team back
    }
}
