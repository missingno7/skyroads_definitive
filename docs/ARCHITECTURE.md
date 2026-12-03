# Architecture

SkyRoads Definitive is the original game's logic, kept exact, with a modern
program around it. The code is organised so that the exact part cannot be
disturbed by the rest: it is at the bottom, it has no window, no clock and no
files of its own, and everything else reaches it through a few interfaces.

## Layers

Each directory under `src/` depends only on those listed before it.

| Directory | What it is | Needs |
|---|---|---|
| `core` | whole-file reading and atomic writing, the versioning rule of our own files, JSON, PNG, inflate, hashes, the original's LZS decoder | the standard library |
| `assets` | the original's file formats (roads, TREKDAT, pictures, music, effects, the demo recording), `.RO` roads, and `AssetProvider`: a game read from a folder, a ZIP or an Android package | `core` |
| `game` | the game's own logic, transliterated from the original and checked against it: the physics tick, collisions, tunnels, jump planning, the session loop. Fixed-point integers; no floating point, no I/O | `assets` |
| `render/faithful` | the original 320x200 picture, pixel for pixel, as an indexed frame and a palette; the widescreen cockpit extension | `game` |
| `audio` | the OPL music sequencer, effect and intro sample mixing (`skyroads-audio`, over `nuked-opl3`) | `assets` |
| `runtime` | running a road around the simulation: a game's decoded resources, the original's menu flow, `RoadRun` (one road advanced frame by frame), replays and ghosts, statistics | `render/faithful` |
| `editions` | which release a set of game files is, the library of games, map packs | `runtime` |
| `editor` | the track editor's document: cells, selections, undo, validation | `editions` |
| `render/gpu` | the 3D view: scene and mesh from the game state (CPU side, in the engine library), and the OpenGL ES 3 renderer through a table of GL functions | `runtime` |
| `app` | the launcher, settings, menu and editor views, drawn in software on a `UiCanvas`; the settings record; touch gesture models. No SDL | all of the above |
| `platform` | the window and GL context, input, sound output, file dialogs, the log, user folders: everything that calls SDL | `app` |
| `shell` | the program: startup, the launcher, a game session, the editor session | `platform` |
| `tools` | the command-line tools, among them the verifier | all but `platform` and `shell` |

Headers are included by name alone (`#include "road_run.hpp"`); each CMake
target adds its directories to the include path.

## Build targets

| Target | Sources | Links |
|---|---|---|
| `skyroads-engine` | `core`, `assets`, `game`, `render/faithful`, `runtime`, `editions`, `editor`, the CPU side of `render/gpu` | nothing |
| `skyroads-ui` | `app` | engine |
| `skyroads-gpu` | the GLES3 renderer and the gameplay picture | engine |
| `skyroads-audio` | `audio` | engine, `nuked-opl3` |
| `skyroads` | `platform`, `shell` | all of the above, SDL3, EGL and GLES |
| `skyroads-verify`, `skyroads-tool`, `skyroads-ui-gallery`, `skyroads-editor-snapshot` | `tools` | engine, and `skyroads-gpu` or `skyroads-ui` as needed |

`SKYROADS_BUILD_APP=OFF` leaves out `skyroads`, and with it every need for
SDL3 or a GL library: the engine, the tools and the tests build anywhere a
C++17 compiler does. `nuked-opl3` is its own DLL on Windows and its own `.so`
on Android, so that it can be replaced (LGPL).

## One road, three ways to run it

The original's `game()` is a loop that blocks until the road ends. It exists
here three times, on purpose:

- **The session** (`game/gameplay_session.hpp`, `gameplay_game.hpp`) is that
  loop transliterated, as templates over a host that supplies the clock,
  keys, display and sound. It is the reference: the verifier runs it with
  hosts of its own (`tools/reference_host.hpp`) and compares it, tick by tick
  and frame by frame, with traces of the original program.
- **`RoadRun`** (`runtime/road_run.hpp`) is the same game as a state machine
  that the caller advances one frame at a time, so that the program can
  pause, show menus and keep its window alive. This is what the game runs.
  `ProductRoadDriver` wraps it with the adapter calls for picture and sound.
- **`GameplayStepper`** (`runtime/replay.hpp`) advances ticks alone, for
  replays, ghosts and checking a recorded run.

They are written separately so that each checks the others: `skyroads-verify
roadrun-check` requires `RoadRun` to produce the session's frames, control
reads, sounds and final state on every road; `ghost-check` requires the
stepper to reproduce recorded runs. A change to gameplay code that these do
not all agree on fails the tests. [accuracy/README.md](accuracy/README.md)
has the full list of what is compared with what.

The view never feeds back: presentation adapters receive the game state and
may not change it, and a run plays the same in the Faithful picture, the 3D
view, at any frame rate and with no view at all (`skyroads-verify fuzz`).

## The program

`shell/main.cpp` reads the options, opens the log, the library and the
settings, creates the platform and then runs one of three things.

- **The launcher** shows the library (`app/library_view`), keeps the road
  previews and menu music going, and carries out what the view asks for:
  starting a session, managing packs and replays, opening the editor.
- **A game session** plays one game: its original flow from the intro on, or
  roads and pack maps directly with a pause menu, results, statistics and
  replays, or a replay in the player. It owns the adapters that connect the
  game's interfaces (`runtime/app_product.hpp`) to the platform.
- **The editor session** edits the maps of one of the player's packs
  (`app/editor_view` on an `editor/EditorDocument`) and playtests them
  through a game session.

The views in `app` know nothing of SDL: they take input as plain structs,
draw into a `UiCanvas`, and return commands. That is what lets
`skyroads-ui-gallery` render every screen at many window sizes, and the view
tests run, without a window.

`platform/ProductPlatform` is the window: the GL context and its loss and
recovery, events turned into UI events and semantic game input (keyboard,
gamepad, touch), presenting a canvas, an indexed frame or a 3D scene, frame
pacing, file dialogs. It does not know what a menu or a setting is.

## Files

Everything the program writes goes through `core/file_io.hpp`: a file is
replaced in one step or not at all, a damaged file is moved aside rather than
written over, and a file made by a newer version is left alone
([FORMATS.md](FORMATS.md)). Everything it reads from outside (a shared pack,
a ZIP, a PNG) is read within fixed bounds. Original game data is only read:
a folder that holds a game is never written into.

A game's progress, statistics and replays are kept in the user data folder
under the game's content id (a hash of its data files), a pack's under the
pack's id, so moving or renaming either keeps them.

## Conventions

- C++17, no exceptions to `-Wall -Wextra -pedantic` (`-Werror`).
- Headers declare, `.cpp` files define. The original-format decoders and the
  game logic in `assets`, `game` and `render/faithful` are header-only
  templates and inline functions, as transliterated.
- Comments say what the code does and, in the game logic, which part of the
  original it corresponds to. Those correspondence comments are evidence:
  they stay with the code.
- Expected outputs under `tests/expected` that come from the original program
  are never regenerated to make a change pass
  ([TESTING.md](TESTING.md)).
