# SkyRoads Definitive's own files

The files SkyRoads Definitive writes, where they are, and the rules they all
follow. The original game's formats (`.RO` roads, `ROADS.LZS`,
`SKYROADS.CFG`) are fixed by the original tools and are not specified here;
`src/assets/road_format.hpp` describes the two road formats.

## Rules

Versioning (`src/core/file_format.hpp`):

- **Every file names its format and version.** JSON files carry a
  `"format": "name/N"` tag, binary files a magic and a version number.
- **The version goes up only for a change an older reader would get wrong.**
  Additions an older reader can ignore (a key, an optional chunk) keep it.
- **A newer version is refused.** The reader reports that the file "was made
  by a newer version of SkyRoads Definitive" instead of guessing.
- **Unknown keys survive.** A JSON file written again keeps the keys this
  version does not know.
- **The writer is recorded**: `"written_by": "SkyRoads Definitive <version>"`
  in JSON files, the same string as `engine` in run files.

Reading files from anywhere (a shared pack, a file damaged by a crash):

- **JSON** (`src/core/json.hpp`) is read strictly: the JSON grammar only,
  well-formed UTF-8 without NUL or raw control characters, at most 64
  levels of nesting and 16 MiB of text. A byte order mark is skipped. A key
  given twice keeps its first place and its last value.
- **ZIP archives** (`src/assets/asset_provider.hpp`): at most 256 MiB, an
  entry at most 64 MiB, stored or deflated. Encrypted entries and ZIP64
  archives are refused by name. An entry never unpacks to more than it
  declares, and its CRC is checked.
- **PNG pictures** (`src/core/png.hpp`): at most 8192 on a side and
  4096x4096 pixels in all, not interlaced; chunk CRCs and the picture
  data's own checksum are checked.

Writing (`src/core/file_io.hpp`), for every file below and `SKYROADS.CFG`:

- **A write replaces the file in one step.** The bytes go to `<name>.tmp`
  beside it, are flushed, and the temporary is renamed over the file. When a
  step fails, the file that was there is unchanged and the temporary removed.
- **A damaged file is moved aside** to `<name>.corrupt` (replacing an earlier
  one) before a fresh file takes its place.
- **A file of a newer version, or one that exists but cannot be read, is
  never written over.**

Samples of each format as written are kept in `tests/data/formats/`;
`formats_test` checks that they keep loading unchanged and are written again
byte for byte. `formats_test DATA OUT --write` rewrites them, for a
deliberate format change only.

## Where the files are

`<user data>` is the folder SDL names for the application
(`%APPDATA%\SkyRoadsDefinitive\SkyRoads` on Windows), or the one given with
`--data`. Nothing is written into a game distribution.

| Path under `<user data>` | Format |
|---|---|
| `settings.json` | `skyroads-definitive-settings/1` |
| `packs/<folder>/` | one map pack each, `skyroads-pack/1` ([PACK_FORMAT.md](PACK_FORMAT.md)) |
| `installations/<key>/` | data of one game; `<key>` is the first 16 characters of its content id |
| `pack-data/<key>/` | data of one pack; `<key>` is the pack's id |
| `.../info.json` | `skyroads-installation-info/1` |
| `.../stats.json` | `skyroads-road-stats/1` |
| `.../SKYROADS.CFG` | the original's format: progress and its settings screen |
| `.../replays/best/<slot>-<road digest>.srrun` | the fastest finish of a road version |
| `.../replays/recent/<slot>-<YYYYMMDD-HHMMSS>.srrun` | the last 5 finished or crashed runs of a road |
| `.../replays/saved/<name> <YYYY-MM-DD HH-MM-SS>.srrun` | runs kept by the player; never written over |

`<slot>` is `ROAD07` for road 7 of a game and the map id (`M0003`) for a pack
map. The road digest is 16 hex digits. `<name>` is `Road 07` or the map id
until the player renames the file. A name already taken gets ` (2)`, ` (3)`,
... (`src/runtime/run_library.hpp`).

A game's content id is the SHA-256 over the names and hashes of its data
files (`.LZS`, `.SND`, `.DAT`, `.REC`), so a moved, renamed, re-zipped or
data-only copy keeps its data folder.

## Settings (`settings.json`)

`src/app/settings.hpp`. Each key is read on its own: one that is missing or
not understood keeps its default.

| Key | Values | Default |
|---|---|---|
| `fullscreen` | bool | `false` |
| `display` | `"3d"`, `"faithful"` | `"3d"` |
| `pixel_shape` | `"vga"`, `"square"` | `"vga"` |
| `widescreen` | bool | `true` |
| `wide_background` | `"mirror"`, `"fill"`, `"stretch"`, `"black"` | `"fill"` |
| `smooth_motion` | bool | `true` |
| `frame_limit` | `"display"`, `"60"`, `"120"`, `"144"`, `"165"`, `"240"`, `"unlimited"` | `"display"` |
| `crt` | 0 off, 1 light, 2 strong | 0 |
| `show_frame_rate` | bool | `false` |
| `ghost` | bool | `true` |
| `run_timer` | bool | `true` |
| `stereo` | bool | `true` |
| `mute` | bool | `false` |
| `sound_effects` | `"sound-blaster"`, `"pc-speaker"` | `"sound-blaster"` |
| `music_volume`, `sound_volume` | 0..100 | 100 |

## Road statistics (`stats.json`)

`src/runtime/road_stats.hpp`.

| Key | Meaning |
|---|---|
| `tick_rate_hz` | 36.0043 (1193182 / 6628 / 5): the unit of the tick counts |
| `roads` | object keyed by road (`"1"`..`"30"`) or pack map id (`"M0003"`) |
| `roads.<key>.attempts` | runs counted |
| `roads.<key>.completions` | runs that reached the road end |
| `roads.<key>.best_ticks` | fastest finish in ticks; 0 = never finished |
| `roads.<key>.last_ticks` | the latest finish in ticks |
| `roads.<key>.road_digest` | 16 hex digits: the road the record is for; absent = not known |

A record with a digest counts only for that road: a pack map edited since is
another road, and its next run starts a new record. Roads with no attempts
are not written.

## Installation info (`info.json`)

Keys `id`, `title`, `subtitle`, `last_source`. It says whose folder this is,
for a person looking at it; nothing reads it. It is written when its content
changes.

## Runs (`.srrun`)

`src/runtime/replay.hpp`. Binary, little-endian. A string is a varint length
(7 bits per byte, low group first) and that many bytes.

```
magic    53 52 52 55 4E 1A 0D 0A      "SRRUN" 1A 0D 0A
version  u32                          1
chunks   id (4 bytes), u32 payload length, payload
```

| Chunk | Required | Payload |
|---|---|---|
| `HEAD` | yes | see below |
| `INPT` | yes | u32 tick count; then, if not 0, u16 first game clock and runs of (varint count, u8 controls, varint zigzag clock delta) |
| `CHKP` | no | u32 interval (36), u32 count, count × u64 state hash, one after every 36 ticks |
| `RSLT` | yes | u8 exit (0 completed, 1 crashed, 2 aborted), u16 crash type, u32 ticks to the road end (0 unless completed), u16 fuel, u16 oxygen, u64 final state hash |
| `CRC ` | yes, last | u32 CRC-32 of every byte before this chunk |

`HEAD`, in order. Fields are only ever appended; a reader takes those it
knows, and a file that ends before a field gets its default.

| Field | Type | Default when absent |
|---|---|---|
| road | u32: road 1..30 of a game, or the map's position in its pack | |
| road digest | u64: FNV-1a 64 of gravity, fuel, oxygen and every cell | |
| adjust jumps | u8 | |
| recorded at | u64: seconds since the Unix epoch, UTC | |
| state-hash version | u16 | |
| engine | string: the build that recorded it | |
| content id | string: the game's content id | |
| player | string | |
| pack map id | string | empty: a game road |
| sound | u8: bit 0 PC speaker (else Sound Blaster), bit 1 sound off; above 3 is refused | Sound Blaster, sound on |
| gameplay rules version | u16 | 1 |
| pack id | string | empty: a game road |

Controls are one byte: bit 0 up, 1 down, 2 left, 3 right, 4 jump. A run of
`INPT` is that many ticks with the same controls and the same clock delta
from the tick before; the first tick's delta is 0.

Reading:

- A file that does not start with the magic is not a run file. Version 2 or
  higher is refused as made by a newer version.
- **Unknown chunks.** One whose id starts with a lower-case letter is
  optional and skipped. One that starts with an upper-case letter changes
  how the run plays or reads, and the file is refused as made by a newer
  version.
- `HEAD`, `INPT`, `RSLT` and `CRC ` must all be present. A CRC mismatch, a
  `CHKP` interval other than 36, more than 1,000,000 ticks (`kRunMaxTicks`)
  and any data after `CRC ` are refused.
- A gameplay rules version above this build's (`kGameplayRulesVersion`) is
  refused as made by a newer version. The version goes up with any change
  to gameplay that would make a recorded run play differently.

Playing (`check_run`): a run plays only on the exact road it was recorded on
(the road digest), with the same state-hash version and rules version, and
only when re-simulating it reproduces every checkpoint, the result and the
final state. A run that fails this stays on disk and is not shown as a
replay or ghost.

The sound device is part of a run because it decides which bounces start a
sound, which gameplay reads back (`src/game/gameplay_sound.hpp`).

## Room for later additions

| Addition | Mechanism |
|---|---|
| Data an older version can ignore | a new JSON key or a lower-case run chunk; no version change |
| A road format beyond `.RO` (7 lanes; the engine takes at most 4681 rows) | a map's `"file"` with another extension, refused by versions that do not know it |
| Content an older engine cannot play | a new name in a pack's `"requires"` |
| Changed gameplay | the gameplay rules version |
| Runs that start differently | an upper-case run chunk |
