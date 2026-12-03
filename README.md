<h1 align="center">SkyRoads Definitive</h1>

<p align="center"><b>The same roads. A whole new way to play.</b></p>

<p align="center">
A native port of <b>SkyRoads</b> (Bluemoon Interactive, 1993) that plays the original game exactly as it played,<br>
in its own 320x200 picture or in a smooth widescreen 3D view, with a game library,<br>
replays, ghosts, map packs and a track editor around it.
</p>

<p align="center">
  <a href="https://github.com/missingno7/skyroads_definitive/actions/workflows/ci.yml"><img src="https://github.com/missingno7/skyroads_definitive/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-3fd0ff" alt="Platforms: Windows and Linux">
  <a href="LICENSE"><img src="https://img.shields.io/badge/licence-MIT%20%2B%20original%20rights%20reserved-ff3fa4" alt="Licence: MIT, original rights reserved"></a>
</p>

<p align="center">
  <img src="docs/media/gameplay.gif" width="100%" alt="Road 2 in the 3D view, widescreen: the ship jumps between platforms while a see-through ghost of a faster run pulls ahead, and the timer shows the gap to it">
</p>

<p align="center"><sub>Road 2 in the 3D view, racing a ghost. The see-through ship is a faster run; the number beside the timer is the gap to it.</sub></p>

SkyRoads Definitive is an unofficial fan port. It contains no SkyRoads game
data: you give it your own copy of the game, which it only reads.

## Download

**The first release, 0.1.0, is being prepared and is not published yet.**
When it is, these will be on the
[releases page](https://github.com/missingno7/skyroads_definitive/releases):

| | |
|---|---|
| **Windows** x64 | `SkyRoadsDefinitive-0.1.0-windows-x64.zip` |
| **Linux** x86-64 | `SkyRoadsDefinitive-0.1.0-linux-x86_64.tar.gz` |

Until then the game can be [built from source](#build-from-source).

1. Unpack it anywhere and start `skyroads.exe` (Windows) or `./skyroads`
   (Linux). There is nothing to install.
2. Get SkyRoads. Bluemoon offers the game as freeware on its
   [official page](http://www.bluemoon.ee/history/skyroads/).
3. Drop the game's folder or its ZIP onto the window, or copy it into the
   `games` folder beside the program. It appears in the library, ready to
   play.

- **Windows:** 64-bit, with a graphics card that supports Direct3D 11. It is
  tested on Windows 11; Windows 10 has not been tested yet. The program is
  not signed, so Windows SmartScreen may ask once.
- **Linux:** x86-64 with glibc 2.39 or newer (Ubuntu 24.04, Fedora 40,
  Debian 13) and OpenGL ES 3 from Mesa or a vendor driver. This is the first
  Linux build, and so far it has only been run under WSLg, not on a Linux
  desktop: expect rough edges and please report them.

## Two views of the same game

<p align="center">
  <img src="docs/media/enhanced.png" width="100%" alt="The 3D view on road 10: the ship in mid-jump between red and green platforms, in widescreen">
</p>

**The 3D view** draws the road as real geometry at your window's size and
your display's refresh rate, in widescreen if you like, with the same lens as
the original. Movement is smooth between the game's ticks. An optional CRT
effect adds scanlines.

<p align="center">
  <img src="docs/media/faithful.png" width="100%" alt="The original 320x200 picture on road 6, scaled up without smoothing">
</p>

**The original picture** is the game's own 320x200 image, pixel for pixel,
scaled up cleanly.

Whichever you choose, the game underneath is the same: the original's
fixed-point physics at the original's 36 ticks a second. The view never
changes how the game plays, and you can switch at any time from the settings
(F1).

## A library for every edition

<p align="center">
  <img src="docs/media/library.png" width="100%" alt="The library: a card for each edition found, with its title screen and how many roads are finished">
</p>

Drop in as many copies as you have. Each is recognised and gets its own card,
progress and records:

| Edition | Languages |
|---|---|
| SkyRoads, 1993 release and 1994 full release | English, French, German |
| SkyRoads Xmas Special | English, German |
| Shareware demo, Sony bundle demos | English, German |
| Cosmonaut 2, the 1992 beta | English |

Game data that is valid but not one of these still plays. Folders and ZIP
files both work.

<p align="center">
  <img src="docs/media/roads.png" width="100%" alt="A game's road select: all thirty roads by world with best times, and a live 3D preview of the selected road">
</p>

Every road shows a live preview, your best time and how often you finished
it. Play any road directly, or start the original game from its intro, with
its own menus and road select.

## Replays, records and ghosts

Every run is recorded. From the library you can

- **watch a replay**, with seeking, single steps and speed control,
- **race your best run as a ghost**: a see-through ship on the road with you,
  and a timer that shows how far ahead or behind you are (the clip at the top
  shows one),
- keep the runs you like; the best of each road is kept for you.

A replay stores only the controls. It is replayed by running the game again,
and is checked to reproduce before it is shown. The ghost is drawn in the 3D
view.

## Map packs and a track editor

<p align="center">
  <img src="docs/media/editor.png" width="100%" alt="The track editor: the road in the game's 3D view, with tools, structures and colours on the left and a top-down view and the map's settings on the right">
</p>

Build your own roads in the game's own 3D view or from above: structures,
tunnels, colours, the special surfaces, gravity, fuel and oxygen, with undo,
copy and paste, and a playtest one key away. The editor checks a map against
the original's limits as you work.

Maps live in **packs**: your own collections, each map with its world and
background. Copy roads from any game into a pack to start from, share a pack
as a ZIP, or export one as a `ROADS.LZS` for the original DOS game when its
maps stay within the original's limits.

## Controls and platforms

| | |
|---|---|
| Arrow keys, Space | steer, speed up, slow down, jump |
| Esc | pause on a road, back elsewhere |
| F1 or S | settings |
| Alt+Enter or F11 | window or fullscreen |
| Enter, R, E, M or right-click | in the library: play, watch the best run, edit or copy, options |

The keys of each page are listed along its bottom edge. A **gamepad** drives
and works the menus; the **mouse** works everywhere outside a road.

**Windows** is the platform the game is developed and tested on. The
**Linux** build is new and little tested. An **Android** build with touch
controls exists and is experimental; it will follow once its controls are
polished. There is no **macOS** build: the game draws with OpenGL ES 3, which
macOS only has through ANGLE, and there is no Mac to build and test on yet.

Settings, records, replays, your packs and a log are kept in
`%APPDATA%\SkyRoadsDefinitive\SkyRoads` on Windows and in
`~/.local/share/SkyRoadsDefinitive/SkyRoads` on Linux.

Sound is the original's: OPL music, and effects as Sound Blaster samples or
PC-speaker tones.

## How accurate is it?

The gameplay is checked against the original program, tick by tick and frame
by frame, and every run you record is re-simulated exactly. The details
matter, so here they are without rounding up:

<details>
<summary><b>What is verified, and what is not</b></summary>

<br>

- The original `SKYROADS.EXE` (English, 1993) was traced per tick and per
  displayed frame. The port's gameplay and its 320x200 frames are compared
  with those traces by the test suite.
- **One edition is traced.** The other releases run the same game code with
  other roads; none of them is traced itself.
- Not reached by any trace: running out of fuel, and crashing inside a
  tunnel. They follow the original's source and are covered by tests.
- Not compared pixel by pixel: the fades, the menus and the intro.
- Sound: when each effect starts is compared with the original in the
  attract demo. The OPL register stream and the mixed output are not.
- Road music is picked at random as in the original, but not from the same
  timer readings, so a given moment can pick another song.
- The Cosmonaut 2 beta's roads play with the release game's physics. The
  beta's own, slightly different game code is not reproduced.
- The coin-op version and the Xmas Special shareware are not recognised.
- The 3D view has no original to compare with. What is checked is that it
  cannot influence the game.
- One thing is left out on purpose: the "Road Completed" text some editions
  draw over the last frame. The port's own results follow instead.

The full account, with the evidence for each claim, is in
[docs/accuracy](docs/accuracy/README.md).

</details>

## Build from source

<details>
<summary><b>Windows</b></summary>

<br>

You need MSYS2's MinGW-w64 GCC in `C:\msys64`, and CMake 3.20 or later with
Ninja (Visual Studio 2022's copies work). From Git Bash:

```bash
tools/bootstrap_deps.sh          # unpack the pinned SDL3 and ANGLE packages
source tools/env.sh              # CMake, Ninja and GCC on PATH
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/skyroads
```

| Option | Default | |
|---|---|---|
| `SKYROADS_BUILD_APP` | `ON` | the game itself; `OFF` builds the engine, tools and tests with no SDL3 or OpenGL ES present |
| `SKYROADS_BUILD_TOOLS` | `ON` | the command-line tools |
| `SKYROADS_BUILD_TESTS` | `ON` | the tests (they need the tools, and CMake 3.29) |
| `SKYROADS_WERROR` | `ON` | warnings are errors |

Built and tested: the game with MinGW-w64 GCC on Windows and with GCC on
Linux; the engine, tools and tests also with MSVC 2022; the Android app with
NDK r27 ([android/README.md](android/README.md)).
`tools/package_release.sh` makes the Windows release ZIP.

The SDL3 and ANGLE packages a Windows build uses are committed in
`third_party/packages`, with their checksums, so that a build never depends
on a mirror still carrying those exact versions.

</details>

<details>
<summary><b>Linux</b></summary>

<br>

You need GCC, CMake 3.20 or later, Ninja, SDL 3 and the OpenGL ES headers:
`libsdl3-dev libgles-dev libegl-dev` on Debian and Ubuntu (SDL 3 is packaged
from Ubuntu 25.04 on).

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/skyroads
```

`tools/package_linux.sh` makes the Linux release: it builds the pinned SDL
from its source archive (checked against its digest), bundles it and Nuked
OPL3 beside the program and packs a `tar.gz`. Pushing a tag `v<version>` runs
both packaging scripts in CI and opens a draft release with the two packages
([release.yml](.github/workflows/release.yml)).

</details>

<details>
<summary><b>Command line</b></summary>

<br>

```text
skyroads                          the library
skyroads --library <dir|zip>      add a library location (repeatable)
skyroads --list-games             print the library and exit
skyroads --game <id|profile|path> start that game without the library
skyroads --road N                 ... on road N (1..30)
skyroads --assets <dir|zip>       play one game directly
skyroads --replay FILE            watch a replay (.srrun); --replay-at SECONDS
skyroads --ghost FILE             ... or play, against that run as the ghost
skyroads --edit <pack>            open one of your packs in the editor
skyroads --enhanced | --faithful  the 3D view, or the original picture
skyroads --crt                    the CRT effect
skyroads --window-size WxH        the window's size
skyroads --data <dir>             keep settings, packs and records in <dir>
skyroads --help | --version
```

</details>

<details>
<summary><b>Tests and tools</b></summary>

<br>

```bash
ctest --test-dir build              # everything
ctest --test-dir build -L unit      # what needs no game data
```

Tests labelled `assets` compare with original game data: they read
`games/skyroads-english` (and other editions under `games/` when present) and
are skipped without it. A skipped test has checked nothing.
[docs/TESTING.md](docs/TESTING.md) says what each group covers and which
expected outputs come from the original program.

```text
skyroads-tool library|identify ...          scan a library; identify one game
skyroads-tool roads-export|roads-pack|roads-roundtrip ...
                                            ROADS.LZS and .RO road files
skyroads-verify <command> --game <dir> ...  gameplay verification: traces, comparison
                                            with the original's traces and frames,
                                            fuzzing, golden digests, replay checks
skyroads-ui-gallery [--out DIR] [--check]   every screen at common window sizes
skyroads-editor-snapshot ...                the editor's view of a road as a picture
tools/capture_media.sh <games-dir>          this page's pictures and clip, from the
                                            recorded runs in docs/media/runs
```

</details>

<details>
<summary><b>Source layout and documentation</b></summary>

<br>

```text
src/core             files, JSON, PNG, inflate, hashes, LZS
src/assets           the original's formats, and reading games from folders and ZIPs
src/game             the game's own logic: physics, collisions, the 36 Hz tick
src/render/faithful  the original picture, pixel for pixel
src/runtime          running a road: resources, menu flow, replays, ghosts, statistics
src/editions         editions and their identification, the library, packs
src/editor           the track editor's document
src/render/gpu       the 3D view (OpenGL ES 3)
src/audio            OPL music and PCM mixing
src/app              the launcher, settings, menu and editor views (drawn in software)
src/platform         the window, input, sound output and files, on SDL3
src/shell            the program: launcher, game sessions, the editor session
src/tools            the command-line tools
tests/               the test suite and its expected outputs
third_party/         Nuked OPL3, the VGA font, Khronos headers, pinned packages
```

Each directory depends only on those above it.

| | |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | how the code is organised |
| [docs/TESTING.md](docs/TESTING.md) | the tests |
| [docs/accuracy](docs/accuracy/README.md) | what is verified against the original, and how |
| [docs/TIMING.md](docs/TIMING.md) | the original's timing and how it is kept |
| [docs/FORMATS.md](docs/FORMATS.md), [docs/PACK_FORMAT.md](docs/PACK_FORMAT.md) | SkyRoads Definitive's own files; map packs |
| [docs/editor.md](docs/editor.md) | the track editor |
| [docs/release](docs/release) | the release's README and notes, and the checks before one |
| [docs/PROVENANCE.md](docs/PROVENANCE.md), [THIRD_PARTY.md](THIRD_PARTY.md) | where the code comes from; third-party software |
| [docs/history](docs/history/README.md) | archived research; nothing in it describes the current code |

</details>

## Credits and licensing

SkyRoads was made by **Bluemoon Interactive**, who hold the copyright in the
game and kindly offer it as
[freeware](http://www.bluemoon.ee/history/skyroads/). All credit for the game
is theirs. SkyRoads Definitive is an unofficial fan port, not affiliated with
or endorsed by Bluemoon, made to preserve the game, to study it and to keep
it enjoyable on today's computers.

- The parts of the port that reproduce the original game carry **no
  licence**: all rights in them remain with Bluemoon.
- Everything written for SkyRoads Definitive (the library, replays and
  ghosts, packs and the editor, the 3D view, the interface, the tools) is
  under the **MIT License**.
- Third-party components keep their own licences: Nuked OPL3 by Nuke.YKT
  (LGPL), SDL 3, ANGLE and others, listed in
  [THIRD_PARTY.md](THIRD_PARTY.md).

The exact terms are in [LICENSE](LICENSE), and
[docs/PROVENANCE.md](docs/PROVENANCE.md) records which file is which. No game
data is in this repository or in a release.

If you hold rights in SkyRoads and have any concern about this project,
please [open an issue](https://github.com/missingno7/skyroads_definitive/issues);
we will change or remove whatever is asked.
