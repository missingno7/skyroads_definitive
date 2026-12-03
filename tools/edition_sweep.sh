#!/usr/bin/env bash
# Plays every edition in games/ briefly in both presentations and reports
# what happened: the original menus, road 1, a recorded run's replay, and
# the first start with no games at all.
#
#   tools/edition_sweep.sh [BUILD_DIR]     (Git Bash; default build/)
#
# Each run uses its own empty user data folder (--data), so nothing of
# yours is read or changed. Output (git-ignored, contains game pictures):
#   out/sweep/report.md           one line per run: exit, log problems
#   out/sweep/<edition>/*.png     the captured frames
#   out/sweep/contact.png         all frames on one sheet
set -uo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
build="${1:-$root/build}"
exe="$build/skyroads.exe"
verify="$build/skyroads-verify.exe"
out="$root/out/sweep"
rm -rf "$out"
mkdir -p "$out"
report="$out/report.md"
T=$(command -v timeout)

{
    echo "# Edition sweep"
    echo
    echo "$("$exe" --version)"
    echo
    echo "| edition | run | exit | seconds | log problems |"
    echo "|---|---|---|---|---|"
} > "$report"

# One run of the game: NAME DATA_DIR CAPTURE_FILE ARGS...
play() {
    local edition="$1" what="$2" data="$3" capture="$4"
    shift 4
    mkdir -p "$data"
    local start=$(date +%s)
    "$T" 120 "$exe" --data "$data" --no-audio --window-size 1280x800 --capture-frame "$capture" "$@" \
        > "$data/stdout.txt" 2>&1
    local code=$?
    local secs=$(( $(date +%s) - start ))
    local problems=""
    if [ -f "$data/skyroads.log" ]; then
        problems="$(grep -iE 'error|fail|exception|warning|can.t' "$data/skyroads.log" | grep -v 'no ghost for' |
                    head -3 | tr '\n' ' ' | sed 's/|/\\|/g')"
    fi
    [ -f "$capture" ] || problems="no frame captured. $problems"
    echo "| $edition | $what | $code | $secs | ${problems:-none} |" >> "$report"
}

for game in "$root"/games/*; do
    name="$(basename "$game")"
    [ "$name" = "README.md" ] && continue
    dir="$out/$name"
    mkdir -p "$dir"
    # A recorded run of road 1 for the replay (the verifier's cruise driver).
    run="$dir/road1.srrun"
    source_dir="$game"
    if [ -f "$game" ]; then
        # The recorder reads folders: a zipped game is unpacked for it (the
        # game itself still plays from the ZIP).
        source_dir="$(python - "$game" "$dir/unzipped" <<'PY'
import os, sys, zipfile
z = zipfile.ZipFile(sys.argv[1]); z.extractall(sys.argv[2])
for base, _, files in os.walk(sys.argv[2]):
    if any(f.upper() == 'ROADS.LZS' for f in files):
        print(base); break
PY
)"
    fi
    "$verify" record --game "$source_dir" --road 1 --pattern cruise --frames 720 --out "$run" > "$dir/record.txt" 2>&1 || true
    rm -rf "$dir/unzipped"
    for mode in faithful enhanced; do
        play "$name" "$mode: intro and menus" "$dir/data-$mode-menu" "$dir/$mode-menu.ppm" \
            --game "$game" --"$mode" --capture-after 3000
        play "$name" "$mode: road 1" "$dir/data-$mode-road" "$dir/$mode-road1.ppm" \
            --game "$game" --road 1 --"$mode" --capture-after 90
        if [ -f "$run" ]; then
            play "$name" "$mode: replay" "$dir/data-$mode-replay" "$dir/$mode-replay.ppm" \
                --game "$game" --replay "$run" --replay-at 6 --"$mode" --capture-after 20
        else
            echo "| $name | $mode: replay | - | - | no run recorded: $(tail -1 "$dir/record.txt" | sed 's/|/\\|/g') |" >> "$report"
        fi
    done
done

# The first start: no games next to the program or in the working folder.
empty="$out/first-start"
mkdir -p "$empty/cwd"
(cd "$empty/cwd" && play "(none)" "first start, empty library" "$empty/data" "$empty/launcher.ppm" \
    --capture-after 30)

python - "$out" <<'EOF'
import os, sys
from PIL import Image, ImageDraw
out = sys.argv[1]
frames = []
for base, _, files in sorted(os.walk(out)):
    for f in sorted(files):
        if f.endswith('.ppm'):
            p = os.path.join(base, f)
            im = Image.open(p).convert('RGB')
            im.save(p[:-4] + '.png')
            os.remove(p)
            frames.append((os.path.relpath(p[:-4], out), im))
w, h, cols = 320, 200, 6
rows = (len(frames) + cols - 1) // cols
sheet = Image.new('RGB', (cols * w, rows * (h + 14)), (20, 20, 30))
d = ImageDraw.Draw(sheet)
for i, (label, im) in enumerate(frames):
    x, y = (i % cols) * w, (i // cols) * (h + 14)
    sheet.paste(im.resize((w, h)), (x, y + 14))
    d.text((x + 3, y + 1), label.replace('\\', '/'), fill=(200, 220, 255))
sheet.save(os.path.join(out, 'contact.png'))
EOF

echo "report: $report"
grep -c "| none |" "$report" | xargs echo "runs without problems:"
grep -v "| none |" "$report" | grep "^| " | grep -v "^| edition" || true
