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

The raw traces nest the state *before* each tick under `"pre"`; `skyroads-verify oracle` reads
only the top-level fields (the state after the tick), so raw traces and fixtures compare alike.

To promote a trace to a fixture, rerun it with `--fixture` (or `--fixture-only` for a trace that
already exists). This writes the compact trace to `tests/expected/oracle/` and, for a script
scenario, copies the script beside it. Then write the frame hashes with `skyroads-verify frames
... --write` and add the scenario to the list in `tests/CMakeLists.txt`.

### Any road, any input

`--script FILE --road N --name NAME` plays a frame-indexed `SKYROADS_INPUT_V1` script (the format
`skyroads-verify --script` reads) on road *N*. Road *N* is chosen with *N*−1 Down presses in level
select, from 16.0 s, 300 ms apart (the level select does not take keys before about 15 s), and
Enter 1 s after the last. Each mask change becomes one delivery of break and make codes at that
frame's input point (below). The driver refuses a session whose road table is not road *N*, and
checks that the guest's throttle and steering inputs equal the script on every tick.

```sh
python -I tools/oracle_trace.py --script tests/expected/oracle/road27_brake.input.txt \
    --road 27 --name road27_brake --frames [--fixture]
build-verify/skyroads-verify oracle --game games/skyroads-english --road 27 \
    --script tests/expected/oracle/road27_brake.input.txt --oracle artifacts/oracle/road27_brake.oracle.jsonl
```

The scripts come from `skyroads-verify coverage`. It runs seeded random frame-indexed inputs on
every road (45,000 runs take about 7 s) and logs what each run exercised: brake, slippery,
supplies and speed slabs, burning, tunnels, block tops, `adjust_jumps` corrections, each crash
type and the road end. It then prints the shortest run per feature, and `--dump DIR` writes those
scripts. `--plan SEED` adds a greedy lookahead planner per road that finds longer runs (it found
oxygen running out, which random input reaches only on road 27).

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
- **Timing on the emulated machine.** It renders within one tick: one frame per tick, IRQ0
  advances by 5 per tick, and Time = computed_time + 1, exactly as SkyRoads Definitive runs.

## Results

All four comparisons use English 1993 data with `adjust_jumps` on.
The comparison covers 12 fields per tick: x, y, z, vx, fuel, oxygen, steering_angle,
vertical_velocity, crash, burning_time, clock and on_ground.

| Scenario | Input | Oracle ticks | Native ticks | Mismatches | CTest |
|---|---|---:|---:|---:|---|
| `road01_cruise` | Up held from frame 0 | 283 | 283 | 0 | `verification_oracle_road01_cruise_test` |
| `road01_slalom` | Up held; Left on frames where (f/24)%2==0, Right otherwise | 290 | 290 | 0 | `verification_oracle_road01_slalom_test` |
| `road01_jump` | Up held; Space on frames where f%72==8 | 289 | 289 | 0 | `verification_oracle_road01_jump_test` |
| `demo_road00` | DEMO.REC (attract, road 0) to road end, 51 SFX | 1703 | 1703 | 0 | `verification_oracle_demo_test` |

Ten feature scenarios, frame-indexed scripts from `skyroads-verify coverage`, each until the first
`game_body` return:

| Scenario | Road | Exercises | Oracle ticks | Native ticks | Mismatches |
|---|---:|---|---:|---:|---:|
| `road05_roof` | 5 | driving on block tops (roof surface), hole crash | 125 | 125 | 0 |
| `road11_jump_adjust` | 11 | a mid-air `adjust_jumps` correction | 100 | 100 | 0 |
| `road20_tunnel` | 20 | a tunnel | 113 | 113 | 0 |
| `road21_slippery` | 21 | slippery slabs | 143 | 143 | 0 |
| `road24_supplies` | 24 | a supplies slab (fuel and oxygen refill), a tunnel | 125 | 125 | 0 |
| `road27_brake` | 27 | brake (sticky) slabs | 303 | 303 | 0 |
| `road27_oxygen_out` | 27 | running out of oxygen (crash 5) | 222 | 222 | 0 |
| `road30_explosion` | 30 | an explosion crash (crash 2, burning) | 93 | 93 | 0 |
| `road30_fire` | 30 | speed and fire slabs, burning, hole crash | 60 | 60 | 0 |
| `road30_wall` | 30 | a wall crash (crash 1) | 60 | 60 | 0 |

Each has the CTest `verification_oracle_<scenario>_test`. Eight more runs that were traced and
matched but not committed (they repeat these features) were on roads 3, 9 (oxygen running out
after 840 ticks), 16 (two), 21, 27, 30 and the first road 3 check.

What the oracle traces show:
- **Cruise:** acceleration of 75 per tick up to 10922 (MAX_SPEED) and oxygen −4 per tick.
  The car falls into a hole (crash 3) at tick 174, with z falling 115 per tick, and the
  session ends on the 108-tick crash timeout.
- **Slalom:** steering_angle of ±29, flipping on the switch tick.
- **Jump:** vz 1037 on ticks 8, 80 and 152, with a peak z of 15435.

On the road-end tick, z and clock are not compared. The native trace records that tick after
`display_road_end` has zeroed both.

## Pixels

The same runs are compared frame by frame. `--frames` makes the harness write every displayed
gameplay frame: at each 1010:2304 (`switch_pages`, after `display()` and `display_controls()` have
drawn the frame into A000h), the 64000 mode 13h indices and the DAC as 768 six-bit values. The
road end is included: `display_road_end` (1010:0F05) shows each of its 72 frames with its own
`switch_pages` call at 1010:0F3C, and those frames are numbered on after the gameplay frames.
`skyroads-verify frames` renders the same run through the shell's own faithful path
(`GameplayPicture`: the opening ship, the copydif presenter and the dashboard). It then compares
every displayed frame, the road end included, indices and palette:

```sh
python -I tools/oracle_trace.py road01_slalom --frames      # artifacts/oracle/road01_slalom.frames/
build-verify/skyroads-verify frames --game games/skyroads-english --road 1 --pattern slalom \
    --oracle-frames artifacts/oracle/road01_slalom.frames [--diff-out DIR]
build-verify/skyroads-verify frames ... --oracle-frames DIR --write tests/expected/oracle/X.frames.txt
```

`--diff-out` writes the original, the native frame and a marked difference as PPM files, plus the
native frame's raw indices (several palette entries share a colour). Pictures stay out of the
repository: the committed fixtures `tests/expected/oracle/*.frames.txt` hold one FNV-1a 64 hash of
the indices and one of the DAC per frame, and the tests check against those.

| Scenario | Frames | Exact | CTest |
|---|---:|---:|---|
| `road01_cruise` | 283 | 283 | `verification_frames_road01_cruise_test` |
| `road01_slalom` | 290 | 290 | `verification_frames_road01_slalom_test` |
| `road01_jump` | 289 | 289 | `verification_frames_road01_jump_test` |
| `demo_road00` | 1775 (1703 + 72 road end) | 1775 | `verification_frames_demo_test` |
| `road05_roof` | 125 | 125 | `verification_frames_road05_roof_test` |
| `road11_jump_adjust` | 100 | 100 | `verification_frames_road11_jump_adjust_test` |
| `road20_tunnel` | 113 | 113 | `verification_frames_road20_tunnel_test` |
| `road21_slippery` | 143 | 143 | `verification_frames_road21_slippery_test` |
| `road24_supplies` | 125 | 125 | `verification_frames_road24_supplies_test` |
| `road27_brake` | 303 | 303 | `verification_frames_road27_brake_test` |
| `road27_oxygen_out` | 222 | 222 | `verification_frames_road27_oxygen_out_test` |
| `road30_explosion` | 93 | 93 | `verification_frames_road30_explosion_test` |
| `road30_fire` | 60 | 60 | `verification_frames_road30_fire_test` |
| `road30_wall` | 60 | 60 | `verification_frames_road30_wall_test` |

`--replay T` compares the replay player's frames instead: the run is recorded, then played back
through `ReplayPlayback` and `show_view_state`, the code the app's player uses, from tick *T*
(CTest `verification_frames_replay_road27_brake_{0,150}_test`). From the start and after seeks
into the middle of the brake, wall, tunnel, oxygen, jump-correction and supplies runs, every frame
equals the original's.

The comparison found three faults, all now fixed:

- The replay player started a view with `begin_level` and went straight to gameplay frames,
  without game()'s opening ship. The copydif presenter therefore never had a whole road on the
  page, and parts the frames did not change stayed black. A seek started the gauges clean, without
  the "off" colours of segments that had dropped. The player now gets every state in order
  (`ReplayFrame`): at the start it draws the opening ship as the run did; states a seek passes
  over advance only the dashboard (`advance_faithful_dashboard`, the same `display_controls()`
  step); the first state drawn after a jump is redrawn whole (video's `all_screen`).

- The verifier had its own copy of the shell's faithful path, and the copy had drifted: it skipped
  the opening ship, which the presenter draws with `all_screen` set. Without it, the copydif
  presenter copied only changed fragments onto a page that never held the road. The verifier now
  draws through `GameplayPicture`, so it checks what the game shows.
- The dashboard. `display_controls()` paints only what changed since the last frame, onto the
  visible page: a gauge segment that drops out is painted in the "off" colours (dashboard colours 0
  and 1, indices 92 and 93), not restored from the clean dashboard picture. The presenter rebuilt
  the dashboard from the clean picture every frame, so from the attract demo's first slowdown
  (frame 226) the unlit speed segments differed. The presenter now keeps the dashboard and
  `display_controls()`'s memory (`FaithfulDashboardMemory`: e_speed, e_oxy_disp, e_fuel_disp,
  e_distance, e_adjusting, e_fuelout_blink_on, reset at every road start). It paints the changes
  as the original does, including the warning lamp's colour exchange on each blink change.


## Sound devices

`gen_sound_fx` (1010:03C2) plays the effect on the Sound Blaster when `sbport` (DS:0CB6) is
nonzero, and otherwise points `Sound_FX_Ptr` (DS:0BD0) at the effect's zero-terminated list of
PIT divisors, which the timer interrupt plays one word per 36 Hz tick. `sound_fx_playing`
(1010:0476), which decides whether a bounce starts its sound, differs with them: the Sound Blaster
counts an effect as playing for 8 ticks after `sound_fx_time` (DS:AF38), the speaker while its
list has words left (bounce 2 ticks, push 1, fuel-out 5, supplies 6, explosion 13), and a speaker
game with the sound off (`cfg.silence`, DS:451A) never counts one. The trace records
`sound_fx_time`, the speaker's current word, `sbport` and `silence` on every tick.

`--no-sb` runs the original without the emulated card: its detection leaves `sbport` at 0 and the
game takes the speaker path (`python -I tools/oracle_trace.py demo_road00 --no-sb --suffix
_speaker`). The attract demo then starts 65 effects instead of the Sound Blaster's 51. The native
`GameplaySoundGate` (`src/game/gameplay_sound.hpp`) reproduces both rules; `skyroads-verify oracle
--sound speaker` selects the speaker, and `sound_fx_time` is compared whenever a trace has it:

| Scenario | Device | Ticks | Mismatches (13 fields) | CTest |
|---|---|---:|---:|---|
| `demo_road00` | Sound Blaster | 1703 | 0 | `verification_oracle_demo_test` |
| `demo_road00_speaker` | PC speaker | 1703 | 0 | `verification_oracle_demo_speaker_test` |

The speaker demo checked with the Sound Blaster rule diverges at tick 595, so the field does tell
the two rules apart. The driving itself is the same with either device; only which bounces make a
sound, and so `sound_fx_time`, changes.

## Limits and next steps

- **Coverage.** Roads 0, 1, 5, 11, 20, 21, 24, 27 and 30 of the English 1993 data, at one tick
  per frame. Every slab type, tunnels, block tops, `adjust_jumps` corrections, the wall,
  explosion, hole and oxygen crashes, and the road end (state up to the road-end call, then its
  72 frames by pixels) are traced. Not reached by any run: running out of fuel (crash 4) and the
  tunnel crash (crash 6); a scripted route to them needs a longer survival than the random
  search and the planner find. The other releases share the 1993 build's game code
  ([audit/editions.md](../audit/editions.md) §4.1), so their roads exercise the same code with
  other data. The Cosmonaut 2 beta plays its roads with the release game code by decision; its
  own code is documented but not reproduced.
- **Sound Blaster projection.** The SB projection is unproven historically, according to
  Forged. It could only affect the bounce SFX-busy gate. The native busy rule is the
  timer-based `timer_sound_playing`. The demo's per-tick state, including its bounces,
  matched, but SFX events themselves were not read from the guest.
- **Pixels.** Compared: every displayed gameplay frame and the 72 road-end frames, in all the
  runs above. Not yet compared: the opening ship before frame 0, the fades, the completion text,
  the menus and the intro.
