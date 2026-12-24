#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

#include "core/rules.hpp"

namespace md {

// How a kind of monster behaves. Part of the deterministic core: every peer
// uses this same table. The sprites for kind k are "monster_<name>" in
// data/sprites.json (sheet 04).
struct MonsterKind {
    const char* name;
    int speed;            // sub-pixels per tick (players start at 16)
    int hp;               // flame hits to kill
    int turn_permille;    // chance to pick a new direction at each cell centre
    int chase_permille;   // chance to head for the nearest player instead
    int reverse_permille; // chance to turn back at a cell centre
    bool through_bricks;
    int points;
};

// Indexes into kMonsterKinds. Our names come from the sprites; the original's
// (Czech) names are in the comments of kMonsterKinds.
enum MonsterId : std::uint8_t {
    Drop, Onion, Smiley, Frog, Ghost, Fire, Pink, Croc, Sweeper, Jaw,
    Bulb, Coin, Bear, Dragon, Spring, Penguin, Balloon, Sleepy, Ninja,
    Fluffy, Rabbit,  // boss stages: sprites on the world sheet, not sheet 04
    Cyclops, Giant, Devil,
};

// Speeds as observed in the original: slow 5, medium 10 (sweeper, bat, about
// half a player with a speed bonus), fast 16 (bear). Players start at 16.
// Behaviour and points from play notes and the original's list.
inline constexpr std::array<MonsterKind, 24> kMonsterKinds{{
    {"drop", 5, 1, 250, 0, 30, false, 400},       // kapka
    {"onion", 5, 1, 250, 0, 80, false, 400},      // sumec: turns back a bit more
    {"smiley", 5, 1, 250, 0, 30, false, 100},     // mince
    {"frog", 5, 1, 250, 0, 30, false, 100},       // ryba
    {"ghost", 5, 1, 250, 0, 30, false, 400},      // medúza
    {"fire", 5, 1, 250, 0, 30, false, 100},       // ohýnek
    {"pink", 5, 1, 250, 0, 20, false, 400},       // placka
    {"croc", 5, 1, 200, 0, 80, false, 100},       // krokodýl: turns back at random
    {"sweeper", 10, 1, 80, 0, 0, true, 1000},     // smeták: through bricks, never turns back
    {"jaw", 5, 1, 250, 0, 30, false, 100},        // had
    {"bulb", 5, 1, 0, 0, 0, false, 100},          // balónek: never turns unless it must
    {"coin", 10, 1, 80, 0, 150, true, 200},       // zlaťák: the time-up horde
    {"bear", 16, 1, 400, 500, 0, false, 2000},     // medvěd: hunts, turns round at bombs
    {"dragon", 10, 1, 80, 0, 0, true, 400},       // netopýr (a bat): like the sweeper
    {"spring", 5, 1, 250, 0, 30, false, 1000},    // žába
    {"penguin", 5, 1, 250, 0, 30, false, 400},    // tučňák
    {"balloon", 10, 1, 250, 0, 30, false, 400},   // káča (a spinning top)
    {"sleepy", 5, 1, 250, 0, 30, false, 100},     // duch
    {"ninja", 10, 1, 80, 0, 150, false, 400},     // želva (a turtle): turns back often
    {"fluffy", 5, 1, 250, 0, 60, false, 0},       // mozek: planted by the rabbit
    {"rabbit", 5, 3, 500, 0, 200, false, 10000},  // králík: boss, wanders, plants fluffies
    {"cyclops", 5, 2, 250, 0, 30, false, 1000},   // small cyclops: walks like medúza; purple, red, dead
    {"giant", 5, 5, 250, 0, 30, false, 10000},    // large cyclops: blue, green, yellow, red, red, dead
    {"devil", 5, 3, 250, 0, 30, false, 4000},     // čert: blue, yellow, red, dead; shielded half the time
}};

// Kinds drawn facing their direction of travel (sprites _up/_down/_left/_right).
inline constexpr bool monster_faces(int kind) {
    return kind == Dragon || kind == Penguin || kind == Balloon || kind == Sleepy || kind == Ninja;
}
// Kinds whose sprites are on the world's own sheet (rabbit: 07 and 10; cyclopes: 09 and 11).
inline constexpr bool monster_on_world_sheet(int kind) { return kind >= Fluffy; }
// Which world's sheet to draw a boss kind from: its own world's if it has the
// sprites, else its first home (the final stage borrows them all). Kind -1 is
// the snake.
inline constexpr int boss_sprite_world(int kind, int world) {
    int a = 1, b = 3;  // snake
    if (kind == Fluffy || kind == Rabbit) a = 2, b = 5;
    if (kind == Cyclops || kind == Giant) a = 4, b = 6;
    if (kind == Devil) a = 7, b = 7;
    return world == a || world == b ? world : a;
}
inline constexpr int kSnakeSprites = -1;

// How much room a monster takes when the arena is sized automatically: one,
// plus one if it is quick, one if it hunts, one per extra hit point. The
// rabbit also counts its fluffies.
inline constexpr int monster_room(int kind) {
    const MonsterKind& k = kMonsterKinds[static_cast<std::size_t>(kind)];
    return 1 + (k.speed >= 10) + (k.chase_permille > 0) + (k.hp - 1) + (kind == Rabbit ? 3 : 0);
}
inline constexpr int kSnakeRoom = 6;

// Bosses (the snake, rabbit, large cyclops and devils) take more hits in a
// bigger team: half as many again for every player after the first, rounded
// up (1 player x1, 2 x1.5, 3 x2 ... 8 x4.5).
inline constexpr int boss_hits(int one_player, int players) {
    return (one_player * (std::max(players, 1) + 1) + 1) / 2;
}
inline constexpr bool hits_scale_with_team(int kind) { return kind == Rabbit || kind == Giant || kind == Devil; }

inline constexpr int kStagesPerWorld = 4;  // the last one will be the boss
inline constexpr int kWorlds = 8;
inline constexpr int kStageGroups = 6;

struct MonsterGroup {
    std::uint8_t kind = 0;
    std::uint8_t count = 0;  // 0 ends the list
};

enum class Boss : std::uint8_t { None, Snake, Rabbit, Cyclops, Devils, Final };

// One co-op stage: who lives there and the power-up each player finds first.
// A boss stage has no bricks; its exit appears once everything is dead.
struct StageSpec {
    Item bonus = Item::None;
    std::array<MonsterGroup, kStageGroups> groups{};
    Boss boss = Boss::None;
    int boss_count = 0;
};

// The snake: parts follow the head cell by cell. Each hit colours parts from
// the tail, first yellow, then violet; once all are violet the next hit kills
// it. Bigger teams face a longer snake that colours one part per hit.
inline constexpr int kSnakeSpeed = 10;          // about half a player with the stage's speed bonus
inline constexpr int kSnakeTurnPermille = 250;
inline constexpr int kSnakeChasePermille = 600;
inline constexpr int kSnakePoints = 10000;
inline constexpr int kMaxSnakeParts = 10;
inline constexpr int kMaxSnakes = 2;
inline constexpr int snake_parts(int players) { return players >= 6 ? 10 : players >= 4 ? 8 : 6; }
inline constexpr int kSnakeHits = 6;  // for one player: hits until all violet (the next one kills)

// The rabbit: blue, yellow, red, dead. It plants a fluffy on the cell it
// passes whenever the stage has fewer than its share, without slowing down. Fluffies
// can be killed and kill on touch while still being born.
inline constexpr int kRabbitFluffies = 8;          // at once, however many rabbits
inline constexpr int kFluffyBirthTicks = 60;

// The cyclopes: a boss stage of small ones (the groups) and large ones
// (boss_count giants). Both just wander; the large one takes five hits.

// The devils: a boss stage of devils only (the groups; boss_count unused).
// Each has a force field 1.5 s on, 1.5 s off, all in step as in the original;
// shielded, flames don't hurt it (touching it still kills).
inline constexpr int kDevilShieldTicks = 90;
inline constexpr bool devil_shielded(int kind, int shield) {
    return kind == Devil && shield % (2 * kDevilShieldTicks) < kDevilShieldTicks;
}

// The final stage (8-4), our own instead of the original's five Dynas: the
// groups (small cyclopes and devils) plus boss_count snakes and a giant.

const StageSpec& stage_spec(int world, int stage);  // world 1-8, stage 1-4

// Like the original's passwords: everyone starts a stage with at least the
// fire, bomb and speed bonuses of every stage before it (extra steps over the
// rules' start values). Other power-ups are lost on death.
struct StageFloor {
    int bombs = 0, range = 0, speed_steps = 0;
};
StageFloor stage_floor(int world, int stage);

inline constexpr int kHurryKind = Coin;  // what comes when time runs out
inline constexpr int kMonsterStartDist = 8;  // monsters start this many cells from every player (if there is room)
inline constexpr int kHurryCount = 6;

// Bombing the open exit lets out a few bats, as in the original.
inline constexpr int kExitKind = Dragon;
inline constexpr int kExitCount = 3;

}  // namespace md
