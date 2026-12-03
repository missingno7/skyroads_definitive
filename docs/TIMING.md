# Timing

How the original times the game, and how SkyRoads Definitive does. Sources:
`miscasm.asm` and `game.c` of the historical source (not in the repository;
line numbers are that tree's), summarised in
[history/vanilla-audit.md](history/vanilla-audit.md) §3.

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

`game.c:1342-1365` (transliterated as `run_gameplay_session` in
`src/game/gameplay_session.hpp`; the game itself runs the same loop as the
state machine `RoadRun` in `src/runtime/road_run.hpp`):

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

Between frames the pacer sleeps until 0.2 ms before the next deadline (it
does not spin). Work is done only when its result changes:

- the original's menus and intro waits present a picture again only when it
  changed (or four times a second, for the window);
- the 3D renderer uploads each layer (background, cockpit, masks, shadow,
  ship) and the palette only when their bytes change, at most once a game
  tick, and looks each shader uniform up once;
- UI canvases carry a version, so an unchanged page is not uploaded again;
- the launcher and the editor draw their pages at full rate only after
  input, then 30 and, after half a minute untouched, 10 times a second; the
  editor's flying 3D preview is presented over the page as last drawn;
- a paused or finished replay draws 30 frames a second.

`SKYROADS_FRAME_STATS=1` logs the frame rate and the spread of frame
intervals every five seconds.

## Verification

* `skyroads-verify` traces record every tick with the frame that released
  it. The oracle fixtures in `tests/expected/oracle/` compare them, the game
  clock included, with the original executable tick by tick
  ([accuracy/oracle.md](accuracy/oracle.md)); `timing.one-tick-per-frame` in
  the accuracy report lists the tests.
* `verification_roadrun_test` requires `RoadRun` to show the same frames and
  read the controls at the same points as the session loop.
* The pacing of real frames is not tested; `SKYROADS_FRAME_STATS=1` shows it.
