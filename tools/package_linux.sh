#!/usr/bin/env bash
# Builds a Linux release of SkyRoads Definitive and packs it into a tar.gz.
#
#   tools/package_linux.sh [--system-sdl]
#
# A clean Release build of the game alone (no tools, no tests) in
# build-release-linux/, staged into
# out/release/SkyRoadsDefinitive-<version>-linux-x86_64/ and packed beside
# it. The stage holds the program, libnuked-opl3.so and libSDL3.so.0 beside
# it (found through $ORIGIN), the player README, the third-party notices and
# licence texts, and Nuked OPL3's source (LGPL). It never contains game
# data: the script refuses to pack anything it does not list.
#
# SDL is the pinned version, built from its source archive: the archive is
# taken from third_party/packages when it is there and fetched from SDL's
# releases otherwise, and must match the digest below either way. With
# --system-sdl the system's SDL3 is used and bundled instead (a quick local
# package; not what a release is made with).
#
# The program is linked against the oldest C library the build machine has,
# so build a release on the oldest distribution it should run on. It needs
# the system's OpenGL ES 3 (libGLESv2.so.2, part of Mesa and of the vendor
# drivers); everything SDL uses of the desktop it loads when it runs.
set -euo pipefail

sdl_version=3.4.10
sdl_sha256=12b34280415ec8418c864408b93d008a20a6530687ee613d60bfbd20411f2785
sdl_url="https://github.com/libsdl-org/SDL/releases/download/release-$sdl_version/SDL3-$sdl_version.tar.gz"

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
system_sdl=0
[ "${1:-}" = "--system-sdl" ] && system_sdl=1

sdl_args=()
sdl_licence=""
if [ "$system_sdl" = 0 ]; then
    archive="third_party/packages/SDL3-$sdl_version.tar.gz"
    if [ ! -f "$archive" ]; then
        archive="third_party/prebuilt/SDL3-$sdl_version.tar.gz"
        mkdir -p third_party/prebuilt
        [ -f "$archive" ] || curl -fsSL -o "$archive" "$sdl_url"
    fi
    echo "$sdl_sha256  $archive" | sha256sum -c -
    src="third_party/prebuilt/SDL3-$sdl_version"
    prefix="$root/third_party/prebuilt/sdl3-linux"
    if [ ! -f "$prefix/lib/cmake/SDL3/SDL3Config.cmake" ]; then
        rm -rf "$src" "$prefix"
        tar -xzf "$archive" -C third_party/prebuilt
        cmake -S "$src" -B "$src/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
            -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib > /dev/null
        cmake --build "$src/build"
        cmake --install "$src/build" > /dev/null
    fi
    sdl_args=(-DSDL3_DIR="$prefix/lib/cmake/SDL3")
    sdl_licence="$src/LICENSE.txt"
fi

build="$root/build-release-linux"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSKYROADS_BUILD_TOOLS=OFF -DSKYROADS_BUILD_TESTS=OFF \
    -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc" "${sdl_args[@]}" > /dev/null
cmake --build "$build" --target skyroads

version="$("$build/skyroads" --version | sed -E 's/^SkyRoads Definitive ([^ ]+).*/\1/')"
full="$("$build/skyroads" --version)"
case "$full" in
    *-modified*) echo "warning: built from a working tree with changes ($full)" >&2 ;;
esac

name="SkyRoadsDefinitive-$version-linux-x86_64"
out="$root/out/release"
stage="$out/$name"
rm -rf "$stage" "$out/$name.tar.gz"
mkdir -p "$stage/licenses/nuked-opl3"

# The program and its own libraries; the install step points it at $ORIGIN.
cmake --install "$build" --prefix "$stage" > /dev/null
sdl_lib="$(ldd "$build/skyroads" | sed -n 's/^\s*libSDL3\.so\.0 => \(\S*\).*/\1/p')"
[ -n "$sdl_lib" ] || { echo "error: the program does not use libSDL3.so.0" >&2; exit 1; }
cp -L "$sdl_lib" "$stage/libSDL3.so.0"

# Documents.
sed -e "s/@VERSION@/$version/" \
    -e 's|^2\. Start skyroads\.exe\.|2. Start ./skyroads from this folder.|' \
    -e 's|skyroads\.exe --|./skyroads --|' \
    -e 's|^  %APPDATA%\\SkyRoadsDefinitive\\SkyRoads|  ~/.local/share/SkyRoadsDefinitive/SkyRoads|' \
    -e 's|nuked-opl3\.dll|libnuked-opl3.so|' \
    -e 's|SDL, ANGLE, Nuked OPL3 and others|SDL, Nuked OPL3 and others|' \
    docs/release/README.txt > "$stage/README.txt"
cat docs/release/LINUX.txt >> "$stage/README.txt"
if grep -qE 'skyroads\.exe|APPDATA|\.dll' "$stage/README.txt"; then
    echo "error: the Linux README still speaks of Windows" >&2
    exit 1
fi
sed "s/@VERSION@/$version/" docs/release/RELEASE_NOTES.txt > "$stage/RELEASE_NOTES.txt"
cp THIRD_PARTY.md "$stage/"
cp LICENSE "$stage/LICENSE.txt"

# Licence texts, and Nuked OPL3's source.
if [ -z "$sdl_licence" ]; then
    sdl_licence="$(ls /usr/share/doc/libsdl3-0*/copyright 2> /dev/null | head -1)"
fi
[ -f "$sdl_licence" ] || { echo "error: SDL's licence text was not found" >&2; exit 1; }
cp "$sdl_licence" "$stage/licenses/SDL3.txt"
cp third_party/nuked_opl3/COPYING.LESSER third_party/nuked_opl3/README.md \
   third_party/nuked_opl3/opl3.c third_party/nuked_opl3/opl3.h "$stage/licenses/nuked-opl3/"
cp third_party/font8x8/README.md "$stage/licenses/vga-font.txt"

# Every library the program needs is in the stage, or is the C library or
# the system's OpenGL ES.
missing=0
for f in "$stage/skyroads" "$stage/libnuked-opl3.so"; do
    while read -r lib; do
        case "$lib" in
            libc.so.6|libm.so.6|libdl.so.2|libpthread.so.0|librt.so.1|ld-linux-x86-64.so.2) continue ;;
            libGLESv2.so.2|libEGL.so.1) continue ;;
        esac
        if [ ! -f "$stage/$lib" ]; then
            echo "error: $(basename "$f") needs $lib, which is not in the release" >&2
            missing=1
        fi
    done < <(objdump -p "$f" | sed -n 's/^\s*NEEDED\s*//p')
done
[ "$missing" = 0 ] || exit 1
objdump -p "$stage/skyroads" | grep -E 'R(UN)?PATH +\$ORIGIN *$' > /dev/null || {
    echo "error: the program does not look for its libraries beside itself" >&2
    exit 1
}

# Nothing but what is listed above (no game data can slip in).
unexpected="$(cd "$stage" && find . -type f | grep -vE '^\./(skyroads|libnuked-opl3\.so|libSDL3\.so\.0|README\.txt|RELEASE_NOTES\.txt|THIRD_PARTY\.md|LICENSE\.txt)$|^\./licenses/' || true)"
if [ -n "$unexpected" ]; then
    echo "error: unexpected files in the release:" >&2
    echo "$unexpected" >&2
    exit 1
fi

tar -C "$out" -czf "$out/$name.tar.gz" "$name"
echo "$full"
echo "$out/$name.tar.gz"
