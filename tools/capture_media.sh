#!/usr/bin/env bash
# The README's pictures and gameplay clip, taken from the built game.
#
#   tools/capture_media.sh <games-dir> [profile-dir]
#
# <games-dir> holds your SkyRoads distributions; it must contain
# `skyroads-english` (the recorded runs in docs/media/runs are of its roads).
# [profile-dir] is a user data folder to show in the library (finished roads,
# best times); without it the library is a fresh one. It is copied, never
# written to.
#
# Needs build/skyroads and build/skyroads-tool, and ffmpeg on PATH. Writes
# docs/media/*.png and docs/media/gameplay.gif. The game renders every frame
# itself at a fixed game time (--capture-frames), so the result does not
# depend on the machine's speed.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
games="$(cd "${1:?usage: tools/capture_media.sh <games-dir> [profile-dir]}" && pwd)"
profile="${2:-}"
exe="$root/build/skyroads"
tool="$root/build/skyroads-tool"
runs="$root/docs/media/runs"
out="$root/docs/media"
game="$games/skyroads-english"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

data="$work/data"
mkdir -p "$data"
if [ -n "$profile" ]; then
    for part in installations settings.json; do
        [ -e "$profile/$part" ] && cp -r "$profile/$part" "$data/"
    done
fi

# One frame of a replay, as a PNG.
still() { # name size mode run seconds
    "$exe" --data "$work/play" --no-audio --window-size "$2" "--$3" --game "$game" \
        --replay "$runs/$4" --replay-at "$5" --capture-seconds 0.01 \
        --capture-frames "$work/$1" > /dev/null 2>&1
    ffmpeg -v error -y -i "$work/$1/frame-00000.ppm" "$out/$1.png"
}

# A page of the interface, reached with keys, as a PNG.
page() { # name presents-to-wait args...
    local name="$1" wait="$2"
    shift 2
    "$exe" --data "$data" --no-audio --window-size 1600x900 --library "$games" \
        --capture-frame "$work/$name.ppm" --capture-after "$wait" "$@" > /dev/null 2>&1
    ffmpeg -v error -y -i "$work/$name.ppm" "$out/$name.png"
}

# The clip: road 2 in the 3D view, widescreen, raced against a faster run as
# the ghost. Rendered at 100 frames a second of game time and every third
# frame kept, which is a GIF's 3/100 s frame exactly.
"$exe" --data "$work/play" --no-audio --window-size 1280x720 --enhanced --game "$game" \
    --replay "$runs/road02.srrun" --ghost "$runs/road02-ghost.srrun" \
    --replay-at 2.5 --capture-seconds 10 --capture-fps 100 \
    --capture-frames "$work/clip" > /dev/null 2>&1
ffmpeg -v error -y -framerate 100 -i "$work/clip/frame-%05d.ppm" -vf \
    "select='not(mod(n,3))',setpts=N/(100/3)/TB,split[a][b];[a]palettegen=max_colors=256:stats_mode=diff[p];[b][p]paletteuse=dither=none:diff_mode=rectangle" \
    -r 100/3 "$out/gameplay.gif"

still enhanced 1600x900 enhanced road10.srrun 9.5
still faithful 1280x800 faithful road06.srrun 6.5

# A pack of three of the game's roads, for the editor.
"$tool" roads-export "$game" "$work/ro" > /dev/null
pack="$data/packs/night-shift"
mkdir -p "$pack"
cp "$work/ro/ROAD08.RO" "$pack/M0001.RO"
cp "$work/ro/ROAD10.RO" "$pack/M0002.RO"
cp "$work/ro/ROAD17.RO" "$pack/M0003.RO"
cat > "$pack/PACK.JSON" <<'EOF'
{
  "format": "skyroads-pack/1",
  "id": "5a17c0de5a17c0de",
  "name": "Night Shift",
  "author": "",
  "description": "",
  "version": "1.0",
  "base_edition": "classic-en",
  "maps": [
    {"id": "M0001", "name": "Blue Ridge", "look": {"world": 2}},
    {"id": "M0002", "name": "Stepping Stones", "look": {"world": 3}},
    {"id": "M0003", "name": "Long Haul", "look": {"world": 5}}
  ]
}
EOF

page library 300
page roads 500 --keys "-,-,Right,Return,Right"
page editor 300 --edit 5a17c0de5a17 --keys "-,PageUp"

ls -la "$out"/*.png "$out"/*.gif
