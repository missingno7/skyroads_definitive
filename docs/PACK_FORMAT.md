# Map pack format

A pack is a folder or a ZIP archive with a flat set of files (names are matched
case-insensitively):

| file | |
|---|---|
| `PACK.JSON` | the manifest (below) |
| `TITLE.PNG` | optional title image, shown on the pack's card |
| `M0001.RO`, `M0002.RO`, ... | one road per map in the original editor's `.RO` format, named by the map's id |
| `M0001BG.PNG`, ... | a map's own background picture (any size; named by `look.image`) |

Your own packs live in `<user data>/packs/<name>/` and can be edited. Packs
found in a library folder (a folder or a ZIP) are read-only; "Edit a copy"
makes them yours. Any pack whose folder or ZIP holds only it can be deleted
(its menu, or Del on its card): on Windows it goes to the Recycle Bin.
Records and replays of a deleted pack are kept, should it come back. A pack plays on its base game's art, sounds and rules, which
must be in the library; its maps are played in order through the native road
loop.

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

| field | required | meaning |
|---|---|---|
| `format` | yes | `skyroads-pack/1`; a newer version is refused as made by a newer version (docs/FORMATS.md) |
| `written_by` | no | the build that wrote the file |
| `requires` | no | features the pack needs; a version that does not know one refuses the pack instead of playing it wrongly. Written from the maps: `definitive-limits` when a map is `definitive_only` |
| `id` | yes | stable identity (16 hex digits); keys the pack's stats and runs |
| `name` | yes | shown in the library |
| `author`, `description`, `version` | no | details |
| `base_edition` | no (default `classic-en`) | the edition the pack was made with. Every release runs the same game, so when that edition is not in the library another one plays the pack (a full release first, then a demo, then the beta), and the pack's card says which |
| `base_content_id` | no | an exact base data set, preferred when present |
| `maps[].id` | yes | up to 8 characters, unique; the road is `<id>.RO` unless `file` names another |
| `maps[].file` | no (default `<id>.RO`) | the map's road file. Only the `.RO` format is known today; another extension is a later version's road format and is refused |
| `maps[].name` | no | shown in the map list |
| `maps[].section` | no | a heading shown before this map |
| `maps[].look.world` | no (default 0) | 0..9: the original world whose background the map uses (and the world slot its own picture takes) |
| `maps[].look.game` | no | edition profile id of another installed game whose world is used; empty = the base game |
| `maps[].look.image` | no | a PNG in the pack used as the map's background instead of a world |
| `maps[].definitive_only` | no | the map may exceed the original game's limits |

Unknown keys are kept when the pack is saved: at the top level, in a map's
entry and in its `look`.

## Backgrounds

A map is drawn with its base game's art, with one world swapped when its look
asks for it:

- **a world** (`look.world`, of `look.game` or else of `base_edition`): the
  picture that world has in that edition. Editions keep the same pictures in
  other slots (the French release and the Xmas Special reuse and reorder the
  1993 worlds), so the picture is taken from whichever installed game has
  it. When none has it, the base game's world of that number stands in, and
  the map's details name the edition with the real one;
- **own picture** (`look.image`): the PNG is cover-cropped to the 320x138
  world area (shown 1.2 times taller, as on VGA), reduced to 113 colours in
  the world's palette band (median cut, light error diffusion) and drawn
  exactly like an original world, so it works the same in faithful and
  enhanced presentation and with every widescreen background mode.

`world_from_image` (`src/render/faithful/world_picture.hpp`) does the
conversion; `png_test` checks it.

## Older campaign packages

`CAMPAIGN.JSON` (`skyroads-campaign/1`) packages are read as packs: their
roads (`roads` list of `.RO` files, or a packed `ROADS.LZS`) become maps named
"Road N" with the world of their old position, and the pack id is derived from
the campaign's name. Saving one of your converted packs writes `PACK.JSON` and
removes `CAMPAIGN.JSON`.
