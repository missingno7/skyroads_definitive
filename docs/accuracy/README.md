# Accuracy verification

The claims SkyRoads Definitive makes about matching the original game, the
evidence for each, and the known limits.

| File | Contents |
|---|---|
| [accuracy-report.json](accuracy-report.json) | One entry per subsystem or behaviour: its status, the editions it covers and evidence pointers. Schema below. |
| [oracle.md](oracle.md) | How the original `SKYROADS.EXE` is traced per tick and per frame, and what the committed traces cover. |
| [editions.md](editions.md) | Every known distribution: file identity, decode-level differences, executables compared, how editions are identified. |
| `reference/fingerprints/editions.json` | The file hashes behind [editions.md](editions.md) and the fingerprints in `src/editions/edition.cpp`. |
| `tools/accuracy_report.py` | Validates the JSON and prints a summary. CTest runs it as `verification_accuracy_report_test`. |

The harness is `skyroads-verify` (`src/tools/verify_main.cpp`,
`src/tools/verify_engine.hpp`, `src/tools/reference_host.hpp`), built with
the other tools (`SKYROADS_BUILD_TOOLS`). How to run the tests is in
[../TESTING.md](../TESTING.md).

## What is compared with what

| Subject | Is | Checked against | By |
|---|---|---|---|
| The original game | `SKYROADS.EXE` (English 1993) under the PortForge interpreter | — | committed traces and frame hashes in `tests/expected/oracle/` |
| The session | the transliteration of `game.c` (`src/game/gameplay_session.hpp`, `gameplay_game.hpp`), run by a reference host in the verifier | the original, per tick and per displayed frame | `skyroads-verify oracle`, `frames` |
| `RoadRun` | the state machine the game runs a road on (`src/runtime/road_run.hpp`), driven by `ProductRoadDriver` | the session: frames, control reads, effects, exit, final state | `skyroads-verify roadrun-check` |
| Replays and ghosts | `GameplayStepper` re-simulating a `.srrun` | the run that was recorded, tick by tick | `skyroads-verify ghost-check` |
| The replay player | `ReplayPlayback` drawn through the game's own picture | the original's frames | `skyroads-verify frames --replay T` |

The session and its reference hosts do not ship: the game plays on
`RoadRun`. The session stays as the form closest to the original source, and
everything that ships is required to agree with it.

## Known limits

- **One edition is traced.** Oracle traces exist for the English 1993
  release only. Every other release runs the same game code, instruction for
  instruction ([editions.md](editions.md) §4.1), with other roads; none is
  traced itself.
- **Not reached by any oracle trace:** running out of fuel (crash 4) and the
  tunnel crash (crash 6).
- **Not compared by pixels:** the opening ship before the first frame, the
  fades, the menus and the intro.
- **Audio:** when each effect starts is compared with the original in the
  attract demo; the OPL register stream and the mixed output are not.
- **Road music** is picked like the original (`first + rnd() % count`), but
  `rnd()` reads timer noise that cannot be reproduced, so the song at a
  given moment can differ.
- **Cosmonaut 2 beta:** its roads play with the release game code by
  decision. The beta's own game code differs ([editions.md](editions.md)
  §4.1) and is not reproduced.
- **No profile:** the coin-op version (other game code) and the Xmas
  Special shareware (its road archive is in no available distribution).
- **Enhanced view:** it has no original counterpart; the check on it is that
  it does not influence gameplay (fuzzing). An explosion directly behind a
  tall block or a tunnel can be hidden by it. The ghost is drawn in the
  enhanced view only.

## Intentional deviations

Where SkyRoads Definitive differs from the original on purpose. Each is an
entry of `accuracy-report.json` with the status `known-discrepancy`.

- **The completion message is not shown.** After a finished road the
  original draws "Road Completed" ("The End" after the last road) over the
  final gameplay frame, in the BIOS 8x8 font at (104, 80) or (132, 80) in
  colour 99, for the 27 ticks of the completion delay; some editions show
  it, not all. Definitive leaves the frame as it is in every edition: its own results follow, and the message would say the same
  thing twice. Only the picture differs. When a road counts as finished, the
  delay, statistics, replays and the original game's progression are as in
  the original; the message, its place and its colour stay in
  `src/game/gameplay_game.hpp`, and the video adapter is still handed them.

## Status vocabulary

Each entry has one status: the strongest class of evidence this repository
holds. Claims made only for the earlier project do not count; they are
listed under `historical_claims`.

| Status | Meaning |
|---|---|
| `oracle-verified` | A native per-tick (or per-frame) trace matches a trace of the original EXE, field by field, and a CTest test checks it against a committed fixture. |
| `pixel-exact` | Rendered output matches the original's framebuffer byte for byte, and a test checks it. |
| `source-derived` | Implemented from the original source and disassembly. Tests pin its behaviour, but nothing here compares it with the original. |
| `semantic-equivalent` | The original's semantics are reproduced and checked by native differential tests (determinism, presentation independence, re-simulation). No comparison with original bytes or pixels. |
| `enhanced-presentation` | A deliberate non-original presentation feature. Its contract is that it must not affect gameplay. |
| `unverified` | No test evidence in this repository. |
| `known-discrepancy` | A tested or reproducible deviation from the original, with a repro. |

## `accuracy-report.json` schema (`skyroads-accuracy-report/1`)

```jsonc
{
  "schema": "skyroads-accuracy-report/1",
  "updated": "YYYY-MM-DD",
  "statuses": ["oracle-verified", ...],          // must equal the vocabulary above
  "editions": { "<id>": "<description>" },      // ids = games/<id> folder names, plus "all"
  "entries": [{
    "id": "gameplay.physics.keyboard",          // unique, dotted
    "subsystem": "gameplay",                    // free text grouping
    "behaviour": "one sentence",
    "status": "<status>",
    "editions": ["skyroads-english"],           // ids from "editions"
    "evidence": [                               // >= 1 entry unless status is "unverified"
      {"kind": "test", "name": "<ctest test name>", "optional": false},
      {"kind": "fixture", "path": "tests/expected/..."},
      {"kind": "doc", "path": "docs/...", "section": "1.4"},
      {"kind": "source", "path": "src/..."},
      {"kind": "tool", "path": "tools/..."}
    ],
    "repro": "command line",                    // required for known-discrepancy
    "notes": "free text"
  }],
  "historical_claims": [{                       // the earlier project's claims, not reproduced here
    "claim": "...", "source": "docs/history/forged-audit.md section 3",
    "reproduced": false, "reason": "..."
  }]
}
```

The edition ids are the folder names the tests use under `games/`; each
description names the profile id of `src/editions/edition.cpp`.

`python -I tools/accuracy_report.py --check --ctest-dir <build> [--ctest <ctest>] <json>`
checks that:

- the schema id is correct and `statuses` equals the vocabulary;
- entry ids are unique, every status and edition id is known;
- every evidence `path` exists relative to the repository root;
- every `test` evidence names a test CTest lists
  (`ctest --show-only=json-v1`). A test with `"optional": true` is
  registered only where its data or libraries are present, so a missing one
  is a warning, not a failure;
- every `known-discrepancy` entry has a `repro`;
- every historical claim has `reproduced` false, or names a test.

On success it prints a summary table and `PASS accuracy-report ...`. Without
`--ctest-dir` it checks test names against `tests/CMakeLists.txt` instead.

## Drivers

`skyroads-verify trace --driver trace|product|driven` runs one road:

| Driver | What runs | What it observes |
|---|---|---|
| `trace` | the session under `TraceHost`, which reads the input script itself | the state after every physics tick and at every control read: the per-tick trace |
| `product` | the session under `ProductHost` (`run_product_level`), through the video, audio and input adapter interfaces | every displayed frame and every control read |
| `driven` | `ProductRoadDriver` over `RoadRun`, as the game runs a road | the same as `product` |

`TraceHost` and `ProductHost` share their clock, page and adapter-call code
(`SessionHostBase` in `src/tools/reference_host.hpp`).
`verification_cross_check_test` requires them to agree on every displayed
frame hash, control read, the effect stream and the final session: every
road with the patterns `idle`, `cruise`, `slalom`, `jump` and a tick-indexed
random script, plus DEMO.REC. It checks that a script reaches the session
the same way directly and through the input adapter.

## Commands

| Command | Does |
|---|---|
| `trace` | one run: a summary line, and the per-tick trace with `--out` |
| `cross-check` | the two reference hosts against each other, all roads |
| `fuzz` | random scripts: determinism, presentation independence, invariants (below) |
| `golden` | per-edition regression digests: `--write FILE` or `--check FILE` |
| `demo` | DEMO.REC played to the road end |
| `roadrun-check` | `RoadRun` and `ProductRoadDriver` against the session |
| `ghost-check` | recorded runs: `.srrun` round trip and exact re-simulation |
| `record` | writes a scripted run as a `.srrun` |
| `run-check` | checks saved `.srrun` files against a game |
| `run-dump` | a replay's ticks as text |
| `oracle` | a native trace against a trace of the original executable |
| `frames` | faithful frames against the original's ([oracle.md](oracle.md) "Pixels") |
| `coverage` | random runs on every road, logged by the features they reach |

`skyroads-verify --help` lists the options.

## Trace format: `SKYROADS_TRACE_V1` (JSON lines)

Written by `skyroads-verify trace ... --out FILE`.

**Line 1, the header:** `format`, `state_hash_version`, `edition`, `road`
(0 = attract), `driver`, `video`, `script`, `script_digest`, `adjust_jumps`
and `max_frames`.

**Event lines,** in simulation order:

- `{"k":"read","read":i,"tick":t,"frame":f,"in":"UL","hash":"…"}` is one
  control read. `tick` counts the ticks completed before the read; `hash` is
  the authoritative hash at the read.
- `{"k":"tick","tick":n,"frame":f,"in":"U","hash":"…","x":…,"y":…,"z":…,"vx":…,"ay":…,"vz":…,"fuel":…,"oxygen":…,"crash":…,"burning":…,"clock":…,"on_ground":…}`
  is the state **after** physics tick `n`. `frame` is the displayed frame
  whose wait released the tick; `in` is the input the tick used. The tick
  that triggers the road end carries `"road_end":true`; its state is
  recorded after `display_road_end` cleared z and Time.

**The last line:** `{"k":"end",...}` with the exit, the counts,
`final_session_hash` and `trace_digest`.

All values are exact integers in game units: `x` is 16.16 road rows, `y` and
`z` are 1/128 px, `vx` is 16.16 rows per tick. `trace_digest` is an FNV-1a 64
over every read and tick event (ordinal, tick, frame, input and hash); the
golden fixtures are keyed by it.

### State hash

`authoritative_state_hash` (`src/game/state_hash.hpp`) covers every
`GameplayState` field, every `GameplayPersistent` field, the
`GameplaySession` locals (`computed_time`, `frame_time`,
`last_demo_controls`, `previous_warning_blink`, `show_level_only`,
`show_level_timer`) and the host timing (host Time and the road-end mode).
`session_state_hash` excludes the host timing; `gameplay_state_hash` covers
`GameplayState` only, which is what a video adapter sees.

The hash is taken after every physics tick and at every control read. The
field list is in the header. `static_assert`s on the struct sizes force an
update when a field is added; `kStateHashVersion` then goes up and the
golden fixtures are regenerated.

## Input script format: `SKYROADS_INPUT_V1`

```
SKYROADS_INPUT_V1
# comment
unit frame          # or: tick
20 U                # <count> <mask>; mask = '-' | letters UDLRJ | 0xNN
12 UL
1 UJ
```

- Letters: `U` throttle +1, `D` throttle −1, `L` steer −1, `R` steer +1,
  `J` jump. `U` with `D`, or `L` with `R`, cancel to 0.
- `unit frame`: entry *i* feeds the *i*-th control read. For the keyboard
  that is one read per displayed frame, as in `game.c`.
- `unit tick`: entry *i* feeds the read that precedes physics tick *i*.
- Entries past the end mean no input.
- `--dump-script FILE` writes any generated script (patterns,
  `--random SEED`) in this format, so a fuzz failure can be replayed.

`tests/verification_scripts/` holds the script of
`verification_trace_file_test`; the oracle scenarios' scripts are beside
their fixtures in `tests/expected/oracle/`.

## Golden fixtures

`tests/expected/verification_golden_<edition>.txt`: one row per scenario,
keyed by `<scenario> road=NN`, with the frames, reads, ticks, exit, crash,
sfx, `trace`, `frame` and `final` digests. The scenarios are the patterns
`cruise`, `slalom` and `jump` (indexed per frame, at most 900 frames) on
roads 1..30, and DEMO.REC on road 0. Every row is also run through the
`product` driver; a disagreement is a failure (`DRIVER_MISMATCH`).

These are self-recorded: they detect change, not correctness. To regenerate
after an intended change, per edition:

```sh
skyroads-verify golden --game games/<edition> \
    --write tests/expected/verification_golden_<edition>.txt
```

## Fuzzing

`skyroads-verify fuzz --game DIR --seeds N --frames F [--videos ...]` runs,
for each seed and road:

1. A tick-indexed random script twice with a null video adapter. The two
   runs must be identical (determinism).
2. The same script with each of these adapters; each trace must be identical
   to the first (presentation independence):
   - `digest`: the adapter-call digest;
   - `faithful`: the full indexed 320x200 frame and the copydif presenter;
   - `scene`: the enhanced `GameplayScene` and whole-level
     `ProductSceneMesh`, with presentation packets at alpha 0.25..1;
   - `scene-wide`: widescreen;
   - `scene-nointerp`: one present per frame.
3. The state invariants: fuel and oxygen ≤ 30000, the crash type in range,
   vx ≥ 0, burning implies a crash.
4. The `product` driver against the `trace` driver.

A failure prints a `repro:` command. `--long` defaults to 64 seeds of 2400
frames.

Random input crashes early, on average after 200 to 500 ticks, so fuzzing
exercises the first part of each road. Full-road coverage comes from
DEMO.REC and the golden patterns.
