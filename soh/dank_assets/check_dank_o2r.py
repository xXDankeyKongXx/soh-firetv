#!/usr/bin/env python3
"""Checks that dank.o2r holds the given resources, each a libultraship resource of a known type
(binary, or XML as alt-assets mods are).

    python3 soh/dank_assets/check_dank_o2r.py Android/app/src/main/assets/dank.o2r objects/object_osn/... ...

Exits 1 (and says which) if any path is missing or isn't a resource of a type the mod uses.
"""
import struct, sys, zipfile

TYPES = {
    0x4F534B4C: 'OSKL',  # skeleton
    0x4F534C42: 'OSLB',  # skeleton limb
    0x4F414E4D: 'OANM',  # animation
    0x4F444C54: 'ODLT',  # display list
    0x4F565458: 'OVTX',  # vertices
    0x4F544558: 'OTEX',  # texture
    0x4F534D50: 'OSMP',  # audio sample
    0x4F4D5458: 'OMTX',  # matrix
    0x4F415252: 'OARR',  # array
}


def check(archive, paths):
    bad = 0
    with zipfile.ZipFile(archive) as z:
        names = set(z.namelist())
        for p in paths:
            if p not in names:
                print(f'MISSING {p}')
                bad += 1
                continue
            data = z.read(p)
            kind = struct.unpack_from('<I', data, 4)[0] if len(data) >= 64 else None
            if data.startswith(b'<'):  # XML resource (alt-assets mods): its root element is its type
                tag = data[1:data.find(b' ')].decode(errors='replace')
                if tag in ('DisplayList', 'Vertex', 'Skeleton', 'SkeletonLimb'):
                    print(f'XML  {p} ({tag})')
                else:
                    print(f'BADTYPE {p} (XML {tag})')
                    bad += 1
            elif kind in TYPES:
                print(f'{TYPES[kind]} {p}')
            elif p.endswith('.wav') and data[:4] == b'RIFF':
                print(f'WAV  {p}')
            else:
                print(f'BADTYPE {p} ({kind:#x})' if kind is not None else f'SHORT {p}')
                bad += 1
    return bad


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    sys.exit(1 if check(sys.argv[1], sys.argv[2:]) else 0)
