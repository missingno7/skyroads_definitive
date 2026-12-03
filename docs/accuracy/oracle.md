# Oracle: traces of the original SKYROADS.EXE

The original `SKYROADS.EXE` (English 1993, 18,035 bytes, SHA-256
`ce1b1ec1…ec0f`) runs under the PortForge real-mode interpreter, driven by a
scripted keyboard timeline. A harness reads the gameplay state from guest
memory at every 36 Hz physics tick and the VGA page at every displayed
frame. The committed traces match the native engine on every tick and every
frame.

## What can be reproduced

| | Needs | From a clone |
|---|---|---|
| **Checking** the native engine against the committed traces | the English 1993 data in `games/skyroads-english` | yes: `ctest -R "verification_(oracle\|frames)"` |
| **Producing** a trace of the original | a private PortForge checkout (the `skyroads_forged` repository: the interpreter, a boot snapshot, the device profile and the original executable) | no |

The fixtures in `tests/expected/oracle/` are the evidence that stays with
the repository. Each trace's header line names the executable's hash and how
it was sampled.

| Fixture | Contents |
|---|---|
| `<scenario>.oracle.jsonl` | `SKYROADS_ORACLE_TRACE_V1`: per tick, the tick, the frame and 12 state fields (13 with `sound_fx_time` in the demo traces) |
| `<scenario>.frames.txt` | per displayed frame, an FNV-1a 64 hash of the 64000 palette indices and one of the 768 DAC bytes. Pictures are not committed |
| `<scenario>.input.txt` | the frame-indexed `SKYROADS_INPUT_V1` script of a feature scenario |

## Results

English 1993 data, `adjust_jumps` on, one tick per displayed frame. State is
compared on 12 fields per tick: x, y, z, vx, fuel, oxygen, steering_angle,
vertical_velocity, crash, burning_time, clock and on_ground. Frames are
compared on indices and DAC. Every row has zero mismatches; the tests are
`verification_oracle_<name>_test` and `verification_frames_<name>_test`
(for `demo_road00`: `verification_oracle_demo_test`,
`verification_frames_demo_test`).

| Scenario | Road | Input and what it exercises | Ticks | Frames |
|---|---:|---|---:|---:|
| `road01_cruise` | 1 | Up held: acceleration to MAX_SPEED, a fall into a hole (crash 3), the 108-tick crash timeout | 283 | 283 |
| `road01_slalom` | 1 | Up held; Left and Right alternating every 24 frames: steering ±29 | 290 | 290 |
| `road01_jump` | 1 | Up held; Space on frames where f % 72 == 8: three jumps | 289 | 289 |
| `demo_road00` | 0 | DEMO.REC on the attract road to the road end, 51 effects | 1703 | 1775 (1703 + 72 road end) |
| `road05_roof` | 5 | driving on block tops, hole crash | 125 | 125 |
| `road11_jump_adjust` | 11 | a mid-air `adjust_jumps` correction | 100 | 100 |
| `road20_tunnel` | 20 | a tunnel | 113 | 113 |
| `road21_slippery` | 21 | slippery slabs | 143 | 143 |
| `road24_supplies` | 24 | a supplies slab (fuel and oxygen refill), a tunnel | 125 | 125 |
| `road27_brake` | 27 | brake (sticky) slabs | 303 | 303 |
| `road27_oxygen_out` | 27 | running out of oxygen (crash 5) | 222 | 222 |
| `road30_explosion` | 30 | an explosion crash (crash 2, burning) | 93 | 93 |
| `road30_fire` | 30 | speed and fire slabs, burning, hole crash | 60 | 60 |
| `road30_wall` | 30 | a wall crash (crash 1) | 60 | 60 |

The road 1 scenarios use the built-in patterns of `skyroads-verify`; the
feature scenarios use committed scripts found with `skyroads-verify
coverage`, each played until the first `game_body` return.

On the road-end tick z and clock are not compared: the native trace records
that tick after `display_road_end` has zeroed both. The 72 frames of the
road end are compared by pixels.

**The replay player.** `skyroads-verify frames --replay T` compares the
frames of the app's replay player (`ReplayPlayback` and `show_view_state`)
from tick *T*: from the start, and after a seek into the middle of a run
(`verification_frames_replay_road27_brake_0_test`,
`verification_frames_replay_road27_brake_150_test`).

### Sound devices

`gen_sound_fx` (1010:03C2) plays an effect on the Sound Blaster when `sbport`
(DS:0CB6) is nonzero, and otherwise points `Sound_FX_Ptr` (DS:0BD0) at the
effect's zero-terminated list of PIT divisors, which the timer interrupt
plays one word per 36 Hz tick. `sound_fx_playing` (1010:0476), which decides
whether a bounce starts its sound, differs with the device:

| Device | An effect counts as playing |
|---|---|
| Sound Blaster | for 8 ticks after `sound_fx_time` (DS:AF38) |
| PC speaker | while its list has words left (bounce 2 ticks, push 1, fuel-out 5, supplies 6, explosion 13) |
| PC speaker, sound off (`cfg.silence`, DS:451A) | never |

`GameplaySoundGate` (`src/game/gameplay_sound.hpp`) implements these rules.
The demo traces record `sound_fx_time` on every tick, and it is compared as
a thirteenth field:

| Scenario | Device | Effects started | Ticks | Test |
|---|---|---:|---:|---|
| `demo_road00` | Sound Blaster | 51 | 1703 | `verification_oracle_demo_test` |
| `demo_road00_speaker` | PC speaker (`--no-sb`: detection leaves `sbport` at 0) | 65 | 1703 | `verification_oracle_demo_speaker_test` |

The speaker trace checked with the Sound Blaster rule diverges at tick 595,
so the field tells the two rules apart. The driving is the same with either
device; only which bounces make a sound differs.

## Limits

- **Coverage.** Roads 0, 1, 5, 11, 20, 21, 24, 27 and 30 of the English 1993
  data. Every slab type, tunnels, block tops, `adjust_jumps` corrections,
  the wall, explosion, hole and oxygen crashes and the road end are traced.
  Not reached by any trace: running out of fuel (crash 4) and the tunnel
  crash (crash 6). The other releases share the 1993 build's game code
  ([editions.md](editions.md) §4.1), so their roads exercise the same code
  with other data; none is traced itself. The Cosmonaut 2 beta's own game
  code is documented but not reproduced.
- **Pixels.** Compared: every displayed gameplay frame and the 72 road-end
  frames of the runs above. Not compared: the opening ship before frame 0,
  the fades, the menus and the intro. The completion text is not drawn at
  all, by decision ([README.md](README.md), "Intentional deviations").
- **Sound.** `sound_fx_time` is compared in the two demo traces only; the
  other traces do not carry the field. The emulated card is PortForge's
  Sound Blaster compatibility projection (SB-2, 0x220, IRQ 7, DMA 1), not a
  model proven against a particular card; it can reach gameplay only through
  the "still playing" rule above.
- **Authority.** The traces are observational runs. They do not go through
  the earlier project's replay-artifact provenance layer.

## Producing a trace

Needs the private checkout; nothing is written into it. Outputs go to the
git-ignored `artifacts/oracle/`.

| Item | Where |
|---|---|
| PortForge (header-only C++) and the road decoder used to identify the road | `<forged>/port_forge`, `<forged>/native` |
| Boot snapshot | `<forged>/artifacts/boot_image_unpoisoned.pfsnapshot` |
| Original program and data | `<forged>/assets` (copied to `artifacts/oracle/work/assets` before a run) |
| Device profile | `<forged>/game.json` |
| Harness | `tools/oracle/verify_oracle_harness.cpp` (outside the CMake build: it needs the PortForge headers) |
| Driver | `tools/oracle_trace.py`: builds the harness, runs a scenario, writes the trace and its meta file |

```sh
python -I tools/oracle_trace.py all --forged <forged> --rebuild   # cruise, slalom, jump, demo
python -I tools/oracle_trace.py road01_slalom --forged <forged> --frames
python -I tools/oracle_trace.py demo_road00 --forged <forged> --no-sb --suffix _speaker
python -I tools/oracle_trace.py --forged <forged> --road 27 --name road27_brake \
    --script tests/expected/oracle/road27_brake.input.txt --frames
```

| Option | Effect |
|---|---|
| `--frames` | also writes every displayed frame to `artifacts/oracle/<scenario>.frames/` |
| `--no-sb` | runs without the emulated Sound Blaster |
| `--script FILE --road N --name NAME` | plays a frame-indexed script on road *N* |
| `--fixture`, `--fixture-only` | writes the compact trace (and a script scenario's script) to `tests/expected/oracle/` |

Comparing a new trace, and promoting it to a fixture:

```sh
skyroads-verify oracle --game games/skyroads-english --road 27 \
    --script tests/expected/oracle/road27_brake.input.txt \
    --oracle artifacts/oracle/road27_brake.oracle.jsonl
skyroads-verify frames --game games/skyroads-english --road 27 \
    --script tests/expected/oracle/road27_brake.input.txt \
    --oracle-frames artifacts/oracle/road27_brake.frames [--diff-out DIR]
skyroads-verify frames ... --oracle-frames DIR --write tests/expected/oracle/road27_brake.frames.txt
```

`--diff-out` writes the original frame, the native frame and a marked
difference as PPM files. `tools/oracle_compare.py` compares an oracle trace
with a native `skyroads-verify trace --out` file. A new scenario also needs
its name in the list in `tests/CMakeLists.txt`.

**Finding scenarios.** `skyroads-verify coverage` runs seeded random
frame-indexed inputs on every road and logs what each run exercises: brake,
slippery, supplies and speed slabs, burning, tunnels, block tops,
`adjust_jumps` corrections, each crash type and the road end. It prints the
shortest run per feature; `--dump DIR` writes those scripts. `--plan SEED`
adds a greedy lookahead planner per road for runs that survive longer.

## How the original is driven and sampled

### Reaching gameplay

The menus block in INT 21h console input. While the game waits for input the
harness advances machine time to the next IRQ, scripted input or PCM
deadline, and drains Sound Blaster PCM every 5 ms of guest time.

Every key press is 150 ms down, then up. The menu sequence to road 1, in
guest time:

| Time (ms) | Key | Effect |
|---|---|---|
| 8000 | Enter | skips the intro |
| 12000 | Enter | selects "Start!" in the main menu |
| 16000 | Enter | accepts the default selection, road 1 |

Road *N* is chosen with *N*−1 Down presses in the level select, from 16.0 s,
300 ms apart, and Enter 1 s after the last. The attract demo needs no input.
The driver identifies the road by matching the guest road table at DS:162C
and the config words against `ROADS.LZS`, refuses a session on another road,
and checks that the guest's throttle and steering inputs equal the script on
every tick.

### Input timing

Keys for displayed frame *f* are delivered as scancodes (IRQ1):

- frame 0: at the first 1010:1FD9 (`game_body`);
- frame *f* ≥ 1: right after the *f*-th execution of 1010:2304
  (`switch_pages`).

Both points precede that frame's `get_controls` at 1010:2307, which is the
`unit frame` meaning of `SKYROADS_INPUT_V1`. Each change of the script's
mask becomes one delivery of break and make codes.

| Key | Scancode | Effect |
|---|---|---|
| Up | 0x48 | throttle |
| Down | 0x50 | brake |
| Left | 0x4B | steer left |
| Right | 0x4D | steer right |
| Space | 0x39 | jump |

Break codes are the scancode plus 0x80 (`miscasm.asm` scancode table,
confirmed in the EXE bytes).

### Sampling and addresses

- **Tick n** is the *n*-th execution of 1010:2324 (fixed-tick entry) after
  the latest 1010:1FD9.
- **State after tick n** is sampled when 1010:2AF9 (`computed_time++`) is
  about to execute, or 1010:241B on the road-end exit. The native trace
  records the state after tick *n* the same way.
- **`frame`** counts 1010:2304 executions minus one.
- **A displayed frame** is the mode 13h page (64000 indices) and the DAC
  (768 six-bit values) at each 1010:2304, after `display()` and
  `display_controls()` have drawn into A000h. `display_road_end`
  (1010:0F05) shows each of its 72 frames with its own `switch_pages` call
  at 1010:0F3C; those frames are numbered on after the gameplay frames.
- **Timing on the emulated machine:** it renders within one tick, so there
  is one frame per tick, IRQ0 advances by 5 per tick, and Time =
  computed_time + 1, as SkyRoads Definitive runs.

Fields, DS-relative:

| Field | Address | | Field | Address |
|---|---|---|---|---|
| `x` (u32 16.16) | 9618 | | `burning_time` | 456A |
| `y` | AF1C | | Time (`clock`) | 1600 |
| `z` | AF2C | | throttle input | 9330 |
| `vx` (s32) | 54AC | | steer input | 95F4 |
| `fuel` | 5494 | | jump input | 547A |
| `oxygen` | B13C | | road length | 41C0 |
| `steering_angle` | 4568 | | gravity | 4562 |
| `vertical_velocity` | 9336 | | oxygen time | 4566 |
| `sink_velocity` | 5496 | | fuel distance | 54A2 |
| `vertical_acceleration` | 54AA | | control device | 95F6 |
| `crash` | 456E | | `sound_fx_time` | AF38 |
| `crash_time` | 4558 | | | |

Two more are read from the stack: `computed_time` at SS:[BP-2] and
`on_ground` at SS:[BP-12].

The native side of `frames` draws the same run through the game's own
faithful path (`GameplayPicture`: the opening ship, the copydif presenter
and the dashboard, which `display_controls()` paints incrementally onto the
visible page) and compares every displayed frame.
