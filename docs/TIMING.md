# Timing

Sources: `original/miscasm.asm`, `original/game.c` (historical tree),
`docs/audit/vanilla.md` §3.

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
`src/game/gameplay_session.hpp` and by the native `RoadRun` in
`src/game/road_run.hpp`):

1. draw one frame (road, ship, dashboard);
2. busy-wait while `Time == frame_time`, i.e. until the next tick edge;
3. sample the player controls once (`get_controls`); the recorded demo is
   sampled once per tick instead;
4. run one fixed physics step for every tick that elapsed.

So the simulation runs at a fixed 36.0043 Hz, and a frame is shown once per
tick: SkyRoads Definitive runs exactly one physics step per displayed frame
and paces that frame to five PIT periods (5 × 6628 / 1 193 182 s ≈ 27.77 ms).
There is no vertical-retrace wait in the gameplay loop.

The intro, menu and fade timings are specified in 36 Hz `Time` ticks in the
original source and use the same clock.

## Presentation

Rendering is independent of the simulation. The faithful presentation shows
each authoritative frame. The enhanced presentation may draw at 60–240 Hz or
uncapped and interpolates, read-only, between authoritative states.

## Verification

* `skyroads --smoke-frames N` checks that the attract road advances one tick
  per displayed frame.
* `skyroads-verify` traces record every tick; the oracle fixtures in
  `tests/expected/oracle/` compare them with the original executable tick by
  tick (`docs/accuracy/oracle.md`).
