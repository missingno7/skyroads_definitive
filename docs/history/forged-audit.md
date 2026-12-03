# Audit: `skyroads_forged` native port as baseline for SkyRoads Definitive

> **Archived (2026-12-01).** An audit of another code base: the `skyroads_forged` repository, whose
> detached native product was the starting point of this one. Its paths, tests, counts and build
> steps are that repository's at that date; nothing below describes SkyRoads Definitive. Kept as the
> source of the historical claims listed in `docs/accuracy/accuracy-report.json`.

Source: `D:\Games\DOS\dos_recosystem\skyroads_forged` @ `c492e7e` (HEAD, clean apart from 3 untracked
`artifacts/` replay JSONs). Audited 2026-12-01. Read-only; all builds/tests were run into a scratch dir.
"PF" = PortForge (`port_forge/` submodule @ `7d3e373`). "EXE" = original `assets/SKYROADS.EXE`
(18,035 B, SHA-256 `ce1b1ec1…ec0f`).

## 0. Verdict (TL;DR)

- `native/` is a real, self-contained C++17 port (24,226 lines, 63 files). The shipping closure does
  **not** include PF headers; the only PF-dependent native file is `skyroads_hooks.hpp`, which is used
  only by `tools/car_inside_tunnel_oracle.cpp`.
- On this workstation it **builds cleanly** (`scripts/build_product.py`, 24/24 Ninja steps, `-Werror`),
  and the SDL smoke and headless runs pass. **26/26 PF-free C++ unit tests pass** when compiled
  standalone with `g++ -I native` (results in section 6).
- **Every target oracle needs PF and the EXE** (`tools/*_oracle.cpp` include `src/platform/dos_rm/*`,
  `src/replay/*`). The headline corpus claim (28,023 ticks) **cannot be rerun**: its verifier, manifest
  and test were deleted in `c95cf2d`, its 34 `rec_20260726_*.pfreplay.json` fixtures are not on disk, and
  `MIGRATION.md` declares v1 recordings invalid.
- Timing: the game programs PIT ch0 with divisor **0x19E4 = 6628**, which gives about 180.02 Hz IRQ0.
  Gameplay physics ticks at **36 Hz**. The display "outer frame" is **30 Hz**, defined as 6 IRQs (the
  PF frame-driver convention). That gives **1 or 2 ticks per displayed frame (2,1,1,1,1)**. Docs that
  say "30 Hz gameplay tick" mislabel the outer frame.
- The architecture is reusable as-is: header-only pure core, an injectable GL API, and an SDL shell.
  The weak spot is `app_sdl.cpp`: 5,543 lines in one translation unit, about 50 `#if
  SKYROADS_ENABLE_DEVELOPMENT_VERIFY` blocks, and replay/oracle timing quirks woven into product paths.

## 1. Inventory and subsystem audit

Line counts are `wc -l`. "Oracle" means a PF + EXE differential tool in `tools/` driven by
`scripts/verify_*.py`. "Unit" means a PF-free `tests/*_test.cpp` (asset path as argv, assets from
`assets/`). No native file contains a TODO, FIXME or HACK marker.

### 1.1 Asset decoders (LZS, pictures, HUD, audio archives)

| File | Lines | Role / original | Verification | Notes |
|---|---:|---|---|---|
| `lzs_decoder.hpp` | 220 | LZS block codec (original `pack.lib`, absent) | indirectly via all archive units | pure; MSB-first tokens, caller gives widths + size |
| `picture_archive.hpp` | 567 | CMAP/PICT `.LZS` records | unit `picture_archive` (12 assets, 13 pics, 542,480 B) ; oracle `picture_hud_target` | pure |
| `hud_segment_archive.hpp` | 161 | `SPEED.DAT`/`OXY_DISP.DAT`/`FUL_DISP.DAT` | unit `hud_segment_archive` (54 segments) ; oracle `picture_hud_target` | pure |
| `intro_animation.hpp` | 309 | `ANIM.LZS` dirty-rect anim (intro.c) | unit `intro_animation` (100 frames/221 patches) | pure |
| `music_archive.hpp` | 450 | `MUZAX.LZS` 10-song directory (`_play_song` 57C4) | unit `music_archive` (40,960 ticks) | pure; full game has 14 songs (comment) |
| `sfx_archive.hpp` | 160 | `SFX.SND` offset table + SB time-constant | unit `gameplay_audio` | pure |
| `gameplay_visual_assets.hpp` | 358 | palette-band install, index rebasing, ship slicing, HUD masks | unit `gameplay_visual_assets` | pure |
| `product_asset_reader.hpp` | 115 | flat logical-name reader interface | unit `product_platform` | std::filesystem only |

Docs: `docs/12-indexed-picture-and-hud-assets.md`, `docs/15-product-systems.md`. These decoders are
strict: they throw on malformed input, and each unit has 8 to 18 negative cases.

### 1.2 Roads archive

| File | Lines | Role / original | Verification |
|---|---:|---|---|
| `roads_archive.hpp` | 333 | `ROADS.LZS`: 31 entries (attract + 30), config (gravity/fuel/oxy), 72-colour palette, 7-lane rows | unit `roads_archive` (31 entries, 4,348 rows, 16 negatives) |
| `road_cell.hpp` | 92 | `get_slab` 1010:04C0 word layout | via gameplay units; oracle `process_slab`/`car_inside_*` |
| `tunnel_profile.hpp` | 53 | 38 tunnel words at DS:004C/DS:0098 (tables extracted from EXE data) | unit `trek_archive` |

Correspondence: `roads/convroad.c` and `makeroad/makeroad.c`. Entry 16 matches `ahti_3.bk`, not
`ahti_3.ro` (`docs/03-original-source-correspondence.md`).

### 1.3 TREKDAT and projection

| File | Lines | Role / original | Verification |
|---|---:|---|---|
| `trek_archive.hpp` | 535 | 8 preprojected phases; compact stream plus `initvid` expansion (`_load_trekdat` 00BB, `_initvid` 2CCE) | unit `trek_archive` (8 phases, 8,320 shapes, 18 malformed) ; oracle `trek_initvid` |
| `product_presentation.cpp/.hpp` | 178/146 | `ProductRecoveredProjection`: a continuous fit of TREKDAT pseudo-perspective (`lens_gain` 15.342, `horizon_y` 32.59, `vanishing_depth` 7.725, …) | unit `product_presentation` |

Limitation (docs 17 and 20): the continuous lens is a fitted model. It is **not target-pixel-verified
above 320x200**. At exactly 320x200 with widescreen off, enhanced mode falls back to the indexed raster.

### 1.4 Gameplay core and physics

| File | Lines | Original (target addr; source fn) | Verification |
|---|---:|---|---|
| `gameplay_core.hpp` | 848 | `game_body` inner tick 1010:2324..2AF8 | unit `gameplay_core` ; oracle `gameplay_tick` |
| `process_slab.hpp` | 186 | `_process_slab` 1B49: surfaces (fire/kill, supplies 0x09, brake, speed, slippery=8) | unit + oracle `process_slab` |
| `change_coordinates.hpp` | 302 | `_change_coordinates` 186B: 5-sample swept move + per-axis refine | unit + oracle |
| `car_inside_something.hpp` / `car_inside_building.hpp` | 269/181 | 1732 / 1631: collision | unit + oracle |
| `car_inside_tunnel.hpp` | 181 | 0533 (exact entry) | unit + oracle (14-case gate) |
| `sfx_event.hpp` | 24 | SFX selector vocabulary (`_gen_sound_fx` 03C2) | — |

Fixed point:
- `x`/track is a 32-bit 16.16 road-row value. `y`/cross is 1/128 px and `z`/height is 1/128 px
  (deck 0x2800).
- `forward_velocity` is 16.16 rows per tick, max 0x2AAA.
- Explicit wrap helpers (`wrap_i16`, `wrap_i32`, `signed_divide_i32_to_i16`) reproduce 16-bit
  semantics.

Constants (`gameplay_core.hpp:132-156`):

| Quantity | Value |
|---|---|
| Jump impulse | 0x480 |
| Terminal fall | −106 |
| Gravity | config, range 4..20 |

Resources are consumed per 36 Hz tick:
- `oxygen_divisor = oxygen_time * 36` (`gameplay_core.hpp:773-779`).
- fuel uses `kMaxFuel / fuel_distance * forward_velocity >> 16` (`:782-793`).

Crash types run 0..7. There is **no RNG in gameplay**.

Known variant divergences vs the historical `game.c` are documented in
`docs/05-game-body-recovery-plan.md:88-105`: no `wait_retrace`, no show-level timer, and no coin-op
code. Source↔target offsets are +0xAD for helpers and +0x1C for the renderer
(`docs/03-original-source-correspondence.md`).

### 1.5 Jump planning

`jump_planning.hpp` (399 lines) covers `slab_bad` 1C62, `simulate_jump` 1CCD and `adjust_jump` 1DFA.
It has a unit test and an oracle `jump_planning` (8/9/9 adversarial cases, 35,579 target instructions;
`docs/03` section "How this changes"). The product enables `adjust_jumps=true` for every road
(`app_sdl.cpp:5244-5253`, a sky2.c global).

### 1.6 Session, game parent, progression

| File | Lines | Original | Verification |
|---|---:|---|---|
| `gameplay_session.hpp` | 456 | `_game_body` 1FD9..2B0E (target is 0x91 B shorter than source) | unit `gameplay_session` ; oracle `gameplay_session` (natural 100 outer / 119 ticks, directed cases) |
| `gameplay_game.hpp` | 315 | `_game` 2B3D: setup, fades (36 ticks), completion delay 27 ticks | unit `gameplay_game` ; oracle `gameplay_game` |
| `gameplay_completion_raster.hpp` | 106 | text()/putv_char BIOS 8x8 completion text | unit (via game test) |
| `app_product.hpp/.cpp` | 222/484 | `run_product_level`: host adapter around session; owns the virtual 36 Hz clock | unit `product_platform`; headless |
| `product_config.hpp` | 244 | 66-byte `SKYROADS.CFG` (`_load_cfg` 5737, `_make_crc` 56DF, weak checksum quirk) | unit `product_flow` |

Progression is `road_completed[30]` words in `SKYROADS.CFG`.

### 1.7 Demo playback and recording

- `demo_recording.hpp` (168 lines) is a strict `DEMO.REC` decoder: 6,398 records, keyed by forward
  progress.
- `demo_controller.hpp` (37 lines) maps those records to `InputActions`.
- Verification: unit `demo_recording` and oracle `demo_controls`.
- **No demo/run recorder exists** in the product. The attract road is archive 0.

### 1.8 RNG

The only RNG is host-side, at `app_sdl.cpp:5304-5307`:
`random_ = random_*1103515245 + 12345; return random_>>16`, seeded `0x534B5952` (`:5434`).

- Its only use is road-music selection (`product_flow.hpp:183-192`, `target_road_music_index`).
- It is **not** Borland `random()`, so the music order differs from DOS. This is not documented as a
  limitation.
- *Resolved in Definitive (2026-12-02):* the original does not use Borland `random()` either.
  `sky2.c` `rnd()` reads the low bytes of PIT counters 0 and 1 and mixes them into one byte
  (0..255), i.e. timing noise; the DOS order differs on every play and cannot be reproduced.
  Definitive draws a fresh byte per pick (`ProductTimerNoise`, seeded from host entropy; fixed in
  smoke runs), which keeps the one-byte bias toward the first songs.
- Gameplay is deterministic and RNG-free.

### 1.9 Timing

See section 2. Code lives in:
- `product_flow.hpp:19-180`: constants, `ProductFixedClock`, `ProductOuterFrameCadence`.
- `gameplay_audio.hpp:22-24`.
- `app_product.cpp:178-195`.
- `app_sdl.cpp:1668-1797`.

### 1.10 Faithful indexed renderer

| File | Lines | Original | Verification |
|---|---:|---|---|
| `faithful_video.hpp` | 1503 | `_video` 2D1F, `_plate` 2E6C, `_vgadrwl/r` 3153/3190, `_carmask` 32C1, `_findfrg0` 364F, `_copysprite` 3A22; 320x138 playfield, copydif two-page presenter | unit `faithful_video` (31 roads × 8 phases) ; oracle `faithful_video` |
| `faithful_frame.hpp` | 497 | full 320x200: 62-row dashboard, gauges, gravity digits, warning lamps, 256-entry DAC | unit `faithful_frame` (248 frames) ; oracle `faithful_frame` (34 cases, 2,176,000 px, 0 diff) |

Limitations (`docs/20-source-assisted-port-final-report.md:304-336`):
- Only **one** live palette was compared against the target.
- Completion text, unskipped title variants and EGA output are not target-compared.

### 1.11 GLES3 enhanced renderer and scene mesh

| File | Lines | Role |
|---|---:|---|
| `gameplay_scene.hpp` | 481 | immutable semantic snapshot of state plus decoded geometry (29,316 cells across 30 levels) |
| `product_scene_mesh.hpp/.cpp` | 130/697 | whole-level VBO/IBO; +X lane, +Y up, +Z row; semantic face roles, palette materials |
| `gles3_renderer.hpp/.cpp` | 275/778 | ES3 shaders; faithful = R8UI index texture + 256x1 palette LUT; enhanced = depth-tested mesh + raster layers; context-loss handling |
| `sdl_gles3_api.hpp/.cpp` | 77/249 | the only TU with `<GLES3/gl3.h>` besides `app_sdl.cpp` |
| `product_runtime_settings.hpp` | 214 | presentation mode, aspect, widescreen, interpolation, frame cap, stereo, mute (versioned record) |

Verification:
- Unit `product_presentation` runs against a fake GL API. It needs `gles3_renderer.cpp` linked, and
  reports 362,532 vertices and 543,798 indices. **Docs say 362,504/543,756**, so the doc counts are
  stale.
- `tests/gles3_hidden_context_smoke.cpp` uses real ANGLE.
- There is no target verification of enhanced output.
- `SDL_GL_SetSwapInterval(0)` (`app_sdl.cpp:2230`): there is no vsync, and pacing is a software cap.

### 1.12 Interpolation

- `ProductInterpolationContract` lives in `product_presentation.hpp:62-100`.
- Camera and ship/shadow positions are lerped between the **previous and current displayed (30 Hz)
  frames**. Palette, HUD and crash are discrete.
- Alpha = `(now − start) / (next_tick − start)` (`app_sdl.cpp:1743-1750`). This adds about one outer
  frame of display latency.
- Faithful mode, cold replay and smoke present once per boundary.

### 1.13 HUD

- Faithful: `faithful_frame.hpp` plus `hud_segment_archive.hpp`.
- Enhanced: the HUD is the **indexed 320x200 raster composited over the 3D scene**. DASHBRD rows
  129..138 are colour-keyed and rows below 138 are opaque (`app_sdl.cpp:3684-3700`).
- There is no vector or high-resolution HUD.

### 1.14 Intro, menus, product flow

| File | Lines | Role |
|---|---:|---|
| `product_flow.hpp` | 576 | platform-neutral state machine Intro→MainMenu/Settings/Help/LevelSelect/Attract/Player/Exit; emits effects (PlaySong, Draw*, Start*, SaveConfig, Quit); mirrors sky2.c/intro.c |
| `product_ui.hpp` | 277 | indexed menu composition plus a **tiny authored overlay font** (non-original, for the F1 settings overlay) |
| `product_intro_pcm.hpp` | 103 | `INTRO.SND` at SB TC 90 → 48 kHz (255,773 frames) |
| `app_sdl.cpp` `show_*` | ~450 | menu/level-select fades with per-replay phase hacks (`4726-5174`) |

Verification:
- Unit `product_flow`.
- 4 cold replays (3,194 frames, 0 RGB mismatch; `docs/20-source-assisted-port-final-report.md:338-371`).
  The tapes are **not on disk** and are regenerated only through PF.

Limits stated in the docs:
- Unskipped title-card paths, help, settings and completion variants are not target-compared.
- The overlay is not original.

### 1.15 Music, OPL3, SFX and PCM mixing

| File | Lines | Original | Verification |
|---|---:|---|---|
| `music_sequencer.hpp` | 377 | `adltick` 5A55 / `_stop` 58A5 → ordered OPL2 register writes per 180 Hz tick | unit `music_archive` ; oracle `music_product` (40,960 ticks, 13,170 writes) |
| `product_music_mixer.hpp/.cpp` | 174/262 | rational 180 Hz in 48 kHz (267/267/266 frames), Nuked OPL3 1.8 | unit `product_music_mixer` |
| `product/third_party/nuked_opl3/opl3.c` | 1530 | LGPL-2.1+ vendored copy (from `port_forge/third_party`) | — |
| `gameplay_audio.hpp` | 297 | SB dispatch plus PC-speaker divisor model (+2 quirk), timer ISR body 3B22..3B51 | unit + oracle `gameplay_audio` (11 cases, 25,790 PCM B) |
| `product_audio_mixer.hpp/.cpp` | 226/409 | 48 kHz s16 stereo; SPSC 16-entry rings; centered mono; opt-in Q15 pan | unit `product_audio_mixer` |

Limitations:
- **PC-speaker output is not synthesized.** The product hard-codes the `SoundBlaster` backend
  (`app_sdl.cpp:2973`).
- OPL output is not claimed to match a physical AdLib waveform.
- SB resampling is a nearest/rational integer path (no filter).

### 1.16 Input (keyboard, gamepad, touch)

- `product_input.hpp` (161 lines) aggregates `ProductAction` semantic input with per-source held
  state.
- Keyboard mapping is hard-coded at `app_sdl.cpp:2481-2502`: arrows/WASD, Space, Return/KP Enter, Esc,
  F1/Tab/P for the overlay.
- Gamepad mapping (`:2518-2575`): D-pad, South, East, Start, axes. Hotplug is handled.
- Touch: `product/android/native/android_touch_controls.hpp` (212 lines, pure). Swipe = arrow, tap =
  Return, Back = Esc. Unit `android_touch_controls` passes.
- There is no rebinding and no on-screen gameplay touch controls ("deliberately not part of this
  proof", `product/android/README.md`).
- Config devices Joystick/Mouse map to session devices, but there is no real mouse-steer path in SDL.

### 1.17 Persistence and config

`ProductPersistence` (`app_sdl.cpp:573-642`):
- Location: `SDL_GetPrefPath("SkyRoadsForged","SkyRoads")`.
- Files: `SKYROADS.CFG` (66-byte DOS-compatible) and `SKYROADS.PORT.CFG` (runtime settings).
- The first run falls back to `assets/SKYROADS.CFG`.
- Writes are disabled in smoke, replay and snapshot modes.

### 1.18 Android scaffold

- `product/android/` contains Gradle 8.11.1, AGP 8.10.1, NDK 27.0.12077973, API 36/min 21,
  `SkyRoadsActivity.java` (133 lines), and the manifest.
- Scripts: `scripts/android/*.ps1`.
- The same CMake builds `libmain.so` with `SKYROADS_PRODUCT_PACKAGED_ASSETS=1` and
  `SKYROADS_PRODUCT_DEFAULT_ENHANCED=1`.
- **APKs exist**: `dist/skyroads.apk` (5.3 MB, Jul 31) and
  `product/android/app/build/outputs/apk/debug/app-debug.apk`. The final report's "no APK claimed" is
  stale. Device validation is undocumented.

### 1.19 Snapshot import (verifier-only)

- Files: `product_snapshot.hpp` (329 lines) and `native_import_state.hpp` (53 lines).
- Fixture format: `SKYROADS_NATIVE_IMPORT_FIXTURE_V4`, a one-way import at `1010:22F8`.
- The fixtures are produced by `tools/port_snapshot_bridge.cpp` (PF). **None are on disk.**
- Compiled only into `skyroads-verifier` (`--native-snapshot`).
- Claimed result: 11,005 boundaries, 0 divergence (`docs/20-source-assisted-port-final-report.md:373-410`).
  **Not rerunnable without PF.**

### 1.20 Replay (verifier-only)

- Files: `product_replay.hpp` (304 lines) and `product_cold_replay.hpp` (306 lines, V1–V4 tapes).
- Only `skyroads-verifier` uses them (`--oracle-replay`); about 50 `#if
  SKYROADS_ENABLE_DEVELOPMENT_VERIFY` blocks in `app_sdl.cpp` gate them.
- `scripts/play.py`, `record_replay.py` and `replay.py` drive the **PF** ArtifactV2 oracle, not the
  native product.
- **There is no user-facing replay record/playback** in the product.

### 1.21 Dead or lab-only native files (exclude from a new baseline)

| File | Lines | Status |
|---|---:|---|
| `skyroads_hooks.hpp` | 756 | includes PF `src/platform/dos_rm/native_hooks.hpp`; only `tools/car_inside_tunnel_oracle.cpp` and `scripts/build_native.py` |
| `long_math.hpp`, `rle_sprite.hpp`, `road_decoration.hpp`, `sprite_blit.hpp` | 48/185/75/67 | only included by `skyroads_hooks.hpp` |
| `scene.hpp` | 164 | guest-memory observer from the older project; **no includer** |
| `app_headless.cpp` | 493 | headless deterministic CLI (useful as a regression harness) |

Globals and coupling: a grep found no mutable namespace-scope globals. All state lives in class
members. Every pure module is header-only except the mixers, the presentation/mesh/renderer `.cpp`
files and `app_product.cpp`. No native file references PF paths or private absolute paths. The one
exception is `skyroads_hooks.hpp`, which is excluded.

## 2. Q1: "30 Hz vs 36 Hz" timing

### Facts from code

| Item | Value | Where |
|---|---|---|
| PIT ch0 reload programmed by the game | `0x19E4` = 6628 → 1,193,182 / 6628 = **180.02 Hz** IRQ0 | `native/gameplay_audio.hpp:22-23`; `docs/13-faithful-gameplay-audio.md:80-82` ("original 6,628-count PIT channel-0 setup yields approximately 180 IRQs") |
| ISR divider `TimCnt` | starts 0; `Time++` when TimCnt is 0 or 5; decrement; underflow → 9 | `product_flow.hpp:136-180`; `gameplay_audio.hpp:256-276` |
| Game clock `Time` | **36 Hz** (2 per 10 IRQs) | `product_flow.hpp:19` `kProductLogicalTicksPerSecond = 36` |
| Physics tick | one `gameplay_tick` per `Time` increment (`computed_time < clock` loop) | `gameplay_session.hpp:405-440` |
| Oxygen scaling | `oxygen_time * 36` per second | `gameplay_core.hpp:773-774` |
| Music | `adltick` every IRQ, **180 Hz** | `product_music_mixer.hpp:22`; `docs/15-product-systems.md:161-163` |
| "Outer frame" | **30 Hz** = `kProductTimerIrqsPerOuterFrame = 6` IRQs | `product_flow.hpp:20-22` |
| Ticks per displayed frame | `advance_outer_frame()` → **2,1,1,1,1** (6 ticks / 5 frames) | `product_flow.hpp:137-170`; `app_product.cpp:178-195` |
| Fades / delays | in 36 Hz ticks (fade 36, completion delay 27) | `gameplay_game.hpp:101-102` |

### Where the 30 Hz comes from

It is **not** in the target game loop.
- `game_body` displays a frame, waits until `Time` changes (`wait_while_clock_equals`,
  `gameplay_session.hpp:402-404`), then runs all due 36 Hz ticks.
- The target has no `wait_retrace` (`docs/05-game-body-recovery-plan.md:97-98`).
- On a fast DOS machine this displays **up to 36 fps with 1 tick per frame**. On a slow machine it
  shows larger tick batches.

30 Hz is PortForge's semantic frame:
- `game.json:55-62` sets `"simulation_hz": 30` with `semantic_point_hz 1010:2324: 30`.
- `docs/02-faithful-foundation-audit.md:484` says "six IRQs per 30 Hz semantic frame".
- The oracle corpus was sampled at that cadence.

The native product hard-codes it:
- The host clock (`app_product.cpp:124-137`) advances **only** in `display_controls`, by 6 IRQs per
  displayed frame.
- So the port reproduces the *emulated* timeline: 30 fps, with 1 or 2 ticks per frame.

### How the SDL product paces gameplay

`ProductPlatform::wait_until_next_outer_frame` (`app_sdl.cpp:1668-1797`):
- Deadline `next_tick_ns_ += 1e9/30`, with the integer remainder carried (`:1708-1720`).
- It busy-waits and sleeps, pumping events (`:1721-1779`).
- An anti-burst reset applies if more than one frame late (`:1781-1786`).
- In enhanced mode, intermediate presents run at a cap with an interpolation alpha (`:1733-1762`).
- In faithful mode there is one present per frame.

Other pacing points:
- Foreground rebases the deadline (`:2211-2222`).
- Cold-replay mode replaces wall time with an ordinal clock: `replay_ordinal()` `:1896-1910` and
  `wait_for_cold_replay_ordinal` `:1198-1224`. These include a one-IRQ phase offset of `1e9/180`.
- Fades and intro use `kProductLogicalTicksPerSecond` (`:1497-1501`). Road-end waits `1e9/36` per
  page (`:3537-3541`).

Global TimCnt phase carry-over between levels:
- `gameplay_timer_count_phase()` (`app_sdl.cpp:1163-1196`) derives the phase from elapsed time × 180
  Hz.
- `docs/20-sdl-product.md:11-15` describes it.

### Terminology inconsistencies to fix in Definitive

- `docs/17-enhanced-gpu-presentation.md:61`, `docs/20-source-assisted-port-final-report.md:435,490`
  and `app_sdl.cpp:2231` say "30 Hz outer gameplay **tick**". Physics actually ticks at 36 Hz; 30 Hz
  is the display/input-sample frame.
- `docs/02-faithful-foundation-audit.md:592` says "fixed 30 Hz simulation". That is incorrect in the
  same way.
- `docs/20-sdl-product.md:13` says cadence "2,1,1,2,…". The code yields 2,1,1,1,1.
- The TPS overlay counts outer frames (`note_gameplay_tick` is called once per frame wait,
  `app_sdl.cpp:1707`, `2330`). It shows about 30, not 36.
- The headless and smoke "ticks=" fields count **control reads** (`read_controls`,
  `app_product.cpp:198-202`). That is one per displayed frame for keyboard and one per tick for demo,
  so these are not physics ticks either. For example, headless reports `frames=51 ticks=51`.
- The product assumes exactly 180/36/30 Hz. The true values are 180.0214, 36.0043 and 30.0036 Hz, an
  error of 0.012%. This is only relevant for long-run A/V sync against DOS captures.
- Input is sampled once per displayed frame for keyboard (`gameplay_session.hpp:405-407`), so
  steering resolution is 30 Hz.

## 3. Q2: "28,023 accepted gameplay ticks, zero mismatches"

### Where it is documented

- `docs/16-gameplay-collapse-and-detachment.md:150-164`: "ticks in each lane=28023 …
  mismatches=0".
- `docs/20-source-assisted-port-final-report.md:263-281`: the same table.
- Excluded recordings: 1 checkpoint divergence, 1 with no tick, 2 without a base snapshot.

### Fixtures and tooling (from the deleted manifest `git show c95cf2d^:recovery/gameplay-replay-corpus.json`)

| Item | Path | Exists? |
|---|---|---|
| Corpus glob | `artifacts/replays/rec_20260726_*.pfreplay.json` (34 discovered, 32 base-bound, 30 accepted) | **No.** `artifacts/replays/` does not exist; `artifacts/*` is gitignored; no `rec_20260726_*` found under `D:\Games\DOS` (depth ≤ 6) |
| Base snapshots | `rec_20260726_HHMMSS_base.pfsnapshot` (×32) | **No** |
| Manifest | `recovery/gameplay-replay-corpus.json` (1,396 lines) | deleted in `c95cf2d` (2026-08-01); in git history |
| Verifier | `scripts/verify_gameplay_replay_corpus.py` (854 lines) | deleted in `c95cf2d`; only `.pyc` remains |
| Test | `tests/gameplay_replay_corpus_test.py` | deleted |
| Corpus doc | `docs/11-gameplay-replay-corpus.md` | deleted |
| Related native-import suffix gate | `scripts/verify_native_import_suffix.py`, `tools/native_import_suffix_oracle.cpp` (2,233 lines), `recovery/native-import-replay-corpus.json` | deleted in `c95cf2d` |

The manifest target is `assets/SKYROADS.EXE`. Its acceptance policy requires PF lanes (tick projected,
tick chained, session chained) at target IP `1010:2324`.

`MIGRATION.md` says that all `portforge-replay-v1` recordings are invalidated and "must not be …
replayed, or used to mint current evidence".

### Can it be rerun without PF?

**No.**
- The fixtures are gone and the verifier is deleted.
- The design inherently needs the PF real-mode oracle and the EXE.
- `docs/16:211-213` still tells readers to run the deleted script.
- `tests/gameplay_session_island_test.py:12` calls the deleted `scripts/check_gameplay_session_island.py`
  and is **broken**.

Surviving replay data is all PF ArtifactV2:
- `artifacts/replays-v2/` (2.6 MB): `oracle_boot_smoke_v2/v4`, `scripted_smoke_v2`, `transitions_test_…`,
  `generated_materialization_*`.
- `artifacts/replay-evidence-v3/` (21 MB).
- `artifacts/snapshots/*.pfsnapshot` (27 MB).

Treat 28,023 as historical evidence only. The PF-free regression that remains is:
- the unit tests;
- `skyroads-product-headless` digests;
- `scripts/test_detached_product.py`, whose severance build is PF-free.

## 4. Q3: pure headers and dependency graph

Pure means no SDL, GL or PF; std C++17 only, with `<atomic>` in the mixer and `<filesystem>` in the
reader and snapshot code. Every file under `native/` is pure **except**:
- `app_sdl.cpp` (SDL3, GLES3);
- `sdl_gles3_api.cpp` (GLES3);
- `skyroads_hooks.hpp` (PF).

`gles3_renderer.*` has no GL include: the API is injected through `Gles3Api`. `product_music_mixer.hpp`
includes `opl3.h` (vendored C).

### Proposed library split

| Library | Files |
|---|---|
| **assets** | `lzs_decoder`, `picture_archive`, `roads_archive`, `road_cell`, `trek_archive`, `tunnel_profile`, `hud_segment_archive`, `music_archive`, `sfx_archive`, `sfx_event`, `intro_animation`, `demo_recording`, `product_asset_reader`, `product_config` |
| **game** (core) | `car_inside_building`, `car_inside_something`, `car_inside_tunnel`, `change_coordinates`, `process_slab`, `jump_planning`, `gameplay_core`, `gameplay_session`, `gameplay_game`, `demo_controller`, `product_flow`, `app_product.hpp/.cpp` (with `native_import_state` dependency, see below) |
| **faithful render** (pure, CPU) | `gameplay_visual_assets`, `faithful_video`, `faithful_frame`, `gameplay_completion_raster`, `product_ui` |
| **audio** (pure) | `gameplay_audio`, `music_sequencer`, `product_audio_mixer.*`, `product_music_mixer.*` + `opl3.c`, `product_intro_pcm` |
| **presentation** (pure, GL-agnostic) | `gameplay_scene`, `product_scene_mesh.*`, `product_presentation.*`, `gles3_renderer.*`, `product_runtime_settings`, `product_platform_defaults`, `product_input`, `android_touch_controls` |
| platform | `sdl_gles3_api.*`, `app_sdl.cpp` |
| dev-only | `product_replay`, `product_cold_replay`, `product_snapshot`, `native_import_state` |

Coupling issues:
- `app_product.hpp` includes `native_import_state.hpp`, which pulls in `faithful_video.hpp`. That
  makes the core depend on the faithful renderer. Split it.
- `product_runtime_settings.hpp` includes `product_presentation.hpp`, which pulls in the scene and
  mesh. Settings should not pull geometry.

### Include graph (native-local only)

```
lzs_decoder ─┬─ picture_archive ─┬─ intro_animation
             │                   ├─ product_ui ◄─ gameplay_visual_assets
             │                   └─ gameplay_visual_assets ◄─ hud_segment_archive, roads_archive
             ├─ roads_archive ◄── road_cell
             ├─ trek_archive ◄── faithful_video ◄── faithful_frame (+gameplay_core, gameplay_visual_assets)
             ├─ hud_segment_archive
             ├─ music_archive ◄─ music_sequencer ◄─ product_music_mixer (+product_audio_mixer, opl3.h)
             │                └─ product_flow (+product_config) ◄─ product_input (+gameplay_core)
             │                                                   ◄─ android_touch_controls
             └─ sfx_archive (+sfx_event) ◄─ gameplay_audio ◄─ product_audio_mixer ◄─ product_intro_pcm
road_cell ◄─ car_inside_tunnel, car_inside_something(+car_inside_building) ◄─ change_coordinates
road_cell, jump_planning, process_slab(+sfx_event), change_coordinates, car_inside_* ◄─ gameplay_core
gameplay_core ◄─ gameplay_session ◄─ gameplay_game ◄─ gameplay_completion_raster(+visual_assets)
gameplay_core ◄─ demo_controller (+demo_recording); product_replay ◄─ product_cold_replay(+config,+visual_assets)
gameplay_core+session+visual_assets+roads ◄─ gameplay_scene ◄─ product_scene_mesh ◄─ product_presentation
product_presentation ◄─ product_runtime_settings ◄─ product_platform_defaults
faithful_video+visual_assets+product_presentation ◄─ gles3_renderer ◄─ sdl_gles3_api
faithful_video+gameplay_session ◄─ native_import_state ◄─ app_product.hpp (+game, visual_assets, asset_reader,
                                                          roads, trek, tunnel_profile) ; ◄─ product_snapshot
app_product.cpp: +hud_segment_archive, picture_archive, product_flow
app_sdl.cpp: everything above + SDL3 + GLES3
```

## 5. Q4: `app_sdl.cpp` structure (5,543 lines)

| Lines | Unit | Responsibility |
|---|---|---|
| 60-298 | helpers, `ProductOptions`, `parse_options` | CLI: `--assets --hidden --no-audio --enhanced --faithful --no-interpolation --no-performance-overlay --original-resolution --no-widescreen --vga-aspect --capture-frame --smoke-frames --smoke-level`; verifier-only `--oracle-replay --native-snapshot --snapshot-frames --replay-realtime` |
| 299-397 | `SdlAssetReader`, `default_asset_directory` | assets via `SDL_IOFromFile`; default `SDL_GetBasePath()/assets`; Android packaged (empty dir means the asset manager); names must be flat |
| 409-572 | `ProductUiAssets`, `ProductContent` | load and validate all 27 product assets once at startup |
| 573-642 | `ProductPersistence` | `SDL_GetPrefPath("SkyRoadsForged","SkyRoads")` → `SKYROADS.CFG`, `SKYROADS.PORT.CFG` |
| 644-914 | `SdlAudioOutput` | `SDL_OpenAudioDeviceStream` 48 kHz s16 stereo; callback mixes SFX + music + intro PCM |
| 915-2887 | `ProductPlatform` (~2,000 lines) | window/GL context, event pump, lifecycle (bg/fg, context recreation), present paths (`present_indexed`, `fade_indexed`, `present_gameplay`), **outer-frame pacing** (1668), settings overlay, cold-replay and import verification (dev), gamepad/touch, performance overlay |
| 2888-3037 | `GameplayBridgeState`, `SdlGameplayInput`, `SdlGameplayAudio` | adapters to `AppInputAdapter` / `AppAudioAdapter` |
| 3038-4459 | `SdlGameplayVideo` (~1,400 lines) | `AppVideoAdapter`: `begin_level`, palette transitions with replay-phase special cases, `draw_gameplay_frame` (faithful render + enhanced packet), `draw_gameplay_controls` (frame wait), road-end, completion, `present(alpha)` |
| 4460-5442 | `ProductApplication` | `run()` screen loop, `run_snapshot` (dev), `show_*` menu/intro transitions, `apply_effects`, `run_road`, `next_random`, `run_smoke` |
| 5443-5543 | `SdlLifetime`, `main` | SDL init (on Windows: force EGL/GLES, pin `d3d11.dll`), load config/settings/content, construct, `run()` |

### Control flow

`main` → `ProductApplication::run()`.

The loop is `while (!quitting && screen != Exit)` (`:4536-4650`):
- **Intro** → `show_intro()`.
- **Attract / Player** → `run_road()` → `skyroads::run_product_level()` (blocking, `app_product.cpp`).
- **Menus**: present or fade the indexed surface, pump events, call
  `flow_.input(cmd, next_random())`, then `SDL_Delay(8)`. Menus are polled at about 120 Hz rather than
  paced by ticks.

Gameplay is **inverted control**: the pure session loop calls host callbacks.
- `display_frame` → `SdlGameplayVideo::draw_gameplay_frame` renders and builds the enhanced packet.
- `display_controls` → `draw_gameplay_controls` → `ProductPlatform::wait_until_next_outer_frame`.
  This **blocks until the next 30 Hz deadline** and runs interpolated presents meanwhile.
- The session then advances the virtual clock by 6 IRQs, runs 1–2 `gameplay_tick`s, and loops.

Ticks happen inside `gameplay_session.hpp`; rendering happens inside the wait callback. The SDL
event pump runs inside the waits. Gameplay therefore cannot be stepped from an external main loop
without restructuring. This matters for Definitive (for example Emscripten, or a single-threaded
fixed-step loop).

Verifier-only code is about 50 `#if SKYROADS_ENABLE_DEVELOPMENT_VERIFY` blocks. Product paths also
contain replay-calibrated special cases: fade step skips `step % 6 == 3`, cold-boot 8-frame hold, and
selector phase shifts at `:1478-1527` and `:4760-4860`.

## 6. Q5: build

### Toolchain as resolved by `scripts/build_product.py`

From `build/product-sdl/CMakeCache.txt` and a fresh scratch build:

| Tool | Resolved location |
|---|---|
| CMake | `C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe` (after PATH) |
| Ninja | `…\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe` |
| Compiler | `C:\msys64\mingw64\bin\gcc.exe` / `g++.exe` (GNU 12.2.0), or `$CC`/`$CXX` |
| SDL3 | `SDL3_ROOT`, else `<repo>/build/deps/sdl3/mingw64` (SDL 3.4.10; `lib/cmake/SDL3`, `bin/SDL3.dll`); passed as `CMAKE_PREFIX_PATH` |
| ANGLE | `SKYROADS_ANGLE_ROOT`, else `<repo>/build/angle-audit-new/root/mingw64` (unpacked MSYS2 `angle.pkg.tar.zst` r25748), else `C:\msys64\mingw64` |
| GLES headers | `SKYROADS_GLES_INCLUDE_DIR` = `C:/msys64/mingw64/include` (the audited ANGLE root lacks headers) |

Release pins (`docs/19-local-port-release.md:74`): SDL3 3.4.10-1, ANGLE 2.1.r25748.890b5d8f-3, GCC
runtime 16.1.0-5, winpthread, zlib 1.3.2-2.

CMake targets (`product/CMakeLists.txt`, 287 lines):
- `skyroads-gameplay-product` (static, `app_product.cpp`).
- `skyroads-gameplay-verifier`.
- `skyroads-product-headless`.
- `skyroads` (exe, or SHARED `libmain` on Android).
- `skyroads-verifier`.

Flags: `-Wall -Wextra -Werror -pedantic`, and `-static-libgcc/-static-libstdc++` on MinGW.

### Current state (verified 2026-12-01)

- The full configure and build into a scratch directory succeeded: 24/24 steps, 0 warnings, producing
  `skyroads.exe` (3,518,275 B), `skyroads-verifier.exe` and `skyroads-product-headless.exe`.
- The smoke run `skyroads.exe --assets assets --smoke-frames 100 --hidden --no-audio` (with SDL3 and
  ANGLE `bin` on PATH) exited 0 and printed
  `SKYROADS_SDL_SMOKE_V1 … draws=faithful+enhanced context_generations=2 assets=27`.
- Headless: `--level 30 --ticks 500 --pattern slalom` → deterministic digest line.
- Unit tests compiled standalone (`g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -I native`):
  **all 26 pass**. The set is: android_touch_controls, car_inside_something, car_inside_tunnel,
  change_coordinates, demo_recording, faithful_frame, faithful_video, gameplay_audio, gameplay_core,
  gameplay_game, gameplay_scene, gameplay_session, gameplay_visual_assets, hud_segment_archive,
  intro_animation, jump_planning, music_archive, picture_archive, process_slab, product_audio_mixer,
  product_flow, product_music_mixer, product_platform, product_presentation, roads_archive,
  trek_archive.
- Not run: `gles3_hidden_context_smoke` and the PF oracles.
- The repo's own `scripts/test_*.py` write into `<repo>/build`, so use a scratch copy.

### What is needed outside this repo

1. Copy `native/` minus the dead and lab-only files (section 1.21), plus
   `product/third_party/nuked_opl3/` and `product/android/native/android_touch_controls.hpp`.
2. Provide SDL3 ≥ 3.4 (a CMake package), GLES3 headers, and an EGL/GLESv2 implementation (ANGLE on
   Windows; native GLES on Android/Linux).
3. Remove the Windows-only assumptions: `NO_DEFAULT_PATH` ANGLE lookup and
   `SDL_HINT_OPENGL_ES_DRIVER`/`SDL_HINT_VIDEO_FORCE_EGL`. Keep the `d3d11.dll` pin in `SdlLifetime`.
4. Supply user-provided original data (27 files; `SKYROADS.EXE` not needed) under `<exe>/assets` or
   via `--assets`. The data is **not** redistributable (`docs/03` licensing section).
5. Optionally keep `SKYROADS_BUILD_DEVELOPMENT_VERIFIER=OFF`. It has no value without PF fixtures.
6. Rebuild the vendored ANGLE yourself. `build/angle-audit-new` is an unpacked MSYS2 package that is
   not tracked in git.

## 7. Recommendations for SkyRoads Definitive

- Adopt the pure layers wholesale: assets, game core, faithful CPU renderer, audio core, scene/mesh,
  and the injectable GLES renderer. They are well factored, tested, PF-free and header-only.
- Rewrite the shell rather than port `app_sdl.cpp`:
  - Make the session steppable, without blocking host callbacks.
  - Own an explicit 180 Hz IRQ accumulator, and derive the 36 Hz Time and the display cadence from it.
  - Decide deliberately whether to keep the PF-observed 30 fps / 6-IRQ display or allow the
    target-loop behaviour (up to 36 fps, one tick per frame).
  - Drop the replay-calibrated fade hacks unless a new PF-free oracle needs them.
- Rename the docs and code terminology: "tick" = 36 Hz Time increment, "frame" = displayed page,
  "IRQ" = 180 Hz.
- ~~Replace the music-selection LCG with Borland `random()` semantics~~: the original uses PIT
  timing noise, not `random()` (see 1.8); done as a fresh one-byte sample per pick.
- Re-establish verification PF-free. Export golden traces once from PF (tick-state streams per road,
  and frame digests) into a small committed fixture format the new project owns. The existing corpus
  evidence cannot be regenerated without the PF oracle and the EXE, and its fixtures are gone.
