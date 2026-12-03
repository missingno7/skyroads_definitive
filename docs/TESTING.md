# Testing

The tests are CTest tests, registered in `tests/CMakeLists.txt`. Each runs
through `tests/run_test.cmake`, which checks the files a test reads against
pinned hashes, what it prints, and the digests of what it writes.

## Build and run

```sh
source tools/env.sh                      # Windows, Git Bash: CMake, Ninja and GCC on PATH
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

| Command | Runs |
|---|---|
| `ctest -L unit` | the tests that need no game data: they run anywhere |
| `ctest -L assets` | the tests that read an original distribution |
| `ctest -L gpu` | the test that needs a real GLES3 context |
| `ctest -R verification_oracle` | by name, here the per-tick comparisons with the original |

Build options:

| Option | Effect |
|---|---|
| `-DSKYROADS_BUILD_APP=OFF` | builds the engine, the tools and the tests without the game itself: no SDL3 and no OpenGL ES library is needed. The `gpu` test is then not registered |
| `-DSKYROADS_TEST_GAME_DIR=<dir>` | the distribution the `assets` tests read (default `games/skyroads-english`; an environment variable of that name at configure time sets the default) |
| `-DSKYROADS_TEST_GLES3=OFF` | leaves out the `gpu` test |

`.github/workflows/ci.yml` builds on Linux (without the game) and on Windows
and runs `ctest -L unit` on both; the `assets` tests run only where game data
is.

The test driver needs CMake 3.29 or later. `verification_accuracy_report_test`
is registered when a Python 3 interpreter is found.

## Game data

No game data is in the repository; `games/` is git-ignored. What is there
when CMake configures decides what runs:

| Present | Unlocks |
|---|---|
| `games/skyroads-english` (the English 1993 release) | every `assets` test. Their pins and expected values are this release's |
| `games/skyroads-french` and `games/skyroads-french-zipped.zip` | `asset_provider_editions_test`: a ZIP and a folder of one distribution read alike |
| `games/skyroads-engxmas` | `verification_fuzz_engxmas_test` (registered only when the folder exists) |
| `games/skyroads-english`, `-english-1994`, `-french`, `-german`, `-engxmas`, `-germxmas` | `verification_golden_<folder>_test`, one per folder (registered only when the folder exists) |
| `external/skyroads2x/skyroads/roads` (git-ignored copy of the historical road sources) | `editor_ro_roundtrip_test` |

Tests registered only when a folder exists appear after CMake is run again.

**A skip is not a pass.** A test whose data is missing exits with code 77,
which CTest reports as *Skipped*: a missing game directory, a missing
required file in it, or a test binary that asks for a skip. A run with
skipped tests has not checked what those tests check. A pinned input whose
hash differs is a failure, not a skip: pointing `SKYROADS_TEST_GAME_DIR` at
another edition fails the pinned tests by design.

## What the tests cover

Formats and decoders:

| Tests | Cover |
|---|---|
| `roads_archive_test`, `trek_archive_test`, `picture_archive_test`, `hud_segment_archive_test`, `intro_animation_test`, `music_archive_test`, `demo_recording_test`, `gameplay_audio_test` | the original's files: LZS, ROADS, TREKDAT, pictures, dashboard segments, the intro animation, the music archive and its OPL register sequence, DEMO.REC, SFX.SND; malformed inputs are refused |
| `asset_provider_test`, `asset_provider_editions_test` | reading folders and ZIP archives: case-insensitive names, deflate, CRC, refusal of damaged archives |
| `png_test` | the PNG reader, and a picture turned into a world background |
| `json_test` | the JSON reader: what it reads, what it refuses, and its bounds (nesting depth, size, many keys) |
| `file_io_test`, `formats_test`, `settings_test`, `road_stats_test` | SkyRoads Definitive's own files ([FORMATS.md](FORMATS.md)): atomic writes, damaged and newer files kept, kept samples of every format, ids and names that may not become paths |

Gameplay units (no game data):

| Tests | Cover |
|---|---|
| `gameplay_core_test`, `process_slab_test`, `change_coordinates_test`, `jump_planning_test`, `car_inside_something_test`, `car_inside_tunnel_test` | the fixed physics tick and its parts: slabs, movement sweep, jump planning, collision lookups, exact integer widths |
| `gameplay_session_test`, `gameplay_game_test` | the session and `game()` lifecycle: input cadence, terminal gates, the road-end transition, setup and teardown order |
| `gameplay_sound_test` | when an effect counts as still playing, per sound device |
| `verification_state_hash_test` | every documented field reaches the state hash, padding never does |

Runtime:

| Tests | Cover |
|---|---|
| `run_library_test`, `replay_playback_test`, `ghost_test` | `.srrun` encoding and the run library; the replay player's clock, seeking and stepping; the ghost beside a live run |
| `product_flow_test`, `product_platform_test` | SKYROADS.CFG, the game clock, song choice, the original's intro, menu and level flow; input mapping and the composition of the original's menu pictures |
| `product_audio_mixer_test`, `product_music_mixer_test` | effect mixing and Nuked OPL3 music rendering, run twice with identical output; the vendored OPL3 files are pinned |

Rendering:

| Tests | Cover |
|---|---|
| `faithful_video_test`, `faithful_frame_test`, `gameplay_visual_assets_test`, `dashboard_extension_test` | the faithful 320x200 frame, world and ship assets, the widescreen cockpit extension |
| `gameplay_scene_test`, `product_presentation_test` | the enhanced view's scene and whole-level meshes, and the GLES3 renderer's lifecycle on a table of fake GL functions |
| `gles3_hidden_context_smoke` (`gpu`) | a real ANGLE context without a window: both presentations draw, pixels read back, no GL errors. Windows, with the game's prebuilt ANGLE |

Editor, packs and interface:

| Tests | Cover |
|---|---|
| `editor_document_test`, `editor_ro_roundtrip_test`, `editor_archive_roundtrip_test` | the editor's document: cell words, edits, undo, validation, write protection; `.RO` and `ROADS.LZS` round trips |
| `editor_view_test`, `library_view_test`, `touch_gestures_test`, `android_touch_controls_test` | the editor and launcher views and touch input, without a window |
| `pack_test` | map packs: the model, saving and loading (also a save that cannot finish), the library binding packs to a base game |
| `ui_gallery_test`, `ui_gallery_editor_test` | every screen at common window sizes: no text shortened or off the screen |

Verification (`skyroads-verify`, [accuracy/README.md](accuracy/README.md)):

| Tests | Cover |
|---|---|
| `verification_oracle_*_test` | the session per tick against traces of the original executable |
| `verification_frames_*_test` | every displayed faithful frame against the original's, also from the replay player (`verification_frames_replay_*`) |
| `verification_roadrun_test`, `verification_driven_road01_test`, `verification_driven_road30_test` | `RoadRun` and its driver, on which the game runs a road, against the session |
| `verification_ghost_test` | recorded runs round-trip through `.srrun` and re-simulate exactly |
| `verification_cross_check_test` | the verifier's two reference hosts against each other |
| `verification_fuzz_test`, `verification_fuzz_engxmas_test` | random inputs: determinism, presentation independence, state invariants |
| `verification_demo_playback_test` | DEMO.REC played to the road end |
| `verification_trace_file_test` | the per-tick trace file and the input script format |
| `verification_golden_<folder>_test` | per-edition regression digests |
| `verification_missing_asset_test` | a distribution without its files fails loudly and names the file |
| `verification_accuracy_report_test` | `docs/accuracy/accuracy-report.json`: every evidence path exists and every test it names is registered |

## Expected outputs

Two kinds are kept apart: values taken from the original game, and values
this code produced itself, which detect change and say nothing about
correctness.

| Where | What | Kind |
|---|---|---|
| `tests/expected/oracle/*.oracle.jsonl`, `*.frames.txt` | per-tick state and per-frame hashes of the original executable ([accuracy/oracle.md](accuracy/oracle.md)) | **from the original game** |
| `tests/expected/oracle/*.input.txt` | the input scripts of those scenarios | input |
| `tests/verification_scripts/` | the input script (`SKYROADS_INPUT_V1`) of `verification_trace_file_test` | input |
| `tests/expected/verification_golden_<folder>.txt` | trace digests per edition | self-recorded |
| `tests/expected/*.digests` | SHA-256 of files a test writes (decoded roads, projection tables, music register trace, demo actions, a trace file); checked by `digest_check` | self-recorded |
| `EXPECT_STDOUT`, `EXPECT_PREFIX`, `EXPECT_CONTAINS` in `tests/CMakeLists.txt` | the record a test prints | self-recorded |
| `SHA_*` pins in `tests/CMakeLists.txt` | SHA-256 of the English 1993 release's files and of the vendored Nuked OPL3 files | identity of an input |
| `tests/data/formats/` | a sample of each of SkyRoads Definitive's own formats, as written | self-recorded; rewritten only with a deliberate format change |
| `tests/data/provider_deflate.zip`, `tests/data/*.png` | synthetic fixtures, made by the scripts beside them | input |

The decoder, gameplay-unit, renderer and mixer tests and their first
expected values came from the earlier project
([PROVENANCE.md](PROVENANCE.md)); those values are regression pins like the
rest, not comparisons with the original.

Regenerating a self-recorded value is a deliberate act that goes with the
change that explains it:

| Value | Command |
|---|---|
| golden digests | `skyroads-verify golden --game games/<folder> --write tests/expected/verification_golden_<folder>.txt` |
| format samples | `formats_test tests/data/formats <out dir> --write` |

Oracle fixtures cannot be regenerated from a clone
([accuracy/oracle.md](accuracy/oracle.md)).
