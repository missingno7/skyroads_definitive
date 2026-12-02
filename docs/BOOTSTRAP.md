# SkyRoads Definitive — bootstrap audit and migration plan

Status: 2026-12-01. This document records the initial audit of the existing
SkyRoads preservation, reconstruction and port projects, the per-subsystem
choice of implementation, and the migration plan. Detailed evidence lives in
the audit reports it summarizes:

| report | scope |
|---|---|
| [audit/forged.md](audit/forged.md) | `skyroads_forged` detached native product (C++17, SDL3/GLES3), its tests and oracle evidence |
| [audit/vanilla.md](audit/vanilla.md) | `skyroads-vanilla` historical source build, compile switches, timing, formats, editor |
| [audit/editions.md](audit/editions.md) + [../reference/fingerprints/editions.json](../reference/fingerprints/editions.json) | every available distribution, hashes, decode-level differences, detection rules |
| [audit/external-references.md](audit/external-references.md) | skyroads2x (SourceForge), skyroads-sdl, OpenRoads, skyroads-port, SkyRoads-Codex, skyroads_port |
| [audit/tests.md](audit/tests.md) | which Forged tests were ported, which were excluded and why |
| [TIMING.md](TIMING.md) | how the original times the game, and how the port does |

## 1. The projects

| project | what it is | strongest assets | limits |
|---|---|---|---|
| **skyroads_forged** (local `D:\Games\DOS\dos_recosystem\skyroads_forged`, private GitHub) | PortForge recovery project that ended in a *detached* native product: 24k lines of C++17 in `native/` (header-mostly pure core + SDL3/GLES3 shell) | Gameplay core written against the original functions (segment:offset correspondence), oracle-compared against the EXE; faithful 320×200 renderer verified pixel-exact on 34 oracle cases; GLES3 whole-level mesh renderer using the recovered TREKDAT lens; Nuked OPL3 music; Android scaffold | Every oracle requires PortForge + EXE; the headline corpus (28,023 ticks) fixtures and verifier are gone; 5.5k-line `app_sdl.cpp`; hard-coded to the 1993 English data; 30 Hz harness cadence baked in |
| **skyroads-vanilla** (private GitHub) | The supplied 1993 Bluemoon source compiled natively: immutable `original/*.c` + reviewable patches, hand-translated `trek.asm`/`adlib.asm` | Historical authority for formats, compile switches, editor, road tools; `makeroad.c` reproduces TREKDAT bit-exactly; patch ledger | Global-state C with platform patches; only the full-English profile builds; renderer oracle covers 10 frames; no gameplay golden traces; SDL2 |
| **skyroads2x tree** (local `external/skyroads2x`, SourceForge) | Bluemoon's development tree plus French, German, Xmas, Sony and coin-op data and EXEs | Only source of edition data, `.ro` road sources, art/music sources, coin-op variant | No licence grant (the SourceForge GPL tag is uploader metadata) |
| **skyroads_port** (private) | Python dos_re recovery | Measured LZS details, fade/DAC semantics, observed flow, ~25 JSON traces | Python, interpreter-dependent |
| others | skyroads-sdl (C/SDL2 line port of the source, no licence for game code), OpenRoads (MIT TypeScript, independent), skyroads-port (MIT C, EXE-RE'd, DEMO.REC test), SkyRoads-Codex (Rust, unlicensed, redistributes data) | Cross-reference only | Licence risk for anything derived from the Bluemoon source |

## 2. Subsystem comparison and selection

Legend — *Completeness*: C complete, P partial. *Evidence*: what verification
exists today. **Choice** is the implementation SkyRoads Definitive adopted.

| subsystem | Forged | Vanilla | evidence | **choice** and notes |
|---|---|---|---|---|
| LZS / picture / HUD / music / SFX decoders | C, header-only | C (`src/native/lzs.c`) | Forged unit digests for every shipped file; skyroads_port LZS fixtures | **Forged** decoders, now behind `AssetProvider` |
| ROADS.LZS / .RO | decode only; rejected demo archives | `convroad.c`, editor `.ro` I/O | Forged per-road digests | **Forged decoder** extended for absent entries + new **`road_format`** writer/encoder (semantic round trip on all editions) |
| TREKDAT projection | decoder + recovered lens (`trek_archive`) | `makeroad.c` reproduces shipped tables exactly | Forged trek digests (16 phases); vanilla makeroad rebuild | **Forged** at runtime; `makeroad.c` remains the generator of record in `reference/` |
| Gameplay physics, collision, surfaces, tunnels, fuel/oxygen, jump planning | C, function-by-function correspondence with `game.c`, exact integer widths | original C compiled | Forged unit tests + historical oracle (not reproducible); vanilla none | **Forged** (`src/game`). Single authoritative engine; vanilla is reference only |
| Session / game parent / progression | C | original | Forged unit tests | **Forged**, plus demo `show_level_only` preview |
| Demo playback (DEMO.REC) | C (position-indexed) | original | Forged demo action digests | **Forged** |
| RNG | gameplay has none; host LCG for music | `rnd()` from PIT counter reads (music only) | — | Forged LCG; documented as known discrepancy (music order) |
| Timing | PortForge harness frame grouping | 36 Hz clock + separate 180 Hz audio | source | **Original source**: one fixed 36.0043 Hz step per displayed frame (TIMING.md); the harness grouping was removed |
| Faithful renderer | C, pixel-exact on 34 oracle cases | hand-translated `trek.asm` | Forged oracle (historical), unit digests | **Forged** |
| Enhanced GPU renderer | C (GLES3, whole-level mesh, depth, ship billboard, interpolation) | none | fake-GL unit test, hidden-context smoke | **Forged**, plus RGBA canvas program for launcher/editor |
| Intro / menus / flow | C for 1993 English data | original | Forged flow tests | **Forged**, generalized to per-edition intro card counts |
| Music sequencer + Nuked OPL3 / SB PCM | C | translated `adlib.asm` | Forged music trace digests | **Forged** |
| Input (keyboard, gamepad, touch) | C | SDL2 keyboard | Forged touch-layout test | **Forged** |
| Persistence | single SKYROADS.CFG in pref dir | `data/` beside exe | Forged config tests | **New**: per-installation directories keyed by content id |
| Editions | single edition | compile-time `public.h` | — | **New** data-driven `EditionProfile` + fingerprints (`src/editions`) |
| Asset access | flat directory reader | fixed `data/` | — | **New** `AssetProvider` (dirs + ZIP, case-insensitive, overlays) |
| Game library / launcher | — | — | — | **New** (`src/editions/library`, `src/app/library_view`) |
| Track editor | — | original `editor.c` (STAGE_EDITOR build) | — | **New** modern editor (`src/editor`, `src/app/editor_view`), `editor.c` as behaviour reference |
| Android | gradle scaffold + APK | — | built APK (Forged) | **Forged scaffold**, adapted (`android/`) |
| Oracle tooling | PortForge-based | DOSBox-X renderer harness | historical | kept **outside** the product; see `docs/accuracy/` |

## 3. Historical source and editions

* `public.h` as shipped selects the **Christmas demo** (`DEMO_VERSION=1`,
  `XMAS_VERSION=1`, `SHOW_CD_LOGO=1`). Vanilla forces the full English
  profile through defines; compiling the historical source does not by
  itself reproduce any particular released executable.
* All switches (`DEMO_VERSION`, `XMAS_VERSION`, `GERMAN_VERSION`,
  `SONY_VERSION`, `SHOW_CD_LOGO`, coin-op `public.h`, `STAGE_EDITOR`) and
  their effects are catalogued in [audit/vanilla.md §2](audit/vanilla.md).
* Distinct data sets found (see [audit/editions.md](audit/editions.md)):
  1993 English (Creative Dimensions era, 10 songs, older road 16), 1994-era
  English/German (14 songs), French (Xmas backgrounds, roads 5/9/12 from
  Xmas), English and German Xmas Special (30 new roads), German shareware
  demo (3 full + 12 preview roads), Sony bundle demos (3 roads, one world),
  coin-op overlay (arcade build).
* One historical discrepancy: vanilla's `original/roads/ahti_1.ro` differs
  from skyroads2x in 6 bytes; the skyroads2x copy matches the shipped
  archive and is treated as authentic.
* Hashes of every reference file are in `reference/fingerprints/editions.json`.

## 4. Reproducing historical verification

The Forged claims "28,023 accepted gameplay ticks, zero mismatches",
"3,194 cold-replay frames" and "11,005 boundaries" **cannot be re-run**:
their fixtures are absent from disk, their verifier was deleted in Forged
commit `c95cf2d`, and Forged's own `MIGRATION.md` invalidates the v1
recordings. Per the project rules they are **not** promoted; the accuracy
report lists them as historical, unreproduced evidence. New edition-specific
evidence is built in this repository (golden traces, differential fuzzing,
presentation independence) and, where the PortForge oracle can still be
driven headless, fresh EXE-vs-native comparisons (`docs/accuracy/oracle.md`).

## 5. Migration plan and status

| # | step | status |
|---|---|---|
| 1 | Standalone CMake project from Forged `native/` in a product layout; vendored SDL3/ANGLE prebuilt packages; builds with `-Werror` | done |
| 2 | Port the PortForge-free Forged tests to CTest (32 tests) | done |
| 3 | `AssetProvider` (directories, ZIP, overlays), edition fingerprints, structural identification, content IDs | done |
| 4 | Game library, launcher UI with edition thumbnails, per-installation saves, `--game/--road/--library` | done |
| 5 | Edition generalization: intro title-card count, demo archives, world subsets, demo gating, `show_level_only` | done |
| 6 | Timing from the original source: one 36 Hz tick per frame | done |
| 7 | `.RO` / `ROADS.LZS` writer and LZS encoder; semantic round trip for all editions | done |
| 8 | Modern editor (document model, undo/redo, map packs, editor view, live GPU preview, playtest from any row) | done |
| 9 | Verification: state hashing, differential fuzzing, presentation-independence, golden traces, accuracy report | done (94 CTest tests) |
| 9a | Fresh EXE oracle: original SKYROADS.EXE driven headless through PortForge (outside the build); 4 scenarios, 2,565 ticks, 12 fields/tick, 0 mismatches | done ([accuracy/oracle.md](accuracy/oracle.md)) |
| 9b | Bug found by the harness: DEMO.REC indexed by the last displayed rather than the live position | fixed |
| 10 | Android ARM64 packaging (debug APK built and run on emulator) | done |
| 11 | Launcher play on the native `RoadRun` (`ProductRoadDriver`): pause menu, results card, per-road stats ([design/RUNS.md](design/RUNS.md)) | done |
| 12 | Runs: `.srrun` recording, best and recent runs kept automatically, Save replay, the replay player, road preview playing the best run | done |
| 13 | Map packs replace campaigns: your own packs of any length, copy roads in, the editor on one pack map, packs played map after map ([design/PACKS.md](design/PACKS.md), [PACK_FORMAT.md](PACK_FORMAT.md)) | done |
| 14 | Map backgrounds: any installed game's worlds or your own picture, chosen from pictures in the launcher and the editor | done |
| 15 | Widescreen cockpit: generated side extensions of the original dashboard | done |
| 16 | Editor 3D editing through the game's own view (F7) | done |
| 17 | Launcher options menus (right-click, M, gamepad Y), clickable footer buttons | done |
| 18 | The original menus (attract demo, level select) on `RoadRun`; level-select runs recorded too | done |
| 19 | Replay browser (every stored run of a road: watch, keep, rename, delete); borderless fullscreen (Alt+Enter, F11) | done |
| 20 | Road music picked like `sky2.c` `rnd()`: one fresh timer-noise byte per road (the DOS order is timing noise, so it varies every play) | done |
| 21 | Ghosts: race your best run (or any run of the road) in the 3D view, with a run timer and the gap to the ghost | done |
| 22 | Forged leftovers retired: one settings record (`settings.json`) instead of the binary `SKYROADS.PORT.CFG` plus a JSON sidecar; the frame-rate counter is a panel like the run timer instead of pixels painted into the 320x200 frame; F1 is handled by the shell between frames instead of inside the frame pacer; the Forged test switches (`--no-interpolation`, `--no-performance-overlay`, `--original-resolution`, `--no-widescreen`, `--vga-aspect`) are gone | done |
| 23 | Housekeeping: unused lab headers from the earlier projects removed (`rle_sprite`, `road_decoration`, `scene`, `sprite_blit`, `long_math`: guest-memory readers and executable-address blitters nothing included), with the VM-snapshot entry points of the menu flow, unused diagnostics counters and orphaned helpers; comments say what the code is rather than what it does not depend on; the editor's undo/redo status names the step | done |
| 24 | Text fit at every window size: `skyroads-ui-gallery` draws every screen (launcher pages and dialogs, settings, pause and results menus, replay bar, editor) at 1280x720 to 4K and ultrawide and lists every text that is shortened or off the screen (CTest `ui_gallery_test`, `ui_gallery_editor_test`). Cards, dialogs, menus and the pack page wrap long titles and descriptions; the replay bar has its own title row; overlays over a road grow with the window | done |
| 25 | Pixel-exact faithful mode: every displayed gameplay frame of the four oracle runs (2,565 frames) equals the original's mode 13h page, indices and DAC (`skyroads-verify frames`, hash fixtures, CTest `verification_frames_*`). Found and fixed on the way: the dashboard is painted incrementally like `display_controls()` (an unlit gauge segment keeps the "off" colours), and the verifier draws through the shell's own `GameplayPicture` ([accuracy/oracle.md](accuracy/oracle.md)) | done |
| 26 | Every executable compared, code for code (`tools/edition_code_diff.py`, the DIET-packed ones unpacked by emulating their stub): all releases share the 1993 game code; the differences are menus, texts, demo gating, the CD-ROM path and the songs. Each edition now plays its executable's songs (German builds: menu 2, roads 1-9; the beta: menu 1, roads 2-7) ([audit/editions.md](audit/editions.md) §4.1) | done |
| 27 | Oracle scenarios on any road with any input (`oracle_trace.py --script --road`), chosen by `skyroads-verify coverage`: ten feature scenarios (every slab type, tunnels, block tops, jump corrections, wall/explosion/hole/oxygen crashes) and the 72 road-end frames match the original in state and pixels; no porting fault found ([accuracy/oracle.md](accuracy/oracle.md)) | done |
| 28 | The replay player's faithful view equals the original's frames, from the start and after seeks (it lacked game()'s opening frame, so unchanged areas stayed black, and seeks lost the gauge history); `skyroads-verify frames --replay T` checks it ([accuracy/oracle.md](accuracy/oracle.md)) | done |
| 29 | PC-speaker sound: "Effects device" setting (the PC speaker is used anyway when a distribution has no SFX.SND, as the release code does); the mixer plays the effects' PIT-divisor tones one per 36 Hz tick; `GameplaySoundGate` gives the speaker's "still playing" rule, which decides which bounces make a sound, and runs record the device. Matches the original run without a Sound Blaster on every tick ([accuracy/oracle.md](accuracy/oracle.md) "Sound devices") | done |
| 30 | Remaining: enhanced view, the explosion hidden by a tall wall or tunnel block (awaiting a replay), faithful-mode ghost, touch and on-screen keyboard, coin-op variant, Xmas shareware build, fuel-out and tunnel-crash oracle runs, pixel comparison of the fades, completion text, menus and intro. The Cosmonaut 2 beta keeps the release game code by decision | planned |

## 6. What was deliberately not imported

PortForge, dos_re, generated code blocks, the interpreter, guest-memory
snapshot bridges, ArtifactV2/replay contracts, and Forged's release-export
and repo-layout gates. The PortForge-coupled `skyroads_hooks.hpp` is kept
only as reference (`reference/forged-hooks/`). The development verifier
build (`SKYROADS_BUILD_DEVELOPMENT_VERIFIER`) remains optional and off.

## 7. Provenance

See [PROVENANCE.md](PROVENANCE.md). In short: code under `src/` derived from
Forged is the user's own reconstruction work and carries its correspondence
comments; new code is independently authored; historical Bluemoon source is
referenced from `external/` and never compiled into the product; no original
game data is committed or bundled; redistribution rights for the historical
source and data are unresolved, so the repository stays private.
