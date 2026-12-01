# Test suite audit

The C++ regression tests of the Forged detached native product
(`skyroads_forged/tests/*.cpp`) are ported into `tests/` unchanged: the
includes were already flat and resolve through the engine include path, and
no source edit was needed. What Forged's `scripts/test_*.py` wrappers checked
*around* each binary (pinned input digests, exact or marker stdout records,
output-file digests, repeated-run determinism) is kept, without Python, by
`tests/run_test.cmake` (a CTest driver script) and `tests/digest_check.cpp`
(SHA-256 of output files and of their consecutive segments, using
`src/core/hash.hpp`). Expected output digests are transcribed verbatim from
the Forged scripts into `tests/expected/*.digests`. No assertion was weakened.

## Running

```sh
source tools/env.sh
cmake -S . -B build-tests -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure   # -L unit | -L assets | -L gpu
```

* Game data: `SKYROADS_TEST_GAME_DIR`, set on every test through CTest
  `ENVIRONMENT` from the cache variable of the same name (default
  `${CMAKE_SOURCE_DIR}/games/skyroads-english`; an environment variable of
  that name present at configure time becomes the default). Re-point with
  `cmake -B build-tests -DSKYROADS_TEST_GAME_DIR=...`.
* A missing directory, or a missing required file in it, makes the test exit
  77, which CTest reports as *Skipped* (`SKIP_RETURN_CODE 77`). A pinned input
  whose digest differs is a failure, not a skip.
* The expected values are those of the English 1993 release. Pointing
  `SKYROADS_TEST_GAME_DIR` at another edition makes the pinned/recorded tests
  fail by design (German: 7 of the asset tests fail, English Xmas: 11); they
  are regression pins, not edition-neutral checks.
* `SKYROADS_TEST_GLES3=OFF` drops the GPU smoke test.

Labels: `unit` (no game data), `assets` (reads `SKYROADS_TEST_GAME_DIR`),
`gpu` (also needs a real ANGLE GLES3 context).

## Ported tests

| Test | Verifies | Data | Extra checks from the Forged wrapper | Forged origin |
|---|---|---|---|---|
| `gameplay_core_test` | Fixed-tick core: initial state and free motion, speed/brake/supply/fire slabs, jump latch and gravity, road-end exit, bounce (16-bit wrapped negation, sound-busy point) | none | - | `tests/gameplay_core_test.cpp`, `scripts/test_gameplay_core.py` |
| `gameplay_session_test` | Session lifecycle: init, input cadence, tick debt, pause/abort, terminal gates, road-end transition | none | - | `gameplay_session_test.cpp`, `test_gameplay_session.py` |
| `gameplay_game_test` | `game()` parent: setup order, VGA/EGA background, opening ship, result values, completion raster variants, teardown | none | - (dependency-closure scan excluded, see below) | `gameplay_game_test.cpp`, `test_gameplay_game.py` |
| `car_inside_something_test` | `car_inside_building` / `car_inside_something` road-lookup semantics | none | - | `car_inside_something_test.cpp`, `test_car_inside_something.py` |
| `car_inside_tunnel_test` | Tunnel containment: row/lane offsets, bounds midpoint and parity | none | - | `car_inside_tunnel_test.cpp`, `test_car_inside_tunnel.py` |
| `change_coordinates_test` | Movement sweep: 16-bit interpolation, signed division, probe ordering, contact | none | - | `change_coordinates_test.cpp`, `test_change_coordinates.py` |
| `jump_planning_test` | Jump planning: bad-slab decoding, simulated jump paths, adjustment selection/failure, fraction wrap order | none | - | `jump_planning_test.cpp`, `test_jump_planning.py` |
| `process_slab_test` | `process_slab`: SFX vocabulary and slab mask, brake/speed/supply/fire slab matrices, signed clamp and wrapped extremes | none | - | `process_slab_test.cpp`, `test_process_slab.py` |
| `android_touch_controls_test` | Touch-control policy (header in `src/platform`) | none | - | `android_touch_controls_test.cpp`, `test_android_touch_controls.py` |
| `roads_archive_test` | LZS decoder + ROADS.LZS archive: 31 entries, 4348 rows, 16 negative cases | ROADS.LZS | ROADS.LZS pin; decoded stream size, combined SHA-256 and 31 per-road SHA-256 | `roads_archive_test.cpp`, `test_roads_archive.py` |
| `trek_archive_test` | TREKDAT.LZS: 8 phases, compact/expanded shapes, tunnel profile, 18 malformed + 5 bounds cases | TREKDAT.LZS | TREKDAT pin; compact/expanded/profile SHA-256 and 16 per-phase SHA-256 | `trek_archive_test.cpp`, `test_trek_archive.py` |
| `picture_archive_test` | CMAP/PICT pictures of CARS, DASHBRD, WORLD0-9, menus | 17 `.LZS` | 17 input pins | `picture_archive_test.cpp`, `test_picture_archive.py` |
| `hud_segment_archive_test` | SPEED/OXY_DISP/FUL_DISP segment masks | 3 `.DAT` | 3 input pins | `hud_segment_archive_test.cpp`, `test_hud_segment_archive.py` |
| `intro_animation_test` | ANIM.LZS decoder: 100 frames, 221 patches, 102 colours | ANIM.LZS | ANIM pin; stdout markers | `intro_animation_test.cpp`, `test_intro_animation.py` |
| `music_archive_test` | MUZAX.LZS parser and OPL register sequencer (10 songs) | MUZAX.LZS | MUZAX pin; register trace 681700 bytes + SHA-256 | `music_archive_test.cpp`, `test_music.py` |
| `demo_recording_test` | DEMO.REC controller decoding (6398 records) | DEMO.REC | DEMO.REC pin; action stream 31990 bytes + SHA-256 | `demo_recording_test.cpp`, `test_demo_recording.py` |
| `gameplay_audio_test` | SFX.SND samples, PC-speaker words, SFX event model | SFX.SND | SFX pin | `gameplay_audio_test.cpp`, `test_gameplay_audio.py` |
| `gameplay_scene_test` | Immutable gameplay scene over all 30 levels | ROADS.LZS | exact acceptance record | `gameplay_scene_test.cpp`, `test_gameplay_scene.py` |
| `gameplay_visual_assets_test` | World backgrounds, palettes, ship sprites, HUD assembly | ROADS, CARS, DASHBRD, HUD `.DAT`, WORLD0-9 | - | `gameplay_visual_assets_test.cpp`, `test_gameplay_visual_assets.py` |
| `faithful_frame_test` | Complete indexed frames: 31 levels x 8 phases, dashboard, palette, mutation cases | as above + TREKDAT | - | `faithful_frame_test.cpp`, `test_faithful_frame.py` |
| `faithful_video_test` | Target `video` framebuffer for 31 levels x 8 phases | TREKDAT, ROADS, CARS | - | `faithful_video_test.cpp`, `test_faithful_video.py` |
| `product_flow_test` | SKYROADS.CFG parsing, resources, timing, product flow | SKYROADS.CFG | CFG pin | `product_flow_test.cpp`, `test_product_flow.py` |
| `product_platform_test` | Runtime settings, input mapping, indexed UI, filesystem asset reader, intro PCM digest | SPEED.DAT, SKYROADS.CFG, INTRO.SND | - | `product_platform_test.cpp`, `test_product_platform.py` |
| `product_audio_mixer_test` | 48 kHz s16 stereo SFX mixer, retrigger, mutation cases | SFX.SND | SFX pin; 2 runs with identical output | `product_audio_mixer_test.cpp`, `test_product_audio_mixer.py` |
| `product_music_mixer_test` | Nuked-OPL3 music rendering + final mix | MUZAX.LZS, SFX.SND | 2 input pins + 4 Nuked OPL3 v1.8 file pins; 2 identical runs; 5 stdout markers | `product_music_mixer_test.cpp`, `test_product_music_mixer.py` |
| `product_presentation_test` | Enhanced presentation: scene meshes, viewport policy, GLES3 renderer lifecycle on a fake GL API | ROADS.LZS | stdout prefix + 13 markers | `product_presentation_test.cpp`, `test_product_presentation.py` |
| `gles3_hidden_context_smoke` | Real ANGLE EGL pbuffer + GLES 3 context: faithful and enhanced draws, read-back pixels, no GL errors | ROADS.LZS | 7 stdout markers | `gles3_hidden_context_smoke.cpp`, `test_gles3_hidden_context.py` |
| `product_headless_level1_test` | `skyroads-headless` level 1, 96 ticks, cruise: exact product record | game dir | exact record, 2 identical runs | standalone part of `scripts/test_detached_product.py` |
| `product_headless_level30_test` | Level 30 binds archive 30 / world 9 | game dir | record fields | as above |
| `product_headless_missing_asset_test` (unit) | Empty asset directory fails loudly naming the missing asset | none | - | as above (Forged removed only ROADS.LZS; this uses an empty directory) |

### New tests

| Test | Verifies | Data |
|---|---|---|
| `asset_provider_test` (unit) | `normalize_asset_name`; directory provider case-insensitivity, sorted normalized listing, subdirectory exclusion, traversal rejection; ZIP provider over `tests/data/provider_deflate.zip` (written by CPython `zipfile`: dynamic-Huffman, fixed-Huffman, stored-block and empty deflate entries plus a method-0 entry), case-insensitive names and prefixes, nested/root exclusion, `zip_directory_prefixes`; `write_zip_stored` round-trip with `SKYROADS/` prefix; CRC and corrupt-deflate rejection; non-ZIP/truncated/missing archives; overlay and memory providers; `ProviderAssetReader` | `tests/data/` only |
| `asset_provider_editions_test` (assets) | `games/skyroads-french-zipped.zip` mounted at `SKYROADS/` exposes the same 28 names and sizes as `games/skyroads-french` and every file is byte-identical (648061 bytes); lowercase on-disk names reachable by DOS uppercase; lowercase prefix; empty archive root; case-insensitive lookup in `SKYROADS_TEST_GAME_DIR` | French dir + zip (skips if absent) |

`tests/data/make_provider_fixture.py` regenerates the fixture; its payloads
are synthetic and reproduced byte for byte in `asset_provider_test.cpp`.

## Excluded

| Forged test / check | Reason |
|---|---|
| `tests/faithful_frame_oracle_test.py`, `gameplay_audio_oracle_test.py`, `gameplay_session_oracle_test.py`, `gameplay_tick_oracle_test.py`, `music_product_oracle_test.py`, `picture_hud_target_oracle_test.py` | Differential oracles against the original SKYROADS.EXE running under PortForge emulation, bound to private oracle artifacts |
| `scripts/verify_*_oracle.py` (car_inside_something, car_inside_tunnel, change_coordinates, demo_controls, faithful_frame, faithful_video, gameplay_audio, gameplay_game, gameplay_session, gameplay_tick, jump_planning, music_product, picture_hud_target, process_slab, trek_initvid) | Same: original-byte PortForge oracles |
| `scripts/verify_native.py` | Verifies `skyroads_hooks.hpp` compatibility replacements inside PortForge; the hooks are not part of Definitive |
| `scripts/verify_native_gameplay_breadth.py`, `tests/native_gameplay_breadth_test.py` | Breadth harness compared against PortForge-generated artifacts |
| `tests/test_conformance_claims.py`, `tests/test_play_interface.py` | Exercise PortForge play/conformance tooling and artifacts |
| `tests/port_release_test.py`, `scripts/test_port_release.py`, `scripts/test_release_export.py`, `scripts/test_port_snapshot_bridge.py` | Forged release packaging, Git export and PortForge snapshot bridge; private artifacts, not part of this product |
| `tests/pre_source_recovery_measurement_test.py`, `tests/source_correspondence_validator_test.py`, `tests/gameplay_session_island_test.py` | Tests of Forged recovery-measurement / source-correspondence tooling, not of product code |
| `scripts/verify_product_build_separation.py`, `scripts/test_sdl_product.py` | Forged CMake/Android scaffold structure checks and SDL product stress; the Definitive build is laid out differently |
| `tests/detached_product_test.py`, severance half of `scripts/test_detached_product.py` | Copies the dependency closure to a temp dir and rebuilds it by hand; replaced by the CMake target graph. Its standalone runs are ported as `product_headless_*` |
| Wrapper-side dependency-closure, forbidden-token and "severance" rebuild checks in `scripts/test_*.py`; Nuked OPL3 licence-phrase text check and byte comparison against `port_forge/third_party` | Repository-layout assertions about Forged's `native/`, `port_forge/` and `tools/` trees; no behaviour. The Nuked OPL3 SHA-256 pins are kept |
| `tests/gameplay_scene_test.py`, `tests/product_audio_mixer_test.py`, `tests/product_music_mixer_test.py` | unittest entry points that only invoke the corresponding script, already covered |

`gles3_hidden_context_smoke` is ported rather than excluded: it needs no
window, only an EGL pbuffer from the build's own prebuilt ANGLE
(`third_party/prebuilt/angle-mingw64`, the same libraries the SDL product
links), so it runs headless without SDL. ANGLE's `bin/` is prepended to
`PATH` for that test (as the Forged wrapper did) because ANGLE's DLLs need
its newer `libstdc++-6.dll`; with the MSYS2 GCC 12.2 runtime first on `PATH`
the test dies with `0xc0000139` (entry point not found).

## Runtime

Release, GCC 12.2 (MSYS2 mingw64), Windows 11: the whole suite (32 tests)
takes about 4 s under `ctest` (the slowest is `product_music_mixer_test`, about
0.7 s for two runs; `gles3_hidden_context_smoke` about 0.4 s); with the game
directory absent, every `assets` test skips in under 0.1 s.

## Status at port time (2026-12-01)

31 of 32 pass; 0 skipped with the default English directory.

* `product_presentation_test` fails with "GLES creation lifecycle differs"
  against the uncommitted working-tree `src/render/gpu/gles3_renderer.cpp`,
  which adds a fourth program and texture (`canvas_program_`,
  `canvas_texture_`) in `create_context_resources`. The test pins Forged's
  lifecycle (6 shader compiles, 3 program links, 3 textures, 12 texture
  parameters). It passes against the committed `HEAD` renderer, which is
  identical to Forged. Update the expected counts on purpose when the canvas
  path is committed; the value was not changed here.
* A full `cmake --build build-tests` currently stops at the uncommitted
  `src/platform/app_sdl.cpp` (compile errors in the `skyroads` target); the
  test targets and `skyroads-headless` build cleanly on their own.
