# Accuracy verification

This directory holds the claims SkyRoads Definitive makes about matching the original
1993 game, together with the evidence for each claim, in a form a machine can check.

| File | Contents |
|---|---|
| `accuracy-report.json` | One entry per subsystem or behaviour: its status, the editions it covers, and evidence pointers. The schema is below. |
| `oracle.md` | How the original `SKYROADS.EXE` is run headless under PortForge to produce per-tick oracle traces, and what those traces cover. |
| `../../tools/accuracy_report.py` | Validates the JSON and prints a summary table. CTest runs it as `verification_accuracy_report_test`. |

The harness is `skyroads-verify` (`src/tools/verify_main.cpp`, `src/tools/verify_engine.hpp`,
built by `cmake/verification.cmake`). It uses the state hash in `src/game/state_hash.hpp`.

## Status vocabulary

Each entry has one status: the strongest class of evidence that this repository holds
**now**. Claims made only in Forged's history do not count.

| Status | Meaning |
|---|---|
| `oracle-verified` | A native per-tick (or per-frame) trace matches a trace of the original EXE run under the PortForge oracle, field by field, and a CTest test checks it against a committed fixture. |
| `pixel-exact` | Rendered output matches the original's framebuffer byte for byte, and a test checks it here. **No entry holds this status today.** |
| `source-derived` | Implemented from the original source and disassembly. Unit or regression tests pin its behaviour, but nothing in this repository compares it against the original. |
| `semantic-equivalent` | The original's semantics are reproduced and checked by native differential tests: determinism, presentation independence, cadence-independent physics. No comparison against original bytes or pixels. |
| `enhanced-presentation` | A deliberate non-original presentation feature. Its contract is that it must not affect gameplay. |
| `unverified` | There is no test evidence in this repository. The entry includes historical claims that cannot be reproduced. |
| `known-discrepancy` | A tested or reproducible deviation from the original. A minimal repro is listed. |

## `accuracy-report.json` schema (`skyroads-accuracy-report/1`)

```jsonc
{
  "schema": "skyroads-accuracy-report/1",
  "updated": "YYYY-MM-DD",
  "statuses": ["oracle-verified", ...],          // must equal the vocabulary above
  "editions": { "<id>": "<description>" },      // ids = games/<id> directory names, plus "all"
  "entries": [{
    "id": "gameplay.physics.keyboard",          // unique, dotted
    "subsystem": "gameplay",                    // free text grouping
    "behaviour": "one sentence",
    "status": "<status>",
    "editions": ["skyroads-english"],           // ids from "editions"
    "cadence": ["original36", "forged30"],      // optional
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
  "historical_claims": [{                       // Forged-era claims, not reproduced here
    "claim": "...", "source": "docs/audit/forged.md section 3",
    "reproduced": false, "reason": "..."
  }]
}
```

`tools/accuracy_report.py --check --ctest-dir <build> [--ctest <ctest>] <json>` applies these checks:

- The schema id is correct and `statuses` equals the vocabulary.
- Entry ids are unique.
- Every status and every edition id is known.
- Every evidence `path` exists relative to the repository root.
- Every `test` evidence names a test that CTest lists (`ctest --show-only=json-v1`). Tests
  with `"optional": true` are registered only when their data directory exists, so a
  missing one is a warning, not a failure.
- Every `known-discrepancy` entry has a `repro`.
- Every historical claim has `reproduced` set to `false` or names a test.

On success it prints a summary table and `PASS accuracy-report ...`.

## Trace format: `SKYROADS_TRACE_V1` (JSON lines)

Produced by `skyroads-verify trace ... --out FILE`.

**Line 1, the header.** It records `format`, `state_hash_version`, `edition`, `road` (0 = attract), `cadence` (`original36` or `forged30`), `driver`, `video`, `script`, `script_digest`, `adjust_jumps`, `max_frames`, `demo_indexing` and `timer_phase`.

**Event lines.** These appear in simulation order:

- `{"k":"read","read":i,"tick":t,"frame":f,"in":"UL","hash":"…"}` is one control read.
  - `tick` counts the ticks completed before the read.
  - `hash` is the authoritative hash at the read.
- `{"k":"tick","tick":n,"frame":f,"in":"U","hash":"…","x":…,"y":…,"z":…,"vx":…,"ay":…,"vz":…,"fuel":…,"oxygen":…,"crash":…,"burning":…,"clock":…,"on_ground":…}` is the state **after** physics tick `n`.
  - `frame` is the displayed frame whose wait released the tick.
  - `in` is the input the tick used.
  - On the tick that triggers the road end, `"road_end":true` is set. That state is recorded after `display_road_end` cleared z and Time.

**The last line, the summary.** `{"k":"end",...}` gives the exit, the counts, `final_session_hash` and `trace_digest`.

All values are exact integers in game units:
- `x` is 16.16 road rows.
- `y` and `z` are 1/128 px.
- `vx` is 16.16 rows per tick.

`trace_digest` is an FNV-1a 64 over every read and tick event (ordinal, tick, frame, input
and hash). It is the key used by the golden fixtures.

### Hash points and fields

`authoritative_state_hash` (`src/game/state_hash.hpp`) covers four groups:

- every `GameplayState` field;
- every `GameplayPersistent` field;
- the `GameplaySession` locals: `computed_time`, `frame_time`, `last_demo_controls`, `previous_warning_blink`, `show_level_only` and `show_level_timer`;
- the host timing: host Time, the TimCnt divider phase, the cadence and the road-end mode.

Two values are hashed separately: `session_state_hash`, which excludes the host timing, and `gameplay_state_hash`, which covers `GameplayState` only. `gameplay_state_hash` is what a video adapter sees.

The hash is computed at two points: after every physics tick and at every control read.

The field list is documented in the header. `static_assert`s on the struct sizes force an update when a field is added; when that happens, bump `kStateHashVersion` and regenerate the goldens.

## Input script format: `SKYROADS_INPUT_V1`

```
SKYROADS_INPUT_V1
# comment
unit frame          # or: tick
20 U                # <count> <mask>; mask = '-' | letters UDLRJ | 0xNN
12 UL
1 UJ
```

- Letters: `U` throttle +1, `D` throttle −1, `L` steer −1, `R` steer +1, `J` jump.
  `U` and `D` together, or `L` and `R` together, cancel to 0.
- `unit frame`: entry *i* feeds the *i*-th control read. For the keyboard device that is
  one read per displayed frame, as in `game.c`.
- `unit tick`: entry *i* feeds the read that precedes physics tick *i*, so the script means
  the same thing under both cadences.
- Entries past the end mean no input.
- `--dump-script FILE` writes any generated script (patterns, `--random SEED`) in this
  format, so a fuzz failure can be replayed exactly.

## Drivers

- **trace** (`TraceHost`) mirrors `ProductHost` in `src/game/app_product.cpp`. It
  additionally observes the session after every tick, so it can emit per-tick hashes.
- **product** calls the shipping `run_product_level`. Adapters see displayed frames and
  control reads only.
- `verification_cross_check_test` requires both drivers to agree on every displayed-frame
  hash, every control read, the SFX stream and the final session:
  - all 30 roads;
  - both cadences;
  - 4 patterns plus a tick-indexed random script;
  - DEMO.REC.

  A change to `ProductHost` that `TraceHost` does not mirror is therefore caught.

## Golden fixtures

`tests/expected/verification_golden_<edition>.txt` holds one row per scenario, for six
editions. Each row is keyed by `<cadence> <scenario> road=NN` and gives the frames, reads,
ticks, exit, crash, sfx, `trace`, `frame` and `final` digests. The scenarios are:

- cadence `original36` or `forged30`;
- the patterns `cruise`, `slalom` and `jump` (indexed per frame, at most 900 frames) on
  roads 1..30;
- DEMO.REC on road 0, with `demo-live` (game.c semantics) and `demo-bridge` (the SDL
  shell's last-displayed-position indexing).

Every pattern row is also run through the product driver. A disagreement between the drivers
is a failure (`DRIVER_MISMATCH`).

To regenerate after an intended change, run this per edition:

```sh
build-verify/skyroads-verify golden --game games/<edition> \
    --write tests/expected/verification_golden_<edition>.txt
```

## Fuzzing

`skyroads-verify fuzz --game DIR --seeds N --frames F [--cadence all] [--videos ...]`
runs this for each seed, road and cadence:

1. A tick-indexed random script runs twice with a null video adapter. The two runs must be
   identical (determinism).
2. The same script runs with each of these adapters, and each run must produce an identical
   trace (presentation independence):
   - `digest`: the adapter-call digest;
   - `faithful`: the full indexed 320x200 frame plus the copydif presenter, exactly as the
     SDL shell's `render_state`;
   - `scene`: the enhanced `GameplayScene` plus whole-level `ProductSceneMesh`, with
     presentation packets at alpha 0.25..1;
   - `scene-wide`: widescreen;
   - `scene-nointerp`: one present per frame.
3. The state invariants hold:
   - fuel and oxygen ≤ 30000;
   - the crash type is in range;
   - vx ≥ 0;
   - burning implies a crash.
4. The product driver agrees with the trace driver.

Any failure prints a `repro:` command.

CTest runs 3 seeds × 30 roads × 2 cadences on `{GAME}` (`verification_fuzz_test`, about
6 s), plus 1 seed on the Xmas roads (`verification_fuzz_engxmas_test`). Use `--long` for the
manual mode, which defaults to 64 seeds of 2400 frames.

A campaign of 12 seeds × 2400 frames on English, English Xmas and French ran 17,280 runs and
about 930k ticks with 0 failures.

Random input crashes early: on average after about 200–500 ticks. Fuzzing therefore exercises
the first part of each road heavily. Full-road coverage comes from DEMO.REC (road 0) and the
golden cruise, slalom and jump patterns.
