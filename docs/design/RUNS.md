# Design proposal: native runs, replays, ghosts and the post-race flow

Status: **in progress** (2026-12-01). Implemented: `RoadRun` (§2), launcher
play with the pause menu and results card (§4), the `.srrun` format with
automatic best and recent runs (§3, §6), and the road preview playing a run
(§4), and the replay player (§4). The rest is still a proposal.

## 1. Where the engine stands

* **Authoritative physics is already native and pure.** `gameplay_tick`
  is a function of (state, persistent, config, controls, game clock).
  `sound_busy` is derived from state, and road and tunnel lookups come
  from data.
* **Foundations committed this session.** `GameplayStepper` steps one tick
  at a time. `ProductTickObserver` reports every tick from the real
  session. Runs (`.srrun`, §3) store the controls and clock for each tick.
  `skyroads-verify ghost-check` shows that re-simulating a recorded run
  reproduces it exactly: about 160k ticks across three editions,
  including DEMO.REC played to the road end.
* **What is still "the old game".** `run_gameplay_session` and
  `run_gameplay_game_parent` own the loop and call the host back. The host
  draws a frame, waits on the clock, reads controls, runs N ticks, then
  plays the crash or burning terminal sequence and the road-end sequence.
  The SDL shell sits inside those callbacks: pacing, rendering, events and
  the F1 overlay all run from within `display_controls`. (The shell now
  handles F1 between frames, like Esc.) This is the
  inversion the Forged audit flagged. Because of it, a pause menu, a
  results screen, a replay player and a ghost would all have to be wedged
  into callbacks.

## 2. Proposal: take over the run with a native `RoadRun` state machine

Replace the callback-driven session with an object the shell drives:

```
RoadRun run(road, config, rules, recorder*);
while (...) {
    run.set_controls(input);        // sampled by the shell
    run.advance_ticks(n);           // n = ticks due from a 36.0043 Hz accumulator
    render(run.snapshot(), alpha);  // read-only, any refresh rate
}
```

* **The phases are explicit:** `Opening` (the original start fade and
  timing), `Racing`, `Crashing` (crash type and timer), `Burning`,
  `RoadEnd` (the original end-of-road sequence), `Finished(result)`.
  Each phase transition is copied exactly from `gameplay_session.hpp` and
  `gameplay_game.hpp`, which are themselves line-mapped to `game.c`.
* **Time is fixed ticks only.** No wall clock ever enters `RoadRun`: one
  physics step per frame, controls sampled once per frame (per tick for
  the recorded demo), exactly as `game.c`.
* **The shell owns pacing and presentation**, so pause, overlays,
  results, replay seek and ghosts are ordinary shell states.
* **Verification gate.** For every road and edition, plus
  DEMO.REC, `RoadRun` must produce per-tick and per-frame state hashes
  identical to the current session through the existing
  cross-check/golden/oracle suite, before the launcher switches to it.
  The original-menus path ("play from the intro") then moves onto
  `RoadRun` as well, so only one engine remains. `run_gameplay_session`
  stays only as a test-time reference until it is retired.
* **Rules that differ by mode are named, never improvised:**
  * `OriginalRules`: Esc aborts at once, a crash restarts the road,
    completion bumps the SKYROADS.CFG counter. Used by the intro/menus
    path and verified.
  * `PortRules`: Esc opens a pause menu and a crash goes to the results
    screen. The physics is the same in both.

## 3. One recording format for replays and ghosts

A ghost is just a replay that the launcher picked (your best, the last
run, or one you imported). The format is `.srrun` (`src/game/replay.hpp`),
little-endian, chunked and versioned: an 8-byte magic (`SRRUN 1A 0D 0A`),
a format version, then `id + length + payload` chunks.

| chunk | content |
|---|---|
| `HEAD` | road number, **road digest** (config + cells), `adjust_jumps`, recording time, state-hash version, engine build, edition content id, player name |
| `INPT` | per-tick controls (5 bits) and game-clock delta, run-length encoded |
| `CHKP` | the authoritative state hash every 36 ticks (about one second), to detect desync |
| `RSLT` | exit (completed, crashed, aborted), crash type, ticks to the road end, fuel and oxygen at the end, final state hash |
| `CRC ` | CRC-32 of everything before it; always the last chunk |

* **Size:** a real 8-second run is 267 bytes; a 2-minute run is about
  1.5 KB, most of it checkpoints.
* **Validity:** `check_run` re-simulates a run on a road and requires the
  same road digest and state-hash version, every checkpoint, the result
  and the final state. A run recorded on another version of a road is
  refused for playback but kept on disk.
* **Versioning:** readers skip chunks they don't know, so later versions
  can add chunks without breaking older files. No seek snapshots are
  stored: re-simulating a whole road takes milliseconds, so the replay
  player can seek by re-simulating.
* **Verification:** `skyroads-verify ghost-check` records real product
  runs through `RunRecorder`, round-trips them through the file format,
  runs `check_run` and compares every tick with the product. It also checks
  that damaged files and runs from another road are refused.
  `skyroads-verify run-check --run FILE|DIR` checks saved replays against
  a game, and `skyroads-verify record --road N --out FILE` writes a
  scripted run (for fixtures and testing the preview).

## 4. Player-facing flow (launcher mode)

0. **Road page preview**
   * The preview plays the road's best run, else its newest recent or
     saved run, tick by tick with the ship, looping. Without a run it is the
     slow fly-through. Only runs that pass `check_run` on the installed road
     are shown (`RunLibrary::showcase`).
   * The preview and gameplay draw a state through the same
     `GameplayPicture` (faithful frame, ship billboard and shadow, enhanced
     scene); the preview leaves out the dashboard.
1. **Road page → Enter**
   * A short "ready" overlay shows best time, ghost on/off and the ghost
     source.
2. **Racing**
   * HUD additions (enhanced only, optional): run timer, delta to the
     ghost, split markers.
   * The faithful presentation stays pixel-original unless you opt in.
3. **Esc: pause menu**
   * Resume, Restart (R), Settings, Quit to roads.
   * The game time freezes; `RoadRun` simply isn't advanced.
4. **Finish: results screen**
   * Time, delta to best, *NEW BEST*, fuel and oxygen remaining, splits.
   * Actions:
     * **Retry** (R, instant)
     * **Watch replay**
     * **Save replay**: give it a name; otherwise it is kept in "recent"
     * **Next road**
     * **Back to roads**
   * Best runs are always kept as the ghost automatically.
5. **Crash**
   * The original crash animation plays and the road restarts, as in the
     original. The results card appears only at the finish.
6. **Replay player**
   * Opened from the results card (**Watch replay**), from the road page
     (**R Watch**, the run the preview shows), from the replay browser or
     with `--replay FILE`.
   * The run in the full gameplay view, faithful or enhanced as set (F1
     switches live). A control bar: play/pause, time, 0.25x-4x, a seek bar
     and close; it hides after 3 s of playing untouched.
   * Keys: Space or Enter pause; Left/Right seek 5 s, or step one tick
     while paused; Up/Down speed; Esc back.
   * `ReplayPlayback` (`src/game/replay_playback.hpp`) owns the clock and
     re-simulates: seeking back restarts the simulation, long skips draw
     from a fresh view, short ones draw every tick in between.
     `replay_playback_test` checks every state shown against a separate
     simulation, including random seeks.
   * Later: optional ghost overlay of another run.

## 5. Ghosts

* **Source:** personal best (default), last run, or any saved/imported
  replay.
* **Stepping:** the ghost is a second `RoadRun` stepped in lockstep with
  the player, the same tick index for both. It's cheap and needs no
  physics changes.
* **Enhanced rendering:** a translucent (dithered) ship billboard,
  depth-tested against the 3D road, placed through the same recovered
  TREKDAT lens as the player.
* **Faithful mode:** off by default, because it is not original. If you
  turn it on, it is drawn into the indexed frame as a stippled sprite.

## 6. Persistence

Per installation, keyed by content id. Campaigns are separate.

```
<user>/installations/<id>/SKYROADS.CFG   original progress (unchanged format)
                         /stats.json     attempts, completions, best ticks
                         /replays/best/ROAD07-<road digest>.srrun
                         /replays/recent/ROAD07-<date>-<time>.srrun   (last 5 per road)
                         /replays/saved/Road 07 <date> <time>.srrun
```

* Every finished or crashed launcher run goes to `recent/`. Runs left
  through the pause menu (Restart road, Quit) are not kept.
* A completed run that is strictly faster than the stored best replaces
  it automatically. The best is keyed by the road digest, so an edited
  road starts a new best and the old one stays.
* **Save replay** on the results card copies the run to `saved/`; saved
  files are never overwritten.
* Demo previews and editor playtests are not recorded.

## 7. Other port features this enables (later, optional)

* **Practice mode:** start from any row and restore a checkpoint after a
  crash. Practice runs are flagged and never set records.
* **Whole-world and whole-game timer** (speedrun mode), using splits per
  road.
* **Input rebinding and gamepad tuning** in the settings page.
* **Video export of replays:** headless re-render at any resolution.
* **Replay-based regression fixtures:** every saved replay is also a
  determinism test.

## 8. Order of work, each step verified before the next

1. `RoadRun` with original rules. Gate: hash equality with the current
   session for every road, edition and DEMO.REC. *Done.*
2. Shell drives `RoadRun` for launcher play (`ProductRoadDriver`): pause
   menu, then results screen. Gate: `roadrun-check` compares the driven
   path's adapter-call digest with `run_product_level`. *Done.*
3. `.srrun` writer and reader, with auto-save of best and recent runs.
   Gate: `ghost-check` (file round trip and exact re-simulation) and
   `run_library_test`. *Done.*
4. Road preview plays the best or newest run. Gate: `run_library_test`
   (showcase choice, including runs that don't reproduce). *Done.*
5. Replay player. Gate: `replay_playback_test`. *Done.*
5b. Replay browser: a road's or map's options (right-click, M, the Menu
   key, gamepad Y) have **Replays...**, every stored run of that road with
   its date and time: the bests (also of older road versions), saved and
   recent runs. Each run can be watched (when it was recorded on this
   version of the road), kept as a saved copy, renamed (saved runs) or
   deleted after a confirmation. `RunLibrary::list/remove/rename`; gates:
   `run_library_test`, `library_view_test`. *Done.*
6. Ghost (enhanced), then the timer and delta HUD. *Done:* `GhostRun`
   (`src/game/ghost.hpp`) re-simulates the ghost's recorded controls one
   tick per player tick (a `ProductTickObservers` fan-out beside the
   recorder) and refuses runs that do not reproduce on the road. The
   enhanced view draws its own CARS pose as a stippled, paled billboard:
   the original placement scaled about the vanishing point by the lens
   ratio for its distance, depth-tested against the road and drawn after
   the player's ship. The run timer at the top shows the time and the gap
   to the ghost where the player is (green ahead, red behind). Settings:
   **Ghost** (Off / Best run) and **Run timer**; the replay browser's
   **Race against it** races any run of that road. Launcher play only:
   the original menus stay original, and faithful mode draws no ghost.
   Gate: `ghost_test`.
7. Move the intro/menus path onto `RoadRun` and retire the inverted
   session from the product. *Done:* the attract demo, level-select roads
   and the smoke run go through `ProductRoadDriver` with `OriginalRules`
   (Esc ends the road at once); level-select runs are recorded and kept
   like launcher runs. The headless runner uses the driver too, and its
   golden digests are unchanged. `run_product_level` (ProductHost) remains
   only as the verifier's reference (`roadrun-check`, `cross-check`).
