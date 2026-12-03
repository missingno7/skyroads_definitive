# Audit: `external/skyroads-vanilla` (historical source + Win64/SDL2 port)

> **Archived (2026-12-01).** An audit of another code base: the `skyroads-vanilla` repository (the
> historical Bluemoon source built natively) and the raw historical tree, both read from git-ignored
> copies under `external/`. Nothing below describes SkyRoads Definitive's code. Kept as the reference
> for the original's compile switches, timing and file formats.

Audited 2026-12-01. Repo HEAD `ce03c90` ("Enforce exact product link graph", single squashed
commit, origin `missingno7/skyroads-vanilla`). Compared with the raw historical tree
`external/skyroads2x/skyroads` (untracked working tree, no git history) and its sibling release
dirs `skyroads-engxmas`, `-french`, `-german`, `-germxmas`.

All paths below are relative to `external/skyroads-vanilla/` unless prefixed `2x:` (=
`external/skyroads2x/skyroads/`). Line numbers refer to the immutable `original/` files.

---

## 0. Key conclusions

1. `original/` + `data/` = 203 of 204 manifest files byte-identical to the skyroads2x tree.
   **The single difference is `original/roads/ahti_1.ro`**: 6 bytes differ (gravity 10 vs 8, four
   palette bytes, one road cell). The skyroads2x copy is the one that matches the shipped
   `ROADS.LZS` road 8; vanilla's copy does not match any packed road set. See section 1.3.
2. `public.h` as shipped selects the **Christmas demo** (`DEMO_VERSION=1, XMAS_VERSION=1`).
   Vanilla builds **full English** (all variant switches 0, `SHOW_CD_LOGO=1`) via `-D` flags plus
   `src/compat/sky_game_compat.h`. The native branch never includes `public.h`.
3. Timer: PIT ch0 divisor `0x19E4` = 6628, which gives 1193182/6628 = **180.021 Hz** IRQ0. The AdLib sequencer
   ticks at 180 Hz. `Time` increments 2 times per 10 IRQs (**36.004 Hz**). The BIOS INT 8 handler
   is chained 1 time per 10 IRQs (18.002 Hz). Gameplay runs **one fixed physics step per 36 Hz tick**,
   renders at most one frame per tick, and catches up when rendering is slow.
4. The native port compiles the original C (patched copies). It translates `trek.asm` and `adlib.asm`/`blaster.asm`
   by hand into C++, extracting their tables from the asm. The `trek.asm` translation has an
   optional DOSBox-X framebuffer oracle (10 frames, not in ctest). The audio translation has **no oracle**.
   No gameplay or demo-playback golden traces exist.
5. Native `makeroad.c` regenerates `TREKDAT.LZS` with **byte-identical expanded content** (I
   verified this, section 5.4). The packed bytes differ because a different LZSS encoder replaces `pack.lib`.
6. The repo has no licence or redistribution grant for the SkyRoads source or data. The vanilla
   repo explicitly makes no claim about rights.

---

## 1. Inventory of `original/`

### 1.1 Main program (linked by `sky2.mak`, in link order `sky2.mak:43-56`)

| File | Lines | Role |
|---|---:|---|
| `sky2.c` | 263 | `main()`, top-level flow (intro → menu → go-menu → game loop), `setvideomode` (INT10 mode 13h/0Dh, BIOS font pointers), `quit`, `check_error` (localized), `load_trekdat` (8 phases into `PicDatSegments`), `rnd()` (PIT counter hash), road-music pick. |
| `game.c` | 1729 | All gameplay: physics, collision, slabs, fuel/oxygen, jump auto-adjust, dashboard gauges, controls (kbd/joy/mouse/demo), SFX triggering, `game()` entry. Also compiled by coin variant via `#include "..\game.c"`. |
| `trek.asm` | 2013 | Road+car+shadow renderer (`initvid`, `video`), VGA and EGA paths, element painters, TREKDAT expansion. |
| `miscasm.asm` | 254 | Timer ISR (PIT + AdLib tick + `Time` + PC-speaker SFX stepping), keyboard ISR (`Scancode[]`), `beep`, `putv_char`. Also declares the storage for `Time` and `Road_Dat` (with a 3*7-word zero guard before `Road_Dat`, `miscasm.asm:21-23`). |
| `editor.c` | 385 | In-game stage editor; body only under `#if STAGE_EDITOR` (`editor.c:9`). |
| `egaimage.asm` | 280 | EGA planar image helpers (`ega_init`, `disp_image`, `mix_image`, `pute_pixel`...). |
| `intro.c` | 1017 | Memory alloc, palette/picture loading and mixing, fades, `delay`, text, intro/anim, main/controls/help menus, go-menu (world/road select), order screens, `load_road`, `load_background`, cfg load/save + CRC, `play_song`. |
| `adlib.asm` | 418 | AdLib OPL2 song interpreter (`init`, `stop`, `play`, `adltick`). |
| `blaster.asm` | 153 | Sound Blaster probe (210h..260h), DMA ch1 8-bit single-cycle playback (`sbdma`), `sbstop`. |
| `public.h` | 98 | Shared header: product switches (lines 1-8), constants, `cfg_t`, `demo_controls_t`, externs. |
| `sky2.mak` | 64 | QuickC `qcl` makefile: `/AS /G2 /Od /Gs`, libs `slib286.lib pack.lib` (absent), `RUNFLAGS=ahti_9.ro`. |

### 1.2 Conditional headers, tools, references

| File | Role |
|---|---|
| `xmasbans.h` (323) | TheDraw 80x25 text-mode screen `IMAGEDATA[]` (10/09/94). Included when `!XMAS_VERSION && DEMO_VERSION` (`sky2.c:51-53`). **Dead in this snapshot**: `IMAGEDATA` is only used by `quit()` under `GERMAN_VERSION && DEMO_VERSION` (`sky2.c:65-80`). |
| `germansi.h` (162) | German demo exit banner (`IMAGEDATA`), `GERMAN && DEMO && !SONY` (`sky2.c:55-57`). Shown at quit, waits for a key. |
| `sony_ger.h` (339) | Sony German demo exit banner (02/10/95), `GERMAN && DEMO && SONY` (`sky2.c:58-59`). |
| `makeroad.c` (538) | Offline generator of `TREKDAT.LZS` (perspective shape tables). From `2x:makeroad/`. Its makefile is `tools/road-generator/makeroad.mak`. |
| `tools/road-converter/convroad.c` (57) + `.mak` | Packs raw `.ro` stages listed in a list file into `ROADS.LZS` (from `2x:roads/convroad.c`). |
| `trek1.c` (290) + `reference/renderer-harness/trek1.mak` | Interactive renderer test harness. Contains a test car (`Cardat`) and a test `Road_Dat`. |
| `roads/*.ro` (67 files) | Raw editor stages by ahti (35), jaan (20), paul (7). List files: `roadlist`, `demolist`, `xmaslist`, `xmas_rel`, `frlist`, `germdemo`. |
| `development/` (89 files) | Archival only (not built). The entries are listed below. |

`development/`:

- `coin/`: the coin-op variant. Its `game.c` is a 6-line wrapper including `..\game.c`. It also has its own `sky2.c`,
  `intro.c`, `public.h`, `miscasm.asm` (variable game speed + BIOS-serial check), `setup.c` (operator setup menu), `reg/reg.c`
  (patches serial check into `sky_coin.exe`), `read_me.txt`, and `sky2.mak` (no editor.obj, adds setup.obj).
- `xmas/`: text files only (`bm_scr.txt`, `cd_scr.txt`, `foreign.txt`, co/de.bat, dp_prefs).
  The `.lzs`, `.exe`, `file_id.diz` and `order.frm` files are excluded.
- `german/` (co/de.bat, `demo/bestell.txt`), and `sony/{eng/us_can.txt, ger/bestell.txt}`: order
  texts and copy scripts only.
- `convsng/`: `convert.c` (song → `.adl`), `songfile.c` (packs songs to `muzax.lzs`), `test_fm.c`, and
  `adlib.asm` (a TEST-build variant: `_TEST`, `xstop`, `Loop_Ptr`).
- `lbm/`: LBM → picture/LZS converters (`bkgr`, `cars`, `dash`, `gomenu`, `helpmenu`, `intro`,
  `link`, `order`, `pack_pic`, `setmenu`). `ani/`: animation and display-gauge builders (`make_ani`,
  `mak_disp`, `pcx256`, `reduce*`, `show_pcx`, an `egaimage.asm` variant with 258 diff lines).
- `samples/makesmp.c`: builds `SFX.SND` from `pauk, jump, pups, fuelout, supplies`.
- `trek.new`: an unreferenced alternate renderer (`LINE0 12`, `MINZ ...-56`, different wall
  fragment logic; 344 diff lines vs `trek.asm`).
- `xmasansi.h`, `sony_ger.td`, `thedraw.pck`, `skyroads.doc/.txt`, `skytexts.txt`, `skyproj.txt`,
  `skylep.txt`, `skyroad.lep`, `us_can.txt`, `arc.bat` (ARJ backup), `s.bat` (`qc -h sky2`).

**Excluded from vanilla** (472 files in `2x:`): all `.obj/.exe/.map/.cfg/.bk/.bak`, every variant
data `.lzs/.snd/.dat/.rec` (`fr/`, `german/`, `german/demo`, `german/cdrom`, `sony/*`, `xmas/*`, `coin/*`,
`order_pl.lzs`, `order_qu.lzs`, `dysin.lzs`), and **all art and music source assets**: `pic/**/*.lbm`
(137), `pic/dylogo/*.pcx` (31), `skygrfx/*.tif` (14), `sng/` (`.sx/.okt/.sng`, `rol.bnk`), `samples/`
raw PCM, `sky2shot/`. Also excluded: the 2x root text file `skyroads` (a letter about the German
translation), `ani/logo.lst`, and `coin/reg/reg.prj`. A Definitive port wanting variant data or
asset sources must take them from skyroads2x, not from vanilla.

### 1.3 Byte-identity vs skyroads2x (sha256)

Method: `tr -d '\r' < provenance/SHA256SUMS | sha256sum -c` (all 204 OK). Then I hashed each
`ORIGINS.tsv` pair (repo path vs supplied path in `2x:`).

- **203 SAME, 1 DIFF, 0 missing.**
- DIFF: `original/roads/ahti_1.ro` (vanilla `fe01287c…c614`, 2x `abcea98f…6036`). Both files are 1706 bytes. `cmp`:

  | offset | vanilla | 2x | meaning |
  |---|---|---|---|
  | 0 | 10 | 8 | gravity (u16 LE) |
  | 20, 65, 110, 155 | 49, 40, 35, 29 | 48, 39, 34, 28 | palette bytes (stage colours 4/19/34/49 component) |
  | 758 | 4 | 0 | road word 268 (row 38, col 2) low byte: slab colour 4 vs empty |

  I decoded `data/ROADS.LZS` with `src/native/lzs.c`. **Road #8 matches the 2x `ahti_1.ro` exactly**
  (header + normalized words, 106 rows, gravity 8). Vanilla's copy matches no archive. Vanilla's copy looks like a
  later editor save (gravity + palette tweak + one slab). The vanilla README's claim that "every file there is a
  byte-for-byte copy from the supplied source tree" is therefore false for this file relative to
  the 2x tree we hold. Its manifest locks the divergent bytes. **Recommendation: Definitive should
  take `ahti_1.ro` from skyroads2x or record both.**
- Note: `.gitattributes` marks `original/**` and `data/**` `-text`. But `provenance/SHA256SUMS` was
  checked out with CRLF, so plain `sha256sum -c` fails on Windows (the filenames get a `\r`). The PowerShell verifier copes.

### 1.4 Shipped road sets (decoded `roads.lzs` vs raw `.ro`)

`data/ROADS.LZS` (= `2x:roads.lzs` = `2x:german/roads.lzs`) has 31 entries in exact `roadlist` order. Entry 0
is the attract-demo road (`jaan_2`, 160 rows, which matches `DEMO.REC`'s 6398 = ~160×40 samples). Entries 1..30
are the levels (entry 22 = `jaan_2` again). Other sets I decoded:

| Data set | List | Notes |
|---|---|---|
| `2x:fr/roads.lzs` | `frlist` | `jaan_10/11/12` replace `ahti_11`, `ahti_6`, `jaan_4` (slots 5, 9, 12) |
| `2x:german/demo/roads.lzs` | `germdemo` | 16 entries; entries 4-15 truncated to 32 rows (" 32" suffix) |
| `2x:sony/{eng,ger}/roads.lzs` | `demolist` | 4 entries: demo, `ahti_5`, `jaan_5`, `jaan_2` |
| `skyroads-engxmas/roads.lzs` | `xmas_rel` | 31 Xmas roads (`jaan_10..20`, `ahti_17..34`, `ahti_31a`) |
| (Xmas demo) | `xmaslist` | 7 entries `jaan_10..15` (no data in tree) |

---

## 2. Compile-time configuration switches

### 2.1 `public.h:1-8` as shipped

```
STAGE_EDITOR 0   DEMO_VERSION 1   GERMAN_VERSION 0   FRENCH_VERSION 0
CDROM_VERSION 0  XMAS_VERSION 1   SONY_VERSION 0     SHOW_CD_LOGO 1
```
= **English Christmas demo**. Other constants: `MAX_SONGS 10` (unused anywhere), `MAX_ROADS 100`,
`MAX_STAGE_LEN 500`, `STAGE_COLORS 72`, `WORLDS 10`, `SMP_LEN 32100`, `ROAD_FILE_ID 'ROAD'`
(only for an obsolete `roadfile_hdr_t`, used just in commented-out editor code).

### 2.2 Switch effects (all uses in `sky2.c`, `intro.c`, `game.c`)

| Switch | Effect (file:line) |
|---|---|
| `STAGE_EDITOR` | `editor.c:9` enables the editor body. `sky2.c:163-165` stores `argv[1]` in `fname`. `sky2.c:224-226` calls `stage_editor(argv[1])` before each non-demo game when VGA and argc>1. `intro.c:909-917` makes `load_road` ignore `nr` and read the raw `.ro` named `fname` (also used for the attract demo). |
| `DEMO_VERSION` | `sky2.c:233-245`: `show_level_only = Cur>=3`. Such roads run 4 s (`SHOW_LEVEL_TIME`) with no input and then force an EXPLOSION (`game.c:1355-1371`). After that the order screen appears (`order_ge.lzs` German, else `order_xm.lzs`). It never shows "The End". `intro.c:614-616`: 3 help pages (non-German). `intro.c:676-681`: ESC in main menu shows `order_qu.lzs` (or `order.lzs` for Sony). `intro.c:792-819`: go-menu gating, below. |
| `XMAS_VERSION` | Only matters with DEMO. Go-menu blocks `Cur>=6` with `order_xm.lzs` (`intro.c:794-796`) instead of `Cur>=3` with `order_pl.lzs` (`intro.c:798-800`). Excludes `xmasbans.h`. Xmas demo = roads 1-3 playable, 4-6 "show level only", 7+ order screen. |
| `GERMAN_VERSION` | Localized strings (`sky2.c:93-107,170-176`, `game.c:1689-1709` "ENDE"/"Straße beendet"). The German demo banner on quit (`sky2.c:65-80`). Demo gating `Cur>=15` → `order_ge.lzs` (`intro.c:806-809`). Help: 2 pages. |
| `FRENCH_VERSION` | French strings (`sky2.c:95,103,172`, `game.c:1690-1704` "Fin"/"Route terminee"). French bitmap for the jump-adjust indicator (`game.c:380-406`). A single help page (`intro.c:613-618`). |
| `SONY_VERSION` | With DEMO: `order.lzs` replaces `order_pl/qu` (`intro.c:679-681,801-803`). German Sony uses `sony_ger.h` and `Cur>=3` gating (`intro.c:810-813`). |
| `CDROM_VERSION` | `intro.c:946-976`: cfg path = `%CDTMP%\skyroads.cfg`. If that is unset it probes a write of `sky.tmp` and on failure uses `c:\jec\skyroads\` (mkdirs). |
| `SHOW_CD_LOGO` | `intro.c:482`: title loop starts at `i=2-SHOW_CD_LOGO`. With 1 it shows title pictures 1..6; with 0 it shows 2..6. Title 0 is never shown. |
| `COIN_VER` (coin `public.h`) | `game.c:1-7` skips `public.h`/`Game_Time` alias. Many `#if COIN_VER` blocks (`game.c:272-276,356-371,597-623,776-780,874-897,943-967,1026-1032,1207-1219,1240-1323,1332-1337,1373-1388,1409-1412,1592-1612,1647-1653,1671-1683,1711-1713,1718-1720`): score, lives/time credit modes, coin/BREAK abort, 'N' key mouse "Tracking" toggle, extra lives, "Game Over" + score, `GAME_OVER` result, keyboard ISR owned by main. A separate `cfg_t` (`Game_Speed, First_Credit, Next_Credit, Token_Value, Play_Mode, First_Lives, Next_Lives, Free_Life_Points, Credit_Time`). |
| `RECORD_DEMO` (`game.c:9`, 0) | When 1, keyboard input is recorded into `demo_controls` per x position (`game.c:637-645`) and `demo.rec` is written at game end (`game.c:1722-1726`). |
| `TEST` / `_TEST` (adlib.asm) | Standalone player that hooks IRQ0 itself at divisor `0x0CF2` (360.04 Hz, chains every 20) (`adlib.asm:337-401`). The game copy's TEST branch references an undefined `Beg_Ptr` (stale). The release `play` (`adlib.asm:405-413`) does not touch the PIT. |

Makefiles: `sky2.mak` has no defines. All profile selection is via `public.h` edits plus the per-variant
`co.bat`/`de.bat` scripts, which copy/delete shared data around a language/variant directory. The coin `sky2.mak` takes
`trek/egaimage/adlib/blaster` from `..\`, drops `editor.obj` and adds `setup.obj`.

### 2.3 Editions in the tree, and how to reach them

| Edition | Switches | Roads | Data dir in 2x |
|---|---|---|---|
| Full English | all 0 | `roadlist` | root (= vanilla `data/`) |
| English shareware demo | DEMO | `demolist` | none in tree |
| Christmas full | XMAS (DEMO 0; code identical to full) | `xmas_rel` | `skyroads-engxmas`, `xmas/eng` |
| Christmas demo (**public.h as shipped**) | DEMO+XMAS | `xmaslist` | none in tree |
| German full / German CD | GERMAN (+CDROM) | `roadlist` | `german/`, `german/cdrom/skyroads.exe` |
| German demo | GERMAN+DEMO | `germdemo` | `german/demo` |
| French | FRENCH | `frlist` | `fr/`, `skyroads-french` |
| Sony English / German demo | SONY+DEMO (+GERMAN) | `demolist` | `sony/eng`, `sony/ger` |
| German Xmas | GERMAN+XMAS? | `xmas_rel` | `skyroads-germxmas`, `xmas/germ` |
| Coin-op | coin `public.h`: `DEMO 0, COIN_VER 1` | `roadlist` | `coin/` (+`coinhelp`, `life_dsh`, `time_dsh` lzs) |

### 2.4 What vanilla builds

`CMakeLists.txt:172-182` (game) and `:228-238` (editor) pass `-DSKYROADS_NATIVE=1 STAGE_EDITOR=0|1
DEMO_VERSION=0 XMAS_VERSION=0 GERMAN_VERSION=0 FRENCH_VERSION=0 CDROM_VERSION=0 SONY_VERSION=0
SHOW_CD_LOGO=1`. The patches replace `#include "public.h"` with `sky_game_compat.h` / `flow_compat.h`
(e.g. `game.c.patch:1-12`, `sky2.c.patch:1-9`). `sky_game_compat.h:28-63` defaults every switch to 0
and sets `MAX_SONGS 14` (cosmetic, unused). **Only the full-English profile is supported natively.**
Other branches still compile in the patched files, but native replacements are missing for the German/Sony
text-mode banners (native `quit()` replaces the whole body, `sky2.c.patch:80-90`), CDROM cfg paths,
and the EGA paths.

---

## 3. Timer and timing

### 3.1 PIT programming and ISR (`miscasm.asm`)

- `init_timer_interrupt` (`miscasm.asm:41-66`) hooks INT 08h and INT 24h (critical error → fail). Then:
  - `out 43h,36h; out 40h,0E4h; out 40h,19h` (`:53-58`): ch0 mode 3, **divisor 0x19E4 = 6628**.
    The same value is `TIMER_CONST` in `game.c:62` (the joystick timing reference).
  - `out 43h,0B6h; ch2 = 2` (`:59-64`): speaker channel parked.
  - **Rate: 1193182/6628 = 180.021 Hz.**
- `timint` (`miscasm.asm:72-105`), per IRQ:
  1. `call adltick` (music step, every IRQ = 180 Hz).
  2. If `TimCnt==0 || TimCnt==5`: `inc Time`, then advance `Sound_FX_Ptr` and reprogram speaker ch2 with
     `[ptr]+2` (PC-speaker SFX at 36 Hz steps; the 0-terminated arrays are in `game.c:250-256`).
  3. `dec TimCnt`. If it goes negative: `TimCnt=9` and far-jump to the old BIOS handler (which sends the EOI).
     Otherwise send EOI and `iret`.
  - Result: **`Time` = 180.021×2/10 = 36.004 Hz** ("volatile/non-volatile tick" in game.c comments).
    The BIOS tick runs at 18.002 Hz instead of 18.2065 Hz, so the DOS clock runs about 1.1 % slow while playing.
- `deinit_timer_interrupt` (`:109-131`) restores divisor 0 (65536) and turns the speaker off.
- Coin variant (`development/coin/miscasm.asm:83-122`): it also does `Lo_Time:Game_Time += Time_Step` (16.16) per IRQ.
  `Time_Step = game_speeds[cfg.Game_Speed]` (`coin/sky2.c:143-144,181`) ranges 6554..26214, with normal = 13107 =
  `TIME_STEP_DIV` (`game.c:60`). So `Game_Time` runs at 18..72 Hz while `Time` stays at 36 Hz. The serial-check failure
  patches `badpwd` to make the game 15× faster (`coin/miscasm.asm:91,186`; `read_me.txt`).

### 3.2 Game loop (`game.c:1221-1567`, `game_body`)

- `Game_Time` is `#define`d to `Time` (`game.c:6`). It is a 16-bit counter. Init: `computed_time=Game_Time=0` (`:1271`).
- Per loop iteration:
  - `if (Game_Time<computed_time) reset both` (wrap guard, `:1275-1276`).
  - `e_Game_Time=Game_Time` (`:1277`).
  - Pause and Esc handling. Pause restores `Game_Time=e_Game_Time` (`:1281-1292`).
  - Crash/finish exit test (`:1325-1340`).
  - `display(sticky); display_controls();` (`:1342-1343`).
  - **Busy-wait `while (Game_Time==e_Game_Time);`** (`:1344-1345`). Then `switch_pages()` (EGA page flip) and `wait_retrace()` in EGA.
  - Read controls once per frame (non-demo) (`:1355-1359`).
  - **Physics catch-up: `for(;computed_time<Game_Time;computed_time++){…}`** (`:1361-1565`). This is one fixed
    step per elapsed 36 Hz tick. Demo input is sampled inside each step (`:1362-1363`).
- So rendering is at most 36 fps, physics is exactly 36 Hz, and N steps run per frame when the machine is slow.
  `show_level_timer` counts steps.
- Other timing: `wait_for_time_tick` (`game.c:763-769`). `display_road_end` runs 72 ticks (`ROAD_END_TIME=2*36`) with `x+=vx` per tick
  (`:771-788`). `delay(ticks)` (`intro.c:270-274`). `fade_palette` uses `Time*100/time` and **resets
  `Time=0`** (`intro.c:252-268`). `FADE_TIME 36`, `FRAME_TIME 2` (intro anim 18 fps,
  `intro.c:437-443`), `LOGOSPEED 18`. CAR_PHASELEN 2 ticks, CRASH_PHASELEN 3, CRASH_TIME 108,
  FUELOUT_BLINK_PERIOD 9.
- Native: `sky_sdl2_clock.c:3,18-60` produces exactly 36.000 Hz from the performance counter. It accepts
  direct `Time=` writes as a new baseline. `sky_sdl2_wait_for_tick` (`sky_sdl2_host.c:600-606`) sleeps 1 ms
  and pumps events. Audio runs its own nominal 180 Hz clock (`audio_native.cpp:18,255`). In DOS the two
  were phase-locked (5 AdLib ticks per `Time` tick). Natively they are independent clocks.

---

## 4. Gameplay (`game.c`)

### 4.1 Units / integer widths (QuickC small model: int 16, long 32)

| Var | Type | Unit |
|---|---|---|
| `x` | `ulong` | along-road: 65536 = 1 road row ("slab"). Renderer Y = `x/8192` (row×8 + phase, `:741`) |
| `y` | `uint` | lateral, 1/128 pixel. `CENTER=256*128`. `LEFT_BORDER = 256-46*7/2 = 95` px |
| `z` | `uint` | vertical, 1/128 pixel. `GROUND=80*128`, `ROOF=GROUND+20*128`, `DOUBLE_ROOF=+40*128`. Negative wraps; `z>0x7fff → 0` (`:1539`) |
| `vx` | `slong` | 1/65536 row per tick. `MAX_SPEED=6*65536/36=10922` (≈6 rows/s) |
| `ay` | `sint` | "pixels per slab" steering. `NORM_AY=29` |
| `vz`, `sink_vy`, `z_acc` | `sint` | 1/128 px per tick (per tick²) |
| `fuel`, `oxy` | `uint` | 0..30000 (`MAX_FUEL/MAX_OXY`). Underflow detected via `>MAX` |
| `Road_Dat` | `uint[500][7]` | cell `0xTRC`: C = slab colour/type (bits 0-3), R = roof colour/type (bits 4-7), T = block (bits 8-11) |

Cell semantics (`game.c:47-57`): C: 0 = hole, 2 BRAKE (sticky), 8 SLIPPERY, 9 SUPPLIES, 10 SPEED, 12 FIRE,
other values are plain colours. T: 1 TUNNEL, 2 WALL, 3 ARCH, 4 DOUBLE_WALL, 5 DOUBLE_ARCH. On top of a block the
R nibble acts as the surface type (`:1395-1397`, `slab_bad :1144-1148`).

Derived constants: `SPEED_ACC=MAX_SPEED/144=75`, `WALL_SLOWDOWN=151`, `SLAB_SLOWDOWN=SLAB_SPEEDUP=303`,
`CRASH_SPEED=3640`, `STANDING_VX=1560`, `PUSH_Y=29*128/4=928`, `SINK_ACC=17`. Jump `vz=4*45*128/20=1152`.
`z_acc=-(45*128*gravity/400)` (= -115 at gravity 8, `:1254`). `FALLDOWN_VZ=-106`. `BOUNCE_FACTOR` 5/10.
`MIN_BOUNCE_VZ=260*gravity/8`. `EXPLOSION_Z_ACC=39`, `MAX_EXPLOSION_VZ=71`. Gravity range 4..20; 20 = no jump.

### 4.2 Function map

| Lines | Function | Notes |
|---|---|---|
| 417-447 / 449-455 | `gen_sound_fx`, `sound_fx_playing` | SB: `SFX.SND` word offset table; the first byte of each sample = SB time constant. Else PC speaker via `Sound_FX_Ptr`. SFX are 0 explosion, 1 bounce, 2 push, 3 fuelout, 4 supplies. Respects `cfg.silence`. "Playing" = `Time < start+8` |
| 457-464 | `get_slab(x,y)` | `Road_Dat[x>>16][(y/128-95)/46]`; 0 outside 7×46 px |
| 466-479 | `car_inside_tunnel` | uses `min/max_tunnel_z[38]` profiles (`:219-231`) |
| 481-558 | `get_joy`, `get_joy_but` | PIT-timed game-port read, timeout 6000 counts |
| 560-595 | mouse INT 33h | |
| 613-622 / 625-674 | `init_controls`, `get_controls` | kbd diagonals (Home/PgUp/End/PgDn). Mouse ±10/±85 px sens. Joystick thresholds at ½ and 3/2 of centre. **DEMO: `demo_controls[x/(65536/40)]`, i.e. indexed by position (40 samples per row), not time.** Each byte holds bitfields ver:2, hor:2, jump:1 (offset +1) |
| 676-709 | `jump_car`, `turn_car`, `surface_z` | car sprite selection, ground height under the car |
| 711-751 | `display` | car frame `= 14 + 3*(turn*3+jump) + anim`; explosion frames 0..13; calls `video()` only on change |
| 763-788 | `wait_for_time_tick`, `display_road_end` | |
| 790-1036 | dashboard | `xlat_to_tmpheap`, gauges (`SPEED.DAT`, `OXY_DISP.DAT`, `FUL_DISP.DAT`: offset table + RLE-ish segments), digits, distance bar (29 divisions), gravity readout `(g-3)*100` (`:1648`), jump-adjust indicator |
| 1038-1081 | `car_inside_building`, `car_inside_something` | collision vs slab top band, walls, arches, tunnels; left/right half-width probes |
| 1083-1109 | `change_coordinates` | sweeps in 5 sub-steps, then refines with steps x 4096/256/16/1 and y,z 125/25/5/1 |
| 1111-1137 | `process_slab` | fire → EXPLOSION, supplies → refill (SFX if <90 %), brake/speed ±303 |
| 1139-1176 | `slab_bad`, `simulate_jump` | forward-simulates a jump to the landing |
| 1178-1205 | `adjust_jump` | tries ay±10..60 %, then vx±10..60 %. Sets `vx_adjust`, `current_jump_adjusted` (the "ADJUST" HUD). Enabled by `adjust_jumps=1` (`sky2.c:183`) |
| 1221-1567 | `game_body` | main loop (section 3.2). Order per step: slab processing (`:1392-1403`) → finish test (`x >= road_len*65536-32768` and inside tunnel, `:1406-1414`) → bounce/land (`:1416-1426`) → controls to vx/ay/jump (`:1430-1445`) → auto-adjust at z≥GROUND+30px (`:1446-1450`) → gravity (`:1451-1465`) → move and collide/push/crash (`:1469-1510`) → landing and sink-off-edge (`:1511-1538`) → oxygen `-=30000/(oxy_time*36)` and fuel `-=(30000/fuel_distance)*vx>>16` (`:1544-1551`) → crash classification HOLE/FUEL_OUT/OXY_OUT (`:1553-1564`) |
| 1614-1729 | `game(the_end)` | keyboard ISR install, dashboard blit, initial `video`, fade in, `game_body`, "Road Completed"/"The End", fade out |

RNG: the only RNG is `sky2.c:142-154` `rnd()` = `((c0a+c0b)^c1a)+c1b` over PIT ch0/ch1 latch-less byte reads.
It is used only for road-music choice (`sky2.c:214-217`, 12 road songs = MUZAX 2..13). Gameplay is deterministic
given inputs (the demo is position-indexed). Natively PIT bytes come from SDL's perf counter (`sky2.c.patch:130-145`).

Integer-width subtleties retained natively via `qc_*` helpers (`game.c.patch` ~line 423ff): 16-bit
wrap of `y`/`z` probes, the unsigned 32-bit `target_x-vx` (`game.c:1500`), and 16-bit fuel/oxy underflow.

---

## 5. Road formats and tools

### 5.1 Raw `.ro` (editor) format: `editor.c:131-142`, `intro.c:909-917`

```
u16 gravity; u16 fuel_distance; u16 oxy_time;      // 6 bytes, LE
u8  palette[72][3];                                // VGA DAC 0..63, stage colours 0..71
u16 Road_Dat[rows][7];                             // rows = stage_len() (last non-zero row + 1)
```
Size = 222 + 14·rows. Editor bounds: gravity 4..20, fuel 1..1000, oxy 1..800. The game
derives the row count as `len/14` (`intro.c:933`).

### 5.2 `ROADS.LZS` (`convroad.c`, `intro.c:919-931`)

- Header: `struct {u16 offs,len;} hdr[31]` = 124 bytes (`convroad.c:6,11-14`). Road *n* is at `nr*4`.
  `len` = unpacked Road_Dat bytes.
- Each entry is the raw 222-byte header copied verbatim (`convroad.c:45-46`), then
  `pack_lzss(Road_Dat,len,5,8,10)`.
- `norm_road` (`convroad.c:16-22`): tunnels clear the roof nibble (`&0xf0f`), and block types ≥6 are stripped (`&0xff`).
- List file: one `name.ro [rows]` per line. The optional row count truncates (`convroad.c:42,47`; used by `germdemo`).
- Loader: `xseek(nr*4)`, then bit reader, `rd_word`×3, `rd_mem(palette,216)`, `extr_lzss(Road_Dat,len)`.
- `public.h`'s `roadfile_hdr_t`/`ROAD_FILE_ID` (100-offset table) is an obsolete format referenced only
  in the commented-out repack block `editor.c:144-173`.

### 5.3 LZS stream (shared by all `.lzs`, as implemented in `src/native/lzs.c:99-187`)

Three header bytes: `len_bits`, `short_pos_bits`, `long_pos_bits`. Then MSB-first tokens:
`11`+8 bits = literal; `0`+S+L = match (pos S bits); `10`+Lg+L = match (pos = 2^S + Lg bits).
distance = pos+2, length = len+2, overlapping copy. Roads use (5,8,10), TREKDAT (4,10,13).
Pictures and songs use their own widths (`pack_pic.c`, `songfile.c` take them from argv). `MUZAX.LZS`: a
6-byte `{offset,instruments,songlen}` header per song (`intro.c:996-1017`). 14 songs: 0 intro,
1 menus, 2..13 roads.

### 5.4 `makeroad.c`: TREKDAT generation

Constants (`makeroad.c:9-25`): `PHASES 8, ROWS 11, VIRTUAL_ROWS 13, COLS 4` (half road, mirrored),
`ELEMENTS 20, EDGEPOINT 8, YMIN 2, YMAX 126, W0 1, LEN0 1.25, ARCHCONST 0.07`.

Projection:
```
yy[n] = YMAX - (YMAX-YMIN) * (atan(LEN0+EDGEPOINT-(n-1)/PHASES) - atan(LEN0))
                           / (atan(LEN0+EDGEPOINT) - atan(LEN0))        n = 0..ROWS*PHASES-1   (:137-145)
GROUNDY = yy[(EDGEPOINT-1)*PHASES+1]  (= 69.906)
W = 46*(YMAX-YMIN)/(GROUNDY-YMIN) (=84.0)   H = 20*... (=36.5)   D = 7*... (=12.8)        (:15,21-23)
row r, phase p: y02 = yy[(r-1)*8+1+p] (YMIN for r=0), y12 = yy[r*8+1+p]                     (:162-175)
x at row edge: x = (xx1-xx0)*(y-YMIN)/(YMAX-YMIN) + xx0,  xx0=(COLS-Col-1.5)*W0, xx1=(COLS-Col-1.5)*W  (:186-197)
heights: y01 = y02 - dif0/W*H (wall top), y00 = y02 - 2*dif0/W*H (double wall), y03 = y02 + dif0/W*D (slab front) (:198-203)
```
Rows 11 and 12 are "virtual" split rows around GROUNDY (the car's row). Arches use `ellips`/`smallellips` (quarter
ellipses with a 7 % inset, `:113-135`). Tunnel roofs use angles `alpha[] = {5π/12, π/3, π/4, π/12}`
(`:105-110`). The x range is clipped to `xlim[y]` (left screen edge, rows 96-105) and 160 (screen centre)
(`:48-57,147-156`). The 20 element painters are listed at `:82-103` (slab roof/side/front, tunnel inside,
wall roof/side/front, arch fronts, tunnel roofs 1-6, tunnel fronts, double wall).

Serialization (`:219-277`): per phase, an index `u16[13*4*6]` (624 bytes, pointer per element with
`index=1`), then for each element: `color, u16 (y*320+160)`, then per scanline `(x2, x2-x1, 0)` and finally `0xFF`.
Compaction removes the filler byte. Output per phase is `u16 memlen, u16 disklen, LZSS(4,10,13)`. `trek.asm`
expands in place, reinserting the fillers (`trek.asm:1966-2001`, the memlen-disklen gap; `sky2.c:132-135`).

**Verification (mine):** I built the patched `makeroad.c` + `legacy_io.c` + `lzs.c` with MinGW gcc.
All 8 expanded phases (24716 … 26153 bytes) are **byte-identical** to `data/TREKDAT.LZS`. The packed file
differs (97,586 vs 98,148 bytes) because the native encoder is not `pack.lib`. The float math is
deterministic enough on x64 to reproduce the 1993 tables.

---

## 6. Editor (`editor.c`, STAGE_EDITOR profile)

- Invocation: `SKY2 file.ro` (makefile `RUNFLAGS=ahti_9.ro`). Then the normal intro/menu. On go-menu
  RET, the raw file loads (`load_road`), the selected world's background is shown, and `stage_editor(fname)` runs
  (`sky2.c:225`). **Enter** returns to play-test the stage (same `game()`). **Esc** quits the program.
- View: the real renderer is used. `video(Edit_X*46+46/2-13+109, Edit_Y*8, 100, Cars, 1, 100, …)`
  (`editor.c:298`) places the car glyph as the cursor over 11 visible rows. The dashboard area becomes a legend (`:221-262`):
  Length, Position, Grav/Fuel/Oxy, R:G:B of the colour under the cursor.
- Keys (`:302-380`):
  - Arrows move the cursor (Up = `Edit_Y++`, i.e. forward along the road). Home/End.
  - Ins duplicates the row and blanks it; Del deletes the row.
  - `1`-`6` set block type T (slab/tunnel/wall/arch/2×wall/2×arch).
  - Lowercase `" aesdfghrqwjtkl;"` sets slab colour C 0..15 (`q` supplies, `w` speed+, `e` speed−/brake, `r` slippery,
    `t` burning). Shift+Space clears the roof. Uppercase sets roof R. Clearing T also clears R (`:378-379`).
  - `+/-` gravity, `[`/`]` fuel, `{`/`}` oxygen.
  - Ctrl/Alt+R/G/B adjust the palette entry. `*` resets to the BIOS default palette; `/` restores the stage palette.
  - F1 toggles building display. F10 saves. Ctrl-D runs a DOS shell (disabled natively).
- `ray_trace()` (`:70-91`) derives shaded colours: slab 1..15 → front 16..30 / right 31..45 / left 46..60,
  wall 61 → 62..65, tunnel 68 → 66,67,69..71, via fixed factors (C=60 %). This is the source of the 72-colour stage
  palette layout used by `trek.asm` `ColInfo`. Fixed special colours: 2, 8, 9, 10, 12 (`:62,278`).
- Save = raw `.ro` only, overwriting without backup. The `ROADS.LZS` repack is commented out (`:144-173`).
  The commented-out `convert_sky1_road` documents the SkyRoads-1 road format (6 cells/row, bit 4 = tunnel, colour map `sky1c`, `:113-129`).
- Quirk: Ins uses `memcpy` on overlapping regions (`:354-356`). The native patch keeps `memcpy`.
  Formally that is UB on modern CRTs (msvcrt's memcpy happens to be overlap-safe). Definitive should use `memmove` and record the change.

---

## 7. Vanilla's native layer: completeness, oracle, tests

### 7.1 Build model
CMake copies each immutable C file into `build/generated/original/`, applies `ports/windows/patches/*.patch` with
git (`cmake/ApplyOriginalPatch.cmake`), and compiles it with `-Werror`. `verify-provenance.ps1` (hashes plus a
no-unrecorded-files check), `verify-source-boundary.ps1` and `verify-build-graph.ps1` gate the build and tests.
Patch sizes (`docs/PATCH_LEDGER.md`): game.c +426/−19 over 46 hunks, intro.c +358/−23, sky2.c +107/−4, editor.c +54/−5,
makeroad.c +36, convroad.c +18/−2. Targets: `SkyRoads.exe`, `SkyRoadsEditor.exe` (same sources with STAGE_EDITOR=1),
`SkyRoadsRoadPacker.exe`, `SkyRoadsRoadDataGenerator.exe`. Toolchain: MinGW-w64 only (`CMakeLists.txt:12-17`). Bundled SDL 2.32.10.

### 7.2 Assembly disposition (`docs/ASSEMBLY_BOUNDARY.md`)

| asm | Native | Status |
|---|---|---|
| `trek.asm` | `ports/windows/asm/trek_native.cpp` (904 lines). `ColInfo`, `XLimits`, `ShdShapes` are extracted at build time by `tools/generate-trek-asm-tables.ps1` | VGA path only. `vgacopy`/`copydif` incremental copy replaced by a full 320×138 copy. EGA omitted. Reads before `Road_Dat` return a zero guard. Writes clipped to scanlines 0-137 (`docs/RENDERER_MAPPING.md`) |
| `adlib.asm` | `audio_native.cpp` (444 lines, shared). Tables from `generate-adlib-asm-tables.ps1`. Nuked OPL3 1.8 at 48 kHz s16 stereo | Source-mapped. **No register-trace oracle**. Fixed 180 Hz scheduler |
| `blaster.asm` | same file: `sbinit`/`sbdma`/`sbstop` contract, rate = 1e6/(256−tc) | `sbport` is always present, so the **PC-speaker SFX path is never used**. SB/OPL mix gain is arbitrary (documented) |
| `miscasm.asm` | timer → `sky_sdl2_clock.c`; keyboard → `sky_sdl2_input.c`; `putv_char` → `bios_font.c` (SeaBIOS 8x8 table) | `beep` not linked |
| `egaimage.asm` | none | EGA call sites compiled out |

Other native modules: `src/native/legacy_io.c` (499 lines: QuickC/pack.lib file API, `pack_lzss` encoder), `lzs.c`,
`native_bridge.cpp` (293), `sky_sdl2_host.c` (809 lines: 320×200 indexed framebuffer, 6-bit DAC → 8-bit by bit replication,
320×240 logical 4:3 presentation, default 1600×1200, Alt+Enter desktop fullscreen).

### 7.3 Renderer oracle (`tools/renderer-oracle/`)
It assembles the real `trek.asm` (SHA pinned) with MS `ml.exe /omf`, making 3 syntax-only edits. It links with Open Watcom and runs
under DOSBox-X with the `trek1.c` test road/car and the `miscasm` guard. `tests/renderer_oracle_compare.cpp` compares
**10 full frames** (cases `x∈{196,240,256,272}`, `y∈{0..47}`, `z 80..120`, shadow 0..20).
Limitations:
- It is optional, not registered as a ctest, and needs external tools. No recorded results are in the repo.
- It covers only the trek1.c test road and the first 6 rows of phases. It does not cover gameplay roads, tunnels at all heights, or explosion frames.

### 7.4 ctest suite (`CMakeLists.txt:426-689`)

| Test | Verifies |
|---|---|
| `bios_font_complete_table` | all 256 glyphs, transparent and opaque blit, out-of-range ignored |
| `original_road_packer` | Packs all 31 `roadlist` stages (with the first line rewritten to `jaan_2.ro 10` to exercise truncation), then unpacks and compares header + normalized words (`tests/road_packer_tests.c`). **It does not compare against `data/ROADS.LZS`** |
| `lzs_source_asset` | Decodes the first `CARS.LZS` picture |
| `renderer_source_mapping` | TREKDAT phase sizes and index words; car layout (720 B, column 29 unused); scanline-137 boundary; element dispatch; foreground rows after car; FNV hash of a phase-0 all-plate frame |
| `original_road_data_generator` | Runs native makeroad, then the renderer checks on its output (sizes and index words, not full byte compare) |
| `timer_36hz` | Exact 36 Hz accumulation, u16 wrap, `Time=` reset baseline |
| `input_mapping` | DOS scancode table order, SDL → slot, getch codes |
| `sdl2_native_host` | window/hints/data path, key queue/Scancode state |
| `native_audio_smoke` | `sbinit/sbdma/sbstop/stop` lifecycle with the dummy driver only |
| `original_flow_algorithms` | cfg CRC, mix rule, wipe offset |
| `original_flow_assets` | loads cars, dashboard, roads, worlds, displays, demo, SFX |
| `original_editor_raw_stage` | `stage_len`, raw `.ro` save layout round-trip |
| `immutable_source_provenance`, `generated_patch_source_boundary`, `approved_compile_graph` | hashes and build-graph policing |

**Gaps** (also admitted in `README.md:243-251`):
- no gameplay/physics golden traces;
- no DOS-captured demo-playback checkpoints;
- no AdLib register trace;
- no SB timing trace;
- no full-frame regression for real roads;
- no gameplay test of the editor UI.

---

## 8. Provenance and licensing

- `PROVENANCE.md`, `provenance/ORIGINS.tsv` (204 rows: repo path ↔ supplied path ↔ category) and
  `provenance/SHA256SUMS` (204). Categories:

  | Category | Count |
  |---|---:|
  | runtime-data | 27 |
  | main-runtime-source | 9 |
  | main-shared-header | 1 |
  | conditional-header | 3 |
  | main-dos-build | 1 |
  | auxiliary-renderer-harness | 2 |
  | auxiliary-road-generator | 2 |
  | auxiliary-road-packer(-build) | 2 |
  | editor-source-track | 1 |
  | raw-road-authoring-set | 67 |
  | archival-development-source | 89 |

  Paths were relocated (e.g. `makeroad/makeroad.c` → `original/makeroad.c`, `roads/convroad.c` →
  `original/tools/road-converter/`, `trek1.mak` → `original/reference/renderer-harness/`).
- `data/` (27 files) is byte-identical to the `2x:` root runtime set: full English, 14-song `MUZAX.LZS`,
  31-road `ROADS.LZS`.
- Licence: no licence file in the historical tree. The vanilla README (`:254-258`) and PROVENANCE make no
  redistribution claim. Only the `bluesky.txt`, `bm_scr.txt` and `foreign.txt` texts mention BlueMoon/distributor credits.
- Third party:
  - SDL2 2.32.10 (zlib, `third_party/SDL2/LICENSE.txt`);
  - Nuked OPL3 1.8 (LGPL-2.1+, `COPYING.LGPL-2.1`; static linking of LGPL code has obligations for redistribution);
  - VGA 8x8 font from SeaBIOS `vgafonts.c` (public domain per SeaBIOS, SHA recorded).
- Missing proprietary build inputs: QuickC `qcl`, headers `def.h str.h dos.h pack.h video.h keydefs.h`, and libs
  `slib286.lib pack.lib`. Their semantics are reimplemented in `src/` and `ports/windows/include/`.

---

## 9. Recommendations for SkyRoads Definitive

1. Treat skyroads2x as the provenance root and resolve the `ahti_1.ro` divergence (prefer the 2x copy, which matches the shipped data).
2. Reuse vanilla's `game.c` patch approach (explicit QuickC widths) and its renderer/audio translations. Add:
   - a deterministic demo-playback trace (the position-indexed `DEMO.REC` on road 0) captured in DOSBox-X;
   - an AdLib register-trace oracle;
   - a full-road frame oracle.
3. Keep physics locked at 36 Hz (ideally 36.004 Hz, or exactly 5 AdLib ticks per game tick) and decouple
   interpolated rendering only in a clearly separated "enhanced" mode.
4. Variant support (German, French, Xmas, demo, coin) needs data from 2x release dirs and native handling of
   text-mode banners, CDROM cfg paths, coin `Game_Time`/`Time_Step` and the setup menu. Vanilla only covers full English.
5. Art and music sources (`pic/*.lbm`, `sng/*`, `skygrfx/*.tif`, `samples/*`) exist only in skyroads2x.
   Import them if asset rebuilding is a goal.
