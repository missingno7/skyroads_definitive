# Track editor

SkyRoads Definitive includes a track editor. Its behaviour is based on the
stage editor the original authors built into the game itself (`editor.c`,
compiled with `STAGE_EDITOR=1`; the historical source is not in the
repository). Every road it produces stays loadable by the original DOS game,
as long as the compatibility warnings below are respected.

| Layer | Files | Depends on |
|---|---|---|
| Cell semantics | `src/editor/road_cell_semantics.{hpp,cpp}` | `assets/road_format` |
| Document model | `src/editor/editor_document.{hpp,cpp}` | semantics, `assets/road_format` |
| Map packs | `src/editions/pack.{hpp,cpp}` | road formats, `editions/library`, `assets/asset_provider` |
| View (UI) | `src/app/editor_view.{hpp,cpp}` | document, `app/ui_canvas` |
| Snapshot tool | `src/tools/editor_snapshot.cpp` → `skyroads-editor-snapshot` | view |

None of these layers uses SDL. The shell sends `EditorInput` events, draws the
`UiCanvas`, and carries out the `EditorCommand` results.

## The road cell word

A road is a list of rows. Each row has 7 lanes, and each lane holds one 16-bit
word. Row 0 is where the road starts. Rows go forward in the direction the
ship drives.

| Bits | Field | Meaning |
|---|---|---|
| 0–3 | **C** deck (slab) colour | 0 means no deck (a hole if the whole word is 0). The colour also selects the surface effect (see below). |
| 4–7 | **R** top ("roof") colour | Colour of the top of a block. 0 means the default wall top (palette 61). When the ship rides on a block, the game classifies `word >> 4`, so R is also the effect of the block top. |
| 8–11 | **T** structure | 0 slab, 1 tunnel, 2 wall, 3 arch, 4 double wall, 5 double arch. Values 6–15 cannot be drawn. |
| 12–15 | unused | Must be 0. |

Special surface colours come from `process_slab`, 1010:1B49. The original
editor treats these as fixed colours (`fixed_colors`):

| Colour | Effect | Original key |
|---|---|---|
| 9 | supplies (refill fuel and oxygen) | `q` |
| 10 | speed + | `w` |
| 2 | speed − (sticky / brake) | `e` |
| 8 | slippery | `r` |
| 12 | burning (destroys the ship) | `t` |

`decode_cell` and `encode_cell` convert between a word and its named fields
without loss, for all 65536 words. `cell_palette_roles` gives the palette
index the game uses for each visible part of a cell:

- deck: C
- deck front: C+15
- deck sides: C+30 (right) and C+45 (left)
- block top: R, or 61
- tunnel: 68
- block front: 62
- block side: 63
- arch inside: 65
- tunnel inside: 67

The tests check these roles against the GPU scene's material identities for
every cell of every road.

### Palette layout (`ray_trace`)

The 72-entry stage palette has 17 base colours: 1..15, 61 (walls) and 68
(tunnels). The game derives the shaded entries from them with integer
factors, as `editor.c ray_trace()` does:

| Base | Derived entries | Factors |
|---|---|---|
| slab colour i (1..15) | i+15, i+30, i+45 | 83 %, 72 %, 60 % |
| wall 61 | 62, 63, 64, 65 | 83 %, 72 %, 60 %, 60 % |
| tunnel 68 | 66, 67, 69, 70, 71 | 83 %, 60 %, 96 %, 82 %, 60 % |

`ray_trace_palette()` reproduces this byte for byte; the test checks it
against the palette of a shipped road (`jaan_1.ro`). When "AUTO" shades are on, editing a base entry
re-derives that entry's shades. "SHADE" re-derives the whole palette, as the
original did on every palette key.

## Editing model (`EditorDocument`)

- **Cells:** you can set or paint a single cell, or fill a rectangle with a
  `CellBrush`. A brush can set any combination of structure, deck colour and
  top colour. Brushes and key edits follow the original masks:
  - a deck key does `&0xff0 | C`;
  - a top key does `&0xf0f | R<<4`;
  - a structure key does `&0x0ff | T<<8`;
  - after any of them, a cell without a structure loses its top colour
    (`if(!(*sptr&0xf00)) *sptr&=0xf`).
- **Selection and clipboard:**
  - `CellRect` describes a rectangular selection.
  - `copy`, `cut` and `paste` work on blocks of cells. A paste can be
    transparent (`skip_empty`), it grows the road when the block reaches past
    the end, and it drops lanes that fall off the side.
  - `duplicate_rows` inserts a copy of the selected rows right after them.
- **Rows:**
  - `insert_rows` inserts blank rows. It is the original Ins, but with
    `memmove` semantics; see below.
  - `delete_rows` is the original Del.
  - `resize_rows` changes the row count.
  - `stage_length` matches the original `stage_len()`.
  - `trim_trailing_empty_rows` drops empty rows at the end.
- **Settings:** `set_palette_entry`, `set_palette` and `rederive_all_shades`
  edit the palette. `set_gravity`, `set_fuel_distance`, `set_oxygen_time` and
  `set_name` edit the level settings and the road name.
- **History:**
  - Undo and redo keep up to 1000 steps by default (`set_history_limit`).
  - `begin_group`/`end_group` merge everything in between into one step. The
    view uses this for drag strokes, fills, cuts and pastes.
  - Repeated nudges of the same setting or palette entry also merge into one
    step.
  - A step that changes nothing is dropped.
- **Dirty flag:** `dirty()` compares the current history position with the
  last save point. Undoing back to the save point makes the document clean
  again. Merging never extends across a save point.
- **Validation:** `validate()` runs `validate_road`, which reports errors for
  invalid words, words beyond 64 KiB of decoded data, and palette values
  outside 6 bits. It then adds the
  [compatibility rules](#compatibility-rules-original-dos-game) below. Results
  have a row and a lane, so the status bar can jump to them (F8).
  `packed_size()` returns the size of the road's ROADS.LZS record.

### The Insert-row bug in the original

`editor.c` Ins calls `memcpy(&Road_Dat[Y+1], &Road_Dat[Y], ...)` on
overlapping memory. That is undefined behaviour. A memcpy that copies forward
would repeat row Y up to the end of the buffer. It only worked because
msvcrt's memcpy happens to handle overlap. Definitive implements the
intended result, as a memmove would: rows from Y onwards move forward by one,
and row Y becomes blank.

## Files and safety

| Operation | API |
|---|---|
| Load / save a `.RO` | `EditorDocument::load_ro(path)`, `save_ro(path)`, `save()` |
| Import road *n* from a `ROADS.LZS` | `import_from_archive(path, n)`, `from_archive_bytes(bytes, n)` |
| Export road *n* into a `ROADS.LZS` | `archive_with(base_archive, n)`, `export_to_archive(base, n, out)` |

The `.RO` format is: u16 gravity, u16 fuel, u16 oxygen, then 72 × RGB
(6-bit), then rows × 7 × u16. Writes are atomic (`write_file_atomic`,
[FORMATS.md](FORMATS.md)).

Exporting to an archive normalizes the road the way convroad `norm_road`
does, replaces road *n* (if *n* equals the road count, the road is appended),
and refuses any result larger than 64 KiB.

**Original data is never overwritten:**

- An imported archive and the directory it is in are protected.
- Any directory that contains `ROADS.LZS`, `TREKDAT.LZS`, `SKYROADS.EXE` or
  `CONVROAD.EXE` is protected, unless it also contains `PACK.JSON` (a map
  pack).
- A `.RO` opened from a protected place gets no save path: `save()` throws,
  and a caller has to name another file with `save_ro(path)`. The app has no
  "Save As": it edits pack maps only and saves them through the pack (below).
- The shell can add more protected roots with `protect_path()`, for example
  every library distribution.
- `save_ro` and `export_to_archive` throw an exception when the target is
  protected.

## Map packs (`Pack`)

A pack is the user's own list of maps: details (name, author, description,
title image) and maps of any number, each with a name, an optional section
heading, its road and a look (the background of one of the original worlds).
The format is specified in [PACK_FORMAT.md](PACK_FORMAT.md).

- `Pack::create(name)` makes a pack with a fresh id; `Pack::load(path)` reads a
  folder or a ZIP; `Pack::read(provider)` reads a mounted package.
- `add_map`, `remove_map`, `move_map` and `duplicate_map` edit the list. Map
  ids (`M0001`...) are never reused while a higher one exists, so stats and
  runs keyed by them survive reordering.
- `save(folder)` writes everything, the manifest last, and removes the roads
  and pictures that left the pack;
  `save_map(folder, i)` writes one map and the manifest (the editor's Save);
  `export_zip(file)` writes a ZIP to share. Writes into a game distribution
  are refused.
- `dos_export_problems(base)` / `dos_roads_archive(base)`: a `ROADS.LZS` for
  the original game when the pack fits it (at most 30 maps, its limits, its
  own worlds, 64 KiB).

## The editor view

<!-- Layout: top bar | tool panel | road grid + minimap | right panel | status bar -->

- **Top bar:** road name (click to rename; `*` when unsaved), and the
  UNDO / REDO / 3D EDIT (top-down or 3D editing, F7) / PLAY / SAVE buttons.
  The side panel shows the other view: while editing top-down, the 3D
  preview (F6 turns it live), looking at the cell under the pointer (the
  cursor when the pointer is elsewhere); while editing in 3D, the road top-down around
  the camera with the cursor and the start. A click on it switches to
  editing in that view.
- **Tool panel:**
  - the tools (paint `b`, select `m`, fill `u`, pick `i`, erase `x`);
  - the 6 structures, each drawn from the front as the game builds it (the
    deck a line, a block standing on it with its top colour on top, an
    arch's opening cut out, a tunnel the tube's arc), in the brush's colours;
  - 16 deck colours and 16 top colours, with glyphs for the special
    surfaces, `D` for the default top and a dot for "no deck";
  - the special surfaces list;
  - a brush preview;
  - view toggles.

  The square next to the STRUCTURE, DECK and TOP headers turns that part of
  the brush on or off.
- **Grid:**
  - Shows 7 lanes, with row 0 at the bottom, the way you drive.
  - Cells are drawn from above in their palette colours:
    - decks show exposed front and side faces in their shaded colours;
    - tunnels are drawn as shaded tubes;
    - a wall or an arch is a raised block: its top in the top colour, and
      below it its front, shaded darker than the block colour, as tall as
      the block stands above the row in front (one step for a wall or an
      arch, two for the double ones, whose top also has a light rim); sides
      over a lower neighbour lane get a shaded edge;
    - an arch's opening is cut into its front where that meets the road,
      and a faint stripe along its top marks the passage;
    - words the engine rejects are flagged in red.
  - With the paint tool, the cell under the pointer shows a see-through
    ghost of what a click would make of it (the brush applied to that cell).
  - Overlays (each can be turned off): lane and row grid with every 10th row
    stronger, row numbers, special-surface glyphs, structures (F1 shows only
    the decks, like the original "buildings" toggle).
  - Also shown: the START marker (a green chevron on the cell the ship
    starts on, row 3 of the middle lane, where the game puts it, and
    "START" in place of that row's number), the END marker, the selection with
    marching dashes, the hover cell and the cursor. The cell inspector says
    START on that cell.
- **Minimap:** the whole road at up to 2 pixels per row, with a frame for the
  visible part and a tick for the cursor. Click or drag it to scroll.
- **Right panel:**
  - a 3D preview slot (`preview_rect()`);
  - the cell inspector (hex word, swatches, description);
  - the level settings (Grav / Fuel / Oxy with − and + buttons; click a value
    to type it; values outside the original's range are shown in amber) and
    the road's length, **Rows**, the same way (Shift steps by 10). Longer
    adds empty rows. Shorter cuts at once down to the last row with anything
    on it; below that a dialog names the rows that are not empty and asks
    first (APPLY or Enter, CANCEL or Esc). Undo brings them back;
  - the colours, on two tabs:
    - **Basic:** one colour per group, its shades always derived (editor.c
      `ray_trace`): the ten plain road colours, the wall (default block top,
      and every block's front, sides and arch inside) and the tunnel. Each
      swatch shows its colour over a strip of its shades. The five surface
      effects are not there: the original roads keep them the same (two
      variants each over all 31 roads, where plain colours have 16 to 24),
      so players know the effects by them. RESET (palette as loaded) and
      DEFAULT.
    - **Advanced:** all 72 entries (base entries are marked), AUTO shades or
      MANUAL, SHADE (re-derive all) and RESET.
    - Both: the selected colour's role and R/G/B bars with − and + buttons
      (Shift steps by 8, and you can drag the bars).
- **Status bar:** the validation summary and the current issue (click it or
  press F8 for the next one), action messages, and key hints.

The UI scale is a whole number, `min(width/640, height/400)`, and the layout
fits 640×400 logical pixels. The first layout picks the largest zoom that
still shows about 36 rows.

### 3D editing

The editor opens in 3D. **F7**, the **2D EDIT / 3D EDIT** button or a click
on the side slot switches the editing area between the road seen through the
game's own renderer and lens (the same enhanced view as in play, with the
map's background) and the top-down grid. Both edit the same document: tools,
brush, selection, clipboard and undo/redo are shared.

- The road's end is a dashed line with END, as in the top-down grid. Past it
  the grid goes on faintly: painting there grows the road to that row.

- The mouse wheel drives along the road; arrow keys move the cursor and the
  view follows it.
- The ship's start is the same green chevron, on its cell's top.
- The cursor (cyan), the selection (magenta) and the cell under the pointer
  are outlined on their top surfaces. The grid (F2) is drawn on the cells'
  tops as the game builds them (decks at the road, blocks on their tops,
  tubes along their feet with the tube's arc across each row; empty cells
  faint), and blocks and tubes hide the lines behind them.
- The camera stops at row 0, where the road view starts.
- With the paint tool, the cell under the pointer shows the brush's ghost: a
  see-through solid of the cell a click would make, in the game's shapes
  (deck, block, an arch's opening, the tube), only the faces turned to the
  lens's eye. The overlay is blended over the road (premultiplied alpha).
- Clicks pick the cell under the pointer: the top of raised blocks first, the
  nearest row first, so a wall is picked rather than the deck behind it. Paint,
  fill, erase, pick and select work as in 2D.
- The lens shows about eight rows ahead and two behind; the cursor is kept in
  its near part, where cells are large.

`EditorView` does the projection and picking (`to_screen3d`, `cell_at3d`,
`draw_overlay3d`) with the recovered projection in `product_presentation`;
the shell renders the road into `view3d_rect()` and draws the overlay over it.

### Controls

| Input | Action | editor.c |
|---|---|---|
| Arrows | Move the cursor (Up = forward). Shift extends the selection; Ctrl moves 10 rows. | arrows |
| PgUp / PgDn, Home / End | Move a screen; go to row 0 or to the stage end | Home/End |
| `1`–`6` | Structure: slab, tunnel, wall, arch, 2×wall, 2×arch | same |
| `space a e s d f g h r q w j t k l ;` | Deck colour 0–15 (`q w e r t` are the special surfaces) | same |
| Shift + those keys | Top colour 1–15; Shift+Space clears the top | same (uppercase) |
| `+` / `-`, `[` / `]`, `{` / `}` | Gravity, fuel, oxygen ±1, kept within 4..20, 1..1000 and 1..800 | same |
| Ctrl / Alt + R, G, B | −1 / +1 on that channel of the palette entry under the cursor, wrapping at 6 bits | same |
| `*`, `/` | Default palette; restore the palette as loaded | same |
| Ins / Del | Insert blank rows / delete rows (the selection's rows, or 1) | Ins / Del |
| Backspace | Clear the target cells | — |
| Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z | Undo, redo | — |
| Ctrl+C, X, V (Shift+V transparent), D | Copy, cut, paste at the cursor, duplicate rows | — |
| Ctrl+A, Ctrl+F | Select every row; fill the target with the brush | — |
| Enter / F5 | Playtest from row 0 (Shift: from the cursor row) | Enter |
| F6 | Turn the live 3D preview on or off | — |
| F7 / 3D EDIT | Switch between top-down and 3D editing | — |
| F1 / F2 / F3 / F4 | Structures / grid / surface glyphs / row numbers | F1 (buildings) |
| F8 | Go to the next validation issue | — |
| F10, Ctrl+S | Save the map into its pack | F10 |
| Alt+PgUp / Alt+PgDn | Previous / next map of the pack (unsaved edits are kept until you save or leave) | — |
| `b m u i x`, Tab | Paint / select / fill / pick / erase tool, cycle tools | — |
| `z`, Shift+`z`, `c` | Zoom in, zoom out, center on the cursor | — |
| Esc | Clear the selection, or quit | Esc |
| Left mouse | Use the tool. Paint and erase strokes are one undo step; painting past the end grows the road. | — |
| Right mouse / middle drag / wheel / Ctrl+wheel | Pick a brush from a cell / pan / scroll / zoom | — |

Keys arrive as `EditorInput::Key::Char` with the **unshifted** ASCII of the
key plus modifier flags: Shift+`=` means `+`, Shift+`[` means `{`. Text input
(`Kind::Text`) is used only while a text field is open.

### Touch

After a finger (`EditorView::set_touch`, the shell passes the 48 dp target in
canvas pixels) the editor has a layout of its own
(`editor_view_touch.cpp`), where every key's work is on a button and no key
names are shown:

| Where | What |
|---|---|
| Top bar | BACK (quit, asking about unsaved changes), `<` `>` previous / next map, the map's name (a tap renames it), UNDO, REDO, 3D VIEW, PLAY, PLAY HERE (from the cursor row), SAVE |
| Left | The five tools and zoom `-` / `+` |
| Grid | One finger uses the tool; two fingers scroll, and pinch zooms |
| Right panel | Pages BRUSH (structures, deck and top colours, surfaces), LEVEL (name, gravity / fuel / oxygen with `-` `+` or a tapped value, background, what the grid shows) and COLOURS (the palette and its R, G, B). A finger scrolls the page; a tap that did not move is a press. A colour bar follows the finger at once. |
| Status strip | The road check; a tap goes to the next problem |
| Bottom bar | SELECT ALL / DESELECT, COPY, CUT, PASTE, DUPLICATE, INSERT ROWS, DELETE ROWS, CLEAR |
| Typing | A name or value being typed shows at the top with DONE, above an on-screen keyboard |

When a second finger lands while the first is drawing, the touch layer
reports a cancel (`EditorInput::Kind::PointerCancel`): the stroke is dropped
with `EditorDocument::cancel_group()`, leaving no cells and no undo step.
There is no live preview pane in this layout; 3D VIEW edits in the game's
view instead. Android's back key works as Esc. The background chooser opened
from LEVEL is a list a finger taps and scrolls.

### Shell integration

```cpp
EditorView view(EditorDocument::load_ro(path));   // or import_from_archive(...), or EditorDocument()
view.document().protect_path(distribution_dir);   // for each library distribution
view.layout(w, h);                                 // once, before the first input
// each frame:
EditorCommand cmd = view.handle(input);            // for each event
view.draw(canvas, seconds);                        // then present canvas.pixels()
if (view.preview_active()) render_3d_into(view.preview_rect(), view.focus_row(), view.focus_lane());
```

How to handle each command:

| `EditorCommand::Kind` | What the shell does |
|---|---|
| `Playtest` | Play the document's road from `cmd.row` as a one-map pack |
| `Preview3D` | Turn the preview on or off with `view.set_preview_active(...)` |
| `Save` | Put `document().road()` into the pack and call `Pack::save_map`, then `document().mark_clean()` |
| `Background` | Open the background chooser for the map (CHANGE in the level settings) and store the choice in the map's look |
| `Quit` | With unsaved changes, ask Save / Discard / Cancel |
| `PreviousMap`, `NextMap` | Open the pack's map before / after this one (touch arrows) |

The shell edits one map of one of the player's own packs at a time. Original
games are never edited: their roads are copied into a pack first.

Report results with `view.set_status(message, error)`.

## Compatibility rules (original DOS game)

`EditorDocument::validate()` and `Pack::validate()` report these problems.
Maps marked Definitive-only skip the warnings.

**Warnings:**

- **more than 500 rows**: `convroad.c` uses a `Road_Dat[500*7]` buffer;
- gravity, fuel or oxygen outside the original editor's bounds (4..20,
  1..1000, 1..800);
- a tunnel with a top colour, which `norm_road` clears when packing;
- trailing empty rows, which the original editor's save leaves out;
- no deck under the start position (row 3, lane 4);

**Errors:**

- structure 6..15 or any of bits 12..15 set (convroad strips these and the
  engine rejects them);
- more than 4681 rows (the 16-bit decoded length);
- a road record or archive larger than 64 KiB;
- palette values above 63.

Exported roads are normalized the way `norm_road` does. Shipped roads are
already normalized, so re-exporting an untouched road gives back the same
road.

## Tests

| Test | Label | What it covers |
|---|---|---|
| `editor_document_test` | unit | All 65536 words round-trip; editor.c key masks; surface and height tables against `process_slab` and `roof_for_type`; `ray_trace` against `jaan_1.ro`; insert, delete, copy, cut, paste, duplicate, fill; stroke merging; history limit; dirty tracking; validation; file I/O and the write protections |
| `editor_view_test` | unit | Drawing at 7 canvas sizes; drag paint is one step; original keys; selection; rows; clipboard; every command; fill, pick and erase tools; wheel and zoom; painting past the end |
| `editor_ro_roundtrip_test` | unit | Every historical road source (`*.ro`) round-trips byte for byte, survives edits plus undo, and is protected from overwriting. The sources are read from `external/skyroads2x/skyroads/roads`, a git-ignored reference copy; without it the test skips (exit 77) |
| `editor_archive_roundtrip_test` | assets | Every road of `ROADS.LZS`: semantic round trip; palette roles match the GPU scene; a random 40-edit session, then undo all equals the original, redo all equals the edited road, and the road repacks |
| `pack_test` | assets | Packs made from edited roads of a copied base game: the map list (ids, move, duplicate, remove), folder and ZIP round trips, saving one map, a save that cannot finish, and `GameLibrary::scan` binding own packs (editable) and shared packs (read-only) to a base game: the edition they were made with, another installed game when that one is missing, and no game at all (listed, not playable) |

## What maps to editor.c

| editor.c | Definitive |
|---|---|
| `Road_Dat[MAX_STAGE_LEN][7]` | `RoadDocument::rows` (grows as needed, up to 4681 rows) |
| `stage_len()` | `EditorDocument::stage_length()` |
| `save_stage()` (raw .RO, overwrites without a backup) | `save_ro()`: atomic, refuses protected targets |
| commented-out ROADS.LZS repack | `archive_with()` / `export_to_archive()` (plus `norm_road`) |
| `ray_trace()`, `shade()` | `ray_trace_palette()`, `derive_shades_from()` |
| `fixed_colors` | `is_special_colour()` / `special_surface_catalog()` |
| `col` under the cursor (68 / 61 / C) | `editable_palette_entry()` |
| `pcolorkeys` / `rcolorkeys` / `elementkeys` | `slab_colour_for_key` / `roof_colour_for_key` / `structure_catalog()` |
| legend text ("supplies", "speed +", "2*wall", …) | `special_surface_catalog()` / `structure_catalog()` labels |
| Ins / Del (overlapping memcpy) | `insert_rows` / `delete_rows` (memmove semantics) |
| `bound(gravity,4,20)` and friends | `kEditor*Min/Max`, used to clamp nudges and as validation warnings |
| F1 buildings toggle | `show_structures` (F1) |
| Enter: playtest | `EditorCommand::Playtest` |
| Ctrl-D DOS shell, `get_palette` BIOS palette | not carried over (`*` loads the editor's own default palette) |
