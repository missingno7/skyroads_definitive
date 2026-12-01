# Timing: 180 Hz interrupts, 36 Hz ticks, and the "30 Hz" question

This document resolves the 30 Hz / 36 Hz terminology inherited from the Forged
project. Sources: `original/miscasm.asm`, `original/game.c` (historical tree),
`docs/audit/vanilla.md` §3, `docs/audit/forged.md` §1/Q1.

## Hardware timer

`miscasm.asm:53-58` programs PIT channel 0 with divisor `0x19E4` = 6628:

    1 193 182 Hz / 6628 = 180.0215 Hz interrupt rate

The interrupt handler (`miscasm.asm:72-105`):

| per interrupt | effect |
|---|---|
| every one (180.02 Hz) | advances the AdLib music sequencer |
| 2 of every 10 (36.0043 Hz) | increments the game clock `Time` |
| 1 of every 10 (18.002 Hz) | chains to the BIOS timer handler |

## Gameplay loop

`game.c:1342-1365` (mirrored by `run_gameplay_session` in
`src/game/gameplay_session.hpp`):

1. draw one frame (road, ship, dashboard);
2. busy-wait while `Time == frame_time` — i.e. until at least one tick edge;
3. sample the player controls **once** (`get_controls`), unless the control
   device is the recorded demo, which is sampled once **per tick**;
4. run one fixed physics step for every tick that elapsed
   (`for (; computed_time < Game_Time; computed_time++)`).

Therefore:

* **Simulation rate is fixed at 36.0043 Hz** on every machine. Physics never
  runs at 30 Hz.
* **Displayed frame rate is at most 36 fps.** On a machine that renders within
  one tick (~27.8 ms) every frame shows exactly one tick. A slower machine
  shows fewer frames and runs several ticks per frame with the same input.
* There is no vertical-retrace wait in the gameplay loop.

## Where "30 Hz" came from

The Forged project drove the original EXE through PortForge, whose DOS frame
driver delivers six 180 Hz interrupts per "outer frame" (`game.json`
`simulation_hz: 30`). Six interrupts contain one or two `Time` edges in the
pattern 2,1,1,1,1, so its recorded traces show 30 displayed frames per second
with 36 physics ticks. That is a property of the emulation harness — roughly
a machine whose frame takes ~33 ms — not of the game. Several Forged documents
call 30 Hz the "gameplay tick"; that wording is wrong. (The Forged
documentation also lists the cadence as 2,1,1,2; the code produces
2,1,1,1,1.)

## What SkyRoads Definitive does

`ProductFrameCadence` (`src/game/product_flow.hpp`):

| mode | frames | ticks per frame | input sampling | use |
|---|---|---|---|---|
| `original36` (default in the game) | 36.0043 fps, paced by 5 PIT periods (5·6628/1193182 s) | exactly 1 | every tick | authentic fast-PC behaviour |
| `forged30` (`--timing forged30`) | 30 fps | 2,1,1,1,1 | once per 6 interrupts | reproduces Forged/PortForge evidence |

Physics, collision, fuel/oxygen, the demo and the jump planner are
identical in both modes: they run the same fixed 36 Hz step. The two modes
differ only in how many ticks share one sampled input, which is exactly the
difference between a fast and a slower 1993 PC. Pure library code keeps
`forged30` as its default so the imported Forged regression fixtures keep
reproducing; the shipping shell selects `original36`.

Rendering refresh rate is independent of both: enhanced presentation may
draw at 60–240 Hz or uncapped, interpolating read-only between authoritative
tick states; faithful presentation shows each authoritative frame.

The menu, intro and fade timings are specified in 36 Hz `Time` ticks in the
original source and are unaffected by the gameplay cadence.

## Verification hooks

* `skyroads --smoke-frames N --timing original36|forged30` checks the
  attract-road tick count against the cadence model.
* The headless/verification tools record the cadence with every trace so
  golden digests are keyed by cadence (see `docs/accuracy/`).
