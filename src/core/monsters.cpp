#include "core/monsters.hpp"

#include <algorithm>

namespace md {

namespace {
// The original has 7 stages and a boss per world; we have 3 and a boss. Each
// of our stages takes the line-up of one original stage (named on the line)
// and a bonus from the original's stages of that part of the world.
// Stage 4 is the boss where we have one, else another original stage.
using I = Item;
constexpr StageSpec kStages[kWorlds][kStagesPerWorld] = {
    {   // 1 stone maze
        {I::Fire, {{{Bulb, 3}, {Pink, 1}}}},                                          // 1-2
        {I::Bomb, {{{Bulb, 2}, {Pink, 2}, {Spring, 1}}}},                             // 1-4
        {I::Speed, {{{Bulb, 2}, {Spring, 2}, {Sweeper, 1}, {Bear, 1}}}},              // 1-7
        {I::None, {{{Sweeper, 2}}}, Boss::Snake, 1},                                  // 1-8
    },
    {   // 2 rocks
        {I::Fire, {{{Croc, 2}, {Drop, 2}, {Spring, 2}}}},                             // 2-2
        {I::Invuln, {{{Croc, 2}, {Dragon, 1}, {Bear, 1}, {Drop, 1}}}},                // 2-4
        {I::Speed, {{{Sweeper, 1}, {Dragon, 1}, {Bear, 2}, {Spring, 2}, {Drop, 2}}}}, // 2-6
        {I::None, {{{Sweeper, 1}, {Dragon, 1}}}, Boss::Rabbit, 1},                    // 2-8
    },
    {   // 3 river
        {I::Kick, {{{Frog, 2}, {Bear, 1}, {Spring, 2}, {Dragon, 2}}}},                // 3-2
        {I::Bomb, {{{Frog, 1}, {Ghost, 2}, {Bear, 2}, {Spring, 1}}}},                 // 3-4
        {I::FlamePass, {{{Frog, 3}, {Dragon, 1}, {Bear, 1}, {Spring, 1}, {Ghost, 2}}}},  // 3-7
        {I::None, {{{Sweeper, 1}, {Dragon, 1}}}, Boss::Snake, 2},                     // 3-8
    },
    {   // 4 forest
        {I::Bomb, {{{Bear, 2}, {Smiley, 2}, {Spring, 2}, {Dragon, 1}}}},              // 4-1
        {I::Speed, {{{Bear, 3}, {Onion, 1}, {Spring, 2}, {Smiley, 2}, {Sweeper, 1}}}}, // 4-4
        {I::Fire, {{{Smiley, 1}, {Bear, 3}, {Onion, 3}, {Spring, 1}}}},               // 4-6
        {I::None, {{{Cyclops, 4}, {Sweeper, 2}}}, Boss::Cyclops, 1},                  // 4-8
    },
    {   // 5 mountains
        {I::Fire, {{{Fire, 2}, {Spring, 2}, {Penguin, 3}, {Bear, 1}}}},               // 5-2
        {I::Invuln, {{{Bear, 3}, {Dragon, 2}, {Fire, 3}}}},                           // 5-4
        {I::Bomb, {{{Bear, 3}, {Penguin, 4}, {Dragon, 1}, {Sweeper, 2}}}},            // 5-7
        {I::None, {{{Dragon, 1}, {Sweeper, 1}}}, Boss::Rabbit, 3},                    // 5-8
    },
    {   // 6 castle ground floor
        {I::Bomb, {{{Balloon, 3}, {Spring, 2}, {Bear, 3}, {Sleepy, 2}}}},             // 6-2
        {I::Fire, {{{Dragon, 1}, {Spring, 2}, {Sleepy, 1}, {Sweeper, 2}, {Balloon, 2}}}}, // 6-4
        {I::Kick, {{{Bear, 4}, {Spring, 3}, {Balloon, 1}, {Sleepy, 2}}}},             // 6-7
        {I::None, {{{Cyclops, 8}, {Sweeper, 2}}}, Boss::Cyclops, 3},                  // 6-8
    },
    {   // 7 castle first floor
        {I::Bomb, {{{Jaw, 2}, {Spring, 3}, {Bear, 3}, {Ninja, 1}, {Sweeper, 1}}}},    // 7-1
        {I::Kick, {{{Sweeper, 2}, {Bear, 4}, {Jaw, 3}, {Spring, 3}}}},                // 7-4 (as played)
        {I::Speed, {{{Spring, 3}, {Sweeper, 2}, {Ninja, 3}, {Jaw, 2}, {Bear, 5}}}},    // 7-6
        {I::None, {{{Devil, 4}}}, Boss::Devils, 0},                                   // 7-8
    },
    {   // 8 castle roof
        {I::Fire, {{{Sweeper, 3}, {Bear, 3}, {Drop, 2}, {Bulb, 2}, {Coin, 1}, {Spring, 1}}}},   // 8-2
        {I::Kick, {{{Sweeper, 3}, {Coin, 2}, {Drop, 2}, {Bear, 2}, {Dragon, 2}, {Spring, 2}}}}, // 8-4
        {I::Bomb, {{{Coin, 4}, {Bear, 2}, {Sweeper, 1}, {Drop, 3}, {Spring, 3}, {Bulb, 1}}}},   // 8-7
        {I::None, {{{Cyclops, 3}, {Devil, 2}}}, Boss::Final, 1},                                // ours: all of them
    },
};
}  // namespace

StageFloor stage_floor(int world, int stage) {
    StageFloor f;
    const int last = (std::clamp(world, 1, kWorlds) - 1) * kStagesPerWorld + std::clamp(stage, 1, kStagesPerWorld) - 1;
    for (int i = 0; i < last; ++i) {
        switch (kStages[i / kStagesPerWorld][i % kStagesPerWorld].bonus) {
            case Item::Fire: ++f.range; break;
            case Item::Bomb: ++f.bombs; break;
            case Item::Speed: ++f.speed_steps; break;
            default: break;
        }
    }
    return f;
}

const StageSpec& stage_spec(int world, int stage) {
    return kStages[std::clamp(world, 1, kWorlds) - 1][std::clamp(stage, 1, kStagesPerWorld) - 1];
}

}  // namespace md
