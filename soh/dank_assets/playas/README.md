# Play-as Young Link models

MM Link and Donald Duck, two ModLoader64 "play as" mods (`Child_MMLink.pak`, `Child_DonaldDuck.pak`), as co-op
characters for Young Link: in the launcher's Co-op screen, a player's **Young Link** choice. In the game, Link
is drawn as usual with each of his pieces swapped for the model's (`CouchCoop.cpp`, "Play-as models"): body
pieces by joint; hands, sheath, items and masks by which of Link's own display lists the game picked. So
they use the models' own fists, Kokiri Sword, shields, slingshot, boomerang, ocarinas, bottle, Deku Stick,
Goron Bracelet and masks. MM Link also brings its own eyes and mouth.

- `src/<object>.zobj`: the mods' OoT child objects (`object_link_child.zobj` in MM Link's .pak, `ChildOOT.zobj`
  in Donald Duck's), unpacked from the .pak (a "ModLoader64" header, then deflate-compressed files).
  zzplayas objects: Link's skeleton at 0x53A8 and, at 0x50D0, a table of branch display lists, one per
  piece the game asks for (the Z64-CustomPlayerModels child map).
- `make_playas_xml.py`: writes the ZAPD XML naming those pieces `gPlayas_<PIECE>` and every display list they
  reach, plus the face textures and the gameplay_keep textures they use.
- `convert.sh [work dir]`: builds ZAPD with the OTR exporter, converts both into `out/objects/`, and rebuilds
  `Android/app/src/main/assets/dank.o2r`. No ROM needed.
- `../tests/playas_pieces_test.py`: checks the tables in `CouchCoop.cpp` against dank.o2r.

To add another child play-as model: put its child .zobj in `src/` as `dank_playas_<id>.zobj`, add it to
`MODELS` in `convert.sh` and to `kPlayas` in `CouchCoop.cpp` (face: true if its head uses segments 8/9), and
add `<id>` to the Young Link choices in `LauncherActivity.java`.
