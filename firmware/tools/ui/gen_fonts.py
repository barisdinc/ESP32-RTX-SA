#!/usr/bin/env python3
"""
Makes fonts.c for uigen.c: anti-aliased bitmap fonts (8-bit coverage, ASCII 32..126) from Roboto Condensed. fonts.c is kept in
the repository, so building needs neither Pillow nor the fonts; run this only to change them.

    /usr/bin/python3 tools/ui/gen_fonts.py        (needs Pillow and fonts-roboto)
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROBOTO = '/usr/share/fonts/truetype/roboto/unhinted/'
FONTS = [  # C name, file, pixel size
    ('font_mid', ROBOTO + 'RobotoCondensed-Bold.ttf', 15),
    ('font_small', ROBOTO + 'RobotoCondensed-Regular.ttf', 12),
    ('font_tiny', ROBOTO + 'RobotoCondensed-Bold.ttf', 10),
]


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
            ImageDraw.Draw(im).text((-l, -t), ch, font=f, fill=255, anchor='ls')
            bits.extend(im.tobytes())
        glyphs.append((w, h, l, t, adv, off))
    out.append('static const glyph_t %s_glyphs[95] = {' % name)
    out.extend('    {%d, %d, %d, %d, %d, %d},' % g for g in glyphs)
    out.append('};')
    out.append('static const uint8_t %s_bits[%d] = {' % (name, max(len(bits), 1)))
    for i in range(0, len(bits), 32):
        out.append('    ' + ','.join(str(v) for v in bits[i:i + 32]) + ',')
    out.append('};')
    out.append('const font_t %s = {%s_glyphs, %s_bits, %d, %d};\n' % (name, name, name, ascent, descent))


def main():
    out = ['/* Made by gen_fonts.py from Roboto Condensed (Apache License 2.0): do not edit. */', '#include "assets.h"', '']
    for name, path, size in FONTS:
        font(out, name, path, size)
    with open(os.path.join(HERE, 'fonts.c'), 'w') as fh:
        fh.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
