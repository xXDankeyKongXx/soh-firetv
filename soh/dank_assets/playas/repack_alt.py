#!/usr/bin/env python3
"""Repacks a SoH alt-assets Link model (an .otr whose alt/objects/<object>/ replaces Link's skeleton, body pieces and
face) as a separate object, so it can be one player's co-op character instead of everyone's Link:

- every file goes to out/objects/<new object>/<name>, and the paths it names inside its own files are rewritten
  to the new object (paths to files it doesn't have are left alone);
- each body joint's display list is also stored as gPlayas_<PIECE>, the names CouchCoop.cpp looks for, and the
  face textures as gPlayasEye<0-7>Tex / gPlayasMouth<0-3>Tex (Link's draw order);
- --palette T=SRC: T is a colour-indexed texture whose palette the mod doesn't have; make one from the full-colour
  texture SRC of the same size (the average colour under each index);
- the skeleton's joint positions go to <new object>.joints (read by make_joints.py).

    repack_alt.py <extracted .otr dir> <object> <Link prefix: gLinkChild|gLinkAdult> <new object> <out dir>
                  [--palette T=SRC ...]
"""
import re, struct, sys
from pathlib import Path

PIECES = {2: 'WAIST', 4: 'RTHIGH', 5: 'RSHIN', 6: 'RFOOT', 7: 'LTHIGH', 8: 'LSHIN', 9: 'LFOOT', 11: 'HEAD',
          12: 'HAT', 13: 'COLLAR', 14: 'LSHOULDER', 15: 'LFOREARM', 17: 'RSHOULDER', 18: 'RFOREARM',
          21: 'TORSO'}  # PLAYER_LIMB_* -> piece (as in make_playas_xml.py's LUT names)
EYES = ['EyesOpenTex', 'EyesHalfTex', 'EyesClosedfTex', 'EyesRollLeftTex', 'EyesRollRightTex', 'EyesShockTex',
        'EyesUnk1Tex', 'EyesUnk2Tex']
MOUTHS = ['Mouth1Tex', 'Mouth2Tex', 'Mouth3Tex', 'Mouth4Tex']


def texture(data):
    """(type, width, height, pixel data) of a libultraship texture resource (version 1)."""
    kind, w, h = struct.unpack_from('<III', data, 64)
    size = struct.unpack_from('<I', data, 88)[0]
    return kind, w, h, data[92:92 + size]


def palette_from(ci_res, rgba_res):
    """An RGBA16 palette resource for the CI8 texture ci_res, from the RGBA16 texture rgba_res of the same size."""
    _, w, h, idx = texture(ci_res)
    kind, w2, h2, px = texture(rgba_res)
    assert kind == 2 and (w, h) == (w2, h2), 'the source must be an RGBA16 texture of the same size'
    sums = {}
    for i, k in enumerate(idx):
        v = struct.unpack_from('>H', px, i * 2)[0]
        s = sums.setdefault(k, [0, 0, 0, 0])
        for c, shift in enumerate((11, 6, 1)):
            s[c] += (v >> shift) & 31
        s[3] += 1
    count = max(idx) + 1
    out = bytearray()
    for k in range(count):
        r, g, b, n = sums.get(k, [0, 0, 0, 1])
        out += struct.pack('>H', (round(r / n) << 11) | (round(g / n) << 6) | (round(b / n) << 1) | 1)
    head = bytearray(rgba_res[:64])
    return bytes(head) + struct.pack('<IIIIffI', 2, count, 1, 0, 1.0, 1.0, len(out)) + bytes(out)


def main():
    src, obj, prefix, new, out = sys.argv[1:6]
    palettes = [a.split('=') for a in sys.argv[7::2]] if '--palette' in sys.argv else []
    files = {p.name: p.read_bytes() for p in (Path(src) / 'alt' / 'objects' / obj).iterdir()}
    for target, source in palettes:
        files[f'{target}_pal_rgba16'] = palette_from(files[target], files[source])
    names = set(files)

    def rewrite(m):
        name = m.group(2)
        return f'{m.group(1)}objects/{new}/{name}' if name in names else m.group(0)

    dest = Path(out) / 'objects' / new
    dest.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        if data.startswith(b'<'):  # XML resources name each other by path
            data = re.sub(rf'(")objects/{obj}/(\w+)', rewrite, data.decode()).encode()
            files[name] = data
        (dest / name).write_bytes(data)

    joints = []
    for i in range(21):
        limb = files[f'{prefix}SkelLimb_{i:03}'].decode()
        get = lambda k: int(re.search(k + r'="(-?\d+)"', limb).group(1))
        joints.append((get('LegTransX'), get('LegTransY'), get('LegTransZ')))
        dl = re.search(r'DisplayList1="objects/[\w]+/(\w+)"', limb)
        if dl and (i + 1) in PIECES:
            (dest / f'gPlayas_{PIECES[i + 1]}').write_bytes(files[dl.group(1)])
    for k, n in enumerate(EYES):
        (dest / f'gPlayasEye{k}Tex').write_bytes(files[prefix + n])
    for k, n in enumerate(MOUTHS):
        (dest / f'gPlayasMouth{k}Tex').write_bytes(files[prefix + n])
    (Path(out) / f'{new}.joints').write_text(''.join(f'{x} {y} {z}\n' for x, y, z in joints))
    print(new, len(files), 'files')


main()
