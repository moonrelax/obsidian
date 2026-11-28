#!/usr/bin/env python3
"""Generate a 512x512 placeholder icon0.png for the PS4 pkg."""
import struct, zlib, sys, os

W, H = 512, 512

# Dark gradient background with "N64" text area
pixels = bytearray()
for y in range(H):
    pixels.append(0)  # filter: none
    for x in range(W):
        # Dark purple-to-black gradient
        r = int(26 * (1 - y / H))
        g = int(26 * (1 - y / H))
        b = int(46 * (1 - y / H) + 20)
        # Center diamond accent
        cx, cy = abs(x - W // 2), abs(y - H // 2)
        if cx + cy < 120:
            t = 1 - (cx + cy) / 120
            r = min(255, r + int(233 * t))
            g = min(255, g + int(69 * t))
            b = min(255, b + int(96 * t))
        pixels.extend([r, g, b, 255])

def make_png(w, h, raw):
    def chunk(ctype, data):
        c = ctype + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    sig = b"\x89PNG\r\n\x1a\n"
    ihdr = chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    idat = chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    iend = chunk(b"IEND", b"")
    return sig + ihdr + idat + iend

out = sys.argv[1] if len(sys.argv) > 1 else "sce_sys/icon0.png"
os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
with open(out, "wb") as f:
    f.write(make_png(W, H, pixels))
print(f"Generated {out} ({os.path.getsize(out)} bytes)")
