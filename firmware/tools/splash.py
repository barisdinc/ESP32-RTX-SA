#!/usr/bin/env python3
"""
Makes the start-up picture for the TFT: the logo in tools/splash.jpeg without its white margin, as large as it fits on the screen,
on white. The firmware reads it from the flash (Makefile: SPLASH_ADDR) and shows it for 5 s after power-on.

    python3 tools/splash.py WIDTH HEIGHT OUT      (needs Pillow)

OUT: the magic "SPLx", width and height (16 bits each, little-endian), then the pixels row by row, 3 bytes each (R, G, B), as the
panel takes them in its 18-bit colour mode.
"""
import os
import struct
import sys

from PIL import Image, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    w, h, out = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
    src = Image.open(os.path.join(HERE, 'splash.jpeg')).convert('RGB')
    ink = ImageChops.difference(src, Image.new('RGB', src.size, (255, 255, 255))).convert('L').point(lambda v: 255 if v > 24 else 0)
    l, t, r, b = ink.getbbox()
    pad = 6
    src = src.crop((max(l - pad, 0), max(t - pad, 0), min(r + pad, src.width), min(b + pad, src.height)))
    k = min(w / src.width, h / src.height)
    sw, sh = int(src.width * k), int(src.height * k)
    img = Image.new('RGB', (w, h), (255, 255, 255))
    img.paste(src.resize((sw, sh), Image.LANCZOS), ((w - sw) // 2, (h - sh) // 2))
    with open(out, 'wb') as f:
        f.write(b'SPLx' + struct.pack('<HH', w, h) + img.tobytes())


if __name__ == '__main__':
    main()
