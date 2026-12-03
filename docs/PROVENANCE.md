# Provenance and distribution boundary

**Redistribution rights for the SkyRoads historical source and the original
game data are unresolved.** Freeware distribution of the game is not an
open-source licence. This repository is private and stays private until that
boundary is understood.

## Code

The repository's first commit imported the detached native product of the
author's earlier project `skyroads_forged` (its `native/` tree at `c492e7e`):
a reconstruction written against the original executable and, later, the
historical source. Those files carry correspondence comments (segment:offset,
`game.c` lines) and are *derived from the original's behaviour*. Everything
else was written for SkyRoads Definitive. `git log --diff-filter=A` on a
file says which it is; changes since the import are in the history.

| Path | Origin |
|---|---|
| `src/game/` | earlier project: the gameplay engine, session, `game()` parent and demo playback. Written here: `gameplay_sound.hpp`, `state_hash.hpp` |
| `src/audio/` | earlier project: music sequencer, effect and music mixers |
| `src/render/faithful/` | earlier project: the 320x200 renderer, intro animation, the original's menu pictures. Written here: `dashboard_extension.*`, `world_picture.*` |
| `src/render/gpu/` | earlier project: the GLES3 renderer, scene and mesh, presentation policy. Written here: `gameplay_picture.*`, and the UI canvas path of the renderer |
| `src/assets/` | earlier project: the decoders of the original's files (`*_archive.hpp`, `road_cell.hpp`, `sfx_event.hpp`, `tunnel_profile.hpp`). Written here: `asset_provider.*`, `road_format.*`, `music_layout.hpp` |
| `src/core/` | written here (hashing, inflate, JSON, PNG, file I/O), except `lzs_decoder.hpp` from the earlier project |
| `src/runtime/` | earlier project: `app_product.*`, `product_config.hpp`, `product_flow.hpp`, `product_input.hpp`. Written here: `RoadRun`, runs and replays, ghosts, statistics |
| `src/shell/`, `src/platform/` | grown from the earlier project's SDL shell, a single file at the import; most of it written here |
| `src/app/` | written here (launcher, settings, menus, editor view), except `android_touch_controls.hpp` from the earlier project |
| `src/editions/`, `src/editor/`, `src/tools/` | written here |
| `tests/` | the decoder, gameplay-unit, renderer, mixer and `product_*` tests and `android_touch_controls_test` are the earlier project's tests, with their first expected values. Written here: the CTest driver, every other test, the oracle fixtures |
| `tools/`, `cmake/` | written here (`tools/env.sh` from the earlier project) |
| `android/` | written here, after the earlier project's Gradle scaffold |

Formats written here follow the historical tools (`convroad.c`, `editor.c`),
as documented in comments; no code was copied from them. Timing follows the
original source ([TIMING.md](TIMING.md)).

Not imported from the earlier project: PortForge and its interpreter,
generated code, guest-memory snapshot bridges, hook registrations and its
release tooling. The oracle harness that needs PortForge
(`tools/oracle/verify_oracle_harness.cpp`) is outside the build
([accuracy/oracle.md](accuracy/oracle.md)).

## Third-party code

| Path | What | Licence |
|---|---|---|
| `third_party/nuked_opl3/` | Nuked OPL3 1.8 | LGPL-2.1-or-later. Built as its own library (`nuked-opl3.dll` on Windows, `libnuked-opl3.so` in the Android APK) so a player can replace it; a release carries its source (`THIRD_PARTY.md`) |
| `third_party/font8x8/` | SeaBIOS `vgafonts.c` 8x8 table, taken over from the `skyroads-vanilla` project | public domain per SeaBIOS |
| `third_party/khronos/` | EGL and OpenGL ES headers, with ANGLE's extension headers | Apache-2.0 and MIT (Khronos), BSD-style (ANGLE) |
| `third_party/packages/` | MSYS2 packages with signatures: SDL3 3.4.10, ANGLE 2.1.r25748, gcc-libs 16.1.0, libwinpthread, zlib 1.3.2; and the SDL 3.4.10 Android AAR. Hashes in `third_party/packages/SHA256SUMS` | zlib (SDL3, zlib), BSD (ANGLE), GPL with the runtime exception (gcc-libs). Extracted to the git-ignored `third_party/prebuilt/`; a release ships their licence texts |

## Historical material

The Bluemoon Interactive source tree (`game.c`, `trek.asm`, `editor.c`, …) is
consulted from git-ignored copies under `external/` and is **never compiled
into the product**. The audits of those trees are archived in
[history/](history/README.md).

`reference/fingerprints/editions.json` records the size and hashes of every
file of every distribution that was scanned
([accuracy/editions.md](accuracy/editions.md)). It is the committed record
behind the fingerprints in `src/editions/edition.cpp` and the pins in
`tests/CMakeLists.txt`. The script that generated it was not kept; its `path`
fields name the scanned folders relative to the repository root, or the
earlier project's folder.

## Game data

Original data is never committed (`games/` is git-ignored) and never bundled
into builds. Users supply their own distributions; the engine reads them
read-only and writes nothing into them. Launcher thumbnails are composed at
run time from the user's own files.
