# Campaign packages

A campaign is a directory or ZIP archive placed anywhere in a library folder.
It contains `CAMPAIGN.JSON` (any case) plus its own files. It always builds on
an original edition the user owns; the engine mounts the base read-only and
layers the campaign files over it. Files a campaign does not provide come only
from its declared base edition, never from another edition.

## CAMPAIGN.JSON (`skyroads-campaign/1`)

```json
{
  "format": "skyroads-campaign/1",
  "name": "Neon Nights",
  "author": "someone",
  "description": "Thirty new roads.",
  "version": "1.0",
  "base_edition": "classic-en",
  "base_content_id": "optional exact sha256 content id of the base data set",
  "roads": ["ROAD01.RO", "ROAD02.RO"],
  "preview": "PREVIEW.LZS",
  "preview_road": 1
}
```

| field | required | meaning |
|---|---|---|
| `format` | yes | must be `skyroads-campaign/1` |
| `name` | yes | title shown in the library |
| `author`, `description`, `version` | no | metadata |
| `base_edition` | yes (default `classic-en`) | `EditionProfile` id the campaign needs (`skyroads-tool library` lists ids) |
| `base_content_id` | no | pins one exact data set; otherwise any installation of `base_edition` is used |
| `roads` | no | editor-format `.RO` files, in play order, replacing playable roads 1..N of the base; the engine packs them into a `ROADS.LZS` at mount time |
| `preview`, `preview_road` | no | launcher artwork; without it the launcher renders the title screen |

Any original-format game file in the package (`ROADS.LZS`, `WORLD3.LZS`,
`MUZAX.LZS`, …) overrides the base file of the same name. A packaged
`ROADS.LZS` and a `roads` list may both be present; the list wins.

Progress for a campaign is stored separately from its base, keyed by the
campaign's content identity (renaming or moving the package keeps it).

## Compatibility with the original game

A campaign whose roads all pass `validate_road` without warnings and whose
packed `ROADS.LZS` stays under 64 KiB can be copied into an original DOS
installation (`ROADS.LZS` only). Roads longer than 500 rows, or packages that
override graphics, are playable in SkyRoads Definitive only.
