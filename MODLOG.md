# MODLOG — OoT Link × Skyrim

## 2026-11-22 — Passthrough: recon and proposed route

### What exists already
- Pattern 1 (content port) is done: adult Link from the remake's bfres as a Skyrim race/armor (`BUILD.md`).
- Host: Skyrim SE `SkyrimSE.exe` 1.7.104.0 (Steam, `X:\SteamLibrary\...`), SKSE `skse64_1_7_104.dll`, Address Library
  has `versionlib-1-7-104-0.bin`, MO2 at `X:\MOSKYRIM`.
- Guest: Longshot v3.0.0 (source 87cb36aa), a static recompilation of the Switch 2 Ocarina of Time remake
  (title 0400486024DEC000), at `X:\The Legend of Zelda Ocarina of Time ReCompiled\`. Vulkan (`longshot_vk.dll`),
  OptiScaler + ReShade in `bin\`, OptiScaler's ASI loader (`winmm.dll`) present, `LoadAsiPlugins = auto` (off).
  Built locally by `X:\Longshot\LongshotLauncher.exe` from a `.nup` package.
- Toolchain: VS Community 18 with bundled CMake and vcpkg; Python; Blender 5.0 + PyNifly.

### Nearest prior project: TwilightBridge (user-supplied reference)
https://github.com/YamadaAsaemonGurei/TwilightBridge @ acc51ce (2026-10-05). Read, not run.
- Twilight Princess runs in Dusklight (a decomp-based PC port) as Link's "brain"; Skyrim is the world.
- Brain → host: `LinkState` (pos, facing, attack capsules, props, flags) + joint pose, TP units, Y up,
  named shared memory `Local\TPBridge_v15`, seqlock. Host → brain: GameCube pad, lock targets, Skyrim terrain
  fed into a white test room in TP so Link climbs/collides with Skyrim geometry.
- Skyrim side: CommonLibSSE-NG SKSE plugin, 1.6.1170 only. Draws Link with converted models, drives the camera,
  turns TP hits into Skyrim damage.

### The big difference here
Dusklight is a decompilation with a mod API, named structs and hookable named functions. Longshot is closed:
`work\sa\image\functions.json` lists 294,522 functions with no names; guest ARM64 image at guest address
0x80000000 (main .text 63 MB). So every guest-side fact (where Link is, his skeleton, his collision) has to be
found by reverse engineering the live process. Reading state out is feasible (memory scan while the user
plays); writing Skyrim collision *into* the guest (TwilightBridge's terrain feed) is much harder and is
deferred.

### Proposed route (pending user choice)
Live passthrough, state exchange, one direction first:
1. Guest reader: an external process opened read-only on `longshot.exe` (no injection, no writes), later
   optionally an ASI via OptiScaler's loader. Publishes Link's position/facing, then his bone pose.
2. Host: SKSE plugin reads it and drives the existing OoT Link race character in Skyrim (position delta, then
   live skeleton pose onto the race skeleton).
3. Later: input routing and a collision back-channel.

### First slice and its check
SKSE plugin logs one line and publishes Skyrim player x + frame counter; guest reader publishes its tick and
(once found) Link's x. Both sides log the other's value with frame counters. Pass = values agree while walking.

### Rules
- Guest data comes only from the user's own cartridge dump; nothing from the game is committed or published.
- Guest process is only read from outside until a later step needs more; single-player, offline.

## 2026-11-22 — Route chosen and first live findings
- User chose **full brain** (TwilightBridge-style). First slice built: `bridge/protocol` (v1, 176-byte block),
  `bridge/skyrim-adapter` → `OoTBridgeSkyrim.dll` (CommonLibSSE-NG f0ed2fb, which lists 1.7.104), `tools/ootbridge_reader.py`
  (brain side, read-only), `tools/longshot_scan.py` (read-only scanner, command-file server). Protocol self-test passes.
  Plugin installed to MO2 as `OoT Bridge (test)`; **not yet run in Skyrim**.
- `longshot.exe` runs **elevated**; normal processes get ERROR_ACCESS_DENIED on PROCESS_VM_READ. Scanner/reader run
  from an admin PowerShell; the reader creates the mapping with a DACL that lets the interactive user open it.
- **Guest base is fixed: host = guest + 0x1000_0000_0000** (4/4 `.rodata` samples matched; guest heap seen at
  guest 0x10_0000_0000..0x10_8000_0000).
- **Link's position** (Hyrule Field, adult save): ~10 copies, e.g. guest `0x100743BD2C`, `0x1007472AB0` (followed by
  a unit vector, maybe facing), `0x100743CC80`. Verified live: tracks walking at ~5.4 units/s → units are very likely
  metres, Y up. Addresses are heap: expect them to move on scene load; a pointer path is the next RE job.
- Also found 0x70-byte ground-contact records (pos + surface normal) at guest `0x106C722BF8`; they lag the actor.

## 2026-11-22 01:12–01:16 — First slice PASSED in both real games
- Skyrim 1.7.104 loaded `OoTBridgeSkyrim.dll` (log: "runtime 1-7-104-0", created `Local\OoTBridge_v1`). Needed
  Address Library + the bridge mod ticked in MO2's Default profile (everything else there is unticked).
- Reader (admin) attached, guest base confirmed by the fast check, published status 0x7 with Link's position.
- Both directions seen: reader logged Skyrim's tick (~60/s) and player position changing as the user walked; Skyrim
  logged "brain up" and Link's position (85.33, 157.95, 161.94). Link walking in OoT moved (85,158,162)→(44,154,137)
  in the reader's log. Mixed-elevation mapping not exercised (both games and the reader were elevated this run).
- **Finding:** Skyrim stops ticking whenever its window is not focused (host tick froze each time the user switched
  to OoT), so Skyrim never logged Link moving. The full-brain setup needs the unfocused game to keep running:
  Skyrim `bAlwaysActive=1` (or equivalent), and still to check whether the recomp simulates while unfocused.

## 2026-11-22 01:20–01:26 — Both games now run unfocused
- Skyrim: `bAlwaysActive=1` added to `[General]` of MO2's profile INI `X:\MOSKYRIM\profiles\Default\skyrim.ini`
  (profile uses local INIs; backup `skyrim.ini.before-ootbridge-alwaysactive`; window already 1280x720 windowed).
  Measured: the plugin log shows a steady 60 ticks/s for 30 s while OoT had focus (it froze before the change).
- Recomp: no pause-on-focus-loss seen. With Skyrim focused, `status` over the control bridge showed frame +70/s,
  fps ~70, state `play`, `stalled` false for 8 s.
- **Longshot has a built-in control bridge** (found in the exe's strings; its docs/control.md isn't shipped):
  `HOS_CONTROL=<name>` in `longshot_env.txt` serves JSON requests on `\.\pipe\<name>` (this user only, no TCP);
  `HOS_CONTROL_MEM=ro|rw` adds `mem_read`, `mem_read_many`, `mem_write`. Other commands: status, press, stick, sequence,
  release, saves, teleport, age, shot, wait, option_get/option_set, subscribe (events present/state/log/map/oot),
  quit, relaunch, symbols. Its text says scripted and control-bridge presses count with the window in the background,
  and the player's keyboard/mouse stay out. Enabled as `HOS_CONTROL=ootbridge`, `HOS_CONTROL_MEM=ro`
  (backup `longshot_env.txt.before-ootbridge`). Client: `tools/longshot_control.py`.
  A normal-privilege client connected fine although the game runs elevated, so the bridge can drop the admin reader.
- Possible input bleed: Skyrim's player moved at moments the user may have been playing OoT; with bAlwaysActive the
  controller may reach both games. To confirm; the contract already says input goes to one game at a time.

## 2026-11-22 01:27–01:34 — Reader now uses Longshot's control bridge (no admin, no addresses)
- `status` and the `oot` event carry the game's own Link state: `pos` [x,y,z] (2 decimals), `facing` and `camera`
  (degrees), `map` (e.g. HyruleField_Adult), `age`, `life`/`max_life`, `rupees`, `event`, `loading`, `prompt`, `music`.
  So no memory scanning is needed for position, and it survives area changes.
- `subscribe` `{"events":["oot"],"every":1}` delivers one event per game frame (200 in 3 s, ~67/s); a `status` round trip
  is ~13 ms (median of 30).
- Pipe name: `HOS_CONTROL=ootbridge` serves `\.\pipe\ootbridge` (not `longshot-control-...`).
- `tools/ootbridge_reader.py` now defaults to the control bridge (old memory route kept behind `--link`). It runs at
  normal privileges; facing goes out in radians; `kLinkFound` is cleared while `loading`.
- Shared-memory DACL is now this user's SID + SYSTEM + admins on both sides (reader done; plugin rebuilt but **not
  installed yet**: Skyrim holds the DLL open). Seen working: normal-privilege reader created the mapping first and the
  elevated Skyrim (old plugin) opened it.
- **Verified live:** with OoT focused and Skyrim in the background, Skyrim's plugin logged Link walking from
  (50.92, 159.26, 213.48) to (19.85, 157.67, 222.57) while its own tick kept running at 60/s.

## 2026-11-22 01:36–02:02 — Follow mode: the Skyrim player follows OoT Link
- Mapping (bridge/skyrim-adapter/src/mapping.h, offline test tests/mapping_test.cpp passes: 4000 random engages ×
  both axis choices). OoT (x, y, z) → Skyrim (x, −z, y) × 70; heading = π − facing; on engage the OoT frame is rotated
  so Link's facing equals the player's heading. Same axis conversion as TwilightBridge's TP→Skyrim (independent check).
  Facing convention re-measured live: facing −38.4° while moving at −38.3°.
- Camera: the control bridge's `camera` is the look direction in the facing convention (running "away from the
  camera" gave facing ≈ −38°, camera −24.9°, not 180° off). Skyrim's third-person `freeRotation.x` follows it.
- Protocol v2 (`Local\OoTBridge_v2`): adds cameraYaw, life/maxLife, status bits event/loading/adult; size still 176.
- Follow v1 (absolute anchors, z kept) drifted through Alternate Perspective's start room walls into the void and
  fell (z to −1500). Follow v2 moves by Link's per-frame step and refuses steps with no ground (ray down from
  +65 to −300), climbs over 45, or a wall within a body-width at knee/chest height; ground-snaps z.
- **Verified live (v2, still in APStartCell):** 1408 steps taken, z stayed ≈0, 306 steps refused by walls, 1 by
  no ground; camera turned with OoT's; the character turned to face the camera when Link walked towards OoT's camera
  (user-confirmed). When steps are refused, OoT and Skyrim positions diverge (expected until Skyrim collision is fed
  to OoT).
- Lesson: one "test" ran with the reader stopped and F7 never received; the user's controller moved Skyrim directly
  (input bleed) and looked like following. Check the log for `follow engaged` / `brain up` before trusting a report.
- Seen: a few "follow resumed" (Link briefly not valid / brain stale) during play; cause not yet looked at.
- Plugin rebuilt with a log-line fix (mapping name); not installed yet (Skyrim holds the DLL).

## 2026-11-22 02:05–02:12 — Walk/run animation while following
- Follow now keeps its own target position (`g_followPos`) and pins the player there every tick, so Skyrim's own
  movement can't add to Link's. Link's ground speed is estimated per OoT frame (smoothed).
- Animation experiment with 4 modes (F8 cycles; INI `AnimMode`, default 2):
  1 graph variables (Speed/SpeedSampled/Direction), 2 movement input (PlayerControls moveInputVec = forward × Link
  speed / RunSpeed 5.4 m/s, movement controls off), 3 same with controls on, 0 off.
- **Mode 2 works (user-confirmed + log):** graph Speed followed Link: 346–369 when Link ran 5.0–5.9 m/s, 58–82 at
  1.6–1.8 m/s, 0 when standing; actor state running/forward set while moving. Modes 1 and 3 were **not** tested:
  the log shows no F8 press in that session.
- Seen: a few log samples show moveInput 0.00 while Link moved fast; cause unknown (not visible to the user).
- Possible jitter source to watch: the player is re-pinned at ~60 Hz while Skyrim may move it between ticks.

## 2026-11-22 02:14–02:30 — Controller bleed fixed; Skyrim activation from OoT (activation untested)
- OoT already ignores the pad when unfocused (`controller_in_background=0`); only Skyrim bled (bAlwaysActive).
- Plugin: while Skyrim is not the foreground window, ControlMap groups movement, looking, activate, menu, POV,
  fighting, sneaking, main four, wheel zoom, jumping are switched off; restored on focus (follow's own movement lock
  is re-applied). INI `BlockBackgroundPad=1`. **Verified live:** log shows off/on at each focus change; user
  confirmed follow-on is clean (no attacks/jumps/menus from OoT button presses). Follow-off case not reported.
- User then found NPCs/doors can't be used while playing in OoT (same problem TwilightBridge had). Built (not yet
  verified in game):
  - Skyrim still receives gamepad events in the background, so the plugin catches the pad's "Activate" user event;
    when following, Skyrim unfocused, no Skyrim menu open, OoT not in an event and OoT's `prompt` is "Empty"
    (new status bit kPromptEmpty), it activates the best ref within 220 units in front (NPC, door, container,
    activator, flora, items) with ActivateRef.
  - While a Skyrim menu (dialogue, container, barter, lockpicking, book, message box, tween/inventory/map...) is open
    during follow, Skyrim gets the pad back and sets host flag kWantsPad; the reader then holds OoT's input with an
    exclusive neutral `stick` (300 frames, renewed when OoT reports it done) and sends `release` when the flag drops.
  - Control-bridge facts measured: `stick` replies only when it finishes; during a long exclusive hold `status`
    shows input `{"queued":1,"exclusive":true}`; `release {"all":true}` ends it at once (`released: 1`).

## 2026-11-22 15:50–16:10 — Activation verified; native prompt attempt; input blocking moved to handler hooks
- **Verified live:** with follow on and OoT focused, A in OoT activated Skyrim things in front of the character:
  doors opened, a chest opened (Skyrim menu then took the pad, reader held OoT's input, released on close),
  Falkreath Guard talked. Presses before F7 do nothing by design (activation only runs while following).
- With player controls switched off, gamepad A arrives with an empty user event ("") instead of "Activate"; the
  plugin now also matches the raw code (INI `ActivateButton=0x1000`, Xbox A). Trees removed from candidates
  (one "Harvest - TREE" was refused).
- Prompt v1 = HUD notifications ("A: Steal - Tankard"): showed top-left; user wants Skyrim's native prompt instead.
- Prompt v2 = HUDData kSetCrosshairTarget to HUDMenu (same route as CommonLib's SetHUDMode), re-sent ~4 Hz:
  log shows correct targets ("Open - Wooden Door", "Search - Chest", "Steal - Tankard") but **no prompt drawn**.
  Likely cause: the HUD hides its activate prompt while the Activate control is disabled.
- So input blocking no longer uses ControlMap::ToggleControls at all. It now refuses input at Skyrim's handlers
  (CanProcess vfunc 1): follow mode blocks Movement/Sprint/Run/AutoMove/ToggleRun/Jump; background (unfocused,
  no Skyrim menu holding the pad) blocks those plus Look/ReadyWeapon/Activate/Shout/AttackBlock/Sneak/TogglePOV
  and the MenuOpen/Favorites menu handlers. TwilightBridge made the same switch because Skyrim's AI won't attack
  a player whose controls are disabled. **Built and installed; not yet verified** (prompt display, no-bleed,
  enemies attacking while following).

## 2026-11-22 16:10–16:25 — Native Skyrim activate prompt working
- Handler-hook blocking (instead of ToggleControls) made the HUD draw its native prompt (user screenshots).
- Fixed: rollover text came from reused HUDData ("InventoryMode", or bare "A"); now filled with
  `TESBoundObject::GetActivateText(ref)`, as the engine does. Reach tightened to 160 units, ±45° cone (or <60
  units), |dz| < 130, plus a line-of-sight ray from chest height (hit must be the object itself or nothing before
  90% of the way). With nothing in front, the prompt is cleared at ~4 Hz so Skyrim's camera-crosshair prompt can't
  show things A wouldn't use. **User-confirmed:** text correct, reach right, no stray prompts.
- Open: camera pitch doesn't follow OoT (the control bridge only reports camera yaw). User chose exact sync:
  find OoT's camera in memory next.

## 2026-11-22 16:25–16:50 — OoT camera tilt found and copied to Skyrim
- OoT's camera block (Longshot v3.0.0, found by scanning while the user orbited the camera): +0x00 camera position,
  +0x0C.. view-projection rows (scales 1.07/1.86), +0x2C unit forward vector. This run at guest 0x100743CC80; the
  same address held Link's position in the first session, so the reader finds it by shape (unit vector at +0x2C
  pointing from +0x00 to Link, 0.5–30 m away) within ±8 MiB of 0x1007400000 via the control bridge's mem_read
  (≤1 MiB per request, ~1 s; ≤64 ranges per mem_read_many). Found in 1.0 s; live pitch 14.08° matched the matrix.
  Status `camera` (yaw) equals the camera→Link direction (−114.9° vs −115.0°).
- Protocol v2 += cameraPitch (radians, + = up) and status bit kCameraPitch; Skyrim applies it with
  Actor::SetLooking(−pitch × PitchScale), limited by MaxPitchDegrees (now 89).
- Fixed after first test: (1) steep tilts failed the "points at Link" test, the block was dropped and re-searched
  (up to ~17 s) → tilt froze; steady-state now only needs a unit vector and camera ≤40 m from Link, re-search after
  2 s of failure. (2) reading the pipe one byte at a time starved threads: Skyrim logged brain stale/up every second;
  chunked reads → 0 stale lines after restart; user: speed right, no more sticking. (3) self-test now uses a private
  mapping (it had been writing fake data into the live bridge).
- Measured OoT tilt range −89°..+84°; the old ±80° cap cut the ends. Raised to 89° (not yet verified in game).

## 2026-11-22 16:55–17:30 — Link's live skeleton pose found in OoT memory
- User chose the full route (Link moves exactly like OoT's Link), and confirmed the camera tilt works now.
- Skeleton from exported/Player_Adult/Player_Adult.dae: 327 joints, metres, Y up, 1.68 m tall (Skl_Root 0.906).
  Saved as work/oot_skeleton.json (name, parent, local and bind world matrices).
- Scanner gained `mats X Y Z R` (bone-like matrices near a point, several layouts, runs by stride; hits saved to
  work/scan/mats.json). World-space searches found no skeleton (one run was a history of the pelvis position).
- Longshot keeps Link's skeleton as arrays in skeleton order:
  - rest pose, model space: 64-byte records (padded rotation rows, translation floats 12-14), static
    (guest 0x10571536F0 this run);
  - rest pose, local: 96-byte records (static, 0x1057158870 → one record per joint);
  - **live local pose: 96-byte records at guest 0x105153F460 this run**: rotation in floats 0-2/4-6/8-10 stored
    as columns (read transposed), local translation 12-14, scale 20-22. 124 records changed within 1 s of idle.
- Proof (tools/oot_pose.py check): composing the live records along the hierarchy gives an upright body
  0.000-1.689 m, head at 1.41 m, bone lengths equal to the export (median error 0, 95% 1.5 mm). Read as stored
  (not transposed) gives a collapsed body (max 1.14 m), so the transposed reading is the right one.
- Readable through the control bridge (mem_read, 327 × 96 = 31 KB per read). Address will differ between runs:
  tools/oot_pose.py `find_pose` searches by shape (bone lengths); not yet tested or optimised.
- Next: stream the pose to Skyrim (new shared block), export Link's mesh with OoT's own skeleton to NIF (no
  retargeting, as TwilightBridge did), attach it to the player and set its bones every frame.

## 2026-11-22 17:30–19:20 — Link's model posed live from OoT's own skeleton (built, not yet seen in game)
- tools/export_oot_skeleton_nif.py: Link → SSE NIF without Blender, straight from the bfres2dae Collada (one index
  per vertex, identity bind shape) via PyNifly's low-level API. 327 OoT joints as nodes with OoT's names and exact
  bind locals (OoT axes, metres × 70), 23 skinned BSTriShapes (Eye_Outer/Eyeshadow skipped as before), 4 weights per
  vertex, SBP_32, shaders copied from the in-game-tested linkadult_body.nif. Inverse bind matrices equal the
  skeleton's bind to 3e-7. → mod/meshes/oot/link/bridge/linkadult_oot.nif (7.9 MB).
- tools/verify_oot_nif.py: reads it back (0 missing joints, 0 parent mismatches), bind-pose skinning reproduces the
  mesh to 0.04 units, and skinning with the live pose from the running game gives a natural idle Link
  (work/bridge/oot_nif_check.png).
- oot_pose.find_pose vectorised: 1 MiB reads take ~20 ms; a ±64 MiB sweep takes 2.2 s and found exactly one live
  array (no static copies passed the checks). Quick test skips root-motion joints (Skl_Root/Weapon_Root lengths
  bob). Address cached in work/bridge/pose_addr.txt and re-checked (plausible + not bind + changing).
- New channel Local\OoTBridge_Pose_v1 (protocol.h PoseBlock). Reader thread PoseStream (third control connection)
  publishes ~78 poses/s; checked by composing straight from shared memory (0–1.688 m, head 1.41 m). Re-searches
  after 1 s of implausible data (every third try ±512 MiB).
- Skyrim plugin: PlayerCharacter::Update hook (vfunc 0xAD, as TwilightBridge) → after the player updates, attach
  the NIF under a root node (OoT x→−x, y→z, z→y; scale Scale/70) to the player's 3D, hide the Skyrim body and head,
  copy every joint's local transform. Shown while ShowModel=1 (F9 toggles), follow mode on (ModelNeedsFollow=1)
  and a new pose arrived within 0.5 s; otherwise removed and the Skyrim body shown again.
- Deployed to "OoT Bridge (test)": DLL, NIF, Link's 44 textures (the "OoT Link (test)" mod is disabled in the
  profile, so the bridge mod carries them), [Model] keys in the INI.

## 2026-11-22 19:20–19:40 — First in-game look; flicker, facing, cloth
- User: Link appears and follows OoT's movement. Issues: Skyrim body flickers in now and then; cloth is stiff (cap);
  Skyrim can't turn the body freely like OoT.
- Flicker cause (log): 24 × "OoT model hidden (no live pose)" each followed 30 ms later by "attached" — a pose read
  that landed mid-write was treated as "no pose", so the body showed for a frame and the NIF reloaded. Fix: a torn
  read keeps the last good pose (64 tries with a pause), and the model is only removed after 1 s without a new pose.
- Facing: the model's root now turns by (heading Link's facing maps to − the player's actual heading) every frame,
  so the model faces exactly like OoT's Link whatever Skyrim allows the body.
- Cloth: in the pose array the Ph_Cap_1..6 rotations equal the bind pose exactly (std 0 over 3 s, while body bones
  move): OoT simulates cloth after this stage. Searches for the drawn pose found nothing: Link's head position in
  model or world space (tol 6 mm and 3 cm) is nowhere in the 2 GiB guest heap with joint-ordered neighbours
  (tools/find_final_pose.py), and a rotation search (tools/find_final_rot.py) only gave unstructured hits. The final
  palette is probably skinning matrices or lives outside guest memory. So: spring physics in the plugin for Ph_*
  bones that arrive at rest (tip = first child's offset, verlet with stiffness/damping/gravity, length kept, rotation
  = from-to of rest vs simulated tip); bones the animation moves keep it. INI ClothPhysics/Stiffness/Damping/Gravity.
- Built and deployed; not yet seen in game.

## 2026-11-22 19:45–20:05 — Cloth physics too intense, cap spinning, half blink
- User: physics there but far too strong; the cap and parts of the tunic spin by themselves while idle; Link
  half-blinks while it happens.
- Half blink: the "at rest" Ph_ bones include Ph_Eyelid_* and Ph_Eyebrow_* (and shoulder/elbow/calf/boot/Pred
  helpers), which are not cloth; the spring swung the eyelids. Now an allow-list (INI ClothBones): Cap, HatFringe,
  HatString, Feather, SkirtAdult, Sleeve, Back/Front/SideHair, Earing, Porch, WaistBelt, Belt (110 bones).
- Spinning, reproduced offline (tools/cloth_sim_test.py, the plugin's sim on the live pose, root still): bones swung
  up to 176° in the first second and kept swinging. Cause: each tip chased a target that moved with its
  already-simulated parent; down the cap's 7-bone chain the wobbles fed each other. Fix: one independent spring per
  bone measured against the ANIMATED pose, applied as a turn in the bone's own frame (chains still bend as a whole),
  plus a hard angle limit (ClothMaxAngle 40°, speed dropped at the limit). Defaults stiffness 20/s, damping 10/s,
  gravity 0.25. Offline: idle settles to ≤2.6° per bone with 0.00° swing; a run + 180° turn in 0.3 s peaks at the
  40° limit and settles within 1 s.
- Built; INI updated; DLL waits for Skyrim to close.

## 2026-11-22 20:10–20:50 — Link plays Skyrim's animations (chairs, beds, furniture, follow off)
- tools/make_sky2oot.py: the reverse of retarget_oot.py. Rigid fit redone against the VANILLA character skeleton
  (skeleton.hkx reference pose; the player's race is vanilla now): only the arms are re-aimed, spine/legs/head keep
  Link's posture, hand rigid with the forearm. Per mapped OoT joint: W_oot = W_sky * K, K = W_sky(bind)^-1 * ROT *
  R0 * W_oot(bind). 52 joints (spine, head, arms, hands, 30 finger joints, legs, feet). Pelvis offset -5.5 units
  (Link's shorter legs) when standing, 0 when seated. Writes OoTBridgeSky2OoT.txt + OoTBridgeJoints.txt (327 names).
- Offline check (skyrim_ref: male\chair_idlebasevar1.hkx, character skeleton.hkx, PyNifly hkx reader via a stub
  package): posed from Skyrim's chair idle, Link sits with thighs forward, hands in lap, pelvis on the seat (39 units)
  and feet on the floor (lowest foot joint 1.8); standing: feet on the floor (work/bridge/sky2oot_check.png).
- Plugin: Skyrim drives the model while sitting/sleeping/in furniture/riding (GetSitSleepState, IsOnMount), when
  follow is off, or without an OoT pose; OoT drives otherwise. Unmapped joints (face, cloth, finger tips) keep OoT's
  pose (or bind). Body hiding now culls only geometry and the FaceGen head (tracked, restored exactly), never the
  skeleton nodes, so Skyrim keeps animating the bones Link copies. Follow mode pauses while seated and asks Skyrim's
  character to get up when Link walks > 0.35 m in OoT (InitiateGetUpPackage, then IdleChairExitStart /
  IdleFurnitureExit). Furniture added to what A activates ("Use"). INI ModelNeedsFollow=0 (Link shown when not
  following too). Built and deployed; not yet seen in game.
- 2026-11-22: user confirmed in game: Link sits right in a chair (Skyrim-driven mode).
- Cloth-chain sweep (tools/find_cloth_chain.py, 2 GiB, 9 layouts) finished: 1552 ratio matches, 45 with a 0.100 m
  first segment; every one checked was a static rest copy (0x10547b7790, 0x1051886768, 0x1057156ab0), a scratch
  buffer (0x105153d640: points jump metres per second) or another object's smooth curve (0x1051e4a0c0: non-rotation
  matrices, a ~55-point spline in 3 buffers). OoT's cloth result is not in guest memory as positions/matrices in these
  forms; next candidate: host memory (Vulkan upload buffers) with the admin scanner.

## 2026-11-22 21:00 — Host-memory cloth search; weapons design
- Admin scanner `chain` (host memory, 19 GiB, 12,649 regions, 11.5 min): 1502 ratio matches, none at metre scale;
  the two Skyrim-unit-scale matrix runs (0x1c096a50340, 0x1c4e62388fc) are not palettes of Link's skeleton (best
  median bone-length error 7% with free scale). Remaining lead: GPU palettes in bfres smooth-matrix order (per mesh),
  not skeleton order. Cloth parked.
- Weapons/shields/Precision design written to docs/WEAPONS.md (user: shields "OoT feel + stats"; combat must work
  with Precision). Precision's public API can't add collisions; plan = real Skyrim attacks on the hidden body, with
  its WEAPON/SHIELD nodes moved onto Link's Weapon_R/Weapon_L joints in Precision's PrePhysicsStep callback.

## 2026-11-22 21:30 — Weapons phase 1: Skyrim weapon and shield models on Link
- Frames measured: Skyrim weapon NIFs grip at origin, blade +Y, edges ±X (iron sword/dagger/war axe); OoT's Master
  Sword (exported Weapon_Sword_Master) blade +Z on joint Weapon_R. Skyrim shield ground model (iron shield.nif) faces
  +Z (dome), up +Y; OoT's Hylian Shield on Weapon_L faces +Y, up +Z, centre (0.143, 0.06, 0) m. Pod_A's axes run
  sideways (OoT adds its own turn for the sheath), so the back mounts are designed on Spine_2: hilt over the right
  shoulder, blade to the left hip; shield flat on the back. Checked with tools/weapon_fit_check.py on the live pose.
- Plugin: equipped weapon in Weapon_R when drawn (scabbard stays on the back), weapon + scabbard on the back when
  sheathed; shield (ground model, centred) on Weapon_L when drawn, on the back when sheathed; left-hand weapon for
  dual wield; bows/crossbows not shown yet. Copies have collision stripped and the stray skinned shader flag cleared
  (TwilightBridge's fix). INI [Gear]: ShowGear, GearScale, <Hand|Sheath|Shield|ShieldBack><Pos|Rot>. Built, deployed.

## 2026-11-22 22:15 — OoTBridge Safe Field (Longshot mod, white-room stage 1)
- Longshot loads romfs replacement mods from <game>/mods at start (log: "[hos host] mods: <name>: N RomFS files";
  files logged as "mods: <path> <- <mod file>" when read). OptiScaler can also load .asi plugins into longshot.exe.
- The remake is on the TotK engine family: Banc scene placement (romfs/Banc/<Scene>/<Scene>_<Age>_<Static|Dynamic>
  .bcett.byml.zs), zstd with dictionaries from Pack/ZsDic.pack.zs, BYML v7. oead 1.3.0 (+ zstandard 0.25, pip wheels
  for 3.14) reads it as v4: no v5+ nodes in these files (round trip identical). tools/oot_banc.py.
- Exits = FieldAndDungeonEntranceEventRequestActor (Dynamic.NextBancParamNameAdult/Child, NextStartPosName), 9 in
  adult Hyrule Field; Area actors are plain trigger volumes linked from others; references to actors: Links Src/Dst,
  AiGroups.References[].Reference, SimultaneousGroups / FarDeleteGroups hash lists.
- tools/make_safe_field.py: removes enemies (103), exits (9), events (81 + Dm), animals (46), NPCs (17), enemy
  spawners (45 Guay + 40 Stalchild areas), grotto holes (8), gossip stones, signs, scarecrows, fishing, Navi hints,
  a chest; drops 150 AI groups referencing them and 2 links; 0 dangling references after reload. Static 2052 -> 1719
  actors, Dynamic 4184 -> 4125. Files shrink, so the resource size table needs no change. Installed as
  <game>/mods/OoTBridge Safe Field (remove the folder for normal OoT play: the field has no exits with it).
- User: the stripped field works, but Link can still get stuck on walls and at former exits; asked for a completely
  blank space. make_safe_field.py now defaults to "blank": keep only non-solid actors (StartPos, HrlField, BGM,
  lighting/weather/fog/sound, map icons/anchors, plain Area volumes, effects, ambient birds), remove every Land_ piece
  (4115: cliffs, rocks, ruins, trees), objects, fences, air walls, camera and horse zones. Static 2052 -> 561, Dynamic
  4184 -> 172, 183 AI groups dropped, 0 dangling references. Installed over the stripped build (`--stripped` rebuilds
  that one).
- Flat ground (true white room) needs the terrain: TerrainArc/HyruleField_02 = TSCB index v0x10d (world scale 500,
  max height 800; layout differs from BotW) + 216 .hght tiles, each "TARB" v1 header (u16 1, u16 data offset 20,
  u32 decompressed 688244, u32 compressed size) + one zstd frame; decompressed = 52-byte header, two 130x130 u16 grids
  (constant tiles: all 0x8888 / 0x7777), zeros after. 62 tiles are constant (154 bytes). Height codec and per-tile
  ranges in the TSCB not decoded yet.
- Terrain index decoded enough to flatten (tools/make_flat_terrain.py): each TSCB tile record has a self-relative
  pointer to its name string; name-ptr -0x60/-0x5C/-0x58 = centre x, z, edge (units of 500 m), +0x30/+0x34 = min/max
  height (fraction of 800 m; real Hyrule Field tiles 0..0.226). The 62 constant tiles (identical neutral data
  0x8888/0x7777) all have min = max = 0, which suggests tile data is relative to the tile's range. Flat field: all 216
  .hght = the constant tile, all 881 records min = max = 0.188 (150.4 m, Link's ground). Installed in the Safe Field
  mod (TerrainArc/HyruleField_02.tscb + 216 tiles). Expected flat; the height itself is the open question if the
  data turns out absolute.
- User: terrain still not flat; Link mantles invisible things. Cause: Hyrule Field's collision is baked into
  Phive/StaticCompoundBody/HyruleField/HyruleField_<Age>_X<i>_Z<j>.Nin_Ounce_NVN2.bphsc.zs (16x16 chunks of 250 m,
  -2000..+2000, per age; "Phive" header + Havok tagfile SDKV20250200; zstd with zs.zsdic), untouched by Banc/terrain
  edits. 208 of 256 adult chunks (outer ring) are one template (empty outer ground) differing only in the name and
  the chunk origin, stored twice as x,y,z floats at 0xd028 and 0xd054 (y = 0). Child chunks = adult except the name.
- tools/make_flat_collision.py: all 512 chunks rebuilt from templates (one per name length: X0_Z1, X0_Z10,
  X10_Z11) with their own name and origin, origin y = 150.4 m -> one flat floor, nothing on it. Verified: a generated
  chunk differs from its template only in name digits and the two origin triples. 27 StartPos moved to 150.9 m.
  Installed (21 MB of collision). User's idea of a custom flat worldspace = this, inside a scene the game already
  loads and teleports to.
- Treadmill (reader, class Treadmill, own control connection): Longshot's teleport (bin/longshot.exe strings) is
  {"cmd":"teleport","to":<destination index or map>} - an area load to a destination, listed when "to" is omitted,
  one every 8 s, waits for events/loads. When Link (map HyruleField*) is > 1500 m from the field's centre or below the
  floor - 8 m (falling off an edge), the reader teleports him into Hyrule Field (spawn points sit on the floor).
  Follow already ignores > 10 m single-frame jumps and holds while OoT has no position. Options --no-treadmill,
  --treadmill-radius, --floor. Not yet run against the game (OoT closed when written).

## 2026-11-23 - Safe field: Link falls at the map's edge
- The user reported Link still falls (and loses health) at the edge of the map. reader.log had one fall: walking from
  the landing spot (110.7, 90.6) at about 6 m/s, Link left the ground at about (142.8, 9.5) (event started at y 150.96,
  an auto-hop off a ledge; camera pitch -89.7), and 1 s later the game put him back at (127.8, 51.7), where he had
  been 7 s earlier (OoT-style void-out). That spot is on Hyrule Field's south boundary (original Middle_Cliff actors
  at z -13..2) beside the (163, 27) grotto pit (sunken, water at y 136). The old treadmill never fired: its circle was
  1500 m, and it skipped events.
- Conclusion: the walkable floor is the flattened TerrainArc terrain, and it ends where the field's boundary cliffs
  stood and still has the grotto holes cut into it. The flat Phive plane from make_flat_collision.py doesn't catch
  Link: its template's BVH shows a full 250x250 m plane at local y 0, so either the chunks don't load or the plane
  isn't placed at the stored origin. It still removed the old baked bumps. Original hole/pit features nearest the
  landing spot: grotto (163, 27) 82 m, grotto (40, 27) 95 m, (180, 190) 121 m, (-13, 170) 147 m. Terrain .mate /
  .custom.extm encode materials (not a plain grid; the hole encoding was not found).
- Treadmill rewritten (tools/ootbridge_reader.py): circle radius 50 m around the landing spot (110.7, 90.6). It looks
  ahead 0.5 s from Link's speed and polls at 10 Hz. Teleport = destination 1 (HyruleField_Adult, from Longshot's
  list). Every event start or position jump > 10 m is logged with Link's last 6 s of path ("treadmill: ... path").
  Options --treadmill-radius, --treadmill-centre X Z, --no-treadmill.
- Offline test against a fake game: Link running at 6 m/s toward the fall spot is teleported at 48 m, 35 m before
  the edge.
- Two readers were still running: the pre-mutex instance (pid 30080) and the new one. The mutex only stops readers
  started after it existed.

## 2026-11-23: failed guest reads no longer drop Link (Skyrim adapter)
- Found from the Dusklight adapter's log: "brain up/down" flapped ~10 times a second while the guest tick kept moving.
  The Python reader can be descheduled (GIL switch, ~5 ms) between its odd and even guestSeq stores, so a host's 8
  quick seqlock retries all see "writing".
- Skyrim had the same flaw quietly: on a failed read MainThreadTick handed FollowTick a zeroed GuestState, so
  linkOk was false and it set g_needAnchor, re-anchoring the follow mid-motion (small jumps).
- Fix: plugin.cpp keeps a last good copy `g_guest` (main thread only). MainThreadTick and FaceLikeLink use it.
  Liveness still comes only from the guest tick moving (stale > 30 host ticks). The 60-tick log line now ends with
  `readfails=N`. Built and copied to MO2 "OoT Bridge (test)"; not yet run in game.
- First in-game run of the new treadmill (15:35): it fired at 47 m (Longshot: accepted). Link played the scene
  change, then arrived at (198.2, 163.4, 309.6) facing -70 deg, fell 13 m to the floor, and the game stayed on a
  black screen (no event, no loading flag); the user had to restart. The treadmill then retried every 9 s (refused).
- Cause: Longshot's teleport is the game's own scene change (HOS_OOT_TELEPORT_EVENT, Dm_SY_BancChangeGo,
  NextStartPos "HyruleField_FrontOfLostWoodBridge", arrival Dm_SY_BancChangeArrive). Start positions come from the
  precompiled table romfs/Banc/BancBasedResource/StartPos.byml.zs (and AoC1/...), not from the scene's StartPos
  actors (those were at 150.9 already). The table still had the Kokiri-bridge arrival 13 m above the floor, at the
  field's edge. The removed entrance actor (FieldAndDungeonEntranceEventRequestActor) is the exit trigger, 12 m above
  the start point, and its walk anchor points into the exit, so the arrival shouldn't need it. Not certain: if the
  black screen comes back with Link arriving on the floor, the entrance actor is the next suspect.
- tools/make_safe_startpos.py: every HyruleField_Adult/_Child entry in both StartPos tables (45 each) and the scene's
  27 StartPos actors are moved to (110.7, 150.9, 90.6), with rotations kept. Other scenes are unchanged (checked), and
  every rebuilt file is smaller than the original (resource size table). Installed. Takes effect after a game restart.
- Treadmill: after a teleport it waits for the landing and for Link to walk 3 m on his own before it may teleport
  again. If he lands more than half the radius from the circle's centre, the circle moves to the landing spot. A stuck
  arrival (no movement 30 s after landing) is logged once, and nothing is retried. Offline tests: normal arrival and
  a frozen wrong-spot arrival (one teleport, circle moved, warning, no loop).
- Second in-game run (15:52) with the moved start points: the treadmill fired at 50 m, and Link arrived on the floor at
  the safe spot (110.7, 150.4, 90.6), facing -70 deg (the start point's rotation). The black screen stayed and Link
  stayed frozen. The new treadmill logged "hasn't moved for 30 s" once and didn't retry. So the height wasn't the
  cause; the arrival itself never finishes.
- tools/restore_field_entrance.py: puts back the FieldAndDungeonEntranceEventRequestActor
  "HyruleField_FrontOfLostWoodBridge" (Dm_SY_BancChangeArrive looks for the entrance named after its start point).
  It moves with the start point, so it sits at (112.6, 163.2, 90.0) with its anchors FieldDungeonEntranceGo and
  HorsePos beside the spawn. Left out: its AI group Common_FieldDungeonEntranceSet (which links the trigger Area to
  the actor, i.e. the exit), its preload anchor (ChangeBancBeforehandAnchor), and SimultaneousGroups/FarDeleteGroups.
  The trigger Area stays at the old bridge (203, 163, 307), unwired. Installed (Static banc 144 KB decompressed;
  original 457 KB).
- Restoring the entrance actor fixed the black screens (user, 2026-11-23). But the user wants a real teleport, not a
  scene-change walk-in: "when i said teleport i meant actually teleport, not use a transition".
- Instant teleport route: Longshot's control bridge has mem_write (addr + hex/base64), off unless
  HOS_CONTROL_MEM=rw in longshot_env.txt ("writes are off (HOS_CONTROL_MEM=ro)"). Read-only scans of Link's position
  (tools/find_link_pos_copies.py, work/bridge/link_pos_copies.json):
  - 435 contiguous xyz copies, nearly all particle/grass buffers;
  - 3 guest 3x4 matrices with Link's live translation (x, y, z 16 bytes apart): host 0x10106e2d35f4 and 0x10106e2d52d4
    (rotation = his yaw; probably current and previous transform) and 0x101034c4e4c4 (small yaw).
  Next, waiting on the user's OK for rw: test-write each while Link stands still, then find the physics body if the
  matrix alone gets overwritten.
- rw switched on (user agreed; backup longshot_env.txt.ro-backup). tools/link_teleport.py: Link's physics bodies
  (guest 0x106847e840 / +0x180 this session; a 3x4 rotation, then x y z with w = 0.1, then a float AABB; find_bodies()
  locates them in ~1-4 s). Writing them moves Link for ONE frame, then he snaps back to his real position. An early
  "success" (x +3 m stuck) was a sleeping body that status read; it resynced later. Writing all 446 feet-height copies
  at once didn't stick. Centre-of-mass copies exist at +0.84 m (151.24; capsule centre), plus points at +0.63/0.8/0.95/
  1.2/1.43 and camera targets at +1.75.
- tools/link_warp_probe.py wrote thousands of copies (feet to +2.5 m, vec and matrix layouts) in one burst. Longshot's
  control bridge died and then the game crashed. Never do blanket writes. Next: one candidate at a time (the +0.84 m
  copies), a few writes each, verified with Longshot's "shot" screenshots. The reader keeps the scene-change teleport
  (works since restore_field_entrance.py) until then.

## 2026-11-23 16:15–16:35 — Controller follows follow mode, not focus (host game can run fullscreen)
- Problem: follow mode needed Longshot focused (it ignores the pad unfocused), so Skyrim/TP couldn't be fullscreen.
- OoT side: Longshot launcher option "Controller in background" (`controller_in_background`, default 0) keeps the pad
  working while another window is focused. Must be set to On (not set in `LongshotLauncher-data/settings.json`).
- Skyrim plugin: new pad-ownership rule in UpdateBackgroundBlock. Focused + following (INI `PadToOoTWhenFocused=1`,
  default on) -> Skyrim refuses **gamepad events only** at its handlers (keyboard/mouse stay Skyrim's, so Esc works),
  A-activation and the follow prompt run as they did in the background. Focused + not following, or any pad-needing
  Skyrim menu while following -> Skyrim has the pad and sets kWantsPad, so the reader holds OoT's input (no bleed
  into a background Longshot). Background behaviour unchanged (all handlers refused unless a menu needs the pad).
  Menu lending now keys off follow wanted instead of engaged. Built; deployed to MO2 "OoT Bridge (test)"
  (backup `OoTBridgeSkyrim.dll.before-padowner`), INI key added. **Not yet run in game.**
- Dusklight adapter: post-hook on `mDoCPd_c::read` blanks TP's pad table while follow drives (wanted, engaged, no
  hold); kWantsPad while TP is focused and not driven by follow (follow off, TP event/ride). Built and deployed to
  `%APPDATA%\TwilitRealm\Dusklight\mods`. **Not yet run in game** (watch for the "could not hook mDoCPd_c::read" warn).
- Reader: kWantsPad log lines now say "host game" (logic unchanged; it was already generic).
- User: the teleport should only happen when Link walks off the map, and the scene-change teleport "will simply
  never work in a passthrough" (its load screen and walk-in make Link play animations). The reader's treadmill no
  longer calls Longshot's teleport at all, and the 50 m circle is gone. It fires only when Link drops 0.3 m below the
  floor (fake test: 0.1 s after the drop starts). It calls self.snapper (an instant position write) once one is
  found; until then it only logs where he walked off. Longshot's crash record for the blanket write: access violation,
  guest x0 = 0x1066e1a958, inside the overwritten copies.
- tools/link_teleport.py comtest: careful next step. It tests the +0.84 m centre-of-mass copies one at a time; each try
  is 3 writes (that copy's x and both bodies' x), with a screenshot when Link stays moved.
- The careful centre-of-mass test (comtest) "worked" for 2 m, but that was a sleeping body again: a 10 m write woke
  it and Link snapped back. Double-precision copies of his position are per-frame scratch memory. The instant
  teleport is still unsolved.
- Root cause of the edge falls: baked collision belongs to placed actors. The real chunk under the spawn (X8_Z8)
  references 1052 actor placement IDs. The outer-ring template used by make_flat_collision.py references none, so it
  never collided, and Link has been walking on the flattened terrain all along. The chunk names exist only in
  Longshot's file index, not in game memory.
- tools/make_safe_floor.py: 256 FldObj_AirWall_Player plates (box 4x4x4 standing on its base point, layer
  GroundHighRes, hits only the player), each 125 m square and 1 m thick (scale 31.25/0.25), tops at 150.35 (5 cm
  under the terrain). They cover +-1 km around the spawn and are in the Dynamic banc WITHOUT Phive.Placement, so the
  actor should make its own body at runtime. Every AirWall in the original field is baked, so it's untested whether
  runtime bodies work. Installed.
- Floor-plate test: Link "still falls". But the log shows these void-outs start at floor height (y 150.4, no drop,
  so the reader's off-map check never fired), then a heart of damage and back to ~1.5 s earlier. Spots: (133, 6.5),
  (72, 155) twice, (155, 182), all beside old pits/ravines (water at y 136-138; a ravine at y 124).
- Cause: 85 AI groups survived make_safe_field.py (they reference only kept Area volumes): 9 + 7
  Gimmick_AreaContact_FallDown(_Item), 11 SwapRestartPos, 7 HidingHole_Level_Hole, autosave zones, Navi chat,
  weather/env and fishing prefabs. tools/strip_field_logic.py removes all of them (Static banc now 131 KB). Installed.
  Whether the runtime floor plates collide is still unknown; a real drop at the terrain's edge will show as
  "walked off the map" in the reader log.
- After strip_field_logic: still put back (at (66, 151)), but with no damage (life stayed 39). The trace shows a hop
  at a hole edge (y 151.0), then 0.5 s standing at 150.4 (the runtime floor plates DO catch him), then the respawn.
  The game starts its pit sequence as Link leaves the ground over a terrain hole. Plates raised to 5 cm ABOVE the
  terrain (top 150.45), so there's no step down anywhere and Link always walks on the plates. Installed.
- Raised plates: Link still voided out with damage (at (51.3, 171.2)). He stood at exactly 150.40 (terrain), never
  150.45: the plates have no physics body. Game memory has only the placement record (pos, quat, scale 31.25/0.25),
  so loose FldObj_AirWall actors don't spawn collision here (every original one is baked). The plates are harmless
  but useless; left in for now.
- Not the cause: kept Area volumes (no void spot lies inside one). Terrain .mate is two 260x260 RGBA8 GPU textures
  (Tegra block-linear swizzle, 17 GOBs x 3 x 16): layer A = 4 material ids (127 = unused), layer B = blend weights.
  Material 0 is everywhere, so it isn't a hole marker.
- Likely cause: romfs/Phive/VolumeStats/HyruleField is a 9x9 grid of 500 m chunks (origin ints at 0x14). Only 5 have
  data: Lake Hylia (X3_Z4, X3_Z5) and the pits/river around the spawn (X4_Z4), with water-state variants
  (Dm_Awake_Water, LakeHrl ice). That's the baked water map. All void spots are in X4_Z4 beside old water, and each
  starts with a hop (dropping into a swim). tools/make_safe_volumes.py writes all 186 chunks (adult, child, variants)
  as the empty 1158-byte chunk with each chunk's own origin. Installed. Untested.
- Emptied water map: no more random falls (user). The map edge still voids Link out: (-299.2, 129.9) on the west
  edge (near the old Gerudo Valley exit), sent back to (-126.3, 165.6); earlier (133-143, 6-10) on the south edge.
  Same signature (hop at floor height). What makes the edge isn't found yet: terrain tiles exist far beyond it (all
  hght replaced by the flat tile), custom.extm is BC-compressed (no readable boundary), loose AirWalls don't collide,
  and the empty collision template never collided. Options: find the edge mechanism (streaming bounds / terrain
  collision), or the instant teleport via a hardware write-watchpoint on Link's physics body (catches the game code
  that writes his position, which points at the copy to write).

## 2026-11-23 (evening) - instant teleport hunt (write watchpoints)
- tools/watch_writes.py: a Python debugger (Windows debug API) puts hardware write watchpoints (DR0-3) on guest
  addresses in every Longshot thread, records the writing host instruction, registers and the guest register file
  (Longshot keeps it in a host register: rsi or rcx, found as the register r with [r+0x130] == the value written), and
  follows guest pointers in it. It attaches to all 133 threads and detaches cleanly; the game keeps running.
- Chain found so far, with Link RUNNING (a resting body sleeps and isn't written; every earlier "it moved" test was
  that sleeping body):
  1. both physics bodies (feet pos, w = 0.1) <- one store per frame from a guest vector register;
  2. <- a centre-of-mass point (+0.84) on the physics thread's stack (0x1189ef7dc0). The same function builds many
     points (colliders/limbs), each from its own collider struct;
  3. character-controller-like block at 0x1051518900 (size 1.43, head +1.43, COM, velocity 0, COM, identity
     rotation) <- its writer's registers point at 0x105093b860 (feet pos at +0x31c and +0x600) and controller
     feet copies (0x10515188d8/e4, 0x1051518480).
  Every copy tested (about 100 live, plus these) is rewritten from upstream every frame, even when standing. No
  scaled-unit copies (x10, x100, inches, ...). Longshot HLEs only SDK services; physics is guest code.
- tools/link_teleport_live.py (live nudge tester; it waits for Link to run) and tools/link_try_addrs.py (nudge
  given addresses). Instant teleport still unsolved. Next level of the chain: watch writes to 0x105093bb7c /
  0x10515188d8.
- TSCB records carry no per-tile collision flag that differs inside/outside the map edge.
- Next level traced (Link running): 0x105093b860 holds current (+0x31c) and previous-frame (+0x600) feet position;
  the controller block holds the same pair (0x10515188d8 / e4). Their writers (host rip ...47ab: lea rcx,[r14+0x31c];
  vextractps [r11+rcx],xmm0,0 and rip ...78e6: vextractps [r12+r15+0xb0],xmm0,0) compute the value in xmm0;
  struct 0x105151c930 holds last frame's centre of mass. Writing current+previous pairs together (and with the
  controller COMs) while running: no effect. Next: disassemble the host code before those stores (needs a
  disassembler; capstone not installed) to see where xmm0 is loaded from.
- capstone 5.0.7 installed (user OK); tools/disasm_at.py disassembles Longshot's host code before an address.
  The struct store (rip ...47ab) is the end of a guest function that loads a 3x4 row-major matrix (rows at
  [rbx], [rbx+0x10], [rbx+0x20]; translation = lane 3 of each row), checks it for NaN/inf, and copies the
  translation into 0x105093b860+0x31c. rbx was a stack temporary (0x1189e77a00), so the matrix comes from the
  caller: Link's actor world transform. Untested so far: foot-height MATRIX copies (the live tester never reached
  them). link_teleport_live.py now tries matrices first and drops evenly spaced runs (trail buffers).
- User idea (agreed plan): hold Link in place in OoT instead of teleporting him. Pin him at the spawn every frame
  and drive Skyrim's follow from his intended movement. Needs the same position control.
- Live tester, matrices first (Link running): all ~45 foot-height matrix copies (actor/controller transforms,
  0x10513cc3a0 ... 0x118a07b3a8) and the remaining live centre-of-mass copies: no effect from a 10 m nudge. Every
  copy is corrected within a frame. New hypothesis: the game rejects large single-frame jumps (anti-glitch) and
  restores the last valid position. Small per-frame corrections (what the hold-in-place idea needs) are untested.
- tools/link_pin_test.py (hold-in-place test: keep writing x := X0 while Link runs): no group pinned him, but the
  bridge did only ~135-176 mem_write calls/s in total (one ~6 ms round trip each). So 2 bodies got ~88 writes/s each,
  8 traced copies ~22/s each, 77 matrices ~2/s each: far below the game's ~90 fps, so the test is inconclusive for
  everything except the bodies (which are rebuilt every frame anyway). Next: pipeline requests (send many, then read
  the replies) to raise the write rate, then repeat.
- Batched (pipelined) control requests: ~100,000 requests/s (vs ~176 one at a time). Pin test with batches
  (Link running): even ~126 corrections per copy per second (faster than the game's frame rate) on all 118 metre
  copies didn't hold his x. So every plain-metre copy is derived. tools/link_change_scan.py: a Cheat-Engine-style
  "changed with Link's x" scan (chunk read / 60 ms / re-read, any ratio, then tracking) to find a differently
  encoded source (local/offset/scaled). Guest writable memory is 7.7 GiB, so the scan streams chunks.
- Change scan narrowed to same-unit offset copies (ratio +-1, metre copies excluded): 5149 candidates, 0 kept tracking
  Link's x (about half the chunks skipped while his x didn't change). No local/offset-coordinate source found.
- New route: the game's own edge handling is the event DmF_SY_FallDown (romfs/Event/EventFlow): EventPlayerAbyss ->
  fades (FallDownFade, FadeFrame) -> EventPlayerPostAbyss / ReturnFromAbyss (puts Link back; that move sticks), with
  parameters InvalidDamage, IsImmediately, IsFastLoad, EventTriggerPlayerSetInvincibleAfterReturnAbyss. Editing it
  (no fade, no damage, minimal fall) would turn it into a game-native instant return. Needs a BFEVFL editor (the
  'evfl' Python library is not installed).
- Copying TwilightBridge (read its terrain.cpp, part of mod.cpp): TP Link isn't held in place. Skyrim terrain near
  the player is fed into the TP white room's DZB collision (fixed origin, host sends nearest first), and the mod
  calls the game's own functions (FallSnap writes current.pos.y; a below-world recovery reportedly uses
  setPlayerPosAndAngle). User chose option 2: find OoT's warp function and call it from a DLL inside Longshot.
- Facts for that: bin\winmm.dll is OptiScaler (proxy DLL Longshot loads); OptiScaler.ini [Plugins]
  LoadAsiPlugins (default off) loads *.asi from bin\OptiScaler\plugins\. Recompiled functions take the guest
  context in rcx ([ctx+8n] = x<n>); guest memory base 0x100000000000. longshot.exe image 0x7ff6c5d40000..0x7ff6efeb5000.
- tools/watch_warp.py: watches the body's x and records the host call stack (return addresses into longshot.exe)
  and guest register files on a >5 m jump. Run it while Link walks off the edge (the game's fall-off event puts him
  back with its own code).
- Warp catch (3 edge void-outs): every jump of Link's body came from rva 0x18dd886b (host 0x7ff6deb1886b), a
  physics-level set-body-transform: it loads the new position from a stack slot, zeroes the body's velocity (+0x40,
  +0x48) and stores the position at body+0x30. Guest regs at the store: x1 = body base (0x10686bfad0), guest return
  address x30 = 0x804f8798 (the game function one level up). The host call-stack read failed (one 24 KB read crossing
  an unreadable page); fixed to read page by page, plus a walk of the guest frame-pointer chain (x29 -> [fp], [fp+8]).
- Full warp chain caught (1 void-out). Guest return addresses: 0x804f8798 <- 0x804f5d2c <- 0x8037b34c <- 0x80374bec
  <- 0x8004b564 <- 0x8004ab10 <- 0x80df26c0 <- 0x80df2608 <- 0x834a2ec8 (tools/guest_funcs.py maps them with
  Longshot's own analysis, X:/Longshot/LongshotLauncher-data/work/sa/image/functions.json + image.bin, ARM64 via
  capstone). Functions: 0x804f8990 (set body transform, zeroes velocity) <- 0x804f8660 (204 insns: reads a 3x4
  matrix from x1, transposes it, applies it) <- 0x804f5030 (3467 insns, the physics per-frame update: at
  0x804f5d1c it calls 0x804f8660(x0=[x19+0x78], x1=x20, x2=x19) after checking flags at [x20+0x100] and
  [x19+0x70]) <- 0x8037adc0 <- ... 0x8004ab40 (5032-insn dispatcher, blr) = framework.
  So the warp looks like a pending-transform REQUEST (x20: matrix + flags) applied in the physics update. If so,
  writing that request through mem_write could warp Link with the game's own code, no DLL. watch_warp.py now
  dumps x20/x19 (saved by 0x804f8660 at fp+0x40/0x48) at the jump.
- Warp request found (1 more void-out): 0x804f8660's frame (fp = first frame-chain entry, since 0x804f8990 is a
  leaf) held x20 = 0x106e2ce680 (target 3x4 matrix with the respawn spot, flags qword at +0x100) and x19 =
  0x1051831348 (Link's physics controller: transform at +0x80 and +0xb0, flags at +0x70). The physics update
  0x804f5030(x0 = request, x1 = controller, x2 = &new_flags, w3) tests [req+0x100] bit by bit; bit 6 (0x40) ->
  apply the request matrix (0x804f5d1c -> 0x804f8660). Its caller 0x8037adc0 walks a queue at manager+0x330
  (list iterate 0x838d8b30), x25 = [req+0xf0] = controller, and stores the returned flags to [req+0x100].
- Writing a target + bit 6 into 0x106e2ce680: the flag was taken but no warp; afterwards the slot held an identity
  matrix and other flags (0x200, then 0x02000000). Repeating the write (full matrix + OR 0x40) crashed OoT at once
  (access violation, guest window, BaseProcExecutor2, longshot.exe+0x13cfc4f). Conclusion: the request is a
  temporary object the fall-off event creates and frees; the memory had been reused. Next: find the game function
  that creates and queues a transform request (static ARM64 search for code setting bit 6 at +0x100 and adding to
  the +0x330 queue), then call it from a DLL loaded by OptiScaler's ASI loader.
- Static search for the request creator (tools/find_request_setters.py and a broader pass): only false positives
  (a pool constructor). Dynamic instead (no falls): tools/find_link_requests.py finds Link's physics controllers
  (transform at +0x80 and +0xb0) and requests pointing at them (+0xf0). Requests live in a pool around 0x106e2c....
  watch_warp.py --all on a request's flags: each frame the player code writes 0x200 -> 0x280 -> 0x380 (host rva
  0x12413d6/0x1242362, 0x1d2fbd8, 0x1d2fdf1), the queue processor 0x8037adc0 clears to 0 (rva 0x1c825dbb). Requests
  are persistent pool slots, reassigned between controllers frame to frame.
- tools/inject_warp.py: debugger catches the player's 0x380 write on a pool slot and, while frozen, writes target
  matrix (the request's own controller's rotation, new translation) + bit 6 with WriteProcessMemory. Injected into 7
  Link-attached controllers (0x1051869f38, 0x105186a1e0, 0x1051f1cf28, 0x1051f21128, 0x1051910fb8, 0x1051f4b3b8,
  0x1052ac1fc0): no crash, no movement. The earlier caught warp request also had bit 18 (0x40000) and extra fields
  (+0x58 0.671, +0x60 1,1,1,10, +0x70 1,1,1,1, +0x80 1,0,0,0). tools/record_warp_request.py records the exact
  request (all fields, controller) the fall-off event writes, on up to 4 pool slots.
- Correction (user: "the field has random falls and autosaves still"): the reader log has ~20 void-outs since 19:19,
  mostly INSIDE the field: around (121, 133) x3, (144, 193), (40, 205), (150-155, 182-183) x2, (231, 176),
  (169, 148), (187-197, 65-78) x6, plus the edge ones (-299, 130), (-340, 48). The water-map fix did not fix
  random falls; I wrongly took one report for it.
- Autosaves: 6 kept Area actors carry Dynamic IsNeedAutoSave / IsAlwaysAutoSaveWhenEnter (one at (70, 136, 84)
  beside the spawn). tools/strip_field_areas.py removes all 240 plain Area actors (no logic left after
  strip_field_logic.py); Static banc 562 -> 322 actors. Installed; needs an OoT restart.
- tools/autopilot.py (user: "drive him yourself"): steers Link through the bridge's stick input (calibrated: stick
  forward = world angle camera, right = camera - 90; angles atan2(dx, dz)), plus life find/refill (life is a plain
  u32; 260k places held 33 before narrowing).
- In the fresh session (OoT restarted ~20:07) the autopilot walked through every earlier interior fall spot
  ((121, 133), (144, 193), (152, 183), (169, 148), (231, 176), (190, 70), (195, 75), (40, 205)) and to (145.8, -9.5)
  south: no void-outs. The interior falls of 19:19-20:01 happened only in the session hammered by my memory writes
  (pin and change tests), so they were damage from those experiments. The south "edge" was the old water pit.
- record_warp_exec.py (execute breakpoint on host 0x7ff6deb17f60 = guest 0x804f8660) during that drive: 3 applies.
  Request 0x106e2ca168 flags 0x42 -> controller 0x1053c3fd78, target (163.27, 136.07, 27.38) (object at the old
  grotto). Requests 0x106e2cd810 / 0x106e2cadc8 flags 0x140 -> controller 0x1051f1b798 (a Link controller), target
  (110.87, 152.07, 91.08) beside Link. So normal bit-6 warps carry 0x140 (bit 6 + bit 8); my injections gave 0x3c0.
- tools/map_edges.py: drives Link 600 m out in 8 directions from the spawn and logs where void-outs start.
- tools/map_edges.py (autopilot, 600 m in 8 directions from the spawn): void-outs at N (109.7, 606.6), NE (247.1,
  226.7), E (247.4, 90.5), SE (212.4, -11.3), S (110.0, -11.2), SW (7.4, -11.7), W (-340.8, 90.5); NW reached 600 m.
  The edge is an axis-aligned box. Life refill works (life_addr.txt, 7 candidates written together; 50 -> 52).
- The box = romfs/Game/VolumeStatsAABB/HyruleField_<Age>.game__VolumeStatsAABB.bgyml: Min (-335, 98, -6),
  Max (242, 176, 601). Every void line is ~5 m outside a face, so leaving the volume-stats box counts as leaving the
  world. tools/make_safe_bounds.py widens it to Min (-1990, 0, -1990), Max (2490, 400, 2490) (the whole volume
  grid; its chunks are already empty). Installed; needs an OoT restart (also loads the Area removal).
- Other scene files checked: GameBancParam (HeightMapParam FtxbName, OptimizeChangeBancUnits = neighbour-scene
  preloads, WorldMgrName), WorldParam (env only).
- Verified after an OoT restart (autopilot): south to (110.0, -68.8), east to (319.1, 90.6), west to (-418.6, 90.6),
  north to (-420.0, 678.9): no void-outs, life unchanged (35). The widened VolumeStatsAABB removed the map edge;
  safe ground now ~2 km around the spawn. The interior falls of 19:19-20:01 were caused by my memory experiments.
  Open: the instant teleport / hold-in-place (warp request recipe still unknown), only needed for very long walks.
- Cleanups (user OK): longshot_env.txt restored from longshot_env.txt.ro-backup (HOS_CONTROL_MEM=ro; takes effect at
  the next OoT start; heart refill via mem_write needs rw). make_safe_floor.py --remove took the 256 non-colliding
  floor plates out of the field (installed Dynamic banc: 172 actors, 0 AirWall_Player, 24 StartPos).

## 2026-11-23 22:30 - Weapons phase 1 in game
- Plugin log: the gear switching works (Wooden Sword: drawn -> Weapon_R with the scabbard on Spine_2; sheathed ->
  Spine_2; Blades Steel Shield on Spine_2). User screenshots: the shield on the back shows its inside and is a bit big.
- Plugin: kShieldBackMount turned 180 degrees about the shield's own up axis (rows (0,1,0) (0,0,1) (1,0,0)); new
  setting ShieldScale (default 0.8, shields only, applied in PlaceGear). INI [Gear] ShieldScale=0.8 added. Built
  (22:33); deploying needs Skyrim closed. Drawn-shield-on-arm and the sword positions are not checked yet.
- Swing attacks (user: "make Link's swings with follow on actually equip the sword and do damage"): the plugin counts
  presses of OoT's sword button on the pad (InputSink; INI [Combat] AttackButton, default 0x2000 = Xbox B, Y =
  0x8000) and, in follow mode with OoT holding the pad and not in an event, draws the Skyrim weapon if sheathed, then
  runs ActionRightAttack (0x13005) through TESActionData::Process (one reused action object) - Skyrim's own attack,
  hit and damage (Precision when installed). Auto-sheathe after AutoSheatheSeconds (10) without a swing, never in
  combat. Pad presses log "-> attack" (first 40). Built 22:43 and installed together with the shield fix. Not tested.
- First swing test (user video 22:50): B (0x2000) is OoT's sprint/dodge in this remake, so sprints fired Skyrim
  attacks (hit Ingrid: "40 bounty added to Falkreath", villagers fought back, health low); real swings did nothing.
  The log shows the sword button is Xbox X (0x4000, bursts of presses; "Ready Weapon" in Skyrim's map); LB (0x9) is
  likely target/shield. AttackButton default and INI set to 0x4000.
- "Stuck on the terrain": follow mode refuses steps whose ground rises > MaxStepUp (45 units) or that hit a wall
  ("refused ... climb" kept rising). Now on a wall/climb refusal it tries the step turned +-30/60/85 degrees, shortened
  by cos (sliding along the obstacle); the follow log shows "moves N (slid M)". Built and installed 22:5x.
- Same clip: Link lay on the ground legs-up while villagers hit him (Skyrim knockdown, posed by Skyrim's skeleton) -
  the user calls the physics "messed up"; details asked.

## 2026-11-23 22:58 - Follow mode smoothing
- User: "when follow mode is enabled, its too shaky and frequent". Causes: the Skyrim character was moved one raw step
  per OoT tick (OoT ~90 fps vs Skyrim 60, so uneven step sizes per frame), each step snapped to the raycast ground
  height, and heading plus camera yaw/tilt were copied raw every frame.
- Plugin: the follow logic still steps exactly (g_followPos, CheckStep, sliding), but what's shown is eased:
  g_shownPos moves toward g_followPos with 1 - exp(-dt/FollowSmoothing), the heading toward OoT's facing with
  HeadingSmoothing (shortest way round), and FollowCamera eases its world yaw and tilt with CameraSmoothing. Snaps
  instead of easing on engage, jumps > 150 units, the > 400 units "moved" branch and camera gaps > 0.5 s.
- INI [Follow] FollowSmoothing=0.06, HeadingSmoothing=0.05, CameraSmoothing=0.08 (seconds; 0 = raw like before).
  Built and installed 22:58 (backup OoTBridgeSkyrim.dll.before-smoothing). Not tested in game yet.

## 2026-11-23 23:20 - Follow every frame, hands swapped, sheathe follows OoT
- Smoothing test (user): "still shaky"; sword and shield in the wrong hands; sheathed weapons "stay floating in his
  hands". Plugin log: Skyrim's heading sat at 5.139 for 3 s while the follow target moved 4.84 -> 5.77.
- Cause of the shaking: the host tick (follow included) ran from a timer thread (sleep 16 ms + SKSE task), not per
  frame. Frames it missed showed Skyrim's own locomotion (movement input) turning and moving the character, and the
  next tick snapped it back. Now PlayerCharacter::Update (vfunc 0xAD, already hooked for the model) runs the host tick
  every frame right after Skyrim moves the player, before Link is posed; the timer only runs it while that hook is
  quiet > 100 ms (menus, loading). Once-a-second / 4-a-second logging, the HUD prompt and the brain-stale check are
  now time based (g_secondTick, g_quarterTick, 500 ms) instead of counting ticks.
- Hands: OoT Link is left-handed. Sword now on Weapon_L, shield on Weapon_R, mounts mirrored from the bind pose (same
  derivation as dusklight-adapter link_model.cpp); a Skyrim left-hand weapon goes on Weapon_R (old sword-right mount).
- OoT's sword state, measured by driving Link through the bridge (press Y = draw/slash, press B = put away; Longshot
  uses Switch button names, so Y = Xbox X): OoT never sheathes on its own (20 s idle), the A prompt stays "Empty" with
  the sword out, and no byte within +-32 KiB of the player block follows it. The pose does: with the sword out the
  shield hand's 15 Finger_*_R joints sit in one fixed grip (max deviation 0.0-0.1 deg idle and running), sheathed
  >= 27 deg (running fists 27-34, idle 52-58). Reference saved in work/bridge/shield_grip_R.json.
- Reader: PoseStream._sword_check compares each pose with it (in < 5 deg, out > 12 deg, 3/6 poses to switch), logs
  "sword: out/away", publishes guest_action_flags kSwordOut + new kSwordKnown (1 << 2, protocol.h) with kAction.
  Live check against the running game: away -> out on draw, out -> away on put-away, stable while running.
- Plugin: with kSwordKnown, Skyrim's weapon is drawn/sheathed to match OoT (after 0.3 s of mismatch, at most every
  1.5 s, not mid-attack/event/seated); the 10 s auto-sheathe timer is only the fallback when unknown.
- Built and installed 23:21 (backup .before-perframe = the smoothing build). The reader must be restarted for the
  sword check (stopping the user's running reader was refused). Not tested in game yet.

## 2026-11-24 02:10 — Shield faces out, calmer cloth, follow blocked by NPCs, hits timed to OoT's hitbox
- User test (screenshot, Helgen): shield on the arm shows its inside; hair/cap/tunic physics "still too high"; Link
  walks through NPCs and gets stuck on the ground; hits register before the swing starts; spin attack only hits in
  front. Logs: sword sync worked ("OoT Link has out his sword -> Skyrim weapon drawn"); one stuck spot with ~100
  "no ground" refusals in 5 s and no slides (slides were only tried for walls/climbs).
- Shield: Skyrim shields face +Z (iron: domed front; Blades shield's deep handle pulls its bound centre to -Z, but the
  user saw its inside every time its +Z pointed at Link). Live pose with the sword out: Weapon_R +X runs up the
  forearm, +Y away from Link's body, +Z inward-up. kShieldMount now rows (-1,0,0) (0,0,1) (0,1,0), pos (10, 3, 0)
  (front out, arm behind it at the handle). The 23:xx back-mount "fix" had only rolled the shield in its own plane;
  kShieldBackMount now rows (0,1,0) (0,0,-1) (-1,0,0) (front out of his back, up along the spine).
- Cloth defaults and INI: stiffness 45, damping 18, gravity 0.1, max 10 degrees a bone (was 20/10/0.25/40; the cap's
  7-bone chain could bend 280 degrees).
- Follow: a step that brings the player closer to a living high-process actor than 0.8 x its bound radius + 20 is
  refused (kActor, logged "actor N"); slides (30/60/85 degrees) now follow every refusal, drops included; a ground ray
  that finds nothing is retried from 250 units higher before it counts as a drop (a ray that starts inside steep
  ground or a rock never hits it).
- Attacks, measured by driving Link: press Y -> slash animation (+0x5D) ~150 ms later, hitbox (+0x3190) live from
  ~165 ms for ~90 ms; a charged spin keeps the hitbox live ~1 s with +0x5D = 0. The old path fired Skyrim's attack on
  the button press. Reader: AttackWatch counts hitbox rising edges -> GuestState.hitSeq (was pad2), status
  kSwordHits (1 << 9). Plugin: on each new hitSeq, OoTSwordHit damages hostile, non-teammate actors within
  SwordReach 130 (arc SwordArc 150 degrees in front) or SpinReach 170 all around, weapon damage x (1 + skill/200),
  spin x1.5, jump x2, via Actor::DoDamage, plus a stagger; logs "swing: OoT <kind> hitbox live -> N hit". The sword
  button only makes Skyrim attacks when the reader can't see OoT's hitbox. INI [Combat] SwordReach/SpinReach/SwordArc.
- Built and installed 02:10 (backup .before-shieldface). Reader changed: must be restarted. Not tested in game.

## 2026-11-24 02:22 — Test of the 02:10 build (logs)
- Works per log: sword sync both ways (drawn/sheathed with OoT, gear moved hand <-> back), hitSeq arrives ("OoT
  slash/jump attack/spin attack hitbox live" for every swing, kinds right), NPC blocking (30 "actor" refusals, 853
  slides), no "no ground" refusals at all this run.
- Every swing hit 0 actors (damage 2.2 wooden sword). The log can't say whether anything hostile was in reach. Swing
  log now also lists actors in reach that were left alone (teammate / not hostile) and the nearest actor. Built and
  installed 02:22. Shield facing and cloth need the user's eyes.

## 2026-11-24 02:24 — Attacks back to Skyrim's own, hat rigid, wall check follows stairs/slopes
- User after the 02:10 test: "the attacks dont work at all, the phyiscs on the hat are still to high its jerking up
  and down, link still gets stuck when trying to walk up stairs or up/down sloped ground".
- Attacks: with OoT's attacks known, each new actionSeq (OoT's swing starting, ~150 ms after the button) starts
  Skyrim's own right attack (drawn first if needed): hits anyone the way Skyrim does, at OoT's swing instead of at the
  press. A spin attack's hitbox also runs OoTSwordHit for hostile actors beside/behind Link (outside the front
  SwordArc, which Skyrim's attack covers). Log "swing: OoT <kind> starts -> Skyrim attack" then "swing: Skyrim right
  attack: done/refused".
- Hat: Cap, HatFringe, HatString, Feather removed from ClothBones (code default and INI); they keep OoT's pose.
- Stairs/slopes: log showed whole seconds of slid == moves with the player moving 2-40 units while Link ran 300+,
  with no refusals - the wall rays (knee 40, chest 90, ending at the step's own ground height 30 units ahead) hit
  rising ground / the next riser, so every step slid sideways at up to 85 degrees. The rays now end at the ground
  found 30 units ahead (cast from step height + MaxStepUp + 20, so a real wall leaves the ray inside it and it finds
  the floor), heights 55 and 100. Built and installed 02:24. Not tested.

## 2026-11-24 02:36 — Reader watchers survive an OoT restart; gear follows OoT at once; shield front per model
- User after the 02:24 test: attacks not working, camera stopped working, draw/sheathe shows late on Link, shields face
  the wrong direction, still stuck on collision. Skyrim's log ends 02:32:04 with no Papyrus "log closed" and no
  crash log (crashed or killed - ask).
- Cause of attacks + camera: OoT was restarted ~02:27 (guest frame 2072112 -> 27557). longshot_control raises
  EOFError on a closed pipe; AttackWatch and CameraWatch only caught OSError/ValueError/KeyError, so both threads died
  silently and kept publishing their last values (attacks stuck at 50, pitch frozen at 1.9; my bridge-driven slash
  at 02:33 changed the block's bytes but the reader saw nothing). Now they catch every exception and reconnect, and
  the publisher drops camera pitch / attack data whose thread hasn't updated for 0.5 s. Reader must be restarted.
- Gear: while following with OoT's sword state known, the hand/back gear follows that state directly instead of
  Skyrim's weapon state (which flips ~0.6 s after the draw request, itself 0.3 s after the mismatch). Sync wait now
  0.1 s, at most every 0.7 s.
- Shields: the user says both now face the wrong way, so the Blades shield's front is -Z (its dome, as the vertex
  and bound analysis said; the earlier "inside" was the shield sitting behind the arm at pos y -4.2). Mounts stay made
  for +Z fronts (iron); ShowGear reads the largest mesh's bound centre z per shield model and turns -Z shields 180
  degrees about their up axis (log "gear: shield X front faces -Z"). Hand pos stays (10, 3, 0) = shield outside the arm.
- Collision: still whole seconds of slides on flat ground (dz 0); the follow log line now names what the last wall
  ray hit (form type, ref ID, ray height, ground rise ahead) to tell real walls from false ones.
- Built and installed 02:36.

## 2026-11-25 02:06 — follow collision: walk-through volumes ignored; attacks retry
- Log of the 01:44 test: attacks fire at OoT's swing start (42 done, 39 refused), camera pitch working, shield front
  detected (Blades -Z), gear follows OoT draw/sheathe. Every follow "wall" was an ACTI ref (trigger boxes) on flat
  ground; "no ground" streaks (every step refused for seconds) near the player.
- CastIgnoringActors now passes through any collidable not on a walk-solid layer (static, animstatic, transparent,
  trees, props, terrain, ground, debris large, invisible wall, stair helper) and up to 16 pass-throughs (ragdoll bones
  used up the old 4 and read as no ground). Wall log names the layer.
- Refused Skyrim attacks retry each frame for up to 0.4 s (OoT combos faster than Skyrim's swing).
- Deployed 02:05; backup OoTBridgeSkyrim.dll.before-walksolid. Untested.

## 2026-11-25 02:20 — Background mode: OoT runs lighter while it's the unfocused passthrough brain
- User asked for OoT to use fewer resources in the background. Longshot's control bridge `option_set` (args `name`,
  `value`) changes options live and Longshot writes them to longshot_options.ini. frame_rate_cap values: -1 = 30,
  0 = 60, 1 = 90, 2 = 120, 3 = 144 (user's), 4 = 165, 5 = 240, 6 = uncapped. User runs 3x built-in FG + Reflex Boost.
- Measured (Skyrim closed, OoT in Hyrule Field, 6 s each): user's settings 101 frames/s, CPU 358% of a core, GPU 82%
  91 W; cap 60 + FG off 60 frames/s, CPU 185%, GPU 34% 70 W; cap 30 + FG off 117%, GPU 24% 65 W. Reflex off: no
  difference. Game time (`oot` event t) stays 1.00 s/s at every cap, so only the bridge's update rate changes.
- Reader: BackgroundThrottle. When longshot.exe isn't the foreground window for 0.5 s, it re-reads the user's values,
  saves them to work/bridge/oot_options_saved.json, then sets cap 60 + FG off on the reader's own subscription pipe
  (no extra client). OoT focused -> user's values back. Reader Ctrl+C / console closed -> restore over a fresh
  connection. A reader that died throttled is undone by the next one (or `--bg-restore`). Flags `--bg-fps 30|60|90|120`
  (default 60, = Skyrim's tick), `--no-bg-throttle`.
- Verified live with faked focus against the running game: throttle on/off, killed reader recovered by a new one,
  --bg-restore; ini back to 3/3 afterwards. Real foreground detection resolves Longshot's window to longshot.exe.
  The console-close handler was not exercised. The running reader (old code) must be restarted to get it.
- Lead not taken: longshot.exe knows HOS_HEADLESS (windowless; "use the control bridge" to stop), HOS_FPS_MAX/TARGET,
  HOS_POWER_THROTTLING (SetProcessInformation), HOS_FRAME_SLEEP_MS. Headless could drop rendering entirely but needs
  an OoT restart and probably loses SDL pad input (the gamepad init checks HOS_HEADLESS). Untested.

## 2026-11-25 jump lift, death stop
- User test of the 02:05 build: Link no longer gets stuck; spin attack "working great". Issues: normal jump barely
  rises; after the Skyrim character dies the player can still control it.
- Jump: follow keeps the player on Skyrim ground, so the model root now lifts by Link's height above his OoT floor
  (floor = lowest recent Y, creeping up 0.15 m/s; reader log shows jumps to +0.7 m = ~50 units). Model only, no
  Skyrim fall state. Reset to 0 while Skyrim poses the body.
- Death: FollowTick stops follow when the Skyrim player IsDead() (pad back to Skyrim, model to Skyrim's death anim);
  follow stays wanted and re-engages after the reload.
- Deployed; backup OoTBridgeSkyrim.dll.before-jumplift. Untested.

## 2026-11-25 02:23 — OoT lock-on (Z-targeting) ported
- User: "work on getting the oot lock-on system ported over".
- OoT side, measured by driving Link (autopilot, ZL held on a second control connection while the stick strafed;
  ~02:14, before Skyrim was started): holding ZL with nothing to target freezes Link's facing (68.0 deg through a
  3 s strafe right and a back-off), snaps OoT's camera behind him (camera = facing), and the stick strafes/backs off
  relative to that facing; releasing ZL frees the facing at once (hold mode). Strafe ~2.4 m/s. Longshot's control
  `press` blocks until its frames end (args: buttons=["ZL"], frames=N). Longshot maps ZL to the left trigger
  (longshot_options.ini pad_zl=15) = Skyrim gamepad code 0x9.
- Skyrim side (plugin, new "Lock-on" block above FollowCamera): InputSink tracks the trigger by value (> 0.25 held).
  On a press in follow mode (OoT has the pad, no event/loading) it picks a high-process actor within LockRange 1500
  and LockAngle 70 deg of the camera's view, with line of sight; score = distance x (1 + 1.5 x angle share), x3 for
  non-hostile (enemies first; LockNPCs, LockTeammates). A second press within 0.6 s of a release picks the next one.
  While locked, UpdateLockOn (FollowTick, before the step is mapped) eases g_map.yawOffset so Heading(Link's facing)
  = bearing to the target (LockTurnSmoothing 0.08 s): Link faces it, strafe steps become an arc round it
  (LockArcStep keeps the radius; forward/back change it), FollowCamera looks along the bearing and tilts toward the
  target's chest (LockPitch, <= 35 deg). Released on Z up, target dead/disabled/unloaded, > LockKeepRange 2200,
  no line of sight for LockLostSeconds 1.5, follow off/seated, OoT event/loading. Steps/camera share the offset, so
  nothing jumps after release. Log lines "lock-on: ...".
- Reticle: tools/make_ztarget_nif.py writes mod/meshes/oot/bridge/ztarget.nif (4 inward triangles, no game assets,
  emissive over a black 4x4 DDS, double-sided, unskinned) + textures/oot/bridge/ztarget_d/_n.dds. Attached to the
  target's 3D root, billboarded to the camera, flies in over 0.2 s, spins 1.2 rad/s, sized 0.4 x actor height
  (ReticleScale); tinted yellow for enemies, green otherwise (BSLightingShaderProperty emissiveColor).
- mapping_test: new checks that the lock offset makes Link face the bearing, strafes cross it at right angles and
  forward closes in (passes, both axis choices).
- INI [LockOn] appended to the deployed OoTBridgeSkyrim.ini (backup .before-lockon). Deployed 02:23 with Skyrim
  closed (backup OoTBridgeSkyrim.dll.before-lockon = the 02:19 jump-lift build; this build includes those changes).
  Untested in Skyrim. Not done: OoT's Z-target sound, Navi's arrow, an enemy health bar; Z only comes from the
  physical pad (bridge `press` input doesn't reach Skyrim), no OoT memory flag for Z yet.

## 2026-11-25 02:25 — Background cap follows the host game's frame rate
- User: what if the host runs above 60 fps, won't Link look off? Yes with a fixed 60: the plugin eases follow
  position/heading (FollowSmoothing), but ApplyLinkPose shows the latest pose as is, so at 144 Hz the limbs would step
  at 60. Skyrim's tick runs every Skyrim frame (plugin.cpp, g_hostTick), Dusklight's too.
- BackgroundThrottle now measures HostState.tick over 2 s windows and picks the smallest Longshot cap >= host fps x
  0.95 (60 with no host, never above the user's cap); a change needs 2 windows in a row; it waits for the first
  window before throttling. FG still always off (generated frames never reach the bridge). `--bg-fps N` = fixed.
  SAVED is now {"user", "applied"}. The pose stream tops out near 105 poses/s (reader.log), so above that the
  reader, not OoT, limits it.
- Verified live (faked focus and host ticks): host 60 -> cap 60 (61 frames/s), 120 -> 120 (121), none -> 60,
  240 -> 144 (user's cap); focus -> 144 / 3x back; crash recovery and --bg-restore pass again. Not run with Skyrim.

## 2026-11-25 02:41 — Navi replaces the lock-on triangles
- User after testing the lock-on: works fine, but "use navi as the lock on". The triangle reticle is gone
  (tools/make_ztarget_nif.py, ztarget.nif/dds and its plugin code removed; INI LockReticle/ReticleScale dropped).
- Assets, all from the user's own romfs: Model/Npc_Navi.Npc_Navi.bfres (+ Npc_Navi_Animation.anim.bfres and 11
  Tex/Npc_Navi_*.bntx) decompressed with the zs dictionary into extracted/, exported with tools/bfres2dae/run.ps1
  (3 meshes, 22 bones, 11 textures). Her body albedo is a 1x1 grey: OoT colours her at runtime.
- tools/export_navi_nif.py -> mod/meshes/oot/navi/navi.nif: body + wings skinned to her own 16 animated bones (same
  route as Link's NIF), fur shell left out (needs the remake's fur shader), plus a glow quad under node NaviHalo
  (additive, generated falloff texture). Textures mod/textures/oot/navi/ (wings: _Emc colour + albedo alpha).
- AnimSample.exe sampled all 75 Navi clips (work/navi_anims.json). Tracks are Euler XYZ applied Rz*Ry*Rx: checked by
  skinning posed frames both ways (the other order scatters the wings). tools/bake_navi_anims.py writes 11 clips
  (Wait, Fly_Adult_L/R, Run, Dash, LockOn_St, LockOn_Enemy(_St), Attention_Enemy(_St), Dash_To_Attention_NPC) to
  mod/SKSE/Plugins/OoTBridgeNavi.bin (30 fps; Fly_Adult_L's Root track is her own ~1.4 m drifting path).
- Plugin NaviFrame (every frame after LinkModelFrame, while following): her node hangs on the player's 3D with a
  computed local transform (HideBodyParts skips kNaviNodeName). Idle: NaviOffset (-25, -10, 135) from the player
  plus NaviWander 0.5 x her Fly_Adult_L path (Run while Link runs > 2.5 m/s), eased 0.35 s. Locked: LockOn_St then
  LockOn_Enemy (enemies) or Wait, hovering over the target's head 25 u toward Link, facing him, eased 0.12 s.
  Clips cross-fade 0.2 s. Colour (all emissive): pale blue (0.75, 0.88, 1.0), enemy yellow, others green, 0.15 s.
  Glow quad billboarded to the camera. INI [LockOn] ShowNavi, NaviScale 1.5, NaviOffset, NaviWander. Log "navi: ...".
- Deployed 02:41 with Skyrim closed: DLL (backup .before-navi), OoTBridgeNavi.bin, navi.nif, textures; old
  meshes/textures oot/bridge removed from the MO2 mod. Untested in game. Not done: her "Hey!"/"Listen!" voice
  (Sound/Npc_Navi.bars), the fur shell.

## 2026-11-25 02:58 — Navi glows red while targeting
- User test of the 02:41 build: Navi shows beside Link (log "navi: shown beside Link", 1.3-1.9 m from the player,
  Run/Fly_Adult_L by Link's speed) and flies to lock-on targets (Gunnar, Bandits). User: "make her glow red when
  targeting instead".
- Colours now INI [LockOn] NaviColorIdle (0.75 0.88 1.0), NaviColorEnemy and NaviColorOther (both 1.0 0.12 0.08).
  DLL deployed 02:58 once Skyrim closed (backup .before-navired). Red not yet seen in game.

## 2026-11-25 03:03 — Skyrim attacks start from OoT's sword button (+ AttackDelayMs)
- User: the Skyrim swing shows up after OoT's swing has finished. Since 2026-11-24 Skyrim's attack started at OoT's
  swing start (actionSeq, ~150 ms after the button), then Skyrim's own wind-up put its hit after OoT's hitbox
  (~165-255 ms after the button). Starting at the button (before 2026-11-24) hit before OoT swung.
- Plugin: with OoT's attacks known (kSwordHits), a press of the sword button schedules Skyrim's right attack
  AttackDelayMs (INI [Combat], default 80, -1 = old behaviour) later; the OoT swing that follows within 600 ms is
  matched to it ("swing: OoT slash starts (Skyrim attack started from the button)") instead of starting a second
  attack. Swings with no press (spin release, jump attack on A) still start Skyrim's attack at OoT's swing.
- Measurement: an animation-graph sink on the player (registered on load game / new game) timestamps "HitFrame";
  each press logs "swing timing (after the button): Skyrim attack started X, Skyrim hit frame Y, OoT hitbox live Z".
  Tune AttackDelayMs so Y lands between Z and Z + 90 ms.
- Deployed with Skyrim closed (backup .before-attacktiming). Untested.

## 2026-11-25 ledge mantle (OoT climb clips)
- User: "add the mantle link does when he jumps and grabs something". OoT Link walks the flat safe field, so OoT never
  climbs; follow mode now finds ledges in Skyrim's collision and plays OoT's own climb clips.
- Clips sampled from the user's romfs (AnimSample.exe -> work/link_climb_anims.json, 212 MB, local) and baked by
  tools/bake_link_anims.py -> OoTBridgeLinkAnims.bin (7 clips, 295 bones, 30 fps, game-derived: local only). Tracks are
  flagged QUATERNION but most are Euler (W = 1, Rz*Ry*Rx); per track: quaternion if any W != 1. Verified by FK.
- src/mantle_core.inl (ProbeLedge, MantleConsider, MantleTick) + src/mantle_pose.inl (MantleOverlay, quaternion
  helpers), included from plugin.cpp. A refused follow step (wall/climb) probes for a ledge 45 u .. 2.6 m up with a
  flat top and head/body room; pushing 0.2 s (or jumping, g_jumpLift > 8) starts: <= 1.15 m Stair_HandClimb_90cm,
  <= 1.65 m Stair_HandClimb_140cm, else Cliff_Hold_Jump + Cliff_Climb_Ed (_Sword variants with the sword out). Root
  motion scaled to the real height moves the player (camera rises with it); model Root zeroed; 0.15 s blend in/out.
- Deployed with Skyrim closed: DLL (backup .before-mantle, includes the lock-on session's attack timing) +
  OoTBridgeLinkAnims.bin. Untested. Log lines "mantle: ...".

## 2026-11-25 Back opens Skyrim's menu in follow mode
- User: "set it to back, but disable the back button in oot when follow mode is on". Measured: Back (Switch Minus)
  opens OoT's pause map. Longshot's pipe has no button-binding option (option_get: "no setting pad_minus"), so
  Back can't be unbound only while following.
- Plan: Longshot's own Back binding off (longshot_options.ini pad_minus=4 -> -1, needs Longshot closed; pending the
  user's OK). Reader (BackButton, XInput) passes Back to OoT as a pipe press of Minus unless the host has the pad
  (kWantsPad) or follow mode drives (new host_flags::kFollowing = 1<<1, set by the plugin while following with
  OoT's pad).
- Plugin: MenuButton (default 0x20 = Back) pressed while OoT drives -> TweenMenu shown (pad then goes to Skyrim via
  SkyrimMenuWantsPad, OoT held). Built and deployed (backup .before-backmenu). Reader needs a restart.

## 2026-11-25 03:16 — OoT hearts replace Skyrim's health bar while following
- User: "convert skyrims healthbar into hearts like in oot when follow mode is on".
- Art from the user's romfs: UI/Layout2Archive/Common.Product.100.Nin_Ounce_NVN2.bntx (878 textures; new
  tools/bfres2dae/BntxDump.cs + bntxdump.ps1 dump multi-texture BNTX to exported/UI_Common/). Hearts: HeartW_00
  (red swirl heart), HeartBase_00 (empty), HeartFrame_00 (gold rim), HeartGlowBase_01/02/03 (the remake's quarter
  shapes), HeartSh_01 (shadow). tools/make_hud_hearts.py composes 5 tiles (0-4 quarters, 96 px) into
  mod/textures/oot/hud/hearts.dds (uncompressed BGRA, premultiplied).
- OoT's life units: status max_life 52, life 35 = quarter hearts (13 containers).
- Plugin, new src/hearts_hud.inl (included before MainThreadTick): UpdateHearts each tick while following (not dead,
  no Skyrim menu with the pad): containers = Link's OoT containers (maxLife/4) or INI HeartContainers, Skyrim health
  (current / GetActorValueMax) fills them in quarters (any health >= 1/4). Skyrim's meter hidden by GFx
  _root.HUDMovieBaseInstance.Health._visible = false (re-asserted 4x/s, restored when hearts go). Drawing: hook on the
  swap chain's Present (vtable 8), DirectXTK SpriteBatch onto a per-frame back-buffer RTV, all touched D3D11 state
  saved/restored (ImGui-style). Top left, 10 per row; the heart with the last quarter beats (2x faster under 25%).
  INI [Hearts] ShowHearts, HeartContainers, HeartSize 0.045, HeartsX 0.03, HeartsY 0.04. Log "hearts: ...".
- Deployed 03:16 with Skyrim closed (backup .before-hearts; includes the Back-button build). Untested in game.
- Revised (user: "i dont want you to disable longshots back binding"): Longshot's binding stays; nothing was changed
  in longshot_options.ini. Measured: while OoT's pause map is open the game frame (status game.frame) stops and
  the "oot" event stream pauses; a pipe press of Minus closes the map, also during an exclusive input hold.
  Reader BackWatch (own thread + connection, XInput): Back pressed while the host is alive and reports kFollowing ->
  on release, if OoT's game frame stalled for 0.12 s, press Minus once to close the map. Otherwise nothing (Back
  outside follow mode is OoT's / Skyrim's as before). Tested live: map opened by a pipe press, watcher closed it;
  unpaused case leaves OoT alone. The old forwarding (BackButton) is gone. Reader restart needed.

## 2026-11-25 03:30 — Hearts verified; swing timing measured
- User: "the hearts work good". Log: Present hooked, Skyrim's meter found and hidden, 13 containers from OoT
  (maxLife 52), back buffer 2560x1440 format 28 (R8G8B8A8_UNORM), health 53/100 -> 28/52 quarters.
- The 03:03 swing-timing log (26 presses): Skyrim's attack starts ~96 ms after the button (AttackDelayMs 80 + a
  frame), its HitFrame ~460 ms after the button (so Skyrim's wind-up is ~365 ms, not the ~100 ms guessed), while
  OoT's sword hitbox goes live only 30-65 ms after the button with the real pad (165 ms was with bridge-driven input).
  Skyrim's hit still lands ~400 ms after OoT's. Starting earlier can't fix that alone; the hidden Skyrim swing must
  play faster (or the hit be dealt at OoT's hitbox). Not changed yet.

## 2026-11-25 03:32 — Faster hidden Skyrim swing in follow mode
- User OK'd speeding up the hidden Skyrim swing, "but only when follow mode is on".
- Plugin: AttackDelayMs default 0 (Skyrim's attack starts at the press), new AttackSpeed (INI [Combat], default 6,
  1-12): right after a successful PerformAction and every frame for 1 s after it, the player's graph variable
  weaponSpeedMult is set to AttackSpeed. Only from UpdateSwingAttacks, which runs from FollowTick, so with follow off
  Skyrim's own speed is untouched (no actor value is changed, nothing is saved). Expected HitFrame ~16 + 365/6 = ~77 ms
  after the button vs OoT's hitbox 30-65 ms (live ~90 ms). The "swing timing" log line now also prints AttackSpeed.
- Deployed with Skyrim closed (backup .before-swingspeed). Untested: whether weaponSpeedMult set this way holds
  (the timing lines will show the HitFrame moving from ~460 ms).

## 2026-11-25 control bridge read-write
- User: "remove the whole read only thing so skyrim and oot can talk to eachother" (to switch OoT items from Skyrim).
  longshot_env.txt: HOS_CONTROL_MEM=ro -> rw (takes effect at Longshot's next start). Writes stay single, verified
  addresses with read-back; no blanket writes (2026-11-23 lesson).

## 2026-11-25 03:44 — Link's combat voice (follow mode)
- User: "add in links combat voicelines, like his hyaats and sounds when he gets hit".
- Source: Player_Adult.bars (3475 entries, 352 Vo_PlAdult_*; names from each AMTA block, list in
  work/player_adult_bars_names.txt) holds only 0.3 s prefetch copies; the full clips are
  romfs/Sound/Resource/Stream/Vo_PlAdult_*.bwav (BWAV v1, mono DSP-ADPCM, 48 kHz). tools/make_link_voices.py decodes
  36 of them to mod/sound/oot/link/*.wav and writes mod/SKSE/Plugins/OoTBridgeVoices.txt: slash (SwordAttack_S/M),
  slash_big (SwordAttack_B), spin (RotaryCut_S/B), jump (JumpAttack), hurt_small/hurt/hurt_big (Damage_S/M/B),
  death (Death). Decoded lengths 0.3-0.6 s (shouts), 1.7-2.4 s (death), peaks 5k-28k (no clipping).
- Plugin, new src/link_voices.inl: shouts when OoT's swing starts (actionSeq; every 3rd slash within 0.9 s =
  slash_big; spin/jump by kind; the press itself when OoT's swings are unknown), hurt cries when Skyrim's health drops
  >= 1 while following (by share of max: < 6% small, < 18% medium, else big; 0.4 s apart), death cry when the
  Skyrim character dies with follow wanted. Random clip, never twice running; one mouth (a new line stops the last).
  Played by Skyrim's audio (BSAudioManager::GetSoundHandleByFile, follows the player, SetVolume = VoiceVolume): path
  forms "Sound\oot\link\X.wav", "oot\link\X.wav", "Data\Sound\oot\link\X.wav" tried in turn, one counts once its
  sound is still playing 150 ms later; none -> Windows PlaySound. INI [Combat] LinkVoices, VoiceVolume. Log "voices:".
- Deployed 03:44 with Skyrim closed (backup .before-voices). Untested in game.

## 2026-11-25 OoT item slots found (docs/ITEMS.md)
- GameDataList decoded (murmur3 flag hashes; Int 1259 / Enum 130 / ...). The 1259 "records" are the Int flags.
- RT item = saved Enum flag record 0x108be45318 (value hash at +0x34/+0x38). Verified by writing: Hammer -> HUD and
  RT use switched to the hammer; Bow written back. First guest write since the bridge went rw (2 addresses).
- Arrow count Int record 0x108be2a7f8. Other shortcut slot enums listed in docs/ITEMS.md.
- Interruption: the other session's Longshot "age" probe turned Link child and black-screened OoT at 03:45; the user
  restarted Longshot. The raw full-memory diff run was stopped (data invalid) and replaced by the hash search.

## 2026-11-25 03:58 — Child Link (the user's "1998 - Link" mod) and an age-switch hotkey
- 03:45 incident: probing Longshot's control `age` command with an "invalid" value switched Link to child for real
  (the command TOGGLES; arguments are ignored; one switch per 8 s; "accepted": false = refused). Three toggles back
  were refused and Longshot ended on a black screen; recovered by restarting it (the other session reports adult,
  HyruleField_Adult). The other session's memory diff at that time was invalidated.
- User: use child Link from Longshot's mods folder ("1998 - Link": Player_Child + Player_Child_Op, better face);
  the other chat does the gear UI.
- Model: the mod's Player_Child.bfres.zs -> extracted/Model/Player_Child_1998.Player_Child.bfres -> bfres2dae (23
  meshes, 309 bones, 60 textures); Angin_Tile_A_* re-exported from "Link Overhaul_Clothing Retexture" (as OoT shows
  them; new tools/bfres2dae/BntxDump.cs). tools/convert_textures.py got a child table (picked for a Player_Child
  source; child hair has no albedo: colour from the Gn0 ramp, cut-out from Gn3) -> mod/textures/oot/link/child.
  tools/export_child_nif.py: work/oot_skeleton_child.json (the DAE joint tree depth first; for the adult this is
  byte-identical to work/oot_skeleton.json), mod/meshes/oot/link/bridge/linkchild_oot.nif (1.17 m, inv-bind err
  2e-7), mod/SKSE/Plugins/OoTBridgeJointsChild.txt. Gear joints (Weapon_L/R, Spine_2, Pod_A/B) exist on the child.
- Reader: tools/oot_pose.py takes its skeleton from env OOT_POSE_SKELETON (own address cache per skeleton);
  PoseStream loads one module per age from the oot event's `age`, re-searches and re-publishes joint names on a
  change; the sword-grip check is adult only. Age request: HostState.reserved0[0] -> ageRequest (protocol.h, same
  size); the reader sends ONE `age` toggle per change, only in play with no load/event, >= 12 s apart, never retried.
- Plugin: the brain's joint names pick the active list/model (g_linkChild; rebuild + gear cleared on a change);
  the Skyrim-animation rig is adult-only, so child Link is only posed by OoT. F10 (INI AgeKey) bumps ageRequest (HUD
  message, 15 s between presses). Child voices (Vo_PlChild_*, "child_" events in OoTBridgeVoices.txt, picked first
  while a child), Navi's idle height x0.7, cloth groups Skirt/SideHair added (INI ClothBones too).
- Deployed 03:58 with Skyrim closed (backup .before-child). Untested: the reader needs a restart; the child pose
  array search is by shape like the adult's and has never run against child Link. Not done: a safe child field
  (HyruleField_Child still has its own enemies/edges), the 1990 Young Link's Gear mod's sword/shield.

## 2026-11-25 04:10 OoT item menu (hold Back while following)
- Flag names: tools/gamedata_names.py hashes every romfs string against GameDataList (murmur3); item flags are
  IsGet.<actor> (Bool) and PouchData.<actor>.StockNum (Int); memory tables are in list order (verified: arrows =
  Int #1006). Bottle ownership Bools #10756-10760 (from the HasAnyBottle_* BoolExp). docs/ITEMS.md has it all.
- Reader ItemWatch + items.h mapping; plugin item_menu.inl (grid, input, overlay draw); sprites from the romfs icons.
  plugin.cpp hooks: items.h include, Settings/INI ItemMenu + ItemMenuHoldMs, itemmenu::OnInput first in InputSink
  (the MenuButton branch moved there: tap = Skyrim menu, hold = grid), kWantsPad while open, include after
  link_voices.inl, Tick/CheckAck + g_drawOverlay after UpdateVoices.
- Tested offline: reader grid matches OoT's item screen; RT writes via requests (Hammer, Bow) done, DekuStick refused
  for adult; layout preview from live data. Not tested in Skyrim (user asleep). Deployed 04:10 with Skyrim closed:
  DLL (backup .before-itemmenu), OoTBridgeItemMenu.txt, textures/oot/items/*.dds, INI [ItemMenu]. Reader restart needed.

## 2026-11-25 23:01 — Red lock-on arrows back (on screen, with Navi)
- User: "add back in the arrows for the lock on, oot has navi and the arrows ... last time the arrows were black can
  you make the arrows red". The 02:23 triangles were a 3D NIF lit only by an emissive colour over a black texture;
  in game they drew black (the emissive never took).
- The remake's own lock-on cursor isn't a picture: Tex/Symbol_Cursor_LockOn_03_Vrp is D32_FLOAT_S8X24 vertex data
  for a 3D effect. New tools/make_lockon_arrow.py draws one arrow (64 px, white bevelled fill, dark rim, tip down)
  -> mod/textures/oot/hud/lockon_arrow.dds.
- Plugin (hearts_hud.inl): UpdateLockArrows (start of UpdateHearts, every tick) projects the target's chest and head
  top through Main::WorldRootCamera()->WorldPtToScreenPt3 (y flipped); the Present pass draws 4 arrows round it,
  pointing in, flying in over 0.2 s and turning 1.2 rad/s, tinted LockArrowColor (default 1.0 0.15 0.1), unlit 2D,
  hidden when the target is behind the camera. INI [LockOn] LockArrows, LockArrowColor. Navi stays as before.
- Deployed with Skyrim closed (backup .before-arrows). Untested in game (projection orientation not yet seen).

## 2026-11-25 23:11 OoT bow -> Skyrim bow (follow mode)
- User: tools in Skyrim "as fast and as easily as i can in OOT", but "link [should] be able to use skyrim bows he finds".
- Measured through the pipe (bow on RT, 60 fps): OoT draws while RT is held and fires ~0.07 s after release, at the
  earliest ~0.5 s after the press (tap 4 frames -> shot at 0.56 s; hold 60 / 120 frames -> 1.06 / 2.08 s).
- Plugin src/item_tools.inl: with Bow / FireArrow / IceArrow / LightArrow on OoT's RT (ItemsBlock rtValue), RT
  (BowButton 0xA) while following -> equip a Skyrim bow (in hand, else the last one the player used, else the
  strongest) + fitting arrows (equipped ones, else strongest), draw, ActionRightAttack (weaponSpeedMult =
  BowDrawSpeed), release with ActionRightRelease (Skyrim.esm AACT 0x13454) once RT is up and "BowDrawn" was seen
  (or 1.2 s). The melee weapon / shield / spells (worn extra data kept) come back on OoT's sword button, follow off,
  or BowRestoreSeconds without a shot. HUD notice when there is no bow / no arrows.
- plugin.cpp: Settings/INI OoTBow, BowButton, BowDrawSpeed, BowRestoreSeconds; itemtools forward declarations; RT
  branch in InputSink before the lock button; AttackAnimSink also records BowDrawn / arrowRelease; UpdateSwingAttacks:
  no slash voice/attack from actionSeq, no AttackSpeed hold, no sword sync or auto-sheathe while the bow is busy, and
  a pending melee attack waits (3 s) while the bow makes way; itemtools::Tick after itemmenu::CheckAck. Equip slots by
  form ID (0x13F42/0x13F43: windows.h renames BGSDefaultObjectManager::GetObject).
- Reader ItemWatch(blk): while the host reports kFollowing, a drop of 1-5 in OoT's arrow count (Int #1006) is written
  back (value + copy, tag and value checked, read back). Tested live with following forced on: shot 23 -> 22, put
  back to 23. The probe's spent arrows were restored (count back to 26, as before the probe).
- Deployed 23:11 with Skyrim closed (backup .before-bow), INI [Bow]. Not tested in Skyrim (user asleep); reader
  restart needed. Aim is Skyrim's own (camera / lock-on framing); no arrow steering yet.

## 2026-11-26 01:53 - attack speed held, attack starts on OoT's swing, movement voices, Skyrim grunts muted
User: attack speeds "still off"; voices: only the attack lines played, "the base skyrim character voice would play
after links hyaats", no sounds "when jumping or anything non combat related".
- Log 01:35-01:40 (67 swings): sped-up swings hit 17-35 ms after Skyrim's attack started, but only when chained onto
  a sped-up one; from rest the hit came at ~370 ms (weaponSpeedMult is read as the attack starts and was set just
  after it). Started at the button, sped-up hits came ~30 ms after it while OoT's hitbox goes live 150-330 ms after.
- HoldAttackSpeed: weaponSpeedMult held every tick while following with a melee weapon/fists out (not bow, crossbow,
  staff, spell, not BowBusy); the previous value goes back when it stops. Also set before PerformAction; the
  "right attack" log line shows the value the graph had. AttackDelayMs default and INI -1 (start on OoT's swing).
- Voices: tools/make_link_voices.py adds hop / sidestep / backflip / climb / climb_top / fall / land_hard (adult
  Jump_S/B, SideStep, BackFlip, ClimbSt/ClimbJump, ReachingTop, FallingScream, LandingDamage; child stand-ins from his
  own clips). Child Link never falls back to the adult voice. UpdateMoveVoices detects jumps from Link's height per
  guest frame (take-off impulse then gravity), long falls (0.9 s scream, landing after 0.75 s), and the mantle.
- MuteSkyrimVoice=1: while following, the player's base gets a runtime voice type with no lines (its attack/hit/death
  grunts); restored when follow ends, on kSaveGame and kPreLoadGame.
- Deployed 01:53 with Skyrim closed (backups .before-speedvoice for DLL and INI), 39 new WAVs. Not tested in game.
  Jump thresholds are guesses in reader metres: the log's "voices: ... take-off" / "was not a jump" lines tune them.
- 02:44 (asked via the other session; user: "jump attacks doing double damage"): OoT's jump attack (actionSeq with
  guest_action::kJump) starts Skyrim's ActionRightPowerAttack (0x13383): double damage and stagger by Skyrim's own
  rules; if refused (no stamina) the normal attack instead, logged. Deployed with Skyrim closed (backup is still
  .before-speedvoice). Not tested in game.

## 2026-11-26 02:45 Bow test fixes: Link holds the bow; why no shot
- User test: "a melee animation just played when i tried to fire an arrow and link never holds up the bow in his
  hand". Log: every RT press with the bow on RT -> "bow: no arrows for Hunting Bow / Long Bow" (no Skyrim arrows the
  bow fits), so nothing was equipped or fired; no Skyrim attack ran (the "melee" look was OoT's bow pose with nothing
  in his hand). The gear never drew bows at all (HeldInHand skipped them).
- item_tools.inl: BowToShow() - the bow in hand or the one Arm would pick, from the RT press until 0.6 s after RT /
  the shot, even without arrows; SavedMelee(); "no arrows" now logs the ammo carried (names, counts, bolt/arrow,
  non-playable).
- plugin.cpp gear: g_riderBow on BowJoint (Weapon_R) with kBowMount (bow NIFs: limbs +Y, string -X, skinned to their
  own bones; arrow direction out along the forearm), sword and shield on his back while the bow is up, the melee
  weapon the bow replaced stays on his back. INI BowJoint, BowPos, BowRot. Mount untested in game.
- The lock-on session meanwhile made OoT's jump attack a Skyrim power attack (double damage; user request).
- Deployed 02:45 with Skyrim closed (the lock-on session's 02:45 build already had these edits; same DLL).

## 2026-11-26 03:2x Adult Link's other tools in Skyrim (follow mode)
- User: "get the other adult link gear running in game? like the hammer, bombs, bombchus ect." (not bottles, not the
  Business Scrub's seed; "do include the special boots"; "dont forget the require models").
- Longshot turned away new pipe connections at the time (open, then closed at once - the reader and other tools hold
  every slot), so OoT's own timings for these items are unmeasured; they are INI settings ([Tools]).
- item_tools.inl, from OoT's RT item + Skyrim's view of RT (counts from the item grid stop a bomb/chu/nut when OoT
  has none): Hammer (dust ring + shake + area hit 2x melee, stand-in Dwarven Warhammer in Link's sword hand), Bomb
  (lit in hand, RT again throws BombThrow ahead, Fireball01ImpactExplosion + area hit after BombFuseMs), Bombchu (runs
  ahead on the ground, goes off at an enemy / wall / fuse), Hookshot / Longshot (on RT release: lock target or first
  hostile on the line -> damage + stun; else a surface -> Link pulled there through FollowTick like a mantle), Din's Fire
  (FireStormExplosion + area hit), Nayru's Love (Dragonhide on self), Deku Nut (flash + stagger), magic arrows (Firebolt
  / Ice Spike / Dawnguard Sun Fire cast with the shot), Iron Boots (a stagger is ended at once), Hover Boots (steps
  with no ground carried level for 1 s, then back to the last ground). Boots state is followed from RT toggles (the
  save's boot flag not found yet). Hostile-only damage, like OoTSwordHit. PlayLinkVoice events for each tool (the
  lock-on session adds the clips).
- Item grid: HeavyBoot / HoverBoot cells (IsGet.Armor_Adult_HeavyBoot / HoverBoot), sprites rebuilt.
- plugin.cpp: itemtools forward declarations, staggerStart in AttackAnimSink, hammer in UpdateLinkGear, PullTick
  after MantleTick, HoverGrounded / HoverAllow in the step block.
- Deployed with Skyrim closed (backup .before-tools), INI [Tools], item menu sprites. Reader restart needed (boots in
  the grid). Item models (remake's own) being exported separately. Nothing here tested in game.
- (voices for OoT's tools, asked by the other session) make_link_voices.py: hammer, bomb_throw, hookshot, nut_throw,
  dins_fire (DinsFire_0N_Charge), nayrus_love (NayrsLove_0N_Charge); child: bomb/nut -> his ThrowingBom, Din's ->
  DinsFire_Shoot, Nayru's -> NayrsLove_Charge, no hammer/hookshot line. 40 events. WAVs + OoTBridgeVoices.txt copied
  to the mod folder (no rebuild: item_tools.inl already calls these events). Not tested in game.

## 2026-11-26 Tool models on Link (the remake's own)
- tools/export_item_nifs.py (background agent): hammer, hookshot, longshot, bomb, bombchu and the six-piece Iron /
  Hover Boots as rigid NIFs in their joint frames (meshes\oot\items, textures\oot\items), table
  SKSE\Plugins\OoTBridgeItemModels.json; joints from romfs actor packs (hammer and hookshot on Weapon_L, bomb/chu
  lifted between the hands, boots on Leg_2/Ankle/Toe). docs/ITEMS.md "Tool models".
- Plugin src/item_models.inl (after item_tools.inl; Update at the end of UpdateLinkGear): hammer during a swing,
  hookshot/longshot while aiming and 0.8 s after the shot (+ the pull), a held bomb at the hands' midpoint upright,
  thrown bombs and running bombchus drawn where item_tools has them, boots replace Link's own (Link_Boots_* culled).
  With the table loaded, the Dwarven Warhammer stand-in is off; the sword goes to Link's back while a tool is in hand.
  Child Link: none. plugin.cpp: json/map/set includes, itemmodels forward declaration, the call, the include.
- Deployed with Skyrim closed (backup .before-itemmodels): DLL, JSON, 17 NIFs, 20 DDS. Untested in game: placement,
  orientation (bombchu heading sign), shaders.

## 2026-11-26 - Shrine of Akatosh switches Link's age
User: "praying at a shrine of akatosh would actually trigger the switch". ShrineSink (TESActivateEvent): the player
activating an activator whose name contains AgeShrine (INI, default "Akatosh", case ignored) sets g_ageToggle, the
same path as F10 (one request per 15 s, OoT connected; the reader sends one toggle when OoT is settled). HUD:
"Akatosh turns time back/forward". F10 still works. Deployed with Skyrim closed (backup .before-shrine). Child Link
itself has not been tried in game yet (no age request in the 01:35-02:38 logs); reader must be the current version.

## 2026-11-26 05:2x OoT dialogue window over Skyrim's dialogue menu
User: "swap skyrims ui to be something similar to oot, stuff like dialogue windows" (dialogue first).
- Art: tools/make_dialogue_ui.py -> mod/textures/oot/ui/dialogue.dds (remake's MessageWindowCommon*, MessageNameTextBg,
  MessageBtn*, AbtnArrow, tinted dark blue-black / white / gold by eye) and two DirectXTK .spritefont files written
  directly from the remake's own fonts (Clarimo UD PE DemiBold 64 px text, Cetra Display Pro Medium 56 px names).
- Remake fonts: romfs/Font2/Scalable/*.bfotf.zs = zstd, then the Switch font XOR (key = word0 ^ 0x7F9A0218, size =
  word1 ^ key, big-endian words from offset 8 XOR key) -> plain OTF (OTTO). Checked: all four decrypt with a full cmap.
- src/dialogue_ui.inl: Skyrim's Dialogue Menu stays open with its input; _root.DialogueMenu_mc._alpha = 0 and the HUD
  subtitle hidden only when TopicList.entryList is readable (else Skyrim's menu stays visible, members logged).
  NPC line = SubtitleManager entry for MenuTopicManager::speaker, typed out (DialogueTextSpeed, 3 lines a page, pages
  turn by themselves); topics = TopicList.entryList[i].text with selectedIndex lit gold. Drawn through a second
  overlay slot in hearts_hud.inl (g_drawDialogue). INI OoTDialogue=1, DialogueTextSpeed=45.
- Not yet seen in game: the GFx paths (_root.DialogueMenu_mc.TopicList / TopicListHolder, HUD SubtitleTextHolder)
  are vanilla names from memory; the log says "dialogue: Skyrim's topic list read / NOT readable".
- Deployed with Skyrim closed (DLL + INI backups .before-dialogue).
- 2026-11-26 20:3x fix: user "the npc dialogue doesnt show up in the window". The 20:13 log: topic list read, HUD
  subtitle holder found, but no "dialogue: line" at all (SubtitleManager had no entry for the speaker, maybe dialogue
  subtitles off). The line now comes from the first source that has it: subtitle list (speaker) -> HUD subtitle text
  field -> MenuTopicManager::lastSelectedDialogue->currentResponse->text -> any subtitle entry; logged as
  "dialogue: line N from the <source>". After 3 s with no line it logs what each source had. DLL backup .before-dialogue2.

## 2026-11-26 20:35 - tool test fixes: bomb arc + red flash, bombchu held, hammer held, small dust, sword hits on OoT's hitbox
User test: "bombs dont have any throw distance or glow red when near detontation", "bombchus just deploy as soon as the
button is pressed instead of being held in hands", "attack damage still not lining up with the animation", "the debris
from the hammer strike is way to big and way too much, link also doesnt hold the hammer after after the intial swing".
- Bombs (item_tools.inl): RT again -> thrown BombThrowDelayMs later in an arc (gravity 1100 u/s^2, BombThrowUp, lands
  about BombThrow ahead plus Link's own speed), bounces off walls/ground, rolls to a stop. Red flash: bomb_flash.nif
  (export_item_nifs.py, self-lit red copy, "flash_nif" in the model table), swapped in faster and faster (1.2 s -> 0.1 s).
- Bombchus: first RT lights it in Link's hands (drawn at the hands' midpoint), second RT sets it down after
  BombchuDropDelayMs, then it runs.
- Hammer: stays out after RT until OoT Link draws his sword, an OoT event, follow off or HammerHoldSeconds unused; the
  sword button swings it too. Each strike lands when OoT's attack hitbox goes live (fallback timer HammerDelayMs+500).
  Dust: FXdustDropSmExplosion 0x1A13C (was FXDragonDustExplosion 0xD5100, r 500).
- Reader's attack watch read bomb lifts as "spin attack" and hammer swings as "slash": while a tool owns the swing
  (itemtools::OwnsSwing) there is no sword attack or slash shout.
- Sword hits: hostile actors in OoT's swing take the hit at OoT's hitbox (OoTSwordHit for every kind; spin all around,
  jump x2, spin x1.5, Skyrim impact effect, skill XP = weapon base damage). Skyrim's own attack only when a neutral actor
  is in reach. The log had Skyrim hit frames 30-740 ms after the button against OoT's hitbox at 113-312 ms.
- Deployed (Skyrim closed): DLL md5 40910568..., backup .before-toolfix; meshes, model table, INI keys HammerHoldSeconds,
  BombThrowDelayMs, BombThrowUp, BombchuDropDelayMs.

## 2026-11-26 20:55 - sword hits through Skyrim's own melee hit (neutral NPCs on time, enchantments, poisons)
User: "you need to fix hitting them first" + "fix it so enchantments and poison work". At OoT's hitbox, OoTSwordHit
now calls the engine's melee hit (SkyrimSE 1.7.104 ID 38627: HitData::Ctor 43995 + Populate 44001, then ProcessHit
38586 at +0x4A8; args attacker, target, null, left hand) on every non-teammate actor in reach, hostile or not. Read
from the exe with work-free scripts (scratchpad addrlib.py: Address Library v5 dense format + capstone). Crime: the
Papyrus native SendAssaultAlarm (registered near 0xa07a04) ends in 39359; 38627 -> 38586 -> 38626 -> 39359 reaches
the same function. Jump attack adds DoDamage(base) on top (about x2) and a stagger, spin +0.5x. No Skyrim attack is
queued while the engine hit checks out (bytes checked at startup: prologue + the ProcessHit call; otherwise the
earlier DoDamage + Skyrim-attack way). DLL md5 7c383e8b..., backup .before-meleehit.
- 2026-11-26 21:1x fix 2: user's screenshot (Vilod) shows the window, name tag and choices but no text. The 20:47-21:01
  log: "line N from the HUD subtitle: " "" - subtitles are off, the HUD box holds one space, and that blocked the
  other sources. Now blank text counts as none (Trimmed), and a new source comes second: the topic Skyrim is saying
  (MenuTopicManager::currentTopicInfo -> new DialogueItem(quest, topic, info, speaker), Skyrim's own builder, its
  responses' text joined; once per topic, logged "dialogue: topic info X: N response(s)"). The last-selected response
  is used only if it isn't the one left from the previous conversation, and only while the window is empty.
  DLL backup .before-dialogue3.

## 2026-11-26 21:2x OoT HUD while following (buttons, magic meter, rupees)
User: "work on a game UI similar to OOTs for skyrim, so i can see what item i have selected among other things".
- tools/make_oot_hud.py -> mod/textures/oot/hud/hud.dds: remake's round item button (MinigameSubItemBase_00/01),
  Kokiri/Master Sword icons, HUD rupee (Nt_RupeeIconNew_00), A/B letters (KeyTexFont*), magic meter
  (MpGaugeBaseFrame/Base/Center), number backing (NumBaseSide_00).
- src/oot_hud.inl (follow mode, hidden while a Skyrim menu has the pad): top right B (green) = Kokiri/Master Sword by
  Link's age, A (blue) = the follow prompt's verb (g_promptRef -> ActionText first word) while OoT's A is free, RT
  (yellow) = the reader's ItemsBlock.rtValue slot icon + count (item menu's icons.dds / OoTBridgeItemMenu.txt);
  magic meter under the hearts = Skyrim magicka (length grows with sqrt(max/100), up to 2x; Skyrim's Magica bar
  hidden); rupees bottom left = gold. Text uses the dialogue window's Clarimo font (ootdialogue::EnsureLoaded).
  Drawn through hearts_hud.inl's new g_drawHud slot, after the hearts and before the item menu. INI OoTHud=1.
- Built with the other session's tool fixes (its strings checked). Deployed with Skyrim closed (DLL/INI .before-hud).
- 2026-11-26 21:3x: the sword button is X in the remake (user: "sword is the X button no B"); the HUD's letter is X now. DLL backup .before-hudx.

## 2026-11-26 21:40 - hammer grip, hammer/bow put away, bow release fallback, bigger bomb, swimming
User test (screenshot: hammer head on the ground behind Link): "the hammer isnt lined up properly", "bow still isnt
firing and it doesnt stay in hand like hammer", "the hammer isnt being unequipped when i press A", "bomb explosion seems
underwhelming", "link doesnt detect water in skyrim so he doesnt swim when hes supposed to".
- Hammer grip: FK of the remake's Wait_Hammer (AnimSample on Player_Adult_0*_Animation.anim.bfres, scratchpad
  hammer_pose.py) puts Weapon_R 0.61 m along Weapon_L's -Z: the handle runs to -Z. Model table "local_rotate"
  diag(1,-1,-1) for the hammer (item_models.inl reads it; export_item_nifs.py writes it).
- A (read from XInput in item_tools.inl, any window focus) standing still puts the hammer and the bow away.
- Bow: stays out after the shot until the sword button, A, another RT item, OoT's sword grip, or BowRestoreSeconds (now
  20) without a shot. Log: every release was "Skyrim refused the release" (ActionRightRelease 0x13454 is the right AACT);
  fallback NotifyAnimationGraph("attackRelease"), logged. An old sword press no longer restores the sword at once.
- Bomb: TrapExplosiveGasExplosion01 0xFE687 (FXGasTrapBlast.nif) + FXdustDropMedExplosion 0x1A13B, shake 0.9.
- Swimming (swim_core.inl, swim_pose.inl): water deeper than 80 u (out below 62) under a step -> the player stays on the
  surface (TESObjectCELL::GetWaterHeight; bottom by a ray cast from above Link and the surface), 0.45x OoT's pace, no
  sword swings, sword/shield on the back, hammer put away. The remake's Swim_Wait / Swim_Move (baked into
  OoTBridgeLinkAnims.bin by bake_link_anims.py from work/link_swim_anims.json) are blended on the model by Link's pace;
  their Root sits 1.38 m below the actor origin (= the surface), so Root's height is kept. No diving.
- Deployed (Skyrim closed): DLL md5 0b3d5850..., backup .before-swim; OoTBridgeLinkAnims.bin, model table, INI.

## 2026-11-26 21:3x Compass bar restyled like the remake
User: "can you do something with the compass" -> "Restyle the compass bar".
- Vanilla interface/hudmenu.swf (read from Skyrim - Interface.bsa, strings only): the compass clip
  _root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass holds DirectionRect (scrolling strip, ThreeSixty child at
  360 deg), hCompassFrame, MarkerHolder/QuestHolder, CompassMask_mc, CompassTemperatureHolderInstance.
- src/compass_ui.inl: DirectionRect and hCompassFrame invisible; Skyrim's markers stay. Drawn over the window
  (CompassMask_mc.getBounds(_root), stage -> screen by GetVisibleFrameRect/GetViewport): the remake's bar
  (MiniGameTimerBG_00 at 38% so the markers show through, MiniGameTimerBGEdge_00 lines), CommonIcon_00 swirls at the
  ends, gold Nt_ArrowS_01 notch at the centre, N (red) E S W in Cetra and dots between, placed from the invisible
  strip's own 0/360 degrees (localToGlobal) so they line up with Skyrim's markers. Follows the holder's _alpha and
  the compass's _visible. First 5 seconds log the window, degrees shown and centre angle vs player heading.
- tools/make_oot_compass.py -> mod/textures/oot/hud/compass.dds. INI OoTCompass=1. Deployed with Skyrim closed
  (DLL/INI .before-compass). Not seen in game yet: the 0-degree origin of the strip is an assumption (log checks it).

## 2026-11-26 21:4x Safe field: child Hyrule Field stripped too (age switch black screen)
User: "fix the hyrule safe field so swapping to child link doesnt cause a black screen in oot".
- Longshot log (20:0x): "age toggle: adult -> child, reloading via destination 1", "teleport child to
  HyruleField_Child at HyruleField_FrontOfLostWoodBridge (boot Dm_SY_BancChangeArrive ...)", then loading -> play,
  "event playing 0", and the black screen. Only the adult scene was ever in the mod: the child Banc was vanilla
  (its entrance actor at the old bridge) while the StartPos table had moved its start points to the safe spot and
  the collision was flat for both ages - the same broken arrival as the adult on 2026-11-23.
- make_safe_field.py, make_safe_startpos.py, restore_field_entrance.py (original start point now read from the
  StartPos table per age), strip_field_logic.py, strip_field_areas.py take --child. Child run: Static 1948 -> 341
  actors, Dynamic 4223 -> 201, 133 + 81 AI groups dropped, 0 dangling references, 29 StartPos actors to the safe
  spot, entrance HyruleField_FrontOfLostWoodBridge restored at (112.6, 163.2, 90.0) with HorsePos and
  FieldDungeonEntranceGo beside the spawn (same as adult). Adult files and both StartPos tables byte-identical.
- Installed into <game>/mods/OoTBridge Safe Field (2 new Banc files + child report). Longshot must be restarted to
  load them. Not yet tried in game.

## 2026-11-26 22:10 - hookshot chain, flying claw, OoT-style pull
User: "the hookshot doesnt show a chain and the pull effect and animation dont feel at all like oot".
- tools/export_hook_parts.py: hookshot_fired / longshot_fired (held body without the claw), hookshot_tip / longshot_tip
  (claw, origin at its back, -X), hook_chain.nif (20 HookShot_Chain links end to end, 1.42 m); "hook_parts" in the
  model table (fire_pos_m, chain_length_m).
- item_tools.inl: the claw flies out at chainSpeed (HookFrame); a surface: Link is pulled to it at HookshotPullSpeed
  (now 1600) facing the claw; high on a wall he hangs under it, then climbs onto a top within ~1.7 m above, else drops
  with gravity; an actor: damage + stun when the claw arrives, then it reels back; nothing: reels back from full length.
- item_models.inl: claw and chain strips drawn from the muzzle (Weapon_L, fire_pos) to the claw each frame; the held
  model swaps to the clawless body while it flies. The remake has no pull clip: Pose_Hook (baked into
  OoTBridgeLinkAnims.bin) is held on the model during the pull (plugin.cpp calls itemmodels::PoseOverlay after the swim
  overlay).
- Deployed (Skyrim closed): DLL md5 12d65b14..., backup .before-hookchain; NIFs, model table, anim bin, INI.

## 2026-11-26 22:35 - hookshot in combat: OoT stun, big enemies, loot, boss blocks
User: "how about using the hookshot in combat?" -> chose OoT stun, pull Link to big enemies, grab loot; "stun shouldn't
work on boss or giant enemies"; "also make sure bosses have the ability to block the hookshot".
- Stun: AI off (Actor::EnableAI) for 2.5 s under ParalyzeFxShader 0x6DE84; hostile ones also take half a melee hit;
  hostile actors shorter than 55 u (skeevers, mudcrabs) die. Never on bosses (ExtraLocationRefType = LCRT Boss 0x130F7)
  or actors taller than 220 u. AI is given back when the stun ends, on follow off, and on kSaveGame / kPreLoadGame
  (plugin.cpp), so a frozen actor is never saved; actors whose AI was already off are left alone.
- Big actors (> 220 u: giants, mammoths, dragons): the claw bites and pulls Link to them (stops at their edge; a flying
  one: reached in the air, then the drop).
- Bosses block: already blocking, or facing Link within 70 deg armed and not staggering -> 60% chance: blockStart (back
  to blockStop after 0.8 s) and the claw glances off, no damage. Otherwise a boss takes the hit plus a small stagger.
- Loot: the nearest unowned loose item (weapon, armor, ammo, misc, potion, ingredient, book, key, soul gem, scroll)
  within 55 u of the line, before the target/wall, is grabbed, carried on the claw and picked up (PickUpObject).
- Deployed (Skyrim closed): DLL md5 d8716eb7..., backup .before-hookcombat.

## 2026-11-26 22:xx OoT's own cloth physics (the remake's Havok Cloth setup) for hat, skirt, hair...
User: "watch how oot handles the movement physics on links clothing and hat and copy it correctly into skyrim".
- OoT's simulated Ph_ bones never reach the pose stream (MODLOG 2026-11-22: at rest; result not found in guest or
  host memory). The remake ships the setup instead: romfs Phive/Cloth/Player_Adult/Child/Child_Op.bphcl = "Phive"
  header + Havok tag file (TAG0, SDK 20250200): hclClothContainer (22 adult pieces: Collar, Sleeve, Boots, Belt,
  HoodString, HoodFringe_A/B, Skirt, Earing, Porch, Feather, 7 FrontHair, SideHair, BackHair_A/B, Hood = Ph_Cap_1..7)
  + hkaAnimationContainer (one cloth skeleton per piece, bone names = Link's).
- tools/havok_tag.py: tag file reader. Layout notes: chunks u32 BE (2 flag bits + size) + tag; TYPE = TPTR, TST1,
  TNA1, FST1, TBDY, THSH, TPAD; INDX = ITEM (12 bytes: type|flags<<24, data offset, count), PTCH. TBDY flags: 0x01
  sub-type, 0x02 pointer/element, 0x04 version, 0x08 size+align, 0x10 abstract value, 0x20 members, 0x40 interfaces,
  0x80 attribute; a member whose flags have 0x80 carries one extra packed int before its offset. Packed ints: Havok's
  1/2/3/4/5/8-byte prefix code. Sub-type kind = low 4 bits (8 = array; with 0x20 = fixed tuple, count = sub >> 8).
- Decoded semantics (checked against the bind pose: skin 2e-6 m, bones 5e-6 m / 4e-5 rad, both ages):
  particles (DefaultClothPose) are in model space; the object-space skin operator's matrices are in a skin space =
  model shifted (0, -0.29, 0) for the skirt; hkPackedVector3 = int16 x3 * 65536 * float(bits = values[3] << 16);
  skin blocks per control byte (0 = 4-, 1 = 3-, 2 = 2-, 3 = 1-bone; bone-space blocks hold 16 positions, i.e. 16/n
  vertices, weight in w); particle -> reference vertex via the gather/copy operator, fixed via MoveParticles pairs;
  SimpleMeshBoneDeform: bone = offset/64, triangle = offset/6, bone = [A-c, B-c, (A-c)x(B-c), c] * local, then
  orthonormal; standard and bend link stiffness stored divided by (invMassA + invMassB) (x it = 1.0, 0.5, 0.4 ...),
  stretch plain; constraintExecution per piece (e.g. ranges, links, links, stretch, collide); range normal limits
  unbounded; collidables per piece via collidableTransformMap (bone + offset), masks bit = piece's collidable index.
- tools/export_oot_cloth.py -> SKSE/Plugins/OoTBridgeCloth_Adult.json (204 KB) / _Child.json (166 KB). Situational
  collidables (HorseSaddle 0.5 m capsules 10 cm inside the skirt, Sword*, Shield*, Sheath*) exported off.
- tools/cloth_sim_oot.py (offline twin): first runs flipped the skirt 176 deg at idle (links at 1/5000 strength
  before the stiffness storage was understood; saddle capsules). Now adult idle settles (hat swing 0, skirt 3 deg);
  child idle kept swinging (hat 22 deg) with Havok's 0.001/s damping -> ClothExtraDamping 2/s (hat 1.7, skirt 1.2;
  run + 180 deg turn still lively). Bend stiffness (4-particle) and transition constraints not implemented.
- src/oot_cloth.inl: the same solver in the plugin, fixed 1/60 s steps in Skyrim world space (inertia from Skyrim
  movement), model data through the root node, pieces in file order, bones written as node locals; replaces
  SimulateCloth (kept as fallback: ClothOoT=0 or no json). Hat (Cap) is simulated again, now by OoT's setup.
- Built with the other session's hookshot/swim work (strings checked). Deployed with Skyrim closed: DLL
  c99a95c6..., json files, INI ClothOoT=1 / ClothExtraDamping=2 (DLL/INI .before-ootcloth). Not seen in game yet.
- 2026-11-26 22:4x compass fix: first run logged 'strip true, 360 false, frame false, window true' and the restyle stood down. Now only strip + window are required; 0/360 marks looked for beside the strip (Compass.Zero/ThreeSixty) and in it, else the camera heading; frame = compass children named *frame*; compass/strip children logged once. DLL backup .before-compassfix.

## 2026-11-26 23:05 - arrows fired by the plugin, straight; A stows; thinner chain; pull pose; hammer back; prompts; swim guard
User test: "hookshot pull animation link still stands still", "hookshot chain is way to thick", "arrow is delayed after
firing bow, arrow also follows skyrim physics id like it to follow oot", hammer upside down (photo: head on the ground,
pommel above the hands), "hud prompts for objects that were far off", "link would swim while above ground", "bow is
lingering in hand after pressing A".
- Bow: no Skyrim equip/draw any more. Projectile::Launch with the bow (in hand, else the shown/picked one) and its
  arrows, bow enchantment and poison, from Link's Weapon_R along his facing and OoT's aim pitch (or at the Z-target),
  70 ms after RT is let go (>= 0.63 s after the press); one Skyrim arrow removed. The velocity is held at 6500 u/s each
  frame until the arrow hits (no drop, as OoT's). Log "bow: arrow (...)".
- A: any press stows the bow and the hammer (the still-standing test missed the user's first press); A also comes from
  InputSink now (plugin.cpp), besides XInput.
- Hookshot: chain strip drawn at 35% of the segment's width (hook_chain.nif re-exported); pull 1000 u/s (INI); pull
  pose = the remake's Jump mid-air (body) + Pose_Hook on the spine, arms and hands (Jump baked into the anim bin).
- Hammer: "local_rotate" removed (identity, as the model notes said); the FK reading was wrong.
- Prompts: re-sent the frame Skyrim's crosshair pick changes (not only at 4 Hz); nameless activators/furniture skipped.
- Swimming: the surface must be within -60..+140 u of Link's feet to start/keep swimming steps; water more than 200 u
  above is ignored; interior cells without the HasWater flag have no water.
- Deployed (Skyrim closed): DLL md5 a6195c39..., backup .before-round5; hook_chain.nif, anim bin, model table, INI.

## 2026-11-26 23:55 - age switch pose fix (reader), hammer two hands + power hit + dust, nocked arrow, closed eyes, swim fall-through, shield lower
User test: arrow not shown in hand; hammer "not in both links hands" (photos); eyes should close when defeated; sword
icon should match the equipped weapon (not done: needs an icon pipeline, offered as its own task); shields a bit lower;
hammer swing no effects + should hit like a power attack; falling through the ground during hammer use; child model
not shown and controls/animations broken after switching ages.
- Age switch (tools/oot_pose.py): after a switch the remake leaves NaN in record padding columns 17-19 of Link's pose
  array; plausible() and check_live() rejected it, so the pose was never found again (child or adult) - the model
  stayed Skyrim-posed and OoT-driven animation stopped. Both now look only at the used columns. Live probe: the array
  was at 0x1052d2de60 (found in 1.0 s after the fix, in the state that failed for 20 min). Reader restarted.
- Swim fall-through (log 23:18:14): Link walked on ground at 10540 over water level 10500; the long cast missed the
  ground (500 u "deep"), he swam sunk in the bank, then stepping out measured from the lake bed and dropped. Now:
  LandNear (cast from just above Link down to the swim depth) means no swimming; leaving the water no longer moves the
  step's start to the bottom.
- Hammer: handle aimed each frame from Weapon_L toward Weapon_R (both hands on it; the stream has no hand IK); strike =
  EngineMeleeHit on every non-follower within HammerRadius + (HammerDamageMult-1) x weapon damage more + stagger 0.8;
  dust: small + medium + FXdartDustExplosion 0x33242 (sound), shake 0.55.
- Nocked arrow: the ammo NIF's "Arrow" node (quiver hidden), nock at Weapon_L, toward Weapon_R, while RT is held.
- Dead: Face_Blink frame 4 on the Eyelid_* bones (baked into the anim bin; face clip bones missing from it are written
  at bind pose).
- Shield on back 5 u lower (kShieldBackMount x 2.16 -> -2.84).
- Deployed (Skyrim closed): DLL md5 3b77cde1..., backup .before-round6; anim bin.

## 2026-11-27 00:40 - weapon icons on the HUD's X, bombs set down with A, Business Scrub seed hooks (for scrub_shop.inl)
- tools/make_weapon_icons.py: every WEAP model of Skyrim/Update/Dawnguard/HearthFires/Dragonborn + the installed
  Creation Club plugins (312 models), rendered from the game's own BSAs (meshes + diffuse textures; scabbard and blood
  shapes skipped), diagonal like OoT icons, transparent with a dark outline, into mod/textures/oot/items/
  weapon_icons.dds (4096^2) + SKSE/Plugins/OoTBridgeWeaponIcons.txt (model -> rect, "type" fallbacks: iron weapons,
  Dwarven crystal staff, Dawnguard crossbow). oot_hud.inl draws the equipped Skyrim weapon's icon on X (the melee
  weapon while OoT's bow borrowed the hand), else its type icon, else OoT's sword (no weapon).
- Bombs: A with a bomb in hand sets it down at Link's feet standing still, throws it moving; a bombchu is set down.
- Business Scrub seed (with the lock-on session's scrub_shop.inl): 25th grid cell (IsGet.Item_ScrubBusinessSeed,
  PouchData.Item_ScrubBusinessSeed.StockNum); choosing it writes Empty to OoT's RT and sets itemmenu::RtIsScrubSeed();
  RT then calls itemtools::g_openScrubShop. Count changes: itemmenu::RequestAddCount/AddCountAck over the RT request
  channel ("add <stock> <delta>"; reader ItemWatch._add_count, clamped to the bag owned: BombBag/Quiver/BulletBag/
  NutBag/StickBag Small/Medium/Large flags; bombchus 50, seeds 99; new count acked in `reserved`).
- Deployed (Skyrim closed): DLL md5 83603934..., backups .before-weaponicons/.before-scrubhooks; icon sheet + index,
  item menu sprites; reader restarted (25 items).

## 2026-11-26 23:xx Business Scrub shop in Skyrim (seed on RT)
User: "it would be my only way of refilling item counts in game, so i would like to implement it, the only thing is i
think it would cause issues on the OOT side, as it would bring me into the business menu".
- OoT never gets the seed on RT: the item menu (other session) writes Empty to OoT's RT and keeps the seed Skyrim-side
  (itemmenu::RtIsScrubSeed); RT then calls itemtools::g_openScrubShop = ootshop::Open (src/scrub_shop.inl).
- Shop: the dialogue window with the remake's own lines (romfs Mals/USen EventFlowMsg/Enemy_Event.msbt,
  Enemy_Scrub_Business_* - UTF-8 MSBT; tools/export_scrub_shop.py -> SKSE/Plugins/OoTBridgeScrubShop.json), goods as
  buttons: Deku Nuts x5 15, Deku Sticks x5 25, Deku Seeds x30 30, Bombs x10 50, Arrows x30 60, Bombchus x10 100, Red /
  Green Potion 40 (1998 prices: the remake keeps its in AI logic). Gold paid on delivery; bundles via
  itemmenu::RequestAddCount (reader "add <stock> <delta>", clamped to the bag), arrows also into Skyrim's ammo,
  potions = Skyrim health / magicka full. One seed used per visit with a purchase (queued after closing; one reader
  request at a time). OoT's pad held while open (hostFlags kWantsPad); HUD shows the seed on RT.
- Deployed with Skyrim closed (DLL .before-shop, shop json). Not tested in game.

## 2026-11-27 01:20 - the item menu's Thu'um page: Skyrim shouts and powers on RT
User: "could we expand the in game menu we made to add stuff like shouts and powers to that menu ... bound to the
tool slot. i feel it also strikes a good game balance like this".
- thuum_menu.inl (new, after dialogue_ui.inl): LB / RB in the item menu flips to a Thu'um page: the player's shouts
  with >= 1 unlocked word (pips = words unlocked; unlocked = form flag 0x10000, from Papyrus IsWordUnlocked in the exe:
  byte +0x12 & 1) and greater / lesser powers (actor base + race spell lists, added spells). A equips it in Skyrim's
  voice slot (EquipShout / EquipSpell with EQUP Voice 0x25BEE), empties OoT's RT (itemmenu::RequestEmptyRt) and keeps
  it on RT on the Skyrim side; RT down = ActionVoice 0x13008, up = ActionVoiceRelease 0x13457 (Skyrim's own charge,
  cooldown, once-a-day powers). An OoT item chosen, the scrub seed, or OoT changing RT takes it off.
- Icons "#shout" / "#power" drawn by make_item_menu.py (magic_tiles); labels title_thuum / hint_thuum / thuum_none;
  the items hint now says LB / RB. The HUD's RT shows the icon, dimmed while the voice recovers.
- Deployed (Skyrim closed): DLL md5 39a19161..., backup .before-thuum; item menu sprites. Not tested in game.

## 2026-11-27 00:xx The Business Scrub appears; OoT's aim camera and reticle
User: "i want the scrub to physically appear, also can we get oot bow camera and UI into skyrim when the bow is drawn".
- tools/export_scrub_nif.py: the remake's Model/Enemy_Scrub_Business.bfres through the other session's item route
  (export_item_nifs.py helpers; tolerant DAE read: some meshes carry no UVs; mouth-hole meshes left out: no colour
  map), arms turned 52 deg down about Arm_1_* by their skin weights (the model is in its T-pose) ->
  mod/meshes/oot/npc/scrub_business.nif + scrub_body/fur textures. Model 2.68 m tall (leaf top); drawn ScrubHeight 1.0 m.
- scrub_shop.inl: on the world scene root (the player's 3D culls everything but Link/Navi), ScrubDistance 1.6 m in
  front of Link, facing him; rises out of the ground over 0.35 s, bobs, sinks back over 0.3 s on closing.
- Aim camera (src/aim_camera.inl): the reader publishes OoT's camera offset from Link + forward yaw in
  GuestState.reserved[0..3] (float bits, NaN = unknown; layout unchanged; reader restart needed). OoT's camera within
  AimCameraRadius 1.2 m (horizontal) at 0.5-2.5 m up = aiming: Skyrim's camera eased (0.15 s) to the same spot through a
  ThirdPersonState::GetTranslation hook (vfunc 5), yaw from OoT's forward (FollowCamera), pitch as before; camera
  inside the head (< 0.3 m) hides Link's model. Reticle: the remake's BowPointer x4 + BowPointerTen with their shadows
  (hud.dds 640..768,128), drawn by oot_hud.inl. aimcam::CameraRay for item_tools' arrows (other session).
- Deployed with Skyrim closed: DLL b9f11c11..., scrub NIF/textures, hud.dds, INI AimCamera/AimCameraRadius/
  ScrubHeight/ScrubDistance (DLL/INI .before-aimcam). Not tested in game.

## 2026-11-27 02:10 - child Link's tools: slingshot, boomerang, Deku Stick, bombs; arrows at the aim reticle
User: "can you also get child links gear functioning in game too".
- Models (export_item_nifs.py): Weapon_Range_SlingShot (Weapon_R), Item_Boomerang (Weapon_L), Item_DekuStick
  (Weapon_L), Item_DekuSeed.Item_Shootable_DekuSeed (flight); model frame = joint frame as the adult tools. The export's
  stale-texture sweep now spares the hookshot chain's (export_hook_parts.py re-run).
- item_tools.inl: slingshot = out on RT, a seed 70 ms after release (>= 0.63 s after the press) when OoT has seeds;
  the seed flies 3200 u/s from Weapon_R toward the aim camera's reticle (aimcam::CameraRay) / Z-target / facing+pitch
  and hits the first actor (half a hit + stagger; neutral: engine hit). Boomerang = thrown on RT, homing on the
  Z-target, 1000 u out and back; stuns (not bosses/giants), small damage, brings a loose item back. Deku Stick = held
  like the hammer (owns OoT's swings); a swing landing = engine hit + as much again + stagger, then it breaks
  (RequestAddCount DekuStick -1). A / sword out / another RT item / event / follow off / 20 s put them away.
- item_models.inl: slingshot / boomerang / stick in child Link's hands; the boomerang spinning flat in flight and the
  seeds as world models; bombs and bombchus drawn for both ages. Arrows now aim at the reticle while the aim camera
  is up (from the bow hand to the camera ray's hit).
- Deployed (Skyrim closed): DLL md5 a8b564d6..., backup .before-childtools; NIFs, textures, model table; reader
  restarted (also needed for the lock-on session's aim camera).

## 2026-11-27 02:50 - OoT's item get on key / quest item pickups
User: "can we do the link discovery animation and song, whenever finding a key item? the one where he holds it up
above his head" - "key or quest item".
- item_get.inl (new, after thuum_menu.inl): TESContainerChangedEvent into the player while following queues; 250 ms
  later (item in the inventory) a key (KEYM) or a quest object plays once no Skyrim menu is open: the remake's Evt_Get
  (baked into the anim bin; held at its last frame, 4 s, soft in/out; adult only), the item's own Skyrim model over
  Link's raised hands (scaled to ~16 u radius), the fanfare BGM_ItemGet_Large (quest) / _Medium (key) converted by
  tools/make_item_get_sounds.py to mod/sound/oot/fanfare/*.wav (own BSSoundHandle, Windows PlaySound fallback). OoT's
  input is held meanwhile (hostFlags kWantsPad += itemget::WantsPad), so Link stands still. Child Link: fanfare + item.
- plugin.cpp: include, itemget::Tick after itemtools::Tick, hostFlags, itemmodels::PoseOverlays (hookshot pull + item
  get). Deployed (Skyrim closed): DLL md5 5e74b6be..., backup .before-itemget; anim bin, fanfares.

## 2026-11-27 03:20 - Link rides Skyrim horses
User: "link cannot ride skyrim horses". Mounted, follow mode paused like a chair and nothing steered (OoT has the pad).
Now (plugin.cpp RideTick, before the seated branch): OoT Link's facing turns the horse (its heading eased toward the
mapped facing, 0.06 rad per frame), his pace in OoT is the forward input (PlayerControls moveInputVec, 0.35..1),
>= 4.6 m/s for 1.2 s gallops (AACT ActionSprintStart 0x3B4A7, Stop 0x13219 below 3 m/s); A dismounts via the engine
function behind Papyrus Actor.Dismount (ID 37906 in 1.7.104, prologue checked). Mounting stays Skyrim's (A: Ride).
Deployed (Skyrim closed): DLL md5 in the deploy output, backup .before-ride. Not tested in game.

## 2026-11-27 03:50 - child model swap fix (reader), hammer right-hand IK, nocked arrow node, invisible activators
User test (screenshots): adult Link T-posing after switching to child; hammer not in both hands; no arrow on the
string; "Use - This should not be visible" prompt; the bow aim UI never showed (the lock-on session's aim camera:
reported to it - its hook loaded, never engaged).
- Child model: the reader's pose stream found child Link (log "brain's joint names DO NOT match (309)") but left adult
  names in slots 309..326; the host wants the slot after the list empty, so it never switched to the child model.
  ootbridge_reader.py now empties the slots past the skeleton. Reader restarted.
- Hammer: back to the joint frame, plus a two-bone IK (Arm_1_R / Arm_2_R, the arm's own bend plane) putting Weapon_R
  0.6 m up the handle (the remake's HandIK Player_GetUp_L_Hammer target, which the pose stream lacks).
- Nocked arrow: the ammo model's "Arrow" node is moved into a holder (culling the root's siblings showed nothing); logs
  "item models: nocked arrow from ...".
- FindInFront skips activators with no drawn geometry.
- Deployed (Skyrim closed): DLL md5 637e4176..., backup .before-round8.
- 2026-11-27 02:3x aim camera fix: user "you bow UI never showed up". Their 02:15-02:18 session: no aim-camera line
  after the hook; reader status 0x27 throughout (no ST_CAMERA_PITCH) and not one CameraWatch log line since the reader
  started at 01:29 (Longshot restarted ~02:05): the camera watcher was stuck on its own control-bridge connection, so
  no camera offset reached Skyrim. Reader: CameraWatch logs its connect and keeps the connection; watchdog in the
  publish loop closes it after 10 s without camera data (Link known, not loading; every 15 s at most) so the stuck call
  fails and it reconnects. Plugin logs "aim camera: OoT's camera data arriving/not arriving" and OoT's camera offset
  every 2 s while known. Reader restarted by the other session (tab c6); DLL deployed (.before-aimdiag).

## 2026-11-27 04:20 - arrow aim/visibility, nocked arrow model, bombs on A, hammer IK off, root pointers kept alive
User test: arrow not in hand and not visible in flight; hammer grip worse (screenshot); placing a bomb still not
working; Skyrim died right after switching to child Link (log: child model attached fine, then the log ends; no WER
entry or crash file - possibly a hang).
- Arrows: OoT's camera tilt is used as aim only while the aim camera is up (the third-person tilt sent the first shot
  0.52 rad down into the ground: an arrow lying at Link's feet in the screenshot); 4200 u/s.
- Nocked arrow: Skyrim's ammo model root is named "Arrow" (the lookup found the root, quiver and all); now the model
  with its "ArrowQuiver" branch hidden, and its single arrow lies along -Y (node turned half round): -Y toward the bow.
- Bombs: A always sets the bomb down (RT throws); "tools: A with N bomb(s) out" logged for diagnosis.
- Hammer: the right-arm IK off (INI HammerTwoHand=0 default) until a reference of OoT's own standing hold.
- Age switch safety: the world-model helpers held Link's model root as a raw pointer and detached from it after the
  model was rebuilt (a possible use-after-free at the age swap); they hold NiPointers now.
- Deployed (Skyrim closed): DLL md5 in the deploy output, backup .before-round9.

## 2026-11-27 04:50 - Ocarina on Skyrim's RT (for the lock-on session's ocarina.inl), hammer IK re-tuned
- Ocarina: catalog cell 26 "Ocarina" (skyrim_only: OoT's RT enum has none), Fairy Ocarina / upgrade Ocarina of Time;
  itemmenu::RtIsOcarina() (OoT's RT emptied), itemtools::g_openOcarina on RT, itemmenu::LearnedSongs() from
  IsGet.Item_Melody_* (reader -> items.h songsLo/Hi/songsValid in former padding; 12/12 flags found). Reader restarted.
- Hammer: the user's OoT reference (left hand by the pommel in front, right hand mid-handle by the hip, head low behind
  him): right-hand target 0.35 m up the handle, elbow toward a pole down and to Link's right (not the arm's own bend
  plane, which twisted it); HammerTwoHand back on by default.
- Deployed (Skyrim closed): DLL md5 40558dc5..., backup .before-ocarinahooks; item menu sprites.

## 2026-11-27 03:xx The ocarina in Skyrim (songs and their effects)
User: "start working on the songs, but with the sun song when the time of day changes make sure it activate it via the
wait function and a blackscreen or perferably your own cutscene"; "the cutscene can be as simple as panning up to the
sky, it also wont need to play indoors". Song set = the 2026-11-21 pre-passthrough plan (chat 16dccf84...).
- OoT never plays it: the other session's grid cell "Ocarina" (skyrim_only; Fairy / Ocarina of Time icon by
  IsGet.Item_Ocarina_*), itemmenu::RtIsOcarina (OoT's RT -> Empty), itemtools::g_openOcarina, itemmenu::LearnedSongs
  (IsGet.Item_Melody_* bits, reader items.h songsLo/Hi/Valid from pad0).
- tools/export_ocarina.py: romfs Sound/Resource/Ocarina.bars holds only prefetch heads; the full sounds are the Stream
  BWAVs of the same names -> Data/Sound/oot/ocarina: notes Ocarina_D/F/A/B/HighD (trimmed to 0.75 s, faded; the game
  holds them), the 12 songs (5-21 s), ui_open/close/success/error, storm. --data: OoTBridgeOcarina.json (titles and
  captions from LayoutMsg/Ocarina_00.msbt, note sequences, effects, warp map markers) + textures/oot/hud/ocarina.dds
  (OcarinaBgLarge parchment, melody frame + 13 OcarinaMelodyIcon crests, note head, A glyph, C arrow, success ring).
- src/ocarina.inl: notes A (A) / right stick or d-pad v > < ^ (C buttons), B away; OoT's pad held (hostFlags). A song
  = last notes equal its notes and learned; crest/title/caption + melody, then the effect: Lullaby = Skyrim's Calm on
  hostile actors (2500 u), Epona = lastRiddenMount MoveTo beside Link (child: Calm on animals), Saria = Clairvoyance,
  Time = g_ageToggle (source "song"), Storms = ForceWeather (rainy with thunder / pleasant if raining), warps = MoveTo
  the named map marker (Tamriel persistent cell) behind a white fade, refused in combat. Sun's Song: target dusk 18:00
  (day) or dawn 6:00 (night), whole hours; outdoors the camera pans up to the sky (FollowCamera look override), then
  Skyrim's own wait: SleepWaitMenu::ToggleOpenMenu(false), its movie hidden, fxDelegate->Callback(movie, "OK", hours)
  (the menu's own GameDelegate "OK", read from interface/sleepwaitmenu.swf), the sky turns while time passes, pan
  down; indoors just the wait; nearby undead staggered. Drawn through a new last overlay slot (g_drawOcarina).
- Cloth hardening (child-switch crash report, cause not proven in the cloth: data indices all in range, offline child
  sim clean): bones written only when finite with det 0.5-1.5, 10 settle frames after a model swap, "cloth: first
  step: <piece>" logged once per load.
- Deployed with Skyrim closed: DLL ddb3f346..., 22 sounds, json, ocarina.dds (DLL .before-ocarina). Not tested in game.

## 2026-11-27 03:4x Safe field: every entrance back (black screen walking in from the Market)
User (after updating Longshot to v3.2.0; saves outside Hyrule Field): "when i try to enter hyrule field now my game gets
a blackscreen". Longshot log: Market_Adult -> HyruleField_Adult loaded, then nothing. Not the update: the safe field
only ever had the teleport's entrance (FrontOfLostWoodBridge) restored; walking in from the Market arrives through
HyruleField_FrontOfMarket, whose entrance actor blank mode had removed, so Dm_SY_BancChangeArrive never ended
(same as 2026-11-23). restore_field_entrance.py --all [--child]: every FieldAndDungeonEntranceEventRequestActor back,
each moved with its DestinationAnchors by (safe spot - its own start point), no AI group, no preload anchor, trigger
areas still gone (no exits). Adult 9/9; child 7/9 (LakeHylia_FromGerudoValley and ZoraLakeHylia_FromZoraDomain link
to actors blank mode removed: left out). Installed (backups work/safefield_backup/*.before-allentrances.zs).
Longshot v3.2.0 itself: control settings intact, "mods: OoTBridge Safe Field: 923 RomFS files" loaded.

## 2026-11-27 — Z-target arrows: OoT's white trim
- User: "can you add a white trim along the arrows of the ztargetting feature, it will make it look closer to oot".
- tools/make_lockon_arrow.py also writes textures\oot\hud\lockon_arrow_trim.dds: a white band along the triangle's
  edges (0.012-0.075 in from the edge) with a hairline dark rim outside it. hearts_hud.inl (claimed from the lock-on
  session) loads it next to lockon_arrow.dds and draws it untinted over each tinted arrow (same pos/rotation/scale), so
  LockArrowColor still colours the fill only. Missing file = arrows without the trim.
- Deployed with Skyrim closed: DLL A067CC04... (backup .before-arrowtrim), both arrow DDS. Not seen in game yet.

## 2026-11-27 — Nocked arrow invisible (fade root); boots follow OoT; Iron Boots walk the lake bed
- User: arrow "still not showing in links hand ... includes base skyrim arrows" (log: the nocked arrow WAS attached).
  Cause found: Skyrim's ammo NIF root is a BSFadeNode; attached outside the fade manager its fade stays 0 = drawn
  fully transparent (the OoT NIFs have NiNode roots and always showed). itemmodels::LoadSkyrimModelCopy moves the
  children under a plain NiNode; used for the nocked arrow and the item-get held item (same problem).
- The shot arrow "doesnt show when shot": not explained by the log (3 launches, pitch 0). Each shot now logs, 0.15 s
  on, how far it flew, whether its 3D is loaded/culled, its scale and impacts ("bow: arrow after N ms: ...").
- User: "boot effects still arent working ... iron boots should let me walk at the bottom of bodies of water ... when
  i hit down on the dpad it should play the required effect like in oot". The plugin only knew boots from RT presses.
  Found in OoT's GameData: Bool PlayerStatus.IsActiveBoot (special boots on) + String64 PlayerStatus.EquipBoot (#18
  of 54, "Armor_Adult_HoverBoot"; String64 records: tag 0x84C40C58, 264 bytes, value string at +0x74, copy +0xC4,
  probed read-only live). The reader publishes ItemsBlock::boots/bootsValid (the last two pad bytes; layout same);
  item_tools follows it (D-pad down, RT, OoT's menu), plays Skyrim's ITMGenericArmorUpSD (0x3E609) when boots go on.
  RT toggling stays only as the fallback while the reader doesn't publish boots.
- Iron Boots (swim_core.inl): in deep water Link stops swimming and sinks (260 u/s) to the bottom, then walks it
  (steps follow the bed; rise > 45 u or a wall at +50/+100 = CheckStep/mantle as on land). Boots off under water: he
  floats up (220 u/s) and swims at the surface.
- Deployed with Skyrim closed: DLL 2091FE76... (backup .before-boots; includes the lock-on session's in-progress
  potions). The reader needs a restart for the boots. Not tested in game.
- item_tools.inl: itemtools::g_skyrimRt hook (onRt/use/clear) for the lock-on session's Skyrim-side potions on RT.

## 2026-11-27 ~04:00 - Adult tunic and cap textures from the user's Longshot texture mods
- User: "apply the textures from the mod "Link Overhaul_Clothing Retexture" to links tunic, and only the cap textures
  from "Link Overhaul_Adult"". Both are Longshot (OoT remake) mods in <OoT>/mods. Child Link already had the
  retexture's tiles (2026-11-25).
- Clothing Retexture: new Angin_Tile_A_* cloth tiles (darker, finer weave): the adult tunic's albedo and roughness.
- Link Overhaul_Adult: a new Player_Adult model plus Mt_Angin AO/Nrm. Its Hood_B (tunic+cap) is the stock mesh below
  the cap (2084 identical vertices); the cap is re-meshed (same shape, median 4 mm / max 3 cm apart) with new UVs
  (embroidery gone, brim strip merged into the cap island), so its maps don't fit our mesh. New
  tools/bake_overhaul_cap.py bakes the cap part onto the stock UVs: per stock cap texel, the closest same-facing point
  on the overhaul's Hood_B gives its UV; AO copied, normal re-expressed in the stock tangent frame (interpolated vertex
  normals), 4 px gutter. Outside the cap, the stock maps. Mesh, skinning and cloth are unchanged; the overhaul's face,
  hair and other parts are not used.
- work/overhaul/extract.py decompresses the mods; Switch Toolbox exports into work/overhaul/ (stock exports untouched).
  convert_textures.py on work/overhaul/adult_src; only Mt_Angin_d/_n.dds differ (the rest byte-identical).
- Installed into mod/textures/oot/link/adult and OoT Link (test) (backups work/overhaul/backup_stock, *.before-overhaul).
  Not checked in game.

## 2026-11-27 ~04:40 - Item menu: compact, plus Skyrim health and magicka potions
- User: "making that ui menu for gear we made a bit smaller and more compact", "add skyrim health and magicka potions
  to that menu". item_menu.inl, thuum_menu.inl and make_item_menu.py were claimed from the other session and released.
- Size: cells 10% -> 6.8% of the screen height, gap 0.07 cell, margins 0.32/0.72/0.95 cell, text x0.8 (shared
  constants kCell... used by the Thu'um page too). Panel about 2/3 of its old width and height.
- Potions: two cells after OoT's grid, OoT's Red Potion (health) / Green Potion (magicka) bottles with the number
  carried (inventory every 0.5 s). A puts them on RT Skyrim-side only (OoT's RT emptied, like the Ocarina). RT drinks
  through item_tools' g_skyrimRt hook (set from ocarina.inl): the weakest restore potion that covers what's missing,
  else the strongest (ActorEquipManager::EquipObject, as Skyrim's favourites do). Restore = beneficial ValueModifier
  on Health/Magicka without the Recover flag; food and poisons excluded. None left: HUD message. Choosing an OoT
  item, the Ocarina, the seed or a shout clears it. The OoT HUD shows the bottle and count on RT.
- Labels #potion_health / #potion_magicka / #no_potions in text.dds.
- Deployed with Skyrim closed: DLL md5 2091fe76... (backup .before-potions), icons.dds, text.dds,
  OoTBridgeItemMenu.txt. Not tested in game.

## 2026-11-27 ~05:00 - child crash guard, arrows really visible, crosshair, hammer hold pose, overhaul textures, seeds
User test (3 screenshots): child swap still crashes; arrows still invisible; Skyrim crosshair over the bow UI; hammer
position still wrong (head in front); Link's mod textures not showing; then: "business scrub doesnt work", "deku seeds
should have there own custom effect that staggers enemies".
- Child crash: the log again ends one frame after "OoT model attached: 309 joints" (the cloth only settles then, per
  the other session). No crash report: CrashLogger is DISABLED in the MO2 profile (-CrashLogger 59818). Guard added in
  ApplyLinkPose: a joint with a non-finite / >1e4 value keeps its bind (one warn per joint). Not confirmed as the cause.
- Nocked arrow: the fade-node theory was wrong (Skyrim gear with fade roots shows). The difference: MakeGearCopy clears
  the "skinned" shader flag on unskinned pieces (vanilla ground models carry it and then draw nowhere). The nocked
  arrow and the item-get item now load through MakeGearCopy (+ plain root). SteelArrow.nif checked with nifly: root
  "Arrow" > ArrowQuiver (Arrow1-5, ArrowQuiver:0) + "Arrow:0" (the single arrow): the quiver cull is right.
- Arrow in flight: the log shows Skyrim's projectile 3D loaded, not culled, on its path (620 u ahead after 0.165 s,
  hand height) - yet unseen. Our own copy of the ammo model is now drawn on every arrow in flight (UpdateFlyingArrows).
- Crosshair: Skyrim's HUD crosshair clips (_root.HUDMovieBaseInstance.Crosshair / CrosshairInstance / CrosshairAlert)
  go to alpha 0 while aimcam::Aiming() (as the reticle), via an SKSE UI task.
- Hammer: FK of the remake's anims (scratchpad hammer_pose.py): in Wait_Hammer Weapon_L's +Z points back and down
  (head low behind Link = the user's OoT reference); in plain Wait it points forward and out to the right = today's
  screenshots. OoT's pose is plain Wait between swings while Skyrim keeps the hammer out. Now the remake's Wait_Hammer
  (frame 0, baked into OoTBridgeLinkAnims.bin from work/link_hammer_anims.json) is laid over the upper body while the
  hammer is held and no swing is under way (HammerDelayMs + 0.7 s after one), blended in over 0.25 s; the right-hand IK
  runs after it.
- Textures: the overhaul tunic/cap (Mt_Angin_d/_n, built 03:59) had gone into "OoT Link (test)", which is disabled in
  MO2; copied into "OoT Bridge (test)" (old files kept as *.before-overhaul). Child textures were already current.
- Business Scrub: nothing in this run's log; the reader's last snapshot had 1 Scrub Seed, owned and usable; shop files
  deployed. Needs the user's description of what fails.
- Deku Seeds: a hit now bursts (FXdartDustExplosion with its impact sound) where it strikes, and staggers along the
  shot (staggerDirection from the seed's path, magnitude 0.6; 0.15 for bosses and giants); walls: the same burst.
- Deployed with Skyrim closed: DLL 60717D08... (.before-round10), OoTBridgeLinkAnims.bin (.before-hammerhold).
