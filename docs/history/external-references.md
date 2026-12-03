# External SkyRoads references: audit

> **Archived (2026-12-01).** A survey of other SkyRoads projects and their licences, read from
> git-ignored clones under `external/`. It describes those code bases at that date, not SkyRoads
> Definitive. Kept as the record of what may be cross-referenced and what must not be copied.

Surveyed 2026-12-01. Public repos were shallow-cloned read-only into
`external/refs/<name>` and treated as untrusted data (nothing was built or run).
`skyroads2x` was already mirrored at `external/skyroads2x`, and the private
`missingno7/skyroads_port` at `external/skyroads_port`.

"Reuse" = copying code/text into our tree; "cross-reference" = reading it to
check our own work without copying.

## Summary table

| Project | Lang | Size | License (SPDX) | Last activity | Basis |
|---|---|---|---|---|---|
| skyroads2x (SourceForge) | C + TASM (Borland, 1993) | ~19 MB tree, ~8k src lines | SF metadata says `GPL-2.0-only`; no license file in tree | files 2007-01-23 (re-listed 2015-02) | **Bluemoon's original dev source tree** |
| pedrocatalao/skyroads-sdl | C11 + SDL2 | ~4.8k own lines (11.7 MB repo with media) | `NOASSERTION` (mixed: port of original code is unlicensed, scripts/docs/platform are MIT) | 2026-09-17, 57 commits | Line-by-line C port of the skyroads2x source |
| ammaarreshi/skyroads-port | C11 + SDL2 | ~3k C + 340 Python lines (135 KB) | `MIT` (Nuked-OPL3 `LGPL-2.1`); GitHub shows NOASSERTION because of the exception text | 2026-06-11, 2 commits | Clean RE of the retail EXE, checked against DEMO.REC |
| ammaarreshi/SkyRoads-Codex | Rust + Python | ~9k Rust + ~118 KB Python (692 KB) | **none** | 2026-03-08, 1 commit | RE of the retail EXE, unfinished; **ships the EXE and data** |
| anprogrammer/OpenRoads | TypeScript/JS (WebGL, Node) | ~9.6k TS lines (34 MB repo) | `MIT` | code 2014-08-02 (last push 2022-07) | Early reimplementation, behaviour-matched rather than proven exact |
| missingno7/skyroads_port (private) | Python (dos_re 3.0) | large; 1.4 MB recovery IR, 3.1 MB atlas, 0.9 MB fixtures | `MIT` (own work) | 2026-07-21 | Recovery verified by replaying against the interpreted original EXE |

## 1. skyroads2x (sourceforge.net/projects/skyroads2x)

- **What it actually is:** an abandoned GP2X port project (status "1-Planning",
  registered 2007-01-22). Its real value is the files it uploaded: what
  appears to be Bluemoon's complete 1993 development tree.
  - Source: `sky2.c` (main/menus, 263 lines), `game.c` (gameplay/physics,
    1729), `intro.c` (1017), `editor.c` (stage editor behind `#if STAGE_EDITOR`,
    385), `trek1.c` (renderer test driver), `makeroad/makeroad.c` (builds
    `trekdat.lzs`), and the assembly modules `trek.asm` (3D road renderer,
    2013), `adlib.asm`, `blaster.asm`, `miscasm.asm` and `egaimage.asm`.
    Also `public.h`, string headers (`germansi.h`, `xmasansi.h`,
    `xmasbans.h`, `sony_ger.h`), makefiles, `.obj` files and `sky2.map`.
  - Content: 30 road sources `roads/ahti_*.ro`, the design notes
    `skyproj.txt` (palette layout) and `skylep.txt`, graphics sources
    (`lbm/`, `pic/`, `skygrfx/`), music (`sng/`, `convsng/`) and samples.
  - **Editions:** English (`skyroads/`), French (`fr/`, `skyroads-french/`),
    German retail/CD/demo (`german/`), Sony English and German (`sony/`),
    Xmas English and German (`xmas/`, `skyroads-engxmas/`, `skyroads-germxmas/`),
    and a coin-op/registration variant (`coin/`, `COIN_VER` ifdefs). The EXE
    hashes all differ (e.g. FR `3bd5080f…`, DE `1edd1cfe…`, DE-Xmas `2a70e102…`,
    EN-Xmas `skyxmas.exe 9dd89691…`).
- **Completeness:** everything (physics, renderer, audio, menus, intro,
  editor, road compiler), but only as DOS-era source. There is no portable
  layer.
- **Accuracy:** this is the ground truth for intent, constants, names
  (`GROUND`, `BEG_X`, `ROAD_END_TIME`…) and the `.ro` road format. Before
  treating it as the shipped binary, check it against the retail EXEs, since
  the tree may be a little earlier or later than any given release.
- **Edition / editor value:** the highest of any reference. It has every
  localized and Xmas data set, the string tables per language, the `#if`
  variants, the original editor, and `.ro` source roads.
- **Licensing risk: HIGH, unclear.** The GPLv2 tag is metadata the uploader
  set on SourceForge. No license file or Bluemoon grant was found in the
  tree. The game is freeware, but its source was never clearly released.
  Treat it as unlicensed Bluemoon copyright: cross-reference only, never
  redistribute, and record any derivation (as `external/skyroads-vanilla`
  already does with its `original/` provenance boundary).

## 2. pedrocatalao/skyroads-sdl

- **Basis:** a C port of the skyroads2x source, not a reverse-engineering
  effort. Its comments cite `trek.asm:NNN`, `game.c`, `adlib.asm`,
  `makeroad.c` and `trek1.c` line by line. The `docs/trek_blueprint.md`
  author worked from a local copy of `trek.asm`, `makeroad.c` and `trek1.c`.
- **Completeness:** the most complete native port.
  - Physics: `game_play.c` (40 KB) keeps the 16-bit DOS integer types and
    fixed-point layout, plus a headless `game_sim.c` and `main_test.c`.
  - Rendering: `render.c` ports `trek.asm`, VGA only; the EGA code is removed.
  - Audio: `audio.c` ports `adlib.asm` onto Nuked-OPL3, plus an optional
    TinySoundFont wavetable mode (GPL SoundFont, fetched rather than vendored)
    and SB SFX.
  - Menus: `menus.c`.
  - Editor: `editor.c` ports Bluemoon's `editor.c`. It saves single-road
    `.ro` files and test-flies roads with the real physics.
  - Xmas Special: switch with `X` at runtime, data in `data/xmas`.
  - Extras: CRT filter, cross-platform CI, and a "DXM core" module ABI.
- **Documented deviations:** keyboard and demo input only; Esc aborts with no
  confirmation; editor saves with F2 instead of F10; SFX/text hooks are stubs
  inside `game_play.c`; EGA dropped.
- **Accuracy value:** `docs/trek_blueprint.md` (561 lines) is an excellent
  byte-level description of the renderer: phase blocks, `expand`, span
  records, the 72-colour palette layout, and `Road_Dat` cell encoding
  `0x0ABC`. `editor.c`'s list of deviations is a ready-made checklist for
  our editor.
- **Licensing risk: HIGH.** Its own LICENSE says the ported game, renderer,
  audio and menu code is derived from Bluemoon source and grants **no
  license**. Only the build scripts, the SDL platform layer and the docs are
  MIT. Do not copy any `src/` game code. The blueprint doc is MIT but
  quotes the original source; paraphrase it rather than copying it.

## 3. ammaarreshi/skyroads-port

- **Basis:** a clean reverse-engineering of the retail `SKYROADS.EXE`. No
  original code and no game data are included; files are read at runtime.
- **Completeness:**
  - Physics: `play.c`, documented as replaying `DEMO.REC` through all
    1775 ticks with a ctest regression.
  - Rendering: `render.c` uses the pre-baked perspective data.
  - Audio: OPL via Nuked-OPL3.
  - Menus: `game.c` covers intro → main menu → road-select menu, and
    `hud.c`/`text.c` the HUD and text.
  - No in-game editor (`tools/make_track.py` writes roads into `ROADS.LZS`);
    no Xmas/edition support; builds for desktop, web and iOS.
- **Accuracy value: high, with sources cited.**
  - `docs/FORMATS.md` covers LZS, CMAP/PICT, ROADS, TREKDAT, the DAT files,
    SPEED.DAT, DEMO.REC, sound and timing.
  - `re/notes/gameloop.md` §12 has a constants table with EXE addresses:
    36 Hz tick, speed and acceleration limits, jump velocity 0x480, gravity
    −14.4g per tick, fuel/O2 30000, death 108 ticks, return codes 0–7.
    Its **ERRATA** section lists 7 fixes checked against DOSBox telemetry,
    e.g. sticky removes the lateral bonus, zero-surface block tops are
    landable, and the profile row index is unsigned.
  - `re/MAP.md` is a function map.
  - The tile-word bit layout is documented in `make_track.py`.
- **Licensing risk: LOW.** MIT for its own code, with attribution required.
  `src/thirdparty/opl3.c` is LGPL-2.1: link it, don't merge it. This is the
  only public, permissively licensed, binary-derived reference.

## 4. ammaarreshi/SkyRoads-Codex

- **Basis:** AI-driven reverse-engineering of the retail EXE (with
  `prompt.md` logging the prompts). The README describes it as playable but
  not 1:1, with renderer, clipping, tunnel and audio edge cases still open.
- **Completeness:** crates for data, core (gameplay/demo), a reference
  renderer, reference audio, an SDL host, and a CLI.
- **Value:**
  - `tools/skyroads_dos_oracle.py` (927 lines) is a DOSBox-X debugger
    harness that captures runtime checkpoints.
  - `skyroads_dosbox_trace.py` traces startup file I/O.
  - `docs/reverse-engineering.md` covers the EXE-embedded HUD assets, the
    8-slot TREKDAT ring and asset load order.
  - It links ModdingWiki and TASVideos (1535M) notes.
- **Licensing risk: HIGH.** There is no license, so all rights are reserved.
  It also **redistributes `SKYROADS.EXE` and every data file** at the repo
  root; that EXE (30,472 bytes, sha256 `c3a55223…`) is a different file from
  the one dos_re identified (`ce1b1ec1…`). Read the ideas only. Copy
  nothing, and don't take game files from it.

## 5. anprogrammer/OpenRoads

- **Basis:** a 2014 TypeScript/WebGL implementation that reads the original
  data files. It also runs under Node (with Oculus Rift support). `ExeRunner`
  is only a Windows launcher for `node.exe`.
- **Completeness:**
  - Physics: two implementations, `Game/StateManager.ts` and
    `RefPhysics/RefStateManager.ts` (662 lines; it contains "JumpOMaster",
    the landing autopilot). There is also a `PhysicsTestMain.ts` harness.
  - Rendering: a 3D mesh renderer (`Levels/MeshBuilder.ts`) plus "Classic"
    2D/3D drawers. It is not the original span renderer.
  - Audio: an OPL emulator in TypeScript plus a music player.
  - Menus: Intro, MainMenu, GoMenu, Controls.
  - `ExeData/ExeReader.ts` reads EXE tables; Xmas supported (`Data.XMas/`);
    no editor.
- **Accuracy notes:** the first commit message itself says "it still has
  some bugs and missing functionality". There are no `.md` format docs; the
  format knowledge lives in the loaders (`Levels/Loader.ts`,
  `Images/Loader.ts`, `Data/CompressedByteStream.ts`). Physics was matched
  by behaviour, not proven against DEMO.REC. It predates every 2026 effort,
  so it is useful as an independent second opinion on formats.
- **Licensing risk: LOW** (MIT, © 2014 anprogrammer); too different in
  architecture (TypeScript, WebGL) to be worth porting.

## 6. missingno7/skyroads_port (private; Python, dos_re 3.0)

The approach differs from all of the above: the original EXE runs under an
interpreter and acts as the oracle, and the recovered code (generated plus
hand-written Python) is checked against `ReplayArtifact` intervals with full
memory and continuation-state comparison. Evidence the others don't have:

- **EXE identity:** sha256 `ce1b1ec1688eb853b6fbb11614793d8c4bef563b0d31e5cbd76cd1801832ec0f`
  (`skyroads/identities.py`). This is a canonical key for an edition table.
- **LZS codec details checked against the original EXE**
  (`docs/history/skyroads/blockers.md`, `symbol_ledger.md`): match length is
  `bits+2`, and the short-distance base is `1<<WIDTH_DIST_LONG`, patched per
  record. INTRO.LZS uses 9 and TREKDAT/MUZAX use 10, which is why decoders
  tested only on TREKDAT are wrong. The 4th header byte is still unknown.
  Fixtures are in `tests/fixtures/lzs/`.
- **Routine-level descriptions verified against the original EXE**
  (`symbol_ledger.md`, `rendering_architecture.md`):
  - palette fade `4331`: per byte, `B+(A-B)*pct/100` with truncating idiv;
  - DAC upload `6168`, with screen blanking every 64 entries during retrace;
  - masked 29-column blit `3A22`, with a 320 stride and mask value 2;
  - column-major stencil `325B`;
  - RLE sprite rasterizers `3153`/`3190`;
  - math helpers `5D4C`/`5D8C`/`5E5A`.
- **Observed game flow** (`demo_manifest.md`):
  - death plays SFX 0, explodes, and **respawns the same road**;
  - finish flies off the top with no SFX and returns to the road grid;
  - Esc goes back to the grid;
  - in the road grid, up/down move through a flat 15-entry list per column
    and left/right switch columns;
  - the Help tile legend and the per-road grav-o-meter value are documented;
  - boost plays SFX 4.
  Its blind spots: wall-crash and fall deaths, and the Controls screen.
- **Trace fixtures:** ~25 JSON traces in `tests/fixtures/`, including
  `physics`, `vphysics`, `dynamics`, `controls`, `music_ticks`,
  `opl_reset`, `render_frame`, `progression` and `respawn`. Two replay
  artifacts are in `recovery/replays/`. The human-played demo corpus itself
  (`artifacts/demos/`, 1 MB snapshots) is **not committed**.
- **Doctrine:** `docs/history/enhancements.md` covers the widescreen culling
  trap, offering pixel aspect 1.2 vs 1.0 as an option, and labelling code
  `PRESENTATION_ONLY`. Its `sound_engine.md` documents the OPL opcode set
  and the tick engine at `1010:5A55`.
- **Licensing risk: NONE** (same author, MIT). The fixtures are measurements
  of the original's behaviour, not Bluemoon code. Hand-written Python can be
  ported freely.

## Cross-check of shared constants

| Fact | skyroads-port (RE) | skyroads-sdl (source) | skyroads_port (oracle) |
|---|---|---|---|
| Game tick | 36 Hz (36.0036) | 180 Hz music ISR, PIT 0x19E4 (÷5 = 36.0036) | boundary clock tied to `DS:[1600]` |
| Columns / slab width | 7 / 0x1700 (46 px) | `COLS=7`, `PLATEW=46` | — |
| Ship sprite | 29×24 column-major | `CARW/CARH=29/24` | 29-col blit / 29×24 stencil |
| Road tile word | geometry bits 8–11, top surface bits 4–7, ground surface bits 0–3 | `0x0ABC` = type / roof col / plate col | descriptor table `54B0` |

The three agree where they overlap; re-check here before adopting a constant.

## Recommendations for the native C++ port

1. **Code reuse:** take nothing verbatim from skyroads-sdl, SkyRoads-Codex or
   skyroads2x. From skyroads-port, the only code worth taking (with MIT
   attribution) is small and self-contained: its LZS decoder and format
   readers, after checking them against the dos_re LZS fixtures. Use
   Nuked-OPL3 straight from upstream (LGPL-2.1, as a separate unit).
2. **Primary oracles:** the original EXE under dos_re (skyroads_port replays
   and traces), and DEMO.REC played to completion (the skyroads-port test).
   Make both CI gates.
3. **Behaviour cross-reference:** skyroads2x source for intent and names,
   skyroads-port `gameloop.md` and its ERRATA for the binary's actual
   behaviour, and `trek_blueprint.md` for the renderer data layout.
   Write down every disagreement.
4. **Edition system:** build an edition table keyed by EXE/data sha256
   (EN `ce1b1ec1…`, the other EN build seen `c3a55223…`, FR, DE, DE-CD,
   DE-demo, Sony EN/DE, Xmas EN/DE) using the skyroads2x data sets. Model
   language string tables on its `*ansi.h` headers (paraphrased).
   skyroads-sdl's runtime Xmas switch and OpenRoads' `Data.XMas` show it can
   be done with data selection alone.
5. **Track editor:** reimplement it ourselves, using Bluemoon's `editor.c`
   (via skyroads2x) to understand behaviour and keys, the `.ro` format from
   `roads/ahti_*.ro`, and skyroads-port `make_track.py` for writing into
   `ROADS.LZS`. Copy skyroads-sdl's practical changes (Esc back, an F10
   conflict, test-flying the road from a snapshot, separate `.ro` saves), but
   not its code.
6. **Provenance:** keep the boundary `external/skyroads-vanilla` already
   uses, so anything derived from skyroads2x stays isolated and recorded.
   Don't commit anything from `external/refs/`.
