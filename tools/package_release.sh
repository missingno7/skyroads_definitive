#!/usr/bin/env bash
# Builds a Windows release of SkyRoads Definitive and packs it into a ZIP.
#
#   tools/package_release.sh            (from Git Bash, in the repository)
#
# A clean Release build of the game alone (no tools, no tests) in
# build-release/, staged into out/release/SkyRoadsDefinitive-<version>-windows-x64/
# and zipped beside it. The stage holds the program, the DLLs it loads, the
# player README, the third-party notices and licence texts, and Nuked OPL3's
# source (LGPL). It never contains game data: the script refuses to pack
# anything it does not list.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
source tools/env.sh

build="$root/build-release"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSKYROADS_BUILD_TOOLS=OFF -DSKYROADS_BUILD_TESTS=OFF >/dev/null
cmake --build "$build" --target skyroads

version="$("$build/skyroads.exe" --version | sed -E 's/^SkyRoads Definitive ([^ ]+).*/\1/')"
full="$("$build/skyroads.exe" --version)"
case "$full" in
    *-modified*) echo "warning: built from a working tree with changes ($full)" >&2 ;;
esac

name="SkyRoadsDefinitive-$version-windows-x64"
out="$root/out/release"
stage="$out/$name"
rm -rf "$stage" "$out/$name.zip"
mkdir -p "$stage/licenses/gcc-runtime" "$stage/licenses/nuked-opl3"

# The program and every DLL it loads (checked below).
for f in skyroads.exe nuked-opl3.dll SDL3.dll libEGL.dll libGLESv2.dll \
         libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll zlib1.dll; do
    cp "$build/$f" "$stage/"
done

# Documents.
sed "s/@VERSION@/$version/" docs/release/README.txt > "$stage/README.txt"
sed "s/@VERSION@/$version/" docs/release/RELEASE_NOTES.txt > "$stage/RELEASE_NOTES.txt"
cp THIRD_PARTY.md "$stage/"
cp LICENSE "$stage/LICENSE.txt"

# Licence texts, and Nuked OPL3's source.
licenses="third_party/prebuilt"
cp "$licenses/sdl3-mingw64/share/licenses/SDL3/LICENSE.txt" "$stage/licenses/SDL3.txt"
cp "$licenses/angle-mingw64/share/licenses/angleproject/LICENSE" "$stage/licenses/ANGLE.txt"
cp "$licenses/angle-mingw64/share/licenses/libwinpthread/COPYING" "$stage/licenses/winpthread.txt"
cp "$licenses/angle-mingw64/share/licenses/zlib/LICENSE" "$stage/licenses/zlib.txt"
cp "$licenses/angle-mingw64/share/licenses/gcc-libs/COPYING.RUNTIME" \
   "$licenses/angle-mingw64/share/licenses/gcc-libs/COPYING3" \
   "$licenses/angle-mingw64/share/licenses/gcc-libs/COPYING.LIB" "$stage/licenses/gcc-runtime/"
cp third_party/nuked_opl3/COPYING.LESSER third_party/nuked_opl3/README.md \
   third_party/nuked_opl3/opl3.c third_party/nuked_opl3/opl3.h "$stage/licenses/nuked-opl3/"
cp third_party/font8x8/README.md "$stage/licenses/vga-font.txt"

# Every DLL the program and its DLLs import is either in the stage or part
# of Windows.
missing=0
for f in "$stage"/*.exe "$stage"/*.dll; do
    while read -r dll; do
        lower="$(echo "$dll" | tr 'A-Z' 'a-z')"
        case "$lower" in
            kernel32.dll|user32.dll|gdi32.dll|msvcrt.dll|advapi32.dll|shell32.dll|ole32.dll|\
            oleaut32.dll|imm32.dll|winmm.dll|version.dll|setupapi.dll|cfgmgr32.dll|\
            d3d9.dll|d3d11.dll|dxgi.dll|dwmapi.dll|uxtheme.dll|ws2_32.dll|\
            api-ms-win-*|bcrypt.dll|synchronization.dll|shlwapi.dll|comdlg32.dll|\
            hid.dll|dinput8.dll|xinput1_4.dll|winusb.dll|mfplat.dll|ntdll.dll|\
            user32.dll|crypt32.dll|psapi.dll|dbghelp.dll|mf.dll|mfreadwrite.dll) continue ;;
        esac
        if [ ! -f "$stage/$dll" ]; then
            echo "error: $(basename "$f") needs $dll, which is not in the release" >&2
            missing=1
        fi
    done < <(objdump -p "$f" | sed -n 's/^\s*DLL Name: //p')
done
[ "$missing" = 0 ] || exit 1

# Nothing but what is listed above (no game data can slip in).
unexpected="$(cd "$stage" && find . -type f | grep -viE '\.(exe|dll|txt|md|c|h|lesser|lib|runtime)$|/COPYING3$' || true)"
if [ -n "$unexpected" ]; then
    echo "error: unexpected files in the release:" >&2
    echo "$unexpected" >&2
    exit 1
fi

python - "$out" "$name" <<'EOF'
import os, sys, zipfile
out, name = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(os.path.join(out, name + '.zip'), 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for base, _, files in os.walk(os.path.join(out, name)):
        for f in sorted(files):
            p = os.path.join(base, f)
            z.write(p, os.path.relpath(p, out))
EOF

echo "$full"
echo "release: $out/$name.zip ($(du -h "$out/$name.zip" | cut -f1))"
