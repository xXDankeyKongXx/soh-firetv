#!/usr/bin/env python3
"""Writes the ZAPD XML for a ModLoader64 "play as" Young Link model (a zzplayas child .zobj), naming every piece
the game asks Link's object for: the LUT of branch display lists at 0x50D0 (body pieces, hands, sword, shields,
items, masks, see the Z64-CustomPlayerModels child map) and, when the head uses them, the face textures that
Link's draw puts in segments 8 (eyes) and 9 (mouth).

Textures the pieces take from gameplay_keep (segment 4: sword shine, Hylian Shield and Ocarina designs, bottle
glass...) are declared in a gameplay_keep <File> copied from SoH's own XML, so they point at the game's resources.

    make_playas_xml.py <object.zobj> <object name> <out.xml> <SoH gameplay_keep.xml> [texture offsets...]
"""
import re
import struct, sys

LUT = [  # name, offset (Z64-CustomPlayerModels zobj_checker child_map.ts)
    ('SHIELD_DEKU', 0x50D0), ('WAIST', 0x50D8), ('RTHIGH', 0x50E0), ('RSHIN', 0x50E8), ('RFOOT', 0x50F0),
    ('LTHIGH', 0x50F8), ('LSHIN', 0x5100), ('LFOOT', 0x5108), ('HEAD', 0x5110), ('HAT', 0x5118),
    ('COLLAR', 0x5120), ('LSHOULDER', 0x5128), ('LFOREARM', 0x5130), ('RSHOULDER', 0x5138),
    ('RFOREARM', 0x5140), ('TORSO', 0x5148), ('LHAND', 0x5150), ('LFIST', 0x5158), ('LHAND_BOTTLE', 0x5160),
    ('RHAND', 0x5168), ('RFIST', 0x5170), ('SWORD_SHEATH', 0x5178), ('SWORD_HILT', 0x5180),
    ('SWORD_BLADE', 0x5188), ('SLINGSHOT', 0x5190), ('OCARINA_FAIRY', 0x5198), ('OCARINA_TIME', 0x51A0),
    ('DEKU_STICK', 0x51A8), ('BOOMERANG', 0x51B0), ('SHIELD_HYLIAN_BACK', 0x51B8), ('BOTTLE', 0x51C0),
    ('MASTER_SWORD', 0x51C8), ('GORON_BRACELET', 0x51D0), ('FPS_RIGHT_ARM', 0x51D8),
    ('SLINGSHOT_STRING', 0x51E0), ('MASK_BUNNY', 0x51E8), ('MASK_GERUDO', 0x51F0), ('MASK_GORON', 0x51F8),
    ('MASK_KEATON', 0x5200), ('MASK_SPOOKY', 0x5208), ('MASK_TRUTH', 0x5210), ('MASK_ZORA', 0x5218),
    ('MASK_SKULL', 0x5220), ('SWORD_SHEATHED', 0x5248), ('SHIELD_DEKU_ODD', 0x5260),
    ('SHIELD_DEKU_BACK', 0x5278), ('SWORD_SHIELD_HYLIAN', 0x5290), ('SWORD_SHIELD_DEKU', 0x52A8),
    ('SHEATH0_HYLIAN', 0x52C0), ('SHEATH0_DEKU', 0x52D8), ('LFIST_SWORD', 0x52F8),
    ('LHAND_PEDESTALSWORD', 0x5310), ('LFIST_BOOMERANG', 0x5328), ('RFIST_SHIELD_DEKU', 0x5340),
    ('RFIST_SLINGSHOT', 0x5358), ('RHAND_OCARINA_FAIRY', 0x5370), ('RHAND_OCARINA_TIME', 0x5388),
    ('FPS_RARM_SLINGSHOT', 0x53A0),
]


def face_tluts(data, off, seen=None):
    """{segment: TLUT offset} for the textures the head loads from segments 8 and 9 (the TLUT loaded last before)."""
    seen = set() if seen is None else seen
    found, tlut = {}, None
    while off not in seen and off + 8 <= len(data):
        seen.add(off)
        w0, w1 = struct.unpack('>II', data[off:off + 8])
        op = w0 >> 24
        if op == 0xFD and ((w0 >> 21) & 7) == 0 and (w1 >> 24) == 6:
            tlut = w1 & 0xFFFFFF  # an RGBA16 image: the palette the next CI texture uses
        elif op == 0xFD and (w1 >> 24) in (8, 9) and ((w0 >> 21) & 7) == 2 and tlut is not None:
            found.setdefault(w1 >> 24, tlut)
        elif op == 0xDE and (w1 >> 24) == 6:
            found = {**face_tluts(data, w1 & 0xFFFFFF, seen), **found}
            if (w0 >> 16) & 0xFF == 1:
                break
        elif op == 0xDF:
            break
        off += 8
    return found


def reached_dls(data, starts):
    """Every segment-6 display list the given ones call or branch to (ZAPD only exports declared ones)."""
    todo, found = list(starts), set()
    while todo:
        off = todo.pop()
        while off + 8 <= len(data):
            w0, w1 = struct.unpack('>II', data[off:off + 8])
            op = w0 >> 24
            if op == 0xDE and (w1 >> 24) == 6:
                target = w1 & 0xFFFFFF
                if target not in found:
                    found.add(target)
                    todo.append(target)
                if (w0 >> 16) & 0xFF == 1:
                    break
            elif op == 0xDF:
                break
            off += 8
    return found


FMT = {0: 'rgba', 1: 'yuv', 2: 'ci', 3: 'ia', 4: 'i'}
SIZ = {0: 4, 1: 8, 2: 16, 3: 32}


def textures(data, dls):
    """{offset: (format, width, height, tlut offset or None)} for the segment-6 textures the display lists load.
    A load (SETTIMG + LOADBLOCK into some TMEM address) is matched to the render tile set at that address: its
    SETTILE gives the format and the line width, SETTILESIZE (when the list sets it) the size; otherwise the
    height comes from how much was loaded. TLUTs are 16-bit palettes."""
    sized, guessed, raw = {}, {}, {}
    for off in dls:
        pending = []  # CI textures waiting for their palette: the TLUT loaded when the next triangles draw
        img = tlut = None
        loaded = {}   # tmem -> (texture offset, bytes)
        tiles = {}    # render tile -> (tmem, fmt, siz, line)
        load_tile = (0, 0)  # tile 7: (tmem, siz)

        def guess(tmem):
            for tmem_r, fmt, siz, line in tiles.values():
                if tmem_r == tmem and tmem in loaded and line:
                    t, size = loaded[tmem]
                    bits = SIZ[siz]
                    w = line * 64 // bits
                    h = size * 8 // bits // w
                    if w and h and t not in guessed:
                        guessed[t] = (f'{FMT.get(fmt, "rgba")}{bits}', w, h, None)
                        if fmt == 2:
                            pending.append((guessed, t))

        while off + 8 <= len(data):
            w0, w1 = struct.unpack('>II', data[off:off + 8])
            op = w0 >> 24
            if op == 0xFD:
                img = (w1 & 0xFFFFFF) if (w1 >> 24) == 6 else None
            elif op == 0xF5:
                tile, tmem = (w1 >> 24) & 7, w0 & 0x1FF
                if tile == 7:
                    load_tile = (tmem, (w0 >> 19) & 3)
                else:
                    tiles[tile] = (tmem, (w0 >> 21) & 7, (w0 >> 19) & 3, (w0 >> 9) & 0x1FF)
                    guess(tmem)
            elif op == 0xF3 and img is not None:  # LOADBLOCK
                texels = ((w1 >> 12) & 0xFFF) + 1
                loaded[load_tile[0]] = (img, texels * SIZ[load_tile[1]] // 8)
                raw.setdefault(img, (f'rgba{SIZ[load_tile[1]]}', min(32, texels), max(1, texels // 32), None))
                guess(load_tile[0])
            elif op == 0xF0 and img is not None:  # LOADTLUT
                sized[img] = ('rgba16', ((w1 >> 14) & 0x3FF) + 1, 1, None)
                tlut = img
            elif op == 0xF2:  # SETTILESIZE
                tile = (w1 >> 24) & 7
                if tile in tiles and tiles[tile][0] in loaded:
                    tmem, fmt, siz, _ = tiles[tile]
                    w = ((w1 >> 12) & 0xFFF) // 4 + 1
                    h = (w1 & 0xFFF) // 4 + 1
                    t = loaded[tmem][0]
                    prev = sized.get(t)
                    if prev is None or prev[1] * prev[2] < w * h:
                        sized[t] = (f'{FMT.get(fmt, "rgba")}{SIZ[siz]}', w, h, None)
                        if fmt == 2:
                            pending.append((sized, t))
            elif op in (0x05, 0x06, 0x07):  # triangles: the textures loaded so far use the current palette
                for table, t in pending:
                    table[t] = table[t][:3] + (tlut,)
                pending = []
            elif op == 0xDF or (op == 0xDE and (w0 >> 16) & 0xFF == 1):
                break
            off += 8
        for table, t in pending:
            table[t] = table[t][:3] + (tlut,)
    # Loads never drawn (overwritten in TMEM first) still need a resource: the load's own size and format.
    return {**raw, **guessed, **sized}


def keep_textures(data, dls):
    """Offsets of the gameplay_keep (segment 4) textures the display lists load."""
    found = set()
    for off in dls:
        while off + 8 <= len(data):
            w0, w1 = struct.unpack('>II', data[off:off + 8])
            op = w0 >> 24
            if op == 0xFD and (w1 >> 24) == 4:
                found.add(w1 & 0xFFFFFF)
            elif op == 0xDF or (op == 0xDE and (w0 >> 16) & 0xFF == 1):
                break
            off += 8
    return found


def main():
    zobj, name, out, keep_xml = sys.argv[1:5]
    only = {int(a, 16) for a in sys.argv[5:]}  # textures ZAPD didn't find on its own (texDecl == nullptr)
    data = open(zobj, 'rb').read()
    assert data[0x5000:0x500B] == b'MODLOADER64', 'not a ModLoader64 play-as object'
    lut = {off for _, off in LUT}
    dls = lut | reached_dls(data, lut)
    lines = ['<Root>']
    keep = keep_textures(data, dls)
    if keep:
        decls = open(keep_xml).read()
        lines.append('    <File Name="gameplay_keep" Segment="4">')
        for off in sorted(keep):
            m = re.search(r'^\s*(<Texture [^>]*Offset="0x' + f'{off:X}' + r'"[^>]*/>)', decls, re.M | re.I)
            if not m:
                sys.exit(f'{name}: gameplay_keep has no texture at 0x{off:X}')
            lines.append('        ' + m.group(1))
        lines.append('    </File>')
    lines.append(f'    <File Name="{name}" Segment="6">')
    for part, off in LUT:
        lines.append(f'        <DList Name="gPlayas_{part}" Offset="0x{off:X}"/>')
    for off in sorted(dls - lut):
        lines.append(f'        <DList Name="gPlayasDL_{off:06X}" Offset="0x{off:X}"/>')
    tex = textures(data, dls)
    for off in sorted(only):
        if off not in tex:
            sys.exit(f'{name}: no load found for the texture at 0x{off:X}')
        fmt, w, h, tl = tex[off]
        extra = f' TlutOffset="0x{tl:X}"' if tl is not None else ''
        lines.append(f'        <Texture Name="gPlayasTex_{off:06X}" Format="{fmt}" Width="{w}" Height="{h}" '
                     f'Offset="0x{off:X}"{extra}/>')
        print(f'  texture 0x{off:X}: {fmt} {w}x{h}' + (f' tlut 0x{tl:X}' if tl is not None else ''))
    faces = face_tluts(data, 0x5110)
    if 8 in faces:  # eyes: 8 CI8 64x32 textures from 0 (open, half, closed, left, right, shock, 2 more)
        for i in range(8):
            lines.append(f'        <Texture Name="gPlayasEye{i}Tex" Format="ci8" Width="64" Height="32" '
                         f'Offset="0x{i * 0x800:X}" TlutOffset="0x{faces[8]:X}"/>')
    if 9 in faces:  # mouths: 4 CI8 32x32 textures from 0x4000
        for i in range(4):
            lines.append(f'        <Texture Name="gPlayasMouth{i}Tex" Format="ci8" Width="32" Height="32" '
                         f'Offset="0x{0x4000 + i * 0x400:X}" TlutOffset="0x{faces[9]:X}"/>')
    lines += ['    </File>', '</Root>', '']
    open(out, 'w').write('\n'.join(lines))
    print(name, 'faces:', {k: hex(v) for k, v in faces.items()}, 'gameplay_keep:', [hex(k) for k in sorted(keep)])


main()
