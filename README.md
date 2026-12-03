# SkyRoads Definitive

A native port of SkyRoads (Bluemoon Interactive, 1993) that plays the original
game exactly: the same fixed-point physics at the same 36 Hz, checked tick by
tick and frame by frame against the original program. Around it are the
things a 1993 game did not have: a library for every edition you own, a 3D
view at any size, replays and ghosts, map packs and a track editor.

It contains no SkyRoads game data. You supply your own copy, which is only
ever read.

## Features

- **The original game**, with its intro, menus and road select, for the
  1993 and 1994 full releases (English, French, German), the Xmas Special,
  the shareware and Sony demos and the 1992 Cosmonaut 2 beta. Unknown but
  valid data plays as well.
- **Two views of the same game**: the original 320x200 picture, pixel for
  pixel, or a 3D view at any resolution and frame rate, widescreen included,
  with an optional CRT effect. The view never changes how the game plays.
- **The original sound**: OPL music, and effects as Sound Blaster samples or
  PC-speaker tones.
- **A library**: drop a game's folder or ZIP onto the window. Every road has
  a live preview, your best time and your attempts.
- **Replays and ghosts**: every run is recorded. Watch a replay with seek,
  single steps and speed control, or race your best run as a see-through
  ghost with a timer showing the gap.
- **Map packs**: your own collections of maps, playable on any edition, to
  share as a ZIP or to export for the original DOS game.
- **A track editor**, in the game's own 3D view or from above, with undo,
  copy and paste, validation against the original's limits, and a playtest
  one key away.
- **Keyboard, mouse, gamepad and touch.** Windows is the supported
  platform; an Android build is experimental.

How accurate each part is, and how that is known, is in
[docs/accuracy](docs/accuracy/README.md).

## Play

1. Build the game (below) or unpack a release, and start `skyroads`.
2. Give it your SkyRoads: drop the game's folder or ZIP onto the window, or
   copy it into a `games` folder beside the program.

| Key | |
|---|---|
| Arrow keys, Space | steer, speed up, slow down, jump |
| Esc | pause (on a road), back (elsewhere) |
| F1 or S | settings |
| Alt+Enter or F11 | window or fullscreen |
| Enter, R, E, M or right-click | in the library: play, watch the best run, edit or copy, options |

The keys of each page are listed along its bottom edge. Settings, progress,
replays, your packs and a log (`skyroads.log`) are kept in the user data
folder: `%APPDATA%\SkyRoadsDefinitive\SkyRoads` on Windows.

```text
skyroads                          the library
skyroads --library <dir|zip>      add a library location (repeatable)
skyroads --list-games             print the library and exit
skyroads --game <id|profile|path> start that game without the library
skyroads --road N                 ... on road N (1..30)
skyroads --assets <dir|zip>       play one game directly
skyroads --replay FILE            watch a replay (.srrun); --replay-at SECONDS
skyroads --edit <pack>            open one of your packs in the editor
skyroads --enhanced | --faithful  the 3D view, or the original picture
skyroads --crt                    the CRT effect
skyroads --window-size WxH        the window's size
skyroads --data <dir>             keep settings, packs and records in <dir>
skyroads --help | --version
```

## Build

Windows, with MSYS2's MinGW-w64 GCC in `C:\msys64`, and CMake 3.20 or later
with Ninja (Visual Studio 2022's copies work). From Git Bash:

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

Built and tested: the game with MinGW-w64 GCC 12 on Windows; the engine,
tools and tests also with GCC 15 on Linux and with MSVC 2022; the Android
app with NDK r27 ([android/README.md](android/README.md)). The game has not
been built on Linux or macOS: it needs SDL3 and an OpenGL ES 3 library there.
`tools/package_release.sh` makes the Windows release ZIP.

The SDL3 and ANGLE packages a build uses are committed in
`third_party/packages`, with their checksums, so that a build never depends
on a mirror still carrying those exact versions.

## Tests

```bash
ctest --test-dir build              # everything
ctest --test-dir build -L unit      # what needs no game data
```

Tests labelled `assets` compare with original game data: they read
`games/skyroads-english` (and other editions under `games/` when present) and
are skipped without it. A skipped test has checked nothing.
[docs/TESTING.md](docs/TESTING.md) says what each group covers and which
expected outputs come from the original program.

## Tools

```text
skyroads-tool library|identify ...          scan a library; identify one game
skyroads-tool roads-export|roads-pack|roads-roundtrip ...
                                            ROADS.LZS and .RO road files
skyroads-verify <command> --game <dir> ...  gameplay verification: traces, comparison
                                            with the original's traces and frames,
                                            fuzzing, golden digests, replay checks
skyroads-ui-gallery [--out DIR] [--check]   every screen at common window sizes
skyroads-editor-snapshot ...                the editor's view of a road as a picture
```

## Source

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
src/tools            the tools above
tests/               the test suite and its expected outputs
third_party/         Nuked OPL3, the VGA font, Khronos headers, pinned packages
```

Each directory depends only on those above it;
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) has the details.

## Documentation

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

## Status and licence

This is a private project. The rights to redistribute the historical source
it derives from and the original game data are unresolved
([docs/PROVENANCE.md](docs/PROVENANCE.md)), so there is no licence to use or
redistribute it yet. Third-party software is listed in
[THIRD_PARTY.md](THIRD_PARTY.md).
