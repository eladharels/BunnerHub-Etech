#!/usr/bin/env python3
"""Turn bh_vklayer screenshots (BHS1: magic, width, height, order 0 RGBA / 1 BGRA, then pixels) into PNGs.
Usage: raw2png.py shot.raw [...]   writes shot.png next to each."""
import struct
import sys
import zlib


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)


for path in sys.argv[1:]:
    data = open(path, 'rb').read()
    w, h, order = struct.unpack('<III', data[4:16])
    assert data[:4] == b'BHS1', path
    px = data[16:16 + w * h * 4]
    rows = []
    for y in range(h):
        row = bytearray(px[y * w * 4:(y + 1) * w * 4])
        if order == 1:
            row[0::4], row[2::4] = row[2::4], row[0::4]
        rows.append(b'\0' + bytes(row))
    png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
           chunk(b'IDAT', zlib.compress(b''.join(rows), 6)) + chunk(b'IEND', b''))
    out = path.rsplit('.', 1)[0] + '.png'
    open(out, 'wb').write(png)
    print(out, w, h)
