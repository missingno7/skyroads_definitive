# SkyRoads Definitive's own files

The files SkyRoads Definitive writes, and the one rule they all follow so
that files from today keep working in later versions, and files from later
versions are never damaged by today's.

The original game's formats (`.RO` roads, `ROADS.LZS`, `SKYROADS.CFG`) are
fixed by the original tools and are not covered here.

## The rule

- **Every file names its format and version.** JSON files carry a
  `"format": "name/N"` tag; binary files a magic and a version number.
- **The version goes up only for a change an older reader would get
  wrong.** Additions an older reader can safely ignore (a new key, a new
  optional chunk) keep the version.
- **A newer version is refused, and never written over.** A reader meeting
  a version above its own says the file "was made by a newer version of
  SkyRoads Definitive" instead of guessing; files it would otherwise
  rewrite (settings, stats) are then left as they are.
- **Unknown keys survive.** A JSON file written again keeps the keys this
  version does not know, so a newer version's additions are not lost when
  an older one saves.
- **The writer is recorded.** JSON files carry `"written_by":
  "SkyRoads Definitive 0.1.0"`, run files the engine string, for any later
  migration.
- **Samples are kept.** `tests/data/formats/` holds a file of each format
  as written; `formats_test` checks that they keep loading unchanged. They
  are rewritten (`formats_test DATA OUT --write`) only together with a
  deliberate format change.

`src/core/file_format.hpp` implements the shared parts.

## The files

| file | where | format |
|---|---|---|
| `settings.json` | user data folder | `skyroads-definitive-settings/1` |
| `PACK.JSON` | each pack | `skyroads-pack/1` (docs/PACK_FORMAT.md) |
| `stats.json` | `installations/<id>/`, `pack-data/<id>/` | `skyroads-road-stats/1` |
| `info.json` | `installations/<id>/`, `pack-data/<id>/` | `skyroads-installation-info/1` (rewritten at every scan; informational) |
| `*.srrun` | `.../replays/best`, `recent`, `saved` | run file, version 1 |

### Runs (`.srrun`)

Binary, little-endian: the magic `SRRUN 1A 0D 0A`, a u32 version, then
chunks (a 4-byte id, a u32 length, the payload), the last one `CRC ` over
everything before it. `src/game/replay.hpp` describes every chunk.

- **Chunk ids and must-understand.** A chunk this version does not know is
  skipped when its id starts with a lower-case letter (optional data: seek
  snapshots, statistics) and refuses the file when it starts with an
  upper-case letter (anything that changes how the run plays or reads: a
  practice start row, say). New chunks choose their case by that rule.
- **HEAD fields are only appended**, and a reader takes those it knows. The
  ones added after the first runs were written get defaults: Sound Blaster
  with the sound on, gameplay rules 1, no pack id.
- **Gameplay rules version** (`kGameplayRulesVersion`). It goes up with any
  change to gameplay that would make a recorded run play differently: a
  physics fix, another edition's rules. A run of other rules is then
  replayed by those rules or reported, never shown as desynchronised.
- **Identity.** A run plays only on the exact road it was recorded on (the
  road digest); a pack map's run also names its pack (pack id) and map id.

### Road statistics (`stats.json`)

Records are keyed by road ("1".."30") or pack map id, and keep the digest
of the road they were made on: a pack map edited since is another road, so
its old record does not count, and its first finish starts a new one.

### Settings (`settings.json`)

Each setting is read on its own: one missing or not understood keeps its
default, so files from older and newer versions both load.

## Preparing for later additions

Additions that need no new version (new optional keys or chunks):
per-map music, par or medal times, difficulty, per-map author and
description, more statistics, key bindings.

Additions that need the mechanisms above:

- **Bigger or different roads.** The `.RO` format holds 7 lanes and about
  4,600 rows. A new road format would be a map's `"file"` with another
  extension; packs using it say so in `"requires"`, so older versions
  refuse them instead of misreading them.
- **Content beyond an older engine** (new block types, custom sounds): a
  new name in the pack's `"requires"`.
- **Changed gameplay**: the gameplay rules version.
- **Runs that start differently** (practice from a row, other fuel): an
  upper-case run chunk.
