# Eight Fuses

A multiplayer bomber game for up to 8 players, local and over the network,
built as a remake of a 1992 DOS classic. See
[docs/architecture.md](docs/architecture.md).

**No original game data is included, and none may ever be added to this
repository.** The game needs the files of the original DOS game from your own
copy: it reads the graphics from its `GFX/` folder and the sound from
`DIGI.DAT`, `MUSIC.DAT` and `MUSIC`.

## Download and play

Every release on the [releases page](../../releases) has:

| System | File |
|---|---|
| Windows 10/11, 64-bit | `eightfuses-windows-x86_64.exe` |
| Linux, 64-bit, and the Steam Deck | `eightfuses-linux-x86_64` |

Put the file in a folder of its own and copy the original game's folder next to
it as `game-files/` (it holds `GFX/`, `DIGI.DAT`, `MUSIC.DAT`...). On Linux,
make the file executable (`chmod +x eightfuses-linux-x86_64`). The settings are
kept in the user's settings folder (`~/.local/share/eightfuses/` on Linux,
`%APPDATA%\eightfuses\` on Windows).

**Updates:** a released copy asks GitHub for the latest release when it starts.
If there is a newer one, the title screen shows UPDATE TO V... at the top;
choosing it downloads the new executable, checks it against the release's
`SHA256SUMS`, makes sure it starts and reports the right version, puts it in
place of the old one and restarts the game. Nothing is installed without
choosing UPDATE. The folder holding the game must be writable. `--no-update`
skips the check; builds made from source never update themselves.

### Steam Deck

1. In Desktop Mode, download `eightfuses-linux-x86_64` from the releases page
   into a folder of its own, e.g. `~/Games/EightFuses/`, and copy the original
   game's folder next to it as `game-files/`.
2. Right-click the file > Properties > Permissions > *Is executable*.
3. Right-click it > *Add to Steam*.
4. Back in Game Mode, start it from the library (Non-Steam). It runs full
   screen there (F11 toggles elsewhere; `--fullscreen` forces it).

The Deck's controls are a gamepad: A chooses (and makes the Deck player 1), B goes back,
Start pauses, and the address for network games is typed on an on-screen
keypad. More gamepads can join over Bluetooth or USB. Updates work as above
(Game Mode included).

## Build

Requires CMake 3.24+ and a C++20 compiler. SDL3, ENet, nlohmann/json and doctest
are taken from the system if installed, otherwise downloaded by CMake; ymfm
(AdLib emulation) is always downloaded.

```bash
cmake -S . -B build/cmake
cmake --build build/cmake -j
ctest --test-dir build/cmake
```

The files in `data/` (sprite map, rules, sounds) are built into the executable.
A `data/` folder next to the executable or in the current directory takes
precedence, file by file, so they can be edited without rebuilding; a
development build also finds the source tree's `data/`.

### Single-file build

`EIGHTFUSES_STATIC` links SDL3 (built from source, so it loads X11, Wayland and
the sound systems at run time), ENet and the C++ runtime into one executable:

```bash
cmake -S . -B build/static -DCMAKE_BUILD_TYPE=Release -DEIGHTFUSES_STATIC=ON -DEIGHTFUSES_BUILD_TESTS=OFF
cmake --build build/static -j
strip build/static/eightfuses
```

On Linux glibc stays dynamic: the result runs on systems with the same glibc
as the build machine or newer, so build releases on an old distribution (or in
the Steam Runtime "sniper" container). On Windows the same option gives a
single `.exe` with MSVC (static runtime) or MinGW (`-static`); it needs only
DLLs that come with Windows.

To build the Windows `.exe` on Linux (Ubuntu: `apt install mingw-w64`):

```bash
cmake -S . -B build/windows -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release -DEIGHTFUSES_STATIC=ON -DEIGHTFUSES_BUILD_TESTS=OFF
cmake --build build/windows -j
x86_64-w64-mingw32-strip build/windows/eightfuses.exe
```

The Windows build opens no console window; started from a terminal, it
prints its messages there, and startup errors also show a message box. It runs
under Wine too. Builds for both systems play the same game tick for tick, so
Windows and Linux players can meet over the network.

## Run

```bash
build/cmake/eightfuses --game-files /path/to/the/original/game
```

Without `--game-files` the game looks for a `game-files/` (or `dyna/`) folder in
the current directory and next to the executable, or uses the
`EIGHTFUSES_GAME_FILES` environment variable.

To give a Steam shortcut (Steam Deck) the game's icon, choose
`res/eightfuses.png` in the shortcut's properties. The icon and the title's
burning letters are drawn by `src/render/fuse_art.cpp`; after changing the icon
run the `make_icon` target (see `tools/make_icon.cpp`).

The game opens on the title screen: local game, host a network game, or join
one.

Menus are driven by W A S D (Space confirms), the arrows (Enter or Right Ctrl
confirms) or any gamepad (A confirms). Whichever of them picks the game on the
title screen plays as player 1. Everyone else at the same machine joins on the
setup screen (or, joining a network game, in the lobby) by pressing their bomb
button, and leaves with their leave button (see Controls); players are
numbered in the order they joined. A pad unplugged mid-match gets its player
back when it returns.

The setup menu explains the selected setting below the list. It picks the game (BATTLE or CO-OP) and sets game speed
(NORMAL is the original's pace, FAST a third quicker, monsters included), bomb
colour (all BLACK as in the original, or each player's OWN colour), wins needed,
world (or random), arena size (AUTO picks it from the players and, in co-op,
each stage's monsters, scrolling only when a crowded stage needs it; AUTO
NOSCROLL the same but never larger than the screen; AUTO LARGE twice the
room; or a fixed size, above 25x17 scrolling), time limit and what happens at time up (sudden
death or draw), power-up frequency and which power-ups are in
(the row of icons: left/right selects, the bomb button switches). Every player
who joined can drive it; choices are remembered. START BATTLE / START CO-OP (or
a gamepad's Start, from any row) begins the match, Back (player 1's B, or Esc)
returns to the title screen.

**Scrolling arenas:** an arena larger than the screen (up to 51x25) scrolls.
Each machine's view follows its own players; several players at one machine
share the view and cannot walk further apart than about one screen. Once all
of a machine's players are dead, their direction keys move the view to watch
the rest of the round. Monsters always start at least 8 cells from every
player.

In co-op, once every monster is beaten and the exit is still hidden, the top
bar shows a thermometer: the more of its four segments light up (blue,
yellow, orange, blinking red), the closer your nearest player is to it.

During a match, Esc or a gamepad's Start opens the pause menu (CONTINUE, or
quit the match). A local match stands still meanwhile; a network one runs on.

### Co-op

The team plays stage after stage against the original game's monsters, four
stages per world. Kill every monster, break bricks to find the exit, and step on
it. Once every monster is gone, bricks still hiding power-ups blink (as in the
original, between the brick and its first breaking frame): each stage has its bonus plus the random ones
POWER-UPS adds. They belong to the whole team: fire, bomb and speed raise
everyone's level for good (even through deaths; but if the whole team dies,
what it found in that stage is lost and the stage starts over), kick, shield and flame pass go to everyone (a
player who dies loses them), and an extra life adds a team life (one per player
with EACH DEATH, below). In co-op a shield lasts until it takes a hit, a flame
pass makes flames harmless, and a revive brings fallen teammates back (or gives
everyone a shield if nobody is down).
Starting at a later world gives the fire, bomb and speed of every stage before
it; after that, what the team misses stays missed.

The menu sets TEAM LIVES (0-9) and when one is LIFE LOST:

- **ALL DOWN** (default): if anyone reaches the end of a stage, the whole team
  plays the next one, the fallen included, for free. A life goes only when
  everyone falls; then the stage is played again by everyone. With no lives
  left, that is game over: with 0 lives, every stage must be survived by
  someone.
- **EACH DEATH**: each fallen player costs a life to come back next stage;
  without lives they sit out until the game ends.

RESPAWN (off by default) lets a fallen player come back during the stage:
once dead, press the bomb button to return beside a living teammate, on the
team's bombs, fire and speed and safe for 3 seconds. With ALL DOWN it takes
the chosen 10-60 seconds off the stage's time (free without a time limit);
with EACH DEATH it costs a team life. It takes someone still standing: when
the whole team is down, the stage is lost as usual. The player's panel shows
the price, or NO TIME / NO LIVES.

It also sets the start world and whether bombs hurt teammates (FRIENDLY FIRE). When the time runs out, extra
monsters come. Works locally and over the network; `--coop` selects it from the
command line.

### Sound

The original sound effects and AdLib music play through an emulated OPL2 chip.
Music and effect volumes are on the title screen. `--sound-test` opens a screen
that plays every effect and song and shows what each is used for. Which sound plays
when is set in `data/sounds.json`; most of it is identified against the original,
the round win and draw jingles are still guesses. Placing a bomb is silent, as in
the original.

### Network play

One player hosts, the others join. Every machine can have several local
players; the host's players come first, then each guest's, eight in total.
Only the host needs UDP port 7531 reachable (forward it on the router when
playing over the internet); change it with `--port`. Hosts also answer LAN
searches on UDP port 7532, so allow both through a firewall.

Everyone needs the same version of the game: the version and a fingerprint of
the game rules' code are shown in the title screen's corner (and by
`--version`), e.g. `0.1.0 FE7654E4`. A host turns away other versions, and the
LAN list marks them. The fingerprint changes by itself whenever the game's
simulation code changes; the version number comes from `CMakeLists.txt`.

- **Host:** title screen > HOST NETWORK GAME. The setup menu doubles as the
  lobby and shows who has joined. START BATTLE (or START CO-OP) begins for everyone; END MATCH FOR
  ALL in the pause menu brings everyone back to the lobby.
- **Join:** title screen > JOIN NETWORK GAME searches the local network and
  lists every game hosted there; pick one and press Enter. For a game over the
  internet, or one the search does not find, press down to DIRECT JOIN BY IP
  ADDRESS: it opens a dialog for the host's address (`host` or `host:port`);
  Enter or JOIN joins. On a Steam Deck the dialog brings up Steam's on-screen
  keyboard; with a gamepad elsewhere, a small keypad.
- How many players sit at each machine: whoever joined there (the one who
  chose the game, plus the others who pressed their bomb button).
- A guest leaving mid-match leaves their bombers standing idle; the host
  leaving ends the game.

Options: `--game-files PATH`, `--fullscreen`, `--no-update`, `--version`, `--players N`, `--speed normal|fast`, `--bomb-color black|own`, `--wins N`, `--world N` (0 = random), `--stage N` (co-op stage in the world, local only; 4 = boss), `--time SECONDS`,
`--demo` (random bots, skips the menu), `--host`, `--join ADDRESS[:PORT]`,
`--port N`, `--delay TICKS` (input delay, default 2), `--browse` (open the
join screen), `--sound-test`. `--players N` also seats N devices (gamepads first, then keyboard
layouts). For screenshot runs, `--press "TICK:KEY:TICKS,..."` holds keys (SDL
key names) at the given ticks.

Controls (four layouts can share one keyboard):

| Device | Move | Bomb | Joins | Leaves | Menus |
|---|---|---|---|---|---|
| K1 | W A S D | Space / Left Ctrl | Space | Q | yes |
| K2 | Arrow keys | Right Ctrl / Enter | Right Ctrl | Right Shift | yes |
| K3 | I J K L | O | O | U | no |
| K4 | Numpad 8 4 5 6 | Numpad 0 | Numpad 0 | Numpad Enter | no |
| Gamepad | D-pad / left stick | A / B | A | B | yes |

Player 1 does not leave (their Back goes to the title screen instead). In
menus Esc is Back and Enter confirms for everyone.

A match: countdown, round, round result, scoreboard (any bomb button continues),
until someone reaches the needed wins, then the champion screen.

Keys: `Esc` back (and pause in a match), `F11` fullscreen.

## Releases

Releases are built by GitHub Actions (`.github/workflows/release.yml`). To make
one, raise `VERSION` in `project(eightfuses VERSION ...)` in `CMakeLists.txt`,
commit, then tag and push:

```bash
git tag v0.2.0
git push origin v0.2.0
```

The workflow checks that the tag matches the version, builds and tests the
Linux executable on Ubuntu 22.04 (so it runs on that glibc and newer, SteamOS
included), cross-compiles the Windows one with MinGW-w64, and publishes both
with `SHA256SUMS` as a release; installed copies then offer the update. Every
push to `main` and every pull request is built and tested by
`.github/workflows/ci.yml`. A build updates itself only if CMake is given
`-DEIGHTFUSES_UPDATE_REPO=owner/repo` (the release workflow does that).

## Dev tools

`tools/` has Python scripts (Pillow) to decode the sheets to PNG, cut sprites
using `data/sprites.json`, and a browser-based sprite viewer.
