#!/usr/bin/env python3
"""Checks that the mod's get-item IDs don't collide with the vanilla get-item table.

VanillaItemTable_Init (soh/soh/OTRGlobals.cpp) adds its entries as get-item IDs 1..N, and ItemTableManager's
AddItemEntry never replaces an entry that is already there. A mod item registered under an ID the vanilla table
already holds is silently dropped: it keeps the vanilla (empty) entry, whose draw ID 0 makes the get-item draw read
before its table (the Quest Bag chest crash, GI_QUEST_BAG 0x7E against the table's old GI_MAX placeholder).

    python3 soh/dank_assets/tests/dank_items_test.py
"""
import re, sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
otr = (REPO / 'soh/soh/OTRGlobals.cpp').read_text()
table = re.search(r'static GetItemEntry getItemTable\[\] = \{(.*?)\n    \};', otr, re.S).group(1)
table = re.sub(r'//[^\n]*', '', table)
vanilla = len(re.findall(r'\bGET_ITEM(?:_NONE\b|\()', table))

item_h = (REPO / 'soh/include/z64item.h').read_text()
dank = {m.group(1): int(m.group(2), 16) for m in re.finditer(r'#define (GI_\w+) (0x[0-9A-Fa-f]+)', item_h)}
max_gi = int(re.search(r'/\* (0x[0-9A-Fa-f]+) \*/ GI_MAX\b', item_h).group(1), 16)

problems = []
for name, gi in sorted(dank.items(), key=lambda kv: kv[1]):
    if gi <= vanilla:
        problems.append(f'{name} 0x{gi:02X} is already in the vanilla table (IDs 1..0x{vanilla:02X}): it would be dropped')
    if gi >= max_gi:
        problems.append(f'{name} 0x{gi:02X} is not below GI_MAX 0x{max_gi:02X}')
ids = list(dank.values())
for gi in set(ids):
    if ids.count(gi) > 1:
        problems.append(f'0x{gi:02X} is used by more than one mod item')

for p in problems:
    print(p)
print(f'vanilla get-item IDs 1..0x{vanilla:02X}; mod items {", ".join(f"{n} 0x{g:02X}" for n, g in dank.items())}')
print('ok' if not problems else f'{len(problems)} problem(s)')
sys.exit(1 if problems else 0)
