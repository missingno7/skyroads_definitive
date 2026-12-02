# SkyRoads edition audit

Read-only fingerprint and decode comparison of every SkyRoads distribution available locally.
The machine-readable companion is `reference/fingerprints/editions.json`, which holds the per-file size,
SHA-256 and CRC-32 for every distribution, EXE header facts, structural summaries, and the
`detection_rules` block. The scan scripts live outside the repo, in the session scratchpad
(`editions/srfmt.py`, `scan.py`, `rules.py`, `report.py`). Run `scan.py` first and then `rules.py`.
`srfmt.py` is a Python port of `skyroads_forged/native/lzs_decoder.hpp`, plus walkers for
ROADS, CMAP/PICT/ANIM and MUZAX.

## 1. Distributions and edition labels

| id | path (abbrev.) | edition | notes |
|---|---|---|---|
| FGD `forged_en` | dos_recosystem/skyroads_forged/assets | **en_cd1993** | EXE pinned in game.json; DIET-packed (see §4) |
| VAN `vanilla_data` | skyroads-vanilla/data | en_full (data only) | byte-identical to the dev-tree root data |
| DEV `dev_root` | skyroads2x/skyroads (top level) | en_full (data only) | working tree. The root has no EXE, and public.h selects DEMO+XMAS |
| FRi / FRd | skyroads-french, skyroads/fr | fr_full | identical sets |
| GEi / GEd | skyroads-german, skyroads/german | de_full | install's `cdrom/` and `demo/` are **empty dirs** |
| GDm | skyroads/german/demo | de_demo | complete German shareware demo |
| GCD | skyroads/german/cdrom | de_cdrom | contains only `SKYROADS.EXE` (CD build), which runs on the de_full data |
| EXi / EXd | skyroads-engxmas, skyroads/xmas/eng | en_xmas_full | registered Xmas, 30 roads |
| GXi / GXd | skyroads-germxmas, skyroads/xmas/germ | de_xmas_full | identical except SKYROADS.CFG (user progress) |
| XMw | skyroads/xmas (top) | en_xmas_shareware (partial) | demo EXE + order screens. ROADS is missing (co.bat copied it from `..`) |
| SNe / SNg | skyroads/sony/eng, sony/ger | en/de_sony_demo | 1-world bundle demos |
| CON | skyroads/coin | coin_op (overlay) | arcade build, VGA only, needs base EN data |
| vdev_* | skyroads-vanilla/original/development/{xmas,german/demo,sony/*,coin} | text only | every file is byte-identical to the dev-tree copy (no game data) |
| BETA | skyroads-cosmonaut2-beta (from archive.org `Skyroads_Beta_Cosmonaut2`) | cosmonaut2_beta | pre-release build, title screen "Cosmonaut 2". No SFX.SND or INTRO.SND (PC-speaker sound), DEMO.REC is 5477 B. Only its ROADS.LZS was compared (§3.8); it is not in the matrix below |

## 2. File identity matrix

For each file row, the same letter means byte-identical, and `-` means the file is absent.
Columns: FGD VAN DEV | FRi FRd | GEi GEd GDm | EXi EXd XMw | GXi GXd | SNe SNg | CON GCD.

| file | FGD | VAN | DEV | FRi | FRd | GEi | GEd | GDm | EXi | EXd | XMw | GXi | GXd | SNe | SNg | CON | GCD |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| ANIM.LZS | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| BESTELL.TXT | - | - | - | - | - | - | - | A | - | - | - | - | - | - | A | - | - |
| BM_SCR.TXT | - | - | - | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| CARS.LZS | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| CD_SCR.TXT | - | - | - | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| CO.BAT | - | - | - | - | - | A | A | B | - | - | C | - | - | - | - | D | - |
| COINHELP.LZS | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| DASHBRD.LZS | A | A | A | B | B | A | A | A | A | A | - | A | A | A | A | - | - |
| DE.BAT | - | - | - | - | - | A | A | B | - | - | C | - | - | - | - | D | - |
| DEMO.BK | - | - | A | - | - | - | - | - | - | - | - | - | - | - | - | - | - |
| DEMO.REC | A | A | A | A | A | A | A | A | B | B | - | B | B | A | A | - | - |
| DYSIN.LZS | - | - | A | - | - | - | - | - | - | - | - | - | - | - | - | - | - |
| FILE_ID.DIZ | - | - | - | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| FOREIGN.TXT | - | - | - | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| FUL_DISP.DAT | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| GOMENU.LZS | A | A | A | B | B | A | A | A | C | C | D | C | C | A | A | E | - |
| HELPMENU.LZS | A | B | B | C | C | D | D | D | E | E | B | D | D | E | D | - | - |
| INTRO.LZS | A | B | B | C | C | D | D | D | E | E | E | F | F | B | D | - | - |
| INTRO.SND | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| LIFE_DSH.LZS | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| LOGO.PCX | A | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - |
| MAINMENU.LZS | A | A | A | B | B | C | C | C | D | D | D | C | C | A | C | - | - |
| MUZAX.LZS | A | B | B | B | B | B | B | B | B | B | B | B | B | B | B | - | - |
| ORDER.FRM | - | - | - | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| ORDER.LZS | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - | - | - |
| ORDERBXM.LZS | - | - | - | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| ORDER_GE.LZS | - | - | - | - | - | A | A | A | - | - | - | - | - | - | A | - | - |
| ORDER_PL.LZS | - | - | A | - | - | - | - | - | - | - | - | - | - | - | - | - | - |
| ORDER_QU.LZS | - | - | A | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| ORDER_XM.LZS | - | - | - | - | - | - | - | - | - | - | A | - | - | - | - | - | - |
| OXY_DISP.DAT | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| READ_ME.TXT | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| REG.EXE | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| ROADS.LZS | A | B | B | C | C | B | B | D | E | E | - | E | E | F | F | - | - |
| SETMENU.LZS | A | A | A | B | B | C | C | C | A | A | - | C | C | A | C | - | - |
| SETUP.MNU | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| SFX.SND | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| SKYROADS.CFG | A | - | B | - | - | - | - | - | C | C | D | E | E | - | - | - | - |
| SKYROADS.DOC | A | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - |
| SKYROADS.EXE | A | - | - | B | B | C | C | D | - | - | - | E | E | F | G | - | H |
| SKYROADS.HI | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| SKYROADS.SET | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| SKYXMAS.EXE | - | - | - | - | - | - | - | - | A | A | B | - | - | - | - | - | - |
| SKY_COIN.EXE | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| SPEED.DAT | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| TIME_DSH.LZS | - | - | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - |
| TREKDAT.LZS | A | A | A | A | A | A | A | A | A | A | - | A | A | A | A | - | - |
| US_CAN.TXT | - | - | - | - | - | - | - | - | - | - | - | - | - | A | - | - | - |
| WORLD0.LZS | A | A | A | B | B | A | A | A | B | B | B | B | B | A | A | - | - |
| WORLD1.LZS | A | A | A | B | B | A | A | A | B | B | B | B | B | - | - | - | - |
| WORLD2.LZS | A | A | A | B | B | A | A | A | C | C | - | C | C | - | - | - | - |
| WORLD3.LZS | A | A | A | B | B | A | A | A | C | C | - | C | C | - | - | - | - |
| WORLD4.LZS | A | A | A | B | B | A | A | A | C | C | - | C | C | - | - | - | - |
| WORLD5.LZS | A | A | A | B | B | A | A | A | C | C | - | C | C | - | - | - | - |
| WORLD6.LZS | A | A | A | A | A | A | A | A | A | A | - | A | A | - | - | - | - |
| WORLD7.LZS | A | A | A | B | B | A | A | A | C | C | - | C | C | - | - | - | - |
| WORLD8.LZS | A | A | A | B | B | A | A | A | C | C | - | C | C | - | - | - | - |
| WORLD9.LZS | A | A | A | B | B | A | A | A | B | B | - | B | B | - | - | - | - |

**Identical in every edition that ships them:** ANIM.LZS, CARS.LZS, INTRO.SND, SFX.SND, FUL_DISP.DAT,
OXY_DISP.DAT, SPEED.DAT, TREKDAT.LZS. MUZAX.LZS is identical everywhere **except** FGD. DASHBRD.LZS is
identical everywhere except French. WORLD6.LZS is identical in every edition, because every build places
the same background in slot 6.

## 3. Decode-level findings

### 3.1 ROADS.LZS

* The container is always a 31-entry directory (`u16 offset, u16 decoded_len`, first offset `0x7C`).
  Each entry holds `gravity, fuel, oxygen` (3 × u16), a 72-colour VGA palette (216 B), 3 LZS widths, and an
  LZS payload that decodes to 14-byte rows (7 lanes × u16). **Absent roads have offset 0 and length 0.**
  forged's `roads_archive.hpp` rejects such entries, so a demo-aware port must accept them.
  Every present entry in every edition decodes with no slack bytes before the next record.
* Entry 0 is the attract/demo road. In standard sets it is a byte copy of entry 22. In Xmas sets it is a
  copy of entry 1.

| road set | ROADS sha256 (prefix) | present | content |
|---|---|---|---|
| 1993 (FGD) | 19551b52d5a9 | 31 | = standard except **entry 16**: 4 cells at row 36 (lanes 0,2,4,6) are `0x0103` instead of `0x010C`. The FGD version equals dev `roads/ahti_3.bk`; standard equals `ahti_3.ro` |
| standard (VAN/DEV/GE) | eae3754bcbf9 | 31 | matches `roads/roadlist` |
| French | 055cfe37be0c | 31 | standard, but entries **5, 9, 12 are Xmas roads 1, 2, 3** (jaan_10/11/12, `roads/frlist`) |
| Xmas (EX/GX) | 8f8c126c65b1 | 31 | 30 completely new roads (all palettes new, `roads/xmas_rel`) |
| German demo | e7312acf4f49 | 16 | entries 1–3 = full roads 1, 4, 6. Entries 4–15 are **32-row previews**, each exactly the first 32 rows of full roads 5,9,11,13,18,20,21,24,25,27,29,30 (`roads/germdemo` "32"). Entries 16–30 are absent |
| Sony demo (en = de) | cfec380d201e | 4 | full roads 4, 18, 22 (+ attract 22), per `roads/demolist` |

`roads/xmaslist` (7 entries: attract + 6 roads) is the road list of the Xmas *shareware*. Its archive is not
in the tree.

### 3.2 Worlds (backgrounds), palettes, menus, music

Each WORLDn.LZS is one CMAP (114 colours) plus one 320×138 PICT, chosen by `load_background(Cur/3)`. The
table below maps each slot to its source, where `E#` is a standard/1993 world and `Xw#`/`F#` are new
pictures.

| slot | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 |
|---|---|---|---|---|---|---|---|---|---|---|
| EN/DE/1993/demos | E0 | E1 | E2 | E3 | E4 | E5 | E6 | E7 | E8 | E9 |
| French | Xw0 | Xw1 | F2 | E4 | E0 | E2 | E6 | E9 | F8 | F9 |
| Xmas (en/de) | Xw0 | Xw1 | E4 | E9 | E5 | E8 | E6 | F8 | F2 | F9 |

So Xmas ships **5 new backgrounds** (Xw0, Xw1, F2, F8, F9) and reshuffles the rest. French reuses the same 5
new pictures in a different order. Per-road palettes live in ROADS.LZS and are all new in Xmas.

* **GOMENU.LZS** (road-select menu): standard = de = demos = 1993 (212 colours). Xmas has a new picture
  (200 colours). French has its own (211 colours). XMw holds an unfinished Xmas draft (109 colours).
  Coin has its own picture.
* **HELPMENU.LZS**: the page count reveals the language. EN has 3 PICTs, DE has 2, FR has 1, matching
  `help_menu()` (`#if DEMO && !GERMAN` shows the third page). Pages 1–2 are identical across all English
  sets. The **third page is the order/"trainer" page**, and it differs by era. FGD shows "All 10 levels: $30",
  Creative Dimensions, Pleasanton CA. DEV/VAN list Normal/Xmas/Xmas+Normal prices, Castro Valley. EX/SNe have
  another revision. Full builds never display page 3.
* **INTRO.LZS** (title + credits): the background and anim are shared. FGD has an older, shorter credits
  sequence (5/9/10/7-colour patches). EN/Sony-en share the standard version. Xmas and French share a new
  95-colour 320×68 title graphic. DE has a German credits patch. DE-Xmas combines the Xmas title with the
  German credits.
* **MAINMENU.LZS**: EN, DE and FR each have their own button pictures (EN 68×57, DE/FR 110×60/64). The Xmas EN
  file decodes to pixels identical to EN, but **2 bytes of the CMAP EGA lookup table differ**, so a
  hash-only rule must treat it as a separate variant.
* **SETMENU.LZS**: only the 320×200 background differs by language (en, de, fr). The 10 control icons are
  shared.
* **DASHBRD.LZS**: in French only, both 320×71 dashboard PICTs are relabelled (same CMAP).
* **MUZAX.LZS**: the directory holds 6-byte entries (`offset, instruments, decoded_len`), and each record
  starts with 3 LZS widths. FGD has **10 songs**. Every other edition, Xmas included, has **14 songs** (20-slot
  directory, 6 zero slots). FGD songs 1–9 are byte-identical to the later songs 5–13. FGD song 0 (intro)
  differs from the later song 0 in 8 bytes of the instrument header. Later songs 1–4 are new. So **Xmas has no
  Xmas-specific music**: its "new muzax" is new relative to 1993. Which songs play is compiled into each
  executable, not stored in MUZAX: see §4.1.
* **TREKDAT, CARS, ANIM, SFX/INTRO.SND, *_DISP.DAT, SPEED.DAT**: identical across all editions.

### 3.3 ORDER_*.LZS (shareware "Ordering Information" screens)

Each is one CMAP plus one 320×200 PICT. The image was rendered and read.

| file | where | referenced by | content |
|---|---|---|---|
| ORDER_PL.LZS | DEV | EN demo `order_info` for road ≥ 3 | "cruised through our training course…": Normal/Xmas/Xmas+Normal USD prices, Creative Dimensions Castro Valley |
| ORDER_QU.LZS | DEV, XMw | EN demo (quit) | "Thank you for playing THE SKYROADS TRAINER", same prices |
| ORDER_XM.LZS | XMw | Xmas demo road ≥ 6, and non-German demo `show_level_only` | **byte-identical to ORDER_PL.LZS** |
| ORDERBXM.LZS | XMw | not referenced by any EXE here | Xmas order screen with USD/DM/GBP, BlueMoon Tallinn plus NA and DE contacts |
| ORDER.LZS | SNe | Sony EN demo | like ORDERBXM, with "See the file US_CAN.TXT" |
| ORDER_GE.LZS | GE, GDm, SNg | German demos (road ≥ 15, or ≥ 3 for Sony) | German "Registrierungsinformationen", 30 new roads DM 48, Jürgen Egeling Computer |

The **German full install ships a stray ORDER_GE.LZS**, which its EXE never references.

### 3.4 German cdrom/ and demo/

* `skyroads-german/cdrom` and `skyroads-german/demo` are empty directories.
* `skyroads/german/cdrom/SKYROADS.EXE` (31218 B) is the CDROM_VERSION build. It locates the cfg through the
  `CDTMP` env var, probes with a write of `sky.tmp`, and falls back to `c:\jec\skyroads\`. The rest of the
  program is de_full, and it has no data of its own.
* `skyroads/german/demo` is a full German shareware demo. It ships the de_full menus and EN/DE-shared data,
  plus its own ROADS.LZS (16 entries, §3.1), ORDER_GE.LZS, BESTELL.TXT, and an EXE that has an ANSI quit
  screen ("DEUTSCHE VOLLVERSION von JEC", price list) embedded as B800 text.

### 3.5 Demo/shareware vs full

The differences come from `DEMO_VERSION` code in sky2.c/intro.c and from the data:

* **EN demo / Sony**: 1 world (3 roads), ORDER_PL/ORDER/ORDER_QU, help page 3 shown. Sony ships only WORLD0.
* **Xmas shareware**: 6 roads (2 worlds), then `order_xm.lzs`.
* **German demo**: 3 playable roads. Roads 4–15 are played as a 32-row "show_level_only" teaser, followed by
  ORDER_GE. Selecting roads ≥ 15 goes straight to the order screen. All 10 world files ship.
* Detection in data: ROADS present count < 31, 32-row entries, ORDER_*.LZS present, or an EXE that
  references `order*.lzs`.

### 3.6 DEMO.REC

All DEMO.REC files are 6398 bytes (one control byte per tick). There are exactly 2 variants. Standard
(2bb53c6c…) is shared by FGD, EN, FR, DE, the German demo and Sony. Xmas (a40472ac…) is shared by EX and GX,
and differs from standard in 2241 bytes. DEMO.REC is bound to ROADS entry 0, the attract road: standard
road 22, Xmas road 1. **Never pair an Xmas DEMO.REC with a non-Xmas ROADS.LZS, or the reverse.** The dev
`demo.bk` equals the standard DEMO.REC.

### 3.7 SKYROADS.CFG

Every copy is 66 bytes, 33 u16: `crc, control_device, silence, completed[30]`. The crc is the 16-bit sum
of `control ^ i` for i = 1..32 (see `make_crc`), and every sample passes. The format is identical in every
edition, including demos, which still keep 30 slots. The contents are **user progress, not an edition
marker**. The completion counters index roads, and those mean different things per edition (Xmas vs
standard), so a port should keep the save state per edition. Coin uses `skyroads.hi` (4 B) and
`skyroads.set` (18 B) instead.

### 3.8 Road identity across editions, the dev tree and the Cosmonaut 2 beta

Surveyed 2026-12-02. Every ROADS.LZS entry was exported with `skyroads-tool roads-export` and compared
per road on the layout (rows of cells), the physics (gravity, fuel, oxygen) and the palette. The dev-tree
`.ro` sources were compared after the `norm_road()` normalisation from `convroad.c`, which clears
editor-only bits. Roads are named by their standard slot (`std#n`) or Xmas slot (`xmas#n`).

**Released editions.** Apart from the attract entry 0, every road in every edition is one of the 30 standard
or 30 Xmas roads, with one exception: 1993 road 16 (§3.1, 4 cells in row 36). French slots 5, 9 and 12
are xmas#1–3, the German demo holds std#1, 4, 6 and 32-row previews, and the Sony demos hold std#4, 18, 22.

**Xmas has 29 distinct layouts, not 30.** xmas#14 and xmas#30 have the same layout and palette and differ
only in fuel (150 vs 102). In `roads/xmas_rel` they are `ahti_31a.ro` and `ahti_31.ro`, which differ in
the header only.

**Dev tree (`skyroads2x/skyroads/roads/`).** Of 62 road sources, 59 are released roads and `ahti_3.bk` is
the 1993 road 16. Two never shipped in any release:

| file | rows | note |
|---|---|---|
| `ahti_16.ro` | 70 | not in any list file; = beta slot 8 |
| `paul_1.ro` | 233 | not in any list file; = beta slot 23 |

**Cosmonaut 2 beta.** archive.org item `Skyroads_Beta_Cosmonaut2`, file `SKYROADS_BETA_COSMONAUT2.ZIP`
(506213 B, sha256 `5facc0093f47…`). Its files are dated 1992-11 to 1992-12; `SKYROADS.EXE` is 17094 B
(sha256 `535916c8bc30…`), `ROADS.LZS` is 16900 B (sha256 `acd5a779b903…`), with a full 31-entry directory.
The archive.org description says it has "28 of the 30 roads" of the release plus 2 others; by layout it
is 27 final roads, 1 early version of std#22 and the 2 unreleased dev roads. std#29 and std#30 are missing.

| beta slot | relation to the release |
|---|---|
| 0 (attract) | 130-row early cut of std#16 (121 rows equal to the 1993 version); used only for the attract demo |
| 4–7, 10–14, 20, 26, 28–30 | same layout as std#4–7, 9–13, 19, 24, 26–28; palette differs |
| 16, 27 | identical to std#15 and std#25 (layout, physics and palette) |
| 17 | same layout as the 1993 road 16 (`ahti_3.bk`); palette differs |
| 1, 2, 3, 9, 15, 18, 19, 21, 22, 25 | small variants of std#1, 2, 3, 8, 14, 17, 18, 20, 21, 23: 28, 2, 73, 2, 29, 28, 1, 9, 16 and 79 cells differ. Beta 3 has 59 rows (std#3 has 60) |
| 8 | **unreleased**, `ahti_16.ro` (palette equal too) |
| 23 | **unreleased**, `paul_1.ro` (palette equal too) |
| 24 | **early std#22**: 153 rows vs 160, only 63 rows align (at a 5-row shift); fuel 130 |

The beta's other data files were not compared byte by byte, but they all decode, and
its 8 songs are byte-identical to the 1993 MUZAX songs 0–7.

**Beta executable and camera.** `SKYROADS.EXE` is DIET-packed like the 1993 one (same stub, `dlz`
at 0x57). It was unpacked statically by transcribing the stub's decompressor (load-module
0x41DD–0x4271) into Python, without running it. The compressed stream ends exactly where the
decompressor begins, and the unpacked image is 30352 bytes. Compared with the unpacked 1993 EXE,
using the `trek.asm` and `game.c` constants:

| constant | 1993 | beta | evidence |
|---|---|---|---|
| `LINE0` (VgaBuf line of the projection's first scanline) | 32 | **12** | `mov si,LINE0*320` / `add bp,LINE0*320`: 10240 vs 3840; copyall length 16960 vs 20160 |
| `GROUND` (`game.c`, z of the road surface) | 80*128 | **100*128** | 0x2800 vs 0x3200 at the same instruction sites |
| `MAXZ` / `MINZ` | 157 / 20 | 157 / 20 | `mov ax,MAXZ; sub ax,Z`, `cmp bx,MAXZ`, `cmp bx,MINZ` |
| `ROWS` / `GROUNDROWS` | 11 / 4 | 11 / 4 | `mov ss:Rows,11`, `cmp ss:Rows,4` |

So the beta's camera sits 20 pixels higher. The road is drawn from line 12, and its taller TREKDAT
still ends on VgaBuf's last line, 137. The ship is raised by the same 20 pixels because the ground
is higher. This is the "shifted view" seen in DOSBox. In the port, `faithful_video_line0()` derives
LINE0 from each TREKDAT (32 for every release, 12 for the beta), and the faithful renderer raises
the ship by the difference. Gameplay keeps the release ground: `game.c` uses heights only relative
to GROUND, except the `z > 0x7fff` clamp after falling into a hole, so the beta's ship would fall
20 pixels further out of view there.

**Playing it.** The library recognises the beta as profile `beta-cosmonaut2` (ROADS + MUZAX
fingerprints). Missing SFX.SND and INTRO.SND play as silence, the 8-song archive uses the ten-track
menu song with roads drawing from songs 1–7 (an inference), and its 5477-record DEMO.REC is read
with `DemoRecording::parse_prerelease`. That DEMO.REC replays the beta's attract road to its end.
Its executable plays menu song 1 and road songs 2 + rnd() % 6 (§4.1).

**Road select.** Episode names exist only as pixels in GOMENU.LZS; no EXE or data file holds them
as text. Every release ships GOMENU as one finished 320×200 picture plus the completion marker.
The beta ships a 15-colour "Start!" backdrop, ten 160×39 episode tiles (each a name and a thumbnail,
with its own grid position) and an 8×7 marker. Its `gomenu()` (unpacked 0x4C83–0x4D57) loads the
backdrop palette at colour 200, the tiles' palette at 0 and the marker's at 240. It then pastes the
tiles, but only those up to a progress variable, so the beta reveals episodes as they are reached.
`compose_level_select()` builds the release layout from those three parts, with all ten tiles shown.
The beta's episodes are Satellite, Into the Sun, The Blue Planet, Red Heat, Misty, Asteroid Belt,
Crab Nebula, Over the Base, Earth and Druidia. The launcher's road grid draws its episode
thumbnails from each edition's own WORLDn backgrounds.

**Totals.** Counting distinct playable layouts across everything known: 30 standard + 29 Xmas, the 1993
road 16, 2 unreleased roads (in the beta and the dev tree), the beta's early std#22 and 10 beta variants.

## 4. Executables

None of the EXEs carries `LZ91`/`LZ09` at 0x1C. All the 1994-era builds are **unpacked** MZ files
(header of 0x20 paragraphs, 2 relocations, `SS:SP = 11xx:0800`).

| EXE | size | sha256 (prefix) | entry | lang | traits from strings |
|---|---|---|---|---|---|
| FGD SKYROADS.EXE | 18035 | ce1b1ec1688e | 0000:0000 (stub) | en (fragment) | **packed**: 2-para header, 1 reloc, `dlz` at 0x57 and 0x899D at 0x12 → DIET signature, not LZEXE |
| FR SKYROADS.EXE | 30538 | 3bd5080ffecf | 0000:60CE | fr | full |
| DE SKYROADS.EXE | 30538 | 1edd1cfeea48 | 0000:60C2 | de | full |
| DE-Xmas SKYROADS.EXE | 30538 | 2a70e10207c1 | 0000:60C2 | de | full; differs from DE in 8 bytes only |
| DE CD SKYROADS.EXE | 31218 | 696d533bfc14 | 0000:6264 | de | `CDTMP`, `sky.tmp`, `c:\jec\skyroads\` |
| DE demo SKYROADS.EXE | 34770 | df0c3df0e9f8 | 0000:618C | de | `order_ge.lzs`, JEC text screen |
| EN-Xmas SKYXMAS.EXE | 30542 | 9dd8969194d1 | 0000:60B9 | en | full (no order refs) |
| Xmas shareware SKYXMAS.EXE | 30768 | 2c74703f7de3 | 0000:6171 | en | `order_xm.lzs`, `order_qu.lzs` |
| Sony EN SKYROADS.EXE | 30760 | cedaa33a10d6 | 0000:6188 | en | `order.lzs`, `order_xm.lzs` |
| Sony DE SKYROADS.EXE | 34786 | 378803aca3dc | 0000:619E | de | `order_ge.lzs`, JEC screen with Winterstraßen prices |
| SKY_COIN.EXE | 33980 | 9f685ec25de6 | 0000:6BD5 | en | `skyroads.hi/.set`, coinhelp, life/time_dsh, "Press JUMP to start", VGA only |
| REG.EXE (coin) | 2126 | 893d9c180b4b | — | en | sets the BIOS serial in SKY_COIN.EXE |

No EXE contains a title, version string or year. Language comes only from the error messages ("Not enough
memory" / "Nicht genug Speicher!" / "Pas assez de memoire"). **Discrepancy:** `skyroads_forged/game.json`
says `"packer": "lzexe"`. The file has no LZEXE marker and carries the DIET `dlz` signature; this does not
affect the pinned hash, but the label should be checked. Because the FGD EXE is packed, its demo/full status
cannot be read from strings. The data has 31 full roads and no ORDER files, and the 3-page help comes from
the shared EN data, which points to a full 1993 build. Treat this as an inference.

### 4.1 Program code compared

Surveyed 2026-12-02 with `tools/edition_code_diff.py`. Each executable is loaded as DOS loads it, with
its relocations applied. The DIET-packed 1993 release and the beta are unpacked by running their own
stub in an 8086 emulator (unicorn) until it jumps down to the C startup. The code segment, up to DGROUP
(taken from the startup's `mov di,DGROUP`), is disassembled with capstone. Each instruction is then
aligned against the English Xmas `SKYXMAS.EXE`, whose functions the dev tree's `sky2.map` names
(`_c0` at 0000:60B9 is that build's entry point). Branch targets are ignored in the alignment, and so
are data addresses that moved together with their neighbours because strings and tables differ in
length. Constants, instruction sequences and calls stay visible. Reproduce with:

```sh
python tools/edition_code_diff.py --map <dev tree>/sky2.map --ref games/skyroads-engxmas/skyxmas.exe \
    --name de=games/skyroads-german/skyroads.exe [--name N=EXE ...] [--json OUT]
```

| build | code bytes | similarity | what differs |
|---|---:|---:|---|
| English Xmas `SKYXMAS.EXE` | 26384 | reference | |
| French | 26384 | 0.981 | menu, help and intro text and layout only |
| German Xmas | 26368 | 0.980 | language; no `wait_retrace()` after a frame in EGA mode |
| German full | 26368 | 0.979 | as German Xmas, plus the 1993 song choice |
| German CD | 26992 | 0.966 | as German full, plus the CD-ROM configuration path |
| German demo, Sony German | 26576, 26592 | 0.974–0.975 | as German, plus the demo gating and order screens (§3.5) |
| Sony English, Xmas shareware | 26576 | 0.975–0.977 | demo gating and order screens |
| 1993 English (unpacked) | 26464 | 0.960 | 1993 song choice; no `show_level_only` preview mode; see below |
| coin-op `SKY_COIN.EXE` | 29328 | 0.826 | lives, timer, coin and attract code throughout |
| Cosmonaut 2 beta (unpacked) | 24768 | 0.855 | an earlier game: see below |

**Every release runs the same game.** In all the releases above (not the beta), the physics, collision,
slab, sound-effect and drawing code (`game.c`, `trek.asm`) is the same instruction for instruction.
The differences are the menus, texts, demo gating, the CD-ROM path, the songs, and four small 1993
details:

* **Songs.** The executable, not MUZAX.LZS, decides which songs play. main_menu() and gomenu() call
  `play_song(menu)`, and sky2.c plays `play_song(first + rnd() % count)` for each road:

  | menu | roads | builds |
  |---|---|---|
  | 2 | 1 + rnd() % 9 (songs 1–9) | 1993 English, German full, German CD, German demo, coin-op |
  | 1 | 2 + rnd() % 12 (songs 2–13) | English and German Xmas, French, Sony English and German, Xmas shareware |
  | 1 | 2 + rnd() % 6 (songs 2–7) | Cosmonaut 2 beta |

  So the German builds play songs 1–9 of their fourteen-song archive. An unpacked English
  `SKYROADS.EXE` of unknown origin, found in a local DOS install (sha256 `c3a55223e359…`, 30472 B,
  layout as the Xmas builds), suggests that the English 1994 data, which has no executable on record,
  used the second layout. The port keeps each layout in the edition profile
  (`src/assets/music_layout.hpp`). Data with no known executable takes the layout of the builds that
  shipped an archive of its size.
* **EGA pacing.** Every build except the German ones waits for vertical retrace after `switch_pages()`
  when it runs on EGA (`if (!Vga) wait_retrace();` in `game_body`). VGA play, the only mode the port
  reproduces, is unaffected.
* **1993 only.** There is no `show_level_only` preview mode (German-demo teasers) and no reset of
  `show_level_timer` or `sound_fx_time` at road start. `redraw_all_screen` is not passed to `video()`
  (it is set only by the mouse-tracking toggle message). There is one extra interrupt-safe routine,
  which nothing in the code segment calls, that rescales five palette entries.

**The beta is an earlier game.** About 70 functions differ in substance. The gameplay ones are:

* `car_inside_building`: thresholds of 0x4600 and 0x3C00 where the releases use 0x3200 twice, and a
  ground offset of 0xD400 instead of 0xDE00 (the 20-pixel GROUND difference of §3.8 accounts only for
  the second threshold);
* `get_slab` and `process_slab`: restructured. Slab sounds are PC-speaker tones (frequencies such as
  0x128 and 0x15A) instead of SFX numbers;
* `game_body`: the crash handling and the surface tests are written differently. For example, the
  tunnel test before a tick is a height comparison (z ≥ 0x3C00) instead of a call to
  `car_inside_tunnel()`, and a 0x618 step that the releases add only off slippery ground is added
  always. There is no `show_level_only` mode;
* `gen_sound_fx`: PC-speaker tones, without the releases' `sound_fx_time` busy gate.

Characterising each of these exactly is the work of a beta gameplay variant.

The port plays the beta's roads with the release game code. Reproducing the beta's own physics needs a
beta gameplay variant, and an oracle trace of the beta's executable to verify it.

## 5. Edition chronology (inferred)

0. **cosmonaut2_beta** (BETA, files dated Dec 1992): title "Cosmonaut 2". Its roads are earlier drafts of
   the standard set, with 2 roads that were later dropped and an early std#22 (§3.8).
1. **en_cd1993** (FGD): Creative Dimensions era. 10-song music, older road 16, older credits, "all 10
   levels $30" order page. Ships `LOGO.PCX` and `skyroads.doc` ("Creative Dimensions and Blue Moon
   Software"). No unpacked EXE references LOGO.PCX, so a port should not require it.
2. **Later English/German data** (DEV/VAN en_full, de_full, Sony, German demo): 14-song music, corrected
   road 16. DEV's help page 3 already prices the Xmas version, so this data is contemporary with Xmas, not
   older than it.
3. **Xmas**: new road set, 5 new backgrounds, new GOMENU, title and DEMO.REC. **fr_full** borrows the Xmas
   backgrounds and 3 Xmas roads (per `roads/frlist`), so it is the latest build.

## 6. Proposed detection rules

Inputs are the files in a directory, matched case-insensitively. Evaluate in order and stop at the first
rule that yields high confidence. Every hash below is the full SHA-256 in `editions.json`
(`detection_rules`).

**R0 — normalise.** Upper-case the names and ignore `*.CFG`, `*.HI`, `*.SET`, `*.TXT`, `*.BAT`, `*.DOC`,
`*.PCX` and `*.BK` for identity, because those are user state or documentation.

**R1 — EXE exact match** (`SKYROADS.EXE` / `SKYXMAS.EXE` / `SKY_COIN.EXE`). A sha256 in `R1_exe_sha256`
identifies the edition. Then verify that the data agrees with R2. If the EXE and data disagree (for
example, the German CD EXE on de_full data is expected), report `edition=<exe edition>,
data=<R2 set>`. The port runs from data, so data wins for content, and the EXE gives only hints such as the
demo gating and the cfg path.

**R2 — road set** (`ROADS.LZS` sha256): this is the most discriminating single data file.

| ROADS sha256 prefix | road set | then disambiguate with |
|---|---|---|
| 19551b52d5a9 | 1993 | MUZAX 917cb69a… (10 songs) → **en_cd1993** |
| eae3754bcbf9 | standard | MAINMENU 45b0dbb2… → **en_full**; 2e62c10e… → **de_full**; ORDER_PL/QU present → en demo-ish data |
| 055cfe37be0c | French | → **fr_full** (DASHBRD 69d45079…, MAINMENU 040cd6df…) |
| 8f8c126c65b1 | Xmas | MAINMENU 146486d6… → **en_xmas_full**; 2e62c10e… → **de_xmas_full** |
| e7312acf4f49 | German demo | → **de_demo** (ORDER_GE expected) |
| cfec380d201e | Sony demo | MAINMENU 45b0dbb2… → **en_sony_demo**; 2e62c10e… → **de_sony_demo** |

**R3 — secondary per-file hashes.** The remaining shipped files must match the per-edition table in
editions.json. Classify each mismatch:

* (a) on the universal set (ANIM, CARS, SFX, INTRO.SND, *_DISP, SPEED, TREKDAT), raise a corruption warning;
* (b) on a language file (MAINMENU, SETMENU, HELPMENU, INTRO, GOMENU, DASHBRD), report "modified/unknown
  localisation";
* (c) mixed sets, such as Xmas ROADS with a standard DEMO.REC, are the commonest user error. Flag them as
  `inconsistent`, because the attract demo will desync.

**R4 — structural classification** (no hash matched). Parse the files with the decoders and compute traits:

* `roads_present` = number of non-zero directory entries (31 means full; fewer means a demo), plus the
  number of 32-row stubs.
* `music_family` = MUZAX song count (10 → 1993, 14 → 1994+).
* `xmas_roads` = entry 0 equals entry 1, versus entry 0 equals entry 22 in the standard sets.
* `language` = HELPMENU PICT count (3 en, 2 de, 1 fr), cross-checked against the EXE error strings when the
  EXE is unpacked.
* `demo` = `roads_present < 31` or any ORDER*.LZS present.
* `cdrom` = the EXE contains `CDTMP` or `c:\jec\skyroads\`.
* `coin` = SKY_COIN.EXE, COINHELP.LZS or SKYROADS.HI present.

**R5 — "unknown but compatible" fallback.** Accept the directory when all of these hold:

* every required file is present: TREKDAT, INTRO, ANIM, INTRO.SND, SETMENU, HELPMENU, MAINMENU, GOMENU,
  OXY_DISP, FUL_DISP, SPEED, DEMO.REC, CARS, DASHBRD, SFX.SND, ROADS, MUZAX, and `WORLD<k>.LZS` for every
  k = (i−1)/3 that has a present road i;
* every LZS decodes with canonical zero padding;
* the ROADS directory has 31 entries, its rows are multiples of 14, and its palette components are ≤ 63;
* MUZAX has ≥ 2 songs;
* DEMO.REC is 6398 B.

Report the result as `unknown_compatible` together with the R4 traits. Refuse only on a decode failure or
a missing required file. A demo with absent roads is compatible, and the port must gate menu selection on
present entries.

## 7. Port implications

* Absent ROADS entries (offset 0), 32-row preview stubs, and MUZAX zero slots must all be legal.
* An edition record should carry: road-set id, attract road index (entry 0 duplicates 22, or 1 for Xmas),
  demo gating (EN 3, Xmas shareware 6, DE demo 15 plus preview mode, Sony 3), help page count, song count,
  and the order-screen file names.
* Key save data (CFG completion counters) by edition, because road N is a different road in Xmas and in
  French slots 5, 9 and 12.
