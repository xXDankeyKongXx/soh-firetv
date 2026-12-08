# Happy Mask Salesman on the Kokiri Forest bridge: design

Status: draft for the creative director's approval (2026-12-08).

## Intent

Bring Majora's Mask's Happy Mask Salesman into the Fire TV port as a new NPC who sells three Majora's Mask masks
to Young Link. He is a nod to Majora's Mask: its look (the big backpack of masks), its animations and its voice.
The masks become Young Link items that live in the Quest Bag, alongside the Scooter.

## What the player sees

- **Where:** standing in the middle of the long wooden bridge between Kokiri Forest and Hyrule Field, where Saria
  says goodbye. In the game's files that bridge is part of the Lost Woods scene. (My reading of "the Kokiri Forest
  bridge"; the creative director can correct it.)
- **When:** only as Young Link, and only after Link has met the Happy Mask Salesman at his shop in Castle Town for
  the first time. Before that, and as Adult Link, the bridge is empty.
- **His look:** Majora's Mask's salesman model and textures, with his Majora's Mask animations: idle while waiting,
  a talking animation while the textbox is up.
- **His voice:** his Majora's Mask voice clips play when a conversation starts (and on his goodbye line).
- **First conversation:** "I see you've found me again! Make sure in your travels you keep your eyes out for more
  masks. Here you may purchase any of these ones!" Then the mask list.
- **Every later conversation:** "Greetings friend! Would you like to buy any masks?" with **Yes / No**.
  - **Yes:** the mask list.
  - **No:** "I hope you bring joy and happiness to everyone!" and the conversation ends.
- **The mask list:** a three-choice textbox, one line per mask with its price:
  - Romani's Mask: 99 Rupees
  - Postman's Mask: 50 Rupees
  - Kafei's Mask: 50 Rupees

  Picking one with enough rupees takes the rupees and plays the normal "You got..." item get with the mask.
  Not enough rupees gets the game's usual "You don't have enough Rupees!" text. **B** leaves the list.

## The masks

All three are new Young Link items that work like the Scooter does today: they have no inventory slot of their own,
they sit in the Quest Bag (its empty cells), they can be picked up and moved with the Quest Bag's hold-A rearranging,
and they can be put on a C button. Using one puts it on Link's face (or head, for the Postman's hat) like OoT's
own masks; using it again, or using another mask, takes it off. They are Young Link only.

- **Romani's Mask:** while wearing it, talking to a cow gives milk exactly as if Epona's Song had been played to it
  (the cow's existing song branch: milk into an empty bottle, or the cow's usual reply without one).
- **Postman's Mask:** cosmetic.
- **Kafei's Mask:** cosmetic.

## Goals, non-goals, anti-goals

- Goals: the salesman looks, moves and sounds like Majora's Mask's; the three masks can be bought, kept in the
  Quest Bag, worn, and Romani's Mask milks cows.
- Non-goals: other Majora's Mask masks (later), mask powers for the Postman's and Kafei's Masks (later), Adult Link
  access, Player 2 (co-op) wearing these masks (they stay Player 1's, like OoT's masks).
- Anti-goals: anything that breaks existing saves, the Mask Shop in Castle Town, OoT's own masks, or the Quest Bag
  and Scooter.

## Constraints

- Assets come from a Majora's Mask ROM (N64, US 1.0 expected) and ship the way Peach does: converted once in a dev
  environment, the converted files committed, packed into the bundled `dank.o2r`, copied to the TV by the launcher,
  and loaded by the game by path. The repo stays public; the in-app updater keeps working unchanged.
  Known risk, accepted by the creative director: the public repo and APK then contain Nintendo's Majora's Mask
  assets, as they already contain the Peach model.
- No ROM is ever committed. The Majora's Mask ROM is only needed where the conversion runs.
- The TV is a 2 GB, 32-bit Fire TV: the new assets are small (one NPC, three mask models, icons, a few voice clips).
- New save data goes in the existing "dankMod" save section, with defaults that leave old saves as they were.

## Approaches considered

1. **Bundle converted assets in the APK, like Peach (chosen).** Convert once, commit the results, ship them in
   `dank.o2r`. Least work, updater untouched.
2. Private repo with a signed-in updater: needs a GitHub token on the TV. Not chosen.
3. Extract from a Majora's Mask ROM on the TV during setup: the on-device extractor would have to learn Majora's
   Mask's formats. Most work. Not chosen.

For the salesman himself, Ocarina of Time's own Mask Shop salesman (already in the game) was offered and declined
in favour of the Majora's Mask version.

## How it's built (the parts decided)

- A new NPC actor in the port (MM's model, skeleton and animations as `dank.o2r` resources), spawned on the Lost
  Woods bridge for Young Link once the "met the salesman" flag is set.
- A new "met the Happy Mask Salesman" flag, set the first time Link talks to him in the Castle Town Mask Shop. Saved
  in the "dankMod" section. A second flag records that the bridge's first conversation has happened, and three bits
  record which masks are bought.
- New messages in the dank-mod message range (next to the Scooter's), with the creative director's lines verbatim.
- Three new item IDs and get-item entries, Young Link only, wired into the Quest Bag like the Scooter: icons and
  pause-menu names in `dank.o2r`, three of the Quest Bag's empty cells (29-31), C-button assignment.
- Wearing: three new mask values for Link, drawing the Majora's Mask mask models on Young Link's head.
- Romani's Mask: in the cow's talk code, wearing it takes the Epona's Song path.
- Voice: his Majora's Mask voice clips converted to .wav and loaded from `dank.o2r`, played through the game's audio.
- Conversion tooling under `soh/dank_assets/` (extending `make_dank_o2r.py`), with the source ROM's sha1 noted.
- `FIRETV.md` gets a section for the salesman and the masks.

## Left to the builder (my calls, open to correction)

- Which voice clip plays when (after listening to all of his clips).
- What happens to bought masks in the list: they show "Sold out" and can't be picked. With all three bought, the
  "Would you like to buy any masks?" question still shows, and Yes says they're all sold out.
- Saves from before this update: Link counts as having met him if he has already borrowed a mask from the Castle
  Town shop, so nobody has to go back to Castle Town to make him appear.
- Saria's goodbye on the bridge always comes before he can appear (the shop only opens after Zelda's Letter), so the
  two never meet; he still mustn't block the path.
- Exactly where on the bridge he stands and which way he faces (middle of the bridge, facing someone coming from
  Kokiri Forest), and making sure he doesn't block the path or Saria's goodbye cutscene.
- How the masks sit on OoT Young Link's head (Majora's Mask's Link has a slightly different head), tuned by eye.

## Needed from the creative director before building

- A Majora's Mask N64 ROM (US 1.0 preferred) made available to the dev session, the same way the DKR and Smash
  ROMs are, never committed to a public repo.
