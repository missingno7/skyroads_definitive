#!/usr/bin/env bash
# Extracts the pinned MSYS2 packages in third_party/packages into
# third_party/prebuilt/ (git-ignored). Windows/MinGW builds only.
# Requires GNU tar with zstd (Git for Windows + MSYS2 provide both).
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
pkgs="$root/third_party/packages"
out="$root/third_party/prebuilt"

# Pinned digests: third_party/packages/SHA256SUMS.
(cd "$pkgs" && sha256sum -c SHA256SUMS)

extract() {
    local pkg="$1" dest="$2"
    mkdir -p "$dest.tmp"
    tar --use-compress-program=zstd -xf "$pkg" -C "$dest.tmp"
    mkdir -p "$dest"
    cp -r "$dest.tmp/mingw64/." "$dest/"
    rm -rf "$dest.tmp"
}

rm -rf "$out/sdl3-mingw64" "$out/angle-mingw64"
extract "$pkgs/mingw-w64-x86_64-sdl3-3.4.10-1-any.pkg.tar.zst" "$out/sdl3-mingw64"
extract "$pkgs/mingw-w64-x86_64-angleproject-2.1.r25748.890b5d8f-3-any.pkg.tar.zst" "$out/angle-mingw64"
# ANGLE's DLLs need this newer C++ runtime than the MinGW 12 compiler ships.
extract "$pkgs/mingw-w64-x86_64-gcc-libs-16.1.0-5-any.pkg.tar.zst" "$out/angle-mingw64"
extract "$pkgs/mingw-w64-x86_64-libwinpthread-14.0.0.r92.g818fa6510-1-any.pkg.tar.zst" "$out/angle-mingw64"
# libGLESv2.dll imports zlib1.dll.
extract "$pkgs/mingw-w64-x86_64-zlib-1.3.2-2-any.pkg.tar.zst" "$out/angle-mingw64"
echo "prebuilt dependencies ready in $out"
