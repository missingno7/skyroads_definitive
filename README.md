# SkyRoads Definitive

A native, accurate, modern source port of SkyRoads (Bluemoon Interactive,
1993) and its editions, with a built-in game library, faithful 320×200 and
enhanced GPU presentation, and a modern track editor. It combines the
user's earlier SkyRoads projects (Forged, Vanilla, skyroads_port) into one
engine; see [docs/BOOTSTRAP.md](docs/BOOTSTRAP.md).

**Private project.** Redistribution rights for the historical source and the
original game data are unresolved ([docs/PROVENANCE.md](docs/PROVENANCE.md)).
No game data is included; supply your own.

## Build (Windows, MinGW-w64)

Requirements: MSYS2 MinGW-w64 GCC (`C:\msys64\mingw64\bin`), CMake ≥ 3.20 and
Ninja (the copies bundled with Visual Studio 2022 work), Git for Windows.

```bash
bash tools/bootstrap_deps.sh        # extract pinned SDL3/ANGLE packages
source tools/env.sh                 # put CMake/Ninja/GCC on PATH (Git Bash)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build
ctest --test-dir build              # tests use games/skyroads-english
```

Linux/macOS: install SDL3 and an OpenGL ES 3 / EGL implementation and use the
same CMake commands. Android: see `android/README.md`.

## Play

Put one or more original distributions (folders or ZIP files, any edition)
into `games/` next to the executable or in the working directory, or drop
them onto the launcher window. Then run `build/skyroads.exe`.

```text
skyroads                         launcher (library browser)
skyroads --list-games            print the library
skyroads --game xmas-en          start an edition directly (id, id prefix, profile or path)
skyroads --game classic-en --road 12
skyroads --assets D:\SKYROADS    play one distribution without the library
skyroads --enhanced | --faithful presentation mode (F1 in game opens settings)
```

Recognized editions: 1993 English original, 1994-era English, German and
French full releases, English and German Xmas Special, German shareware demo,
Sony bundle demos; anything else that passes structural validation plays as
"compatible". Saves live in the user data directory per installation.

## Launcher, settings and stats

Enter on a game opens its page: the title screen, totals, and a 10 x 3 road
grid (one row per world). Enter on a road starts it directly; "Play from the
intro" runs the original menus. Each road shows the original SKYROADS.CFG
finish counter plus Definitive's own attempts and best time (36.0043 Hz
physics ticks, stored as `stats.json` per installation; Esc-aborted runs count
as attempts). Roads played from the original menus count and keep their
replays the same way. A road's options (right-click, M or the Menu key)
list all its replays under **Replays...**: watch, race against, keep, rename or
delete them. In the 3D view you race a see-through ghost of your best run on the
road, with a timer at the top showing how far ahead or behind it you are
(Settings → Racing: Ghost, Run timer).
Alt+Enter (or F11) switches between a window and borderless
fullscreen anywhere; the choice is remembered (Settings → Window too).
**S** (or F1) opens the settings page; F1 on a road or an original menu
opens the same settings as a panel over the live picture, in whichever mode
is active (on a road Esc → Settings does too). Settings never change
gameplay. They are one record for every edition, `settings.json` in the user
data folder; **Show frame rate** puts frames and game ticks per second in the
top left corner while you drive.

On Windows the game opens no console window. Its messages go to
`skyroads.log` in the user data folder: each start begins a new one and keeps
the previous run's as `skyroads.old.log` (at most 1 MB a run). Started from a
terminal it also prints there; a fatal error with no terminal to show it pops
up a message naming the log. `--data <dir>` keeps settings, packs, records
and the log in another folder.

On widescreen and ultrawide displays the enhanced view widens the cockpit:
the original dashboard stays in the middle pixel for pixel (with its live
gauges), and the sides are generated at run time from the installed game's own
dashboard. They continue the planes met at its outer edges with their own
vertical gradients, extend its seams as straight lines with their measured
slopes, and further out fold the wall into panels along joints of the
original's own diagonal slope, alternating light and dark with its own
contrast, with one-pixel bevels; seams bend at each fold and the rim stays a
clean line. Only the dashboard's own colours are used, in its 50% checkerboard
dither. No instruments or decoration are added and no artwork is stored
(`src/render/faithful/dashboard_extension.hpp`). `--window-size WxH` opens the
window at a given size, for example `--window-size 3840x1080`.

## Track editor

Maps live in **packs**: your own collections of maps, of any length, with a
name, author, description and title image. Make one with the **New pack** tile
in the library, then add blank maps (**N**) or copy roads in from a game or
another pack (**C**, or **E** / Space-mark on a game's road grid). **E** on a
pack map opens the editor: top-down tile editing with tools, structures,
surfaces, palette and level settings, undo/redo, copy/paste, row insert/delete,
a live GPU 3D preview, 3D editing through the game's own view (**F7**: the
wheel drives along the road, click to edit), and **Enter** to playtest
(Shift+Enter from the cursor row). **Save** writes the map back into its pack; Alt+PageUp/PageDown moves
between the pack's maps. Original games are never edited. The pack menu (**P**)
exports a ZIP to share. See [docs/editor.md](docs/editor.md) and
[docs/PACK_FORMAT.md](docs/PACK_FORMAT.md).

A map's background is chosen from pictures: the base game's ten worlds, the
worlds of your other installed games, or a picture of your own. It can be
changed from the map's menu in the launcher or with **CHANGE** in the editor's
level panel.

The launcher works with mouse, keyboard or gamepad alike. Right-click (or **M**,
or the gamepad's top face button) opens the options of whatever is selected: a
game or pack in the grid (for your packs: rename, author, description, title
image, export, delete), a road on a game page (play, watch its best run, copy
to a pack, mark) or a map in a pack (play, watch, edit, rename, background,
heading, duplicate, move, copy, remove). The hints along the bottom are
buttons; Start (gamepad) opens the settings.

## Verification

`ctest --test-dir build` runs 63 tests: decoders, gameplay units, per-edition
golden traces, differential fuzzing, presentation independence, editor and
library tests, and committed oracle traces of the original executable. The
accuracy status of every subsystem is in
[docs/accuracy/accuracy-report.json](docs/accuracy/accuracy-report.json)
(`python -I tools/accuracy_report.py` prints it).

## Tools

```text
skyroads-tool library <dir>...          scan and identify
skyroads-tool identify <dir|zip>        hashes and edition for one distribution
skyroads-tool roads-export <dist> <out> write every road as .RO
skyroads-tool roads-pack out.lzs a.ro…  pack roads (first = attract road)
skyroads-tool roads-roundtrip <dist>    semantic round-trip check of ROADS.LZS
skyroads-headless --assets <dir> ...    deterministic gameplay record
skyroads-verify trace|fuzz|golden|demo|oracle ...   verification harness
skyroads-editor-snapshot ...            render the editor view headless
skyroads-ui-gallery [--out DIR] [--game DIR] [--check]
                                        every screen at 720p..4K; lists text that doesn't fit
```

## Layout

```text
src/core      hashing, inflate, JSON, LZS
src/assets    asset provider (dirs/ZIP) and original-format decoders
src/editions  edition profiles, identification, game library
src/game      authoritative gameplay engine (fixed 36 Hz)
src/render    faithful indexed renderer and GLES3 enhanced renderer
src/audio     OPL sequencer, Nuked OPL3, Sound Blaster PCM mixing
src/editor    road formats, editor document
src/app       launcher and editor UI (software canvas)
src/platform  SDL3 shell: app_sdl.cpp (main) and shell/ (platform, game
              session, gameplay adapters, launcher, editor session, previews)
src/tools     headless and asset tools
tests/        CTest suite        docs/   design, audits, accuracy
reference/    fingerprints, reference-only code
```

Docs: [timing](docs/TIMING.md) · [map packs](docs/PACK_FORMAT.md) ·
[bootstrap audit](docs/BOOTSTRAP.md) · [provenance](docs/PROVENANCE.md).
