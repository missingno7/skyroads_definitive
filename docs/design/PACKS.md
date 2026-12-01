# Design proposal: map packs and the editor flow

Status: **implemented** (2026-12-01), except per-map backgrounds from other
installed games and custom background pictures (the format reserves
`look.game` and `look.image`; the launcher offers the base game's ten worlds).

## 1. What is wrong today

* **The editor always opens road 1.** The launcher's Edit command carries
  no road, and `EditorSession` starts with `open_road(1)`, so it ignores
  the road selected on the game page.
* **Right-clicking a game card opens the editor** on that game's first
  road. Nothing about a card suggests that, and an original game isn't
  something you edit anyway.
* **The editor edits a whole original game in place.** It keeps changed
  roads in memory, and each button writes somewhere different:

  | Button | What it really does |
  |---|---|
  | Save / Save As | writes one `ROADxx.RO` into a hidden `<user>/editor/` folder, overwriting the last one of that number |
  | Export | writes a `ROADS.LZS` with all edits into the same hidden folder |
  | Publish | writes a campaign named "<game> (edited)" with all 30 roads into the library |

  None of these can be reopened from the launcher as "my work". Publish is
  the only one that produces something playable, and it always contains all
  30 roads.
* **Campaigns are tied to 30 roads in 10 worlds of 3.** They are mounted by
  packing their roads over the base game's `ROADS.LZS`, so a campaign is
  "the original game with some roads replaced".

## 2. The model: a pack is a list of maps

A **pack** is the user's own collection of maps:

* **Details:** name, author, description and a title image (the user's own
  picture; or, when there is none, generated from the first map's 3D
  preview).
* **Maps:** an ordered list of any length (1, 5, 47...). No worlds of three
  and no fixed count. Optional section headings can group maps ("Easy",
  "Hard") but nothing requires them.
* **Each map:** a name, the road (`.RO`), and a look: the background and
  palette of one of the original worlds from an installed game, or a
  picture of your own (colour-reduced in faithful mode, as already agreed).
  A map marked Definitive-only may exceed the original's limits.
* **Shared art and sounds** (ship, dashboard, effects, music) come from the
  pack's base game, which must be installed. The pack names it by edition
  (any English full release works); a map's background can still come from
  any installed game.

On disk a pack is a folder (while you work on it) or a ZIP (to share):

```
My Pack/
  PACK.JSON          format skyroads-pack/1: details, base game, maps in order
  TITLE.PNG          optional title image
  maps/
    red-run.RO
    the-gap.RO
  images/
    sunset.png       optional custom backgrounds
```

Your packs live in `<user>/packs/`; the launcher shows them with the games.
Shared packs (ZIPs or folders in a library folder) are listed the same way
but are read-only; **Edit a copy** makes them yours.

Old `skyroads-campaign/1` packages still load: they are read as a pack
whose maps are their roads, with worlds taken from their old positions.

## 3. The flow

### Launcher

* **The grid** shows games and packs. A **New pack** tile creates an empty
  pack, asks for a name and opens its page.
* **Original game page** (as now): select a road, Enter to play, R to
  watch. **E** on a selected road means **Copy to a pack**: choose one of
  your packs or a new one; the road is copied in (with its world as the
  background) and the editor opens on the copy. Originals are never edited.
  Several roads can be copied at once with a multi-select (Shift/Ctrl
  click), for example "the whole Red Heat world".
* **Pack page:** the title image, details and the map list with the live
  preview of the selected map.
  * Enter: play from the selected map (then the next, and so on).
  * E: edit the selected map.
  * N: new blank map. C: copy maps in from a game or another pack (the
    same picker as above, in reverse).
  * Move up/down, rename, remove, set the background.
  * **Details:** name, author, description, title image.
  * **Export:** save the pack as a ZIP to share. (An optional "Export for
    DOS" writes a `ROADS.LZS` when the pack fits the original's limits:
    at most 30 maps and 64 KiB.)
* No right-click shortcut to the editor.

### Editor

* Edits **one map of a pack**. The title shows "Pack name - Map name".
* **Save** (Ctrl+S) writes the map back into the pack. That's the only save.
  Leaving with unsaved changes asks: Save, Discard, Cancel.
* Previous/next map of the pack (Alt+PgUp/PgDn, as now).
* Play tests the map from row 0 or the cursor (as now).
* Save As, Export and Publish leave the editor: copies are made on the pack
  page (Duplicate), sharing is Export on the pack page.

## 4. Playing a pack

Packs are played from the launcher like the original games, through the
native `RoadRun`, but without the original 30-road level select: the road
loop takes a list of maps, each with its own road data and look. That
needs `ProductRoadDriver` to take a decoded road and a look directly
instead of an archive index, which is a small step from where it is now.
Stats, best runs and replays are kept per pack and per map (keyed by the
map's file and road digest), so reordering maps keeps them.

The original menus (intro, level select) stay for original games only.

## 5. Order of work

1. Pack format (`PACK.JSON`, folder and ZIP), reading old campaigns, tests.
2. Library: packs in the grid, `<user>/packs/`, pack page with the map
   list, details and preview; New pack.
3. Copy to a pack (from a game or a pack) and the editor on a pack map;
   remove Save As / Export / Publish and the right-click shortcut.
4. Playing a pack: driver takes a road and a look; per-map stats and runs.
5. Backgrounds: world from any installed game, then custom images.
6. Export ZIP; Export for DOS.
