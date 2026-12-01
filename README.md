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

## Features (as of 2026-12-01)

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
- **Age switching.** Press F10, or *pray at a Shrine of Akatosh*. Time turns back or forward and OoT loads the other age,
  behind a black fade that hides the swap.
- *New:* **Link-sized hitbox.** While following, the player's capsule, reach and hit shapes match Link's height
  (1.68 m adult, 1.08 m child).
- **Cloth physics.** A solver in the plugin for hat, hood, skirt, hair and sleeves, driven by the remake's own Havok
  Cloth setup, decoded from the game files.
- **Skyrim animations when Link isn't driving.** Chairs, beds, furniture and Skyrim's idles play on Link's model.
  *New:* the right stick turns the camera while Link sits.
- **Ledge mantle** with OoT's climb clips, **jump lift**, death handling, and **swimming** in Skyrim water. *New:*
  Skyrim's water currents and rivers carry Link, and falls end only on real ground (no floating off bridges or cliff
  edges). Swimming got OoT's moves: a **swim dash** (Y, for stamina), **diving** under the surface with the stroke
  clips, and stamina that drains while Link is under water.
- *New:* **Sprint and sneak.** OoT's sprint is as fast as Skyrim's and costs stamina. Sneak toggles without dropping
  into first person, with a walk under the crouch.
- **Link's voice.** OoT's combat and movement voice lines play on attacks, jumps, damage and items. Skyrim's grunts are muted.
- **Riding Skyrim horses.** *New:* ridden like Epona: the left stick steers and sets her pace, with Epona's carrot
  gauge for dashes, Link in the saddle with the remake's own rider clips, and Skyrim's horse camera on the right
  stick. Young Link can't ride horses or hold two-handed weapons, as in OoT.
- *New:* **Epona herself.** The remake's Epona, built from your game files: her own skeleton, her five gaits,
  turns, backing up, jumps and swims, and cloth physics for her mane, tail and saddle flaps. Epona's Song calls her to Link,
  and she rides at Epona's speeds. She keeps out of fights: she runs from enemies and is never hostile to Link.
- *New:* **Mounted combat as in OoT:** the bow from the saddle, with the remake's horseback bow clips, Link seated
  while he shoots.
- **OoT's item get.** Picking up a key or quest item plays the remake's hold-it-overhead animation and fanfare, with
  the item's own model above Link's hands, for adult and young Link (and for a new alchemy ingredient).
- *New:* **OoT's hit reactions, by damage type.** Small and strong hits throw Link the way the hit came from, fire sets
  him burning, frost freezes him in place until the ice breaks, shock jolts him, and a fall lands with OoT's land clips.
  A powerful blow knocks him down OoT-style (a short throw, then the remake's get-up) instead of Skyrim's ragdoll.
  Paralysis and grabs (a ReDead's scream, a Like Like) hold his pose: tap X to break free. Optionally Link **flashes
  red** when hit, as in OoT (Settings tab).
- *New:* **Lift and throw.** Hold A at a pot, urn, barrel, crate, sack, basket or rock and Link lifts it over his head
  with OoT's clips; RT throws it on OoT's arc (at the Z-target too), where it breaks and hurts what it hits, and NPCs
  turn to the noise (Grab And Throw's idea). Standing still, A sets it down.
- *New:* **The remake's masks** on d-pad up: the Equipment tab's "D-pad Up" row picks the Lens of Truth or one of the
  ten masks young Link owns (Keaton, Skull, Spooky, Bunny Hood, Goron, Zora, Gerudo, the Mask of Truth, and the Link
  and Zelda masks), OoT Link puts it on too, and NPCs remark on it. They stand in for Relics of Hyrule's masks.
- *New:* **Steep slopes stop Link** (no more jogging up mountains), and his sprint makes Skyrim's footstep sounds.
- *New:* **Epona's legs keep step with her speed**: each gait plays at her real pace, so she no longer glides.
- *New:* **Link fits Skyrim's lighting**: his outfits, tools and pickups got material sheen (leather, metal, gems) from
  the remake's own roughness and metal maps, and rupees are solid gems.

<img src="docs/img/link_cloth.gif" width="360" alt="Cloth and hair physics: Link runs, turns and swings while his cap, hair and tunic follow">

*Cloth and hair physics: the plugin's solver on a run, a turn and two Biggoron swings.*

**Link in motion** (the bridge's clips on its Link, rendered; left to right: ledge mantle, wall climb with FreeClimb, the Biggoron Sword with its blade hitbox (red while live, the sweep fading behind), hit reactions, lift and throw, the item get, young Link's boomerang and Deku Stick, and Navi in flight):

<p><img src="docs/img/link_mantle.gif" width="32%" alt="Ledge mantle with OoT's climb clip"> <img src="docs/img/link_wallclimb.gif" width="32%" alt="Wall climbing (with FreeClimb), the remake's own clips"> <img src="docs/img/link_attack_hitbox.gif" width="32%" alt="The Biggoron Sword with its blade hitbox: a capsule along the sword, red while live, swept each frame"> <img src="docs/img/link_hitreact.gif" width="32%" alt="Hit reactions: small hit, strong hit, shock, fire, knockdown"> <img src="docs/img/link_lift_throw.gif" width="32%" alt="Lift and throw: Link lifts a pot over his head and throws it on OoT's arc"> <img src="docs/img/link_itemget.gif" width="32%" alt="OoT's item get, held overhead"> <img src="docs/img/link_boomerang.gif" width="32%" alt="Young Link's boomerang throw"> <img src="docs/img/link_dekustick.gif" width="32%" alt="Young Link's Deku Stick slam"> <img src="docs/img/navi_flying.gif" width="32%" alt="Navi flying with her glow and fairy dust trail"></p>

![The remake's masks: Keaton, Skull, Spooky, Bunny Hood, Goron, Zora, Gerudo, Mask of Truth, Link and Zelda](docs/img/masks.jpg)
*The masks on d-pad up (the remake's models, built from your game files).*

### OoT's creatures in Skyrim *(new)*
- Relics of Hyrule's Keese, Like Likes, Lizalfos, Dinolfos, Dodongos,
  ReDeads, Gibdos, Skulltulas, Stalfos, Stalchildren, Wolfos, Bubbles, Moblins, Armos, Tektites, Iron Knuckles and Poes
  wear the remake's models (built from your game files) and move with their own OoT animations: idle, walk and run
  timed to their real speed, attacks, hits, blocks and deaths. Their Skyrim AI, stats and loot stay Relics of Hyrule's.
  They also roam the rest of Skyrim where they fit (Keese in caves, Lizalfos in the marshes, ReDeads in Nordic tombs,
  Armos and Iron Knuckles with the Dwemer constructs...), a Wolfos may come where a troll would, and at night
  Stalchildren tunnel up out of the ground round Link and burrow back at dawn, as in Hyrule Field. Glowing eyes (real
  lights in their own colour), glowing crystals and elemental auras (Fire, Ice, Thunder and Toxic Keese, flaming
  Bubbles) come from the remake's own materials and Skyrim's magic effects; Poes float in a purple haze, carrying their
  lantern. They fight as in OoT too: Lizalfos dodge your swings and vault off walls, Wolfos guard their
  front, Skulltulas have armoured backs, Bubbles' flames need putting out first, Poes vanish and reappear, Armos sleep
  as statues and explode, ReDeads freeze you with their scream and bite (tap X to break free), Like Likes swallow you
  and eat your shield, and the Iron Knuckle's armour breaks off. *New:* Tektites hop in bursts and pounce (the Blue
  Tektite lands on water), Keese perch on walls and dive at Link, Bubbles fly with Creature Motion and drop to the
  ground when their flames are put out, the ReDead's scream lights up its eyes, and fire creatures cast real light.

How they fight now (their own clips on the paths the plugin moves them along): a Tektite hopping and pouncing, an
Armos waking from a statue, a Poe vanishing and reappearing:

<p><img src="docs/img/behave_tektite.gif" width="32%" alt="Tektite: hops in bursts, then a pounce"> <img src="docs/img/behave_armos.gif" width="32%" alt="Armos: a statue until Link comes close, then it wakes and attacks"> <img src="docs/img/behave_poe.gif" width="32%" alt="Poe: vanishes, reappears elsewhere and spins its lantern at Link"></p>

Their own OoT animations, as the plugin plays them (idle, walk, attack):

<p><img src="docs/img/anim_lizalfos.gif" width="32%" alt="Lizalfos: idle, walk and attack"> <img src="docs/img/anim_wolfos.gif" width="32%" alt="Wolfos: idle, walk and attack"> <img src="docs/img/anim_stalfos.gif" width="32%" alt="Stalfos: idle, walk and attack"> <img src="docs/img/anim_ironknuckle.gif" width="32%" alt="Iron Knuckle: idle, walk and attack"> <img src="docs/img/anim_keese.gif" width="32%" alt="Keese: idle, walk and attack"> <img src="docs/img/anim_poe.gif" width="32%" alt="Poe: idle, walk and attack"></p>

![A Stalchild tunnels up out of the ground and burrows back (animated)](docs/img/stalchild_tunnel.gif)

*Software renders of the models the asset build exports from your own game files (not in-game captures).*

### Combat
- **OoT swings, Skyrim damage.** Hits land when OoT's sword hitbox goes live and go through Skyrim's own melee hit.
  Weapon stats, perks, enchantments, poisons, sneak, crime and skill XP all apply. Spin attack ×1.5, jump attack =
  power attack. Two OoT perks, the Great Spin and Double Defense, join Skyrim's skill trees (see below).
- *New:* **The blade is the hitbox.** Made exactly like Precision's attack collision: a capsule along the sword in
  Link's hand, sized from the weapon's model, swept frame by frame while OoT's hitbox is live, hitting each actor's own
  body shapes. Spins and the Great Spin hit wherever the sword is. Precision's own settings are used when it's
  installed; it works the same without it.
- *New:* **The remake's hit effects** on sword hits: its sparks, flares and streaks, a white-blue ring and a clang
  when a hit does nothing (an armoured back, a guard), and the remake's hit sounds.
- *New:* **OoT's Z-target camera**: the remake's lock-on camera presets (closer for young Link, low and looking up at
  giants), backing off until both Link and the target fit, with depth of field and a vignette. Z with no enemy
  around focuses the NPC Link can talk to, without raising the shield.
- *New:* **OoT enemy health bars**: the target's bar at the top (the remake's name banner, a pill with a trail for
  health just lost; bosses longer, with gold trim) and optional floating bars over hurt enemies. Skyrim's enemy bar
  is hidden while they're on.
- **Skyrim gear on Link.** The equipped Skyrim weapon and shield sit in Link's hands, sheathe on his back as OoT does,
  and the shield faces out. *New:* a two-handed Skyrim weapon makes adult Link fight with the Biggoron Sword's moves.
  Design notes: [docs/WEAPONS.md](docs/WEAPONS.md). *Experimental:* the **OoTBridge Equip** code mod for Longshot
  (`bridge/hsml-equip/`, needs the HSML loader) swaps OoT's own sword with the game's equip routine, so the
  Biggoron Sword is really in OoT Link's hands; without it the bridge falls back to a save-data write.
- *New:* **OoT's shield blocks in Skyrim.** It stops arrows, bolts and thrown missiles for stamina. Spells and dragon
  breath get through: for those, Relics of Hyrule's Mirror Shield (below).
- *New:* **OoT's deflect.** A block timed right as the hit lands staggers the attacker, and arrows bounce back.
- *New:* **LT raises only the shield**, as in OoT: the sword stays put. With a two-hander (no shield) it is just
  Z-targeting.
- *New:* **OoT Link's swings break things.** With Destructible Skyrim, pots, barrels, urns and the like break under
  Link's swings; full containers spill their own loot, empty ones roll the OoT drop table.
- **Z-targeting.** Hold ZL to lock onto the Skyrim actor nearest the screen centre. **Navi** flies to the target and
  glows red, with OoT-style red lock-on arrows (white trim) on screen. *New:* every aimed tool (bow, magic arrows,
  slingshot, hookshot, boomerang) goes at the lock-on target, as in OoT.
- **OoT bow → Skyrim bow**, with fire, ice and light arrows. The plugin fires the arrows itself, straight at OoT's
  **aim camera and reticle**, which come over to Skyrim while you aim. *New:* the right stick turns the aim view too.
- *New:* **OoT's magic.** Din's Fire (scales with Destruction), Nayru's Love (the remake's own diamond-shaped crystal,
  read from its effect files) and Farore's Wind cost what they cost in OoT, taken from the magic meter, which doesn't refill by itself.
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
  blast, or set down with A), **bombchus** and **Deku Nuts** (flash + stagger). *New:* the bomb itself turns red and
  glows before it blows, bombchus blink red as in OoT, the blast is OoT's with a real light, and bomb blasts and the
  boomerang cut grass and break breakables. The Deku Nut bursts at Link's feet with the remake's own flash. *New:* the remake's own tool sounds
  (bow draw and release, hammer swing and ground hit, slingshot, stick).

  <img src="docs/img/bomb_blast.gif" width="360" alt="OoT's bomb: it pulses red faster and faster as the fuse runs down, then the blast: flash, fireball, smoke cloud, ground ring and light">
- **Iron Boots** (no stagger, sink and walk on lake beds) and **Hover Boots** (walk on air for a moment). The boots
  follow what OoT has on.
- *New:* **Goron and Zora tunics** for adult Link, chosen in the item menu's Equipment tab under the boots (OoT Link
  changes too, and a tunic put on in OoT's own menu shows in Skyrim). They are the remake's own models, built from your
  game files (or a tunic mod, e.g. the Simple Tunic ones, with `--tunic-goron` / `--tunic-zora`), with the same cloth
  physics as the Kokiri tunic. Zora Tunic: water breathing, frost resistance, and freezing water no longer chills you
  (Survival Mode; other mods' cold-water spells can be listed in the INI), and faster swimming with a cheaper swim
  dash. Goron Tunic: high fire resistance, lingering burns cut short, and no stagger from fire hits (dragon fireballs).
  Child Link never wears them, in Skyrim or in OoT. Needs `OoTBridgeTunics.esp` in the load order.
- The remake's own item models, built from your game files, appear in Link's hands.
- *New:* **Lens of Truth** (d-pad up, both ages). Link wears the remake's Lens goggles and the screen takes the
  remake's Lens look. Enemies using an invisibility potion or spell show up as they are while the Lens is on, and their
  invisibility comes back when it goes off. It also shows who is secretly a **vampire** or a **werewolf** (Alva, the
  Companions' Circle and others) with a mark over them and a message the first time. It drains magic at the remake's
  rate.

### Child Link's tools
- **Slingshot** (the remake's clips, its band stretching to Link's hand, seeds at the reticle), **Boomerang** (curves
  out, homes on the Z-target, stuns, brings loose items back), **Deku Stick** (held and swung like the sword until it
  breaks, with its overhead slam) and **bombs** (lifted, thrown and set down with his own clips). *New:* young Link
  uses the remake's child clips for every tool, the bombchu and the Deku Nut, and stands behind his shield as in OoT.
  *New:* the **Deku Stick catches fire** at torches and campfires, as in OoT, with the remake's stick flame and a light.
- *New:* only young Link's own gear shrinks to his size (the Kokiri Sword, Razor and Gilded Swords, Phantom Sword,
  Deku, Terminan and similar shields; a list in the INI). Turning young gives him the Kokiri Sword and Deku Shield if
  he has none.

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
  mods' dungeons and towns get hints too), cell, quest and more ([docs/NAVI.md](docs/NAVI.md)). About 270 come with it
  for Skyrim, Dawnguard and Dragonborn. **Add your own:** [docs/NAVI_GUIDE.md](docs/NAVI_GUIDE.md), a step-by-step
  guide for players (also in the hint folder as `_How to add hints and comments.txt`).
- *New:* **Navi's comments.** Little remarks in the remake's speech balloon when something happens: a new place, a
  fight, a lock-on, a kill, low health, nightfall and dawn, the weather, a level up, swimming, standing idle. They
  never stop play, and the hint files can add more (48 come with it; same guide).
- *New:* **Navi is a light source**, glowing and lighting the world around her as in OoT, drawn the way the remake
  draws its fairies, with a **fairy dust trail**.
- *New:* **Navi behaves like OoT's:** she hovers over the NPC Link talks to (and over anyone in talking range),
  glowing green, bobs in place when Link stands still, and comes back when the talk is over.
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
  Link needs (no hearts at full health) and differ for adult and child Link. *New:* Business Scrub seeds are a rare
  drop once Link owns one. Hearts glow softly and give a faint light.

### UI
- **OoT hearts** replace Skyrim's health bar while following. Magicka shows as OoT's **magic meter** and gold as **rupees**.
  *New:* hearts can come from a Longshot heart mod (`--hearts-mod "Classic HUD Hearts"`).
- *New:* **the remake's HUD**, rebuilt from its own art and placed as in the remake: hearts and the segmented magic bar
  top left, the d-pad below (Lens of Truth up, ocarina left, Navi right, boots down), the RT item box top right with
  its count (plus an X box with your Skyrim weapon's icon, drawn from your own Skyrim data), the A action on a bar
  at the bottom (no "Talk" for enemies), rupees when they change, and the remake's Navi icon on the d-pad.
- *New:* **Epona's carrot gauge** on the HUD while riding, and the **gold-rimmed hearts** of Double Defense.
- *New:* **Map tab** in the hold-Back menu: Skyrim's map redrawn in the remake's ink-on-parchment style from your own
  Skyrim.esm (mountains, forests, roads, towns), in the remake's cloud frame, Navi where Link is; zoomed in, towns and
  the places you've found get the remake's scroll banners. Solstheim, the Forgotten Vale, the Soul Cairn and Blackreach
  have their own maps, picked by where you are. *New:* it works like a map: a cursor that pans and snaps to places,
  zoom, and waypoints you can place.
- *New:* **stamina wheel** in place of Skyrim's stamina bar, BotW / TotK style: beside Link while stamina is below
  full, an outer ring for stamina past the first wheel, red until full after running dry. *New:* or **Skyward Sword's**
  lime-slice gauge by Link's waist, flashing red when nearly empty (pick the style in the menu). Off by default (for a
  stamina-wheel mod of your own); turn it on in the Settings tab.

  <img src="docs/img/sswheel.gif" width="160" alt="The Skyward Sword stamina wheel draining, flashing red, exhausted and refilling (drawn by the bridge's own tool)">
- **OoT item menu.** Hold Back while following, read live from OoT's save data ([docs/ITEMS.md](docs/ITEMS.md)). A tap
  still opens Skyrim's menu. *New:* redesigned as the remake's Items screen: every item in the remake's own cell
  shape and position on its carved wood, gold for the item on RT, the remake's cursor, and an info panel with the big
  item picture, its name and the remake's description. Skyrim **health and magicka potions** have their own cells, and
  the **Shouts** and **Powers** tabs (LB/RB, paged when there are many) put a Skyrim shout or power on RT.
  *New:* a **Settings** tab: about fifty of the bridge's options (HUD, Navi, Z-targeting, tools, drops, Epona,
  parkour...) switched in game with the d-pad, applied at once and saved to the INI.
- *New:* **quick select** (hold RB): the remake's item carousel. Slide to an item and let go to put it on RT; OoT
  takes the pick at once.
- **OoT dialogue window** over Skyrim's dialogue: the remake's message box and fonts, with typed-out lines and gold topic
  choices. *New:* the item get shows the remake's text window with the item's name and description.
- *New:* **Navi's speech balloon** (the remake's own shape) for her comments, floating by Navi, and her hint window.
- **Compass bar** restyled like the remake. Skyrim's quest markers stay on it.

### Zelda music and sounds *(new)*
- **Zelda music in Skyrim** (`OoTBridgeAudio.esp`, built from your own files by `tools/make_oot_audio.py`). Skyrim's
  music types play the remake's own tracks, put together the way the remake plays them (Hyrule Field's chained
  segments, Kakariko's and the Market's day and night pieces, the layered dungeon themes), and, if you point the build
  at them, your copies of the **Breath of the Wild** and **Tears of the Kingdom** soundtracks (`--music-botw`,
  `--music-totk`, any .m4a / .opus / .mp3 via ffmpeg). Each track plays where it fits: Hyrule Field by day across the
  wilds, each region mostly its own Zelda places (Korok Forest, the Great Deku Tree and Kokiri Forest in forests,
  Gerudo in the Reach, Zora's Domain, Lurelin and the seaside on the coast, the freezing fields, Mount Hylia and the
  sky islands in the snow and mountains, TotK's shrine-side themes everywhere), quiet gaps between tracks, night themes, village themes in towns (day / night), stables, shops and the Song of Storms windmill in inns, the
  Temple of Time in castles, shrines, caves and temples in dungeons by kind, field battles in fights and boss battles
  (the Gleeok for dragons) on Skyrim's boss condition, the secret chime for places found, Heart Container and medal
  fanfares for rewards and level ups, the Spiritual Stone for Words of Power, Game Over, and the Fairy Fountain on the
  main menu. Every track is levelled to one loudness and encoded to xWMA with the Creation Kit's encoder. Untick the
  plugin for Skyrim's music.
- **The remake's UI sounds** on Skyrim's menus (cursor, confirm, cancel, tabs, the pause and map screens), a Piece of
  Heart for a skill up, a Heart Container for a level up, the song-played-right chime for a finished quest or a Word
  of Power learned, and rupees for gold. The bridge's own windows (item menu, quick select, dialogue lines) got the
  remake's sounds too, and **OoT's low-health beep** plays while the hearts are critical (`[Sounds]` in the INI).

### Relics of Hyrule *(new)*
With Relics of Hyrule installed:
- **The remake's models in its items**, built from your game files (`build_assets.py --relics <its mod folder>`, into an
  "OoTBridge Relics Models" mod that goes above it): the Master Sword in every state, the Kokiri Sword, the Biggoron's
  Sword and Giant's Knife, the hammer, the Hookshot and Longshot, the shields, the masks and more, each with the
  remake's sheath. Their stats, scripts and quests stay Relics of Hyrule's. The Kokiri Sword and Deku Shield are child
  Link's size.
- **The Mirror Shield** works as in OoT: raised, it stops spells and dragon breath from the front, and a timed block
  sends them back. *New:* it is the remake's Mirror Shield (with the textures of the OoT mod
  "original-mirror-shield" if you have it; the Gerudo variant in the remake's own), sprays and beams bounce off it the
  whole time it's raised, as with Twinrova's beams, Link holds his guard, and the reflected beam hurts everything it
  touches.
- **The Fairy Bow** is the remake's, rigged as a Skyrim bow; the
  **corrupt Master Swords** take Dark Link's colours; and a new **Phantom Sword**, modelled from scratch.
- **The Master Sword** glows like BotW's while its power is up, leaves cyan swing trails, deals ×1.5 damage to undead,
  daedra, dragons and vampires, and banishes daedra weaker than Link (scaling with his level).
- **OoT's enemies** take over Relics of Hyrule's creatures (see *OoT's creatures in Skyrim* above).
- **Songs:** each ocarina song casts Relics of Hyrule's own song where it has one; per song you choose its effect, the
  bridge's or both (`[Relics]` in the INI).

### Works with other mods *(new)*
- **FreeClimb**: BotW-style climbing while following, with the remake's own wall-climb clips on Link. *New:* as
  automatic as the mantle: a face too tall to mantle starts the climb by itself.
- *New:* **Precision**: the blade hitbox uses its settings (see Combat).
- *New:* **Object Impact Framework**: Link's swings, Din's Fire, bombs and thrown pots hit objects (hay burns, books
  catch, bottles break...). **Grab And Throw**: its distraction and hit events for Link's throws.
- *New:* **Underwater NG and Underwater Bubbles**: breath bubbles rise from Link's head while he dives, and Deep Lungs
  and its swim speed count for Link.
- *New:* **True Light / Light Placer**: the bridge's lights (Navi, bombs, the lit Deku Stick, fire creatures, lanterns,
  the Master Sword) are inverse-square lights in True Light's style.
- *New:* **Open Shaders preset "OoT Remake Look"** (`tools/make_cs_preset.py`): lighting and tone map from the
  remake's own environment settings.
- **SkyParkour, Skyrim's Paraglider, Better Jumping NG**: all work with follow mode. Hold jump to glide (Link takes a
  glide pose), and the mantle learned their ledge rules and a vault.
- **Fluid Motion**: compatible, and Skyrim's navmesh is a second ground source for follow mode.
- **EVG Animated Traversal**: its ladders, ledges and gaps are usable from follow mode.
- **Outfit Recognition Framework**: Skyrim's NPCs comment on Link's outfit, and the bridge adds **NPC remarks of its
  own** about Link, many for **child Link** (editable JSON in `OoTBridgeRemarks\`). Optional voices with xVASynth's
  Skyrim voice models (`tools/make_remark_voices.py`), spoken through Skyrim's own dialogue.
- **Detailed MiniMap** restyled as the remake's minimap (*new:* fewer icons by default, each kind switchable, Skyrim's
  own where OoT's made no sense), and **SKSE Menu Framework** (see Requirements).

### Models made for the bridge *(new)*
![The remake's Mirror Shield: front, back and the Gerudo variant](docs/img/mirror_shield.jpg)
*The remake's Mirror Shield in place of Relics of Hyrule's: front, back (grip) and the Gerudo variant.*

<img src="docs/img/mirror_beam.gif" width="480" alt="A Dodongo breathes fire at Link; the stream bounces off the raised Mirror Shield on the mirrored angle and burns a Lizalfos">

*The Mirror Shield bouncing a Dodongo's fire into a Lizalfos (Link held in his guard).*

![The Phantom Sword beside the Master Sword](docs/img/phantom_sword.jpg)
*The Phantom Sword for Relics of Hyrule, modelled from scratch (procedural, no game data), beside the Master Sword.*

![The Master Sword plain, glowing and with its swing trail](docs/img/master_sword.jpg)
*The Master Sword: BotW's glow while its power is up, and its cyan swing trail.*

<img src="docs/img/master_sword_trail.gif" width="300" alt="The glowing Master Sword swinging with its cyan trail (animated)">

![The corrupt Master Sword in Dark Link's colours](docs/img/dark_master_sword.jpg)
*The corrupt Master Swords in Dark Link's colours.*

![The Fairy Bow at rest and drawn](docs/img/fairy_bow.jpg)
*The remake's Fairy Bow, rigged as a Skyrim bow.*

![Epona](docs/img/epona.jpg)
*Epona, on her own skeleton with cloth physics for her mane, tail and saddle flaps.*

*Software renders (not in-game captures). The weapons and the Mirror Shield are shown with their new material look
(the remake's roughness and metal maps: specular, steel reflections, metal tinted by its colour), lit the way Community
Shaders lights them, approximated; in game the steel reflects its surroundings. The game-derived models themselves are
never in this repo: the asset build makes them from your own files.*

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

> **Reproducibility (checked 2026-11-30):** `build_assets.py` was run in a clean copy of this repo with nothing but the
> game files (and, for the optional steps, Relics of Hyrule, the Goron/Zora tunic mods and the music folders), and
> every output was compared with the author's installed build. Link's clips (adult and young), Navi, Epona, the items
> and drops, the Great Spin effect, both perk plugins, the voices and sounds, the music, the HUD and menu sprites, the
> weapon icons, the Song Lock, OoT's creatures (meshes, textures, animations) and all 82 Relics of Hyrule models came out
> byte-identical. Cloth and item tables matched to the last rounding digit, and the hearts matched when built with
> `--hearts-mod "Classic HUD Hearts"`. What is meant to differ does: Link's clothing, because the author uses Longshot
> clothing mods ("Link Overhaul" textures, "Simple Tunic" meshes, "1998 - Young Link" for young Link; `--child 1998`
> builds that one) and bakes the tunics' woven tile into them (`tools/bake_cloth_tile.py`); those are manual steps in
> [MODLOG.md](MODLOG.md). In the safe field, one start position sits a few units higher. A full build takes about ten
> minutes (the first run takes longer: it downloads the tools and exports every model). Matching versions are required: Longshot v3.2.0 and Skyrim 1.7.104.

## Requirements
- **Skyrim Special Edition 1.7.104** (AE runtime) + [SKSE64](https://skse.silverlock.org/) +
  [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444). Mod Organizer 2 recommended.
  `bAlwaysActive=1` in `skyrim.ini` so Skyrim keeps running unfocused.
- **Longshot v3.2.0**, the static recompilation of the Switch 2 *Ocarina of Time* remake, built from your own dump.
  Control bridge on in `longshot_env.txt`: `HOS_CONTROL=ootbridge`, `HOS_CONTROL_MEM=rw`.
- **Python 3.11+** with `pip install numpy pillow zstandard oead`, for the reader and the asset build. The build
  downloads Switch Toolbox and PyNifly itself and compiles four small helpers with the .NET compiler that ships with
  Windows. No Blender or xEdit is needed.
- **Visual Studio** (Community 18 in `build.ps1`; edit `$vs` for another version) with its bundled CMake and vcpkg,
  to build the plugin.
- Optional: Open Animation Replacer, Precision (combat works with and without it), Destructible Skyrim (OoT drops
  from broken things).
- Adjusted for automatically (`[OtherMods]` in the INI): SKSE Menu Framework (its windows take the controller from
  OoT while open) and Detailed MiniMap (its D-pad-down pad combos clash with OoT's controls and are switched off; it
  is made to look like the remake's minimap once: lower left at the remake's own size, square, flat, north
  up, the remake's map colours, frame and icons from `tools/make_oot_minimap.py`). Variadic Collision Dynamics, Dynamic Combat
  Collision, Accurate Projectile Collision, Accuracy / Core Impact Framework and Stealth Fixes need nothing.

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
| `--tunic-goron` / `--tunic-zora <mod folder>` | Adult Link's Goron / Zora tunic from a Longshot tunic mod instead of the remake's own |
| `--relics "<MO2>\mods\Relics of Hyrule SE"` | The remake's models for Relics of Hyrule's items, into an "OoTBridge Relics Models" mod beside `--install` (put it above Relics of Hyrule) |
| `--music-botw` / `--music-totk <folder>` `--ffmpeg <ffmpeg.exe>` | Your copies of the BotW / TotK soundtracks join the Zelda music |
| `--only items,sounds` / `--skip safe_field` | Run some steps only (`--list` shows them) |
| `--force` | Redo the exports even when they are up to date |

The first run takes a while (over an hour: the model exports through Switch Toolbox are slow); later runs reuse what is done and take minutes. [BUILD.md](BUILD.md) explains each step.
Enable the mod in MO2, then start the brain side:

```powershell
python -I tools\ootbridge_reader.py
```

Start Longshot and Skyrim and load a save: follow mode starts by itself once OoT's Link is there (the item menu's
Settings tab, or `FollowOnLaunch=0` in the INI, turns that off). **F7** switches it off and on.

| Key | Action |
|---|---|
| F7 | Follow mode on/off |
| F9 | Link's model on/off |
| F10 | Switch Link's age (or pray at a Shrine of Akatosh) |
| ZL (hold) | Z-target |
| Back (hold) | OoT item menu (tap: Skyrim's menu) |
| RB (hold) | Quick select: slide to an item, let go to put it on OoT's item button (RT uses it) |
| LS (ocarina out) | Song list: every song Link knows, with its notes as Xbox buttons |
| Back (hold) → Map tab | LS move, RS zoom, X current location (cities, towns and places found named when zoomed in) |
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
