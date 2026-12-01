# Writes the small synthetic PNG fixtures used by png_test (run from the
# repository root). They exercise every row filter, a 4-bit palette with
# transparency and 16-bit grey; png_test checks the pixel values below.
import struct
import zlib


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)


def png(width, height, depth, colour, raw, extra=b''):
    ihdr = struct.pack('>IIBBBBB', width, height, depth, colour, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) + extra +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def filtered(rows, bpp, filters):
    out = b''
    prev = bytes(len(rows[0]))
    for row, f in zip(rows, filters):
        enc = bytearray()
        for x in range(len(row)):
            a = row[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            pred = [0, a, b, (a + b) // 2, paeth(a, b, c)][f]
            enc.append((row[x] - pred) & 255)
        out += bytes([f]) + bytes(enc)
        prev = row
    return out


def rgba_pixel(x, y):
    return [(x * 60 + y * 7) & 255, (y * 50 + 3) & 255, (x * y * 13) & 255, (255 - x * 10) & 255]


rows = [bytes(sum((rgba_pixel(x, y) for x in range(4)), [])) for y in range(5)]
open('tests/data/png_rgba_filters.png', 'wb').write(png(4, 5, 8, 6, filtered(rows, 4, [0, 1, 2, 3, 4])))

palette = chunk(b'PLTE', bytes([10, 20, 30, 200, 100, 50, 0, 255, 0])) + chunk(b'tRNS', bytes([255, 0]))
indices = [[0, 1, 2, 1, 0], [2, 2, 1, 0, 1]]
raw = b''
for r in indices:
    packed = bytearray()
    for i in range(0, 5, 2):
        packed.append((r[i] << 4) | (r[i + 1] if i + 1 < 5 else 0))
    raw += b'\x00' + bytes(packed)
open('tests/data/png_palette4.png', 'wb').write(png(5, 2, 4, 3, raw, palette))

open('tests/data/png_grey16.png', 'wb').write(png(2, 1, 16, 0, b'\x00' + struct.pack('>HH', 0x1234, 0xFFFF)))
