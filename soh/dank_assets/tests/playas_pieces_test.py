#!/usr/bin/env python3
"""Checks that the play-as tables in CouchCoop.cpp match the assets: every model piece they name is in dank.o2r
for every play-as model, every face texture is there for models with a face, and every Young Link display list
they map from is one Link's object declares.

    python3 soh/dank_assets/tests/playas_pieces_test.py
"""
import re, sys, zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
src = (REPO / 'soh/soh/Enhancements/coop/CouchCoop.cpp').read_text()
o2r = set(zipfile.ZipFile(REPO / 'Android/app/src/main/assets/dank.o2r').namelist())
link_xml = (REPO / 'soh/assets/xml/N64_NTSC_10/objects/object_link_child.xml').read_text()
link_h = (REPO / 'soh/assets/objects/object_link_child/object_link_child.h').read_text()


def link_resource(symbol):
    """The resource name a Young Link symbol loads (the header maps symbols to paths; a few are spelled apart)."""
    m = re.search(r'char ' + symbol + r'\[\] = (\w+);', link_h)
    d = m and re.search(r'#define ' + m.group(1) + r' "__OTR__objects/object_link_child/(\w+)"', link_h)
    return d.group(1) if d else None


def table(name):
    m = re.search(name + r'\[\] = \{(.*?)\n\};', src, re.S)
    assert m, name
    return m.group(1)


models = re.findall(r'\{ "(\w+)", "(\w+)", (true|false) \}', table('kPlayas'))
limbs = re.findall(r'\{ PLAYER_LIMB_\w+, "(\w+)" \}', table('kPlayasLimbs'))
pieces = re.findall(r'\{ (gLinkChild\w+), "(\w+)" \}', table('kPlayasPieces'))
failures = []
assert len(models) == 2 and len(limbs) == 15 and len(pieces) > 40, (len(models), len(limbs), len(pieces))
for _, obj, face in models:
    for piece in limbs + [p for _, p in pieces]:
        if f'objects/{obj}/gPlayas_{piece}' not in o2r:
            failures.append(f'{obj}: no gPlayas_{piece}')
    if face == 'true':
        for tex in [f'gPlayasEye{i}Tex' for i in range(8)] + [f'gPlayasMouth{i}Tex' for i in range(4)]:
            if f'objects/{obj}/{tex}' not in o2r:
                failures.append(f'{obj}: no {tex}')
for vanilla, _ in pieces:
    res = link_resource(vanilla)
    if res is None or f'Name="{res}"' not in link_xml:
        failures.append(f'{vanilla} is not in object_link_child')
print(f'{len(models)} models, {len(limbs)} joints, {len(pieces)} display lists checked')
if failures:
    print('\n'.join(failures))
    sys.exit(1)
print('ok')
