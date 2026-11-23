#!/usr/bin/env python3
"""Minimal PNG reader (8-bit RGB/RGBA, non-interlaced): prints size and counts of selection-blue / non-white pixels.
Usage: png_info.py file.png"""
import struct, sys, zlib
d = open(sys.argv[1], "rb").read()
assert d[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
pos, idat, ihdr = 8, b"", None
while pos < len(d):
    n, typ = struct.unpack(">I4s", d[pos:pos + 8]); body = d[pos + 8:pos + 8 + n]; pos += 12 + n
    if typ == b"IHDR": ihdr = struct.unpack(">IIBBBBB", body)
    elif typ == b"IDAT": idat += body
w, h, depth, ctype, _, _, inter = ihdr
assert depth == 8 and ctype in (2, 6) and inter == 0, ihdr
bpp = 4 if ctype == 6 else 3
raw = zlib.decompress(idat); stride = w * bpp
rows, prev = [], bytearray(stride)
for y in range(h):
    f = raw[y * (stride + 1)]; line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
    for i in range(stride):
        a = line[i - bpp] if i >= bpp else 0; b = prev[i]; c = prev[i - bpp] if i >= bpp else 0
        if f == 1: line[i] = (line[i] + a) & 255
        elif f == 2: line[i] = (line[i] + b) & 255
        elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
        elif f == 4:
            p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            line[i] = (line[i] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 255
    rows.append(line); prev = line
blue = dark = 0
for line in rows:
    for x in range(0, stride, bpp):
        r, g, b = line[x], line[x + 1], line[x + 2]
        if b > 200 and r < 60 and 80 < g < 170: blue += 1          # selection colour (0,120,255)
        if r < 100 and g < 100 and b < 100: dark += 1
print("%dx%d  selection-blue pixels: %d  dark (ink) pixels: %d" % (w, h, blue, dark))
