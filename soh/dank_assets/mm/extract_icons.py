#!/usr/bin/env python3
"""Pause-menu icons and names for the three Majora's Mask masks and the Hero's Shield, from Majora's Mask's own archives.

    python3 extract_icons.py <mm extracted baserom dir> <out dir>

Reads icon_item_static_yar.unarchive (32x32 RGBA32 icons) and item_name_static.unarchive (128x16 IA4 names),
offsets from zeldaret/mm assets/xml/archives/. Writes <Name>.png (RGBA) and <Name>.ia4.png (LA) into the out dir.
The Postman's Mask name is composed from Majora's Mask's own lettering: "Postman's" from its "Postman's Hat"
and "Mask" from "Kafei's Mask".
"""
import sys
from pathlib import Path
from PIL import Image

ICONS = {  # name -> offset in icon_item_static_yar.unarchive
    'gRomaniMaskIconTex': 0x3C000,
    'gPostmansMaskIconTex': 0x3E000,
    'gKafeisMaskIconTex': 0x37000,
    'gHerosShieldIconTex': 0x51000,
}
NAMES = {  # offset in item_name_static.unarchive
    'Romani': 0xF000,
    'PostmansHat': 0xF800,
    'Kafei': 0xDC00,
    'HerosShield': 0x14400,
}
W, H = 128, 16


def rgba32(data, off):
    return Image.frombytes('RGBA', (32, 32), data[off:off + 32 * 32 * 4])


def ia4(data, off):
    im = Image.new('LA', (W, H))
    px = im.load()
    for i in range(W * H // 2):
        b = data[off + i]
        for k, v in enumerate((b >> 4, b & 0xF)):
            n = i * 2 + k
            px[n % W, n // W] = (round((v >> 1) * 255 / 7), 255 if v & 1 else 0)
    return im


def glyph_columns(im):
    """Runs of columns that hold any lettering: [(start, end)], end inclusive. The names' outlines join
    the letters of a word, so each run is one word."""
    px = im.load()
    ink = [any(px[x, y][1] > 0 for y in range(H)) for x in range(W)]
    runs, x = [], 0
    while x < W:
        if ink[x]:
            s = x
            while x < W and ink[x]:
                x += 1
            runs.append((s, x - 1))
        else:
            x += 1
    return runs


def compose(pieces, word_gap):
    """pieces: [(image, x_start, x_end)] placed left to right with word_gap between, centred."""
    width = sum(e - s + 1 for _, s, e in pieces) + word_gap * (len(pieces) - 1)
    out = Image.new('LA', (W, H), (0, 0))
    x = (W - width) // 2
    for im, s, e in pieces:
        out.paste(im.crop((s, 0, e + 1, H)), (x, 0))
        x += e - s + 1 + word_gap
    return out


def main(src, dst):
    dst.mkdir(parents=True, exist_ok=True)
    icons = (src / 'icon_item_static_yar.unarchive').read_bytes()
    for name, off in ICONS.items():
        rgba32(icons, off).save(dst / f'{name}.png')
    names = (src / 'item_name_static.unarchive').read_bytes()
    romani = ia4(names, NAMES['Romani'])
    kafei = ia4(names, NAMES['Kafei'])
    hat = ia4(names, NAMES['PostmansHat'])
    romani.save(dst / 'gRomaniMaskItemNameENGTex.ia4.png')
    kafei.save(dst / 'gKafeisMaskItemNameENGTex.ia4.png')
    ia4(names, NAMES['HerosShield']).save(dst / 'gHerosShieldItemNameENGTex.ia4.png')
    # Words: "Postman's" "Hat" and "Kafei's" "Mask".
    hat_w, kafei_w = glyph_columns(hat), glyph_columns(kafei)
    if len(hat_w) != 2 or len(kafei_w) != 2:
        sys.exit(f'unexpected word counts: {len(hat_w)} / {len(kafei_w)}')
    word_gap = hat_w[1][0] - hat_w[0][1] - 1  # the space before "Hat"
    postman = compose([(hat, *hat_w[0]), (kafei, *kafei_w[1])], word_gap)
    postman.save(dst / 'gPostmansMaskItemNameENGTex.ia4.png')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(Path(sys.argv[1]), Path(sys.argv[2]))
