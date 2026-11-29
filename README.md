# OOTR Bridge: Skyrim

**Ocarina of Time (Remake) × Skyrim. A live "full brain" passthrough.**

The Switch 2 *Ocarina of Time* remake runs Link through the [Longshot](#credits) static recompilation. Skyrim is the
world. Both games run side by side. OoT's own code moves, animates and fights as Link, and Skyrim draws him in Tamriel
with the remake's own skeleton, posed live every frame. You play OoT's Link, with OoT's controls and moveset, inside Skyrim.

> **Branch `skyrim`**: the Skyrim host. Other hosts (Elden Ring, Dusklight / Twilight Princess) are planned on their own
> branches and will reuse the same brain side and protocol.
>
> **Status: early, in active development.** Built and tested on one machine. Expect rough edges. Features marked
> *new* were added in the latest builds and are still being tested in game.

Project page: **https://Majora-beep.github.io/ootr-bridge/**

---

## Features (as of 2026-11-29)

### The bridge
- **Full-brain passthrough.** OoT's game logic owns Link's movement, animation, attacks and items. Skyrim owns the
  world, camera, NPCs, enemies, menus and saves.
- **No memory hacking needed for the basics.** The brain side talks to Longshot's built-in control pipe
  (`\\.\pipe\ootbridge`). It needs no admin, survives area changes and OoT restarts, and runs at ~67 events/s.
- **Shared-memory protocol** (`Local\OoTBridge_v2` state block + `Local\OoTBridge_Pose_v1` skeleton stream). It uses
  seqlocks and a host-agnostic header, and its access list is limited to the current Windows user.
  See [docs/CONTRACT.md](docs/CONTRACT.md).
- **Both games run unfocused.** The controller goes to whichever game follow mode says, not to whichever window has focus,
  so Skyrim can run fullscreen. OoT drops to a lighter *background mode* while it is the hidden brain.
- **Read-write bridge with targeted writes.** Skyrim can drive OoT (switch items, swords, age, teleports) through
  single, read-back-checked addresses.
- *New:* **Never short on OoT's side.** While following, OoT's ammo, magic and hearts stay full, so OoT never refuses
  a move. The reader keeps Link's real counts for Skyrim, so what you have and spend there is still real.
- *New:* **Crash reports.** If Skyrim crashes, the plugin writes the fault, registers and call stack to its log
  (`tools/symbolize_crash.py` turns the addresses into source lines), so a crash can be found without a debugger.

### Link in Skyrim
- **Follow mode (F7).** The Skyrim player follows OoT Link every frame (OoT metres → Skyrim units, facing and camera
  tilt copied). It handles stairs, slopes and wall checks, and stops at NPCs. Skyrim's own activate prompt works
  while following: press A to open doors, talk, loot and pick things up.
- **The remake's Link, posed live** from OoT's own skeleton stream: adult and **child Link**, eyes and blinking
  included. Child Link builds from the stock remake model, or optionally from the "1998 - Young Link" Longshot mod. *New:*
  child Link's hair is drawn with the adult model's real hair strands, blond lashes and brows included.
- *New:* **Link's look from your Longshot mods.** Young Link from "1998 - Young Link", and clothing mods' meshes and
  textures (the author uses "Link Overhaul" and "Simple Tunic") carried onto the bridge's Link, with the cloth
  physics following the new tunic.
- **Age switching.** Press F10, or *pray at a Shrine of Akatosh*. Time turns back or forward and OoT loads the other age.
- *New:* **Link-sized hitbox.** While following, the player's capsule, reach and hit shapes match Link's height
  (1.68 m adult, 1.08 m child).
- **Cloth physics.** A solver in the plugin for hat, hood, skirt, hair and sleeves, driven by the remake's own Havok
  Cloth setup, decoded from the game files.
- **Skyrim animations when Link isn't driving.** Chairs, beds, furniture and Skyrim's idles play on Link's model.
- **Ledge mantle** with OoT's climb clips, **jump lift**, death handling, and **swimming** in Skyrim water. *New:*
  Skyrim's water currents carry Link, and falls end only on real ground (no floating off bridges or cliff edges).
- *New:* **Sprint and sneak.** OoT's sprint is as fast as Skyrim's and costs stamina. Sneak toggles without dropping
  into first person, with a walk under the crouch.
- **Link's voice.** OoT's combat and movement voice lines play on attacks, jumps, damage and items. Skyrim's grunts are muted.
- **Riding Skyrim horses.** *New:* ridden like Epona: the left stick steers and sets her pace, with Epona's carrot
  gauge for dashes, Link in the saddle with the remake's own rider clips, and Skyrim's horse camera on the right
  stick. Young Link can't ride horses or hold two-handed weapons, as in OoT.
- *New:* **Epona herself.** The remake's Epona, built from your game files: her own skeleton, her five gaits,
  turns, backing up, jumps and swims, and cloth physics for her mane, tail and saddle flaps. Epona's Song calls her to Link,
  and she rides at Epona's speeds.
- **OoT's item get.** Picking up a key or quest item plays the remake's hold-it-overhead animation and fanfare, with
  the item's own model above Link's hands, for adult and young Link (and for a new alchemy ingredient).

### Combat
- **OoT swings, Skyrim damage.** Hits land when OoT's sword hitbox goes live and go through Skyrim's own melee hit.
  Weapon stats, perks, enchantments, poisons, sneak, crime and skill XP all apply. Spin attack ×1.5, jump attack =
  power attack. Two OoT perks, the Great Spin and Double Defense, join Skyrim's skill trees (see below).
- **Skyrim gear on Link.** The equipped Skyrim weapon and shield sit in Link's hands, sheathe on his back as OoT does,
  and the shield faces out. *New:* a two-handed Skyrim weapon makes adult Link fight with the Biggoron Sword's moves.
  Design notes: [docs/WEAPONS.md](docs/WEAPONS.md). *Experimental:* the **OoTBridge Equip** code mod for Longshot
  (`bridge/hsml-equip/`, needs the HSML loader) swaps OoT's own sword with the game's equip routine, so the
  Biggoron Sword is really in OoT Link's hands; without it the bridge falls back to a save-data write.
- *New:* **OoT's shield blocks in Skyrim.** It stops arrows, bolts and thrown missiles for stamina. Spells and dragon
  breath get through (that's for the Mirror Shield later).
- **Z-targeting.** Hold ZL to lock onto the Skyrim actor nearest the screen centre. **Navi** flies to the target and
  glows red, with OoT-style red lock-on arrows (white trim) on screen. *New:* every aimed tool (bow, magic arrows,
  slingshot, hookshot, boomerang) goes at the lock-on target, as in OoT.
- **OoT bow → Skyrim bow**, with fire, ice and light arrows. The plugin fires the arrows itself, straight at OoT's
  **aim camera and reticle**, which come over to Skyrim while you aim.
- *New:* **OoT's magic.** Din's Fire (scales with Destruction), Nayru's Love (the remake's crystal, spinning round
  Link) and Farore's Wind cost what they cost in OoT, taken from the magic meter, which doesn't refill by itself.
  Health doesn't regenerate while following either.

### OoT's perks in Skyrim's skill trees *(new)*
Two OoT upgrades as real Skyrim perks, each in its own small plugin (no game data; enable it in your mod manager). They
show up in the skill tree like any other perk.
- **Great Spin** (One-Handed, under Fighting Stance, needs One-Handed 30; `OoTBridgeGreatSpin.esp`). Hold the sword
  button until the blade glows gold, then release. The spin becomes OoT's Great Spin: much more reach, twice the spin's
  damage, a bigger stagger, and a whirl of light built from the remake's own spin-attack textures. It costs 12 OoT
  magic units. The blade still lands a normal spin up close. The Great Spin's extra damage, and every hit beyond the
  normal spin's reach, is magic damage, so Magic Resistance and Spell Absorption apply.
- **Double Defense** (Light Armor, beside Deft Movement under Matching Set, needs Light Armor 90;
  `OoTBridgeDoubleDefense.esp`). Like the Great Fairy's gift in OoT: you take half damage from weapons, creatures and
  fire / frost / shock magic, and your hearts get the remake's **gold rim**, flashing heart by heart when you gain it,
  as in OoT. `[DoubleDefense]` in the INI sets the factor and can turn the rim off.

### Adult Link's tools, in Skyrim
- **Hookshot / Longshot.** The claw flies out on a chain and pulls Link OoT-style to walls, now with the remake's own
  pull clips. It stuns enemies, pulls Link to giants, mammoths and dragons, grabs loose loot, and bosses can block it.
  *New:* hooked on an upright wall, it reels Link up the face and onto the top (a house wall puts him on the roof),
  flying with the remake's own hookshot-flight clips for the slope. The hookshot and the boomerang also bring back
  OoT pickups.
- **Megaton Hammer** (dust ring, shake, area hit), **bombs** (lit in hand, thrown in an arc, red flash before the
  blast, or set down with A), **bombchus** and **Deku Nuts** (flash + stagger). *New:* the remake's own tool sounds
  (bow draw and release, hammer swing and ground hit, slingshot, stick).
- **Iron Boots** (no stagger, sink and walk on lake beds) and **Hover Boots** (walk on air for a moment). The boots
  follow what OoT has on.
- The remake's own item models, built from your game files, appear in Link's hands.

### Child Link's tools
- **Slingshot** (the remake's clips, its band stretching to Link's hand, seeds at the reticle), **Boomerang** (curves
  out, homes on the Z-target, stuns, brings loose items back), **Deku Stick** (held and swung like the sword until it
  breaks, with its overhead slam) and **bombs** (lifted, thrown and set down with his own clips). *New:* young Link
  uses the remake's child clips for every tool, the bombchu and the Deku Nut, and stands behind his shield as in OoT.

### Ocarina, Navi and the shop
- **Ocarina songs with Skyrim effects**: Zelda's Lullaby (calms enemies), Epona's Song (calls **Epona herself**: the remake's model and animations on a horse of your own), Saria's
  Song (Clairvoyance), the **Sun Song** (a pan up to the sky while Skyrim's clock races to dawn or dusk), the Song of Time
  (age), the Song of Storms (thunder rain), and the six warp songs, each to a Skyrim location. *New:* played on OoT's
  own ocarina (d-pad left), with its note staff and Link's ocarina animation; the notes sound as the remake plays
  them, the staff shows the Xbox button for each note, and the song is played back before its effect, as in OoT.
  The **Song Lock** Longshot mod, built by
  the asset build, keeps the songs and Farore's Wind from acting in OoT, so their effect happens only in Skyrim.
- *New:* **Navi's hints.** Press D-pad right while following and Navi flies up, says "Hey! Listen!" in her remake voice
  and gives a hint for where Link is, or for the quest you're tracking, stage by stage, in the remake's talk window.
  The hints are editable JSON files and any mod can add its own, matched by location, location keyword (so other
  mods' dungeons and towns get hints too), cell, quest and more ([docs/NAVI.md](docs/NAVI.md)). About 145 come with it
  for Skyrim, Dawnguard and Dragonborn.
- *New:* **Navi's comments.** Little remarks in the remake's speech balloon when something happens: a new place, a
  fight, a lock-on, a kill, low health, nightfall and dawn, the weather, a level up, swimming, standing idle. They
  never stop play, and the hint files can add more.
- *New:* **Navi is a light source**, glowing and lighting the world around her as in OoT.
- **Business Scrub shop.** Use a Deku Seed from the item menu and a Business Scrub rises out of the ground to sell
  refills (nuts, sticks, seeds, bombs, arrows, bombchus, potions) for Skyrim gold, with the remake's own lines.

### Cutting grass *(new)*
- **Slash grass, shrubs, ferns, bushes, flowers and crops** with the sword (slash, stab, jump attack, spin) or with the
  Deku Stick and the hammer, and they're cut down with the remake's own leaf burst and cutting sounds, as in OoT.
  Anything in Skyrim's plant folders counts, so other mods' plants work too. Rocks, stumps, mushrooms and the like
  don't.
- **Hidden pickups.** Every cut plant can uncover OoT drops: rupees, hearts (more often when Link is hurt), ammo.
  Skyrim's landscape grass gives a roll too, once per patch (its blades stay: the engine can't remove them one by one).
- **Crops drop their produce** as a pickup with the item's own model, spinning and blinking like OoT's drops.
  Cutting someone's crop is a **minor crime** if you're seen: a small bounty, and the crop counts as stolen.
- Plants grow back when the area reloads, or 5 minutes after Link leaves. Settings are under `[Grass]` in the INI.

### OoT pickups *(new)*
- **Drops like OoT's**: hearts, magic jars, rupees, arrows, seeds, bombs, nuts and sticks from defeated enemies, cut
  grass (slash it with the sword) and broken things (with the Destructible Skyrim mod). The drops are weighted by what
  Link needs (no hearts at full health) and differ for adult and child Link.

### UI
- **OoT hearts** replace Skyrim's health bar while following. Magicka shows as OoT's **magic meter** and gold as **rupees**.
  *New:* hearts can come from a Longshot heart mod (`--hearts-mod "Classic HUD Hearts"`).
- *New:* **the remake's HUD**, rebuilt from its own art and placed as in the remake: hearts and the segmented magic bar
  top left, the d-pad below (Lens of Truth up, ocarina left, Navi right, boots down), the RT item box top right with
  its count (plus an X box with your Skyrim weapon's icon, drawn from your own Skyrim data), the A action on a bar
  at the bottom (no "Talk" for enemies), rupees when they change, and the remake's Navi icon on the d-pad.
- *New:* **Epona's carrot gauge** on the HUD while riding, and the **gold-rimmed hearts** of Double Defense.
- *New:* **stamina wheel** in place of Skyrim's stamina bar, BotW / TotK / Skyward Sword style: beside Link while
  stamina is below full, an outer ring for stamina past the first wheel, red until full after running dry.
- **OoT item menu.** Hold Back while following, read live from OoT's save data ([docs/ITEMS.md](docs/ITEMS.md)). A tap
  still opens Skyrim's menu. *New:* redesigned as the remake's Items screen: every item in the remake's own cell
  shape and position on its carved wood, gold for the item on RT, the remake's cursor, and an info panel with the big
  item picture, its name and the remake's description. Skyrim **health and magicka potions** have their own cells, and
  the **Shouts** and **Powers** tabs (LB/RB, paged when there are many) put a Skyrim shout or power on RT.
- *New:* **quick select** (hold RB): the remake's item carousel. Slide to an item and let go to put it on RT; OoT
  takes the pick at once.
- **OoT dialogue window** over Skyrim's dialogue: the remake's message box and fonts, with typed-out lines and gold topic
  choices. *New:* the item get shows the remake's text window with the item's name and description.
- *New:* **Navi's speech balloon** (the remake's own shape) for her comments, floating by Navi, and her hint window.
- **Compass bar** restyled like the remake. Skyrim's quest markers stay on it.

### OoT side: the "Safe Field"
- A Longshot mod, generated from **your own** game files by `tools/build_assets.py --safe-field`: Hyrule Field (adult
  and child) stripped of exits, enemies, NPCs, events and walls, with a flat floor and a ~2 km edge. Link can run freely
  while you play in Skyrim. Every entrance is restored, so walking in from the Market or anywhere else works. *New:*
  no Stalchildren or Guay flocks spawn there either. The Song Lock mod is built next to it.
- *New:* **Save rescue.** A save made somewhere the safe field's floor now covers (Lake Hylia, for one) would drop Link
  under the floor in a loop. The reader spots it and `tools/fix_save_pos.py` moves the save to the safe spawn (with
  a backup, only while the game is closed).

---

## What's in this repo, and what isn't

| Path | What |
|---|---|
| `bridge/protocol/` | Host-agnostic shared-memory protocol (`protocol.h`, `items.h`) |
| `bridge/skyrim-adapter/` | The SKSE plugin (`OoTBridgeSkyrim.dll`), CommonLibSSE-NG, C++23 |
| `bridge/hsml-equip/` | OoTBridge Equip, an optional HSML code mod for Longshot (OoT's own sword swap), experimental |
| `tools/ootbridge_reader.py` | Brain side: reads OoT through Longshot's control pipe, streams state and pose, sends input |
| `tools/build_assets.py` | One-click asset build: everything game-derived, from your own game files |
| `tools/` | The generators it runs (bfres → NIF, textures, sounds, sprites, safe field), ESP patchers, RE helpers |
| `mod/` | Plugin INI, joint/voice/item tables, Navi's hint files, Papyrus source, the Longshot mods' reports, the lock-on arrow sprite |
| `docs/` | Protocol contract, item and weapon research, and this project's web page |
| `MODLOG.md` | The full development log: every finding, test and decision |

**No game files are included.** Link's meshes, textures, animations, voices, cloth data and the safe-field romfs are all
built from your own copy of the games by one script, `tools/build_assets.py`. Nothing from Nintendo's or Bethesda's
games is redistributed here.

> **Reproducibility (checked 2026-11-29):** `build_assets.py` was run in a clean copy of this repo with nothing but the
> game files, and every output was compared with the author's installed build. Link's clips (adult and young), Navi,
> Epona, the items and drops, the Great Spin effect, both perk plugins, the voices and sounds, the HUD and menu
> sprites, the weapon icons and the Song Lock came out byte-identical. Cloth and item tables matched to the last
> rounding digit, and the hearts matched when built with `--hearts-mod "Classic HUD Hearts"`. What is meant to differ
> does: Link's clothing, because the author uses Longshot clothing mods ("Link Overhaul" textures, "Simple Tunic"
> meshes, "1998 - Young Link" for young Link; `--child 1998` builds that one, the rest are manual steps in
> [MODLOG.md](MODLOG.md)). In the safe field, one start position sits a few units higher. Matching versions are
> required: Longshot v3.2.0 and Skyrim 1.7.104.

## Requirements
- **Skyrim Special Edition 1.7.104** (AE runtime) + [SKSE64](https://skse.silverlock.org/) +
  [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444). Mod Organizer 2 recommended.
  `bAlwaysActive=1` in `skyrim.ini` so Skyrim keeps running unfocused.
- **Longshot v3.2.0**, the static recompilation of the Switch 2 *Ocarina of Time* remake, built from your own dump.
  Control bridge on in `longshot_env.txt`: `HOS_CONTROL=ootbridge`, `HOS_CONTROL_MEM=rw`.
- **Python 3.11+** with `pip install numpy pillow zstandard oead`, for the reader and the asset build. The build
  downloads Switch Toolbox and PyNifly itself and compiles three small helpers with the .NET compiler that ships with
  Windows. No Blender or xEdit is needed.
- **Visual Studio** (Community 18 in `build.ps1`; edit `$vs` for another version) with its bundled CMake and vcpkg,
  to build the plugin.
- Optional: Open Animation Replacer, Precision (combat works with and without it), Destructible Skyrim (OoT drops
  from broken things).

## Building

```powershell
git clone --recurse-submodules -b skyrim https://github.com/Majora-beep/ootr-bridge.git
```

```powershell
cd ootr-bridge
```

```powershell
python tools\build_assets.py --game "D:\Games\OoT Remake" --skyrim-data "D:\Steam\steamapps\common\Skyrim Special Edition\Data" --install "D:\MO2\mods\OoT Bridge" --safe-field "D:\Games\OoT Remake\mods\OoTBridge Safe Field" --plugin
```

That one command does everything. It decompresses what it needs from the remake's romfs and exports Link, Navi, the
items and the Business Scrub with Switch Toolbox. Then it bakes the animations, converts the textures and sounds, draws
the HUD sprites, builds the plugin DLL (`--plugin`) and the two Longshot mods (`--safe-field`: the Safe Field, and the
Song Lock beside it), and copies the finished mod into Mod Organizer 2 (`--install`). Use your own paths: the folder names above are only examples, and any names work.
`--game` is whichever folder holds your Longshot install's `romfs\`. The paths are remembered in `ootr_paths.json`
(the reader finds the game there too), so later runs are just `python tools\build_assets.py`.

| Option | What |
|---|---|
| `--child 1998 --child-1998-bfres <file>` | Child Link from the "1998 - Young Link" Longshot mod (3.0, or the older "1998 - Link") instead of the remake's own; the mod's own textures come along |
| `--hearts-mod "<mod folder>"` | HUD hearts from a Longshot mod under `<game>\mods` (e.g. "Classic HUD Hearts") |
| `--only items,sounds` / `--skip safe_field` | Run some steps only (`--list` shows them) |
| `--force` | Redo the exports even when they are up to date |

The first run takes a while (over an hour: the model exports through Switch Toolbox are slow); later runs reuse what is done and take minutes. [BUILD.md](BUILD.md) explains each step.
Enable the mod in MO2, then start the brain side:

```powershell
python -I tools\ootbridge_reader.py
```

Start Longshot and Skyrim, load a save, and press **F7** in Skyrim to follow Link.

| Key | Action |
|---|---|
| F7 | Follow mode on/off |
| F9 | Link's model on/off |
| F10 | Switch Link's age (or pray at a Shrine of Akatosh) |
| ZL (hold) | Z-target |
| Back (hold) | OoT item menu (tap: Skyrim's menu) |
| RB (hold) | Quick select: slide to an item, let go to put it on OoT's item button (RT uses it) |
| LS (ocarina out) | Song list: every song Link knows, with its notes as Xbox buttons |
| D-pad left | OoT's ocarina |
| D-pad right | Navi's hint |

All keys and tunables are in `mod/SKSE/Plugins/OoTBridgeSkyrim.ini`.

## Credits
- **Longshot**, the *Ocarina of Time* remake recompilation, and its control bridge, which makes the brain side possible.
- **[TwilightBridge](https://github.com/YamadaAsaemonGurei/TwilightBridge)**: the full-brain passthrough design this
  project follows (Twilight Princess × Skyrim).
- [CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG), SKSE64, Address Library, DirectXTK,
  [PyNifly](https://github.com/BadDogSkyrim/PyNifly), Switch Toolbox, SuperBMD, capstone, oead, SSEEdit, Blender.
- *The Legend of Zelda: Ocarina of Time* is © Nintendo. *The Elder Scrolls V: Skyrim* is © Bethesda. This is an
  unofficial fan project with no affiliation to either. You need your own legal copies of both games.
- **AI disclosure:** this project was built together with Claude Code (Anthropic's Claude), which wrote most of the
  code and tools under the author's direction and in-game testing.

## License
The code, tools and docs in this repository are [MIT licensed](LICENSE). Reuse them freely in your own bridges, hosts
and mods, and keep the copyright notice. The license covers only what is in this repo. It grants nothing for
Nintendo's or Bethesda's games or for assets built from them.
