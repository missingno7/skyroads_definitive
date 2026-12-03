# Provenance and distribution boundary

**Redistribution rights for the SkyRoads historical source and the original
game data are unresolved.** Freeware distribution of the game is not an
open-source licence. This repository is private and must stay private until
that boundary is understood.

## Code

| path | origin | notes |
|---|---|---|
| `src/core/lzs_decoder.hpp`, `src/assets/*_archive.hpp`, `src/game/*`, `src/render/*`, `src/audio/*`, `src/platform/app_sdl.cpp`, `src/tools/app_headless.cpp` | the user's skyroads_forged `native/` (imported 2026-12-01 from `D:\Games\DOS\dos_recosystem\skyroads_forged`, HEAD `c492e7e`) | reconstruction written against the original executable and, later, the historical source; carries correspondence comments (segment:offset, `game.c` lines). Treat as *derived from historical behaviour*; modifications since import are in git history. |
| `src/core/hash.*`, `inflate.*`, `json.*`, `src/assets/asset_provider.*`, `src/editions/*`, `src/editor/road_format.*`, `src/app/*` | independently authored for SkyRoads Definitive | formats follow the historical tools (`convroad.c`, `editor.c`), documented in comments; no code copied |
| `third_party/nuked_opl3/` | Nuked OPL3 1.8 | LGPL-2.1-or-later; built as its own library (`nuked-opl3.dll` on Windows, `libnuked-opl3.so` in the Android APK) so players can replace it; a release carries its source (`THIRD_PARTY.md`) |
| `third_party/font8x8/` | SeaBIOS `vgafonts.c` 8×8 table (via skyroads-vanilla) | public domain per SeaBIOS |
| `third_party/packages/` | MSYS2 `mingw-w64-x86_64-sdl3-3.4.10-1`, `angleproject-2.1.r25748`, `gcc-libs-16.1.0-5`, `libwinpthread`, `zlib-1.3.2-2` packages with signatures | zlib (SDL3, zlib), BSD (ANGLE), GPL with the runtime exception (gcc-libs); extracted to the git-ignored `third_party/prebuilt/`; a release ships their licence texts |
| `reference/forged-hooks/` | Forged PortForge-coupled hooks | reference only, not built |

## Historical material

The Bluemoon Interactive source tree (`game.c`, `trek.asm`, `editor.c`, …)
is consulted from `external/` (git-ignored clones of skyroads-vanilla and the
skyroads2x tree) and is **never compiled into the product**. Hashes of all
reference files are recorded in `reference/fingerprints/editions.json`.

## Game data

Original data is never committed (`games/` is git-ignored) and never bundled
into builds. Users supply their own distributions; the engine reads them
read-only and writes nothing into them. Launcher thumbnails are composed at
runtime from the user's own files.
