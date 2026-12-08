# Ship of Harkinian: Fire TV build

Tuned for the **Insignia F50 4K Fire TV (NS-43F501NA26, Fire OS 8.1 / Android 11)** and similar 2 GB Fire TV
smart TVs and sticks. It works on any Android-based Fire TV (Fire OS 7 or 8). Vega OS sticks can't sideload, so
they aren't supported.

## Tuned for the Insignia F50

| On this TV | What the build does |
|---|---|
| A 32-bit OS, like every Fire TV smart TV | Builds `armeabi-v7a`. The original APK was 64-bit only and can't install |
| Fire OS 8.1 has no "All files access" screen | Targets SDK 29 with legacy storage, so the normal permission prompt works |
| A budget MediaTek chip with about 2 GB of RAM | RAM is checked at launch. At 2.5 GB or less, the game renders to a 1280×720 surface and the TV's scaler upscales it to the 4K panel at no GPU cost. Larger devices get 1080p |
| A Mali-class GPU | The first-run preset uses hardware bilinear filtering instead of the shader-based 3-point filter (one texture read instead of three), with MSAA off and 20 fps logic (stock) |
| A built-in 60 Hz panel with picture processing | Requests the TV's low-latency game picture mode (`preferMinimalPostProcessing`) |
| A 43" screen viewed from the couch | The Enhancements menu is set to 1.5× scale, with remote and gamepad navigation on |
| Often no gamepad | The remote can play the whole game (see below) |
| No touchscreen | The touch overlay is hidden |

The preset is written to `SOH/shipofharkinian.json` on first run. It only fills in settings you haven't changed.
To reset them, launch once with `--ez applyTvPreset true`. If the game runs smoothly, try **Settings → Graphics**:
set Interpolation FPS to 30 or 60, or switch the texture filter back to 3-point for N64-accurate textures.

## Playing with the remote

| Remote | Game |
|---|---|
| D-pad | Move. It also navigates the Enhancements menu |
| Select (center) | A |
| Back | B |
| Play/Pause | Start |
| Rewind | Z (hold to target) |
| Fast-forward | R (shield) |
| Menu ≡, tap then D-pad | C-up, C-left, C-down or C-right. A yellow **C** badge shows while it's armed |
| Menu ≡, hold | Opens or closes the Enhancements menu |

Home still exits. A Bluetooth gamepad works at the same time, and both control player 1, so pair one for
combat-heavy sections. The remote can only press one direction at a time, so movement is 4-way. Z-targeting helps.

## Enhancements menu with a controller or remote

The menu now opens with the cursor already on it, and you can move across the tabs, the sidebar and the settings
columns in one continuous grid. Before, a controller couldn't get from one panel to the next.

| Action | Gamepad | Remote |
|---|---|---|
| Open or close the menu | Select/Back | Hold Menu ≡ (tap Menu ≡ also closes it) |
| Move the cursor | D-pad | D-pad |
| Choose or change a setting | A | Select |
| Back out (closes the menu when there's nothing to back out of) | B | Back |
| Next or previous top tab | RB / LB | Play/Pause (next) |
| Next or previous sidebar section | RT / LT | Fast-forward / Rewind |
| Adjust a slider | D-pad left or right while it's highlighted | D-pad left or right |

The highlighted item has a thick gold outline so it's easy to find from the couch.

The menu now fits the TV: it's sized from the game's actual picture size (the 480p/720p/1080p render resolution),
as if it were a 1280×720 window, and kept inside the middle 94% of the screen in case the TV crops the edges.
**Settings → ImGui Menu Scaling** (Small / Normal / Large / X-Large) makes it a bit smaller or bigger than that.
Before, it used a fixed 2–3× zoom meant for phones, which overflowed the screen at TV render resolutions.

A hint bar at the bottom of the menu shows these buttons. The game ignores controller input while the menu is open.
The remote and a Bluetooth gamepad can both drive the menu at the same time. Before, the menu followed only one
controller.

## Couch co-op (experimental)

Set up in the launcher under **Co-op**: turn it on (co-op is for 2 players), then give each player a name (up to 8
characters, shown over their head), a tunic color and a hair color. Settings are the `gCoop.*` CVars.

- Player 2 is a real, playable Link (the same technique as Dark Link): walk, jump, roll, sword, shield,
  Z-targeting and items. Player 1 keeps the main camera, the pause menu and the shared hearts.
- **Own items:** Player 2 presses **Start** to open their own item menu (in their half when split). Move
  with the stick, then press a C button or a D-pad direction to put the highlighted item there (again to take it off).
  **Warp to P1** brings them back to Player 1; **B** or **Start** closes. Their Link stands still while it's open.
  Choices are saved in `gCoop.P2.Items`.
- **Carrying each other:** walk up to another player, face them and press **A** to lift them overhead, like a pot.
  Press **A** again to throw them (while moving) or set them down (standing still). The player being carried can
  press **A** to wriggle free. Player 2 can carry Player 1 too.
- **Character models:** each player picks a model for Young Link and for Adult Link separately
  (`gCoop.P<n>.ChildModel` / `AdultModel`). Young Link can be **Saria**, **Mido** or **Malon**. They're put on Young Link's own skeleton: Link is drawn
  without his body pieces (his hands, sword, shield, items and masks stay), and the character's pieces are drawn on
  his matching joints, so they use all of Link's animations. Heads and pieces with no Link counterpart (Malon's dress) hang
  from their parent in the character's resting pose.
  **Saria and Mido have their own color options** (hair, outfit, boots/shoes; "Original" keeps theirs), shown under
  the player when one of them is picked (`gCoop.P<n>.Saria.Hair` etc., 0xRRGGBB or -1). The parts are found by
  their textures in the character's display lists, and the game's grayscale tint (the one Link's hair color uses)
  turns them the chosen color. Malon has none.
  Young Link can also be **MM Link** or **Donald Duck** (`mmlink` / `donald`), from two ModLoader64 play-as mods
  (`soh/dank_assets/playas/`, packed into dank.o2r). These are Link's own skeleton with other pieces, so Link is
  drawn as usual with every piece swapped for the model's: body pieces by joint, and hands, sheath, items and masks by
  which of Link's display lists the game picked. They hold and wear their own Kokiri Sword, shields, slingshot,
  boomerang, ocarinas, bottle, Deku Stick, Goron Bracelet and masks; MM Link has his own eyes and mouth too. The
  Majora's Mask masks (Romani's, Postman's, Kafei's) stay the same models on everyone.
  **Classic Link** (`classic`, a SoH model mod: Classic Young Link and Classic Adult Link) can be picked for Young or
  Adult Link: his own body, face and proportions, with Link's own hands, sheath and items (Adult Link's hands,
  gauntlets, boots and belt recoloured with the mod's palettes for that player only). Every model's limbs sit on
  its own skeleton's joints (`PlayasJoints.h`), so Donald Duck's short arms hold his hands where they belong.
  Installed Link model mods (.o2r/.zip with `object_link_boy`/`object_link_child`) are listed too and the pick is
  saved; drawing those per player is still to come.
- **Imported characters:** **Co-op → Import character from Download…** turns a model .zip in the TV's Download
  folder (an .obj with its .mtl and textures, as model sites provide) into a character for Young or Adult Link. **Peach** (Mario Party model ripped by Alec Pike) comes built in (`Android/app/src/main/assets/coop_characters/peach.cpsk`, copied to the device by the launcher)
  (`SOH/coop_characters/<id>.cpsk`, picked as `custom:<id>`). It stays on the TV; nothing is added to the app or
  this repository (ripped models belong to their game's owner). The importer (`CharacterImporter.java`) cuts the
  model into parts that follow Link's joints (separate pieces whole, a single mesh per triangle, by height and side;
  a wide skirt follows the waist), turns it to face forward when the arms sit behind the body, and splits textures
  into 64×64 tiles. In the game, the first time a Link with a character stands still for half a second, his joints
  are recorded; the character is then sized so its neck sits at Link's and drawn on his joints, with Link's hands,
  sword, shield and items kept.
- **Pause menu:** Player 1's pause menu works as usual and shows a strip along the bottom with every player's name
  (in their tunic color) and hearts. While it's open, Player 2 can still press Start and set their own items.
- Items Player 2 can use: Deku Sticks, Deku Nuts, bombs, Bombchus, slingshot, boomerang, bow (plain arrows),
  hookshot/longshot and Megaton Hammer. The item bag and ammo are shared. Items that act on the whole game (ocarina,
  bottles, masks, magic spells, Lens of Truth, magic arrows) stay Player 1's. Aiming shows a first-person view in
  Player 2's half.
- Player 2 has their own health. **Downed, not out:** a player (Player 1 included) who runs out of hearts falls
  down while the other player is still standing. Stand next to them and **hold A for 3 seconds** to revive them with half
  their hearts; a "Hold A to revive" prompt with a progress bar shows when you're close enough. **Tap A** instead to
  pick them up (they stay lying down) and tap again to throw or set them down; reviving only works while they're
  lying on the ground. When both are down,
  Player 1's normal death runs (a bottled fairy still saves them), then game over. Player 1 falls straight to the
  normal death when carrying a fairy, in water, or hanging from a ledge or ladder. Anyone who falls out of the level or ends up far behind is pulled back to
  Player 1.
- Controllers: with a gamepad for everyone, gamepads go to players 1 and 2 in connection order. With one gamepad fewer,
  Player 1 plays with the remote and the gamepad goes to Player 2.
- Player 1's color shows on the Kokiri tunic only, so Goron and Zora tunics still look like what they are.
- With co-op on, the other controllers no longer reach the original game's debug features (frame advance, language switch,
  camera debug keys).
- Code: `soh/soh/Enhancements/coop/CouchCoop.cpp`, plus small hooks in `z_actor.c` (spawning, and pointing
  `GET_PLAYER` at the right Link while its arrows/bombs/hookshot update), `z_player.c` (item buttons) and
  `z_player_lib.c` (colors).

## Quest Bag and Scooter (from dank-oot-mod)

- **Quest Bag**: a small chest in Link's house (not in randomizer saves). Once found it takes the child trade
  item's spot on Select Item; **A** on it opens a 3x3 bag. The child and adult trade items move into it, and it also
  shows Gerudo's Card and the Stone of Agony once you have them.
- **Rearranging**: hold **A** for 3 seconds on any item to pick it up, move the cursor anywhere (empty spots too, or
  onto the bag to open it), **A** drops it (swapping), **B** puts it back. Only the layout changes; it's kept in the
  save file.
- **Co-op**: once Player 1 has the bag, Player 2 gets a Quest Bag entry at the end of their own item menu that
  shows the bag as Player 1 arranged it, so Player 1 can put items there to point at what's needed. Anything there
  that the player can use goes on their C or D-pad buttons as usual.
- **Scooter**: sold once at the Kokiri Shop for 99 rupees, in place of the 10 arrows. Child Link only, C buttons
  only. Press its C button to hop on or off. Hold **A** to pump, tap **A** to ollie, **B** brakes, the stick steers;
  the D-pad does tricks (right/left tailwhips, up backflip, hold down for a no-footer). Land crooked and Link bails.
  Player 1 only.

## Happy Mask Salesman on the Kokiri Forest bridge

After Young Link has met the Happy Mask Salesman in his Castle Town shop (or borrowed a mask there, on older saves),
the salesman from Majora's Mask, with his MM model, animations, face and voice, waits in the middle of the bridge
between Kokiri Forest and Hyrule Field. He isn't there for Adult Link.

- First talk: "I see you've found me again! Make sure in your travels you keep your eyes out for more masks. Here you
  may purchase any of these ones!", then his masks. Later: "Greetings friend! Would you like to buy any masks?" with
  Yes / No; No (or B) gets "I hope you bring joy and happiness to everyone!".
- Masks: **Romani's Mask** 99 Rupees (wear it and talk to a cow to get milk, as after Epona's Song), the
  **Postman's Mask** 50 and **Kafei's Mask** 50 (both for looks). Each is sold once; bought masks show "Sold out".
- They go in Quest Bag cells 29-31, Young Link only, and can be put on C or the D-pad and worn like OoT's masks.
- Assets: converted once from a Majora's Mask ROM and shipped in dank.o2r (`soh/dank_assets/mm`).
- Where he stands, how the masks sit on Link's head and which laugh plays when are worked out without being seen on
  a TV yet: play-test notes welcome.

## Hero's Shield (from Majora's Mask)

The Castle Town Bazaar sells Majora's Mask's **Hero's Shield** for 150 Rupees, once, where the Recovery Heart was.

- Young Link only. It works like MM's: a metal shield, held and blocked with like the Deku Shield (it bounces Deku Nuts
  and Octorok rocks back), but fire doesn't burn it. A Like Like still swallows it and gives it back when killed.
- Drawn with MM's own model, in Link's hand and on his back, and as the get-item model on the shelf and over his head.
- Equipment Subscreen: it takes the Mirror Shield's slot while Link doesn't have that. A row with more than three
  items (all four shields) scrolls left and right: move past its first or third item, and little arrows show which
  way there's more.
- Assets: `soh/dank_assets/mm` (object_mm_link_child, object_mm_gi_shield_2, its icon and name), in dank.o2r.

## Voice (Alexa)

Fire TV doesn't let apps add their own Alexa phrases. It does send Alexa's media commands to the app on screen,
so those control the menu. Press the remote's voice button and say:

| Say | Does |
|---|---|
| "Alexa, pause" (or "stop") | Opens the Enhancements menu |
| "Alexa, play" (or "resume") | Closes it |
| "Alexa, next" / "Alexa, previous" | Next or previous menu tab (opens the menu first) |
| "Alexa, fast forward" / "Alexa, rewind" | Next or previous sidebar section |
| "Alexa, move down" / "Alexa, select" | Moves the cursor and chooses. This is Fire TV's own voice D-pad, where Amazon enables it |

**To say "Alexa, open enhancement menu":** in the Alexa phone app, go to **More → Routines → +**.
- **When this happens:** Voice → `open enhancement menu`
- **Add action:** Fire TV (or Devices → this TV) → **Pause**. If your app doesn't list Pause, use
  **Customized** and type `pause`.
- **From:** Brett's Fire TV

Saying the phrase then runs Pause on the TV, which opens the menu. You can add `close enhancement menu` → Play the same way.

Testing without speaking (the app logs each command it receives):
```
adb shell cmd media_session dispatch pause    # or: play, next, previous, fast-forward, rewind
adb logcat -s SoH-Voice
```

## Other fixes

- **Fire OS 7 setup:** the app never continued after the storage permission prompt, leaving a black screen. Fixed.
- **ROM selection:** there's no system file picker, so this is now a remote-friendly list of ROMs found in SOH,
  Download, ROMs and roms/n64, and on USB drives. Cancelling never leaves the game hanging.
- **Launcher:** the app appears in the TV launcher with a banner.

## Building

The patch applies to `Waterdish/Shipwright-Android` at tag `v9.0.2P2`.

**With GitHub Actions (no local Android SDK needed):** fork the repo, then create a branch from `v9.0.2P2`.
Run `git apply soh-firetv.patch`, commit and push. Then go to **Actions → Project Build → Run workflow** and
download the APK from `build-artifacts`.

**Locally:**
```
git clone --recursive -b v9.0.2P2 https://github.com/Waterdish/Shipwright-Android
cd Shipwright-Android && git apply ../soh-firetv.patch
cd docker && make setup && make build_release
```

**Installing on the TV:** enable **Settings → My Fire TV → Developer options → ADB debugging** and
**Install unknown apps**. Then:
```
adb connect <tv-ip>:5555
adb install soh_release_v9.0.2-firetv.apk
```
Put the ROM in the TV's Download folder, or on a USB drive in the TV's USB port. The ROM list finds it there.

**Checking the hardware (optional):**
```
adb shell getprop ro.board.platform        # chip
adb shell cat /proc/meminfo | head -1      # RAM
adb shell dumpsys SurfaceFlinger | grep GLES   # GPU
adb logcat -s SoH                          # shows the render size and preset the app picked
```

## Launching from a front end

The activity is `com.dishii.soh/.MainActivity`. All extras are optional.

| Extra | Type | Meaning |
|---|---|---|
| `rom` | String | Absolute path to the ROM, used on first setup |
| `resolution` | int | Render height: `480`, `720` or `1080`, or `0` for native. It's remembered |
| `remoteControls` | boolean | Remote play on or off (on by default for TVs). It's remembered |
| `touchControls` | boolean | Touch overlay on or off. It's remembered |
| `applyTvPreset` | boolean | Re-applies the TV graphics preset over your current settings |
| `menu` | String | `open`, `close` or `toggle` the Enhancements menu. It also works while the game is running |

A `file://` or `content://` data URI also works as the ROM.
```
adb shell am start -n com.dishii.soh/.MainActivity --es rom /sdcard/Download/oot.z64
```

## Known limits

- Couch co-op is new and untested on hardware: Player 2 can't use C-button items, open doors or chests, or
  talk to people. Hair colors apply to the original Link model, not to custom model mods.
- The 32-bit native build is the untested part. Upstream already has 32-bit fixes and builds `armeabi-v7a` in debug, but memory on a 2 GB TV needs a real test. If it crashes in-game, try `--ei resolution 480` and keep HD texture packs out of `SOH/mods`.
- If you turn on **Settings → Menu → Search autofocus**, the search box keeps grabbing input and the LB/RB, LT/RT
  and B shortcuts stop working. Leave it off on a TV.
- Alexa routines run Fire TV actions on a best-effort basis. If the Pause action doesn't reach the game on your TV,
  saying "Alexa, pause" directly still works.
- If storage setup still fails, run `adb shell appops set com.dishii.soh MANAGE_EXTERNAL_STORAGE allow`.

## Crash reports

If the game crashes, `soh/AndroidCrashLog.cpp` writes `SOH/logs/crash.txt` (signal, code addresses in libsoh.so)
and the launcher shows it once on the next start, with the log's last errors. Read the addresses with the
`native-symbols` artifact of the build's CI run: `addr2line -Cfe libsoh.so 0x<offset>`.

Asset checks (run after rebuilding dank.o2r):
`python3 soh/dank_assets/tests/dank_refs_test.py <crc64 tool>` (every display list ends, names only resources that
exist, and only uses segments its drawing code sets) and `python3 soh/dank_assets/tests/dank_items_test.py`
(the mod's get-item IDs are free in the vanilla item table).
