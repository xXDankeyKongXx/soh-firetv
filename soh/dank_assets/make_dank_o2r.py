#!/usr/bin/env python3
"""Builds dank.o2r: the Quest Bag and Scooter icons and pause-menu names (from the dank-oot-mod
art) as libultraship texture resources, so the game can use them by path like any other texture, plus the
Majora's Mask salesman and masks converted by mm/extract_mm.sh, and the play-as Young Link models (MM Link,
Donald Duck) converted by playas/convert.sh.

    python3 soh/dank_assets/make_dank_o2r.py Android/app/src/main/assets/dank.o2r
"""
import struct, sys, zipfile
from pathlib import Path
from PIL import Image

HERE = Path(__file__).resolve().parent
OTEX = 0x4F544558
RGBA32, IA4 = 1, 7


def header():
    # byte order (0 = little), is-custom, 2 unused, type, version (0), id, then zero padding to 64
    h = struct.pack('<BBxxIIQ', 0, 1, OTEX, 0, 0)
    return h + b'\0' * (64 - len(h))


def texture(kind, w, h, data):
    return header() + struct.pack('<IIII', kind, w, h, len(data)) + data


def rgba32(path):
    im = Image.open(path).convert('RGBA')
    return texture(RGBA32, im.width, im.height, im.tobytes())


def ia4(path):
    im = Image.open(path).convert('LA')
    px = list(im.getdata())
    out = bytearray()
    for i in range(0, len(px), 2):
        v = 0
        for l, a in px[i:i + 2]:
            v = (v << 4) | (min(7, round(l * 7 / 255)) << 1) | (1 if a > 127 else 0)
        out.append(v)
    return texture(IA4, im.width, im.height, bytes(out))


FILES = {
    'textures/dank_mod/gQuestBagIconTex': lambda: rgba32(HERE / 'quest_bag_icon_32.png'),
    'textures/dank_mod/gScooterIconTex': lambda: rgba32(HERE / 'scooter_icon_32.png'),
    'textures/dank_mod/gQuestBagItemNameENGTex': lambda: ia4(HERE / 'gQuestBagItemNameENGTex.ia4.png'),
    'textures/dank_mod/gScooterItemNameENGTex': lambda: ia4(HERE / 'gScooterItemNameENGTex.ia4.png'),
}

# Majora's Mask assets (see mm/README.md): the menu icons and names, made by mm/extract_icons.py
MM = HERE / 'mm' / 'out'
for tex in ('gRomaniMaskIconTex', 'gPostmansMaskIconTex', 'gKafeisMaskIconTex', 'gHerosShieldIconTex'):
    FILES[f'textures/dank_mod/{tex}'] = lambda t=tex: rgba32(MM / 'textures' / f'{t}.png')
for tex in ('gRomaniMaskItemNameENGTex', 'gPostmansMaskItemNameENGTex', 'gKafeisMaskItemNameENGTex',
            'gHerosShieldItemNameENGTex'):
    FILES[f'textures/dank_mod/{tex}'] = lambda t=tex: ia4(MM / 'textures' / f'{t}.ia4.png')

G_ENDDL = 0xDF
TWO_SLOT = {0x20, 0x31, 0x32, 0x33, 0x35, 0x36}  # libultraship's hash commands and G_MARKER take two 8-byte slots


def with_end(data):
    """A display-list resource ended with G_ENDDL. Majora's Mask lists that end in gsSPBranchList export without one
    (the parser stops at the branch and OTRExporter writes it as a plain call), and libultraship's loader reads to
    G_ENDDL: past the end of the file it throws, which aborts the game. A call followed by G_ENDDL does what the
    branch did."""
    if len(data) < 0x48 or data[4:8] != b'TLDO':
        return data
    end = '<' if data[0] == 0 else '>'
    pos = 0x48
    while pos + 8 <= len(data):
        op = struct.unpack(end + 'I', data[pos:pos + 4])[0] >> 24
        pos += 16 if op in TWO_SLOT else 8
        if op == G_ENDDL:
            return data
    return data[:pos] + struct.pack(end + 'II', G_ENDDL << 24, 0)


def add(z, f, name):
    z.writestr(name, with_end(f.read_bytes()))


out = Path(sys.argv[1])
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for name, make in FILES.items():
        z.writestr(name, make())
    # ...and the salesman and mask models, already resources (ZAPD + OTRExporter), stored by their path
    for f in sorted((MM / 'objects').rglob('*')):
        if f.is_file():
            add(z, f, f.relative_to(MM).as_posix())
    # ...and the play-as Young Link models converted by playas/convert.sh
    PLAYAS = HERE / 'playas' / 'out'
    for f in sorted((PLAYAS / 'objects').rglob('*')):
        if f.is_file():
            add(z, f, f.relative_to(PLAYAS).as_posix())
    # ...and the salesman's voice clips, plain 16-bit mono .wav (read by SalesmanVoice.cpp, not a resource)
    for f in sorted((MM / 'audio').glob('*.wav')):
        z.write(f, f'audio/dank_mod/{f.name}')
print('wrote', out, out.stat().st_size, 'bytes')
