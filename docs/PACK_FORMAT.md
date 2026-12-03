# Map pack format

A pack is a folder or a ZIP archive holding a flat set of files. In a ZIP
the files sit together at the root or in any one directory of it. Names are
matched case-insensitively. `src/editions/pack.hpp` implements the format;
the rules for versions and for writing are in [FORMATS.md](FORMATS.md).

| File | |
|---|---|
| `PACK.JSON` | the manifest (below); its presence makes the folder a pack |
| `TITLE.PNG` | optional title image, shown on the pack's card |
| `M0001.RO`, `M0002.RO`, ... | one road per map in the original editor's `.RO` format, named by the map's id |
| `M0001BG.PNG`, ... | a map's own background picture, any size, named by `look.image` |

## Where packs are found

| Place | |
|---|---|
| `<user data>/packs/<folder>/` | the player's own packs: editable |
| a library folder, as a folder or a ZIP, up to four levels deep | read-only; "Edit a copy" in the launcher makes an own pack of it |

Statistics and replays of a pack are kept in `<user data>/pack-data/<id>/`,
not in the pack.

## PACK.JSON (`skyroads-pack/1`)

```json
{
  "format": "skyroads-pack/1",
  "written_by": "SkyRoads Definitive 0.1.0",
  "requires": ["definitive-limits"],
  "id": "3f6c1e0a9b2d4c57",
  "name": "Neon Nights",
  "author": "someone",
  "description": "Short and fast.",
  "version": "1.0",
  "base_edition": "classic-en",
  "maps": [
    {"id": "M0001", "name": "Warm-up", "look": {"world": 0}},
    {"id": "M0002", "name": "The Gap", "section": "Hard", "look": {"world": 4}, "definitive_only": true}
  ]
}
```

| Field | Required | Meaning |
|---|---|---|
| `format` | yes | `skyroads-pack/1`; a higher number is refused as made by a newer version |
| `written_by` | no | the build that wrote the file |
| `requires` | no | features the pack needs; a pack that names one this version does not know is refused. Known: `definitive-limits`. Written from the maps: present when a map is `definitive_only` |
| `id` | yes | stable identity (a new pack gets 16 random hex digits); keys the pack's statistics and runs. 1 to 64 plain characters (below) |
| `name` | yes | shown in the library |
| `author`, `description` | no | details |
| `version` | no (default `1.0`) | the pack's own version, free text |
| `base_edition` | no (default `classic-en`) | profile id of the edition the pack was made with (`src/editions/edition.cpp`) |
| `base_content_id` | no | content id of an exact base data set, preferred when installed |
| `maps[].id` | yes | 1 to 8 plain characters, unique in the pack; keys the map's statistics and runs |
| `maps[].file` | no (default `<id>.RO`) | the map's road file, a plain name. Only `.RO` is known; another extension is refused as made by a newer version |
| `maps[].name` | no (default: the id) | shown in the map list |
| `maps[].section` | no | a heading shown before this map |
| `maps[].look.world` | no (default 0) | 0..9: the world whose background the map uses; a value outside is clamped |
| `maps[].look.game` | no | profile id of the edition whose world is meant; empty = `base_edition` |
| `maps[].look.image` | no | a PNG in the pack (a plain name ending `.PNG`), used as the background instead of a world |
| `maps[].definitive_only` | no | the map may exceed the original game's limits; its limit warnings are not reported |

Reading:

- Ids and file names become file and folder names, so they are **plain**:
  letters, digits, `_` and `-` (a file name may also have spaces inside, and
  at most 32 characters before its extension), and not a DOS device name
  (`CON`, `NUL`, `COM1`, ...). A pack with any other id or name is refused.
- `maps[].id`, `maps[].file` and `look.image` are upper-cased.
- `maps` must be a list.
- Every map's road file must be present and parse as `.RO`.
- Unknown keys are kept when the pack is saved: at the top level, in a
  map's entry and in its `look`.

## Base game

A pack brings maps only; the ship, dashboard, sounds, music and game rules
come from an installed game. Every release runs the same game code
([accuracy/editions.md](accuracy/editions.md) §4.1), so any playable game in
the library can play any pack. The one with the highest score is used
(`GameLibrary::resolve_packs` in `src/editions/library.cpp`):

| Installed game | Score |
|---|---|
| its content id equals `base_content_id` | 10000 |
| its profile id equals `base_edition` | 5000 |
| another full release (classic or Xmas Special) | 300 |
| a demo | 100 |
| the Cosmonaut 2 beta | 50 |
| an unknown version | 10 |
| ... of the same family as `base_edition` | +50 |
| ... in the same language as `base_edition` | +20 |
| ... whose gameplay is oracle-verified | +5 |

Below 5000 the pack's page says which game plays it. With no playable game
in the library the pack is listed and cannot be played.

## Backgrounds

A map is drawn with its base game's art, with one world swapped when its
look asks for it:

- **A world** (`look.world` of `look.game`, else of `base_edition`): the
  picture that world has in that edition. Editions keep the same pictures in
  other slots (`world_picture` in `src/editions/edition.hpp`), so the picture
  is taken from whichever installed game has it. When none has it, the base
  game's world of that number stands in.
- **Own picture** (`look.image`): the PNG is centre-cropped to cover the
  320x138 world area (shown 1.2 times taller, as on VGA), reduced to 113
  colours of the world's palette band (median cut, light error diffusion)
  and drawn exactly like an original world, in both presentations.
  `world_from_image` (`src/render/faithful/world_picture.hpp`) does the
  conversion; `png_test` checks it.

## Saving and exporting

| Operation | What is written |
|---|---|
| `Pack::save(folder)` | every road and picture first, `PACK.JSON` last; then the roads and pictures the folder's previous `PACK.JSON` named and the pack no longer has are removed. Other files in the folder are left alone |
| `Pack::save_map(folder, i)` | one map's road, then `PACK.JSON` (the editor's Save) |
| `Pack::export_zip(file)` | a ZIP with the files at its root, stored (not compressed) |
| `Pack::dos_roads_archive(base)` | a `ROADS.LZS` for the original game: at most 30 maps, within the original's limits, its own worlds only, at most 64 KiB |

A save is refused for a pack with a validation error, into a folder that
holds original game data (`looks_like_distribution`), and into a folder
whose `PACK.JSON` is of a newer format version.
