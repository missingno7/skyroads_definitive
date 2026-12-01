#!/usr/bin/env python3
"""Regenerate tests/data/provider_deflate.zip for asset_provider_test.

The archive is written by CPython's zipfile/zlib so the ZIP provider is
checked against an independent producer. Every payload is synthetic and
reproduced byte for byte by asset_provider_test.cpp (fixture_payloads()),
so the two must change together.

Layout (prefix "GAME/" is the mounted distribution):
  GAME/TEXT.TXT       deflate, repetitive text (dynamic Huffman + matches)
  GAME/tiny.dat       deflate, 3 bytes (fixed Huffman block)
  GAME/NOISE.BIN      deflate, LCG noise (zlib emits a stored block)
  GAME/EMPTY.DAT      deflate, zero bytes
  GAME/STORED.DAT     stored (method 0) inside the same archive
  GAME/SUB/HIDDEN.DAT nested; must not appear under "GAME/"
  ROOT.DAT            archive root; must not appear under "GAME/"
"""

from __future__ import annotations

from pathlib import Path
import sys
import zipfile
import zlib


def text_payload() -> bytes:
    return b"".join(
        b"SkyRoads deflate fixture line %04d\n" % index
        for index in range(200)
    )


def noise_payload() -> bytes:
    state = 0x1993
    out = bytearray()
    for _ in range(3000):
        state = (state * 1103515245 + 12345) & 0xFFFFFFFF
        out.append((state >> 16) & 0xFF)
    return bytes(out)


ENTRIES = (
    ("GAME/TEXT.TXT", text_payload(), zipfile.ZIP_DEFLATED),
    ("GAME/tiny.dat", b"abc", zipfile.ZIP_DEFLATED),
    ("GAME/NOISE.BIN", noise_payload(), zipfile.ZIP_DEFLATED),
    ("GAME/EMPTY.DAT", b"", zipfile.ZIP_DEFLATED),
    ("GAME/STORED.DAT", b"stored entry\n" * 10, zipfile.ZIP_STORED),
    ("GAME/SUB/HIDDEN.DAT", b"nested", zipfile.ZIP_DEFLATED),
    ("ROOT.DAT", b"root", zipfile.ZIP_DEFLATED),
)


def block_type(data: bytes, method: int) -> str:
    if method != zipfile.ZIP_DEFLATED:
        return "stored-entry"
    compressor = zlib.compressobj(9, zlib.DEFLATED, -15)
    raw = compressor.compress(data) + compressor.flush()
    return ("stored", "fixed", "dynamic", "reserved")[(raw[0] >> 1) & 3]


def main() -> int:
    target = Path(__file__).resolve().with_name("provider_deflate.zip")
    with zipfile.ZipFile(target, "w") as archive:
        for name, data, method in ENTRIES:
            info = zipfile.ZipInfo(name, date_time=(1993, 1, 1, 0, 0, 0))
            info.compress_type = method
            info.external_attr = 0o644 << 16
            archive.writestr(info, data, compresslevel=9)
    for name, data, method in ENTRIES:
        print(f"{name:22} {len(data):5} bytes  {block_type(data, method)}")
    print(f"wrote {target} ({target.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
