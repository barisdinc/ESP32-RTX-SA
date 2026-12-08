#!/usr/bin/env python3
"""
Makes main/assets.c for the display demo: the splash picture as 320x240 RGB565 (big-endian, as the panel takes it) and
anti-aliased bitmap fonts (8-bit coverage, ASCII 32..126) from TrueType files.

    /usr/bin/python3 tools/gen_assets.py          (from display-demo/; needs Pillow)
"""
import os
import sys

from PIL import Image, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'main', 'assets.c')
ROBOTO = '/usr/share/fonts/truetype/roboto/unhinted/'

FONTS = [  # C name, file, pixel size
    ('font_big', ROBOTO + 'RobotoCondensed-Bold.ttf', 34),
    ('font_mid', ROBOTO + 'RobotoCondensed-Bold.ttf', 15),
    ('font_small', ROBOTO + 'RobotoCondensed-Regular.ttf', 12),
    ('font_tiny', ROBOTO + 'RobotoCondensed-Bold.ttf', 10),
]


def rgb565(r, g, b):
    v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    return ((v & 0xFF) << 8) | (v >> 8)  # bytes swapped: the low byte in memory is sent first


def splash(out):
    src = Image.open(os.path.join(HERE, 'splash.jpeg')).convert('RGB')
    # crop the white margin round the logo, then fill the screen with it (keeping its proportions)
    from PIL import ImageChops
    diff = ImageChops.difference(src, Image.new('RGB', src.size, (255, 255, 255))).convert('L').point(lambda v: 255 if v > 24 else 0)
    l, t, r, b = diff.getbbox()
    pad = 6
    src = src.crop((max(l - pad, 0), max(t - pad, 0), min(r + pad, src.width), min(b + pad, src.height)))
    k = min(320 / src.width, 240 / src.height)
    w, h = int(src.width * k), int(src.height * k)
    src = src.resize((w, h), Image.LANCZOS)
    img = Image.new('RGB', (320, 240), (255, 255, 255))
    img.paste(src, ((320 - w) // 2, (240 - h) // 2))
    px = img.load()
    out.append('const uint16_t splash_565[320 * 240] = {')
    row = []
    for y in range(240):
        for x in range(320):
            row.append('0x%04X' % rgb565(*px[x, y]))
            if len(row) == 16:
                out.append('    ' + ', '.join(row) + ',')
                row = []
    out.append('};\n')


def font(out, name, path, size):
    f = ImageFont.truetype(path, size)
    ascent, descent = f.getmetrics()
    glyphs, bits = [], []
    for c in range(32, 127):
        ch = chr(c)
        adv = int(round(f.getlength(ch)))
        l, t, r, b = f.getbbox(ch, anchor='ls')
        w, h = max(r - l, 0), max(b - t, 0)
        off = len(bits)
        if w and h:
            im = Image.new('L', (w, h), 0)
            from PIL import ImageDraw
            ImageDraw.Draw(im).text((-l, -t), ch, font=f, fill=255, anchor='ls')
            bits.extend(im.tobytes())
        glyphs.append((w, h, l, t, adv, off))
    out.append('static const glyph_t %s_glyphs[95] = {' % name)
    for w, h, l, t, adv, off in glyphs:
        out.append('    {%d, %d, %d, %d, %d, %d},' % (w, h, l, t, adv, off))
    out.append('};')
    out.append('static const uint8_t %s_bits[%d] = {' % (name, max(len(bits), 1)))
    for i in range(0, len(bits), 24):
        out.append('    ' + ', '.join(str(v) for v in bits[i:i + 24]) + ',')
    out.append('};')
    out.append('const font_t %s = {%s_glyphs, %s_bits, %d, %d};\n' % (name, name, name, ascent, descent))
    return len(bits)


def main():
    out = ['/* Made by tools/gen_assets.py: do not edit. */', '#include "assets.h"', '']
    splash(out)
    for name, path, size in FONTS:
        n = font(out, name, path, size)
        print('%s: %d bytes of coverage' % (name, n), file=sys.stderr)
    with open(OUT, 'w') as fh:
        fh.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
