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

## Features (as of 2026-11-26)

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
- **Cloth physics.** A solver in the plugin for hat, hood, skirt, hair and sleeves. *New:* it is driven by the remake's
  own Havok Cloth setup, decoded from the game files.
- **Skyrim animations when Link isn't driving.** Chairs, beds, furniture and Skyrim's idles play on Link's model.
- **Ledge mantle** with OoT's climb clips, **jump lift**, death handling, and *new* **swimming** in Skyrim water
  (remake swim clips, stays on the surface).
- **Link's voice.** OoT's combat and movement voice lines play on attacks, jumps, damage and items. Skyrim's grunts are muted.

### Combat
- **OoT swings, Skyrim damage.** Hits land when OoT's sword hitbox goes live and go through Skyrim's own melee hit.
  Weapon stats, perks, enchantments, poisons, sneak, crime and skill XP all apply. Spin attack ×1.5, jump attack =
  power attack.
- **Skyrim gear on Link.** The equipped Skyrim weapon and shield sit in Link's hands, sheathe on his back as OoT does,
  and the shield faces out. Design notes: [docs/WEAPONS.md](docs/WEAPONS.md).
- **Z-targeting.** Hold ZL to lock onto the Skyrim actor nearest the screen centre. **Navi** flies to the target and
  glows red, with OoT-style red lock-on arrows on screen.
- **OoT bow → Skyrim bow**, with fire, ice and light arrows cast as Skyrim spells.

### Adult Link's tools, in Skyrim
- **Hookshot / Longshot.** The claw flies out on a chain and pulls Link OoT-style to walls. It stuns enemies, pulls Link
  to giants, mammoths and dragons, grabs loose loot, and bosses can block it.
- **Megaton Hammer** (dust ring, shake, area hit), **bombs** (lit in hand, thrown in an arc, red flash before the
  blast), **bombchus**, **Deku Nuts** (flash + stagger), **Din's Fire**, **Nayru's Love**.
- **Iron Boots** (no stagger) and **Hover Boots** (walk on air for a moment).
- The remake's own item models, built from your game files, appear in Link's hands.

### UI
- **OoT hearts** replace Skyrim's health bar while following. Magicka shows as OoT's **magic meter** and gold as **rupees**.
- **OoT HUD**: X (sword), A (current action), RT (selected item with its count).
- **OoT item menu.** Hold Back while following for OoT's item grid, read live from OoT's save data
  ([docs/ITEMS.md](docs/ITEMS.md)). A tap still opens Skyrim's menu.
- **OoT dialogue window** over Skyrim's dialogue: the remake's message box and fonts, with typed-out lines and gold topic
  choices.
- *New:* **Compass bar** restyled like the remake. Skyrim's quest markers stay on it.

### OoT side: the "Safe Field"
- A Longshot mod, generated from **your own** game files by `tools/make_safe_*.py`: Hyrule Field (adult and child)
  stripped of exits, enemies, NPCs, events and walls, with a flat floor and a ~2 km edge. Link can run freely while you
  play in Skyrim.

---

## What's in this repo, and what isn't

| Path | What |
|---|---|
| `bridge/protocol/` | Host-agnostic shared-memory protocol (`protocol.h`, `items.h`) |
| `bridge/skyrim-adapter/` | The SKSE plugin (`OoTBridgeSkyrim.dll`), CommonLibSSE-NG, C++23 |
| `tools/ootbridge_reader.py` | Brain side: reads OoT through Longshot's control pipe, streams state and pose, sends input |
| `tools/` | Asset pipeline (bfres → Blender → NIF), safe-field builder, ESP patchers, RE helpers, autopilot |
| `mod/` | Plugin INI, joint/voice/item tables, Papyrus source, safe-field reports, and the lock-on arrow sprite |
| `docs/` | Protocol contract, item and weapon research, and this project's web page |
| `MODLOG.md` | The full development log: every finding, test and decision |

**No game files are included.** Link's meshes, textures, animations, voices, cloth data and the safe-field romfs are all
built from your own copy of the games by the scripts in `tools/` ([BUILD.md](BUILD.md)). Nothing from Nintendo's or
Bethesda's games is redistributed here.

> **Reproducibility, honestly:** the asset pipeline currently records how the author's build was made. It is not yet
> a one-click build. Some steps are manual (Blender runs, the xEdit step), several tools still assume the author's
> folder layout. Child Link builds from the stock remake model by default (`export_child_nif.py --source vanilla`;
> `--source 1998` uses the "1998 - Link" mod instead). A single `build_assets` script
> that takes your game paths is planned. Matching versions are required: Longshot v3.0.0 and Skyrim 1.7.104.

## Requirements
- **Skyrim Special Edition 1.7.104** (AE runtime) + [SKSE64](https://skse.silverlock.org/) +
  [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444). Mod Organizer 2 recommended.
  `bAlwaysActive=1` in `skyrim.ini` so Skyrim keeps running unfocused.
- **Longshot v3.0.0**, the static recompilation of the Switch 2 *Ocarina of Time* remake, built from your own dump.
  Control bridge on in `longshot_env.txt`: `HOS_CONTROL=ootbridge`, `HOS_CONTROL_MEM=rw`.
- **Python 3.11+** for the reader and tools; **Blender 5.0** (+ 3.6 for Collada import) and **SSEEdit** to build the
  assets; **Visual Studio (Community 18 in `build.ps1`; edit `$vs` for another version) with its bundled CMake and
  vcpkg** to build the plugin.
- Optional: Open Animation Replacer, Precision (combat works with and without it).

## Building

```powershell
git clone --recurse-submodules -b skyrim https://github.com/Majora-beep/ootr-bridge.git
cd ootr-bridge\bridge\skyrim-adapter
.\build.ps1
```

Then build Link's assets from your own game files as described in [BUILD.md](BUILD.md), copy `mod/` and the DLL
into a Mod Organizer 2 mod, and start the brain side:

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
