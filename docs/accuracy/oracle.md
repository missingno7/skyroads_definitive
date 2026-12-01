# PortForge oracle: per-tick traces of the original SKYROADS.EXE

**Verdict: this works today, headless.** The original `SKYROADS.EXE` runs under the PortForge
real-mode interpreter, driven by a scripted keyboard timeline. The harness reads the gameplay
state from guest memory at every 36 Hz physics tick. Four oracle traces exist, and all four
match the native engine exactly, tick for tick.

## What runs

| Item | Location |
|---|---|
| PortForge (header-only C++) and Forged headers | `D:\Games\DOS\dos_recosystem\skyroads_forged\port_forge`, `...\native` (**read-only**, nothing is written there) |
| Boot snapshot | `skyroads_forged\artifacts\boot_image_unpoisoned.pfsnapshot` |
| Original program | `skyroads_forged\assets\SKYROADS.EXE` (18,035 B, sha256 `ce1b1ec1…ec0f`, the English 1993 data set = `games/skyroads-english`) |
| Device profile | `skyroads_forged\game.json` (Sound Blaster compatibility projection: SB-2, 0x220, IRQ 7, DMA 1) |
| Harness source | `tools/oracle/verify_oracle_harness.cpp`. It is not part of the CMake build because it needs the PortForge headers. |
| Driver | `tools/oracle_trace.py`. It builds the harness, copies the assets to `artifacts/oracle/work/assets`, runs each scenario and writes the trace and meta files. |
| Outputs | `artifacts/oracle/<scenario>.oracle.jsonl` with `.meta.json`. Both are git-ignored. The full input timeline, the delivered inputs, the commands and the addresses are in the meta file. |
| Committed fixtures | `tests/expected/oracle/<scenario>.oracle.jsonl` (compact `SKYROADS_ORACLE_TRACE_V1`: tick, frame and 12 state fields) |

Forged's official paths are **not** used. These are `scripts/play.py --runtime oracle`,
`record_replay.py` and `replay.py`. They write into the Forged repository and may rebuild
PortForge. They are also blocked by Forged policy: `scripts/oracle_artifact.py` refuses to
mint a new ArtifactV2 ("cannot be regenerated until the Sound Blaster model, DSP, IRQ, and
H-channel facts are proven"), and `MIGRATION.md` invalidates the v1 recordings.

The harness skips the ArtifactV2/ReplaySession provenance layer. It uses the same world setup
as Forged's `tools/oracle_binding.hpp` `configure_rm_world()`: snapshot, `DosServices`, the
default CPU work profile, the SB projection, then restoring device and mouse state. It steps
`pf::oracle::Interpreter` one instruction at a time. The traces are therefore
*observational* oracle runs, not Forged "replay authority".

## Procedure

```sh
# from D:\Prog\skyroads_definitive (Git Bash or PowerShell); g++ on PATH (MSYS2 mingw64)
python -I tools/oracle_trace.py all --rebuild        # cruise, slalom, jump, demo (~3 min)
python -I tools/oracle_trace.py road01_steer_jump    # slalom + jump only (~50 s)
```

`--forged DIR` overrides the Forged checkout. These are the steps the script runs:

1. Build the harness (about 15 s):
   `g++ -std=c++17 -O2 -Wall -Wextra -I <forged>/port_forge -I <forged>/native tools/oracle/verify_oracle_harness.cpp -o artifacts/oracle/harness/oracle_trace_harness.exe`
2. Run it:
   `oracle_trace_harness.exe <snapshot> artifacts/oracle/work/assets <forged>/game.json <scenario>.input.json <scenario>.raw.jsonl --max-ms N`
   Other options are `--no-sb`, `--max-ticks N`, `--stop-after-sessions N`, and
   `--shots DIR --shot-every-ms N` for BMP framebuffer dumps.
3. Keep the first gameplay session and write the trace and meta files.

The harness runs about 1 guest second per wall second.

To compare a new oracle trace with the native engine, use either tool:

```sh
build-verify/skyroads-verify oracle --game games/skyroads-english \
    --oracle artifacts/oracle/road01_cruise.oracle.jsonl --road 1 --pattern cruise
python -I tools/oracle_compare.py artifacts/oracle/X.oracle.jsonl native.jsonl   # native from `skyroads-verify trace --out`
```

To promote a trace to a fixture, compact it into `tests/expected/oracle/` (fields as in the
existing files) and add a `verification_oracle_*` test.

### Reaching gameplay

The menus block in INT 21h console input. The harness ports Forged's
`FrameDriver::service_input_wait`: while the game waits for input, it advances machine time
to the next IRQ, scripted input or PCM deadline. It also drains Sound Blaster PCM every 5 ms
of guest time.

Every key press is 150 ms down, then up. The menu sequence to road 1, in guest time:

| Time (ms) | Key | Effect |
|---|---|---|
| 8000 | Enter | Skips the intro. |
| 12000 | Enter | Selects "Start!" in the main menu. |
| 16000 | Enter | Accepts the default selection, playable level 0. |

`game_body` (1010:1FD9) is entered at 18.56 s. The attract demo needs no input; its
`game_body` is entered at 42.3 s.

The road is identified by matching the guest road table at DS:162C and the config words
against `ROADS.LZS`.

### Input timing

Keys for displayed frame *f* are delivered as scancodes (IRQ1):
- frame 0: at the first 1010:1FD9;
- frame *f* ≥ 1: right after the *f*-th execution of 1010:2304 (`switch_pages`).

Both points come before that frame's `get_controls` at 1010:2307. This is exactly the
`unit frame` semantics of `SKYROADS_INPUT_V1`.

Scancodes (from `miscasm.asm:34`, confirmed in the EXE bytes):

| Key | Scancode | Effect |
|---|---|---|
| Up | 0x48 | Throttle |
| Left | 0x4B | Steer left |
| Right | 0x4D | Steer right |
| Space | 0x39 | Jump |

Break codes are the scancode plus 0x80.

### Sampling, alignment and addresses

- **Tick n** is the *n*-th execution of 1010:2324 (fixed-tick entry) after the latest
  1010:1FD9.
- **State after tick n** is sampled when 1010:2AF9 (`computed_time++`) is about to execute,
  or 1010:241B on the road-end exit. The native trace records the state after tick *n* in the
  same way.
- **`frame`** counts 2304 executions minus one.
- **Fields**, all DS-relative:

  | Field | Address |
  |---|---|
  | `x` | 9618 (u32 16.16) |
  | `y` | AF1C |
  | `z` | AF2C |
  | `vx` | 54AC (s32) |
  | `fuel` | 5494 |
  | `oxygen` | B13C |
  | `steering_angle` | 4568 |
  | `vertical_velocity` | 9336 |
  | `sink_velocity` | 5496 |
  | `vertical_acceleration` | 54AA |
  | `crash` | 456E |
  | `crash_time` | 4558 |
  | `burning_time` | 456A |
  | Time (`clock`) | 1600 |
  | throttle input | 9330 |
  | steer input | 95F4 |
  | jump input | 547A |
  | road length | 41C0 |
  | gravity | 4562 |
  | oxygen time | 4566 |
  | fuel distance | 54A2 |
  | control device | 95F6 |

  Two more fields are read from the stack: `computed_time` at SS:[BP-2] and `on_ground` at
  SS:[BP-12]. The sources for these addresses are Forged's `tools/gameplay_tick_oracle.cpp`
  and `tools/port_snapshot_bridge.cpp`.
- **Cadence on the emulated machine.** It renders within one tick: frame == tick on every
  tick, IRQ0 advances by 5 per tick, and Time = computed_time + 1. This is the `original36`
  cadence.

## Results

All four comparisons use English 1993 data, `adjust_jumps` on, and `original36` unless noted.
The comparison covers 12 fields per tick: x, y, z, vx, fuel, oxygen, steering_angle,
vertical_velocity, crash, burning_time, clock and on_ground.

| Scenario | Input | Oracle ticks | Native ticks | Mismatches | CTest |
|---|---|---:|---:|---:|---|
| `road01_cruise` | Up held from frame 0 | 283 | 283 | 0 | `verification_oracle_road01_cruise_test` |
| `road01_slalom` | Up held; Left on frames where (f/24)%2==0, Right otherwise | 290 | 290 | 0 | `verification_oracle_road01_slalom_test` |
| `road01_jump` | Up held; Space on frames where f%72==8 | 289 | 289 | 0 | `verification_oracle_road01_jump_test` |
| `demo_road00` | DEMO.REC (attract, road 0) to road end, 51 SFX | 1703 | 1703 | 0 | `verification_oracle_demo_original36_test` |
| `demo_road00` under `forged30` | same | 1703 | 1703 | 0 (clock excluded) | `verification_oracle_demo_forged30_test` |
| `demo_road00` under `forged30` with SDL-shell indexing | same | 1703 | 1703 | 1484, starting at tick 559 | known discrepancy, see below |

What the oracle traces show:
- **Cruise:** acceleration of 75 per tick up to 10922 (MAX_SPEED) and oxygen −4 per tick.
  The car falls into a hole (crash 3) at tick 174, with z falling 115 per tick, and the
  session ends on the 108-tick crash timeout.
- **Slalom:** steering_angle of ±29, flipping on the switch tick.
- **Jump:** vz 1037 on ticks 8, 80 and 152, with a peak z of 15435.

On the road-end tick, z and clock are not compared. The native trace records that tick after
`display_road_end` has zeroed both.

**Two-tick frames.** Under `forged30` the native `clock` during a two-tick frame is one ahead.
This is host Time, which by design advances once per displayed frame. All physics fields still
match. This shows that physics does not depend on cadence when input is sampled per tick.

**Known discrepancy (SDL shell, `--timing forged30`).** The product input seam
`AppInputAdapter::read_actions(ordinal)` receives no gameplay state. The SDL shell therefore
indexes DEMO.REC by the last *displayed* position (`GameplayBridgeState`, `app_sdl.cpp`). On
a two-tick frame, the second tick reads a stale record.

- On the English demo this diverges from the original at tick 559, although the demo still
  completes.
- On the Xmas editions' DEMO.REC the attract demo **wall-crashes at tick 734** instead of
  completing.

Repro:

```sh
skyroads-verify oracle --game games/skyroads-english --demo --cadence forged30 \
    --demo-indexing bridge --oracle tests/expected/oracle/demo_road00.oracle.jsonl
skyroads-verify demo --game games/skyroads-engxmas --cadence forged30
```

Under `original36`, the shipping default, live and bridge indexing are identical, because a
frame holds exactly one tick.

## Limits and next steps

- **Coverage.** Road 1 and the attract road of one edition, at one tick per frame. Not yet
  traced: other roads, editions, slab types (supply, brake, speed, fire, slippery), wall and
  explosion crashes, tunnels, mid-air `adjust_jumps` corrections, and the 72-tick road-end
  sequence. Each needs only a new scenario in `tools/oracle_trace.py`; select the level with
  Down presses in level select.
- **Sound Blaster projection.** The SB projection is unproven historically, according to
  Forged. It could only affect the bounce SFX-busy gate. The native busy rule is the
  timer-based `timer_sound_playing`. The demo's per-tick state, including its bounces,
  matched, but SFX events themselves were not read from the guest.
- **Slower-machine cadence.** Two or more ticks per frame are not observed in the oracle,
  because the emulated machine is fast. Emulating a slow machine (a CPU work profile) would
  let the `forged30` keyboard sampling be checked too.
- **Pixels.** `--shots` dumps the guest framebuffer, so **pixel-exact** evidence for the
  faithful renderer is within reach. Dump the VGA page at each 2304 and compare it with
  `FaithfulVideo` frames from `skyroads-verify`. This has not been done yet.
