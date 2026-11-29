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

## Features (as of 2026-11-27)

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
- **Read-write bridge with targeted writes.** Skyrim can drive OoT (switch items, age, teleports) through single,
  read-back-checked addresses.

### Link in Skyrim
- **Follow mode (F7).** The Skyrim player follows OoT Link every frame (OoT metres → Skyrim units, facing and camera
  tilt copied). It handles stairs, slopes and wall checks, and stops at NPCs.
- **The remake's Link, posed live** from OoT's own skeleton stream: adult and **child Link**, eyes and blinking
  included. Child Link builds from the stock remake model, or optionally from the "1998 - Link" Longshot mod.
- **Age switching.** Press F10, or *pray at a Shrine of Akatosh*. Time turns back or forward and OoT loads the other age.
- **Cloth physics.** A solver in the plugin for hat, hood, skirt, hair and sleeves, driven by the remake's own Havok
  Cloth setup, decoded from the game files.
- **Skyrim animations when Link isn't driving.** Chairs, beds, furniture and Skyrim's idles play on Link's model.
- **Ledge mantle** with OoT's climb clips, **jump lift**, death handling, and *new* **swimming** in Skyrim water
  (remake swim clips, stays on the surface).
- **Link's voice.** OoT's combat and movement voice lines play on attacks, jumps, damage and items. Skyrim's grunts are muted.
- *New:* **Riding Skyrim horses.** OoT Link's facing steers, his pace sets the speed (gallop when he runs), A dismounts.
- *New:* **OoT's item get.** Picking up a key or quest item plays the remake's hold-it-overhead animation and fanfare,
  with the item's own model above Link's hands.

### Combat
- **OoT swings, Skyrim damage.** Hits land when OoT's sword hitbox goes live and go through Skyrim's own melee hit.
  Weapon stats, perks, enchantments, poisons, sneak, crime and skill XP all apply. Spin attack ×1.5, jump attack =
  power attack.
- **Skyrim gear on Link.** The equipped Skyrim weapon and shield sit in Link's hands, sheathe on his back as OoT does,
  and the shield faces out. Design notes: [docs/WEAPONS.md](docs/WEAPONS.md).
- **Z-targeting.** Hold ZL to lock onto the Skyrim actor nearest the screen centre. **Navi** flies to the target and
  glows red, with OoT-style red lock-on arrows on screen.
- **OoT bow → Skyrim bow**, with fire, ice and light arrows cast as Skyrim spells. *New:* the plugin fires the arrows
  itself, straight at OoT's **aim camera and reticle**, which now come over to Skyrim while you aim.
- *New:* Z-target arrows get OoT's **white trim**.

### Adult Link's tools, in Skyrim
- **Hookshot / Longshot.** The claw flies out on a chain and pulls Link OoT-style to walls. It stuns enemies, pulls Link
  to giants, mammoths and dragons, grabs loose loot, and bosses can block it.
- **Megaton Hammer** (dust ring, shake, area hit), **bombs** (lit in hand, thrown in an arc, red flash before the
  blast), **bombchus**, **Deku Nuts** (flash + stagger), **Din's Fire**, **Nayru's Love**.
- **Iron Boots** (no stagger, and *new*: sink and walk on lake beds) and **Hover Boots** (walk on air for a moment).
  The boots follow what OoT has on.
- The remake's own item models, built from your game files, appear in Link's hands.

### Child Link's tools *(new)*
- **Slingshot** (seeds at the reticle), **Boomerang** (homes on the Z-target, stuns, brings loose items back),
  **Deku Stick** (swung like a sword until it breaks) and **bombs**.

### Ocarina and shop *(new)*
- **Ocarina songs with Skyrim effects**: Zelda's Lullaby (calms enemies), Epona's Song (calls your horse), Saria's
  Song (Clairvoyance), the **Sun Song** (a pan up to the sky while time passes to dawn or dusk), the Song of Time
  (age), the Song of Storms (thunder rain), and the six warp songs, each to a Skyrim location. Played on OoT's note buttons, with the remake's own notes, songs and song screen.
- **Business Scrub shop.** Use a Deku Seed from the item menu and a Business Scrub rises out of the ground to sell
  refills (nuts, sticks, seeds, bombs, arrows, bombchus, potions) for Skyrim gold, with the remake's own lines.

### UI
- **OoT hearts** replace Skyrim's health bar while following. Magicka shows as OoT's **magic meter** and gold as **rupees**.
- **OoT HUD**: X (sword, *new*: with your Skyrim weapon's icon), A (current action), RT (selected item with its count).
- **OoT item menu.** Hold Back while following for OoT's item grid, read live from OoT's save data
  ([docs/ITEMS.md](docs/ITEMS.md)). A tap still opens Skyrim's menu. *New:* more compact, with Skyrim **health and
  magicka potions** (RT drinks the best fit), and a **Thu'um page** (LB/RB) that puts a Skyrim shout or power on RT.
- **OoT dialogue window** over Skyrim's dialogue: the remake's message box and fonts, with typed-out lines and gold topic
  choices.
- **Compass bar** restyled like the remake. Skyrim's quest markers stay on it.

### OoT side: the "Safe Field"
- A Longshot mod, generated from **your own** game files by `tools/build_assets.py --safe-field`: Hyrule Field (adult
  and child) stripped of exits, enemies, NPCs, events and walls, with a flat floor and a ~2 km edge. Link can run freely
  while you play in Skyrim. *New:* every entrance is restored, so walking in from the Market or anywhere else works.

---

## What's in this repo, and what isn't

| Path | What |
|---|---|
| `bridge/protocol/` | Host-agnostic shared-memory protocol (`protocol.h`, `items.h`) |
| `bridge/skyrim-adapter/` | The SKSE plugin (`OoTBridgeSkyrim.dll`), CommonLibSSE-NG, C++23 |
| `tools/ootbridge_reader.py` | Brain side: reads OoT through Longshot's control pipe, streams state and pose, sends input |
| `tools/build_assets.py` | One-click asset build: everything game-derived, from your own game files |
| `tools/` | The generators it runs (bfres → NIF, textures, sounds, sprites, safe field), ESP patchers, RE helpers |
| `mod/` | Plugin INI, joint/voice/item tables, Papyrus source, safe-field reports, and the lock-on arrow sprite |
| `docs/` | Protocol contract, item and weapon research, and this project's web page |
| `MODLOG.md` | The full development log: every finding, test and decision |

**No game files are included.** Link's meshes, textures, animations, voices, cloth data and the safe-field romfs are all
built from your own copy of the games by one script, `tools/build_assets.py`. Nothing from Nintendo's or Bethesda's
games is redistributed here.

> **Reproducibility:** `build_assets.py` was checked in a clean copy of this repo with nothing but the game files. It
> built every bridge asset, and each one came out byte-identical to the author's installed build. The exceptions are
> the ones that are meant to differ: child Link, because the author uses the "1998 - Link" mod (`--child 1998` builds
> that one too), and adult Link's tunic and cap, which use the author's "Link Overhaul" texture mods
> (`tools/bake_overhaul_cap.py`, manual). The safe field matched as well. Matching versions are required: Longshot
> v3.2.0 and Skyrim 1.7.104.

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
- Optional: Open Animation Replacer, Precision (combat works with and without it).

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
the HUD sprites, builds the plugin DLL (`--plugin`) and the safe field (`--safe-field`), and copies the finished mod into
Mod Organizer 2 (`--install`). Use your own paths: the folder names above are only examples, and any names work.
`--game` is whichever folder holds your Longshot install's `romfs\`. The paths are remembered in `ootr_paths.json`
(the reader finds the game there too), so later runs are just `python tools\build_assets.py`.

| Option | What |
|---|---|
| `--child 1998 --child-1998-bfres <file>` | Child Link from the "1998 - Link" Longshot mod instead of the remake's own |
| `--only items,sounds` / `--skip safe_field` | Run some steps only (`--list` shows them) |
| `--force` | Redo the exports even when they are up to date |

The first run takes a while: the model exports and animation bakes are slow. [BUILD.md](BUILD.md) explains each step.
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
