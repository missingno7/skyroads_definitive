# Map pack format

A pack is a folder or a ZIP archive with a flat set of files (names are matched
case-insensitively):

| file | |
|---|---|
| `PACK.JSON` | the manifest (below) |
| `TITLE.PNG` | optional title image, shown on the pack's card |
| `M0001.RO`, `M0002.RO`, ... | one road per map in the original editor's `.RO` format, named by the map's id |
| other `.PNG` | custom backgrounds named by maps (reserved; see below) |

Your own packs live in `<user data>/packs/<name>/` and can be edited. Packs
found in a library folder (a folder or a ZIP) are read-only; "Edit a copy"
makes them yours. A pack plays on its base game's art, sounds and rules, which
must be in the library; its maps are played in order through the native road
loop.

## PACK.JSON (`skyroads-pack/1`)

```json
{
  "format": "skyroads-pack/1",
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
| `format` | yes | `skyroads-pack/1` |
| `id` | yes | stable identity (16 hex digits); keys the pack's stats and runs |
| `name` | yes | shown in the library |
| `author`, `description`, `version` | no | details |
| `base_edition` | no (default `classic-en`) | the edition profile whose art and sounds the pack uses |
| `base_content_id` | no | an exact base data set, preferred when present |
| `maps[].id` | yes | up to 8 characters, unique; the road is `<id>.RO` |
| `maps[].name` | no | shown in the map list |
| `maps[].section` | no | a heading shown before this map |
| `maps[].look.world` | no (default 0) | 0..9: the original world whose background the map uses |
| `maps[].look.game`, `maps[].look.image` | no | reserved: a world from another installed game, or a custom background picture |
| `maps[].definitive_only` | no | the map may exceed the original game's limits |

Unknown keys are kept when the pack is saved.

## Older campaign packages

`CAMPAIGN.JSON` (`skyroads-campaign/1`) packages are read as packs: their
roads (`roads` list of `.RO` files, or a packed `ROADS.LZS`) become maps named
"Road N" with the world of their old position, and the pack id is derived from
the campaign's name. Saving one of your converted packs writes `PACK.JSON` and
removes `CAMPAIGN.JSON`.
