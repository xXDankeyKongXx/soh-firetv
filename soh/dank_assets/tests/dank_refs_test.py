#!/usr/bin/env python3
"""Checks that every display list in dank.o2r only names resources that exist. A display list names textures,
vertices, matrices and other display lists by the CRC64 of their path; one that names a resource in no archive
makes the renderer read a null pointer, which crashes the game. Names are looked up in dank.o2r and in the game's
own resources (the __OTR__ paths in soh/assets). Also checks display lists that load from segment addresses: only
the segments the drawing code sets (SEGMENTS) are allowed, and a display list called at a segment offset must lie
inside the table the code puts there, counted in 8-byte commands as on the 32-bit Fire TV build (the renderer adds
the offset as bytes).

    python3 soh/dank_assets/tests/dank_refs_test.py [crc64 tool]

The crc64 tool prints "HASH name" per argument (libultraship's CRC64); build it from libultraship/src/utils/StrHash64.cpp.
"""
import re, struct, subprocess, sys, zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
CRC = sys.argv[1] if len(sys.argv) > 1 else '/tmp/crc64'

o2r = zipfile.ZipFile(REPO / 'Android/app/src/main/assets/dank.o2r')
dank = [n for n in o2r.namelist() if not n.endswith('/')]
vanilla = set()
for h in (REPO / 'soh/assets').rglob('*.h'):
    vanilla.update(re.findall(r'"__OTR__([^"]+)"', h.read_text(errors='ignore')))
names = sorted(set(dank) | vanilla)

hashes = {}
for i in range(0, len(names), 2000):
    out = subprocess.run([CRC] + names[i:i + 2000], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        h, n = line.split(' ', 1)
        hashes[int(h, 16)] = n

SRC = REPO / 'soh/soh'


def table_bytes(path, name):
    """Size in bytes, at 8 per command, of the static Gfx table `name` in a C source file."""
    text = (SRC / path).read_text()
    body = re.search(r'static Gfx ' + name + r'\[\] = \{(.*?)\n\};', text, re.S).group(1)
    return 8 * len(re.findall(r'^\s*gs\w+\(', body, re.M))


# Per object: the segments its drawing code sets, and for display-list tables their size in bytes (None: any).
SEGMENTS = {
    'objects/object_osn': {  # EnDankOsn_Draw
        0x08: None, 0x09: None, 0x0C: table_bytes('Enhancements/MaskSalesman/EnDankOsn.c', 'sOpaRenderModeDL'),
    },
    'objects/dank_playas_mmlink': {0x08: None, 0x09: None, 0x0C: None},  # Player: eyes, mouth, cull list
}

OPS = {0x20: 'texture', 0x31: 'display list', 0x32: 'vertices', 0x35: 'branch', 0x36: 'matrix'}
G_ENDDL, G_SETTIMG, G_VTX, G_DL = 0xDF, 0xFD, 0x01, 0xDE
problems = []
checked = 0
for n in dank:
    d = o2r.read(n)
    if len(d) < 0x41 or d[4:8] != b'TLDO':
        continue
    checked += 1
    end = '<' if d[0] == 0 else '>'
    pos = 0x40 + 1
    pos = (pos + 7) & ~7
    while pos + 8 <= len(d):
        w0, w1 = struct.unpack(end + 'II', d[pos:pos + 8])
        op = w0 >> 24
        pos += 8
        if op in OPS or op == 0x33:  # two-slot commands; G_MARKER's second slot is not a name
            h0, h1 = struct.unpack(end + 'II', d[pos:pos + 8])
            pos += 8
            if op != 0x33:
                h = (h0 << 32) | h1
                if h not in hashes and h != 0:
                    problems.append(f'{n}: {OPS[op]} {h:016X} is in no archive')
                elif h == 0:
                    problems.append(f'{n}: {OPS[op]} with no name (hash 0)')
        elif op in (G_SETTIMG, G_VTX, G_DL):
            seg, off = w1 >> 24, w1 & 0x00FFFFFE
            what = {G_SETTIMG: 'texture', G_VTX: 'vertices', G_DL: 'display list'}[op]
            allowed = SEGMENTS.get(n.rsplit('/', 1)[0], {})
            if seg not in allowed:
                problems.append(f'{n}: {what} from segment 0x{seg:02X} (0x{w1:08X}), which its drawing code never sets')
            elif op == G_DL and allowed[seg] is not None and off + 16 > allowed[seg]:
                problems.append(f'{n}: display list at segment 0x{seg:02X} offset 0x{off:X}, '
                                f'past the {allowed[seg]}-byte table there')
        if op == G_ENDDL:
            break
    else:
        # libultraship's loader reads to G_ENDDL; past the end of the file it throws out_of_range, which nothing
        # catches (the game aborts). Majora's Mask lists that end in gsSPBranchList export without one.
        problems.append(f'{n}: no G_ENDDL (loading it aborts the game)')

seen = {}
for p in problems:
    seen.setdefault(p.split(':')[0].rsplit('/', 1)[0], []).append(p)
for obj, ps in seen.items():
    print(f'{obj}: {len(ps)} problem(s)')
    for p in ps[:6]:
        print('   ', p)
print(f'{checked} display lists checked, {len(problems)} problems')
sys.exit(1 if problems else 0)
