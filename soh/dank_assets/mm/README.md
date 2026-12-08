# Majora's Mask assets

The Happy Mask Salesman on the Kokiri Forest bridge and the masks he sells come from Majora's Mask. They're
converted once, committed here (`out/`), and packed into the bundled `dank.o2r`, the same way the Peach model ships.

- **Source ROM:** Majora's Mask N64 US 1.0, sha1 `d6133ace5afaa0882cf214cf88daba39e266c078`. Never commit it.
- **Tools:** zeldaret/mm at `c632c7afa7c1501e44cff42e5f45f8ef14d40b69` (ROM splitting, archive unpacking, the XMLs in
  `xml/objects/`, which are its own with `Game="MM"` added), and this repo's ZAPDTR + OTRExporter built for Linux.
- **Rebuild:** `soh/dank_assets/mm/extract_mm.sh /path/to/mm.us.z64`. It rewrites `out/` and `dank.o2r`.

## What's in dank.o2r

| Path | What |
|---|---|
| `objects/object_osn/gHappyMaskSalesmanSkel` | His skeleton (flex, 18 limbs incl. the backpack) |
| `objects/object_osn/gHappyMaskSalesman*Anim` | His animations; `IdleAnim` is MM's "osn_wait" |
| `objects/object_osn/gHappyMaskSalesmanEye*Tex`, `...SmileTex`, `...FrownTex` | Face textures, set on segments 8 (eyes) and 9 (mouth) before drawing |
| `objects/object_mask_romerny/object_mask_romerny_DL_0007A0` | Romani's Mask, as worn |
| `objects/object_mask_posthat/object_mask_posthat_DL_000290` | The Postman's hat, as worn |
| `objects/object_mask_kerfay/gKafeisMaskDL` | Kafei's Mask, as worn |
| `textures/dank_mod/g{Romani,Postmans,Kafeis}MaskIconTex` | 32x32 RGBA32 menu icons |
| `textures/dank_mod/g{Romani,Postmans,Kafeis}MaskItemNameENGTex` | 128x16 IA4 menu names |
| `audio/dank_mod/salesman_omvo00.wav` ... `06.wav` | His voice (NA_SE_VO_OMVO00-06), 16 kHz mono, plain .wav |

## His voice

`NA_SE_VO_OMVO00`-`06` are sound-font 0 effects 445-451, samples 366-372 of sample bank 0 (`extract_mm.sh` step 4b).
They aren't named anywhere in the decomp (cutscenes play them), so the two the bridge uses were picked by their
shape (`SalesmanVoice.cpp`): OMVO01, five quick evenly spaced bursts (his quick laugh), when he greets Link, and
OMVO02, four slow spaced bursts (his slow laugh), when he says goodbye. The others: OMVO00 three short words (the
one MM's actor plays itself, in a Termina Field cutscene), OMVO03 a short breath, OMVO04-05 long held cries, OMVO06
two phrases. Swap the paths in `SalesmanVoice.cpp` if another clip suits better.

The Postman's Mask name is Majora's Mask's own lettering: "Postman's" from its "Postman's Hat" and "Mask" from
"Kafei's Mask" (`extract_icons.py`).
