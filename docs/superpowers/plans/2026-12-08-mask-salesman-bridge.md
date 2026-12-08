# Happy Mask Salesman on the Kokiri Forest Bridge Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Majora's Mask's Happy Mask Salesman stands on the Lost Woods bridge for Young Link and sells Romani's,
the Postman's and Kafei's Masks, which live in the Quest Bag and can be worn.

**Architecture:** Majora's Mask assets are converted once on a Linux dev box (host-built ZAPD + OTRExporter with
`Game="MM"` XMLs from zeldaret/mm) and packed into the bundled `dank.o2r`, referenced by `__OTR__` path like the
Quest Bag icons. Game code lives in a new `soh/soh/Enhancements/MaskSalesman/` module (a custom actor registered
through `ActorDB`, messages, items, save bits), plus small hooks in the player, kaleido, cow and shop code, in the
same style as the Scooter.

**Tech Stack:** C/C++ (Ship of Harkinian 9.0.2, libultraship), Python 3 asset scripts, ZAPDTR/OTRExporter (host
build), GitHub Actions APK build (`.github/workflows/firetv-apk.yml`).

**Spec:** `docs/superpowers/specs/2026-12-08-mask-salesman-bridge-design.md`

**Order:** Task 1, then Task 8 (the host harness the later checks use), then Tasks 2-7.

## Global Constraints

- Majora's Mask source: `/home/user/roms/mm.us.z64`, sha1 `d6133ace5afaa0882cf214cf88daba39e266c078`. Never commit a ROM.
- zeldaret/mm pinned to one commit, recorded in `soh/dank_assets/mm/README.md`; only its XMLs and tools are used.
- Dialogue, verbatim:
  - First talk: "I see you've found me again! Make sure in your travels you keep your eyes out for more masks. Here you may purchase any of these ones!"
  - Later talks: "Greetings friend! Would you like to buy any masks?" with Yes / No.
  - No: "I hope you bring joy and happiness to everyone!"
- Prices: Romani's Mask 99, Postman's Mask 50, Kafei's Mask 50 Rupees.
- Young Link only: the salesman, buying, and wearing the masks.
- Save data only in the "dankMod" section's `dankFlags` (u8). Bits 0-1 are taken (bag, scooter). New bits:
  `QUEST_BAG_FLAG_MET_SALESMAN (1 << 2)`, `QUEST_BAG_FLAG_BRIDGE_TALKED (1 << 3)`, `QUEST_BAG_FLAG_HAS_MASK_ROMANI (1 << 4)`,
  `QUEST_BAG_FLAG_HAS_MASK_POSTMAN (1 << 5)`, `QUEST_BAG_FLAG_HAS_MASK_KAFEI (1 << 6)`. Old saves load with them clear.
- Every push to `firetv` must build green in the "Fire TV APK" workflow before the next task's push.
- Commits end with the session's Co-Authored-By / Claude-Session lines.

## Review Focus

1. **NPCs reacting to the new masks:** `sReactionTextIds[][PLAYER_MASK_MAX]` (z_face_reaction.c) grows with
   `PLAYER_MASK_MAX`; the new columns must hold each row's no-mask text, not 0, or every NPC says message 0 to a
   masked Link. Test in Task 5.
2. **Leaving a mask on when the item is taken off C:** z_player.c:2528 drops `currentMask` when its item isn't on
   C/D-pad; the new masks must map item -> item action so this still works (and with "Persistent Masks" on). Task 5.
3. **Not enough rupees / exactly 99 Rupees:** Young Link's wallet tops out at 99; Romani's Mask must sell at exactly
   99 and refuse at 98. Task 7.
4. **Old saves and Adult Link:** a save that already borrowed a mask must count as having met him; as Adult Link the
   bridge stays empty, including after saving and reloading there. Task 7.
5. **Quest Bag order from an older save:** `dankInvOrder` saved before this update must still validate and show the
   masks in bag cells 29-31 once bought, without moving anything the player arranged. Task 4.

---

### Task 1: Majora's Mask asset pipeline into dank.o2r

**Files:**
- Create: `soh/dank_assets/mm/README.md` (zeldaret/mm commit, ROM sha1, how to run)
- Create: `soh/dank_assets/mm/extract_mm.sh`
- Create: `soh/dank_assets/mm/xml/object_osn.xml`, `object_mask_romerny.xml`, `object_mask_posthat.xml`,
  `object_mask_kerfay.xml`, `icon_masks.xml` (copied from zeldaret/mm `assets/xml/`, `Game="MM"`, trimmed to what's used)
- Create: `soh/dank_assets/mm/out/` (committed ZAPD/OTRExporter resource files)
- Modify: `soh/dank_assets/make_dank_o2r.py` (also pack everything under `mm/out/`)
- Create: `soh/dank_assets/check_dank_o2r.py`
- Modify: `Android/app/src/main/assets/dank.o2r` (rebuilt)

**Interfaces:**
- Produces resource paths in dank.o2r (later tasks reference them as `"__OTR__<path>"`):
  `objects/object_osn/gHappyMaskSalesmanSkel`, its animations `objects/object_osn/gHappyMaskSalesmanIdleAnim` and
  `.../gHappyMaskSalesmanTalkAnim` (names from the MM XML), `objects/object_mask_romerny/gRomaniMaskDL`,
  `objects/object_mask_posthat/gPostmanHatDL`, `objects/object_mask_kerfay/gKafeiMaskDL`,
  `textures/dank_mod/gRomaniMaskIconTex`, `gPostmanHatIconTex`, `gKafeiMaskIconTex` (32x32 RGBA32), and
  `textures/dank_mod/g<Mask>ItemNameENGTex` (IA4 names). Exact symbol names follow the MM XMLs; record them in README.md.

- [ ] **Step 1:** Write `check_dank_o2r.py <o2r> <path>...`: opens the zip, fails unless every path exists and its
  64-byte header's type is one of OSKL/OANM/ODLT/OVTX/OTEX/OSMP; prints each path and type.
- [ ] **Step 2:** Run it on the current `dank.o2r` with `objects/object_osn/gHappyMaskSalesmanSkel`. Expected: FAIL, missing.
- [ ] **Step 3:** `extract_mm.sh`: checks the ROM sha1, decompresses it with zeldaret/mm's `tools/decompress_baserom.py`,
  splits out the four object files and the icon/name archives, builds ZAPD + OTRExporter on the host (`apt-get install
  libsdl2-dev libspdlog-dev nlohmann-json3-dev libtinyxml2-dev libzip-dev`; CMake targets `ZAPD`, `OTRExporter`), runs
  them on the XMLs and writes resources into `mm/out/`. Icons and names go through the existing `rgba32`/`ia4`
  writers in make_dank_o2r.py, from PNGs ZAPD extracts.
- [ ] **Step 4:** Rebuild `dank.o2r`; rerun the check with all Interfaces paths. Expected: every path listed, right type.
- [ ] **Step 5:** Commit (scripts, XMLs, `mm/out/`, `dank.o2r`).

### Task 2: His voice clips

**Files:**
- Modify: `soh/dank_assets/mm/extract_mm.sh` (voice: samples behind `NA_SE_VO_OMVO00`-`06`, via zeldaret/mm's audio extraction, to 16-bit .wav)
- Create: `soh/soh/Enhancements/MaskSalesman/SalesmanVoice.cpp/.h`

**Interfaces:**
- Produces: `void SalesmanVoice_Play(Actor* actor, SalesmanVoiceClip clip)`, `enum SalesmanVoiceClip { SALESMAN_VOICE_GREET, SALESMAN_VOICE_GOODBYE }`.
- Resources: `audio/dank_mod/salesman_omvo0N.wav`.

- [ ] **Step 1:** Extract the seven clips; check each decodes (duration > 0.2 s, 1 channel) with a Python `wave` check.
- [ ] **Step 2:** Pick which clip is GREET and GOODBYE by how MM uses them (`z_en_osn.c` cues), note it in README.md.
- [ ] **Step 3:** Spike the playback route on the host build (Task 8 harness): first a custom streamed sequence on
  `SEQ_PLAYER_FANFARE` through `AudioCollection`, falling back to a custom sound-font sample. Keep the one that plays
  over the field music without stopping it; record the choice in SalesmanVoice.cpp.
- [ ] **Step 4:** Commit.

### Task 3: Save bits, items, get-items and messages

**Files:**
- Modify: `soh/soh/Enhancements/QuestBag/QuestBag.h` (flag bits from Global Constraints; pseudo slots
  `QUEST_BAG_SLOT_MASK_ROMANI 0x7C`, `..._POSTMAN 0x7D`, `..._KAFEI 0x7E`; text ids `TEXT_SALESMAN_FIRST 0x7F14`,
  `TEXT_SALESMAN_GREET 0x7F15`, `TEXT_SALESMAN_BYE 0x7F16`, `TEXT_SALESMAN_LIST 0x7F17`, `TEXT_SALESMAN_SOLD_OUT 0x7F18`,
  `TEXT_MASK_ROMANI_GET 0x7F19`, `TEXT_MASK_POSTMAN_GET 0x7F1A`, `TEXT_MASK_KAFEI_GET 0x7F1B`; `TEXT_DANK_LAST` = last)
- Modify: `soh/include/z64item.h` (`ITEM_MASK_ROMANI 0x9E`, `ITEM_MASK_POSTMAN 0x9F`, `ITEM_MASK_KAFEI 0xA0`;
  `GI_MASK_ROMANI 0x90`, `GI_MASK_POSTMAN 0x91`, `GI_MASK_KAFEI 0x92`, all above `GI_MAX`)
- Create: `soh/soh/Enhancements/MaskSalesman/MaskSalesman.cpp/.h` (messages, get-item entries, `RegisterHooks`)
- Modify: `soh/soh/Enhancements/mods.cpp` (call `MaskSalesman_RegisterHooks()`), `src/code/z_parameter.c`
  (Item_Give / `Inventory_...` paths beside the Scooter's), `src/code/z_inventory.c` (icon table),
  `src/code/z_message_PAL.c` (32x32 dank icons), `kaleido_scope_PAL.c` (`AGE_REQ_CHILD`, item names)

**Interfaces:**
- Produces: `u8 MaskSalesman_HasMask(u8 item)`, `u8 MaskSalesman_HasMet(void)`, `void MaskSalesman_SetMet(void)`,
  `void MaskSalesman_GiveMask(u8 item)` (C linkage, in MaskSalesman.h).
- Consumes: Task 1 icon/name paths; Task 1 mask DLs for the get-item draw (a `drawFunc` like `DankScooter_DrawGetItem`).

- [ ] **Step 1:** Implement; messages copy the dialogue exactly. List text: three choices
  `Romani's Mask  99 Rupees / Postman's Mask  50 Rupees / Kafei's Mask  50 Rupees`, bought ones as "Sold out".
- [ ] **Step 2:** Push to `firetv`; the APK workflow must be green.
- [ ] **Step 3:** Commit (already done by the push).

### Task 4: Masks in the Quest Bag and on C buttons

**Files:**
- Modify: `soh/soh/Enhancements/QuestBag/QuestBag.cpp` (display slots 29-31 -> the three pseudo slots when owned),
  every place `QUEST_BAG_SLOT_SCOOTER` is special-cased (`grep -rn QUEST_BAG_SLOT_SCOOTER`), `z_kaleido_item.c`
  (child-only, assignable to C and D-pad)
- Modify: `QuestBag.h` header comment's display-slot table

**Interfaces:**
- Produces: `QuestBag_ItemAtPos(29..31)` returns the mask items once owned; `QuestBag_InvSlotAtPos` returns the
  pseudo slots.

- [ ] **Step 1:** Implement; order validation must accept an older save's `dankInvOrder` unchanged (Review Focus 5).
- [ ] **Step 2:** Push; green build.

### Task 5: Wearing the masks

**Files:**
- Modify: `soh/include/z64player.h` (`PLAYER_MASK_ROMANI`, `PLAYER_MASK_POSTMAN`, `PLAYER_MASK_KAFEI` after
  `PLAYER_MASK_TRUTH`; `PLAYER_IA_MASK_ROMANI`... after `PLAYER_IA_MASK_TRUTH`)
- Modify: `src/overlays/actors/ovl_player_actor/z_player.c` (item->item action table, the two per-IA function
  tables, `sMaskDlists` with the Task 1 DLs plus a head-fit matrix, mask equip at 3495)
- Modify: `src/code/z_face_reaction.c` (new columns = each row's `PLAYER_MASK_NONE` text)

- [ ] **Step 1:** Implement; tune each mask's offset/scale on Young Link's head on the host build (Task 8).
- [ ] **Step 2:** Host check: wear each, talk to a Kokiri (normal text), take it off C (mask drops), Persistent Masks on (stays).
- [ ] **Step 3:** Push; green build.

### Task 6: Romani's Mask milks cows

**Files:** Modify `src/overlays/actors/ovl_En_Cow/z_en_cow.c`.

- [ ] **Step 1:** When the talking Link wears `PLAYER_MASK_ROMANI`, take the same path as after Epona's Song
  (`func_809DF96C`'s song branch: textId 0x2006 and `GI_MILK` into an empty bottle).
- [ ] **Step 2:** Host check: Lon Lon cow, empty bottle -> Lon Lon Milk; no bottle -> the cow's usual reply.
- [ ] **Step 3:** Push; green build.

### Task 7: The salesman on the bridge

**Files:**
- Create: `soh/soh/Enhancements/MaskSalesman/EnDankOsn.c/.h` (custom actor: skeleton/anims from Task 1, talk, choices,
  buying, voice from Task 2), registered with `ActorDB::Instance->AddEntry` like `EnPartnerInit`
- Modify: `MaskSalesman.cpp` (spawn on scene load in `SCENE_LOST_WOODS`, bridge room, Young Link, `MaskSalesman_HasMet()`)
- Modify: `src/overlays/actors/ovl_En_Ossan/z_en_ossan.c` (`EnOssan_StartShopping`, mask shop: `MaskSalesman_SetMet()`)

**Interfaces:** Consumes everything above. Spawn position: the bridge's midpoint, read from the Lost Woods scene in
the host build; yaw faces the Kokiri Forest end.

- [ ] **Step 1:** `MaskSalesman_HasMet()` is true for the flag, or ITEMGETINF_38-3B, or any EVENTCHKINF_PAID_BACK_*_FEE,
  or a child trade item from ITEM_MASK_KEATON to ITEM_MASK_TRUTH (old saves, Review Focus 4).
- [ ] **Step 2:** Implement the actor: idle anim, talk anim while a textbox is up, GREET voice at each talk, BYE voice
  with the No line; first talk -> TEXT_SALESMAN_FIRST then the list and sets BRIDGE_TALKED; later talks -> GREET
  Yes/No; list choice -> price check (`gSaveContext.rupees >= price`, else the vanilla not-enough-rupees text),
  `Rupees_ChangeBy(-price)`, `Actor_OfferGetItem` with the GI id; sold-out choice -> TEXT_SALESMAN_SOLD_OUT.
- [ ] **Step 3:** Host check: met/not met, child/adult, 98 vs 99 rupees, each mask bought once, B leaves the list.
- [ ] **Step 4:** `FIRETV.md`: a "Happy Mask Salesman" section. Push; green build.

### Task 8: Host test harness (needed from Task 2 on)

**Files:** Create `tools/host_test/README.md`, `tools/host_test/build_host.sh`.

- [ ] **Step 1:** Build the Linux SoH on the dev box (same sources; Xvfb for headless screenshots), with the creative
  director's OoT ROM (same NTSC-U 1.2 as the TV) to generate `oot.o2r` and `dank.o2r` next to it.
- [ ] **Step 2:** A save-state-free route to the bridge: the in-game warp/debug menu to Lost Woods, screenshots via the harness.
- [ ] **Step 3:** Commit the scripts (never the ROM or generated o2r).
