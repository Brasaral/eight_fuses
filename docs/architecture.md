# Eight Fuses — architecture

A multiplayer-only remake of a 1992 DOS bomber game, for Windows, Linux and the Steam Deck.
Up to **8 players**, any mix of local (shared keyboard / gamepads) and network players.
The game ships no original assets: each player points it at their own copy of the game.

## Stack

- C++20, CMake (MSVC / MinGW on Windows, GCC / Clang on Linux)
- SDL3: window, rendering, input, gamepads, audio output
- ymfm (BSD-3-Clause): YM3812 (OPL2) emulation for the AdLib music
- nlohmann/json (sprite map, rules), doctest (tests)
- ENet (reliable + unreliable UDP) for networking
- Dependencies come from the system if present, otherwise CMake FetchContent

## Layout

```
src/core/     deterministic simulation, no SDL, no floats, no I/O
src/assets/   IFF ILBM decoder, sprites.json, palette swaps -> textures
src/render/   draws a GameState at native resolution, integer-scaled
src/input/    keyboards / gamepads -> seats (who joined) -> per-player input bits;
              menu buttons (confirm, back, start) beside the game's bits
src/net/      sessions, input exchange, rollback
src/audio/    AdLib (CMF) and MOD players, mixer; no SDL
src/app/      menus, lobby, match flow, results
tests/        core tests, determinism tests (replay -> same checksum)
data/         sprites.json, rules.json (shared by game and tools)
tools/        Python dev tools (decoder, sprite extraction, viewer)
```

## Simulation (src/core)

The core is the contract that makes network play work:

- `GameState step(const GameState&, const Input inputs[8])` at a fixed **60 ticks/s**.
- Input per player per tick is a few bits: up, down, left, right, bomb, (action).
- The bomb button drops a bomb when pressed. Held, it drops the next one only
  after a whole tile walked since the last (`Player::held_walk`): a trail has
  one bomb per cell, and a short press across a cell boundary drops one.
- **Integer math only.** Positions are fixed-point (1/16 px). No floats, no
  `std::unordered_map` iteration order, no uninitialised memory, no time or
  platform calls inside the core.
- Randomness from a seeded PRNG stored *in* the state (brick drops, curse picks).
- `GameState` is a plain value type: cheap to copy (rollback snapshots) and
  hashable (desync detection).
- Rules from `data/rules.json` are loaded on the host and converted to
  fixed-point; the host sends them to every peer with the match start.

### Co-op (Rules::mode == Coop)

The same `step()` with monsters in the state, so rollback and network play
work unchanged.

- `new_stage()` builds a stage: the arena, the exit under a random brick, and
  the line-up from the stage table (`stage_spec()` in `core/monsters.cpp`)
  plus one more monster per two players, at least 8 cells (`kMonsterStartDist`, along x or y, whichever is more) from
  every player's spawn. Each of our 3 normal stages per world takes the
  line-up of one of the original's 7 (noted per line) and a bonus, always
  hidden under one of its bricks. Stage 4 is a boss.
- **Team power-ups** (`Loadout`, `GameState::boost`, `MatchState::carry`):
  fire, bomb and speed raise the team's level and every living player's at
  once, and are not lost when a player dies. If the whole team dies, the
  levels and lives found in that stage are lost and the stage is replayed from
  the levels it started with (no farming power-ups by dying). Kick, the shield and
  the flame pass go to every living player, kept into the next stage by those
  who survive. The **shield** (`Player::shield`, `Item::Invuln` in co-op) has
  no timer: it takes one hit (`hit_player`) and then gives
  `kShieldGraceTicks` of invulnerability; it does not stack. The **flame
  pass** (co-op only) makes flames harmless until the player dies; with
  friendly fire off it never appears and a stage's flame pass is a shield. A
  **revive** (co-op only, random extra) brings the fallen back beside whoever
  took it (`revive_fallen`, `kReviveTicks` of invulnerability); with nobody
  down it is a shield for everyone. An extra life
  (co-op only, `Item::Life`) adds one team life, or one per player with lives
  per player (`Rules::coop_lives_per_player`). A curse
  stays personal. Starting at a later world gives the fire, bomb and speed
  bonuses of all stages before it (`stage_floor()`); after that, a missed
  power-up stays missed.
- **Co-op player values** (`coop` in `data/rules.json`): flames start at
  length 1 and a speed bonus is half the battle one; set in
  `MenuModel::to_settings`, so the network only sees the resulting rules.
- **Hidden power-ups**: the stage's bonus plus `Rules::coop_extra_items`
  random ones (the menu's POWER-UPS), under bricks that blink as in the
  original once every monster is gone (the brick alternates with the first
  frame of its breaking animation) (no random drops in co-op). Anyone can pick them up or burn them.
  (`CellState::owner`, for personal power-ups, is unused since the team pool.)
- **Monsters** (`core/monsters.hpp`, `kMonsterKinds`): speed, hit points, how
  often they turn, chase the nearest player or turn back, whether they pass
  through bricks, points. They walk cell centre lines and choose a direction
  at each centre; they turn round when a bomb closes the cell ahead, do not
  block each other or players, and stop kicked bombs. A flame on a monster's cell takes one hit point (then a second
  of invulnerability); touching a living monster kills a player unless shielded.
- **Friendly fire** (`Rules::friendly_fire`): off means flames never hurt
  players in co-op.
- **Exit**: shown when its brick breaks. The stage is cleared when every monster
  is gone and a living player stands on it. It is dark blue, and shimmers between two blues (a palette swap of sheet
  01's index 33) once every monster is gone. A flame on the open exit lets
  out three bats (`kExitCount`) when the flame goes out.
- **Exit meter** (`App::exit_warmth`, render only): in co-op, once every
  monster is beaten and the exit is still under its brick, the top bar shows
  a thermometer: four segments (blue, yellow, orange, red; the red one
  blinks), lit up by walking distance from this machine's nearest living
  player: over 13, up to 13, 7, 3 cells (from anyone standing if they are
  all down). No text and no direction.
- **Time up**: no sudden death; six fast coins (zlaťáky) that pass through
  bricks arrive once ("HURRY UP!").
- **Match** (`match.cpp`): four stages per world (`kStagesPerWorld`; the fourth
  is meant to become the boss), 32 in all, starting at the menu's world. After a stage, the team keeps its power-up levels and the lives it found,
  survivors their kick. Lives (`Rules::coop_lives_per_player`, menu LIFE LOST):
  by default (ALL DOWN) one survivor brings the whole team into the next stage
  and a life goes only when everyone falls; with EACH DEATH each fallen player
  returns for one team life, and with none left they are out. A team wiped out
  (with a life to spend) retries the same stage, without what it found there. Game over when nobody is left, victory
  after stage 8-4. Score adds up the monsters' points.
- **Respawn** (`Rules::coop_respawn`, menu RESPAWN, `respawn_step`): a fresh
  press of the bomb button brings a dead player back (`bring_back`, shared
  with the revive power-up) beside a living teammate, one at the same machine
  first because of the leash. It costs `coop_respawn_ticks` of
  `GameState::time_left`, which must be more than that, or with
  `coop_lives_per_player` a team life: `GameState::lives_spent`, settled with
  `MatchState::lives` in `after_stage`, lives found in the stage first. With
  nobody standing the stage is over, respawning or not. `respawn_state` says
  whether it is possible; `--respawn SECONDS` sets it from the command line.
- Monster names in code come from the sprites; the original's Czech names
  are in `kMonsterKinds`' comments. The user identified every sprite group on
  sheet 04 and its behaviour by playing the original (December 2026):
  - slow cannon fodder (speed 5, turns sometimes, turns back now and then):
    balónek = bulb (never turns by itself), placka = pink, žába = spring,
    kapka = drop, ryba = frog, medúza = ghost, mince = smiley, sumec = onion
    (turns back a bit more), ohýnek = fire, tučňák = penguin, duch = sleepy
    (cell 137 too), had = jaw, krokodýl = croc (turns back at random).
  - medium (10, about half a player with the stage's speed bonus): smeták = sweeper (through
    bricks, rarely turns, never turns back, blocked by bombs), netopýr =
    "dragon" sprite, really a bat (like the sweeper; passing bricks is a
    guess), káča = balloon sprite, a spinning top, želva = ninja sprite, a
    turtle (rarely turns, turns back often), zlaťák = coin (like the sweeper
    but turns back often; the time-up horde).
  - fast (16): medvěd = bear, hunts players; turns round at a bomb (in the
    original it pushes at it until it goes off, which made bears too easy).
  - Every regular monster dies to one flame. Every death ends with the
    shared puff (cells 4-6). Not placed yet: cells 0-3 and 175-176.
- **Snake boss** (stage 4 of worlds 1 and 3; `Snake` in `GameState`, sprites
  `snake_*` on the world sheets 06 and 08): an open arena, the exit in the
  middle appears once everything is dead. The head walks like a monster
  (chases 60%, speed 10, never back over its neck) and each part follows the
  head's trail cell by cell (`tx/ty`, `prog`). A flame on any part is one hit
  (then a second of blinking); hits colour parts from the tail, yellow then
  violet; once all are violet the next hit kills it (10000 points). 6 parts
  for 1-3 players, 8 for 4-5, 10 for 6-8; all violet after `boss_hits(6)`
  hits (6 for one player, 9 for two ... 27 for eight), plus the killing one.
  Escorts get one more per two players beyond the first. Which sprite cell
  is which direction is our reading of the sheet.
- **Rabbit boss** (stage 4 of worlds 2 and 5, one and three rabbits; kinds
  `Rabbit` and `Fluffy`, sprites on world sheets 07 and 10): slow, wanders and
  turns back often; blue, yellow, red, dead: 3 hits for one player, more for a
  team (`boss_hits`, colour by share of hits taken). Whenever it reaches a free
  cell without a fluffy and the stage has fewer than 8 (however many rabbits), it plants one
  there without slowing down. A fluffy is born over a second
  standing still; it kills on touch and dies to flames even then, and then
  wanders like a croc. Escorts: sweeper and bat.
- **Cyclops boss** (stage 4 of worlds 4 and 6; kinds `Cyclops` (small) and
  `Giant` (large), sprites on world sheets 09 and 11): 4 small + 1 large + 2
  sweepers, and 8 small + 3 large + 2 sweepers. Both wander slowly like the
  medúza. Small: purple, red, dead (one view for every direction). Large:
  blue, green, yellow, red, red, dead, drawn facing its way (3 frames each:
  down, right, up, left) and 24 px tall. The large one's hits grow with the
  team (`boss_hits`); the small ones always take two.
- **Boss hits for a team** (`boss_hits` in monsters.hpp): the snake, the
  rabbit, the large cyclops and the devils (also on 8-4) take half as many
  hits again for every player after the first, rounded up: x1.5 for two, x2
  for three, x4.5 for eight. Colours change at the same share of hits taken
  as with one player.
- **Devils boss** (stage 4 of world 7; kind `Devil`, sprites on sheet 12):
  four devils (one more per two players beyond the first), slow wanderers,
  blue, yellow, red, dead (3 hits for one player, `boss_hits` for a team). Each has a force field 1.5 s on and 1.5 s off
  (`Monster::shield`, all in step as in the original);
  shielded, flames don't hurt it. The field's two frames swap every 3 ticks
  and are drawn over everything. While hit it shows the open-mouth frame of
  the colour it had; the death starts with the red one.
- **Final stage** (8-4, our own instead of the five Dynas): a snake, a large
  cyclops, 3 small cyclopes and 2 devils, plus one small cyclops or devil
  per two players beyond the first. Boss sprites come from their own world's
  sheet when the stage has none of them (`boss_sprite_world`).
- **Bosses in the original** (world x-8), to build:
  - 1-8 a six-part snake ("drak") + 2 sweepers; 3-8 two snakes + sweeper + bat.
    Ours: parts change colour from the tail, yellow then violet, then the next
    hit kills it; more parts and hits for bigger teams.
  - 2-8 a rabbit that plants up to 8 fluffies ("mozky", croc-like) and
    replants; ~4 hits, changes colour; + sweeper + bat. 5-8 three rabbits.
    Sprites on sheet 07 (5 birth, 3 walk, 7 death; rabbit 4 frames a colour).
  - 4-8 4 small + 1 large cyclops + 2 sweepers; 6-8 8 small + 3 large. They
    walk like cannon fodder; small: purple, red, dead; large: blue, green,
    yellow, red (two hits), dead.
  - 7-8 four devils: cannon fodder walking, force field 1.5 s on / 1.5 s off
    (invulnerable, flickering blue/white, drawn over walls); blue, yellow,
    red, dead.
  - 8-8 five Dynas: the black one is shielded until the others die; the
    others walk at medium speed, turn rarely, take two hits, then turn into
    an invulnerable fiery blob (fast, through bombs) for 9 s, then back for
    9 s. Too confusing with many players: needs a design of our own.
- Not yet: score pop-ups.

## Networking (src/net)

**Rollback netcode over a host relay** (implemented, milestone 5).

- `rollback.*`: transport-free rollback for one match. Each slot's inputs go
  into a 256-tick ring; missing ones are predicted by repeating the slot's last
  confirmed input. A late input that differs from what was used marks a
  rollback: the next `advance()`/`resolve()` restores the snapshot of that tick
  and re-simulates to the present. The simulation may run at most
  `kMaxPrediction` (15) ticks past the last fully confirmed tick, then stalls.
- `protocol.*`: little-endian wire format. Channel 0 (reliable): Hello,
  Welcome, Reject, Lobby, SetLocal, Start, Hash, Desync, PeerLeft, Abort.
  Channel 1 (unreliable): Inputs.
- `discovery.*`: finding games on the LAN, outside ENet. A browser broadcasts
  a LanQuery to UDP 7532 (`kDiscoveryPort`) every second, and also sends it to
  127.0.0.1. Every hosting `Session` listens there (SO_REUSEADDR, so several
  hosts can share one machine) and answers with a LanReply: magic, protocol
  version, a random per-session id, game port, players, whether a match is
  running, and the machine's name. Magic, version, id and port stay first in
  every future version, so an incompatible game is still listed. Answers are
  merged by id and forgotten after 3.5 s of silence.
- `session.*`: ENet host or client.
  - The host is peer 0; clients get ids 1-7 on Hello (protocol version,
    game version and the fingerprint of src/core checked, "GAME IS FULL"
    past 8 machines). The fingerprint is a hash of the core's sources made at
    build time (`cmake/version.cmake`, line endings ignored), so builds that
    could drift apart never meet. Clients may join a lobby while a
    match is running and wait for the next one.
  - Slots go to the host's local players first, then each client's in id order.
  - Start carries the full `MatchSettings` (every rule, seed, world) and the
    slot owners, so a client's own `rules.json` never matters.
  - Inputs: every tick each machine sends every input the other side has not
    acknowledged yet (up to 64 ticks per stream), with acks for what it has
    received. Losses are covered by the next packet; no resends needed. The
    host relays each peer's stream to all others.
  - Local inputs take effect `input_delay` ticks later (default 2, `--delay`).
  - Time sync: a client compares its frame with the host's (from Inputs,
    corrected by half the round trip) and skips or doubles a tick now and then
    to stay on the host's clock.
  - Desync check: every 30 ticks, once all inputs before it are confirmed, each
    client sends the state hash to the host; a mismatch is broadcast and shown
    in the HUD.
  - A client leaving mid-match: the host fills its slots with idle input from
    where its stream ended and relays that, so everyone stays in sync. The host
    leaving ends the game for everyone.
  - A machine leaves the match screen only when `Finished` is reached at a
    confirmed tick, and keeps the finished match ticking in the background so
    slower peers still get their inputs relayed.
- Default port **7531** (UDP); only the host needs it reachable.
- Not done yet: NAT punch-through, a headless relay server, spectators,
  replays (a replay is just settings + inputs), adaptive input delay.

## Assets (src/assets)

- The player puts their copy of the original game next to the executable as `game-files/` (or passes `--game-files`); the game decodes
  `GFX/*.IMG` (IFF ILBM, first 16 bytes masked) in memory. Nothing is copied
  out of that folder.
- Sprite coordinates come from `data/sprites.json`.
- **Player colours by palette swap.** Each bomber in sheet 02 uses its own block
  of ~11 palette entries (white bomber: 244-254: outline, face, suit, body,
  accents). All 8 players use the white bomber's 20 frames, and the body/suit/
  accent entries are replaced per player. This gives 8 colours with identical
  animation sets (including death frames, which the sheet 14 black bomber lacks).
- Tilesets: one per world (sheets 06-13), all sharing one layout.

## Sound (src/assets/sound_files, src/audio, src/app/sound)

Read from the player's own copy, like the graphics:

- `DIGI.DAT`: five Creative Voice Files back to back (8-bit, 20 kHz): the effects.
- `MUSIC.DAT`: fifteen Creative Music Files back to back: the AdLib soundtrack.
  Played on an emulated YM3812 (ymfm) the way Creative's SBFMDRV drives it:
  MIDI channel n is OPL channel n, rhythm mode puts channels 11-15 on the five
  percussion voices. The songs only use note on/off, program change and the
  rhythm-mode controller.
- `MUSIC`: one 4-channel ProTracker module (no effects used).

`data/sounds.json` maps game events to effects and screens/phases to music
(battle music takes the next entry of its list each round). Sound effects come
from comparing consecutive displayed match states (new bomb, bomb gone, player
starts dying, stat went up), so the simulation stays free of audio; a rollback
can occasionally repeat or drop a sound, never change the game. The title
screen has music/effect volumes; `--sound-test` opens a sound test that lists
every effect and song with what it is used for.

## Screen and arena

- **Native resolution 640x360 (16:9)**, 16 px tiles. Integer
  scales: x2 720p, x3 1080p, x4 1440p, x6 4K. Other window sizes: largest
  integer scale with letterbox, optional non-integer "fill" mode.
- Layout: timer bar on top, arena centred, 4 player panels on each side.
- Arena size is per match (AUTO: per round, and per co-op stage), odd dimensions so hard blocks sit on even cells.
  The view between the player panels is 27x20 tiles (432x320 px,
  `kViewCellsW/H`): up to 25x17 the arena fits with its border and is
  centred; larger ones (up to 51x25, wider than tall) scroll.
- **Scrolling** (`ArenaLayout::following`, `App::update_camera`; render only,
  not part of the game state): each machine's camera follows the middle of its
  own living players, smoothed, and stops where the border meets the view's
  edge. When none of them is alive (waiting for the round or stage to end),
  their direction keys move the camera to watch the others.
- **Leash** (`within_leash` in the core, so every machine plays it the same):
  players at one machine (`Rules::machine`, the slot owners the host sends
  with the settings; all 0 in a local game) may not get further apart than
  21x13 cells between their centres on an axis where the arena scrolls; a
  step that would is undone (walking back towards the others always works).
  Dead players do not count.
- Spawns: on an arena that fits, the 4 corners, then the 4 edge midpoints
  (players 5-8). On a scrolling one (`start_cells`), the players of each
  machine start at the corners and edges of a leash-sized box, the first
  machine's box in the top-left corner, the next ones at the next spawn
  points; in co-op the whole team shares one box. Cells next to each spawn
  are kept free of bricks.

## Match settings (chosen by the host in the lobby)

Sent to every peer with the match setup; defaults in `data/rules.json`
(`match` section).

- Arena size (playfield width x height, odd numbers, up to 51x25), AUTO
  NOSCROLL (`ArenaParams::auto_fit`: like AUTO but only the sizes that fit
  the screen), AUTO LARGE (`ArenaParams::auto_large`: like AUTO with twice
  the room, `kLargeRoomPercent`), or AUTO
  (`ArenaParams::auto_size`, the default): the core picks the smallest of
  `kArenaSizes` with enough open cells (`sized_for`): in battle 40 per player
  (`kRoomPerPlayer`); in co-op 32 per player (`kCoopRoomPerPlayer`) and 10 per
  unit of monster weight
  (`kRoomPerMonster`, `monster_room`: one, plus one if quick, one if it hunts,
  one per extra hit point; a snake counts 6), tuned after play. Worked out from the players and
  the stage alone, so every machine gets the same size. One player stays on
  13x11 almost everywhere; bigger teams and later worlds grow it.
- Which power-ups are enabled
- Power-up frequency (brick drop chance)
- Time limit per round
- Game speed (`Rules::speed_percent`): NORMAL 75 (the original's pace: 13
  cells in about 4.6 s without a speed bonus), FAST 100. It scales every walking
  speed, players, monsters, the snake and kicked bombs, rounded per tick
  (`Rules::scaled`); timers (fuses, flames) stay as they are.
- Bomb colour (`MatchSettings::own_bomb_colors`, display only, outside the
  simulation): all black, or each player's bombs in their body colour. The
  bomb's palette indices on the world sheets are in sprites.json
  (`player_palette.bomb`); `bomb_palette()` builds one palette per world sheet
  and player, drawn with the key `b<sheet>_<slot>`.
- World (tileset), number of wins needed

## Open questions

- ~~Default arena size per player count~~ decided: AUTO (see Match settings).
- ~~What happens when the time limit runs out~~ decided: sudden death. Hard
  blocks fill the arena in a clockwise spiral from the outside in (one every
  0.15 s), crushing anyone underneath, shield or not. Can be switched to "draw"
  in the menu.

## Next steps (wanted)

- **Co-op, next steps**: a boss on each world's fourth stage (one player is best
  on the smallest arena, which AUTO picks): snake, rabbit and
  cyclopes, devils and the final stage are done; next tuning with real teams.
- **Signed updates**: releases are checked with SHA256SUMS from the same
  release (over HTTPS), which catches damaged downloads but trusts the GitHub
  account. Signing SHA256SUMS with a key whose public half is built into the
  game would also cover a compromised account.

## Local players (src/input)

- Menus read W A S D, the arrows and every gamepad (I J K L and the numpad only
  play); `LocalInput` remembers which of them acted last.
- Picking a game on the title screen seats that device alone as player 1
  (`seat_only`); there is no separate join screen. On the setup screen and in
  the network lobby any other device joins with its bomb button and leaves
  with its leave button (`App::seat_tick`); a guest's count goes to the host
  as it changes (`Session::set_local_players`). There, only seated devices
  steer the menu, and only player 1's gamepad B is Back.
- A joining press is not also a menu confirm (`menu_prev` is reset).
- Seats are not remembered between runs: whoever picks the game is player 1.

## Releases and updates

- **Repository:** github.com/Brasaral/eight_fuses. Code only: `.gitignore`
  keeps out the original game's files (by folder and by file type) and
  `build/`, where screenshots and decoded sprites go.
- **CI** (`.github/workflows/ci.yml`): every push and pull request builds the
  single-file Linux executable with the tests and cross-compiles Windows.
- **Release** (`.github/workflows/release.yml`), on a tag `v<version>` matching
  CMake's project version: Linux is built on Ubuntu 22.04 (glibc 2.35, so it
  runs there and on anything newer, SteamOS included) with SDL3, ENet and the
  C++ runtime linked in; Windows with MinGW-w64 `-static`. Published as
  `eightfuses-linux-x86_64`, `eightfuses-windows-x86_64.exe` and `SHA256SUMS`.
- **Updater** (`src/update/` without SDL, `src/app/updater.cpp`): compiled in
  only when CMake has `EIGHTFUSES_UPDATE_REPO`. At start a thread fetches
  `api.github.com/repos/<repo>/releases/latest` (WinHTTP on Windows, the
  system's `curl` on Linux); a newer plain `x.y.z` tag puts UPDATE TO V... on
  the title screen. Choosing it downloads the platform's file next to the
  executable (`.new`), checks its SHA-256 against SHA256SUMS, runs it with
  `--expect-version x.y.z` (exit 0 only if it is that version, before any
  window opens), then replaces the executable (Linux: rename over it; Windows:
  the running file is renamed to `.old` first and removed at the next start)
  and starts it with the same arguments. Any failure leaves the old version in
  place and shows why.
- **Steam Deck:** the Linux file, added to Steam as a non-Steam game. Steam sets
  `SteamDeck=1`, which makes the game start full screen. Everything can be
  driven by the Deck's controls (see Local players).

## Future ideas

Not planned yet; noted so the design leaves room for them.

- Scrolling arenas, next steps: arrows at the view's edge pointing to
  teammates and the revealed exit off screen; a minimap; quieter sounds far
  away; time limits growing with the arena.
- Computer-controlled bombers: wanted less than co-op; they would have to be
  deterministic like monsters.
