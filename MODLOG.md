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

## 2026-11-27 - Business Scrub shop didn't open (RT flag race); itemmodels::DropAll
- User: the shop "doesn't open". Cause: choosing the seed sets itemmenu::g_rtScrubSeed and asks the reader to empty
  OoT's RT, but the reader's snapshot still shows the old RT item for up to ~0.25 s; item_tools cleared every
  Skyrim-side RT choice whenever OoT's RT "held a real item", so the seed was dropped on the next frame. Same race for
  the Ocarina, the Thu'um and the lock-on session's potions (g_skyrimRt). Now cleared only when OoT's RT CHANGES to a
  real item (logged).
- itemmodels::DropAll() (+ itemget::DropHeld): detaches everything the item code hangs on Link, for the other
  session's age-swap rework (fade out, drop attachments, swap, fade in).
- Deployed with Skyrim closed: DLL 0C5D78D9... (.before-scrubfix). Not tested in game.

## 2026-11-27 ~05:30 - Age switch as a black transition with a full model reset (child switch crash)
- User asked whether a black transition with a full reset would help the child switch crash; yes. The crash log ended
  in the frame after "OoT model attached" (cloth loaded but idle in its 10 settle frames): the old model was freed and
  the new one built, posed, geared and its item pieces re-homed in one frame.
- plugin.cpp LinkModelFrame, AgeSwap stages: 1 fade to black over 0.25 s with the old model frozen (it can't take the
  other age's pose); 2 itemmodels::DropAll() (other session's, new) + ClearGearRiders, old root detached but held in
  a graveyard for 90 frames (no freed memory while anything could still touch it), no Link model for >= 8 frames and
  until OoT's new pose is live (4 s cap); 3 new model built and posed by OoT, no gear for 12 frames (cloth settles);
  4 gear back, fade in over 0.35 s. 8 s watchdog, and the player's 3D going (load screen) ends it. No model shown at
  the switch: no fade, the next build is for the new age. Log lines "age switch: ...".
- hearts_hud.inl: g_screenBlack drawn last in the Present pass (1x1 white texture tinted black), over every overlay.
- The other session's ApplyLinkPose NaN/huge-value guard is kept.
- Deployed with Skyrim closed: DLL md5 480ff0a4... (backup .before-ageswap); includes the other session's DropAll and
  scrub fix as on disk. Not tested in game.

## 2026-11-27 - Link's sneak (R3); Skyrim's hit grunts stopped
- User: "can we work on some type of sneak function for link"; choices: R3 toggle, a low crouch, Skyrim stealth +
  slower movement + quiet footsteps. The remake has no sneak/crouch clip (searched Player_Adult_*_Animation names).
- New src/sneak.inl: R3 from XInput (Skyrim's sneak input is refused while OoT has the pad) toggles while following,
  not while the item menu / ocarina / scrub shop / item get / a Skyrim menu has the pad; swimming, riding, seated,
  follow off and death end it. Skyrim's real sneak via ActionSneak (AACT 0x13007), else the actor state bit + graph
  SneakStart/SneakStop; only a sneak we started is kept in step. Follow steps x0.5 (plugin.cpp), Link's voice x0.35
  (link_voices.inl). Crouch after the live pose (itemmodels::Update, before the hammer's arm IK): Skl_Root down 27%
  of the leg length, two-bone IK of Leg_1/Leg_2/Ankle back onto the feet (knees forward, feet kept), Spine_1 leaned
  18 degrees forward, the head back up; blended over 0.2 s.
- User: "when taking damage, link still has base skyrim voicelines and not his own". The silent voice type swap was
  active (log), so the grunts don't come from the base's voice type. Now the player's high process soundHandles[2]
  (its spoken dialogue) are stopped while following, except 4 s after a Thu'um on RT; each stop is logged.
- Deployed with Skyrim closed: DLL CC453F4B... (.before-sneak). Not tested in game.

## 2026-11-28 ~00:05 - Crash on load as child Link: a crash reporter in the DLL
- User: "skyrim instantly crashed on load" (twice, 23:53 and 00:00). Both logs: OoT Link is a child, the child model
  attaches ("pose: joint 308 (Weapon_Root) has a non-finite or huge value; kept at its bind"), the cloth's first step
  runs, then the log ends 0.9-1.7 s later. The same child crash as the age switch's, now on load. No Windows error
  report, CrashLogger still disabled in MO2.
- New src/crash_report.inl: a first-in-line vectored exception handler (installed in SKSEPluginLoad) logs a real fault
  (access violation etc., max 6) into OoTBridgeSkyrim.log: "CRASH: ..." with the address as module+offset, registers,
  the unwound call stack, and this DLL's addresses found on the stack. It never handles the fault.
- The Release build now has a PDB (CMake /Zi + /DEBUG:FULL). The DLL's debug record names "%%%OoTBridgeSkyrim.pdb%%%"
  (the existing /PDBALTPATH:%_PDB% comes out escaped), so tools/symbolize_crash.py loads the PDB by name (Windows SDK
  dbghelp): `python -I tools/symbolize_crash.py [log] [dll]`. The deployed build's DLL+PDB are kept in
  work/crash_builds/78FE378AE4F65386C13E19C969DAC3CF/.
- Deployed with Skyrim closed: DLL 78FE378A... (backup .before-crashreport). No behaviour change otherwise.

## 2026-11-28 ~00:10 - Child model: every shape in one skin partition (suspected cause of the child crash)
- User: "i think there is still issues with the child link model thats why its crashing". History agrees: the child
  model has never stayed up in game - each time it attached (age switch 11-27, load 11-28 x2) Skyrim died within
  ~2 s, and until 11-27 03:50 it never got shown at all.
- The one structural difference from the (working) adult NIF, read straight from the NiSkinPartition blocks: two child
  shapes were skinned to more than 80 bones, so nifly had split their skin into 2 partitions sharing vertices -
  Link_Cloth_Head_Band 82 bones -> 78+25 (3508 partition verts for 3465), Link_Skin_Skin_Body 83 -> 80+14. Every
  adult shape is one partition (max 77 bones). Not proven to be the crash (no crash report from a child run yet).
- tools/export_oot_skeleton_nif.py: MAX_BONES = 77; a geometry over it is written as several shapes
  (split_by_bones: triangles in order of their strongest bone, cut when the union passes 77; vertices on a cut copied
  with the same weights, so no seam). Child re-exported (--source 1998, as deployed): Head_Band 77 + Head_Band_2 66,
  Skin_Body 77 + Skin_Body_2 18; all 23 shapes one partition. Joint list / skeleton json byte-identical. The plugin
  names no child shape (only "Link_Boots_" for the adult). Adult not re-exported (unchanged by the rule).
- Deployed into OoT Bridge (test) while Skyrim ran as adult Link (the child NIF wasn't loaded yet; a loose mesh, not
  locked): linkchild_oot.nif md5 40c86710... (backup .before-onepartition; old mod/ files in
  work/child_nif_backup_20261128). Not tested in game.
- Seen in the 00:01 run: sneak on R3 works; turning it off, ActionSneak is refused and the direct state set takes over.

## 2026-11-28 ~01:00 - Round 12: sneak toggle, crosshair, hammer arm, nocked arrow, Iron/Hover Boots
User (00:01 run): "sneak doesnt work, links sneak pose looks really bad and pressing R3 again doesnt disable sneak";
"all of the previous bugs ... are still there"; "the hammer position still has links arm twisted, no arrows are showing
when drawn, iron boots dont equip and the hover boots snap link back"; "link mod textures are still not being applied".
Also asked (queued, not started): the ocarina on the D-pad with the remake's own controls instead of the item menu.
- Sneak: our R3 toggle fired both ways (log), but Skyrim's sneak never ended: ActionSneak was refused for every "off"
  and the state bit set by hand was put back. Now R3 presses Skyrim's own Sneak through PlayerControls::sneakHandler
  (ButtonEvent "Sneak", the path L3 takes), up to 3 tries, then ActionSneak, then it gives up and Link follows Skyrim's
  state; a change Skyrim makes itself (L3...) is followed while following. (The 00:02:42 "pad button down 0x40 Sneak"
  was L3, not R3.) Crouch: hips 0.14 of the leg length (was 0.27), lean 0.22 rad (was 0.32), head fully level. The
  remake has no crouch walk to use instead: Move_Walk_GrassLow / ShieldGuard hips only 3-5 cm under Wait (FK).
- Crosshair: hidden whenever following (it was tied to aimcam::Aiming(), which never engaged that run); logs which of
  the three HUD clips exist ("crosshair: ... clips found").
- Hammer: FK of the remake's Wait_Hammer f0: Weapon_R sits on the handle 0.61 m along Weapon_L's -Z. The right-arm IK
  pulled it 0.35 m along +Z (the far side), twisting the arm. INI HammerTwoHand now defaults off (the Wait_Hammer hold
  overlay already has both hands on it); its target corrected to -0.61 m if turned on.
- Nocked arrow: now rides Weapon_L (as Skyrim's gear rides Link's joints, which shows) at 1/joint scale, instead of
  hanging under Link's root. LogModelState logs the first builds' position, distance from the hand, world scale,
  shapes/hidden and drawn radius (nocked and in flight) for the next round.
- Iron Boots: log: our item menu put HeavyBoot on RT (reader writes the RT Enum), but OoT puts on the boots its
  PlayerStatus.EquipBoot names - still "Armor_Adult_HoverBoot" - so RT put Hover Boots on, in OoT too. The reader now
  writes EquipBoot (String64 value +0x74 and copy +0xC4; record = 3 strings with pointer + capacity 0x40, no length
  field, probed read-only) when the menu puts boots on RT, once the special boots are off; read back, logged.
- Hover Boots: after their second over a gap Link was put back on the ledge, again and again while OoT Link walked on.
  Now he drops to the ground below (GroundBelow, 6000 u cast) as in OoT; back on the ledge only over the void.
- Textures: the NIF uses textures\oot\link\adult\Mt_*.dds; only OoT Bridge (test) ships them (no override, no BSA);
  Mt_Angin_d/_n are the overhaul's (cap + lower tunic, finer weave). The Clothing Retexture only changes the cloth tile
  (Mt_Angin's albedo); the tunic body (Mt_Vest) is stock in both mods; the Link Overhaul_Adult model's face/hair/etc.
  were left out at the user's request (cap only). Asked the user what still looks stock.
- Deployed with Skyrim closed: DLL 4DA6DD86... (backup .before-round12; DLL+PDB in work/crash_builds/4DA6DD86...).
  Reader restarted (terminal tab c9). Child model (one partition per shape) from the previous entry is also live.
  Nothing tested in game.

## 2026-11-28 ~01:30 - Adult Link wears the Link Overhaul_Adult clothing meshes
- User: the tunic body still looks stock. Findings: the tunic body is Hood_A (Mt_Vest), which neither Longshot mod
  retextures; the remake's Mt_Vest doesn't sample the cloth tile at all (new tools/bfres2dae/MatDump.cs dumps a bfres
  material's textures, sampler assigns, options and params: MatDump.exe <root> <model.bfres> [regex]). Mt_Angin samples
  Angin_Tile_A on UV set 1 with ns_tex_mtx0 scale 9 x 10 (we map the tile once on UV0 - noted, not changed). What the
  user sees in the remake: "Link Overhaul_Adult" re-meshes the clothing - Hood_A 8174 verts (stock 11062), Hood_B
  3966 (3449), Angin_Shirt_Rope 297 (3788), Belt_Pattrn 3975 (5406), and drops Hood_Angin_Parts (the hem fringe) and
  Feather; it ships no tunic texture, so its meshes carry the stock Mt_Vest on new UVs. Same skeleton (inv-bind err
  <= 2e-7).
- tools/export_oot_skeleton_nif.py: env OOTR_CLOTHING_DAE = another export; its Mt_Vest / Mt_Angin / Mt_Angin_Acs /
  Mt_Leater_Upper geometries replace the stock ones, stock Mt_Angin_Acs_AlphaMask and Mt_Feather left out. Face, hair,
  eyes, hands, boots stay stock (the user had asked for the overhaul's cap only).
    OOTR_CLOTHING_DAE=work/overhaul/exported/Player_Adult.Player_Adult/Player_Adult.dae python -I tools/export_oot_skeleton_nif.py
- Mt_Angin_d/_n re-converted from the overhaul's own Mt_Angin AO/Nrm (its UV layout) + the Clothing Retexture tile
  (the deployed pair was the cap bake onto the stock layout, which doesn't fit the overhaul's Hood_B).
- New tools/render_link_preview.py (orthographic textured bind-pose render, front + back): renders kept in
  work/overhaul/renders (stock vs overhaul clothing): plain cap without the gold embroidery, no hem fringe.
- Deployed with Skyrim closed: linkadult_oot.nif md5 f686a57c..., Mt_Angin_d 511ebe83... (+ _n) into OoT Bridge (test)
  and mod/ (backups *.before-clothing; old mod/ files in work/overhaul/backup_before_clothing). Not seen in game.

## 2026-11-28 ~02:00 - Round 13: child Link (no crash now), arrows, hammer grip, swim depth, boomerang aim
User (00:29-01:00 run + screenshot): child Link loads and plays (the one-partition child NIF fixed the crash). Iron
Boots equip and sink (log 00:37). Crosshair clips found and hidden. Reported: child hair looks bad; child can't raise
the shield; child body stretches in mantle clips; boomerang has no aim; child sheathing has a delay; hammer still not in
both hands; swimming near the bottom he walks under water; two-handed weapons should use Biggoron Sword animations;
arrows still not in Link's hand.
- Arrows: the new diagnostic said "6 shapes (6 hidden)": SteelArrow.nif = root "Arrow" > ArrowQuiver (5 arrows +
  quiver) + Arrow:0 (the single arrow, a shape right under the root). LoadSkyrimModelCopy's fade-root swap detached
  children by index while the child count shrank, so it stopped after ArrowQuiver: Arrow:0 never came along. Children
  are now collected first, then moved (also the item-get model).
- Child mantle/swim stretch: the climb/swim clips are adult Link's; their bone offsets were set on child Link. For him
  only the rotations, his own bone lengths, Skl_Root scaled by kChildClipScale 0.645 (0.584/0.906 m hips).
- Child sheathing: the reader's sword check (shield-hand finger grip) was adult-only, so his weapon went away on the
  plugin's 10 s timer. The adult reference equals the remake's adult Wait_Sword_Shield frame 0 exactly (0.0 deg), so
  work/bridge/shield_grip_R_child.json = Player_Child Wait_Sword_Shield f0 (47-51 deg off in plain Wait); the reader
  picks the file by skeleton. Child animation archives decompressed to extracted/Model/Player_Child_0*_Animation.
- Child shield: nothing in the plugin used the reader's kGuard; adult's raised shield is OoT's own pose. Child now gets
  the remake's child Guard_Crouch (baked as Child_Guard_Crouch) while R is held with a Skyrim shield equipped (OoT's own
  child shows nothing without a shield in OoT).
- bake_link_anims.py: child clips (work/link_child_anims.json: Guard_Crouch, Boomerang_Charge_ShieldGuard) written as
  "Child_<name>" (child bind for bones without a track; applied with their own offsets); a bone a clip has no track
  for gets scale -1 and the overlays leave it alone (348 bones, 16 clips, 10.6 MB).
- Boomerang aim: RT held = ready (the aim view, as the bow/slingshot/hookshot; aimcam "ranged" includes Boomerang), let
  go = thrown at the reticle (AimDirection); a tap still throws at the Z-target / ahead. Child holds it in the remake's
  Boomerang_Charge (upper body) while aiming.
- Hammer: the model notes say the remake's HandIK puts Weapon_R 0.6 m up the handle (+Z); the raw Wait_Hammer leaves it
  at z -0.61 (off the end), so last round's FK target was wrong. GripRightHand: wrist at Weapon_L + (0.07, -0.07, 0.66)
  m, the wrist turned as in Wait_Hammer (grip axis along the handle), elbow down and out; INI HammerTwoHand on again.
- Swim depth: was 80/62 units for both ages (he stood up 0.89 m deep, child entirely under). Now 70/50 (1.0 m / 0.71 m,
  waist) for adult, x0.645 for child (swim::SwimEnter/SwimLeave).
- Child hair: the remake's child hair names Alb/Nrm/AO textures that aren't in romfs (only the Gn0 ramp and Gn3 mask);
  converted to one flat colour it read as yellow plastic. New tools/make_child_hair.py draws strands along V (root at
  V 0, tip at V 1 - found with stripe/gradient renders), darker roots, paler tips, per-strand variation, Gn3 alpha, and a
  strand-ridge normal (gloss in alpha). Renderer: tools/render_link_preview.py RENDER_HAIR=1. New tools/bfres2dae/
  MatDump.cs also lists a bfres's embedded files.
- Not done: Biggoron Sword animations for Skyrim two-handers - needs OoT's PlayerStatus.EquipWeapon probed live (OoT was
  closed) and a check that OoT re-equips on a change; a write could land in the user's OoT save.
- Not done (asked, user moved on): the D-pad ocarina played by OoT itself.
- Deployed with Skyrim closed: DLL 5E3FA5C8... (.before-round13; DLL+PDB in work/crash_builds), OoTBridgeLinkAnims.bin
  e7e686a0... (.before-childclips), child Mt_Hairs_d/_n (.before-hair). Reader restarted (tab c10). Not tested in game.

## 2026-11-28 ~02:30 - Child hair from the adult's real strands; preview renderer cuts out alpha
- User: the child eyebrows looked messed up in the hair render; "do it the same quality as you did with the adult link
  model". The eyebrows were the renderer's fault: it drew cut-out texels (black RGB) instead of alpha-testing them.
  tools/render_link_preview.py now cuts out per pixel at each shape's NiAlphaProperty threshold (as Skyrim does),
  samples bilinearly, and frames the head with RENDER_HEAD=1 (RENDER_SIZE sets the size). With that the child brows
  render blond, like the adult's. The child Mt_Eyebrow texture was unchanged.
- Child hair: the remake has no child strand texture (Gn3 is only a rounded card mask, all four channels equal; the
  colour comes from the Gn0 ramp in its shader). tools/make_child_hair.py now lays the adult hair's own strands
  (Mt_Hairs_Player_Adult_Alb, dense atlas strips cols 16-113 and 545-637, root at top like the child's V 0) onto the
  child cards' 7 U strips (clustered from linkchild_oot.nif: 663 cards), some mirrored, recoloured to child blond
  (adult light/dark detail x a root->tip gold gradient), alpha x1.5 along the lock easing to x1 at the tips, colour
  bled into the cut-out. Normal = the adult's converted Mt_Hairs_n, same strips. 1024x1024 DXT5.
  A filled root was tried and dropped: no help to the flat-topped shapes above the parting, which are card geometry
  poking through the hat in bind pose (same place in the old render, V ~0.2).
- Render: work/overhaul/renders/child_hair_compare.png (adult / child before / child now).
- Deployed (loose textures, Skyrim closed): child Mt_Hairs_d E3F9134E / _n 807FA21D (.before-hair2). Not seen in game.

## 2026-11-28 ~02:45 - Child hair and eyebrows in adult Link's colour
- User: "why is the hair color different from adult link? can you make it match". The child version recoloured the
  adult strands to a brighter gold gradient, and convert_textures tints the child brows from the child Gn0 ramp.
  tools/make_child_hair.py now keeps the adult strands' own colour (the adult's converted Mt_Hairs_d equals the source
  Alb, no tint/AO) and copies the adult's converted Mt_Eyebrow_d/_n to the child (both ages use the identical
  Eyebrow_CmnTex_Chara files). Render: work/overhaul/renders/child_hair_colour_match.png.
- Deployed (Skyrim closed): child Mt_Hairs_d 836FE0F3, _n 807FA21D (unchanged), Mt_Eyebrow_d 2BED6629, _n C5A41D0F
  (.before-colour). Not seen in game.

## 2026-11-28 ~03:15 - Hookshot pull plays the remake's hookshot clips; thinner chain
- User: "port over the animation link does when hes being pulled by the hookshot and attach it to skyrims hookshot",
  then "i wanted the chain thinner not thicker".
- No clip in the remake is named for the pull (all of Player_Adult_*_Animation's names searched: pull/fly/wire/shot/
  hang/reel/claw...; only Movable_Pull = pushing blocks). Its hookshot set does have Wall_Hit_Hook (54 f: legs braced
  forward, hookshot arm up, then dropping to standing - FK stick figures) and Cliff_Climb_Ed_Hook (60 f, Root up
  1.93 m, forward 0.41 m). Baked both (tools/bake_link_anims.py CLIPS; 18 clips).
- itemtools::PullAnim (item_tools.inl) replaces PullPoseWeight; item_models.inl PoseOverlay plays it full body:
  flying in = Wall_Hit_Hook f0 (was the remake's Jump body under Pose_Hook's arm); a plain pull ends with
  Wall_Hit_Hook f40-53 as he lands (tail, fading); hooked high, nothing above = he hangs kPullHang 0.6 s on the wall
  (the clip's brace), then falls with the clip running, its end on landing; a ledge above = Cliff_Climb_Ed_Hook f7-45
  over the climb (now 0.9 s, was 0.45 s), its Root height dropped (PullTick moves him), then f45-59 on top.
  Logs "item models: hookshot pull clips ready" and "hookshot pull clip <name> from <t> s".
- Chain: tools/export_hook_parts.py CHAIN_THICKNESS 0.35 -> 0.25 (hook_chain.nif 0.059 m across).
- Deployed (Skyrim closed): DLL 2927AF88 (.before-hookpull; DLL+PDB in work/crash_builds), OoTBridgeLinkAnims.bin
  1D18492F, meshes/oot/items/hook_chain.nif BD2DE1F6 (both .before-hookpull). Model table unchanged. Not tested.

## 2026-11-28 - OoT's magic: costs from the meter, no regen, Nayru's Love, Farore's Wind
- User: "magic meter is not being drained when using spells in game, could you also make the power function like how
  they do in oot exactly"; then chose OoT's magic spells, and an OoT-style meter with no regeneration.
- Cause: Din's Fire, Nayru's Love and the magic arrows were cast with CastSpellImmediate (free); the meter is Skyrim's
  magicka.
- New src/oot_magic.inl (after ocarina.inl). Costs from zeldaret/oot z_player.c: sMagicSpellCosts Farore 12 / Nayru 24
  / Din 24 (order of sMagicSpellActorIds Wind, Dark, Fire), sMagicArrowCosts fire 4 / ice 4 / light 8; OoT's normal
  meter (48) = 100 magicka. Short: refused with the remake's error sound + "Not enough magic"; a magic arrow then
  flies plain (as in OoT). No regen while following: small per-frame rises (<= 15%/s of max) are taken back; potions,
  the shop, resting (big jumps) pass. Nayru's Love: 60 s (1200 frames, z_magic_dark.c, at 20 fps) of no damage
  (health lost is given back), Dragonhide for the look (recast at 29 s). Farore's Wind: dungeons only (interior cell
  with LocTypeDungeon / LocTypeClearable, up to 4 parent locations); first use sets the point (12 magic, persistent
  XMarkerHeading placed at Link); later uses are free and open "Return to the Warp Point / Dispel the Warp Point /
  Exit" in the dialogue window (D-pad / stick, A, B); return = 0.4 s fade (g_screenBlack), MoveTo the marker, black
  until in the cell (>= 0.6 s), 0.4 s fade in. The point lasts the game session.
- item_tools.inl (claimed from the other session, released): itemtools::g_magic {trySpend, nayru, farore}; cost
  check before DinFire / NayruLove and in MagicArrow (magic arrows only), new FaroreWind case, Nayru's effect via
  g_magic.nayru. plugin.cpp: ootmagic forward decls, OnInput first in InputSink, WantsPad in hostFlags, include, Tick.
- Not from the remake: Din's Fire's radius/timing stay the other session's INI values (the decomp's sizes are N64
  units, not the remake's metres). OoT spends its own magic too and still animates when OoT has magic but Skyrim
  refuses.
- Deployed with Skyrim closed: DLL DB103CCD... (backup .before-ootmagic; DLL+PDB in work/crash_builds/DB103CCD...).
  Not tested in game.

## 2026-11-28 ~17:40 - Nayru's Love crystal, Din's Fire scales with Destruction, child hair on the vanilla child
- User: "i dont want dragonhides look i want you to make an effect that looks like nayru's love"; "din's fire should
  also scale with the destruction skill"; "did you apply the child link hair fixes to the modded child link model as
  well?".
- Crystal: the remake's effect (Effect/Item_NayruLove.vsetb, Vfx3) draws Shape_Octahedron_NayruLove_Mesh_01_Sphere
  with Noise_Perlin_Nayru_00_Fc; the mesh is only inside the Vfx3 binary, the textures are in romfs/Tex (the hard-edge
  normal map shows the UV layout: 4 diamonds). New tools/export_nayru_nif.py: the octahedron (0.78 m half-width,
  1.15 m half-height, flat faces, the remake's UV diamonds) with a BSEffectShaderProperty (pynifly bufType 33):
  the remake's noise x pale blue, additive, double sided, no z-write, falloff 0.22 face-on -> 1.0 edge-on.
  mod/meshes/oot/fx/nayru_love.nif + mod/textures/oot/fx/nayru_love_d.dds (work/nayru/tex.py extracts the textures).
  oot_magic.inl: on Link's model root at his waist (x0.72 for young Link, re-homed on an age switch), grows in over
  0.35 s, turns 0.9 rad/s, the noise drifts (material texCoordOffset); OoT's Magic_Dark ending: pulses from 1100/1200,
  flashes and fades from 1180/1200. Dragonhide no longer cast.
- Din's Fire: itemtools::g_magic.dinScale -> damage x (1 + (Destruction - 15) / 85) (x1 at 15, x2 at 100, min x0.5),
  x1.25 / x1.5 with Augmented Flames (Skyrim.esm PERK 0x581E7 AugmentedFlames, 0x10FCF8 AugmentedFlames60, checked
  in the esm). Logged per cast.
- Child hair: the active child (1998 - Link, OoT Bridge (test)) already had the fixed Mt_Hairs / Mt_Eyebrow. The
  disabled "OoT Bridge - Vanilla Child" MO2 mod still had the old ones; its hair cards' UVs are identical to the
  1998 model's (17280 verts), so the same textures were copied there (backups .before-hairfix).
- Deployed with Skyrim closed: DLL 89366B6E... (backup .before-nayrucrystal; DLL+PDB in work/crash_builds), the
  crystal mesh + texture. Not tested in game.

## 2026-11-28 ~04:30 - OoT-style drops from broken things (Destructible Skyrim); no health regen while following
- User: "ive added the mod destructible skyrim, i was thinking you can add oot style item drops depending on what is
  destroyed, so i can also find stuff like ammo, hearts and magic bottles, i also want to remove the health regen in
  skyrim"; then "the ammo tables should change slightly depending on if you're adult or child link".
- Destructible Skyrim (Nexus 77568, BOS swaps + its ESP): its ACTI/CONT/FURN/MSTT forms have one DEST stage; Papyrus
  OnDestructionStageChanged does the rest. So the engine's TESDestructionStageChangedEvent (only forward-declared in
  CommonLib; read as {ref*, oldStage, newStage}) going to the base's numStages is the break.
- New src/oot_drops.inl (plugin.cpp: include after oot_magic.inl, Tick after ootmagic::Tick): classifies the break by
  the base's model path (pot/urn, barrel/crate/sack, furniture, firewood, candle/lantern, other), rolls that table
  (pots most, furniture little), "flexible" = OoT's ITEM00_FLEXIBLE rule (heart at <= 5 hearts, magic when low, ammo
  under 6, red rupee under 11 gold). Ammo by age: child seeds (slingshot) / nuts / sticks / bombs, adult arrows (bow) /
  nuts / bombs, only owned (reader item block). Firewood: sticks (child) / arrows (adult).
  Pickups: the remake's own models, popped up, landing, spinning, 15 s with the last 3 blinking, walked into. Rupees =
  gold 1/5/20, heart = max health / heart containers, magic jars 24/48 OoT units (x ootmagic::kMagickaPerUnit), ammo =
  itemmenu::RequestAddCount one at a time (not while the scrub shop is open) + 5 Skyrim arrows for arrows.
  Health regen: a per-frame increase no bigger than max x HealRate% x HealRateMult% x dt x 1.5 is taken back while
  following (skipped during Nayru's Love, per the lock-on session).
- New tools/export_drop_nifs.py: Obj_Heart, Obj_Rupee (one grey model: tinted green/blue/red, a little self-lit),
  Obj_MagicJar_Small/_Large, Item_Arrow_Drop_Plural, Item_DekuSeed, Obj_DekuNut, Item_DekuStick_Small, Obj_Bomb ->
  meshes/oot/items/drop_*.nif (Z up, bottom-centre origin); "drops" in the model table.
- New tools/make_drop_sounds.py: BARS v1.2 reader; the full clips from Sound/Resource/Stream (bank BWAVs are prefetch
  only): SE_UI_PickUp_Rupee00, SE_UI_PickUp_Item00, SE_Sys_HeartRecover00, SE_Sys_MagicRecover00, SE_Obj_DropStart00,
  SE_Obj_DropItem_Vanish00, SE_Obj_Rupee_Appear00/_Land00 -> mod/sound/oot/drops.
- Deployed (Skyrim closed): DLL 21AAE2BE (.before-drops; DLL+PDB in work/crash_builds), 11 drop NIFs, 24 textures
  (.before-drops where they existed), 8 WAVs, model table (.before-drops). Not tested: the event layout is a guess the
  log checks ("drops: destruction <ref> (<model>) stage a -> b of n").

## 2026-11-28 ~19:00 - Nayru's Love crash fixed (the crystal NIF was malformed)
- User: "nayru's love crashed skyrim when cast". Log 18:47:45: access violation in SkyrimSE.exe+0xEE232A, 1.2 s after
  the cast; tools/symbolize_crash.py (PDB 21AAE2BE): ootmagic::EnsureCrystal -> LoadModelCopy("oot\fx\nayru_love.nif")
  -> BSModelDB::Demand, i.e. Skyrim's NIF loader.
- Cause: nifly writes a BSEffectShaderProperty for Skyrim SE with a lighting shader's leading 4-byte shader type
  (124 bytes instead of 120), so every field after it was shifted (read as an extra-data ref to block 0, etc.).
- tools/export_nayru_nif.py: fix_effect_shader() drops the prefix and shrinks the block size in the header (refuses
  if the block isn't the expected 124 bytes with a 0 prefix). Every field decoded in the SE layout afterwards: SF1
  0x80000040, SF2 0x10, texture, clamp 3, falloff 1/0/0.22/1, colour, consumed 120 of 120. New tools/nif_blocks.py
  lists a NIF's blocks with name / extra data / controller (lighting shaders: after their type prefix).
- Deployed (Skyrim closed): meshes\oot\fx\nayru_love.nif 24606d26 (old one .before-fix). DLL unchanged. Not tested.
- Note for other generated NIFs: only an effect shader is affected; the Navi / Link NIFs use lighting shaders.

## 2026-11-28 ~19:40 - Link's clip file was corrupt (no climbs, swim, hammer hold...); child mantle and swim sized
- User's child test: "child link cant swim", "child link mantling not working" (the other session handed swim_* and
  mantle_* to the lock-on session; it keeps sword/shield/attacks, Deku Stick, arrows, boomerang, hammer, auto-equip).
- Cause for both ages: OoTBridgeLinkAnims.bin was corrupt since round 13 (01:36). Clip names are char[32]; the
  baker wrote "Child_Boomerang_Charge_ShieldGuard" (34) whole with .ljust(32), shifting everything after it, and
  LoadMantleAnims refused the file ("cut short - climbing off", log 18:53:40). Every clip from it was gone: climbs,
  Swim_Wait/Move, Wait_Hammer (hammer hold), Pose_Hook / Wall_Hit_Hook / Cliff_Climb_Ed_Hook, Evt_Get, Face_Blink,
  Child_Guard_Crouch, Child_Boomerang_Charge. (Likely also the "hammer not lined up, arm twist back" report.)
- tools/bake_link_anims.py: clip names cut to 31 bytes with a warning, unique check. mantle_core.inl
  MantleAnims::Find compares the first 31 characters (item_models' full-name lookup still matches). Rebaked: 18
  clips, every one verified (frames/fps/data, 0 bytes left over), every name the plugin looks up resolves. The old
  file is kept as work/OoTBridgeLinkAnims.bin.corrupt-20261128.
- Young Link climbing (mantle_core.inl, MantleSize() = 0.645 via swim::LinkIsChild()): reach 2.6 m x0.645, the
  90 cm / 140 cm / cliff thresholds in adult-size metres, wall gap, forward travel and the cliff hang lift scaled; the
  height is fitted exactly as before.
- Young Link swimming (swim_pose.inl): the adult clip's root depth (1.38 m under the surface) x kChildClipScale, so
  his head is at the surface (detection already worked for him: log 19:01 "swim: swimming at ...").
- Deployed with Skyrim closed: DLL CD6F8BBD... (backup .before-childclimb; DLL+PDB in work/crash_builds),
  OoTBridgeLinkAnims.bin cd0a7cc6 (.before-namefix). Built from disk, so the other session's in-progress sword-path /
  reader edits are in it as they stood. Not tested in game.

## 2026-11-28 ~19:20 - Child gear: OoT's age swap, child attack watch, remake arrow, boomerang aim, crash fixes
- User's child-test list (via the lock-on session): child attacks don't match, can't draw sword, can't draw shield
  ("in oot the mirror shield is equipped maybe make an auto equip deku sword and shield"), arrows not showing,
  boomerang aim, child swim, Deku Stick "treated as a bow", child mantling; plus adult "hammer not lined up, arm
  twist is back". Child swim + mantle went to the lock-on session; it also found OoTBridgeLinkAnims.bin corrupt since
  round 13 (a 34-char clip name in a 32-byte field: everything after it shifted, LoadMantleAnims refused the file, so
  every clip was gone - climbs, swim, Wait_Hammer hold (the hammer twist), Pose_Hook/hook pull, Evt_Get, child guard)
  and rebaked it (names capped at 31, .bin cd0a7cc6).
- Root cause of sword/shield: probed live (read-only): child Link with EquipWeapon Weapon_Sword_Master / EquipShield
  Weapon_Shield_Mirror; Kokiri Sword / Deku Shield in AnotherEraEquip*. Longshot's age toggle loads the other age
  without OoT's Door of Time swap. Reader (ItemWatch): _era_fix swaps EquipWeapon/Shield with AnotherEraEquip* when
  the equipped one is unusable at Link's age and the other is usable (String64 value + copy, tag checked, read back);
  before each age toggle it sends, the target age's gear is put on first (toggle waits <= 1.5 s), and a watchdog
  fixes a wrong-age pair while settled. Live on restart: "child Link's weapon: Weapon_Sword_Master <->
  Weapon_Sword_Kokiri: done", shield Mirror <-> Deku: done.
- Reader AttackWatch ran for adult only (child: no OoT attack timing, no shield flag -> attacks out of step, child
  guard never shown). Now both ages ("attack watch: child player block found"). Child sword check: if OoT attacks
  while the grip check says "away", the live grip is saved (work/bridge/shield_grip_R_child_live.json) and used.
- Nocked arrow: a copy of Skyrim's ammo NIF on Link's hand was attached and counted as drawn yet never seen over four
  rounds; now the remake's own Item_Arrow_Normal (tools/export_drop_nifs.py -> meshes/oot/items/nocked_arrow.nif,
  nock at origin, tip -Y; "nocked_arrow" in the model table), Skyrim's model only as a fallback.
- Boomerang/bow aim: the aim camera closes when RT is let go, before the tools tick that frame, so release throws
  and shots lost the aim and went along Link's heading. item_tools: NoteAimRay keeps the view's last ray; AimRay uses
  it for 0.3 s after the view closes (AimDirection and the bow shot).
- Child + Bow left on RT from adult: no Skyrim bow for child Link (OoT's child can't use it).
- Crash 19:02:43 (symbolized): SkyrimSE.exe+0xD0DDA6 under compass_ui.inl:142 mask.Invoke("getBounds") as Skyrim
  went to the background. compass: no Scaleform calls while Skyrim isn't foreground; the clips must resolve first.
  crash_report: the stack scan stops at the thread's StackBase (it ran off and faulted in the handler) and the
  handler ignores faults raised inside itself.
- Not found: the Deku Stick "as a bow" - its code never touches the bow path; nothing in the log. Asked the user.
- Deployed (Skyrim closed): DLL 68A72DE8 (.before-childgear; DLL+PDB in work/crash_builds), nocked_arrow.nif + its
  textures, model table (.before-nockarrow). Reader restarted (tab c11). Not tested in game.

## 2026-11-28 ~19:45 - Child slingshot: the remake's clips, a seed you can see
- User (via the lock-on session): "child links slingshot has no animations, and no actual projectile so it shoots a
  invisible bullet right now".
- Seed: it was drawn (item_models UpdateChildFlight, dekuseed.nif) but is 0.11 m (8 units) at 3200 u/s - a speck for
  a frame or two. Now 1800 u/s and drawn 2.5x (ShowWorld scale argument).
- Clips: the remake's child Sling_Attack_Charge_St (raise, 16 f), Sling_Attack_Charge (aim, 120 f),
  Sling_Attack_Shoot (31 f), Sling_Attack_Load (12 f), sampled from Player_Child_03 into work/link_child_anims.json
  with the earlier child clips, baked as Child_* (22 clips; checked as the plugin parses it: 0 bytes left over).
  itemtools::SlingAnim: 1 raised/aimed since RT went down (held after release until the seed leaves), 2 shot +
  reload since the seed left. item_models SlingOverlay plays them over the upper body, in 0.1 s, out after the reload.
- Deployed (Skyrim closed): DLL 1C181CA9 (.before-sling; DLL+PDB in work/crash_builds), OoTBridgeLinkAnims.bin
  88372F49 (.before-sling). Not tested in game.

## 2026-11-28 ~19:30 - Song lock: OoT's own ocarina while following, its songs' effects in Skyrim
- User: "work on an addon for ootbridge that disables stuff like songs and spells from working while in the safe field,
  this is so the passthrough can use the actual oot UI for quick switching and can use the dpad function for the actual
  ocarina with animations".
- Found: the remake runs songs from data. Event/EventFlow/Dm_SY_Ocarina.bfevfl (BFEVFL v4), entry PlayOcarinaFree:
  notes in -> E44 join -> E47 melody switch (Epona's call prep, Talon) -> result camera -> E46 PlayAuto (Link's
  success pose + the replay) -> E152/E45 IsRecommendedMelody -> E48 per-song effects (EventReserveBancChange for the
  six warps, Dm_SY_Ocarina_SunSong / _EponaSong / _SariaSong subflows, Sun/Storm condition sensors, Pierre).
  MelodyTypeForNormal 0..12 = Ocarina_00.msbt order + 12 Scarecrow. Farore's Wind: WarpEvent.bfevfl entry FaroreWind
  (E216 -> E35 HasFaroreWindPoint; E93 = DisableWarp, the "can't use it here" acting). No per-scene song restriction
  in the data (GameSafetySetting is per challenge, PlayerAbilityChangeArea's types are unrelated); Din's Fire and
  Nayru's Love have no flow (native player code), so they still play in OoT (harmless in the stripped field; OoT's
  meter is spent).
- New tools/make_song_lock.py -> Longshot mod "OoTBridge Song Lock" (2 flows). A BFEVFL v4 reader/writer of its own:
  event 0x30 / actor 0x38 bytes, switch cases {u32 value, u16 event}, new event type 5 (hash-keyed switch), RELT =
  (u32 offset, u32 mask of 8-byte pointer slots); appending only: the event array is copied to the end with the new
  events after it (indices stay), parameter containers reuse the file's own key DICs, GameDataActor gets
  EventTriggerSetGameDataInt in its action list, the RELT is rebuilt (the encoder reproduces the original table byte
  for byte; an unpatched file rebuilds identical, checked every run).
  Ocarina: E44 -> [lock?] yes: melody switch -> SONG_INT := melody + 1 -> E66 (OoT's camera, pose and replay go on);
  E46 -> [lock?] yes: melody switch -> E191's replay waits (warps 250, Scarecrow 80) -> E163 LightOff. Only E44 and
  E46 rewired (checked); following subflow calls, no effect event is reachable on the locked path (67 events).
  Farore: E216 -> [lock?] yes: E93 DisableWarp (no warp, no warp point; 29 events checked).
  [lock?] = IsGameDataBool(DreamWorld_Scrub_Dream_SoldItem03, Bool #570); SONG_INT =
  Lostwood_HitTargetOfDekuScrub_NumOfConsecutiveHit (Int #862). Both SaveFileIndex -1 and ResetTypeValue 1 (reset on
  every scene change: compare Cow_IsGetMilkFromCow) and read only by their own far-away scenes, so a stale value can't
  leak and the reader being off means OoT songs work as usual. Dm_SY_Ocarina 114888 -> 134928 bytes: Longshot raises
  the RESTBL entries of mod files itself ("13 entries raised for mod files", modcache/rsizetable.zs).
- Reader (ItemWatch._song_lock, ~4x/s): the lock Bool := following (put back after scene loads, which reset it); a
  non-zero SONG_INT -> zeroed, passed on as items.h ootSong / ootSongSeq (+ songLock, songLockValid). The fields are
  appended to ItemsBlock (3680 -> 3688 bytes), version kept at 1 so the Dusklight host's check still passes; the
  Skyrim plugin maps the short block of an older reader and then just has no OoT songs.
- Plugin (ocarina.inl PollOoTSong): a new ootSongSeq while following -> the song's phases from kSong on (Calm, horse,
  Clairvoyance, age switch, storm, the Sun's Song pan + wait, warps), the staff with the song's notes + crest/title
  (OoTSongBanner), our recording only with OoTSongSound=1 (OoT plays its own); OoT's pad isn't held and no pad
  events are taken during the song (only for the Sun's Song wait and a warp's fade). INI [Ocarina] OoTSongs=1,
  OoTSongSound=0, OoTSongBanner=1. tools/build_assets.py: the safe_field step builds the song lock beside it.
- In follow mode OoT already gets the pad (Skyrim refuses it), so OoT's own Plus menu and d-pad ocarina reach OoT;
  the Skyrim-side item grid (hold Back) and the RT ocarina stay as they were.
- Deployed: <game>/mods/OoTBridge Song Lock (Longshot must be restarted to load it); DLL E023EDE6 (Skyrim closed;
  .before-songlock; DLL+PDB in work/crash_builds), [Ocarina] merged into the deployed INI (.before-songlock). The
  running reader is the old one: restart it. Not tested in game.

## 2026-11-28 ~19:45 - Unlimited OoT resources while following; the HUD's d-pad (ocarina down)
- User: "it would be good if link had unlimited resources while in the safe field, so there is never the issue in
  skyrim where link cant do something because he doesnt have the actual resource in OOT, also the custom HUD needs
  tweaking to reflect the new changes liking the ocarina being dpad down"; d-pad layout (asked): down = ocarina,
  left / right = OoT's two shortcut items, up not worth showing.
- Found (read-only, live, child save): Int #965 = PlayerStatus.MP (168), #967 PlayerStatus.MPMax (480: the remake's
  magic is OoT units x10), #963 PlayerStatus.Life (49), #964 PlayerStatus.MaxLife (52, names by hashing). Shortcut
  slots Enum #65 = Boomerang, #125 = Empty (RT #59 = DekuStick). Which of #65 / #125 is left and which right is not
  measured: assumed #65 left (the reader logs both by name).
- Reader ItemWatch._unlimited: while following and the host sets host_flags::kUnlimited (new, 1 << 3), each owned
  stock (Bomb, Arrow/Bow, DekuSeed/SlingShot, DekuNut, DekuStick, Bombchu; owned = the grid cell) is kept at its
  largest owned bag's capacity, MP at MPMax and Life at MaxLife; written only when below (value + copy, tag checked,
  read back), the first refill per stock logged. Dry run on the live save: arrows 39 -> 40, seeds 0 -> 50, nuts
  11 -> 30, bombchus 15 -> 50, bombs and sticks full. _dpad publishes #65 / #125.
- items.h appended again: unlimited, dpadValid, dpadLeft[24], dpadRight[24] (3688 -> 3736 bytes, version 1); the
  plugin maps the longest view an older reader's block allows.
- Plugin: INI [Resources] UnlimitedResources=1 -> kUnlimited while following. HUD (oot_hud.inl): a d-pad cross under
  the A button, shortcut items left / right (icon, count, greyed when unusable), the Ocarina cell's icon down; while
  unlimited, OoT ammo counts are hidden and the bow's RT count is Skyrim's equipped arrows. oot_drops: OoT-only ammo
  drops (seeds, nuts, sticks, bombs) become green rupees while unlimited; arrows stay (they give Skyrim arrows).
- Deployed (Skyrim closed): DLL 43D0C19E (.before-unlimited; DLL+PDB in work/crash_builds), [Resources] merged into
  the deployed INI. Reader needs a restart. Not tested in game.

## 2026-11-28 ~20:05 - The slingshot's band stretches to child Link's hand
- User: "does the slingshots band get stretched when link pulls on it in skyrim?" -> "yes do it".
- The remake rigs the band (Ph_Belt pouch; per side Ph_Belt_1 -> Ph_String_1/2/3, String_3 on the fork tip; pouch seed
  DekuSeed_Bullet on Ph_DekuSeed_1). New tools/export_sling_nif.py writes the slingshot skinned to those bones as its
  own nodes, prefixed Sling_ (Skl_Root / Arm_L are Link's names too), without the stray DekuSeed_Demo the rigid
  slingshot.nif always showed -> meshes/oot/items/slingshot_band.nif; the table's slingshot entry points at it.
- item_models SlingBand: bones back to rest each frame; while drawn (SlingAnim 1) Sling_Ph_Belt eases onto Weapon_L
  over the raise (0.45 s), each side's Ph_Belt_1 follows with the pouch and Ph_String_1/2/3 are spaced evenly back to
  the fork tip; the pouch seed shows only then. Logs "item models: slingshot band bones found".
- build_assets.py: s_items now also runs export_sling_nif.py and export_drop_nifs.py; s_sounds make_drop_sounds.py.
- Deployed (Skyrim closed): DLL 43D0C19E (.before-band; DLL+PDB in work/crash_builds), slingshot_band.nif, model
  table (.before-band). Not tested in game.

## 2026-11-28 ~20:15 - The Business Scrub shows up
- User: "the scrub merchant model doesnt appear". The NIF (meshes/oot/npc/scrub_business.nif) is deployed, rigid,
  its textures exist; it was hung alone on the world's scene root (RE::Main::WorldRootNode), where it never drew -
  everything that does show (drops, hookshot chain, Nayru's crystal, the tools) hangs under Link's own model root.
- scrub_shop.inl: the scrub now goes under g_link.root (the world root only without Link's model); PlaceScrub turns
  his world placement (turn, scale, position) into the host's frame every frame, and UpdateScrub re-attaches him
  after an age switch rebuilds Link's model. Logs "the scrub pops up in front of Link (under Link's model)".
- Deployed (Skyrim closed): DLL D742E380 (.before-scrub; DLL+PDB in work/crash_builds), with the slingshot band.
  Not tested in game.

## 2026-11-28 ~20:40 - Navi's hints on D-pad right, from editable hint files
- User: "build the navi feature, where pressing right on the dpad has navi give you a hint in skyrim, there should also
  be some type of framework where you can add more hints for navi depending on your location in skyrim so its
  compatible with all skyrim location mods. you can generate the base hints for skyrim yourself ... make them editable".
- New src/navi_hints.inl. InputSink counts NaviHintButton (0x8 = D-pad right) while following (NaviHintNeedsFollow) or
  NaviHintKey (keyboard, 0 = none); the event is never swallowed. A press: Navi's "Hey!"/"Listen!" (remake voice), she
  darts in front of Link (NaviFrame: Dash_To_Attention_NPC, then Evt_Talk_1, facing him, glow NaviColorTalk) and the
  hint types out in the remake's talk window (ootdialogue art/fonts, name tag "Navi", 3 lines a page, pages turn on
  their own; new hearts_hud slot g_drawNavi). Pressing while it types shows the page / turns it; on the last page the
  next press gives her next hint for the place. Closed by any Skyrim menu, the dialogue window, item grid, ocarina,
  item get or an OoT event.
- Hint data: every *.json in SKSE\Plugins\OoTBridgeNaviHints (nlohmann, comments allowed), re-read when a file changes
  (edits show on the next press). Matching: the player's BGSLocation and its parent chain (closer = more specific),
  location keywords by editor ID (LocTypeDungeon... - location mods reuse them, so their places get the generic hints),
  cell, worldspace, interior, quest state/stage, Link's age, day/night, combat, level. Forms as "Plugin.esp|0x123456"
  (TESDataHandler::LookupFormID, light plugins masked to 0xFFF; unloaded plugin = never matches), editor ID or in-game
  name. Score: cell 1000 > location 800-60/level > combat +400 > keyword 250-25/level > quest 200 > worldspace 100;
  + "priority". Same "id" in a later file replaces, "disable": true removes. "alert" hints: on walking into the place
  Navi calls out once (NaviAlertCooldown 45 s), pulses green and a "Navi >" tag shows bottom right until read.
  NaviHintDebug=1 logs the place (location chain with Plugin|0x refs, LocType keywords, cell, worldspace); 2 shows it.
- Base hints (145, all mine): 00_General (bridge controls, Skyrim tips, combat/night/child, 33 location-keyword kinds),
  10_Skyrim (9 holds at priority -450, cities/towns, rooms, ~45 dungeons and places, main quest MQ101-MQ305, guild
  starts), 20_Dawnguard, 30_Dragonborn, _Template.json.example. Every location/quest ID read from the user's
  Skyrim.esm / Dawnguard.esm / Dragonborn.esm (LCTN/QUST records + the BSA's english .strings), not guessed.
- New tools/check_navi_hints.py (JSON with comments, unknown keys, voices, and --skyrim-data: every Plugin|0x names a
  LCTN/QUST/CELL/WRLD of that plugin): 145 hints, 0 problems. New tools/make_navi_sounds.py: NV_USen_Custom_Navi
  groups (Attention, TalkToLink, Think, ...) + SE_Navi_* -> mod/sound/oot/navi (40 WAVs); build_assets s_sounds runs it.
  bake_navi_anims.py: + Evt_Talk_1, Evt_Talk_2, Evt_Thinking_1 (same 16 bones). INI [Navi] (NaviHints, NaviHintButton,
  NaviHintNeedsFollow, NaviHintKey, NaviTextSpeed, NaviReadSeconds, NaviVoice, NaviAlerts, NaviAlertCooldown,
  NaviColorTalk, NaviHintDebug). docs/NAVI.md has the format.
- Known clash: the remake's D-pad right is OoT's right shortcut item (reader note, 2026-11-28), and OoT reads the pad
  itself, so with an item on that slot both happen. NaviHintButton moves the hint to another button.
- Deployed (Skyrim closed): DLL D79CF173 (.before-navihints; DLL+PDB in work/crash_builds), OoTBridgeNavi.bin
  (.before-navihints), OoTBridgeNaviHints\ (5 files), sound\oot\navi (40), [Navi] merged into the deployed INI
  (.before-navihints). Not tested in game.

## 2026-11-28 ~19:55 - HUD d-pad corrected: left ocarina, right Navi, down boots
- User: "why is the boomerang on the dpad? dpad left is for the ocarina". My mistake: GameData Enum #65 / #125 are
  OoT's two item shortcut slots, not d-pad buttons; I had put them on d-pad left / right from my own question's
  wording. romfs UI/CtrlGuideSetTable decoded by hashing names (GuideKey / Command / GuideType = murmur3 of button,
  command and item names): Navi = Right, items = ZR, Z-target = ZL, jump on another key; the ocarina and boots aren't in it.
- HUD d-pad now: left = the ocarina (user), right = "Navi" (the control guide), down = the boots d-pad down puts on
  (user 2026-11-27; reader publishes PlayerStatus.EquipBoot as equipBoot), lit yellow while special boots are on; up
  empty. items.h fields renamed: shortcutsValid / equipBoot / shortcut1 / shortcut2 (same layout, 3736 bytes); the
  shortcut slots are still published but not drawn.
- Deployed (Skyrim closed): DLL 84F81D06F43EF1D4E68351449F1D62A9 (replaces 43D0C19E; .before-unlimited kept).
  Reader needs a restart. Not tested in game.

## 2026-11-28 ~20:55 - Navi says "Hey!" or "Listen!" on every hint
- User: "when i request a navi hint can you have navi play the Hey! voiceline" -> "make it either hey or listen".
- New INI [Navi] NaviHintVoice=Attention (clip groups or exact clips, space separated, one at random; empty = each
  hint's own "voice"). Attention00-04 are the remake bank's call-out clips (assumed "Hey!" / "Listen!": Windows speech
  recognition can't read her voice; Attention00 has two bursts, the others one). Merged into the deployed INI.
- Deployed (Skyrim closed): DLL D728702D (DLL+PDB in work/crash_builds). Not heard in game.

## 2026-11-28 ~20:10 - The ocarina only from OoT's d-pad left; the d-pad HUD on the left
- User: "the new ui should be on the left side of the screen, the ocarina shouldnt be in the items tab anymore, i want
  it to be triggered the same way it is in oot not selected from the RT menu".
- tools/item_menu_catalog.json: the Ocarina cell (the last, skyrim_only) removed (25 cells); "hud_icons"
  [Item_Ocarina_Fairy, Item_Ocarina_Time] keeps its icons in make_item_menu.py's sheet for the HUD. item_menu.inl: an
  Ocarina cell from an older reader just closes the menu (never on RT); g_rtOcarina stays false, so item_tools' RT
  ocarina path is unreachable. The songs come only from OoT's own ocarina (d-pad left) through the song lock.
- items.h: the spare byte after equipBoot is now "ocarina" (0 none, 1 Fairy, 2 Ocarina of Time; the reader from
  IsGet.Item_Ocarina_*); same layout. itemmenu::Ocarina().
- HUD: the d-pad cross moved to the left side, under the hearts and the magic meter (follows HeartsX / HeartsY / the
  heart rows); left the ocarina (from the reader's byte), right Navi, down the boots.
- Built: DLL 56979B5941AFED1E78B80D1E6CB24B24 (work/crash_builds). Not deployed yet: Skyrim was running. Reader restart needed (catalogue).

## 2026-11-28 ~21:40 - Hammer turned the way the remake hangs it; child guard flicker; OoT's shield blocks in Skyrim
- User: "hammer position is still all twisted" (screenshots: Link side-on, hammer head on the ground behind him,
  right wrist wrenched), "child link does arm swinging around wildly whenever he uses his equipment", "using
  equipment as child link still use bow animations", "child link still cannot block he does a crouch like animation".
- Hammer: FK of the remake's hammer poses (Wait_Hammer, Pose_Hammer, _Caution, _Run, _Tight; work/
  link_hammer_poses.json): the right hand always sits ON the handle's axis 0.59 m from the left at -Z of Weapon_L,
  wrist at (0.07, -0.07, -0.549) with one fixed turn; the model's own data (HandIK +0.6, TopPosOffset z 1.05) is +Z.
  So the remake hangs the model turned half round on the hand - handle -Z, head forward and up, both hands on it.
  The bridge had it unturned (head trailing on the ground behind) and an IK pulling the right arm to +0.66 (behind
  Link): the twist. Now local_rotate = half turn about X (exporter HAND_ITEMS + the table; striking face -X stays),
  kGripWrist = the remake's wrist (z -0.549) - in the idle hold the IK changes nothing, in swings it keeps the hand on.
- Child guard: the reader's R bit (child player block, new this round) blips during tool use ("shield up" in the log
  during slingshot shots), so Child_Guard_Crouch flickered over them. Now R must be held 0.15 s and never with a child
  tool out / the boomerang up. (With the Deku Shield equipped in OoT, OoT's own pose crouches too.)
- Blocking: nothing ever turned OoT's R into a Skyrim block. item_tools GuardTick: R up 0.1 s + a Skyrim shield
  equipped -> the weapon drawn if needed, blockStart (re-sent while IsBlocking is false), blockStop on release; both
  ages, not while a tool owns the swing or a child tool is out. Logs "guard: OoT's shield up -> Skyrim block".
- "Bow animations" with child equipment: no bow clip is played by the plugin for child Link (the bow lines in the log
  are all adult); asked the user what they see.
- Deployed (Skyrim closed): DLL 06EFDC11 (.before-hammerturn; DLL+PDB in work/crash_builds), model table
  (.before-hammerturn). Not tested in game.

## 2026-11-28 ~21:30 - Nocked arrow the right way round; putting the bow away while drawn no longer fires
- User: "knocked arrows are showing backwards in links hand, and holstering bow when drawn still fires the arrow".
- Arrow: the remake's Item_Arrow_Normal runs along +Z with the fletching (wide, ~0.2 m) at the bottom, nock at
  z -0.078, and the head's tip at z +0.753 (radius along Z, measured); export_drop_nifs.py had taken the top for the
  nock, so the head sat at the drawing hand. Now (x, y, z) -> (-x, nock - z, -y) with the nock = the lowest z (a
  rotation: triangles keep their winding); checked in the written NIF: nock and fletching at y 0..-14, the head out to
  y -58. New "arrow" argument exports only the nocked arrow (the model table otherwise untouched; identical to the
  deployed one). The flying arrows use Skyrim's ammo models, not this NIF.
- Bow: A (or any other put-away) cleared the shot waiting to leave but not g_rtDownAt; RT was still held while drawn,
  so letting it go afterwards started a new shot. PutBowAway -> CancelPendingShot clears g_rtDownAt, g_fireAt and
  g_wantShot ("bow: shot cancelled (...)" in the log).
- The 20:10 entry's DLL went out with these: deployed with Skyrim closed: DLL 2313C1C2 (.before-dpadleft; DLL+PDB in
  work/crash_builds), meshes\oot\items\nocked_arrow.nif 159F181C (.before-arrowflip). Reader restarted (25 menu items,
  Ocarina gone). The 21:01-21:24 session's reader log showed the song lock and unlimited refills working (arrows, seeds,
  nuts, bombchus, bombs, MP, Life); no song was played on OoT's ocarina under the lock yet. Not tested in game.

## 2026-11-28 ~21:50 - Unlimited on OoT's side only: the reader's ledger keeps Link's real counts for Skyrim
- User: "unlimited refills should be on the oot side NOT the skyrim side". The refills made OoT's counts full and the
  Skyrim side reads those same counts (item_tools refuses bombs / bombchus / seeds / sticks at 0, the HUD, the drops'
  flexible rule), so Skyrim Link was unlimited too.
- Reader: a ledger (ItemWatch._ledger_*) for Bomb, Bombchu, DekuSeed (SlingShot cell), DekuNut, DekuStick while
  unlimited is on. Opened from OoT's counts (or from work/bridge/ledger.json when the reader restarted within the
  same Longshot run: Longshot's start = now - status.uptime, within 15 s); each publish, a drop in OoT's count since
  the last read/write = used (taken off), a rise = picked up in OoT (put on); our own refill writes don't count;
  "add <stock> <delta>" (drops, the scrub shop) goes onto the ledger; the grid publishes the ledger's counts. Unlimited
  off: the ledger is written back into OoT (its counts are real again). Arrows aren't in it (Skyrim's bow shoots
  Skyrim's arrows); OoT's MP and Life are refilled as before (Skyrim's magicka and health are that side's).
  Checked offline with a fake OoT: open 7 bombs / 9 seeds, OoT refilled to 20 / 50, OoT uses 1 bomb + 3 seeds ->
  Link 6 / 6, reader restart -> the ledger kept, unlimited off -> OoT 6 / 6.
- Plugin: reverted the Skyrim-side shortcuts - OoT-only ammo drops are ammo again (onto the ledger), the HUD shows the
  counts again; only the bow's RT count is Skyrim's arrows while unlimited (OoT's quiver is kept full). INI text.
- Deployed (Skyrim closed): DLL 0302169A (.before-ledger; DLL+PDB in work/crash_builds); INI comment updated in the
  deployed copy. Reader restarted. OoT's counts were still full from the 21:01-21:24 session (no ledger then:
  bombs 20, bombchus 50, seeds 50, nuts 30; before it 20 / 15 / 9 / 11, later use not logged). Not tested in game.
- 21:5x (user: "Yes, set them back"): OoT's counts written back to the pre-refill amounts through the reader's
  _write_record (tag checked, value + copy, read back): bombs 20 -> 19, bombchus 50 -> 15, seeds 50 -> 9, nuts
  30 -> 11 (sticks 10 as they were). Unlimited was off (no host), so the next ledger opens from these.

## 2026-11-28 ~22:20 - Attack tracking after an age switch; Skyrim's ocarina screen when OoT's ocarina comes out
- User (22:00-22:07 run): "hammer animation is playing backwards", "young link gear still using bow animations", "young
  link weapon sometimes doesnt draw", "when switching between young and adult link, attack tracking breaks on skyrim
  side", "ocarina still not being activated in skyrim when DPAD left is hit"; then "young links hat ... is still
  rapidly jerking back and forth when using the slingshot or boomerang".
- Attack tracking: reader log 22:04:23 on (child -> adult): "adult player block not found" every ~6 s for good. Probed
  live: the block was still at 0x1007472728 with Link's position and facing, but its sword-collider byte (+0x33E0)
  read 6 then 10, and _find only took 1..8. Now 1..31 (the other position copies read 0) and the last block address
  is checked first after any re-search (it stayed put across loads and switches).
- Ocarina: probed live through the pipe (Left, then B): GameData Enum #126 (the full-screen UI, 21 values) reads
  "Ocarina" within 0.3 s of d-pad left and "None" after B. Reader -> guest status kOcarinaOut (1 << 11, new);
  ocarina.inl: our ocarina screen (the staff) comes up with it and goes when OoT puts it away; a song from the song
  lock moves straight on to its crest/title and effect. No notes are mirrored: the song book's notes are pitches (B,
  HighD, A, F, D - murmur3 names; Zelda's Lullaby = B HighD A x2) and the remake's note buttons depend on its
  OcarinaKeyAssign option (SystemOption_00: Normal two-handed / Classic one-handed). OoT's pad isn't held or read.
  The 22:00 run's logs had no song played under the lock (no "OoT played").
- Not done here: the hammer, child tools' animations, the child weapon draw and the child hat jitter - the "Passthrough
  method attempt" session is working in those files (its 21:40 entry); left to it.
- Deployed (Skyrim closed): DLL 12DB948DB8292F4DAFC84C3E43621CDD (.before-ocarinaout; DLL+PDB in work/crash_builds; built from the shared tree, so
  it carries that session's edits on disk too). Reader restarted. Not tested in game.

## 2026-11-28 ~21:55 - Child hair: finer strands, no dark roots on top
- User: "child links hair mesh still seems a little thick and is dark in certain places near the top".
- Thick: one adult strand strip stretched over a child card drew every strand ~1.7x as wide as on adult Link; and the
  alpha was x1.5 fuller. tools/make_child_hair.py now puts both dense adult strips side by side on every card (order
  alternating, every other card mirrored) and x1.15 fullness.
- Dark on top: the adult strips run 0.35 -> 0.57 brightness root to tip (his roots hide under hair and hat); the child's
  cards stand roots-up on his head. Each row is now brightened (never darkened) to the strip's own mid-to-tip level.
- Render: work/overhaul/renders/child_hair_v4.png (adult / before / now). Deployed (loose textures): child
  Mt_Hairs_d 6ABDF3E2 / _n 00A59728 in OoT Bridge (test) and the disabled OoT Bridge - Vanilla Child (.before-hair4).

## 2026-11-28 ~22:40 - Young Link's jerking pulling arm (slingshot / boomerang): a probe, not a fix yet
- User: it "wasnt a hat jitter, it was links arm that he would use to pull back the slingshot or boomerang it was
  jerking back and forth non stop"; "its not on the oot side its on the skyrim side".
- Ruled out by reading: the cloth writes only its Ph_ bones (Arm_* are skinning references); the hammer grip IK only
  runs while the hammer pieces are attached (Detach clears them; adult + HammerActive); the Skyrim-posed body mode is
  never used for the child (!g_linkChild); the aim camera and the slingshot band write no joints; the child clips loop
  cleanly (Boomerang_Charge seam 0 deg, Sling_Attack_Charge 12.7 deg at Clavicle_R every 4 s); the 22:00 log shows no
  state flipping during child tool use.
- plugin.cpp armprobe: while a child tool is out, the arm joints' locals are sampled after each stage (OoT's stream,
  mantle/swim overlays, item overlays, cloth+gear); every 0.5 s "arm probe: <joint> travel/net deg over 0.5 s: ..."
  with the sling phase, boomerang aiming / in hand and the aim view. The stage whose travel jumps past its net is
  where the jerking comes from.
- Deployed (Skyrim closed): DLL 7909DCFE6AB56EA21EE2888C90783DE5 (.before-armprobe; DLL+PDB in work/crash_builds). Not tested in game.

## 2026-11-28 ~22:50 - Young Link's jerking arm: the baked clavicle tracks jitter; dropped at load
- The 22:27 probe run: while aiming the slingshot (sling phase 1) or the boomerang (aiming true), Clavicle_L moved
  3 deg / 0.5 s in OoT's stream and ~500 deg / 0.5 s (net 20-80) after the item overlays; cloth+gear changed nothing.
- OoTBridgeLinkAnims.bin: Clavicle_L in Child_Sling_Attack_Charge / Child_Boomerang_Charge_ShieldGuard /
  Child_Guard_Crouch turns 31-36 deg EVERY frame (max ~66); Clavicle_R and the rest of the arm are smooth. Ranked by
  jitter ratio (frame-to-frame turning / turning sampled every 5th frame): the clavicle tracks of nearly every clip
  are 3.2-7.3 (climbs, swim, jump, Evt_Get, hook, Wait_Hammer, the child clips), every other track <= 2.2. A baker
  problem with the clavicles (tools/bake_link_anims.py; not re-baked here).
- mantle_core.inl LoadMantleAnims: a track with ratio > 3 (and > 2 deg/frame) or > 20 deg/frame on average is marked
  untracked (the bone keeps the live pose; both playback paths skip untracked tracks); logged per clip as "link anims:
  <clip>: jittering tracks dropped: ...". Wait_Hammer's Clavicle_L (30 deg/frame) goes too - may be part of the hammer
  report.
- Same run: the ocarina screen came up and went with OoT's ocarina twice (d-pad left); attack tracking came back by
  itself after both switches but ~12 s late (searches during the load fail, then 5 s waits) - reader retry now 1 s.
- Deployed (Skyrim closed): DLL 733E1C7A62CC1CBC810908E84234996D (.before-clavicle; DLL+PDB in work/crash_builds; the arm probe stays in, quiet
  unless a child tool is out). Reader restarted. Not tested in game.

## 2026-11-28 ~23:00 - Young Link's weapon not drawn after a tool: a wrong "learned" grip
- User: "child link also isnt drawing his weapons in skyrim after using a tool".
- 22:27 run: after the Deku Stick (22:28:32) eight OoT slashes hit, but no "weapon in hand" / "has out his sword": the
  reader never said "sword: out" for the child. Its check compares the shield hand's fingers with a reference; at
  22:03:41 (the earlier run, right after slingshot shots) it had "learned" work/bridge/shield_grip_R_child_live.json
  from an attack - the tool-holding hand, up to 28 deg off the remake's Wait_Sword_Shield reference on 5 of 15 joints -
  and used it for good, so child Link's sword never counted as out. (At 22:01:57, before it, the draw worked.)
- The file set aside (shield_grip_R_child_live.json.bad-20261128): the remake's reference is used again. Learning now
  only takes an attack pose within 20 deg of the reference (GRIP_LEARN_MAX), else logs "attack pose not learned ...
  (a tool in hand?)". Reader restarted; no DLL change. Not tested in game.

## 2026-11-28 ~22:50 - Falling off ledges; hammer back the right way round; child hair thinner, blond lashes; ocarina menu
- User: "link is unable to fall in skyrim", "the hammer animation is still playing backwards", "dpad brings up the
  ocarina song menu ... its not getting my controller button inputs when the menu comes up", "child links hair ...
  needs a bit more tuning so its as thin as adult links", "childs links eyelashes dont match his hair color".
- Falling: the follow step refused any drop deeper than MaxStepDown (kNoGround) and slid Link along every edge (only
  the Hover Boots ever let him off). plugin.cpp: with ground within 6000 units below (not swimming), the step is taken
  at his height and g_fall drops him under gravity (1500 u/s^2) each OoT frame until the ground; a step finding ground
  within reach while falling doesn't snap him down (gravity does), the ground coming up to him lands him; over the void
  the edge still holds. Logs "fall: Link steps off a ledge, N units" / "fall: landed (N units down)". No fall damage.
- Hammer: the ~21:40 half turn was wrong. FK of the two-handed slam the hammer swings with (Player_Adult_02
  LSword_Attack_Vertical1; archive 03 holds the one-handed Sword_* set) brings the head (+Z) onto the ground 1.9 m in
  front of Link, the turned head under his feet ("playing backwards"). local_rotate removed (exporter + table); the
  right hand now grips the handle at -0.22 just above the pommel knob (model z -0.33..1.45), wrist turn as the remake's
  - neither the +0.66 pull (the twist) nor the turn.
- Child hair: three adult strip copies per card (the middle one mirrored, its normal too), no extra fullness (x1).
  Eyelashes: the child's Mt_Eyelashes_01/02/03 were neutral grey (~0.36); recoloured to the brows' colour x0.85,
  their light/dark kept (make_child_hair.py). Render: work/overhaul/renders/child_hair_v5.png.
- Ocarina: the lock-on session (owner of ocarina.inl) is no longer running. 22:27 log: no pad hold while OoT's ocarina
  was out (reader: no "holding OoT's input" then; ocarina.inl WantsPad is false for OoT's own ocarina; the Skyrim
  plugin never sets kStickTurn), and OoT took the buttons (B ended it with a spin attack) - so OoT got the input but
  its song menu didn't react. Suspected: OoT's UI menus only read the pad while its own window is focused. Asked the
  user to try the menu with OoT's window focused before building anything on it.
- Deployed (Skyrim closed): DLL 06B01513 (.before-fall; DLL+PDB in work/crash_builds), model table
  (.before-hammerback), child Mt_Hairs_d/_n + Mt_Eyelashes_0x_d in both child mods (.before-hair5). Not tested in game.

## 2026-11-28 ~23:40 - Age switch watchdog, cliff-edge falls, hammer slid onto both hands, child stands to guard, swim face
- User (after a test): song lock must stay; "slingshot not fully lined up with young links hands"; "weird eye thing
  happens when young link starts swimming"; "young link still doing that crouch/duck thing instead of holding up his
  shield"; "Hammer is back to twisting links arm"; "link is still unable to fall from certain distances, especially
  when jumping"; "when switching back to adult link the model didnt switch in skyrim, the base skyrim model appeared
  with young link voicelines"; "child link is still using the bow animation for the boomerang and deku stick, the
  boomerang also doesnt show in links hand when being held".
- Age switch to adult (22:56:40): the reader swapped gear, sent the toggle (accepted, HyruleField_Adult), found adult
  Link's pose and published the adult names (checked live afterwards: 327 names, all equal to OoTBridgeJoints.txt);
  the plugin logged "OoT model hidden (no live pose)" and never "OoT Link is an adult now" - its names branch never
  ran (no "brain's joint names" line). Cause not found. Now: every names read is logged ("pose names <id>: child /
  adult / neither"), and while following with no Link model (or names not fitting the pose) for 2 s the names are
  read and judged again (up to 5 times per episode). A SkyrimSE-only crash followed at 22:57:22 (no plugin frames).
- Falls: CheckStep's wall rays ran from Link's height down toward the lower ground ahead and clipped the ledge's own
  edge, so drops within MaxStepDown read as walls; going down they now stay level (rayTo = max(aheadZ, rayFrom)).
- Hammer: no arm IK at all; the model slides 0.36 m down the left hand's grip (local translate z -0.36 m) so the
  remake's own right hand (Weapon_R at z -0.61, past the pommel end at -0.33) lands on the handle near the pommel.
- Child guard: Child_LockOn_Wait_ShieldGuard (the remake's standing lock-on shield guard, Player_Child_02, 240 f)
  baked and played full body over OoT's crouch (was Child_Guard_Crouch). .bin 23 clips, checked: 0 bytes left over.
- Swim face: swim::Overlay skips face bones (Face_Root, Eyeball, Eyebrow, Eyelid, Mouth_Root, Cheek, Lip, Nose, Teeth,
  Tongue, Ph_ ones) for adult clips on child Link (the blink overlay excepted).
- Boomerang in hand: g_boomOut was never set (only the flight window showed it); now true while RT holds it.
- Not done: slingshot alignment and the child "bow animation" with boomerang / Deku Stick (no bow clip is played for
  child Link; asked for a screenshot); OoT's ocarina menu input (song lock stays; next idea needed).
- Deployed (Skyrim closed): DLL 764B0D22 (.before-agewatch; DLL+PDB in work/crash_builds), .bin 517F233E
  (.before-guardstand). Not tested.

## 2026-11-28 ~23:55 - Biggoron Sword with a Skyrim two-hander; ocarina and slingshot findings
- User: "well get on to fixing" (open: ocarina input, slingshot alignment, child "bow animation", and from round 13
  "Link should use biggoron sword animations when 2 handed weapons are equipped").
- Biggoron: OoT picks its sword animations from PlayerStatus.EquipWeapon. Reader: new host request "equip <sword>"
  (ItemWatch._equip_sword: Kokiri / Master / Biggoron, owned per IsGet.<name>, usable at Link's age, String64 written
  value + copy, tag checked, read back; ack through the request block). Plugin: itemmenu::RequestEquip; item_tools
  BiggoronTick - adult, following: Skyrim right hand two-handed sword/axe -> Weapon_Sword_Biggoron, one-handed melee ->
  Weapon_Sword_Master; one request per change, a refusal not repeated until the weapon changes. Whether OoT applies a
  changed EquipWeapon at once or at its next sword draw/scene load is not known yet.
- Ocarina: OoT got the buttons (B put the ocarina away, a spin attack followed) but no note; longshot_options.ini has
  pad_note_l/r/a/y/x = -1 and key_note_* = 0,0 (as unbound extras like pad_sprint). Left to the user (Longshot settings
  are theirs); the song lock stays.
- Slingshot: the remake's own data (Player_Child EquipmentUserParam BowEquippedBoneName = Weapon_R, BowDrawn offsets 0;
  Weapon_Range_SlingShot BowParam DrawTrans/RotateOffset 0, OwnerBoneName Weapon_L chased by SelfBoneName Ph_Belt,
  BindStartDistance 0.3, BindChaseFrame 5) is what the bridge does; read with a small BYML v7 reader (oead stops at
  older versions; scratchpad byml_dump.py).
- Deployed (Skyrim closed): DLL 70D542DC (.before-biggoron; DLL+PDB in work/crash_builds). The reader must be
  restarted for "equip" (the running one is in the user's own terminal tab). Not tested.

## 2026-11-29 ~00:10 - Child Deku Stick held like the sword; boomerang charge overlay off
- User (screenshot again): "child link is still using the bow animation for the boomerang and deku stick" - the stick
  standing upright in both hands in front of his chest.
- FK of the remake's child holds (work/child_holds.json): Pose_DekuStick / Wait_DekuStick = both hands together at
  chest height, Weapon_L +Z straight up - the remake's own stick hold, which OoT plays (the bridge added nothing).
  Pose_Sword / Wait_Sword = left hand at his side, +Z forward (one-handed, as in the original OoT).
- item_models StickHoldOverlay: Child_Pose_Sword (baked; .bin 24 clips, checked 0 bytes over) on his upper body while
  the Deku Stick is out, off for 0.7 s after each OoT swing (actionSeq) so his stick attacks stay OoT's own.
- BoomerangAimOverlay off: its Child_Boomerang_Charge_ShieldGuard (shield arm thrust out, throwing arm back) is the
  bow-like stance; OoT plays its own Boomerang_St / Charge / Throw while RT holds the boomerang.
- Deployed (Skyrim closed): DLL (.before-stickhold; DLL+PDB in work/crash_builds), .bin (.before-stickhold). Not tested.

## 2026-11-29 ~00:30 - Falls that snapped; Skyrim crash after age switches; Longshot black screen; ocarina
- User: "longshot black screen when swapping to young link", "still not falling from certain heights link just
  instantly appears below the fall", "ocarina still not working in skyrim", "GOOD JOB HAMMER FINALLY FIXED".
- Falls: the "falling: no snap" branch added at ~22:50 sat behind the plain kOk branch and never ran, and any drop
  within MaxStepDown (300 units) was a plain step - Link snapped down, beyond the shown position's 150-unit easing.
  Now, after the slide fallback: an accepted step dropping more than kFallStartDrop (40 units; stairs ~20) starts
  g_fall at his height; while falling no step snaps him down (gravity does) and ground level with or above lands him.
  Covers walking/jumping off edges, slides onto lower ground and the Hover Boots running out.
- Skyrim crash 23:33:52 = 22:57:22's (SkyrimSE.exe+0x199FC3, a null object's +0x1F8; address library ids 13129 <-
  106339 <- 19729 <- 37178 ... 15973, none named in CommonLib, none of our code on the stack), both 40-47 s after an
  age switch. The old Link model was released 90 frames after the switch; it is now kept for the session.
- Longshot black screen (23:33:05 to young): reader side normal - gear swap read back, toggle accepted, child map
  loaded (loading=False, event=False), OoT's frames advancing and Link idle at the spawn, Longshot presenting 60 fps
  (its log ends with a ReShade crash on exit only). The 22:45 switch, same path, was fine. Cause not found.
- Ocarina: ocarina out 18 s (reader "OoT's ocarina out" / "put away"), no song came through the song lock; Longshot's
  pad_note_* / key_note_* still -1 / 0,0. Not changed (Longshot settings are the user's).
- Deployed (Skyrim closed): DLL 6B62B234 (.before-fall2; DLL+PDB in work/crash_builds). Not tested.

## 2026-11-29 ~00:40 - Longshot's ocarina note buttons set (user asked)
- User: "can you set the ocarina buttons in longshot for me" (overrides the standing "don't change Longshot's
  settings" rule for this change). Longshot closed; longshot_options.ini backed up (.before-notes); pad_note_a/x/y/l/r
  were -1, now the same pad buttons as the game's A/X/Y/L/R (pad_a=1, pad_x=3, pad_y=2, pad_l=9, pad_r=10). Keyboard
  note keys left unset. Not tested.

## 2026-11-28 ~24:00 - Navi: her voice every time, and the hint button closes her window
- User: "navi sometimes doesnt play a voiceline, also i cannot close navi's dialogue window manually i have to wait for
  it to fade out". The one logged request (23:52, "mq.unbound") showed no voice warning.
- Voice: Voice() picked a random number 00..09 for a group though only Attention00-04 exist, and PlayFile blacklisted
  a clip for the session after one failed play. Now the clips are listed once from Data\Sound\oot\navi (group ->
  names on disk), one is picked among those, the others are tried if it fails, nothing is blacklisted, each play is
  logged ("navi hints: voice Attention03") and a failed one warned.
- Closing: on the last page, fully typed, the hint button now closes the window (logged "closed with the hint
  button"); the press after that gives the next hint. While typing it still shows the page / turns it. INI comment and
  docs/NAVI.md updated (repo and deployed INI).
- Deployed (Skyrim closed): DLL F665F519 (DLL+PDB in work/crash_builds). Not tested in game.

## 2026-11-29 ~01:00 - Deku Stick, tool sounds, seeds, curved boomerang, bridge falls, water current

- Deku Stick: the sword button now swings it in Skyrim (whoosh, hit 250 ms later; OoT's stick swing never lit the sword hitbox).
- Tool sounds from the remake (mod/sound/oot/items, 13 wavs via tools/make_drop_sounds.py): bow draw/release, hammer swing/ground hit, slingshot charge/release, stick whooshes.
- Slingshot seeds: 1800 -> 3000 u/s, drawn at scale 1.2.
- Boomerang: curved flight (quadratic bezier, out to Link's right, back on the other side); aim pose Child_Boomerang_Charge instead of the bow. Hits: creatures (not ActorTypeNPC, not boss, not giant-sized) are paralyzed with a light hit; people, bosses and giants take a harder hit and flinch (user's choice, 2026-11-29).
- Child shield guard overlay is upper body only, so he walks/jumps/dodges with the shield up.
- Falls: no instant landing at the same height (floating off bridges); the fall only ends on ground at or above Link.
- Swimming: water current zones (ExtraWaterCurrentZoneData.linearVelocity, capped 400 u/s) drift Link through the swim step check.
- Deployed DLL 735b558d470f, OoTBridgeLinkAnims.bin (25 clips), sound/oot/items; backup work/deploy_backups/20261129-000019.

## 2026-11-29 ~00:10 - Ocarina: the note bindings came after the last Skyrim test
- User: notes play in OoT itself. Timeline: Skyrim's last log 23:52, longshot_options.ini note bindings written 23:53,
  so "ocarina still not working in skyrim" was from before the notes were bound; not retested from Skyrim yet.
- ocarina.inl OnInput: while OoT's ocarina is out (kOcarinaOut), gamepad buttons stop at the ocarina, so the bridge's
  own handlers (lock-on, Navi's hint, tools) don't act on note presses. OoT still reads the pad itself.
- Deployed (Skyrim closed): DLL 43a923f7f742 (DLL+PDB in work/crash_builds). Not tested.

## 2026-11-29 ~00:15 - The ocarina in Link's hands
- User: "will the ocarina appear in links hands in skyrim when i press the dpad button? last time it wasnt" - the bridge
  had no ocarina model at all.
- tools/export_item_nifs.py: ocarina_fairy (Item_Ocarina_Fairy) and ocarina_time (Item_Ocarina_Time), rigid on their
  Skl_Root, on Weapon_L with model frame = joint frame. FK of the remake's Ocarina_Child_StartWait (Player_Child.anim):
  on Weapon_L the mouthpiece (+Y) is 4 cm from Lip_Up, the other hand on its far end; on Weapon_R 6 cm off to his
  right. Weapon_L is also the remake's SubToolEquippedBoneName. The adult's pose not checked.
  Re-ran export_hook_parts / export_sling_nif after it; the model table only gained the two ocarinas.
- item_models.inl: shown while ootocarina::InHands() (OoT's ocarina out, or ours); the Ocarina of Time when OoT's d-pad
  ocarina is 2, else the Fairy Ocarina. OoT's own playing pose holds it.
- Deployed (Skyrim closed): DLL db2c88bde3a4, OoTBridgeItemModels.json, meshes/textures oot/items/ocarina_*. Not tested.

## 2026-11-29 - Navi: hints from the tracked quest, and the remake's HUD Navi icon
- User: "can you make navi hints based on your selected quest in your quest log, if not in a dungeon puzzle" and
  "change the navi UI icon to an actual icon of navi instead of just the letters typed out".
- Quest log (navi_hints.inl AddQuestLog): the quest = the owner of the newest PlayerCharacter objective instance that
  is kDisplayed and whose quest IsActive() (tracked in the journal); each of its shown objectives is one hint line:
  the objective's NNAM text (<Alias=...> -> the alias ref's display name via GetAliasedRef, else the alias name split;
  <Global=...> -> the global's value; "(Optional)" -> questLog.optional) plus where its marker points: each target's
  alias ref, outdoors in Link's worldspace itself, else the worldLocMarker of its location or a parent -> compass
  direction + distance (70 units = 1 m; under ~20 m "really close"); Link indoors -> "It's in <location>". Score 950
  (first) - in a location with LocTypeDungeon at depth 0-1 290 (after the dungeon's own >= 300 hints, before the
  generic ones), in combat at most 350; the hint files' hints for that quest move to just after it. No engine calls
  beyond CommonLib's inline ones (GetAliasedRef reads refAliasMap). Wording: a "questLog" object (text, target,
  targetNoWhere, targetInside, targetHere, optional, voice) in any hint file, later keys win; defaults in
  00_General.json. INI [Navi] NaviQuestHints=1. NaviHintDebug logs the tracked quest.
- Icon: the remake's HUDNaviIcon pieces (exported/UI_Common: Sh, Body_Sh, Body, Flare_00 glow, Flare_01 rays,
  Flare_02 ring) -> new tools/make_navi_icon.py -> textures/oot/hud/navi_icon.dds (768x128, premultiplied; build_assets
  s_sprites runs it). The "wants to talk" prompt is the icon (talk-colour glow, rays turning, bobbing, D-pad arrow)
  and her window's name tag is the icon (idle-colour glow). Composite checked offline: an additive glow over the body
  washed the wings out, so glow/rays stay behind her. Without the DDS the old text tags are drawn.
  Also seen in exported/UI_Common: MessageWindowNaviBase/Glow (Navi's own message window, white, tinted at runtime -
  colours unknown, not used yet) and BalloonWindowNavi.
- Deployed (Skyrim closed): DLL FFD30160 (DLL+PDB in work/crash_builds), navi_icon.dds, 00_General.json
  (.before-questlog), NaviQuestHints merged into the deployed INI. Not tested in game.

## 2026-11-29 ~01:00 - Cutting grass with the sword, with OoT drops
- User: "can you work on making a system in skyrim that lets me cut grass with melee attacks and it would have the
  chance to uncover pickups like hearts".
- New src/grass_cut.inl (ootgrass), follow mode only (the pickups are oot_drops.inl's, hung under Link's root). Runs on
  OoT's attack hitbox going live (plugin.cpp hitSeq -> ootgrass::OnHitbox, queued to ootgrass::Tick after
  ootdrops::Tick): sword slash/stab/jump/spin and the tools' swings (Deku Stick, hammer); not while the bow is busy.
  Reach as OoTSwordHit: SwordReach within SwordArc in front, SpinReach all around.
  - Placed plants: TES::ForEachReferenceInRange; STAT/TREE/FLOR/MSTT whose model path has a plant word (grass, shrub,
    bush, fern, weed, reed, cattail, thistle, groundcover, undergrowth, bramble, nettle, heather, clover, sedge, brush)
    and no skip word (rock, mushroom, nirnroot, stump, trunk, log, branch, root, ivy, vine, cliff...), widest bound <=
    GrassMaxSize; cached per base form; the first 60 cuttable models are logged ("grass: cuttable"), and swings that cut
    nothing log the non-grass models in reach (for GrassWords). Cut = Get3D()->SetAppCulled(true) (not saved); a
    harvestable one (TESProduceForm, not kHarvested) is harvested first via ActivateRef(player) unless
    IsCrimeToActivate (owned crops are left uncut). Regrow: the cell reloads (Get3D changes), or GrassRegrowSeconds
    later with Link GrassRegrowDistance away; follow off puts every plant back.
  - Landscape grass can't be hidden (instanced per cell, no per-blade object; a generation hook a la Grass Control
    would also miss precached grass): with LandGrass=1, 3 points across the slash (8 for a spin) at 0.7 x reach whose
    TES::GetLandTexture has a grass list are "cut" once per 2 m patch (until regrow) - leaves fly and one roll on the
    "land grass" table per swing. The blades stay.
  - Effects: the remake's Obj_Plant_Grass_A_02_fracture split into its 20 leaf clumps (tools/export_drop_nifs.py
    grass_bits(): connected triangles on welded positions, each a shape bitNN centred on itself, two-sided) ->
    drop_grass_bits.nif, flung out/up, tumbling, fluttering down (fall capped 110 u/s), shrinking out at 1.6 s;
    Obj_Plant_Grass_A_03 -> drop_grass_stub.nif, the ring of leaves left where a plant stood (GrassStubs);
    sounds SE_Obj_PlandGrass_Vanish00-02 (+ Shake01/02 extracted, unused) from bank Obj_Plant_Grass_A_01
    (tools/make_drop_sounds.py). export_item_nifs.write_nif gained two_sided=.
  - Drop tables (oot_drops.inl Source kGrass / kLandGrass): grass nothing 50, flexible 18, green 17, heart 8, ammo 4,
    blue 3 (each plant rolls); land grass nothing 84, flexible 7, green 6, heart 3 (once per swing). Flexible = OoT's
    rule (heart at <= 5 hearts of health...), so a hurt Link finds hearts more.
  - export_drop_nifs.py with a key filter now merges into the model table's "drops" instead of replacing it.
- INI [Grass]: GrassCutting, LandGrass, GrassStubs, GrassHarvest, GrassRegrowSeconds=300, GrassRegrowDistance=1500,
  GrassMaxSize=450, GrassWords=, GrassSkipWords=.
- Deployed (Skyrim closed): DLL F9B059F2 (DLL+PDB in work/crash_builds), drop_grass_bits/stub.nif + textures, the
  grass WAVs, OoTBridgeItemModels.json; [Grass] appended to the deployed INI (its other settings left as they were).
  Built clean; not tested in game.

## 2026-11-29 - Navi: stage-by-stage quest hints for Skyrim
- User: "can you generate some hints for the quests in skyrim, it should also work by quest stage, not just the quest
  in general".
- Stage data read from the user's Skyrim.esm: every QUST's INDX stages with their journal entries (CNAM ->
  skyrim_english.dlstrings from Skyrim - Interface.bsa, QSDT bit 1 = completes) and objectives (NNAM). New
  15_SkyrimQuests.json: 147 hints over 54 quests - main quest MQ101-MQ305 (+ MQ105Ustengrav), Companions C00-C06,
  College MG01-MG05/MG07/MG08, Thieves Guild TG00-TG09 (TG08A/B), Dark Brotherhood DB01-DB11 - each from a journal
  stage up to just before the next one (checked: no gaps, no overlaps per quest; check_navi_hints: 271 hints across
  the files, 0 problems; place facts in the texts checked against the LCTN parents). The whole-quest mq.*/guild.*
  hints left 10_Skyrim.json (mq.bleakfalls.here, place + quest, stays).
- navi_hints.inl: a quest condition with only stages now means the running quest (running defaults to true unless
  "running" or "completed" is given); stage-limited quest hints score +50 over whole-quest ones, and for the tracked
  quest they sit right after the quest-log hint, before its whole-quest hints. docs/NAVI.md: stage hints section.
- Deployed (Skyrim closed): DLL 04B51042 (DLL+PDB in work/crash_builds), 10_Skyrim.json (.before-stages),
  15_SkyrimQuests.json. Not tested in game.

## 2026-11-29 ~00:55 - Navi is a light source (glow layers + a real point light)
- User: "redesign how navi looks in skyrim, she should be a light source like in oot, she looks very flat".
- tools/export_navi_nif.py: the single lighting-shader glow quad is gone; her light is now unlit additive
  BSEffectShaderProperty layers: Navi_Fur (her fur shell back, unskinned under Head, x1.25, the remake's fur noise
  Mt_Body_Npc_Navi2_Alb, falloff faint face-on / bright at the rim), and under NaviHalo (billboarded) Navi_Core (white-hot,
  0.075 m, 0.05 m toward the camera), Navi_Glow (0.2 m), Navi_Aura (0.55 m, soft effect depth 25), NaviFlare/Navi_Flare
  (four-point star glint, 0.34 m). Generated textures navi_core/glow/aura/flare/fur_d.dds (one per layer so no effect
  material is shared). Body emissive 2.0 (was 1.2), wings 0.5 (was 0.35).
- export_nayru_nif.fix_effect_shader now fixes every effect shader block (any texture path length: prefixed when the
  source texture's sized string starts 40 bytes in); 5 blocks fixed in navi.nif, fields read back right.
- plugin NaviFrame: tints every layer each frame (BSEffectShaderMaterial baseColor; core 80% white, glint 45%, fur 20%;
  body emissive 55% white), breathes them (two sines, halo scale +-), spins/twinkles the glint; NaviLightFrame hangs an
  NiPointLight under her node (world scale 1) registered with shadowSceneNode[0] (dynamic, no shadow, neverFades),
  colour = her colour (lit red over enemies), re-registered if the scene dropped it (checked each second), removed in
  HideNavi. Log "navi: light on/off", "navi: model built ... N light layers, glint yes".
- INI [LockOn] NaviLight=1, NaviLightRadius=320, NaviLightStrength=1.3, NaviGlow=1.0, NaviPulse=1.0.
- Deployed (Skyrim closed): DLL E608BE99 (DLL+PDB in work/crash_builds; built from the shared tree, so it carries the
  other sessions' edits as of 00:48; the Navi-hints session deployed the same build at 00:48:50, so the DLL's
  .before-navilight is this build too - the DLL from before it is F9B059F2 in work/crash_builds), navi.nif + navi textures (.before-navilight for nif/glow), INI keys
  merged into the deployed INI (.before-navilight). Built clean; not tested in game.

## 2026-11-29 ~01:00 - Round 15: tool clips, ocarina notes, nocked arrow back, shield vs projectiles, feet on slopes, bombs past edges, Biggoron request
- User (after the 00:12-00:30 run): boomerang throw "still shoot a bow"; ocarina "inputs are still not being tracked in
  skyrim"; child Deku Nuts have no animation; nocked arrows gone, no bow draw sound; the shield only blocks melee; small
  drops still don't fall; floating on some ground (screenshot: a sloping rock); no Biggoron Sword with a two-hander;
  black holes in the sleeves in motion; then "bombs have no sense of edges either"; "use the xbox layout".
- Clips: Child_Boomerang_Throw / _Catch / Child_DekuNut_Throw baked (work/link_child_anims.json + bake_link_anims.py;
  .bin 28 clips, checked 0 bytes over). itemtools::PlayChildShot at the throw, the catch and a child Deku Nut;
  item_models ChildShotOverlay plays them over the upper body.
- RT race: the Deku Nut press 0.3 s after the pick read the old RT (SlingShot) - the reader answers before its item
  block catches up - and opened the slingshot (its bow-like stance). itemmenu::RtJustPut (1.5 s) wins over the block.
- Ocarina: Longshot reads the pad itself in the background (B and swings reach OoT). The remake's OcarinaKeyAssign
  caption icons ([1:4:14][1:4:15][1:4:0d][1:4:28][1:4:0a]; font unscrambled, XOR a6018502) read as L R Y X A
  (0x14/0x15 L/R, 0x0a A, 0x0d Y, 0x28 the put-away button = X; an inference: the icon enum table wasn't found), in
  Longshot's positional pad = Xbox LB RB X Y B for low D, F, A, B, high D. ocarina.inl: while OoT's ocarina is out
  those presses go onto our staff, and a learned song on them goes on here at once (OoT's song-lock report then finds
  it going and is skipped). INI [Ocarina] OoTNoteButtons=LB,RB,X,Y,B (repo + deployed INI) to correct the order.
- Nocked arrow: my 00:08 export_item_nifs.py run rewrote OoTBridgeItemModels.json without export_drop_nifs.py's
  "nocked_arrow" key (only "items" was compared), so the Steel Arrow fallback was shown with 6 of 7 shapes hidden.
  export_drop_nifs.py re-run: nocked_arrow back (drops also gained grass_stub/grass_bits from the grass session).
- Bow draw sound: it sat on the old kDrawing path the RT bow never enters; now on the RT press with the bow.
- Shield: ShieldStopProjectiles while the block is up - arrows, missiles, flames, cones, beams, grenades within 220
  units, in front (75 deg), coming at Link and not his: Projectile::Kill.
- Ground: footplant (plugin.cpp, after the pose) - ground under each foot vs the root; the model goes down to the lower
  foot (<= 45 u, up 15) and the other leg is bent onto its ground (two-bone IK Leg_1/Leg_2, foot keeps its world turn);
  off while falling, jumping, swimming, climbing. kFallStartDrop 40 -> 26.
- Bombs: GroundZ answered "no ground within 600" with the asked height, so a bomb past an edge landed on air.
  GroundZOr (2000 u, else keeps falling) in the bomb's flight.
- Biggoron: requestValue is char[24]; "equip Weapon_Sword_Biggoron" (27) arrived cut and was refused silently (the save
  has IsGet.Weapon_Sword_Biggoron = 1). The host sends "equip Biggoron"; the reader adds Weapon_Sword_ (or matches a
  cut full name) and logs a refusal. Needs the reader restarted.
- Crash 00:30:46 = the 22:57 / 23:33 one: SkyrimSE+0x199FC3 is a BSSpinLock guard (id 13129) on a null object's +0x1F8
  lock, from id 106339 <- 19729 ...; none of ours on the stack; this time 12 min after the last age switch. Not solved.
- Sleeves: the shapes are already double-sided (flags2 0x8011); Skyrim lights a back face like its front, so inner
  sleeve faces show near black when the cloth opens - a guess, screenshot asked for before rebuilding the model.
- Four other sessions (UI redesign, grass cutting, Navi light, Navi hints) work in the same tree; this build carries
  their current source. Deployed (Skyrim closed): DLL 53ffb443004e (DLL+PDB in work/crash_builds), .bin, model table,
  backups *.before-round15. Not tested.

## 2026-11-29 ~01:10 - Shield: physical projectiles only, stamina per block
- User: "shield should not stop spells and dragon breath, that should be exclusive to the mirror shield when we add that
  in, when it blocks stuff like arrows it should drain stamina also".
- ShieldStopProjectiles: arrows / bolts and thrown missiles / grenades that carry no spell (rt.spell null); flames,
  cones, beams and spell missiles pass (for the Mirror Shield later). Each stop costs 10 + 0.5 x the shot's damage in
  stamina (DamageActorValue); without that much the arrow gets through. A stopped projectile is charged once (2 s
  memory by form ID).
- Deployed (Skyrim closed): DLL 476f1d665274 (DLL+PDB in work/crash_builds). Not tested.

## 2026-11-29 ~01:05 - Skyrim horses ridden like Epona
- User: "can you work on making horses work like how epona does in the oot remake when follow mode is on in skyrim".
- New src/epona_ride.inl (namespace epona), included in plugin.cpp's riding block; FollowTick's mounted branch tries
  epona::Tick first and keeps the 11-27 RideTick (OoT Link's steps steer) when no XInput pad is connected or EponaRide=0.
  - Left stick read straight from XInput (OoT keeps the pad): x turns the horse (SetHeading, EponaTurnDeg at full
    stick, x0.8 at canter, x0.6 galloping), y is her pace into PlayerControls moveInputVec, eased (EponaAccel up,
    EponaDecel down, twice that reining in); sideways alone walks her round; stick back from a stand backs up
    (EponaBackPace). Slack reins while the item menu / ocarina / magic menu / a Skyrim menu has the pad.
  - A (activate path, now checked before OoT's own prompt while mounted): moving = spend a carrot, ActionSprintStart for
    EponaSpurSeconds (more spurs carry it on, capped at two lengths), horse stamina held full meanwhile; at a stand =
    engine dismount. No carrots: nothing. Carrots grow back one per EponaCarrotRefill s, EponaRefillDelay s after the
    last spur. HUD A label "Faster" / "Get off".
  - Carrot gauge, top centre (oot_hud.inl calls epona::DrawCarrots): textures\oot\hud\carrots.dds from the remake's
    HorseGaugeIcon_00 / Base / Outline / Sh (tools/make_horse_hud.py, in build_assets' sprites step); a carrot pops when
    spent or regrown.
  - Auto jump at pace > 0.7: low ray at +45 hits 40+ u ahead, +165 clear past it, its top 40..140 u, ground 110 u past
    the face lower than the top less 30 (fence / rail / log, not a hillside). AACT ActionJump looked up by editor ID,
    run on the horse, else the rider; 1.5 s apart.
  - Camera: in the kMount camera state, freeRotation.x eased to 0 (behind her) while she moves (EponaCamera).
  - Voices (tools/make_link_voices.py): horse_spur = Vo_PlAdult_HorseSpurs_*, horse_ride, horse_getoff; the horse's own
    horse_neigh (SE_HorseCmn_Vo_Neigh_00, SE_Horse_Neigh_00; every third spur, 0.55 s after "Hyah!") and horse_excite
    (WaitExcite, every other jump), written for both ages. Child Link has no horse lines (silent spur).
  - sneak.inl counts Epona riding as riding.
- INI [Epona] (repo + deployed). Deployed (Skyrim closed): DLL cb7eb9086ff4 (DLL+PDB in work/crash_builds),
  carrots.dds, 15 horse WAVs, OoTBridgeVoices.txt; backups *.before-epona. Built clean; NOT tested in game. Unverified:
  moveInputVec / SetHeading driving a ridden horse (the old steering relied on the same, also untested), ActionJump on
  a ridden horse, freeRotation in HorseCameraState. Log lines start "epona:".
- Left out: horseback archery (the bow tool is off while seated/mounted and A puts the bow away, which clashes with the
  spur), Z-targeting on horseback.

## 2026-11-29 ~01:30 - Sprint speed + stamina; sneak: no first person, a walk under the crouch
- User: "when sprinting in oot it doesnt feel like im sprinting very fast in skyrim, can you fix that and add a stamina
  cost when sprinting in skyrim"; then "fix sneak, the animation is still bad and it forces me into first person
  because of the button binding".
- Sprint (new src/sprint.inl): the log has OoT's run at 5.4-5.8 m/s and its B-sprint at only 6.1-6.8 (~1.2x), while
  Skyrim's sprint is ~1.5x its run. While B (SprintButton 0x2000, XInput) is held, Link moves >= 0.6 x RunSpeed, OoT
  has the pad and nothing else wants it (not in an event, swimming, sneaking, seated, riding), follow steps are
  SprintBoost (1.35) x OoT's and Skyrim Stamina drains SprintStaminaPerSecond (10) with its regen held (1 s after).
  At 0 stamina: winded, OoT's pace until B is let go (regen delay 2 s). Log lines "sprint:". INI keys repo + deployed.
- First person: Skyrim's pad binds Toggle POV to R3 (= Link's sneak), and the camera states (third person, first
  person, horse) take Toggle POV themselves, around the TogglePOVHandler hook. New CameraStateHook refuses a gamepad
  Toggle POV in those states while OoT has the pad; backstop: following with OoT on the pad, first person is forced
  back to third (log "camera: Skyrim went first person").
- Sneak pose: OoT kept its run cycle while Skyrim moved Link at 0.5 of its pace, so the legs ran in place under the
  crouch. New host flag kSneakWalk (protocol.h, bit 4): the reader's StickTurn thread then feeds OoT the left stick
  capped to 0.4 (a walk), unturned unless kStickTurn too; with the reader confirming (guest status kStickTurned) sneak
  steps are 1:1 with OoT's walk, else the old 0.5. Crouch 0.18 of the leg (was 0.14) now that the legs walk.
  The reader must be restarted for the walk cap.
- Built clean; deployed (Skyrim closed): DLL 9aede16846a9 (DLL+PDB in work/crash_builds), backups *.before-sprint
  (DLL and INI). Includes the other sessions' current source. NOT tested in game. Unverified: PlayerCamera asking the
  state's CanProcess before Toggle POV (the backstop covers it if not); OoT's walk threshold at stick 0.4.

## 2026-11-29 ~01:10 - UI redesigned as the remake's (HUD, Items screen, Thu'um tab); classic hearts
- User: "completely redesign the UI you made to resemble the oot remake even more", with screenshots of the remake's
  HUD and its Items / Equipment / Collection screens; then "i want the hearts from the classic hearts mod in the mod
  folder instead of the hearts currently implemented".
- Reference data: the remake's layouts (romfs UI/Layout2Archive/Common.blarc = SARC of "BFFH" Layout2 files,
  Nintendo.Ui.ResModels.LayoutResData). Pane records decoded far enough for geometry: array table at +0x118 (names,
  pointers, hashes, count), pane = rot[4] scale[2] trans[3] (y up, 3840x2160 canvas, centre origin) sibling parent
  w h ... flags. PaItemMenu_00: 24 Pa_ItemIcon_NN cells (PaItemMenuBtn_00 parts, ItemPattern picks the shape anim);
  positions match the screenshot except the hammer and the arrow bars (moved by the pattern anim; taken from the
  screenshot). PaItemMenuBtn_00 uses MenuBtnBase/Line/Equip/CursorLine/CursorGlow_00..13. The cursor textures are
  filled masks (the line is cut in a shader): the ring is made by subtracting the shape.
- New tools/make_oot_menu.py (in build_assets' sprites step): menu.dds (cells idle/gold/cursor, MenuBgA_00's Items
  section, MenuHeader_00, tabs, glyphs, NinDev-NumberDeco digits, HUD's SelectEquipBase / SelectItemBase / MpGauge /
  Navi), menu_icons.dds (icons 256 px, *_PouchIcon poses for cells), OoTBridgeMenuUI.txt (sprites, cells, layout
  numbers), OoTBridgeMenuText.txt (names and captions from Mals ActorMsg/PouchContent.msbt). --preview writes
  work/ui/menu_preview.png and hud_preview.png.
- New src/menu_ui.inl: the menu frame (header with small hearts, magic, tabs, rupees), Items page (cells on the remake's
  layout, cursor moves to the nearest cell that way), Thu'um page, info panel. item_menu.inl's cursor is now a cell
  index; Lens of Truth and the boots are no longer in the grid (the remake keeps them on d-pad up / down); the
  trade-item and amiibo cells hold Skyrim's health / magicka potions. oot_hud.inl's Draw rewritten (Epona's carrots and
  A word kept): magic bar, d-pad (Lens up, ocarina left, Navi right, boots down, lit while on), RT box, X box, A bar,
  rupees for 3 s after a change. hearts_hud.inl: remake spacing (0.89 / 0.69 of a heart), DrawHeartsAt for the menu;
  INI heart defaults 0.041 / 0.0417 / 0.031 (repo + deployed).
- Hearts: "Classic HUD Hearts" (<game>\mods) only changes HeartW_00 in Common bntx. make_hud_hearts.py --src;
  build_assets --hearts-mod "<mod folder>" (saved in ootr_paths.json) dumps it to exported/UI_Common_hearts.
- Built clean; deployed (Skyrim closed): DLL, menu.dds, menu_icons.dds, hearts.dds, OoTBridgeMenuUI/Text.txt. Includes
  the other sessions' current source. NOT seen in game yet. Log lines "menu ui:".

## 2026-11-29 - Defeated enemies drop OoT pickups, weighted by what Link needs; tables by age
- User: "add a function where a defeated enemy has a chance to drop an oot based pickups, the drop chance should be
  weighted by your inventory (hearts wont drop if you have full hearts, magic bottles wont drop if you have full magic
  ect.)"; then "the tables should also be slightly different for adult link and child link".
- src/oot_drops.inl: a TESDeathEvent sink (registered with the destruction sink). A kill counts when the player, a
  follower or a summon made it, or the dying actor was hostile to the player; not followers, not summoned creatures,
  within EnemyDropRange (4096) of the player, once per actor (the event comes twice). Drops only while following, as
  the other drops (the pickups hang under Link's root).
- Tables (kEnemyTable, child / adult base weights): green 30/24, blue 8/12, red 1/3, heart 24/20, small magic 6/9,
  large magic 2/4, arrows 0/18, Deku Seeds 14/0, Deku Nuts 10/5, Deku Stick 8/0, bombs 4/10; nothing 90 / EnemyDropRate.
  Each weight x EnemyNeed: rupees 1; heart 0 at full health, else 0.4 + 1.6 x missing fraction; magic the same on
  magicka (large jar only below 75%); ammo 0 unless owned, usable at Link's age and the bag not full, else
  0.3 + 1.7 x empty fraction of the bag. Without OoT's data only adult arrows (they also give Skyrim arrows). So the
  less Link needs, the rarer a drop. Tough enemies (level >= the player's): nothing x0.6; dragons: three picks, never
  nothing, spread 80 units around.
- Bag capacity: ItemSlot.pad is now ItemSlot.capacity (items.h; same size and layout): the reader writes the ammo
  cells' bag capacity (largest bag owned, the same _cap the "add" requests clamp to); 0 = unknown, then OoT's smallest
  bag is assumed. The reader must be restarted for it.
- INI [Drops]: EnemyDrops=1, EnemyDropRate=1.0, EnemyDropRange=4096. Log lines "drops: <name> defeated (...)".

## 2026-11-29 ~01:20 - Young Link: no two-handers, no horses
- User: "add in some function the stops child link from equipping 2h weapons or riding horses in skyrim".
- item_tools ChildLimitsTick (every frame while following as the child): a greatsword / battleaxe / warhammer /
  crossbow in either hand is unequipped (ActorEquipManager::UnequipObject), and if he is mounted anyway he is taken off
  with the engine's dismount (EngineDismount, once a second); HUD message, at most once a second.
- plugin.cpp ActivateInFront: A on a horse as the child is refused with a HUD message.
- Deployed (Skyrim closed): DLL dcf33a2d26a3 (DLL+PDB in work/crash_builds). Not tested.

## 2026-11-29 ~01:18 - Stamina wheel (BotW / TotK / Skyward Sword) instead of Skyrim's stamina bar
- User: "replace the skyrim stamina bar with a botw/totk/skyward sword style stamina wheel".
- oot_hud.inl: SetSkyrimMagickaHidden also hides _root.HUDMovieBaseInstance.Stamina while the OoT HUD is up.
  UpdateWheel (main thread): Skyrim Stamina / max; Link's head (player pos + 0.85 x height) projected with
  WorldRootCamera (as the lock-on arrows), smoothed; shown while below full, 0.8 s after full then a 0.4 s fade;
  "exhausted" from 0 stamina until full (red, pulsing), as BotW. DrawWheel: thick inner wheel = first 100 stamina,
  thin outer ring = the rest (a full circle = 200 more, or all of it past that), outer empties first; 120 segments,
  one sprite turned about the centre, the last one fading with the remainder. Layout: L hud.wheel (diameter 0.078 H,
  0.085 H right of the head). Art: make_oot_menu.py wheel_sprites() (drawn: the remake has no wheel).
- Built clean; deployed (Skyrim closed): DLL, menu.dds, OoTBridgeMenuUI.txt. NOT seen in game. Unverified: the HUD
  movie's Stamina path (the log says found / NOT found on the first hide).

## 2026-11-29 - Need weighting for every drop; arrow pickups: last plain arrow, max 50
- User: yes to weighting pots / grass drops like the enemy ones; then "for arrow pickups, max arrows should be 50 and
  when you pick up arrows it should restored whatever your last equipped arrow was, if assuming you dont find a magical
  type arrow".
- oot_drops.inl: EnemyNeed is now Need, used by all drops. Choose (breaks, grass): heart / small magic / firewood ammo
  weights x Need, "nothing" unchanged (fewer drops when Link needs less); AmmoFor weights each owned ammo by Need (owns
  none for his age: green rupee as before; all bags full: nothing); Flexible no longer gives a heart at full health
  (it did with 5 or fewer containers). Child Link without OoT's data no longer gets seeds / nuts / sticks.
- Arrows: WatchArrow (every frame) remembers the last plain arrow equipped: not a bolt, not non-playable, not magical
  (projectile with an explosion: elemental / Auriel's arrows). RestoreArrow: that, else the equipped one if plain, else
  Iron Arrows. A pickup adds up to 5 of it, never past 50 carried (kMaxArrows); if no ammo is equipped it equips them.
  The arrow pickup's need is now Skyrim's count of that arrow vs 50 (OoT's count is held up by the reader while
  following), also in Flexible (< 6). OoT's count still gets +5 through the reader.
- Built clean; deployed DLL + INI comment to the MO2 mod (Skyrim closed). NOT tested in game.

## 2026-11-29 - Player hitbox the size of child / adult Link while following
- User: "make skyrim player hitbox match child/adult link when follow mode is on".
- New src/player_hitbox.inl (hitbox::Tick every frame after MainThreadTick): while g_engaged and not seated / riding,
  the player's refScale is set with the engine's SetScale (Papyrus SetScale's function: capsule, skeleton hit shapes,
  reach, AI aim height; cached height cleared) so its height = LinkHeightAdult 1.68 m / LinkHeightChild 1.08 m x Scale.
  The player's height at refScale 1 (race / NPC height x bounds) is measured when it first applies; the earlier
  refScale is put back on follow off, seated / riding, HitboxMatchLink=0, and on kSaveGame / kPreLoadGame (a save
  never keeps the small player). Dead: left as it is. Log: "hitbox: ..." with the capsule's scale / actorHeight, again
  a second later (to see whether the capsule followed).
- Link's model keeps his size: LinkModelFrame sets the root's local scale to Scale/70 / the player 3D's world scale;
  the OoT jump lift is divided by it; PlaceGear uses Scale/70 (gear stays Skyrim's size). Navi was already compensated.
  Side effect: with a race height other than 1.0, Link is now exactly Scale/70 too (was x race height).
- INI [Follow]: HitboxMatchLink=1, LinkHeightAdult=1.68, LinkHeightChild=1.08.
- Built clean; deployed DLL + the 3 INI keys to the MO2 mod (Skyrim closed; *.before-hitbox). NOT tested in game.
  Unverified: that the capsule resizes at once (log), the third-person camera height at the smaller scale.
- 02:15 Stamina wheel seen in game (log: stamina meter found; ran out -> red). User: "too large and too close to the
  player": L hud.wheel diameter 0.078 -> 0.052 H, offset right of the head 0.085 -> 0.15 H (layout txt only, deployed).

## 2026-11-29 - Navi's light dimmer indoors, smaller
- User test of the light build (screenshot in the Bannered Mare): "navi is too bright indoors and the light radius of navi
  needs to be smaller" (her core read as a big blown-out white blob).
- Defaults: NaviLightRadius 320 -> 180, NaviLightStrength 1.3 -> 1.0, NaviGlow 1.0 -> 0.7.
- New INI [LockOn] NaviIndoorGlow=0.45, NaviIndoorLight=0.5, NaviIndoorRadius=0.75: multipliers while the player is in an
  interior cell (eased over ~0.5 s); her body/wing emissive also x0.65 indoors.
- navi.nif sprites smaller and less hot: core 0.075 -> 0.06 m (brightness 2.5 -> 1.6), glow 0.2 -> 0.15 (1.5 -> 1.2),
  aura 0.55 -> 0.36 (0.45 -> 0.3, soft depth 20), glint 0.34 -> 0.26 (0.9 -> 0.8).
- Deployed (Skyrim closed): DLL md5 fca612af (.before-navidim; the linker kept PDB GUID E608BE99, so
  work/crash_builds/E608BE99... now holds this build's DLL+PDB), navi.nif (.before-navidim) + textures, INI keys updated
  in the deployed INI. Not tested in game.
- 02:20 A prompt (user screenshot: Skyrim's "Mine / Iron Ore Vein" still showed, ours read "A:"): ActionText starts
  "A: ", and the HUD cut it at the first space. The HUD prompt now uses the base object's GetActivateText (markup
  stripped; verb / name on its two lines; ActionText as fallback): "Mine  Iron Ore Vein  (A)", the verb red when
  IsCrimeToActivate. UpdatePrompt sends Skyrim's HUD an empty crosshair target while OoTHud is on, so Skyrim's prompt
  stays hidden (with OoTHud=0 it names the target as before). Built clean, DLL deployed; not seen in game yet.

## 2026-11-29 ~02:30 - Epona riding, first test fixes
- User (screenshot, 02:14 ride): carrots sat over the compass ("the horse stamina bar should be at the bottom"); "when
  mounting a horse i cannot control the horses direction or the camera at all".
- Log of that ride: pace, spurs, backing up and one auto jump (ActionJump = 00013006, run on the horse) all worked, so
  the stick reaches the plugin; turning by mount->SetHeading did not steer. After the first spur's gallop, every later
  spur logged "gallop refused" every frame. A at a stand never got off: EngineDismount's prologue check wanted 55 53 56
  57, but ID 37906 in 1.7.104 starts 40 55 53 56 57 (REX push rbp; disassembled from SkyrimSE.exe through the format-5
  versionlib: rva 0x6AC260, takes the Actor in rcx) - so the ride restarted the next frame.
- Fixes (epona_ride.inl, plugin.cpp):
  - Turning now goes through Skyrim's own rider input, moveInputVec.x = stick x (x0.8 canter, x0.6 gallop). The first
    0.6 s of a held full turn is a probe: if her heading didn't move 0.15 rad, horse AND rider are SetHeading'd
    directly from then on. Logged "epona: Skyrim's own stick turn ...", plus a once-a-second stick/heading line.
  - Right stick (XInput) pans the horse camera (freeRotation.x, EponaCameraTurnDeg) and tilts it (freeRotation.y,
    clamped, EponaCameraInvertY); behind-her recentring only after EponaCameraRecenter s without the right stick.
  - Gallop: counted as on if the horse is still sprinting; otherwise tried 0.3 s apart (player, then horse), logged
    once a spur.
  - EngineDismount accepts the REX prefix.
  - No follow prompt while mounted (it found the horse itself: "Talk (crime) - Horse").
  - Carrots at the bottom centre (EponaCarrotsY 0.94).
- Deployed (Skyrim closed): DLL ddac6ca79cd4 (work/crash_builds), [Epona] section of the deployed INI replaced from the
  repo's; backups *.before-epona2. Built clean; not tested.

## 2026-11-29 ~02:20 - Grass cutting: smaller leaves, no stub ring, more plants
- User after the first in-game try (3 screenshots): the flying leaves "too big and thick"; "some odd flower thing
  appears when grass is cut ... i dont want that"; a snowy bush and a farm's garden plants couldn't be cut.
- Log: cutting worked on Landscape\Plants\*Shrub*/*Fern* (rupees dropped); not grass near: Plants\FloraSnowberry01Snow.nif
  (the snowy bush) and Landscape\Plants\Thicket01.nif; the garden was owned flora (skipped as a crime) - its swings
  weren't logged (the 20-line cap for empty swings), now every swing with non-grass in reach logs it (with form type).
- grass_cut.inl: any model under a plants folder (Plants\..., ...\Plants\...) counts, plus words thicket, flora, berry,
  flower, lavender, crop, cabbage, potato, leek, wheat, gourd; "mountain"/"cliff" out of the skip words (they
  skipped MountainFlower). Owned harvestables are now cut but not harvested (no theft, still a drop roll).
  Leaves: scale 0.25-0.45 (was 0.6-1.5), 7-10 clumps per plant (was 20), land grass 0.3 x 5 (was 0.7 x 8).
  The stub ring (drop_grass_stub.nif) removed: code, GrassStubs INI key, exporter entry, NIF + textures (repo mod/ and
  MO2), model table entry.
- Deployed (Skyrim closed): DLL CD2570E1D30042786D3D2167CEB4372F (DLL+PDB in work/crash_builds; this build also carries another session's
  in-progress epona_ride.inl as it was on disk), [Grass] in the deployed INI edited in place. Not tested in game.
- 02:23 Compass "thinner and a tiny bit higher": compass_ui.inl lifts Skyrim's CompassShoutMeterHolder by 1.2% of the
  stage height while the restyle is on (markers move with it; restored in off(); re-based if Skyrim moves it), bar
  height 0.035H / 0.8 window -> 0.026H / 0.6, letters 0.025H -> 0.02H, dots 0.008H -> 0.0065H. Log "compass: lifted".
  Built clean, DLL deployed; not seen in game yet.

## 2026-11-29 ~02:40 - Round 16: young Link's tool clips (stick slam, bombs, boomerang hold), sling clavicle, ocarina sound, stun pin, Biggoron look
- User (after the 01:47-02:14 run): ocarina inputs track but no sound in Skyrim; the slingshot's jerk moved to the other
  arm; Deku Sticks still do nothing and show "the bow animation" (screenshot: stick held across in both hands); child
  bombs / bombchus "the bow animation"; the boomerang held after the throw "holding a bow"; a frozen target "teleports
  away" when hit; "the biggoron sword switch for oot isnt working".
- Deku Stick: the run's log had no swing at all - OoT swings the stick on its item button (RT), and RT only took it out.
  RT with the stick out (and the sword button) now swings: the remake's DekuStick_Attack_Vertical1 slam over his upper
  body (Child_DekuStick_Attack_Vertical, stored cut to 31), whoosh, StickImpact 400 ms in, one per 550 ms.
- Bombs / bombchus (child): Lift_Up_Bomb held on its last frame while a bomb is in his hands, Pose_BombChu for the
  bombchu (itemtools::ChildHold -> item_models ChildHoldOverlay); Lift_Throw_Bomb on the RT throw, Lift_Put_Bomb /
  Lift_Put_BombChu when set down (ChildShot).
- Boomerang: Pose_Boomerang for 3.5 s after the catch (the catch clip first).
- Slingshot: young Link's Clavicle_L/R tracks are dropped from every Child_ clip at load (Clavicle_R of
  Sling_Attack_Charge jitters 2-5 deg a frame, under the ratio test; arm probe 64-83 deg per 0.5 s from overlays only).
- Ocarina: the mirrored OoT notes now also play their note sound here (NoteSound).
- Stun: StopMoving before the AI goes off, and the actor is held at the spot the stun caught it (its reference drifted
  on with its last movement while frozen; a hit showed where it really was).
- Biggoron: the reader's EquipWeapon write works ("equipped" read back 01:55:16) but OoT keeps its sword until a reload
  (it drew it at 01:55:17 unchanged). The bridge now gives adult Link the remake's two-handed set with a Skyrim
  greatsword / battleaxe / warhammer in hand: Pose_LSword while OoT's sword is out, and per OoT swing an LSword attack
  (Horizontal1 / Horizontal2 / Vertical1 in turn, Horizontal6 for the spin, Jump_Land for the jump attack); OoT's own
  hitbox still lands the hits. Clips in work/link_lsword_anims.json (bake SRC_LSWORD).
- .bin: 41 clips, checked 0 bytes over (7 child + 6 LSword this round).
- Crash 02:14:03 = the 0x199FC3 one again. Both tonight's (00:30:46, 02:14:03) came 3-4 s after "Skyrim gameplay
  input refused (Skyrim in background)" - Skyrim losing focus; to watch.
- Deployed (Skyrim closed): DLL 55232f414ae2 (DLL+PDB in work/crash_builds), .bin; backups *.before-round16. Not tested.
- 02:28 Three more UI asks, built clean and deployed (DLL), none seen in game yet:
  - Magic bar "increase or decrease in size depending on the amount of magicka ... like the hearts": length =
    Skyrim max magicka / 100 x the per-100 width (100 = half a heart row, 200 = a row), 0.25..4 (menuui::MagicLength,
    HUD and menu header); the segmented fill is tiled one copy per 100 magicka (menuui::MagicBar) so segments keep
    their size.
  - Ocarina sheet "a bit smaller and lower ... so i can actually see link playing it": 0.52 W -> 0.62 H wide, bottom at
    0.99 H (was 0.96); crest 0.15H -> 0.1H, title 0.036H -> 0.028H, caption 0.022H -> 0.017H.
  - Bow "like how the sword icon does": the bow cell, the info panel (with the bow's name) and the RT box show the
    Skyrim bow OoT's bow uses (itemtools::PickBow, read 4x/s) from weapon_icons.dds; Fairy Bow when there is none.
- User: "no i manually closed skyrim actually" - the 0x199FC3 crash is a crash on quitting (the "background" line is
  the window losing focus as it closes), not in play. Lower priority; a shutdown-order issue still unknown.

## 2026-11-29 ~02:35 - Grass cutting: cutting someone's crop is a minor crime
- User: "make cutting own[ed] plants count as a minor crime to the owner" (the last build cut them with no crime).
- grass_cut.inl: an owned plant (TESProduceForm with a produce item, IsCrimeToActivate - harvested or not) is still
  cut and not harvested, and now player->StealAlarm(ref, produceItem, 1, max(1, its gold value), ref->GetOwner(),
  false): the engine's own theft alarm - only witnessed cuts count, a small bounty for the crop's worth, the owner
  reacts as to theft. Logged as "owned (crime reported, not harvested)". INI comment updated (repo + deployed).
- Deployed (Skyrim closed): DLL 754A9BF0FA5F2404462EDB20D767398C (DLL+PDB in work/crash_builds). Not tested in game.

## 2026-11-29 ~02:50 - Grass cutting: the crop drops as a pickup with its own model
- User: "make it so you get the crop pickup, but make a model for it like the rupees, hearts, magic bottles, ect."
- oot_drops.inl: Kind kItem + SpawnItem(item, count, owner, at): the Skyrim item's own world model (TESModel of the
  ingredient, e.g. snowberries), collision objects stripped (StripCollision; the pickups hang under Link's root, never
  in Havok's world), shown with its longest bound side ~26 units (x0.8-4; the root's scale taken back out since Skyrim
  models are in world units), standing on its bounds' bottom + 3, popping, landing, spinning and blinking like the
  OoT drops, 30 s (kItemLifetime; Drop::life per drop). Walked into: GiveItem -> AddObjectToContainer, with an
  ExtraDataList owned by the plant's owner when owned (= stolen), and Skyrim's "<item> added" HUD message. No model or
  no Link model: given straight away.
- grass_cut.inl: the ActivateRef harvest is gone. A harvestable plant (GrassHarvest) drops its produce via SpawnItem
  (ResolveProduce: leveled lists rolled with chance none and entries up to the player's level, counts multiplied),
  offset up to 20 u from the plant; the ref gets kHarvested while cut (no harvesting the hidden plant by hand), cleared
  again when our regrow shows it (CutPlant::markedHarvested). Owned: the StealAlarm stays (cutting is the crime) and
  the crop is stolen. The OoT drop roll still happens as well.
- Deployed (Skyrim closed): DLL 09FB4EF547BA94CAAC21501A51169BA5 (DLL+PDB in work/crash_builds), INI comment (repo + deployed). Not tested in game.
- 02:36 Ocarina staff "should show the xbox controller buttons pressed" (not OoT's C arrows): each note is drawn as the
  Xbox button that plays it - OoT's ocarina by OoTNoteButtons (default LB,RB,X,Y,B = low D, F, A, B, high D), the
  Skyrim-side ocarina A and the d-pad (Snapshot.oot = fromOoT || OoT's ocarina out). Glyphs drawn in make_oot_menu.py
  xbox_glyph() (dark disc, Xbox-coloured letters; LB/RB pills; d-pad with the pressed arm lit) into menu.dds as
  "xbox <name>"; OoT's note heads remain the fallback without the menu art. Built clean, deployed (DLL, menu.dds,
  OoTBridgeMenuUI.txt); not seen in game yet. (A build collided with another session's on vc145.pdb: retried once
  the folder was quiet.)

## 2026-11-29 ~02:50 - Great Spin perk (One-Handed tree) with OoT's look
- User: "can you add a perk to the skyrim skill tree that will enable the great spin function in skyrim from OOT",
  then mid-task "make sure great spin has the same or very similar visual effect as it does in oot".
- Perk: tools/make_great_spin_esp.py -> mod/OoTBridgeGreatSpin.esp (ESL-flagged, no masters, no game data): PERK
  OoTBridge_GreatSpin local 0x800, playable, 1 rank, no entry points, CTDA GetBaseActorValue OneHanded >= 30. At
  kDataLoaded great_spin.inl InstallPerk() hangs it in the One-Handed tree at run time: new BGSSkillPerkTreeNode (CLib
  ctor, index = max + 1) as a child of Fighting Stance (0x52D50, else by name, else the root), on the nearest free grid
  cell above it; every existing node is logged ("great spin: One-Handed node ..."), so placement can be adjusted. No
  AVIF override (perk overhauls keep their trees).
- Charge: protocol.h guest_action_flags kChargeShift/kChargeMask (bits 4-6, quarter seconds, max 7) + kCharging (bit 7):
  the reader's AttackWatch times B (+0x5C bit 0x02) - counts while held, keeps the last hold until the next press, so
  the spin that starts on the release carries it; logs "attack watch: B held N s". Status line's "shield up" now
  checks bit 0 only. The reader must be restarted for it.
- Rule (OoT: holding past the spin charge, with magic, makes the big spin): a spin with charge >= GreatSpinCharge
  (1.0 s), the perk and GreatSpinMagic (12 OoT units = 25 magicka, ootmagic's meter, g_lastMagicka updated) becomes the
  Great Spin: reach GreatSpinReach 300 (SpinReach 170), GreatSpinDamage 3.0 x a slash (plain spin 1.5), stagger 1.0
  (plain 0.5); grass cutting uses the same reach. Otherwise a plain spin, logged with its charge time. The 12-unit
  cost is from memory of OoT's z_player.c, not checked against the decomp.
- Look: the remake's spin effects are Vfx3 emitter sets in romfs/Effect/static.vsetb (BYML v5; oead can't read it, a
  minimal reader is in work/greatspin/byml.py): Ply_Attack_Rotation_00/01 (+ _Light_), Ply_ChargeLv2/Lv3_*. Rotation
  = cylinder-volume emitter "Spin"/"MainEffect" with Glow_Shape_Attack_00_Fi (light streaks) and Noise_Web_00_Fi.
  tools/export_great_spin_nif.py builds great_spin.nif (GreatSpin_Core band r 1 m x 0.26 m: streaks motion-blurred
  along the spin x web mask; GreatSpin_Haze band 1.08 m x 0.42 m of web wisps) and great_spin_glow.nif (3 crossed quads
  along the blade, Glow_Square_Blur_00_Fi), additive BSEffectShader, white textures tinted at run time with OoT's big
  spin prim/env colours (255,255,170 core / 255,100,0 haze). Swirl: on Link's root at sword height, 55% -> 100% of
  GreatSpinReach in 0.12 s, core whirls 21 rad/s, haze 12, streaks slide, flash then fade by 0.8 s. Glow: on Weapon_L
  while B is held past the charge with the perk and the magic (flickers, turns about the blade). Colours are OoT's
  En_M_Thunder as I remember them; the remake's own Vfx3 colours were not decoded. GreatSpinLook=0 turns the look off.
- build_assets.py "items" step: extracts the three textures, runs both scripts; install copies the ESP too.
- Deployed (Skyrim closed): DLL 44014F567DA23F68D71D4EF4BC772007 (DLL+PDB in work/crash_builds/44014f567da2; old DLL
  kept as .before-greatspin), ESP, NIFs, DDS, INI [GreatSpin] (repo + deployed). The ESP still has to be ticked in MO2.
  Not tested in game: the perk tree layout and the effect's size/brightness are unseen.

## 2026-11-29 - Epona herself, called by Epona's Song
- User: "can you port epona from the oot remake into skyrim, and make epona summonable when playing eponas song in
  skyrim with the ocarina", then mid-task "change it from last ridden horse to epona exclusively".
- Model: tools/export_epona_nif.py -> mod/meshes/oot/epona/epona.nif (+ epona.json) and mod/textures/oot/epona/*.dds
  from Model/Animal_Horse_Epona_Adult.Animal_Horse_Epona_Adult.bfres (Switch Toolbox DAE). Her own 158-joint skeleton
  (OoT axes, metres x 70), lit shapes per material, body split into two 60-bone shapes; mane/tail/fetlock hair, lashes
  and eye shadow alpha-tested; Mt_Eye_Outer (cornea gloss) dropped; eyes tinted dark brown. Bind-pose preview looked
  right (white mane and feathered fetlocks, the remake's saddle and breastplate). Size: 2.43 m to the ears, saddle
  (Saddle_Root) 1.816 m up.
- Clips: AnimSample on Animal_Horse_Epona_Adult_Animation.anim.bfres (300+ clips) -> work/epona_anims.json;
  tools/bake_epona_anims.py -> mod/SKSE/Plugins/OoTBridgeEpona.bin ("EPNA" v1, 90 bones, 14 clips, 5.2 MiB). The Root
  bone is root motion (not written); each clip stores its own speed/turn instead: Gear_1 0.85 m/s, Gear_2 2.78,
  Gear_3 5.60, Gear_Top 8.33, Move_Back -0.72, Wait_Curve_L/R_Loop +-56 deg/s, Jump_Gear_Top 5.3.
- Plugin src/epona_horse.inl (included before ocarina.inl; Frame from PlayerUpdateHook after NaviFrame; co-save
  registered in SKSEPluginLoad, unique ID 'OOTB', record 'EPNA' = her form ID). Epona's Song (adult) now calls only
  Epona: the first song PlaceObjectAtMe's EponaBaseHorse (Skyrim.esm EncHorseSaddledBrown 00023AB2, persistent),
  renamed EponaName; later songs move that horse beside/behind Link (EponaCallDistance) facing him, Appear clip, her
  neigh. Riding her already: just the neigh. Gone, or dead with EponaEssential=0: a new Epona. Essential flag set on
  her every frame (EponaEssential=1). The lastRiddenMount teleport is gone; child Link's song still calms animals.
- Look: the NIF hangs under the horse's 3D (OoT->Skyrim axis swap, size fit so her saddle meets the horse's
  SaddleBone, EponaScale/EponaHeight override); every horse geometry is culled each frame (nodes kept, so the rider
  still sits on the skeleton). Gait from her measured ground speed: Wait (Wait_Shake after 14 s idle), Gear_1..Top
  picked by nearest own speed and played at speed/own-speed (0.5-1.8, phase kept between gears), Move_Back,
  Wait_Curve loops when turning on the spot, Jump_Gear_Top / Free_Fall in the air, Move_Swim. 0.25 s blends.
- build_assets.py: Epona in the models/extract/anims steps, new "epona" step, meshes/textures oot/epona installed.
- Deployed (Skyrim closed): DLL EA25F5824F20AE38A61CAA2881168B1A (DLL+PDB in work/crash_builds/ea25f5824f20; old DLL
  kept as .before-epona), epona.nif, 20 DDS, OoTBridgeEpona.bin, INI [Epona] Epona* keys appended to the deployed INI
  (its own edits kept). Not tested in game: placing her, the co-save round trip, the saddle fit, culling the horse.

## 2026-11-29 ~03:00 - Z-targeting: every aimed tool goes at the lock-on target
User: "make sure all project based oot tools are tracking whats locked on with the ztargetting ... i feel like bows
arent locking on". Cause: holding RT with a ranged tool (bow, slingshot, hook/longshot, boomerang) opened the
over-the-shoulder aim view after 0.12 s even while Z was held, and FireArrow / AimDirection took that view's ray
*before* the lock - so locked arrows and seeds flew along the shoulder camera's line (offset right, tilted by the
lock camera's 0.6x pitch), not at the target.
- item_tools.inl: `LockedOn()` (the live Z-target: active, alive, loaded) is checked first by FireArrow, AimDirection
  (slingshot, boomerang throw), MagicArrow (fire/ice/light spell target), ThrowBoomerang (homing) and the boomerang's
  held-ready pose (shown while locked, as there is no aim view then).
- FireHookshot: aims via AimDirection (Z-target first, then the aim view - it ignored the view before - else facing);
  a lock beyond reach is still aimed at and the claw falls short, as in OoT.
- aim_camera.inl: the RT aim view stays shut while Z-targeting (OoT's locked bow stays in the Z camera); pressing Z
  mid-aim closes it.
- Not changed: bombs/bombchus (thrown along Link's facing, which the lock already turns to the target), hammer, Deku
  Stick/Nuts, Din's/Nayru's/Farore's (not aimed). Not tested in game.
- 02:50 Song list (user: "like in oot when the song sheet menu is open i can pull up a sub menu to see the inputs for
  all the songs"): LS (0x40, unused by the remake, so OoT ignores it) toggles it while the ocarina is out (OoT's or
  the Skyrim-side one); off when the ocarina's away. ocarina.inl: g_songList, Snapshot.list (learned songs:
  itemmenu::LearnedSongs bits, title, notes, emblem), DrawSongList (dark panel over the upper screen, "Songs" + deco,
  two columns: crest frame + emblem, title, notes as "xbox <button>" glyphs via NoteButtons()), "(LS) Songs" hint
  on the sheet. Built clean (after another session's item_tools edit settled), DLL deployed; not seen in game yet.
- Follow-up: Mt_EyeShadow dropped (its texture is a red-channel shading mask, not a colour; drawn as-is it painted her eyes red). Re-exported and redeployed epona.nif; preview work/epona_preview.png.
- 03:00 Fire Arrows (user unlocked them in OoT: "make sure fire arrows from oot are added to skyrim"). Checked end to
  end: IsGet.Item_Arrow_Fire is a real GameData Bool (work/items/gamedata_names.json), so the grid's Fire Arrow cell
  goes owned as soon as OoT sets it; FireArrow is an RT bow value (bow path, HUD arrow count); OoT magic 4 units;
  Skyrim.esm 0x12FD0 is SPEL Firebolt (read from the esm). Changed, item_tools.inl: the magic arrow's spell (fire /
  ice / light) is launched with Projectile::LaunchSpell from the arrow's origin along the arrow's line and held at
  kArrowSpeed in ArrowFrame (no model, so the flying-arrow copy skips it), instead of CastSpellImmediate, which aimed
  along Skyrim's own look direction - without a Z-target the bolt and the arrow went different ways. Beams (Lightning
  Bolt, the Light Arrow fallback) launch along the line without the held speed; the old Skyrim-draw path still casts.
  Built clean, deployed (Skyrim closed): DLL 2445797EF86913DCE5ED6C57794887DD (DLL+PDB in work/crash_builds/
  2445797ef869; old DLL kept as .before-firearrow). Not tested in game.
- Cloth (user: "does epona's hair have proper physics? they should be ported from oot like you did for links
  clothing"): it had none (the tail stood straight out in her bind pose). tools/export_oot_cloth.py now has
  export_file(model, bind) and --epona: romfs Phive/Cloth/Animal_Horse_Epona_Adult.bphcl against her DAE bind pose ->
  mod/SKSE/Plugins/OoTBridgeCloth_Epona.json (48 KB): 9 pieces - TopHair (32 particles, 12 bones), FrontHair, Tail,
  Tail_Up/Down_L/R (14 particles, 6 bones each), Saddle_Cloth_L/R; collision capsules on Waist, Leg_1/2, Ankle, Neck,
  Head, Spine_2 (no "Horse"-named shapes, so none filtered). Bind checks: skin 5e-7 m, bones 1.5e-6 m / 6e-6.
  TopHair's hclCompressibleLink / hclVolume sets and the bend-stiffness sets are not simulated (as for Link).
- tools/cloth_sim_oot.py: "Epona" mode; now applies the plugin's ClothExtraDamping (env CLOTH_EXTRA_DAMPING, 2.0) and
  CLOTH_SECONDS. Without it the tail kept swinging; with it (6 s): tail settles hanging (~86 deg from rest), mane lies
  over the neck (63), saddle flaps 5; run + 180 turn: bounded, tail sways.
- oot_cloth.inl refactored to run on any model: State carries joints + label; LoadInto(State&, path, label, joints,
  root, nameToIndex) and Run(State&, root, dt); Link's Load/Simulate are wrappers with the same steps and numbers.
  epona_horse.inl loads Epona's setup on Build (joints = the NIF's nodes depth-first, by name) and runs it every frame
  after her pose and placement (root->Update first). INI EponaCloth=1.
- Width: user said she looks thicker/wider than she should. Checked: bind pose has no bone scales, inverse binds match
  the joints exactly, the previewer scales x and y alike - the NIF is the remake's mesh at its own proportions (body
  0.8 m wide, saddle 0.93 m, 2.43 m tall). Clips scale only muscle/neck Ph_ bones a little. Side and 3/4 renders
  (render_link_preview.py: new RENDER_YAW / RENDER_ASPECT) in work/epona_side.png, work/epona_34.png.
- Deployed: DLL 4E28CB34CFB651EF752F7F64E50B7203 (work/crash_builds/4e28cb34cfb6), OoTBridgeCloth_Epona.json,
  EponaCloth=1 in both INIs. Not tested in game.

## 2026-11-29 ~03:10 - Double Defense perk (Light Armor tree), gold-rimmed hearts
- User: "can you add a high level perk that is the same as the Double Defense upgrade in oot? it would add a gold trim
  around the hearts just like in oot as well".
- Perk: tools/make_double_defense_esp.py -> mod/OoTBridgeDoubleDefense.esp (ESL, master Skyrim.esm for 3 keywords, no
  game data): PERK OoTBridge_DoubleDefense local 0x800, CTDA GetBaseActorValue LightArmor >= 90, two entry points built
  byte-for-byte like vanilla ones: Mod Incoming Damage (0x24) multiply 0.5, 3 tabs, no conditions (as
  ghostHalfDamagePerk 0xD205B); Mod Incoming Spell Magnitude (0x29) multiply 0.5 with Spell-tab EPMagic_SpellHasKeyword
  MagicDamageFire/Frost/Shock OR'd (Elemental Protection 0x58F69's tab 1, without its blocking tab).
- src/double_defense.inl: InstallPerk at kDataLoaded hangs it in the Light Armor tree as a 2nd child of Matching Set
  (0x51B17 / by name / root) on the nearest free grid cell (same method as great_spin.inl); sets both entries'
  BGSEntryPointFunctionDataOneValue to DoubleDefenseFactor (DoubleDefense=0 -> 1.0). Tick: g_hearts.doubleDefense =
  HasPerk && DoubleDefenseLook; a gain while loaded (not a save load) stamps g_hearts.ddGainNs.
- The remake's layouts settle which rim is which (Common.blarc: PaHeartGaugeChild*/PaDataFileHeart_00 have
  P_HeartNormal_* and P_DoubleDefense_* panes, the IsDoubleDefense state, DefenceBorn; HeartFrame_00 belongs to the
  DoubleDefense pane). So plain hearts lose the gold rim they had since 2026-11-25: make_hud_hearts.py now writes a
  480x288 atlas - row 0 plain (HeartBaseFrame_00 outline at 60%), row 1 gold rim (HeartFrame_00), row 2 the gain flash
  (HeartFrameGlow_00, HeartFrame_01). hearts_hud.inl: HeartSrc() picks the row (HUD and the menu header), the gain
  flash runs heart by heart (0.06 s apart, 1 s each: glow swells, white rim melts into gold); an old 96-high atlas
  logs a warning and keeps plain hearts.
- INI [DoubleDefense]: DoubleDefense=1, DoubleDefenseFactor=0.5, DoubleDefenseLook=1 (repo + deployed).
- Built clean (another session's build at 03:04 compiled these edits); deployed (Skyrim closed): DLL
  C82CF9B8F8938C5F3895DD33E69D65D0 (work/crash_builds/c82cf9b8f893; old kept as .before-doubledefense), ESP,
  hearts.dds, INI section. The ESP still has to be ticked in MO2. Not tested in game.

## 2026-11-29 - Navi's little comments in the remake's speech balloon
- User: "can you have navi make little comments when certain things happen in skyrim like she does in oot with the
  speech bubbles, these comments shouldnt interrupt gameplay at all just like in oot".
- The remake's balloon: Common.blarc layout PaBalloonMessage_00 (BFFH) uses W_NaviBase_00 / W_NaviBaseGlow_00..03 with
  BalloonWindowNavi_00 / BalloonWindowNaviGlow_00 (171x117, white; body x 13-157 y 13-93, tail tip (35,103)),
  T_Text_00, N_Position_00 / PositionType (it floats by its speaker). BFFH not parsed: colours chosen (dark navy fill
  0.05 0.10 0.22 at 0.88, edge = NaviColorIdle as added light), checked in an offline composite.
- New tools/make_navi_balloon.py -> textures/oot/hud/navi_balloon.dds (512x128: fill at 0, edge at 256); build_assets
  s_sprites runs it. New src/navi_comments.inl (namespace navihints, included after navi_hints.inl): events polled 4x/s
  while following - enterLocation (chain[0] changes; once per location+comment), combat edge, lockOn (g_lock target
  changes), kill (last hostile Z-target dies within 15 s), lowHealth (< 25%, re-armed above 50%), night/dawn (20/06
  outdoors), weather (Sky currentWeather kind snow/rain/cloudy/clear changes outdoors), levelUp, idle (< 60 units of
  movement, not in combat), swim (ActorState IsSwimming edge). Comments = a "comments" list in the hint files (parsed by
  ParseHint: + event, chance, cooldown, idleSeconds, targetKeyword, targetRace, targetHostile, weather); the best Score
  wins, ties at random; NaviCommentGap between any two; one at a time. Balloon drawn in navihints::Draw (3-slice:
  0-60 with the tail, 60-112 stretched to the text, 112-171), tail tip on Navi's projected position (above Link's head
  without her), clamped on screen, pops in, fades after 2.5-7 s; hidden by menus, the dialogue window, her hint window.
  05_Comments.json: 48 comments (race / keyword editor IDs checked in Skyrim.esm). check_navi_hints validates
  "comments" (events, keys, voices): 319 entries, 0 problems. INI [Navi] NaviComments, NaviCommentGap 20,
  NaviCommentScale 1.0, NaviCommentFill.
- CMakeLists: /bigobj (plugin.cpp hit MSVC's section limit, C1128).
- Deployed (Skyrim closed, fresh build of the shared tree): DLL 3AD5A6F6 (.before-navicomments; DLL+PDB in
  work/crash_builds), 05_Comments.json, navi_balloon.dds, INI keys merged. Not tested in game.

## 2026-11-29 - Hookshot wall lift: reeled up upright faces to the top

User: "make it so the hookshot can lift me up vertical surfaces". Before, a surface hook pulled Link to the claw and,
hooked high, he climbed a top only within ~170 u above the claw, else hung and dropped.
- item_tools.inl PlanWallLift (on arrival at the claw, any surface hook - not big actors): the claw's face must be upright
  (level rays 30 u above/below the claw meet it within 45 u of each other, near the claw). The face is then walked up
  from Link's hands (feet + 120) in 40 u steps, 45 u off it, following a lean either way; it ends where a level ray finds
  no face (or the face steps >80 u back), and FarGroundZ just past the lip gives the top. Refused (old pull/hang/drop):
  not upright, an overhang (face juts >60 u toward Link in a step, or a ray over his head is blocked), no top within
  HookshotWallLift above the claw, or no standable top.
- Pull stage 3: the claw hops to the lip (0.15 s; g_hook.hit moves, the chain stays out), Link's feet follow the walked
  path at HookshotWallLiftSpeed in Wall_Hit_Hook frame 0 (as flying in), then the existing climb (stage 1,
  Cliff_Climb_Ed_Hook) onto the top. Low hooks on a wall lift too (a house wall puts Link on the roof).
- INI [Tools] HookshotWallLift=1500 (0 off), HookshotWallLiftSpeed=800; deployed INI got the two keys (its own values
  otherwise kept). Built; DLL deployed to "OoT Bridge (test)" (previous kept as %TEMP%\OoTBridgeSkyrim.dll.bak).
  Not tested in game.

## 2026-11-29 ~03:20 - Great Spin: the extra damage and the extra radius are magic damage
- User: "can you make the extra damage and radius from great spin do magic damage in skyrim".
- make_great_spin_esp.py: + MGEF OoTBridge_GreatSpinMagicEffect 0x801 (Value Modifier, Health, flags Hostile |
  Detrimental | NoDuration | NoArea = 0xA05, resist AV 44 Magic Resistance, skill -1, fire and forget, target actor,
  no art; DATA 152 bytes, layout checked against Skyrim.esm FireDamageFFAimed / EnchAbsorbHealthFFContact) and SPEL
  OoTBridge_GreatSpinMagic 0x802 (spell, manual cost 0, FF, target actor, the effect at magnitude 1; SPIT layout checked
  against Firebolt). Still no masters, no game data.
- OoTSwordHit: within SpinReach the blade lands a plain spin (engine melee hit + 0.5 x DoDamage; fallback DoDamage
  1.5 x); the Great Spin's addition, slash x (GreatSpinDamage - 1.5) = 1.5 x by default, goes to greatspin::MagicHit =
  CastSpellImmediate(spell, target, effectiveness 1, magnitude override = damage, blame player), so Magic Resistance,
  Spell Absorption, aggression and assault apply. ScanSwing marks actors beyond SpinReach (edge distance) as
  SwingScan::outer: they get no blade hit and no weapon impact, only the magic damage (and the stagger). Without the
  spell (old esp): DoDamage x (1 - Magic Resistance, cap 85%). Every magic hit logs "great spin: N magic damage on X
  (spell; magic resist R%): health a -> b", which shows whether the magnitude override took effect.
- INI comment (repo + deployed), README. Deployed (Skyrim closed): DLL AFD8CDEF27696E1221E15DDF8E6B3092 (DLL+PDB in
  work/crash_builds/afd8cdef2769), esp B61341BBA7774B488A5FE3E2314B777B. Not tested in game.

## 2026-11-29 - Simple Tunic: vestless Kokiri tunic meshes on adult and child Link
- User: port the tunic from the "Simple Tunic" Longshot mods in <OoT>/modbk (adult + young Link; they remove the vest),
  clothing mesh only, keeping the custom textures already ported (Clothing Retexture tiles).
- work/simpletunic/extract.py decompresses both; Switch Toolbox exports into work/simpletunic/exported. The mods empty
  the vest's index buffers, which made DAE.Export throw "Sequence contains no elements": tools/bfres2dae/BfresExport.cs
  now leaves meshes with no triangles out (logged "empty mesh left out"; rebuilt into the Switch Toolbox folder).
- Adult (built on the stock model): no Hood_A/Mt_Vest, no Feather; new Hood_B (5800 tris), Angin_Shirt_Rope, hem
  fringe Hood_Angin_Parts kept (1160), belt = the overhaul's. export_oot_skeleton_nif.py: CLOTHING_MATERIALS now takes
  every clothing material (Mt_Vest, Mt_Angin, Mt_Angin_Acs, Mt_Leater_Upper, Mt_Angin_Acs_AlphaMask, Mt_Feather) from the
  clothing DAE (same result for the overhaul, which had none of the last two):
    OOTR_CLOTHING_DAE=work/simpletunic/exported/Player_Adult.Player_Adult/Player_Adult.dae python -I tools/export_oot_skeleton_nif.py
  Textures: work/simpletunic/adult_src = work/overhaul/adult_src (retexture tiles) + the mod's Mt_Angin AO/Nrm and
  Mt_Angin_Acs AO -> only Mt_Angin_d/_n, Mt_Angin_Acs_d, Mt_Angin_Acs_AlphaMask_d change.
- Child: the mod is built on the stock child, whose body/face/skeleton the 1998 model shares exactly (Skin_Body,
  eyelids identical; inv-binds equal). New export_child_nif.py --clothing <dae>: Mt_Cloth, Mt_Cloth_Parts(_AlphaMask),
  Mt_Vest, Mt_Band, Mt_Feather from that DAE; 1998's boots (Mt_Leather) and shoulder belt kept. (The 1998 model was
  already vestless, but with its own cap/collar and no hem fringe.)
    python -I tools/export_child_nif.py --source 1998 --clothing work/simpletunic/exported/Player_Child.Player_Child/Player_Child.dae
  Head_Band 87 bones -> 2 shapes (77 + 51). Textures: the mod's Mt_Cloth AO -> Mt_Cloth_d, Mt_Cloth_Pants_d.
- Renders: work/simpletunic/renders/{adult,child}_compare.png (before | after). Joint list unchanged.
- Deployed (Skyrim closed) into mod/ and OoT Bridge (test): linkadult_oot.nif 90db9342, linkchild_oot.nif 4ab5b48d +
  the 6 textures (backups *.before-simpletunic; old mod/ files in work/simpletunic/backup_mod). Not seen in game.

## 2026-11-29 - Save under the safe field's floor (Lake Hylia fall loop)
User: saved at Lake Hylia with the safe field off (for the fire arrows), turned it back on, loaded: "link is in a loop
of falling off the map". reader.log 03:20: map HyruleField_Adult (Lake Hylia is part of the HyruleField map in the
remake), Link loads at (-91.4, 135.1, 414.4), 15 m under the flat floor (150.4; the flat collision/terrain replace the
lake), falls to y -60, and the game's void-out puts him back on the saved spot every ~6 s (life 52 -> 48).
- Treadmill rescue (tools/ootbridge_reader.py): when the game puts Link under the floor (first sample after the field
  loads, or a position jump = void-out) and a mod in <game>/mods has romfs/TerrainArc/HyruleField_02.tscb (the safe
  field, any folder name), the reader sends Longshot's teleport to destination 1 (safe spawn, same route as the age
  switch), retried every 3 s if refused, then the usual landing wait. The only scene-change teleport the reader sends.
- Offline test (fake game replaying the logged loop): rescue at load, landed at (110.7, 150.4, 90.6); a refused first
  try is retried 3 s later. Not yet run against the game; the running reader must be restarted to get it.
- In game (03:27-03:28): the first teleport came back "accepted": false (the reader took ok as success); the retry
  was accepted while Link was already falling, the scene change's event started mid-fall, and Link fell forever
  (y -1158 and on, event on) = black screen. Rescue teleport removed: the reader now only logs the problem once per
  load and names the tool below.
- tools/fix_save_pos.py (game closed): progress.sav is the TotK-family GameData save (magic 0x01020304, u32 end of
  hash table at +8, (hash, value) pairs in type groups opened by (0, type); Vector3 = type 10, value = data offset).
  PlayerStatus.SavePos = 0xc884818d; saved scene String 0x1d6189da (HyruleField_Adult/_Child). Two unnamed Vector3
  flags (0x960ad56a, 0x8773f02d) held the same position. The tool moves every Vector3 equal to SavePos to the safe
  spawn (110.7, 150.9, 90.6) when the scene is HyruleField* and SavePos is under the floor; backup
  progress.sav.before-safepos-<time>. Slot 02 fixed (33 bytes changed, all in the 3 vectors). Slots 01 and 05 (older
  Lake Hylia saves, y 131.4) fixed too at the user's request. Saves live in <game>/user/save-work/<account>/slot_NN.
- Correction (user: "im just falling through the map again", 03:35): the edit was made in user/save-work, which
  Longshot rebuilds from user/save at every game start (save-work rewritten 03:34:57, the edit and the backups placed
  beside it gone). The real saves: <game>/user/save, a link to X:\Longshot\LongshotLauncher-data\user\save (format
  string "%s\save\%s" in longshot.exe); the real slots were never changed. fix_save_pos.py now edits user/save,
  keeps backups in work/save_backups/slot_NN/, and refuses while longshot.exe runs.

## 2026-11-29 - Young Link 3.0: the updated 1998 model, with every child fix carried over
- User: the young Link mod got updated ("1998 - Young Link 3.0" in <OoT>/mods, replacing "1998 - Link"); port it with
  all the fixes made for the old one.
- 3.0 vs the old 1998 (work/yl30/extract.py -> own root work/yl30/extracted, Switch Toolbox export): same skeleton
  (309 bones, joint list and work/oot_skeleton_child.json byte-identical), same face/body/hair/boots geometry; new cap
  and collar (Head_Band 5275 tris, Collar 2128), no feather/knot, a flat shoulder strap (1435) and buckle (266), and a
  new Mt_Leather_Player_Child_Alb in the mod's romfs/Tex (gold buckles, red belt). Every other texture identical.
- Rebuilt with the same recipe as the deployed old child: Clothing Retexture Angin tiles over the export, Simple Tunic's
  Mt_Cloth AO, export_child_nif --source 1998 --clothing <Simple Tunic DAE> (so the cap/collar/fringe stay the Simple
  Tunic ones the user picked; 3.0's strap, buckle, boots and leather texture come through), the 77-bone shape split
  (Head_Band 77+51, Skin_Body 77+18), make_child_hair.py (adult strands, brows, lash tint). Output textures are
  byte-identical to the deployed set except the 5 leather-based ones (Mt_Leather, Mt_ShoulderBelt, Mt_Metal,
  Mt_Fur_Boots(+_AlphaMask) _d). Render: work/yl30/renders/compare.png, compare_yaw.png (old | 3.0).
- extracted/ and exported/Player_Child_1998.Player_Child now hold 3.0 (old ones + old mod/ child files in
  work/yl30/old_1998). build_assets.py: --child 1998 now also dumps the mod's romfs/Tex textures over the export.
- Deployed (Skyrim and Longshot closed) into mod/ and OoT Bridge (test): linkchild_oot.nif 984746df + .json, the 5
  textures (backups *.before-yl30). Not seen in game.

## 2026-11-29 - Navi brighter outdoors again; only indoors smaller
- User after the dimmer build (night, outdoors): "now navi isnt bright enough she looks flat again" - a uniformly white
  body disc with a thin fur ring, barely any halo.
- navi.nif back to big outdoor sprites (core 0.065 m x2.2, glow 0.22 x1.4, aura 0.55 x0.5, glint 0.32 x0.9); her body
  emissive 2.0 -> 1.1 and 30% white (was 55%), so it sits below the core and the core's falloff reads as depth.
- Plugin: the halo shrinks only indoors (new NaviIndoorSize=0.7, eased with the indoor factor). Defaults
  NaviLightRadius 250, NaviLightStrength 1.4, NaviGlow 1.0, NaviIndoorGlow 0.5, NaviIndoorLight 0.5, NaviIndoorRadius
  0.7 (indoors: light 175 units at 0.7 strength).
- Deployed (Skyrim closed): DLL md5 bc11a57fffa5 (.before-navibright; DLL+PDB in work/crash_builds/bc11a57fffa5), navi.nif
  (.before-navibright) + textures, INI values in the deployed INI. Not tested in game.

## 2026-11-29 ~02:55 - Young Link's arms splayed (my clavicle drop); OoT's live item vs the bridge's RT pick
- User (screenshot: young Link, arms out sideways): "young link now doing this weird pose and then raises his hands over
  his head when using the boomerang"; "the only time young link plays the proper animations is when that item is also
  equipped in oot"; "consider making a quick menu like in oot using RB, whatever gear item is selected in the skyrim
  side should be auto equipped on the oot side".
- Round 16 dropped the clavicle tracks of every Child_ clip; the arm tracks expect them, so the boomerang's throw /
  catch / hold splayed his arms. Now only the Child_Sling_ clips lose them (where the jerk was).
- The second point matches the Biggoron finding: the reader writes OoT's RT item (GameData Enum, read back) and OoT's
  HUD data follows, but OoT Link's live tool apparently stays what OoT's own menu last equipped, so OoT plays that
  tool's moves. Not fixed: needs finding what OoT's own equip does beyond GameData.
- Deployed (Skyrim closed): DLL f95cba623dda. Not tested.

## 2026-11-29 ~03:10 - Item get for a new ingredient; crop pickups made visible
- User: "make link do his discover animation and play the song like its configured for key items the first time link
  picks up a new ingredient".
- item_get.inl: an INGR added to the player while following that isn't in this save's found list gets the key item
  get (Evt_Get pose, the item over his head, BGM_ItemGet_Medium; child Link no pose) - any route: crop pickups,
  harvesting by hand, looting. Marked found in the event sink (MarkSeen), so it's once per ingredient per save. Several
  new ones within 1.5 s (a chest after its menu closes) play one item get, the rest only marked found. Queue cap 8 -> 32.
- Found list in the co-save: record 'INGS' v1 (count + FormIDs, resolved on load; a removed plugin's drop out),
  through epona_horse.inl's callbacks (the plugin's one co-save, unique ID 'OOTB': OnSave/OnLoad/OnRevert now also call
  itemget::SaveSeen/LoadSeen/RevertSeen; Epona's own record untouched). A save without the record is seeded once
  loaded from ingredients in the inventory and ones with a known effect (IngredientItem::gamedata.knownEffectFlags), so
  old saves don't fanfare things Link already had. Nothing counts as new before the seed.
- oot_drops.inl SpawnItem: the crop's model now through itemmodels::LoadSkyrimModelCopy (Skyrim models' fade root ->
  plain node; with LoadModelCopy they may have been invisible on Link's root, as the nocked arrow was 2026-11-28).
- plugin.cpp: #include <unordered_set>.
- Deployed (Skyrim closed): DLL 791EBE2E10D013290C345AFE6A071E94 (DLL+PDB in work/crash_builds). Not tested in game.

## 2026-11-29 ~04:30 - Riding: the remake's rider clips, Skyrim's horse camera on the right stick
- User (03:52 ride): "links riding animation doesnt fit the horse looks messed up and moves side to side on the horse";
  "still cannot control camera when on horse". Log: steering now works (Skyrim's own stick turn), gallop, A dismount
  ("engine dismount found") and an auto jump too; the right stick was read (rx up to -0.71) but freeRotation writes did
  nothing to HorseCameraState.
- Camera: plugin.cpp's input hooks refused every pad event to Skyrim's LookHandler while OoT has the pad. New
  g_padLookWhileRiding (set by epona_ride.inl while Epona's steering rides, EponaCamera=1): the LookHandler hook lets
  gamepad events through, so Skyrim's horse camera turns with the right stick itself (LookHandler::ProcessThumbstick in
  1.7.104 copies the raw stick into PlayerControlsData.lookInputVec - disassembled vtable 208710[4]). The freeRotation
  pan / recentre code is gone; INI EponaCameraTurnDeg / InvertY / Recenter removed.
- Rider: the model copied Skyrim's riding animation bone by bone (ApplySkyrimPose). The remake's rider set is in
  romfs Model/Player_Adult_02_H_Animation.anim.bfres.zs (not extracted before; now in build_assets LINK_ANIM_FILES):
  Horse_Wait, Horse_Move_Gear_1/2/3/Top, Horse_Move_Back, Horse_Wait_Curve_L/R_Loop, Horse_Jump_Gear_Top,
  Horse_Free_Fall_Ed - the same frame counts as Epona's gaits (68/48/34/30/80/48/100), Root ~1.77-1.82 m above the
  horse's ground point. Sampled (AnimSample -> work/link_horse_anims.json, merged into link_climb_anims.json), added
  to bake_link_anims.py CLIPS: OoTBridgeLinkAnims.bin 41 -> 51 clips, same 348 bones.
- New src/rider_pose.inl (rider::Pose, called instead of ApplySkyrimPose once the sit state is kRidingMount; getting
  on / off stay Skyrim's): bind pose + the rider clip on every tracked bone (0.25 s crossfade). On Epona with her
  model (epona_horse.inl, another session's; read through a small eponahorse::RiderSync added after its include in
  plugin.cpp) Link plays the rider clip matching hers at her phase and size; on other horses the clip from the horse's
  speed (< 170 / 330 / 560 u/s gears, back, turn on the spot, air). Placement: model turned to the horse's heading; the
  rest Root (Horse_Wait frame 0) measured through the node chain and put on the saddle - Epona's rest Root at her size,
  or the Skyrim horse's SaddleBone measured once per horse in its own frame (no double bob). INI EponaRiderClips,
  EponaRiderHeight, EponaRiderForward. Log lines "rider:".
- Deployed (Skyrim closed): DLL 82db37929aa6 (work/crash_builds), OoTBridgeLinkAnims.bin (51 clips), INI keys edited
  in place in both INIs (the Epona-model keys left alone); backups *.before-rider. Built clean; not tested.

## 2026-11-29 ~04:10 - Safe field: no Stalchildren / Guay flocks from the scene's auto-placement manager
User: "child link enemies are still appearing in the safe field, specifically skull enemies".
- Cause: make_safe_field.py strips placed actors only (StalchildAutoPlacementArea, GuaySpawnPosAnchor and every
  ForbidAutoPlacementArea* went with them), but the remake also spawns enemies around Link from a per-scene manager:
  romfs/Banc/GameBancParam/HyruleField_<Age>.game__banc__GameBancParam.bgyml, key EnemyAutoPlacementParams (child:
  Enemy_Stalchild = up to 3 at once 6 m away, a Big one after 10 kills; adult: Enemy_Stalchild_Adult,
  Enemy_Stalchild_Big_Adult, Enemy_Guey_HyruleField_Adult, Enemy_Guey_LakeHylia_Adult). Params live in
  romfs/Scene/Component/AutoPlacementMgrParam.
- tools/make_safe_autoplacement.py writes both ages' GameBancParam with that list empty (adult inherits from child via
  $parent, so both get an explicit []); untouched round trip checked equal first. The AutoPlacementMgrParam files stay
  vanilla, so other scenes keep their enemies. Added to build_assets.py s_safe_field.
- Installed into <game>/mods/OoTBridge Safe Field/romfs/Banc/GameBancParam (OoT was running: needs a Longshot restart).
  Not tested in game; Stalchildren only spawn at night, so the check is a night in the child field.

## 2026-11-29 ~04:20 - OoT now takes the bridge's item picks: a pause nudge after each write
- User: OoT's own RT icon doesn't change when an item is picked in the Skyrim menu; in OoT the item button is RB.
- tools/gamedata_watch.py (new, read-only): prints every Bool / Int / Enum / String64 record that changes, by name. Its
  first run read Enums at +0x34 (the next record: Enum records are 0x38 bytes, value hash at +0x1C, copy +0x20 - the
  reader's own write offsets were right); fixed. Names found by hashing: PlayerStatus.EquipArmor / EquipOcarina /
  EquipBoot (String64); the RT Enum (#59, hash 3157446180) still unnamed.
- Live, read-only: after the user equipped Light Arrow then Megaton Hammer in OoT's menu, RT #59 read Hammer - OoT's
  menu saves Link's live item to the same record the reader writes. Targeted writes (tag + value count checked, read
  back): RT := Bow -> OoT's RB stayed Hammer until its pause menu was opened and closed, then showed Bow (user). RT :=
  Hammer, then Sequence_GamePauseRequestCount 0 -> 1 -> 0 (0.4 s, read back) with no menu -> RB showed Hammer (user).
- Reader: ItemWatch._apply_live pulses the pause request counter 0 -> 1 -> 0 (0.3 s; only from 0; value + copy, tag
  checked, read back; put back to 0 on any failure) after a successful RT item write, EquipWeapon write (the Biggoron
  swap: whether OoT takes the sword this way too is untested) and EquipBoot write. Reader restarted (tab c16; the one
  running since 03:32, started outside this session, was stopped first).
- The overlays added for "the bow animation" (child stick / bombs / boomerang) came from OoT playing its old item's
  moves; with OoT now holding the picked item they may be redundant. Not tested in game.

## 2026-11-29 - Hookshot flight: the remake's Hook_Move set, by slope (up a wall: Hook_Move_U90)

User: "link only ever plays the forward animation when being moved by the hookshot i need link to play a better animation
when going upward like the one in oot". The 2026-11-28 note "the remake has no clip for being pulled" was wrong: the
*_Hook clips sampled then are only the suffix ones; the remake's own pull set is Hook_* in
Player_Adult_02_H_Animation.anim.bfres - Hook_Move (+_U45 _U90 _D45 _D90), Hook_Move_St, Hook_Move_Ed / _Air_Ed /
_Cliff_Ed / _Climb_Ed / _Ladder_Ed at the same five angles, Hook_Aim, Hook_Shoot, Hook_Return, Hook_Catch.
- Sampled into work/link_hookmove_anims.json (own file; bake_link_anims.py SRC_HOOKMOVE), baked 11 clips: Hook_Move x5,
  Hook_Move_Ed x5, Hook_Move_Cliff_Ed_U90. OoTBridgeLinkAnims.bin 51 -> 62 clips (all old ones kept, checked).
- FK of the clips (root x/z dropped as Overlay does): Hook_Move holds the hookshot ~0.8 m up and trails the body behind;
  U90 has the hookshot 0.70 m up, body hanging under it (toes -1.26 m), 0.3-0.5 m toward the wall. Hook_Move_Ed ends
  standing at the origin; Cliff_Ed_U90 ends standing with the soles 0.23 m over it.
- item_tools.inl: g_pull.pitch (slope from -> to at the bite); PullPitch (90 deg while reeled up a wall);
  PullAnim: stage 0 and 3 -> kPullClipMove, new stage 4 (after the lift) -> kPullClipCliffUp over 0.5 s (player rises to
  topZ - 16 in the first 40 %, forward onto the top from 30 %), then its last frame fades 0.2 s. The lift -> stage 4
  hand-off moves the player up kPullLiftBody (71 u) as the body raise drops, so the model doesn't jump. A plain pull now
  lands with Hook_Move_Ed (was Wall_Hit_Hook 40-53). Hanging/dropping (Wall_Hit_Hook) and the old ledge climb
  (Cliff_Climb_Ed_Hook) unchanged.
- item_models.inl PoseOverlay: the two nearest of the five angles blended by the slope (eased 0.1 s); the body raised on
  Root by 0 / 0 / 0 / 50 / 71 u (D90..U90) so the hookshot sits at Link's hands; the landing lowers it over the tail.
- Built; DLL + anims deployed to "OoT Bridge (test)" (previous in %TEMP%\*.before-hookmove). Not tested in game.

## 2026-11-29 - Ocarina: notes as the remake plays them, and the song replayed before its effect

Asked (via the main session): the ocarina's notes in Skyrim should sound exactly as in OoT (samples, pitch per note,
length/attack/release, the stick's bend, volume), and a correct song should be played back in full, as OoT does, before
its effect.
- What the remake does, read from the user's own romfs: the notes are Stream/Ocarina_{D,F,A,B,HighD}.bwav (48 kHz
  mono, 7.2 s, no loop; f0 596 / 700 / 895 / 1001 / 1191 Hz - the same five pitches the plugin already used). The
  SLink2 file (slink2.Product.111.bslnk, XLNK v0x22; decoded by hand: PDT at 0x3960, asset params at 0x42F8, direct
  values at 0x80110) has the user with the 112 ocarina asset calls: "Ocarina_<note>" plays Ocarina_<note> in group
  OcarinaPlaying on bone Performer_Head, Volume and Pitch unset (1.0), **StopFrame 3** (a 3-frame fade when the note
  stops); "System_Ocarina_<note>" is the same sound in group SystemDefault. Each song is **"Melody_<song>" ->
  Ocarina_<song>** (also default volume/pitch): that recording is OoT's replay, the melody with its accompaniment
  (5-11 s; a warp song's runs on into its warp music, 17-21 s). The remake ships the chromatic notes Ocarina_LowB ...
  Ocarina_HighF - exactly three semitones either side of the five notes, the room the N64's sharp/flat (+-1) and stick
  bend (+-2) need - but no bend parameter was found in SLink2 and the remake's text never mentions one, so its own bend
  isn't confirmed.
- Before: notes were cut to 0.75 s with a 0.12 s fade at export, several could ring at once, and a button's release did
  nothing. On OoT's ocarina (the main route) a correct song played nothing here (OoTSongSound=0), and where it did, the
  replay started with the chime and the effect came at most 6.8 s in (Zelda's Lullaby's replay runs 9.3 s).
- tools/export_ocarina.py: notes exported whole (7.2 s). OoTBridgeOcarina.json gets "replay" per song - when the effect
  comes: where the recording's level last stands above 10% of its peak; for a warp song, where its warp music starts
  (largest level jump 2.5-8 s in). Measured: Zelda 9.30, Epona 6.70, Saria 5.05, Sun 3.90, Time 9.20, Storms 4.00,
  Minuet 3.60, Bolero 5.80, Serenade 4.00, Requiem 6.00, Nocturne 5.35, Prelude 4.00 s. Re-run on the user's files
  (mod/, not in git).
- src/ocarina.inl: one note voice (NoteOn / NoteRelease / NoteOff): a new note cuts the last, a note sounds while its
  button is held (OoT's note buttons from OoTNoteButtons, or A / d-pad / right stick on the Skyrim-side ocarina) and
  stops with FadeOutAndRelease(100 ms) = StopFrame 3 at 30 fps. Bend (NoteBend): the left stick's Y bends the held note
  up to +-2 semitones at 0.8 tilt (0.1 dead zone) through BSSoundHandle::SetFrequency - OoT's N64
  AudioOcarina_BendPitchTwoSemitones; the stick is only read, OoT still gets it. Songs (StartSong): the success chime at
  once (held note cut), the replay 0.7 s later (kReplayDelay: the chime's loud part; the remake's own gap not measured),
  the effect at kReplayDelay + replay. A finished song's recording now plays out after the screen closes (a warp song's
  music used to be cut ~8 s in); other closes still stop it.
- plugin.cpp / INI: OoTSongSound default 1 (OoT's own sound isn't heard in Skyrim), new [Ocarina] OcarinaBend=1. The INI
  parser's else-if chain hit MSVC's nesting limit (C1061) with one more key: OcarinaBend is read before the chain.
- Not done: sharps/flats (N64: R up / Z down a semitone) - the remake's buttons for them aren't known, and OoT's L/R are
  notes under the Normal key assign.
- Not tested in game.

## 2026-11-29 ~04:20 - RB quick select (the remake's ShortCut carousel); no "Talk" prompt for enemies
- Handed over by the "Passthrough method attempt" session: "can you make an RB menu for skyrim like in OOT so it works
  better", "whatever gear item is selected in the skyrim side should be auto equipped on the oot side".
- Remake reference: ShortCut_01 / PaShortCutSlideList_00 / PaItemBtn_00 (a horizontal slide list of item buttons,
  the cursor fixed in the centre with arrows, the name below, the screen dimmed; ShortCutCursorLine/Glow).
- item_menu.inl: RB (0x200) while following with the grid closed (Skyrim doesn't get it meanwhile) opens the quick
  select; left stick / d-pad slides it (a carousel, wraps); letting go of RB or A chooses, B cancels. Choosing goes
  through the new ChooseCell (the grid's choice code, shared): the reader's "put <value> on RT" request (which now
  pulses OoT's pause so OoT swaps the live item), Skyrim-side potions / scrub seed as before. WantsPad() includes it,
  so OoT's input is held while it is up. Grid choice unchanged in behaviour (plus: re-choosing the RT item while a
  Thu'um is on RT takes RT back).
- menu_ui.inl: QuickCount / QuickCell / QuickIndexOf (owned Items-page cells + the potion cells, in cell order),
  DrawQuick (dimmed screen, item boxes 380 units every 480, centre 1.1x with the qs cursor, gold glow on the RT item,
  counts, the Skyrim bow's icon via BowSwap, name / age note, "Quick Select", RB Select / B Back).
- oot_hud.inl: the remake's RB tag over the RT box with two page dots each side (the box stays "RT": use = RT, select
  = RB, as the remake's HUD).
- make_oot_menu.py: "qs cursor" (ShortCutCursorGlow+Line), "page on/off" (SortPage), L hud.rb / qs.*.
- plugin.cpp FindInFront (user: "dialogue showing a talk prompt for enemies it should not do that"): living actors
  hostile to the player or in combat with him are skipped (no prompt, A doesn't talk to them); the dead still searchable.
- Built clean; deployed with Skyrim closed: DLL, menu.dds, OoTBridgeMenuUI.txt (backups *.before-quickselect). NOT
  tested in game. Unknown: whether OoT's own RB quick select reacts to the opening press before kWantsPad holds it
  (OoT's stick is held, so its own cursor can't move; the reader's write lands after RB's release).

## 2026-11-29 - Thighs through the vestless tunic: skirt lift for leg swings OoT didn't make
- User (screenshot, adult Link walking up a slope, Simple Tunic): "links legs ... are clipping through the tunic when
  moving" - the raised thigh comes out through the skirt front just below the belt.
- Offline reproduction (work/simpletunic/clip_eval.py: OoT clip or a raised thigh on the bind skeleton, the plugin's
  cloth solver via tools/cloth_sim_oot.py, LBS of pants + skirt, z-buffer renders): OoT's Move_Run/Move_Walk key the
  skirt's top ring (Ph_SkirtAdult_1_*, up to ~70 deg) and the cloth's reference mesh follows them - with those keys the
  front rides over the thigh; without them (or for a thigh swing beyond the clip) the thigh pokes through, as in the
  screenshot. The cloth's thigh capsules alone can't push the 118-particle skirt out. The stock/overhaul Hood_B did
  the same; the vest covered it.
- Live check (autopilot run on the safe field + tools reading Local\OoTBridge_Pose_v1, work/simpletunic/read_pose.py):
  the stream carries the keyed lift (Ph_SkirtAdult_1_Front up to 78 deg while running). So OoT's own steps are fine;
  the gap is footplant's IK on slopes (and mantle/swim/item overlays) bending a thigh with no skirt keys.
- plugin.cpp skirtlift: Capture() records each thigh's forward swing (model frame, from the locals) right after the
  streamed pose is applied; Apply() after footplant turns the ring-1 bones (adult Ph_SkirtAdult_1_*, child
  Ph_Skirt_1_*) about Link's side axis by gL*dL + gR*dR (extra swing beyond OoT's, forward part only; gains fitted to
  OoT's run/walk keys, rms ~5 deg: front panels 0.9 own thigh / -0.2 other, centre 0.41 each, sides 0.12 / -0.4, back
  -0.45 each; clamp -60..75 deg), before the cloth step. Offline with this lift: thigh raised 65 and 85 deg stays
  under the skirt. INI SkirtLift=1 (repo + deployed). ClothOoT/SkirtLift/ClothExtraDamping parsing moved into
  ParseClothKey (the settings else-if chain hit MSVC's C1061 nesting limit).
- Deployed (Skyrim closed): DLL 06a83cf72e20 (.before-skirtlift; DLL+PDB in work/crash_builds/06a83cf72e20; built from
  the shared tree, other sessions' current source included). Not tested in game.

## 2026-11-29 ~05:00 - Two-hander shown twice; child switch black screen again
- User (screenshot, adult with a greatsword): "when switching too a 2h weapon, it show a duplicate of that weapon in links
  hand"; "switching to child link is giving oot a black screen again".
- Duplicate: Skyrim reports a two-hander in both hands, so ShowGear also hung it as the "left-hand weapon" on Weapon_R
  (log 04:45:59). The left-hand weapon is now skipped when it is the right hand's own weapon. Deployed (Skyrim closed):
  DLL 26f6163135ec (backup .before-2hdup). Not tested.
- Black screen: reader side normal (era fix done, toggle accepted, HyruleField_Child loaded, loading=False); no pause
  pulse ran during it (the last was the sword swap before); Longshot kept presenting frames to the end of the run (log
  ends 04:49) - a picture left dark (a fade?), as at 23:33. Cause still unknown; asked the user whether opening and
  closing OoT's pause menu brings it back.

## 2026-11-29 ~04:55 - Ocarina: the song's replay didn't play on OoT's ocarina

User (tested, via the main session): "the full song playback after completing the chime isnt working".
- Deployed DLL was the 04:23 build (has the replay code). SKSE log 04:44:35: "EponaSong played on OoT's ocarina ... ->
  horse", effect 7.5 s later (0.7 + the old 6.8 s fallback: the deployed OoTBridgeOcarina.json was still the 11-27
  one, no "replay"), and no "replay" line: s.songSound was false.
- Cause: the replay was tied to OoTSongSound, and the deployed INI (a copy kept apart from the repo's, with keys the
  repo's lacks) still has OoTSongSound=0, overriding the new default 1. The chime the user heard was OoT's own: the
  song lock swaps OoT's success replay (Dm_SY_Ocarina E46) for a silent wait, so OoT only rings its chime.
- Fix (ocarina.inl StartSong): the replay always plays here; OoTSongSound now means only "ring our chime too" (OoT
  rings its own), default back to 0 in plugin.cpp and the repo INI. The replay log line says whether Skyrim's audio
  took the sound.
- Built 04:54 (the 04:52 DLL was another session's concurrent build, from before this fix; checked the new one has
  the fix's log text); deployed to "OoT Bridge (test)": the DLL, OoTBridgeOcarina.json (with "replay") and the 22 ocarina WAVs
  (full-length notes); the old ones in %TEMP%\ootbridge.before-ocarina-replay. Not tested in game.

## 2026-11-29 ~05:05 - Riding: Link's sway, the spur's speed, Epona's slow gaits
- User (04:44 ride): "epona's movement animations seems slower than they should be", "the faster function isnt working",
  "link still moves side to side when mounted on horse". Log: rider clips ran in step with Epona's model (Horse_Wait,
  Move_Gear_3 at 445 u/s, Move_Gear_2 at 148 u/s); one spur, "gallop on" then off after 1.6 s, no speed measured.
- Sway (rider_pose.inl): the model hangs under the player's 3D, which Skyrim moves with its rider; it was placed from
  horse->GetPosition() and the player's heading, mixed with the player node's world of another moment. Now its local
  transform comes from the horse 3D node's world and the player node's world of the same moment: rotation
  P^T * H * (OoT->Skyrim), the rest Root put on the saddle given in the horse frame (Epona's rest Root at her size, or
  the SaddleBone as H^-1 * world). Unverified that both worlds are always from the same update.
- Spur (epona_ride.inl): besides ActionSprintStart, the horse's SpeedMult is raised by EponaSpurBoost (0.5 = +50%,
  of max(base, 100)) as a temporary modifier while the spur lasts (pace > 0.3), CarryWeight nudged +-0.1 so Skyrim
  re-reads it, taken back off the same horse on spur end / Stop. 0.7 s after a spur the log says "epona: spurred:
  <speed> u/s, horse sprinting <bool>, SpeedMult <n>".
- Epona's gaits (epona_horse.inl, the Epona-model session's file, one number): the gear clip's rate floor 0.5 -> 0.85.
  Her gait speeds from the bake: Gear_1 0.85 m/s (59 u/s), Gear_2 2.78 (194), Gear_3 5.6 (392), Top 8.33 (583) at
  size 1; a Skyrim horse's in-between pace (148 u/s) played Gear_2 at ~0.7x.
- Deployed (Skyrim closed): DLL with these (work/crash_builds), EponaSpurBoost=0.5 in both INIs; backups
  *.before-spurboost. Built clean; not tested.

## 2026-11-29 - Thighs still through the tunic on flat ground: pants slimmed under the skirt
- User (screenshot after the skirt-lift build, flat road): "still clipping when walking and running" - a patch of the
  thigh through the skirt's lower front near the hem.
- Offline (clip_eval.py contact sheets, OoT's Move_Walk / Move_Run with the keyed Ph_SkirtAdult_1 lift streamed as in
  game, the plugin's cloth): small patches near the hem in most walk frames, larger ones running - the cloth already
  follows the remake's own motion; the thigh is simply a little fuller than the skirt's swing allows.
- tools/export_oot_skeleton_nif.py shrink_thighs: the pants (Mt_Inner) pulled toward each Leg_1->Leg_2 axis by the
  vertex's Leg_1 weight, 2.5 cm from y 0.64 m up, smoothstep to nothing at 0.50 m (the thigh under the hem keeps its
  shape). Env OOTR_THIGH_SHRINK (metres, 0 = off). Sheets: 1.5 cm left specks running; 2.5 cm clean in every walk and
  run frame. Side render: no visible change. Only Link_Inner_Shirt_Inner_Body2 changed (435 verts).
- Deployed (Skyrim closed): linkadult_oot.nif 1cad2069 (.before-thighs; old mod/ copy work/simpletunic/backup_mod).
  The skirt lift (DLL 06a83cf72e20) stays for slopes. Child not checked. Not tested in game.
- 04:55 Bridge menus pause Skyrim (user: "the custom menu and quick menu should pause skyrim like it pauses oot ... an
  option ... to make it do a slowdown instead of pause, but pause should be on by default"): item_menu.inl
  UpdateMenuTime (start of Tick): while the grid or the quick select is up, MenuPause=1 sets Main::freezeTime (only
  if it wasn't set; cleared after), MenuPause=2 sets BSTimer's global time multiplier to MenuSlowdown (0.25) and
  restores the previous value, 0 leaves Skyrim alone. Keys read straight from the INI in item_menu.inl (plugin.cpp's
  else-if chain is at MSVC's nesting limit, C1061 earlier today). The tick keeps running while frozen (TimerThread
  queues MainThreadTick as an SKSE task once the per-frame hook is quiet 100 ms). INI [ItemMenu] MenuPause /
  MenuSlowdown (repo + deployed). Built clean, DLL deployed (backup *.before-menupause); not tested in game.
  Unverified: freezeTime stopping the world while the overlay and input go on (as the console's frozen time).
- User: when it's black "the controller on the skyrim side stops tracking links movements" - OoT runs (frames
  presented, guest frames advancing) but Link stays at the safe field's spawn (110.7, 90.6) and takes no input after
  the toggle: OoT left in some paused / transition state. The treadmill can't teleport (no snapper), so not it.
- Reader guards (restarted, tab c17; Longshot was closed): no pause pulse from the moment an age switch is asked until
  25 s later (one asked for meanwhile runs after, once OoT isn't loading or in an event); the age toggle waits 3 s
  after any pulse; for the 20 s after a switch the reader logs Sequence_IsPause / Sequence_GamePauseRequestCount /
  loading / event whenever they change ("item watch: after the age switch: ..."), so the next black screen shows
  whether OoT is left paused.

## 2026-11-29 ~05:20 - Riding: her speed held at Epona's
- User: "base non galloping movement feels slow, even galloping feels slower than it should be". Log (04:58 ride): full
  stick (pace 0.97-1.0) gave 205-236 u/s - under Link's own run (~380) - where the ride before gave 445 at the same
  pace; spurred 669 u/s (sprinting, SpeedMult 150).
- epona_ride.inl: the fixed spur boost became a speed hold. Four times a second the horse's SpeedMult (temporary
  modifier) is moved half the way (sqrt of target / measured, clamped 40..800) toward EponaCanterSpeed x pace (600 at
  full stick) or EponaGallopSpeed while a spur lasts (950); CarryWeight nudged +0.1 / -0.1 by turns so Skyrim re-reads
  it; everything taken back off the same horse when stopped / backing up / the ride ends. Not from a stand (< 40 u/s).
  The once-a-second stick log line now has speed, target and SpeedMult. INI EponaSpurBoost -> EponaCanterSpeed,
  EponaGallopSpeed (both INIs).
- Seen in the same log: the turn probe chose "direct" this time (the ride before: Skyrim's own turn); both steer.
- Deployed (Skyrim closed): DLL 6274cac40103 (work/crash_builds); backups *.before-speed. Built clean; not tested.

## 2026-11-29 ~05:20 - Black screen gone; young Link's sword grip relearned; quick select vs OoT's own RB menu
- User: "black screen fixed"; "when switching to young link weapons wont draw"; "the fast menu messed up on young link,
  i selected slingshot as young link but in oot it selected magic beans, i then switched to the boomerang and it
  switched to a potion".
- Sword draw: OoT's child swings registered (hitbox live) but the reader never reported "sword out" (grip 40.8 deg off):
  the child grip it compares with was learned at 03:49, before the pause pulse made OoT hold the save's gear (Deku
  Shield), and a learned file was never replaced. Now every attack while the check says "away" relearns it, guarded
  against tool poses by the remake's own grip (Wait_Sword_Shield f0, work/bridge/shield_grip_R_child.json, <= 30 deg
  instead of 20 vs the last learned one).
- Quick select: the plugin sent SlingShot / Boomerang and the reader wrote them (read back), but the RB press also
  opened OoT's own quick select: OoT paused (IsPause 1, pause requests 1) and its shortcut slot 1 (Enum #65) went to
  MagicBean, then BottleC, its pick put on as it closed; the reader's pulse was skipped (already paused). Reader: an
  RT pick waits (<= 2.5 s, the host gives up at 3) for OoT's pause to end, then writes and pulses; shortcut slots
  #65 / #125 changed during that pause are written back to their pre-pause values. The UI session told.
- OoT's shortcut slot 1 still reads BottleC from the test (it read Boomerang earlier in the night); not touched.
- Reader restarted (tab c18). Plugin unchanged. Not tested in game.

## 2026-11-29 ~05:10 - Sun's Song: only one hour passed

User (tested, via the main session): "sun song not functioning properly, it should pan up to the sky and then it should
pass time to the next day or night cycle, it current only advances one hour".
- Log 05:01:35: "Sun's Song: 3.3 h -> wait 3 h (outdoors: sky pan)" (the right target, dawn), the pan ran (Skyrim look
  angle -0.05 -> -1.07 by 05:01:36.6, toward -1.25), "waiting 3 h" at :37.22, the wait menu closed and "wait over" at
  :38.15 - about one in-game hour.
- Cause: Skyrim's wait counts down PlayerCharacter sleepSeconds (Actor::AdvanceSleepWaitTick, iSecondsToSleepPerUpdate
  per update), and the menu's "OK" fills it from the menu's own slider, which opens at 1 hour - the hours handed to
  the "OK" callback are ignored. Nothing else adds or caps an hour.
- Fix (ocarina.inl SetSunWait): once Skyrim's wait is running (right after "OK", or the next frames if it starts late),
  sleepSeconds := the game seconds left to 6:00 (night) / 18:00 (day), so Skyrim's own wait runs to the hour itself.
  Logged: the slider's seconds, the new length, and the hour when the wait ends. The pan up / down is unchanged.
- Built ~05:10, deployed the DLL to "OoT Bridge (test)" (previous in %TEMP%\ootbridge.before-sun-wait). Not tested in
  game; the sleepSeconds units (game seconds) come from CommonLib's note, so check the log line on the next test.
- Slimmer (user: "go forward with making epona a bit slimmer"): export_epona_nif.py --slim (default 0.9) narrows the
  mesh side to side (positions x 0.9, normals by the inverse squeeze); skeleton, bind pose, clips and cloth setup are
  unchanged, so they all still fit. Before/after front view: work/epona_slim_compare.png. Redeployed epona.nif
  (no DLL change). Not seen in game.

## 2026-11-29 - Hookshot and boomerang grab OoT's pickups
- User: "the hookshot and boomerang should be able to grab these drops current it isnt able to". They only looked for
  Skyrim references (Grabbable); the pickups are NiNodes under Link's root (oot_drops.inl g_drops).
- oot_drops.inl: Drop.carrier (1 claw, 2 boomerang); GrabNear(at, radius, carrier), NearestOnLine(from, dir, max,
  radius), CarryTo(carrier, at), Deliver(carrier) -> Collect. A carried pickup skips falling, walk-in collection and
  expiry (fresh lifetime when grabbed); if its carrier stops moving it for 0.5 s (cancelled, follow off) it falls there.
- item_tools.inl (forward declarations of those, outside itemtools): FireHookshot aims at a pickup on the aim line
  nearer than any item / enemy / wall (kind 4, 60 u off the line); every frame out, a pickup within 55 u of the claw
  is grabbed and the claw reels in at once; reeled to Link, it is collected. The boomerang grabs any pickup within
  60 u along its whole flight without turning (several per throw) and delivers them on the catch.
- Built clean (with the other session's current oot_drops source: Skyrim-item drops in progress); DLL copied to the
  repo mod folder; deployed to the MO2 mod once Skyrim closed (a later rebuild that still has it). NOT tested in game. Log lines
  "tools: ... OoT pickup(s)".

## 2026-11-29 ~05:30 - Sun's Song: a time-lapse on Skyrim's clock instead of the wait menu; the pan to the sky

User (tested 05:14): "sun song time still not advancing like it should also the camera pans up but to to the sky".
- Log 05:14:29: "4.0 h -> wait 2 h", "waiting 2 h" at :31.78, "wait over at 4.30 h (wanted 6:00; the wait's length was
  never set)" at :32.71. sleepSeconds read 0 the whole time, so the ~05:10 fix never took hold; the hidden wait menu
  closed ~0.93 s after "OK" in both tests, 0.3-1 h passed. Why the menu's wait ends there isn't known (nothing in the
  bridge closes it: SkyrimMenuWantsPad only hands the controller over).
- Pan: the look angle did reach -1.24 (target -1.25, 72 deg), but the wait menu paused the game the moment it got there,
  and 72 deg in the third-person view still showed the hills.
- Now (ocarina.inl): no wait menu. kSunLapse raises Skyrim's timeScale so the engine's own clock runs the hours to
  6:00 / 18:00 over 2.5-5 s (2 s + 0.25 s per game hour), each frame timeScale = hours left x 3600 / seconds left (at
  least 20), stopping on the hour; then timeScale goes back to its old value (also on any Close, and a 20 s cap). The
  camera pans to kSkyLook -1.45 (83 deg), stays on the sky through the time-lapse, then pans down. Logged: the
  time-lapse's timeScale, the hour reached and the restore.
- Built ~05:30. Skyrim was running (DLL locked): copied to "OoT Bridge (test)" by a background wait once it closes
  (previous in %TEMP%\ootbridge.before-sun-timelapse). Not tested in game.

## 2026-11-29 ~05:45 - Child RT read as a spin attack; Hover Boots off lower edges; item get: child pose, gear, camera, text
- User: "now when child link uses his gear button he automatically swings his sword whenever rt is pushed or held";
  "hover boots arent working from certain edge heights"; item get "isnt playing correctly, he also doesnt sheathe his
  weapons and the camera doesnt pan infront of him with text say 'you found x' like it should".
- RT -> sword: since the pause pulse makes OoT really hold the picked item, child Link's slingshot / boomerang raise the
  player block's hitbox flag (+0x3190) with no swing animation - the attack watch's "spin attack" - so the host drew
  his sword, put the tool away and hit (log 05:12:39 on). Reader (child only; the adult hammer lands on that flag): a
  hitbox with no slash / jump animation counts only within 1 s of the sword button (a spin is held and let go, or a
  quick press); otherwise it is a tool's and ignored. Reader restarted (tab c19, while Skyrim ran; it reconnected).
- Hover Boots: only a step with no ground within MaxStepDown hovered; a drop with ground below (the 26-unit fall rule)
  just fell. Now a step down past kFallStartDrop asks HoverAllow too: level for the boots' second, then the fall.
- Item get: Child_Evt_Get baked (child Evt_Get, 91 frames; .bin 63 clips - other sessions' clips included - checked 0
  bytes over) and used for young Link (he had no pose); the gear shows sheathed while it plays; FollowCamera swings
  the camera round to Link's front (in 0.6 s, back over the last 0.5 s); the talk window shows "You found <item>!"
  (ootdialogue::ShowSystemLine / HideSystemLine, only when no Skyrim dialogue has the window).
- Deployed after the user closed Skyrim: DLL 02bc49bf3a0b (rebuilt from the shared tree), .bin (63 clips); backups *.before-round17. Not tested.

## 2026-11-29 ~03:25 - Pickups no longer carried along by Link's movement
- User: "when link moves around the pickups seem to follow the same angle as link is facing".
- Cause: the pickups (oot_drops.inl) and grass leaves (grass_cut.inl) hang under Link's root and were placed in their
  Tick (MainThreadTick) from g_link.root->world - last frame's transform; the player then moved/turned and the root
  with it, so each frame every pickup was shifted and turned by Link's own step/turn. The held key item
  (itemget::UpdateHeld) is placed in LinkModelFrame, after the player update, and never had this.
- Now: Tick keeps the physics (pop, fall, land, leaves' flight); ootdrops::PlaceAll / ootgrass::PlaceAll (new, split
  out of Place/UpdateBurst -> PlaceBurst) run in LinkModelFrame right after UpdateLinkGear. New pickups/bursts are also
  placed once at spawn so they never show at the root's origin. Forward declarations in plugin.cpp.
- item_models.inl (bomb visuals, held items) already places in LinkModelFrame (itemmodels::Update at the end of
  UpdateLinkGear): not affected.
- Deployed (Skyrim closed): DLL F02AA3648CBBF6F04F9BB19850929ED9 (DLL+PDB in work/crash_builds). Not tested in game.
- Locomotion (user, after testing: "epona moving in skyrim just doesnt look natural, can you port over her actual
  movement animations from OOT?"). The test log (05:12) showed the remake's clips were already playing (14 clips,
  size x1.06), but: ridden she ran 600 u/s and 900-950 spurred against her gallop's own ~620 (legs up to 1.5x), only
  the straight gait loops existed (no leaning into turns, no hills, no starts/stops), gears switched by nearest speed
  with no hysteresis, and the jump clip started late with its own 1.2 m body rise on top of the horse's jump. Also
  "cloth: SimulationMesh_FrontHair / TopHair ... left out": the mane and forelock had no physics.
- bake_epona_anims.py v2 ("EPNA" version 2, 10.8 MiB, 51 clips): each gait + Curve_L/R + Upslope/Downslope, starts
  Move_Gear_0_Go / 0To2 / 0To3 (they end at Gear_1/2/3 speed), stops Move_Gear_1_Stop_F0/F12/F24, Move_Back_St/loop/_Ed,
  Wait_Curve_L/R start/loop/end, Jump_Gear_Top and Jump_Gear_3 with take-off/landing marks (body above its first-0.4 s
  height; Top 1.27/2.40 s, Gear_3 1.33/2.13 s) and that rise clamped off. Curve twins turn 40 (walk) to 64 deg/s.
- epona_horse.inl: pose sources (a clip, or the gait = gear at a shared stride phase blended to its Curve twin by
  turn rate / the twin's own and to its hill twin by climb/speed / 0.35) crossfading with smoothstep; Locomote() state
  machine (appear, start by speed half a second ahead, gait with gear hysteresis +-12% around the geometric middles,
  rate 0.85-1.45x, stop clip by the walk's 34-frame step phase, back start/loop/end, spot-turn start/loop/end, jump
  from take-off fitted to ~0.8 s air, holding the landing reach until touchdown, landing + 0.45 s, falls after 1.6 s,
  swim). Logs "epona horse: gaits ..." once and "epona horse: jump (...)" per jump. RiderSync (rider_pose.inl's hook,
  another session's) now reads the pose source: the gait reports its gear clip and stride phase.
- Cloth: LoadInto names the missing bones in its warning; JointIndex may append joints found late. Epona's lookup
  falls back to GetObjectByName (with parents first) when the tree walk misses a name (Head was the common bone of the
  two dropped pieces; why the walk missed it is not known - the log will say "cloth joint Head found by name").
- Deployed: DLL 2602A86674E60F920C28414C6EBB03A9 (work/crash_builds/2602a86674e6; old kept as .before-eponagaits),
  OoTBridgeEpona.bin v2. Not tested in game.

## 2026-11-29 ~06:00 - Biggoron Sword: OoT swaps swords only from its equipment screen
- User: "swapping to a 2h weapon in skyrim is still not equipping the biggoron sword in oot".
- Log 05:14:50: EquipWeapon := Weapon_Sword_Biggoron written, read back, pause pulse "done" - OoT kept the Master Sword.
  Live test: EquipWeapon := Biggoron (targeted, read back, adult, owned), the user opened and closed OoT's real pause
  menu and drew the sword: still the Master Sword. So unlike the RT item (taken back from GameData on a pause), the
  sword is only swapped by OoT's equipment screen's own equip (or a scene load: the age switch's era fix works). Record
  put back to Weapon_Sword_Master to match.
- The control bridge has no way to call that equip (mem read/write, press, age, teleport...), and pressing through OoT's
  menus is ruled out, so the OoT-side swap stays undone. The Skyrim side keeps the remake's two-handed set over a
  Skyrim two-hander (the Biggoron look); OoT's hits keep the Master Sword's reach. The reader's EquipWeapon write stays
  (a later scene load then brings the Biggoron in).
- User: the GameBanana mod "Hyrule Armory" (740938, PixelSage; source github.com/pixel-sage-mods/hyrule-armory) swaps
  sword and shield from its own menu in OoT. Read (API + source, not run): its Longshot edition is an HSML code mod
  (HSML Code Mod Loader, gamebanana 741559; a DLL with HsmlInit(const HsmlApi*, dir), a->Hook / a->HostSym / HostOf).
  "Hyrule Armory Sync" calls the game's own equip-by-name at main offset 0xA7ACD0 (guest 0x80020000 + offset;
  hhs_call5(c, 0xA7ACD0, pouch, nameObj, 3, 0, 0), then 0x33AC230 with 1; owned check 0x5963E0 >= 1; clear 0x33A6A40)
  when its LB drawer closes; fixed offsets, fails closed on another build. It doesn't watch GameData and has no IPC, so
  it can't take the bridge's requests. Possible route: an own HSML code mod (written from these facts, not its GPL code)
  that equips on the bridge's request. Asked the user to install HSML + Hyrule Armory (Recomp edition) first as a
  check that the offsets match their Longshot build.

## 2026-11-29 - Tunic weave (the flat tunic) and adult eyelash colour
- User (screenshot): "the actual tunic texture of links tunic is completely flat"; then "fix adult links eyelashes
  being grey".
- Cause 1, adult: the Simple Tunic's Hood_B has a collapsed UV0 (4558 of 5800 triangles zero-area; its real garment
  layout is UV1, which stock models carry identical to UV0). The NIF took UV0, so the tunic sampled its AO/normal at
  collapsed points: flat green. export_oot_skeleton_nif.read_dae now takes UV1 when UV0 is >20% zero-area and UV1 is
  clean (logged). Other Simple Tunic / 1998 pieces have clean UV0.
- Cause 2, both ages: the remake's cloth samples the woven tile Angin_Tile_A_* (albedo, normal, roughness, AO) through
  ns_tex_mtx0 = 9 x 10 (adult Mt_Angin) / 7 x 7 (child Mt_Cloth, Mt_Cloth_Pants) - MatDump (fixed: null
  ExternalFiles on these models). convert_textures stretched the tile once and never used its normal.
  New tools/bake_cloth_tile.py bakes it into the garment layout at 4096: per texel the tile point (tile UV x tiling),
  diffuse = tile albedo x garment AO x tile AO (mean kept), normal = garment normal + tile normal turned into the
  garment's tangent frame (per-triangle polar part of d uv0/d uv1), UDN blend, spec from the tile roughness; 8 px
  gutter; DXT1/DXT5 with a full mip chain. Child: garment UV0, tile UV1 (AO islands checked against both sets); adult
  Simple Tunic: both on UV1.
- The Simple Tunic's Mt_Angin AO still carries the removed vest's shadow (stock AO is near black under the vest; the
  mod painted over parts) -> dark blocks on the torso. --ao-fill raises the AO to >= 0.85 inside bind box x +-0.21,
  y 0.55-1.48 m (soft 5 cm edge); folds stay in the normal map.
    python -I tools/bake_cloth_tile.py --dae work/simpletunic/exported/Player_Adult.Player_Adult/Player_Adult.dae --geom Hood_B_low__Mt_Angin --src work/simpletunic/adult_src --garment Mt_Angin_Player_Adult --scale 9 10 --garment-uv 1 --tile-uv 1 --ao-fill -0.21 0.21 0.55 1.48 0.85 --out <tex> --mat Mt_Angin
    python -I tools/bake_cloth_tile.py --dae work/simpletunic/exported/Player_Child.Player_Child/Player_Child.dae --geom Head_Band__Mt_Cloth --src work/simpletunic/child_src_Player_Child --garment Mt_Cloth_Player_Child --scale 7 7 --out <tex> --mat Mt_Cloth
    (pants: --geom Pants_Main_low__Mt_Cloth_Pants --alb Angin_Tile_A_Dark_Alb --mat Mt_Cloth_Pants)
- Eyelashes: the adult's Eyelash_CmnTex_Chara albedo is neutral grey (0.32; the remake tints it in its shader).
  convert_textures: Mt_Eyelashes tint='hair', shade 0.85 (new 'shade' option); the installed Mt_Eyelashes_d recoloured
  as make_child_hair.py does the child's: the brows' colour x 0.85 (0.45, 0.34, 0.15), light/dark detail kept, no mips.
- Renders: work/simpletunic (bind previews), torso close-up shows the weave; child's coarse blotchy tile -> fine weave.
- Deployed (Skyrim closed) into mod/ and OoT Bridge (test): linkadult_oot.nif 252906cf (UV1 + slimmed thighs),
  adult Mt_Angin_d/_n, child Mt_Cloth_d/_n + Mt_Cloth_Pants_d/_n (backups *.before-weave, old mod/ files in
  work/simpletunic/backup_mod/weave), adult Mt_Eyelashes_d 0ad8e5ed (.before-lashtint). Not seen in game.

## 2026-11-29 ~06:00 - OoTBridge Equip: an HSML code mod that equips swords with OoT's own routine
- User installed HSML + Hyrule Armory (Recomp edition): its LB drawer swaps swords on this build, so the routine and
  offsets match Longshot v3.2.0 here.
- Live, read-only: POUCH_CELL main + 0x4C7E0D0 -> 0x84e98e28 -> pouch 0x1067be5ee8; the pouch holds inline name
  objects { char* chars; u32 capacity; chars } (e.g. Obj_Rupee_Green, Weapon_Shield_Hylian).
- New bridge/hsml-equip/oot_bridge_equip.c (written from scratch from Hyrule Armory's interface facts - HSML API field
  order, the guest register context, the routine offsets, the name object - no code copied; its Longshot edition is
  GPL, this project MIT), build.bat (MSVC x64) -> OoTBridgeEquip.dll, installed as mods\OoTBridge Equip\hsml\.
  HsmlInit: fails closed on another build (memBase 0x100000000000 / mainBase 0x80020000), missing routines,
  HOS_OOTBRIDGE_EQUIP=0. Creates shared memory Local\OoTBridge_Equip_v1 (magic 'OBEQ', version 1, seq, ack, result,
  frames, name[64]); hooks a per-frame HUD function (main + 0x4E5420, where Hyrule Armory's HUD runs) and, when seq !=
  ack, saves the whole register context, builds the name object on the guest stack below sp, calls owned-count
  (pouch, name, 1) and, when >= 1, equip-by-name (pouch, name, 3) and the equip event (pouch, name, 1), restores the
  context, writes result / ack. Only Weapon_Sword_* / Weapon_Shield_* names.
- Reader: _native_equip puts the sword in that slot first (waits <= 1.5 s); the EquipWeapon write + pause pulse stays
  as the fallback when the mod isn't running. Reader restarted (tab c20).
- Not loaded yet: Longshot was started 05:45:57, the mod installed 05:51. Needs a Longshot restart; then hsml.log
  should say "[OoTBridge Equip] running". Untested: the per-frame hook choice and calling a guest routine from it.
- 06:15 "add more pages to our custom ui menu for powers": the menu's tabs are Items | Shouts | Powers (LB back, RB on,
  wrapping; was a two-way flip with the Thu'um). thuum_menu.inl: Collect's 30 cap gone; Refresh(p, shouts) keeps one
  kind; Entry.greater (kPower vs kLesserPower). menu_ui.inl: DrawFrame draws N tabs (shoulders follow);
  thuum::DrawPage shows the cursor's page of 30 (6 x 5; the cursor runs on through pages), page dots + arrows when
  there are more, per-kind empty text, powers captioned Greater (once a day) / Lesser. Built clean, DLL deployed
  (backup *.before-powertabs); not seen in game yet.

## 2026-11-29 ~03:45 - Skyrim's own grass as the clippings; pickups stay until Link leaves the area
- User: "the blades of grass that fly up should not be from oot, it should be from skyrim" and "pickups should not
  have an expiry time if not picked up, only despawn a pickup if the player leaves the area".
- grass_cut.inl SpawnBurst: each piece is its own copy (itemmodels::LoadSkyrimModelCopy, collision stripped) of a
  Skyrim model, under a plain NiNode per burst: GroundGrassModels(at) = the land texture's textureGrassList TESGrass
  models (the grass growing there), else the cut plant's own model. Sized by the model's worldBound radius to ~6 u
  (plants, 6-8 pieces) / ~5 u (land patches, 4), x0.8-1.25; local scale / root scale (world-unit models). The
  remake's fracture asset is gone: drop_grass_bits.nif + grass_fracture_* textures (repo mod/ and MO2), the exporter's
  grass_bits()/grass_fracture entry, the model table's grass_bits.
- oot_drops.inl: no lifetime or blink (kLifetime/kBlink/kItemLifetime/Drop::life removed). A pickup goes when
  collected, or when Link leaves its area (LeftArea: indoors another cell; outdoors another worldspace, an interior, or
  > kLeaveDistance 6000 u away; checked every Tick, also while hidden; carried ones excepted), or another game loads
  (epona_horse.inl OnRevert -> ootdrops::ForgetAll, applied next Tick). Follow off / death / no Link model: HideAll
  (nodes detached, pickups kept); a rebuilt root (age switch): EnsureHost hands them over; EnsureNode remakes a node
  (kInfo NIF, or the item's Skyrim model) when Link's model is back.
- Deployed (Skyrim closed): DLL 7D5F2FAA879A64D6C45BDF6AE77187DA (DLL+PDB in work/crash_builds), OoTBridgeItemModels.json. Not tested in game.
  Unknown until seen: how Skyrim's grass NIFs look drawn outside the grass manager (lighting/wind).

## 2026-11-29 - Tunic weave fix: broken normal-map mips (bands on adult, sparkles on child)
- User (two screenshots after the weave build): "tunic textures are completely messed up" - adult tunic in hard light
  and dark horizontal bands, child tunic sparkly with dark streaks on the skirt.
- Cause: bake_cloth_tile.dds_with_mips built each mip with Pillow's RGBA resize, which premultiplies by alpha; the
  normal maps' alpha is the specular (~0-0.12), so every level below the top blew up into white / magenta / cyan noise
  (work/simpletunic/dds_mip.py extracts a level to look at). Skyrim samples those levels at normal viewing distance;
  the offline renders read level 0 only, so they looked fine. Diffuse maps (alpha 1) were unaffected (md5 unchanged).
- Fix: colour and alpha resized separately per level. Re-baked; all levels checked (0, 2, 4, 6) for adult Mt_Angin_n
  and child Mt_Cloth_n.
- Deployed (Skyrim closed) into mod/ and OoT Bridge (test): adult Mt_Angin_n d62a9369, child Mt_Cloth_n 77ed7217,
  Mt_Cloth_Pants_n 02511e6d (diffuse files identical to the previous build; .before-weave backups still the
  pre-weave originals). Not seen in game.

## 2026-11-29 ~16:25 - Ocarina: the replay waits for OoT's chime to ring out

User: "the song is playing slightly before i finish the last note on the chime, so it sounds like the chime is cut off".
- The replay started 0.7 s after the song was recognised (on the last note's press, from the mirrored buttons; OoT's own
  report never came in this test). OoT's chime (SE_Sys_OcarinaWindow_Success00) is above 3% of its peak for 1.15 s, so
  0.7 s cut its last note. StartSong also cut the held last note at once.
- ocarina.inl: the replay starts after INI [Ocarina] SongReplayDelay (new, default 1.4 s; 0-5); the last note keeps
  sounding until its button comes up, or until the replay starts (releases now drained in kSong too). The effect time
  moves with it (SongReplayDelay + the song's "replay").
- plugin.cpp reads SongReplayDelay before the else-if chain (MSVC nesting limit). Added to the repo INI and to the test
  folder's own INI (one line after OoTSongSound). Built ~16:25, deployed to "OoT Bridge (test)" (previous in
  %TEMP%\ootbridge.before-replay-delay). Not tested in game.

## 2026-11-29 ~16:45 - Biggoron drawn in Skyrim, young Link's tools vs his sword, item get held over his head
- User (after the 16:15 run): "biggoron sword equips in oot, however on the skyrim side link doesnt draw the 2h weapon";
  "young link still drawing and swinging sword when using a tool"; "when finding a new item, link doesnt hold the item
  above his head when the music is playing". hsml.log: "[OoTBridge Equip] Weapon_Sword_Biggoron equipped" 16:18:07.
- Biggoron draw: with the two-handed sword his shield hand is on the hilt, so the reader's shield-grip check never said
  "out" and Skyrim never drew. Reader: the item watch keeps EquipWeapon (weapon_now) for the pose stream; with the
  Biggoron the check uses its own grip, shield_grip_R_biggoron_live.json, learned at its first attack (not while the RT
  item is the Hammer). A native equip now answers 3; the plugin then turns its Biggoron look (LSword overlays) off, as
  OoT plays the sword's own moves (g_ootRealBiggoron).
- Young Link's tools: no more fake spins (16:20 log), but the grip check's "sword out" still flipped on with the slingshot
  in the hand it watches - the plugin drew his sword and put the slingshot away. Now the plugin clears kSwordOut as it
  reads the guest state while a child tool is busy (stick / slingshot out, boomerang aimed / flying / just caught, a bomb
  in hand, or within 1 s), and a real OoT sword swing puts the slingshot / stick away (PutChildToolsAway).
- Item get: the remake's Evt_Get keeps the hands at the waist (FK: child hands 0.44-0.6 m, head 0.9 m); the real one is
  the cutscene pair Demo_Get_Child / _Loop (hands to ~1.0 m and held) and Demo_Get_Adult / _Loop (Player_Adult_Demo_
  Animation, extracted). Baked (Child_Demo_Get_Child*, Demo_Get_Adult*; .bin 67 clips, checked 0 bytes over) and played:
  the raise (2 s), then the loop.
- The plugin's clip loader refused files over 64 clips (mantle_core.inl): raised to 256 - the 67-clip file would have
  been refused whole.
- Deployed (Skyrim closed): DLL 02fbe5e1d6b6, .bin; backups *.before-round18. Reader restarted (tab c21). Not tested.

## 2026-11-29 ~16:35 - OoT Link's swings break pots, barrels and other destructibles; full containers drop their own
- User: "can you make it so object like the barrel can be destroyed with destructible skyrim, stuff like barrels and
  pots should be able to be destroyed also apply our custom loot tables to them if they dont have anything inside them
  to drop already".
- Why nothing broke: OoTSwordHit hits actors only (the engine melee hit, actor to actor); no Skyrim weapon swing touches
  a barrel any more, so Destructible Skyrim never got a hit. Its ESP: Barrel01 CONTs (BarrelFood01, BarrelEmpty01...),
  ruins urns, RuinsPot ACTI/MSTT, chairs/tables (ACTI/FURN), firewood, FarmhouseAnimDoor01 - all DEST health 100 (1 for
  some MSTT), one stage; DSObjectMaxHealth=1 so in DS itself any hit breaks them. Its container script spills the
  contents (DSDropItems=1) in OnDestructionStageChanged.
- SkyrimSE.exe 1.7: Papyrus ObjectReference.DamageObject's native (string ref 0xa4b2a5, fn 0xa45250) queues a task when
  off the main thread (0x6e49e0 = thread check); its run (0xa42590) calls vtable 0x42 (TESObjectREFR::DamageObject) with
  (damage, true).
- New src/smash.inl (ootsmash): on OoT's hitbox (with ootgrass::OnHitbox: sword and tool swings), refs in the blade's
  reach whose base has DEST data (not actors, never doors) get DamageObject(health + 1, true) - one hit,
  as in OoT. Owned (ExtraOwnership, not the player's) -> DS's own crime: StealAlarm of a GemGarnet (0x63B45) from the
  owner when ObjectDamageWarnGuards is 1. Log "smash: OoT <kind> breaks <ref> (<type> <base>, <model>, <dist>)".
- oot_drops.inl: the destruction sink counts a container's inventory at the event (before DS's script empties it);
  contents > 0 -> "its own N item(s) drop, no OoT roll", else the table as before.
- INI [Drops]: Smash=1 (repo and deployed). User then: "i dont want the ability to break doors to be included" -
  SmashDoors removed, doors always skipped. Deployed DLL 9cecee54 (.before-nodoors). Not tested in game.
- Tilt (user: "epona uses her own animations but they seem off like they shes tilted to the side"). Offline FK of the
  baked clips: symmetric and upright (Skl_Root never rolls; the Curve twins only turn head/neck ~0.3 m sideways);
  tracks are all true Euler (W = 1); NIF node rotations are stored as the DAE's (same convention the plugin writes);
  a render skinned through the NIF's own skin data at Move_Gear_2 f10 (work/epona_trot_front.png / _side.png) is
  upright. Cause: ootmap::WrapAngle returns 0..2 pi, so epona_horse.inl's turn rate read any slight left turn or
  heading jitter as ~+6 rad/s (clamped): her lean sat on the right-turn twin (neck and head bent to one side), and
  standing jitter could start the spot turn. Fixed with a signed delta (as rider_pose.inl does) and a 0.08 rad/s lean
  dead zone. The bug was in the first version too.
- Cloth joint names are matched without case (Skyrim's string pool returned "Head" in another casing, so the walk
  missed it and the fallback added it a second time).
- Epona's Song (user: "epona's song made her drop from the sky and die ... make her spawn behind link slightly out of
  camera view, then the song will attract her to link"): the old placement put her at Link's z + 20 at 350 units, in
  the air wherever the ground there was lower, and essential was only set on a later frame. Now FindCallSpot tries
  EponaCallDistance (1100) / 0.75 / 0.5 behind the camera (from Link back past it; Link's back in first person),
  0 / +-20 / +-40 deg, keeps the first with ground (GroundBelow from Link z + 320 down 700) within 250 of Link's height
  and a clear ray to him at +100; she is placed on it, essential at once, and Approach() runs her to Link each frame
  (accel 700, up to 520 u/s, easing to a stop 280 away; ground found under every step, a step over 60 or no ground
  ends it; 12 s cap), turning toward him; Appear + neigh on arrival. Already within 1.3 x the distance with a clear
  run: she runs from where she is. No spot at all: MoveTo beside him. Logs "comes running from N behind Link",
  "reached Link (...)" / "run to Link ended (...)".
- Deployed: DLL 5DD81971E571CA5331FE1E4F7CA7DCA9 (work/crash_builds/5dd81971e571), EponaCallDistance=1100 in both INIs.
  Not tested in game.

## 2026-11-29 - Navi ported from how the remake draws her
- User (night, outdoors, the bright build): "again navi is too bright, the way she gives off light and her model itself
  should also be much closer to how it is in oot, feel free to completely port her over". No screenshots of the remake
  (the passthrough runs it at a low resolution).
- Recon (work/navi_fx/NOTES.md): MatDump of Npc_Navi.bfres (body = emissive "curve fuzz", emission 1.5, rim power 4,
  noise 0.7; fur shell = same with alpha; wings translucent, emission from _Emc at 0.8); Effect/Dm_Npc_Navi (+ Npc_Fairy)
  read through new tools/byml5.py (BYML v5; payload is a Vfx3 BFFH binary): emitter set Npc_Navi_Wait_01 = PointLight
  (LightRenderer) + Glow_Outside + Glow_Inside on octagon planes with Noise_Gaussian_00_Fi, Noise_Cloud_02_Fi,
  Gradation_Ramp_Color_00/01_Fc, Flare_Ghost_Noise_00_Fc. Readable in the binary: her light colour (0.75, 0.95, 1.0) and a
  5-key brightness curve (1, 0.803 @29, 1 @51, 0.899 @75, 1 @100 frames). Radius / intensity are hashed fields: not read.
- tools/export_navi_nif.py: white-hot core, haze and star glint gone. Navi_GlowIn (0.10 m, falloff x Noise_Gaussian) and
  Navi_GlowOut (0.28 m, x Noise_Cloud, faint pastel shimmer from Ramp_01 around the edge, soft effect) on nodes
  NaviGlowIn / NaviGlowOut under NaviHalo; body emissive in her colour x0.9; fur shell x1.2, fur noise 0.3-1.0, falloff
  from cos 0.6 (0.1) to the rim (1.0); wings now a glow shader (glow map = _Emc, x0.8, albedo diffuse, alpha x0.7).
  The remake textures are made from romfs on first run (fx_textures(): zs dictionary + bntxdump.ps1 -> work/navi_fx/png).
- Plugin: glow nodes spun against each other (0.9 / -0.4 rad/s) so the noise churns; flicker = the remake's curve at 60 fps
  (light x curve, glows x 0.6 of it, halo size x 0.3 of it); body 15% white, wings white (their own colours), inner glow
  35% white. Defaults NaviColorIdle 0.75 0.95 1.0, NaviLightRadius 220, NaviLightStrength 1.0, NaviGlow 1.0,
  NaviIndoorGlow 0.6, NaviIndoorLight 0.6, NaviIndoorRadius 0.75, NaviIndoorSize 0.85.
- Deployed (Skyrim closed): DLL md5 0676ac926108 (.before-naviport; DLL+PDB in work/crash_builds/0676ac926108), navi.nif (.before-naviport),
  textures (old core/aura/flare/glow DDS removed; wings_d .before-naviport), INI values in the deployed INI. Not tested.

## 2026-11-29 ~16:55 - Biggoron sheathe sounds; a renderer crash after a grass harvest
- User: "when swinging a 2h sword, for some reason on the skyrim sides its playing sounds as if i were holstering the
  2h sword"; "when swapping back to a 1h and swinging it around for a bit the game just crashed".
- Sounds: 16:38:46-16:39:00 the reader's "sword out" flickered between the Biggoron swings (both hands move on the
  hilt, so its learned grip matches only now and then): Skyrim sheathed and redrew the greatsword again and again.
  Reader: the Biggoron grip matches looser (in < 12, out > 25 deg) and stays "out" for 3 s after any attack
  (pose.last_attack from the attack watch). Reader restarted (tab c22).
- Crash 16:40:06.312 (access violation reading -1 at SkyrimSE+0x1567D11), 8 ms after "grass: spin attack cut 1 plant(s)
  (1 harvested) -> Red Mountain Flower x1": in the batch renderer (ids 107762 <- 107644 BSBatchRenderer <- ... <- 106437
  Renderer <- main loop), none of ours on the stack. Suspect grass_cut.inl's clippings made from landscape TESGrass
  models (GroundGrassModels -> LoadSkyrimModelCopy) drawn as plain objects; not proven (a slash harvest of the same
  plant worked at 16:22). Sent to the "Skyrim grass cutting system" session (its file). Not the sword swap.

## 2026-11-29 ~16:55 - Grass clippings: no landscape-grass models (renderer crash)
- Reported by the passthrough session: Skyrim crashed 16:40:06.312, access violation in BSBatchRenderer (ids 107762 <-
  107644 <- ... Renderer.cpp, no bridge code on the stack) 2 ms after "grass: spin attack cut 1 plant(s) ... -> Red
  Mountain Flower x1" on grassy ground. New in that frame: the crop pickup and a clippings burst built from the land
  texture's TESGrass models (made for Skyrim's grass system, drawn as loose objects).
- grass_cut.inl: clippings never use TESGrass models (GroundGrassModels removed). Plants: the plant's own model. Land
  patches: Plants\FloraSpikyGrass01.nif (Skyrim.esm flora 000BE3E0, seen in the user's log). Every clipping and every
  crop pickup copy is checked by ootdrops::DrawSafe before it is attached: refused if any geometry's RTTI has
  "Instance" (BSInstanceTriShape), is skinned, or its shader property's RTTI has "Grass"; refused ones are logged
  ("not drawn (...)") and freed; a refused crop is given straight to the inventory.
- Deployed: DLL 16B7A33033C3AB639FCE51A9A1229E93 (DLL+PDB in work/crash_builds). Not tested in game; one crash, cause not proven - if it happens
  again with this build, the clippings' source is ruled out.

## 2026-11-29 - Adult tunic: horizontal bands were the stock garment normal on the Simple Tunic's UVs
- User (two screenshots after the mip fix): "tunic textures are still messed up" - soft horizontal quilted bands on
  the adult torso and skirt.
- The Simple Tunic ships Mt_Angin_Player_Adult_Nrm byte-identical to stock, but its UV1 torso/skirt pieces land on the
  stock map's fold ridges (the area under the vest in stock); its AO was remade for UV1, the normal wasn't.
  tools/render_link_preview.py got RENDER_NORMALS=1 (tangent-space normal maps, per-triangle T/B from the UVs) and
  RENDER_LIGHT="x,y,z": the deployed build shows the same bands; child has none.
- bake_cloth_tile --ao-fill now also flattens the garment normal inside the box (same soft weight); the weave normal
  stays, sleeves/cap keep their folds. Lit render: bands gone.
- Deployed (Skyrim closed): adult Mt_Angin_n 2nd fix + Mt_Angin_d (unchanged) into mod/ and OoT Bridge (test).
  Not seen in game.

## 2026-11-29 - Navi: more light at her core, fairy dust trail
- User test of the port (night, outdoors): "she needs some more light at her core now she looks flat, also give her the
  fairy dust trail" (she read as a ring: bright fur rim round a dimmer middle).
- navi.nif: Navi_GlowIn 0.09 m now 0.05 m in front of her body, x1.7 (was 1.0); body emissive 1.3 (was 0.9); fur
  falloff face-on opacity 0.35 (was 0.1), so the rim is less of a ring. Plugin: inner glow 55% white (was 35%).
- Fairy dust (the remake's FairyDust_Follow_00 / _NotFollow_00): 32 sparkle quads Navi_Dust00-31 on nodes NaviDust00-31
  under NaviDust (texture navi_dust_d.dds: soft dot + faint glint, 0.03 m). Plugin NaviDustFrame places each in world
  space under NaviDust: one every 5 x NaviScale units she flies (max 4 a frame) plus one every 0.2 s while she hovers,
  random offset/drift, sinking (10 u/s^2, drag), 0.7-1.3 s life, pops in, twinkles, shrinks out, hidden when dead;
  her colour 50% white. INI [LockOn] NaviDust=1. NaviFaceCamera() shared billboard helper.
- tools/nif_blocks.py: tolerates a block it can't read (an effect shader before its fix) instead of failing.
- Deployed (Skyrim closed): DLL md5 4534bb55bf66 (.before-navidust; DLL+PDB in work/crash_builds/4534bb55bf66), navi.nif (.before-navidust)
  + textures, NaviDust in the deployed INI. Not tested in game.

## 2026-11-29 - Navi like the remake's fairies (from the user's remake screenshots)
- User sent two screenshots of fairies in the remake (Kokiri Forest: Navi beside Link, Saria's fairy): soft white
  glowing wings (white on every fairy, whatever its colour), a small orb white-hot in the middle with the fairy's colour
  round its edge, a tight bloom, no fuzzy ring, little light on the surroundings.
- navi.nif: wings white (diffuse white, alpha = albedo alpha x0.9; glow map 85% white + 15% of the _Emc pearl tint,
  emissive x1.1, was 0.8 with the full iridescent colours and alpha x0.7); Navi_GlowOut 0.28 -> 0.18 m, x0.4, soft 10;
  Navi_GlowIn x2.0 (was 1.7); fur x0.5, face-on opacity 0.5 (no visible rim ring).
- Plugin: inner glow 75% white (was 55%), body 40% white (was 15%).
- Deployed (Skyrim closed): DLL md5 07a976a2ee4a (.before-naviwhite; DLL+PDB in work/crash_builds/07a976a2ee4a), navi.nif + wing textures
  (.before-naviwhite) + textures. Not tested in game.

## 2026-11-29 ~16:55 - Lens of Truth overlay; boots only from the menu (Equipment tab); the HUD's d-pad as a d-pad
- Lens (asked by the "Lens of Truth mechanics" session: "exactly how it is in oot"): the remake's Lens is a 3D effect
  (Effect/Ref_Player_GlassOfTruth: ink ripple out of Link, screen aura), so oot_hud.inl draws it in 2D from the
  remake's UI art, in a new hearts_hud.inl pass under the hearts/compass (g_drawUnder): Vignetting_00 made whole
  (violet), a faint tint, MessageWindowRimTruth bursting out of Link as it comes on and turning slowly while on, the
  Sheikah eye (MessageWindowTruthMark) over lenstruth::Marks() (red vampire, amber werewolf); magic bar glows violet
  and d-pad up lights while lenstruth::Active(). Stubs under `#if !__has_include("lens_truth.inl")` until that lands.
- Boots (user: "they should only be equipabble from the back menu and whatever boots you swapped to should show up on
  the dpad section"): a new Equipment tab first (Equipment | Items | Shouts | Powers, opens on Items): Iron / Hover
  Boots in the remake's equipment shield cell (shape 16), gold = the pair d-pad down puts on, "Worn" under the pair
  on. Choosing sends the reader "boot <HeavyBoot|HoverBoot>" (new in ootbridge_reader.py: queues EquipBoot via the
  existing boot_pending write once the special boots are off; never RT). itemmenu::DpadBoot shows the chosen pair at
  once (g_bootWanted) until the reader's equipBoot agrees. Boots stay out of the grid and the RB quick select.
- D-pad (user: "make the dpad section look more like a dpad"): a drawn d-pad cross ("dpad cross", rounded arms, rim,
  bevel, centre dimple) with the Lens up, ocarina left, Navi right, boots down on its arms; a soft warm glow ("dpad
  glow") behind a lit arm. make_oot_menu.py: atlas height no longer rounded to a power of two (it hit 8192).
- Built clean; deployed with Skyrim closed: DLL, menu.dds, menu_icons.dds, OoTBridgeMenuUI.txt (backups
  *.before-lensui, *.before-bootsdpad). The reader must be restarted for "boot". NOT tested in game.

## 2026-11-29 - Lens of Truth: invisibility seen through, secret vampires / werewolves, the goggles on Link
- User: "getting the lens of truth working in game ... reveal enemies that are using an invisibilty potion or spell (not
  some type of aura around them just remove the invisibility effect while in the lens overlay like how it works in oot)
  and also let you know what characters are secretly vampires or werewolves", then "when hitting up on the dpad to
  activate the lens the model should appear on link on the skyrim side". The overlay went to the UI session at the
  user's request ("exactly how it is in oot"); its entry is above.
- OoT side: GameData Bool PlayerStatus.IsActiveGlassTruth (Bool #10764, next to IsActiveBoot). Probed live through the
  control pipe: press Up -> true, Up again -> false. Reader: ItemWatch.lens_on -> ST_LENS_ACTIVE (4096) =
  guest_status::kLensActive (1 << 12, protocol.h), held to the item watch's heartbeat like kOcarinaOut.
- The remake's drain, measured live (PlayerStatus.MP in remake units x10, every 0.25 s): 0.2 units at once, then 0.2
  units every ~1.0 s (474 -> 456 in 9.2 s). Not the N64's one unit per 80 frames. The probe used ~2.6 units of OoT's magic.
- src/lens_truth.inl (after oot_magic.inl): on while following + loaded + magicka left; the same drain from the one
  meter (ootmagic units, g_lastMagicka kept for the no-regen block); empty meter -> "Not enough magic", Lens shows
  nothing. Every 0.2 s, high actors within 4000 u: Invisibility-archetype effects suspended as the engine suspends a
  conditional effect (Finish() + kInactive), restarted (kInactive cleared + Start()) when the Lens goes off and on
  kSaveGame / kPreLoadGame; an effect is only touched again if it is still in the actor's list with the same
  usUniqueID and still inactive. Secrets (forms read from the esms with a scratch parser): keyword Vampire 0xA82BB on
  the NPC or race (Alva: NordRace + the keyword; Hern, Hert, Sybille, Harkon, Valerica, Vingalmo), VampireFaction
  0x27242, DA03VampireFaction 0x46281, Dawnguard DLC1VampireFaction 0x3376 and DLC1SeranaFaction 0x183A5 (Serana has
  no keyword); werewolves CompanionsCircle 0xFF234, CompanionsCirclePlusKodlak 0x109C71, WerewolfFaction 0x43594,
  dunBloatedMan_SindingFaction 0x955E5; beast forms (WerewolfBeastRace 0xCDD84, DLC1VampireBeastRace 0x283A) skipped.
  One HUD line per secret per session; lenstruth::Marks() (head point, kind) for the overlay.
- Goggles: the remake's Lens is armor (Armor_Adult/Child_GlassTruth: a band on Head_2, lenses on its own Glass_L/R
  bones). tools/export_item_nifs.py HEAD_ITEMS -> glasstruth_adult.nif / glasstruth_child.nif, one rigid piece in
  Head_2's bind frame (Mt_Lenses blend, Mt_LensesSpecular glow); preview work/items/models/on_link_lens.png sits over
  the eyes. item_models.inl shows the one for Link's age while lenstruth::Active(). Every other item NIF / DDS came out
  byte-identical; only the two Lens entries were merged into OoTBridgeItemModels.json (the exporter rewrites the file
  and drops hook_parts / drops / nocked_arrow, so it was merged by hand).
- Built clean; deployed with Skyrim closed: DLL md5 867b9036b1e9 (.before-lens; DLL+PDB in work/crash_builds/867b9036b1e9),
  OoTBridgeItemModels.json (.before-lens), glasstruth NIFs + 12 DDS. The reader must be restarted for kLensActive.
  NOT tested in game.

- 17:00 D-pad "why not just copy the one from oot like you did for the menus?" (+ the user's in-game screenshot of the
  remake's d-pad): back to the remake's PaGuideCross layout (shield slots up/down, ocarina left, Navi right) with the
  remake's own d-pad mark, U+E049 of its External button font (make_oot_menu.py renders it, white + soft shadow, as
  "dpad"); the drawn cross is unused. Up/down still glow while the Lens / boots are on.
- 17:00 Talk window "exactly like" the remake (user's screenshot of Fado's line): make_dialogue_ui.py tints - window a
  see-through neutral black (0.64), the scrollwork a dim grey, the name tag soft tan without the white rim, the next
  arrow white. Fonts: the remake's English text is Cetra Display Pro (romfs Font2 Font.bfarc: "Normal" = Cetra
  Regular, "NormalBgWhite" = Cetra Medium; Clarimo is only the Japanese fallback): dialogue_text.spritefont is now
  Cetra Medium (all bridge UI text), new dialogue_body.spritefont = Cetra Regular (talk window lines + name tag, menu
  captions via menuui::Text body). dialogue_ui.inl: lines 0.037H, 1.42 spacing, left aligned at 0.105 of the window;
  name tag on the top edge at 0.1, near-white name; arrow 0.055H on the bottom edge. Built clean, deployed (DLL,
  menu.dds, OoTBridgeMenuUI.txt, dialogue.dds, 3 spritefonts; backups *.before-dialogue4); not seen in game yet.

## 2026-11-29 - Lens of Truth: never switched from inside a menu or window
- User: "make sure the lens of truth wont activate in the middle of something like the menus or a dialogue window so i
  dont accidentally trigger it". OoT's input is already held while Skyrim's menus (SkyrimMenuWantsPad) and our windows
  (item menu, shop, item get, ocarina, Farore's menu) have the pad, but the hold lags them by a few frames each way,
  and Navi's hint window doesn't hold it.
- lens_truth.inl Guard(): a Lens flag change that arrives while one of those is up (or the game is paused), or within
  0.6 s of one closing, is not taken. The Lens stays as it was on the Skyrim side and itemmenu::RequestLens sends
  "lens on|off". After two tries with no luck, once nothing is up, the Skyrim side follows OoT.
- Reader: "lens <on|off>" -> ItemWatch._set_lens presses Up through the pipe (up to 3 times, 0.35 s apart) until
  IsActiveGlassTruth reads it. Tested live: on -> 1, on again -> 1 (no press), off -> 1. CheckAck logs lens refusals
  instead of the "OoT refused that item" notice.
- A deliberate Lens press within 0.6 s of closing a menu is undone too (the trade-off).
- Built clean; deployed with Skyrim closed: DLL md5 604ee905d21e (.before-lensguard; DLL+PDB in work/crash_builds).
  The reader must be restarted. NOT tested in game.


## 2026-11-29 - Z-target arrows and Navi's lock-on glow matched to a remake screenshot
User: "can you make my ztargetting arrows and navi glow color when locked on look closer to this, this is a screenshot
from oot" (then, on the first preview: "looks like you have too much white in you version").
- Measured from the screenshot: arrow fill 222,167,154 (flat pale salmon, no bevel), a white trim, a dim red-orange
  bloom round each arrow; the triangle about 1/3 of the ring's radius. They point inward as before (an equilateral
  triangle aimed at the centre reads as a pinwheel - checked by vertex angles, all four at a+180 deg). Navi: halo
  170,84,50 round a warm near-white core.
- tools/make_lockon_arrow.py: equilateral, slightly rounded corners, flat fill; trim 0.06 of the sprite (0.085 was
  too much white); new lockon_arrow_glow.dds (128 px, blurred silhouette, alpha 0 = additive). Whitelisted with the trim.
- hearts_hud.inl: the halo drawn under each arrow (tint LockArrowGlow, alpha 0); size r x 0.38 (was 0.5).
- INI / defaults: LockArrowColor 0.88 0.66 0.61 (was 1.0 0.15 0.1), new LockArrowGlow 0.62 0.24 0.13 (0 0 0 = off),
  NaviColorEnemy and NaviColorOther 1.0 0.5 0.25 (were 1.0 0.12 0.08, the two kept equal as the user had them).
- Built; deployed to "OoT Bridge (test)" (DLL, three DDS, INI keys; old copies in the session scratchpad). Previewed
  offline against the screenshot (same layering as the plugin); not seen in game.
- 17:15 Rupees "should not always be on the screen ... only appear when collecting a rupee than it should fade away":
  oot_hud.inl shows the HUD counter only when the gold goes up (not on spending), held L hud.rupee[4] = 2 s, then a
  0.6 s fade (Snapshot.rupee is now an opacity; menuui::Digits takes an alpha so the outlined digits fade too); log
  "hud: rupees +N (total), counter shown" on each pickup. The item menu header keeps its rupees (as the remake's menu).
- 17:15 plugin.cpp LoadSettings: the INI else-if chain hit C1061 again (another session's new keys); split in two at
  "OoTSongBanner" (keys unique, no final else: same behaviour). Built clean, deployed (DLL, OoTBridgeMenuUI.txt;
  backups *.before-rupeefade); not seen in game yet.

## 2026-11-29 - The Business Scrub: the remake's size, his own clips (no more T-pose)
- User: "about the business scrub, he is far too small and he does a Tpose when spawned in and stays in that pose".
  He was a rigid bind-pose NIF (arms turned 52 deg down by script; still read as a T-pose) drawn ScrubHeight 1 m tall.
- Size: the remake draws him unscaled (ModelInfo DebugModelScale 1; no Scale on any Banc placement of
  Enemy_Scrub_Business): feet 0, body top 1.86 m, leaf tips 2.68 m in bind; Talk_Wait keeps his body ~0.1 m lower
  (leaves ~2.5 m). Adult Link's head joint is at 1.42 m. New INI ScrubScale (x his real size, default 1); ScrubHeight
  ignored with a log line. Deployed INI: ScrubHeight=1.0 -> ScrubScale=1.0 (.before-scrubanim).
- tools/export_scrub_nif.py: skinned on his own 118-joint skeleton (Epona's route; textures and shader modes from the
  item route, the scrub_*.dds files came out byte-identical); mouth-hole meshes still left out.
- tools/bake_scrub_anims.py -> SKSE/Plugins/OoTBridgeScrub.bin ("SCRB" v1, Epona's layout without speed/turn/marks):
  Appear, Talk_Wait, Talk, Talk_Happy, Talk_Sad, Disappear (63 bones, 2.4 MB). Offline check (skinned point render
  in the scratchpad): bind = T-pose 2.68 m; Talk_Wait arms down, feet on the ground, top 2.54 m; Appear holds him under
  the ground (body -1.07 m) for 1 s, leaps (peak at frame 42), then settles him back into his flower (-0.05 m).
- scrub_shop.inl: Appear with his leaves rising out of the ground over its first 1 s (model 1 m down -> 0), handed to
  Talk_Wait at frame 44 (0.3 s crossfade); Talk on a new line (only from Talk_Wait), Talk_Happy on a sale, Talk_Sad when
  short of gold / bag full; closing plays Disappear from frame 9 (its leap), then 0.4 s down 1 m and gone. No more bob.
  Without the .bin he stands in his bind pose (logged).
- build_assets.py: SCRUB_ANIMS extracted and sampled in the anims step; bake_scrub_anims.py after export_scrub_nif.py.
- Built clean; deployed with Skyrim closed: DLL md5 969d6e20f898 (.before-scrubanim; DLL+PDB in work/crash_builds),
  scrub_business.nif (.before-scrubanim), OoTBridgeScrub.bin. NOT tested in game.


## 2026-11-29 ~17:15 - OoT's shield deflect: a timed block staggers the attacker, arrows go back
- User: "can you get oots deflect mechanics working properly in skyrim, when i time a block right the target should
  stagger itself". Before: OoT's R only raised Skyrim's own block (GuardTick); docs/WEAPONS.md's "full deflect" was
  never built and nothing reacted to when the shield went up.
- New src/shield_deflect.inl (namespace deflect). Hook: the ProcessHit call (ID 38586) at +0x4A8 inside Skyrim's melee
  hit (ID 38627) is wrapped through the SKSE trampoline (SKSE::Init now asks for 64 bytes), installed at plugin load
  only when EngineMeleeHit's byte check passes (run first, so it still sees the plain call).
- Timing: GuardTick feeds deflect::NoteGuard(R up + Skyrim shield + no tool) every tick, undebounced. A hit on the
  player within DeflectWindow (0.30 s) of the raise, attacker within DeflectAngle (75 deg) of Link's front, shield
  equipped = timed: the HitData goes on as fully blocked with no damage / stagger / crit / sneak / limb flags (Skyrim's
  block spark and sound stay), the attacker gets staggerStart thrown away from Link (DeflectStagger 1.0; bosses and
  actors > 250 u x0.35) on the task queue, and the remake's clang plays (SE_ReactionHit_Guard_Shield{Hylian|Deku}_
  EnemySword00/01, BodySoft00 for fists / claws). A raise counts only after DeflectRearm (0.35 s) down: no R spam.
- Arrows / thrown missiles met by ShieldStopProjectiles inside the window: velocity turned at the shooter's chest
  (speed kept), shooter / actor cause = the player, no stamina; BulletWood00 clang (DeflectReflect=1).
- make_drop_sounds.py: the 8 clangs from Player.bars (Stream bwavs). INI [Shield]: Deflect, DeflectWindow,
  DeflectRearm, DeflectAngle, DeflectStagger, DeflectReflect.
- Built clean; deployed with Skyrim closed: DLL md5 f3d6870adbdc (.before-deflect; DLL+PDB in work/crash_builds),
  INI [Shield] appended (.before-deflect), 8 wavs to Sound\oot\items. NOT tested in game; the arrow reflect is the
  least certain part (Skyrim may not re-aim a live arrow from its velocity alone).

## 2026-11-29 - Navi's glow hugs her body; sharper glow textures
- User: "the ball of light around navi makes her look way bigger than she does, and its a little low res so it can look
  pixelated up close" (the white orb was nearly as big as her wings).
- navi.nif: Navi_GlowIn 0.09 -> 0.06 m (0.045 m toward the camera), Navi_GlowOut 0.18 -> 0.11 m, fur shell x1.2 -> x1.08.
- Glow / dust textures 128 px DXT5 -> 256 px uncompressed A8R8G8B8 (LX_save_dds alpha="raw"), no block artefacts.
- Deployed (Skyrim closed): navi.nif + glowin/glowout/dust DDS (.before-navismall). DLL unchanged (no plugin change).
  Not tested in game.

## 2026-11-29 ~17:35 - Grass-cut renderer crash: leaf-animated plant copies
- User: "attempting to cut grass crashed the game". Log 17:20:39: "grass: slash cut 1 plant(s)" (FallForestShrub01, a
  static: no crop, no land patch), 2 ms later the same crash as 16:40 (access violation reading -1 at
  SkyrimSE.exe+0x1567D11, BSBatchRenderer, no bridge code on the stack). So not the TESGrass models nor the crop: the
  plant-model clippings themselves. (The first build's OoT clippings cut shrubs many times without a crash.)
- Checked in Skyrim - Meshes0/1.bsa (tools/bsa_extract.py, nif_blocks.py, PyNifly): FallForestShrub01, DeadShrub01,
  FloraSpikyGrass01 and FloraMountainFlower02Red all have a BSLeafAnimNode root and shapes with SLSF2 Tree_Anim
  (SF2 22008031) - wind read from that node. LoadSkyrimModelCopy swapped the (fade) root for a plain NiNode, leaving
  Tree_Anim shapes with no leaf-anim parent.
- item_models.inl LoadSkyrimModelCopy: a copy with any Tree_Anim shape is deep-copied (NiObject::CreateDeepCopy - its
  own shader properties, not the world's) and Tree_Anim is cleared on it (SetFlags kTreeAnim false) before the root
  swap; logged "models: ... leaf-animated: deep copy, Tree_Anim cleared on N shape(s)"; a failed deep copy is refused
  (nullptr). Covers the clippings, crop pickups and the item get's held item (all through this loader).
- grass_cut.inl: INI GrassClippings (default 1; 0 = no flying pieces) as a way out if this isn't all of it.
- Deployed (Skyrim closed): DLL E7C77F800FE0DB4E38437557261DEC22 (DLL+PDB in work/crash_builds), GrassClippings added to repo + deployed INI.
  Not tested in game; the Tree_Anim cause is inferred (all four models carry it, crash right after drawing them).

## 2026-11-29 - Adult cap: the removed embroidery's ghost in the AO / normal
- User (screenshots, top-down and from behind): "the tunic is fixed but links hat is still messed up" - odd raised
  curls and dark marks on the back of the cap.
- The Simple Tunic drops the cap's raised gold embroidery (Mt_Angin_Acs geometry: only the seam stitching is left,
  189 of stock's 279 rope verts above y 1.5 m) but keeps its imprint in the stock Mt_Angin normal and AO.
- bake_cloth_tile: --smooth-above Y SIGMA low-passes the garment AO / normal above bind height Y (blur weighted by
  coverage so the gutter doesn't bleed in; 5 cm ramp), --cap-ao-floor lifts the AO there. Used: 1.45 m, sigma 8 px at
  512, AO floor 0.8. Lit render (RENDER_NORMALS): emblem relief and dark marks gone, broad folds and weave kept.
    ... --ao-fill -0.21 0.21 0.55 1.48 0.85 --smooth-above 1.45 8 --cap-ao-floor 0.8
- Deployed (Skyrim closed): adult Mt_Angin_d/_n into mod/ and OoT Bridge (test). Not seen in game.
- Correction: the first cap build only reached the normal map (the smoothing ran after the diffuse was written; diffuse
  md5 unchanged). Moved before the diffuse; re-baked and redeployed: Mt_Angin_d 4c1be5bc, Mt_Angin_n 269f08a6. Lit
  render: plain cap, no dark marks.

## 2026-11-29 - Navi hovers over the NPC Link talks to
- User: "make navi's behavior a bit closer to oot, for starters when im talking to an npc, navi should hover above that npc
  and return to link once the dialogue is done".
- NaviFrame: while Skyrim's DialogueMenu is open (and no Z-target), the speaker (MenuTopicManager speaker, else
  lastSpeaker; an actor with 3D, not the player) is where she goes: Dash_To_Attention_NPC then Wait, over its head and a
  little toward Link like the lock-on spot, eased 0.18 s, facing Link, glowing NaviColorTalk (green, as OoT colours her
  over a friendly NPC). Dialogue beats her hint; the lock-on beats both. When the menu closes she eases back (0.35 s).
  Log "navi: hovers over <name> (dialogue)" / "navi: back to Link (dialogue over)".
- Deployed (Skyrim closed): DLL md5 dda262e94d5c (.before-navichat; DLL+PDB in work/crash_builds/dda262e94d5c). Not tested in game.

## 2026-11-29 - Navi bobs in place when Link stands still; hovers over NPCs in talk range
- User: "add bobbing in place when you stand still, also make her hover over an npc that gets within range to bring up the
  talk dialogue prompt".
- Bobbing: after ~0.6 s under 0.3 m/s (g_linkSpeed) a still factor eases in (0.6 s; out in 0.15 s): her Fly_Adult_L
  drifting path shrinks to 15%, she plays Wait (hover) and bobs (3.2 sin 3.3t + 0.8 sin 7.1t units, x NaviScale) with a
  slight sideways sway (1.2 sin 1.6t), position eased 0.15 s.
- Talk range: when the bridge's action prompt target (g_promptRef, FindInFront) is a live actor with 3D that is not hostile
  and CanTalkToPlayer(), she does Dash_To_Attention_NPC then Wait over its head (the lock-on spot), eased 0.25 s, green
  (NaviColorTalk) as OoT colours her over a friendly NPC; back to Link when the prompt moves off. Priority: lock-on >
  dialogue > her hint > talk range > idle. Log "navi: hovers over <name> (in talk range)".
- (Build note: a variable named near broke the build - a Windows macro; it is nearby.)
- Deployed (Skyrim closed): DLL md5 87e32df94a01 (.before-navibob; DLL+PDB in work/crash_builds/87e32df94a01). Not tested in game.
- 2026-11-29 17:33 in game (user: "it did not crash this time"): log shows the fix path - Thicket01 and
  FloraSpikyGrass01 clippings deep-copied with Tree_Anim cleared, cuts with drops (arrows picked up), no crash.

## 2026-11-29 17:39 - Longshot crash: GPU driver reset (TDR), not bridge code
- User: "longshot crashed for some reason". Longshot crash record crash-20261129T223942Z: reason "device lost"
  (vk submit failed -4, VK_ERROR_DEVICE_LOST during a game draw, program b0b3b40244c71ec7, frame 304850); the
  ReShade64.dll access violation after it is fallout from the lost device, not the cause.
- Windows System log 17:39:42: nvlddmkm 153 (driver timed out and reset) plus a burst of nvlddmkm 13 "Graphics
  Exception on GPC 4/5: 3D HEIGHT CT Violation" (a draw into a colour target with a bad height).
- Context: Longshot minimized behind Skyrim (swapchain extent 0x0 for the last ~30k log lines, fine until then), Back
  just pressed (reader: host has the controller, song lock off, unlimited resources off = 4-byte GameData writes),
  an armory-drawer list build (seen ~50 times this session without trouble). ReShade (Vulkan layer, Adjust Depth
  add-on) logged "depth-stencil resource destroyed while still in use" at 17:39:26 and 17:39:29. Nothing graphical
  comes from the bridge. Earlier nvlddmkm 153 resets on Nov 7-13 too.
- Skyrim went down 22 s later with the known SkyrimSE+0x199FC3 crash: user confirmed they closed it ("Yes, I closed
  it"), so it is the quit-time crash again (see 02:14 entry), not a second fault.
- Not changed: Longshot/ReShade settings are the user's. Option to offer: ReShade off for longshot.exe while bridging.

## 2026-11-29 ~17:50 - Magic arrows ride their arrow; the found item over Link's head (diagnostics)
- User: "link does do the found animation now however the item doesnt float above his head and the text prompt does
  appear"; "elemental arrows arent traveling like they do in oot, they should travel just like how regular arrows
  currently are".
- Magic arrows: log 17:37 - each shot was a Steel Arrow plus the spell (Sun Fire / Ice Spike / Firebolt) launched along
  its line; Skyrim moved the spell its own way beside it. ArrowLine carries the arrow's handle; the spell's OurArrow
  entry follows it (OurArrow::follow): each frame SetPosition to the arrow and its velocity, until the arrow hits.
- Item get: the pose now raises his hands over his head; the held copy didn't show and nothing was logged. UpdateHeld
  now strips the copy's collision, un-culls it, and logs the model, its scale and, once the raise is done, where it
  is held relative to Link's head ("item get: ... in Link's hands", "item get: held at ...").
- Deployed (Skyrim closed): DLL d8d35ff5cac6 (backup .before-round19). Not tested.

## 2026-11-29 ~17:50 - Business Scrub seeds as a rare drop
- User: "are business scrub seeds in the loot table? i cant seem to find any" (they weren't: only Deku Seeds, the
  slingshot's, child Link with the slingshot) -> "Yes, add them".
- tools/export_drop_nifs.py: Item_ScrubBusinessSeed -> drop_scrub_seed.nif (0.30 x 0.36 x 0.42 m) + scrub_seed_*
  textures; model table "drops".
- oot_drops.inl: Kind kScrubSeed (stock ScrubBusinessSeed: picked up -> itemmenu::RequestAddCount +1, the same count the
  scrub shop takes one from; the reader's cap 99, no bag needed). Have.scrubSeed / scrubSeedCount from the reader's
  item block. Need: 1 while Link owns the seed item (IsGet) and has < 99, else 0 (never drops before he has it in OoT;
  logged once "no Business Scrub seeds yet"). Weights: pots 2 (~2%), barrels/crates/sacks 1, cut plants 1 (~1%),
  enemies 2/2 by age (~1% of kills); not land grass, furniture, firewood, candles.
- Deployed (Skyrim closed): DLL 272D863C2850BB02C5A450ADAEE92D85 (DLL+PDB in work/crash_builds), drop_scrub_seed.nif + textures, model table.
  Not tested in game.

## 2026-11-29 - A player guide for adding Navi hints and comments
- User: "can you include a guide for users to add their own comments and hints".
- New docs/NAVI_GUIDE.md: 12 steps for players (find the folder in MO2 / Vortex, make your own 90_*.json instead of
  editing the mod's, the JSON rules, a hint for a place / a kind of place / a quest stage, finding names and IDs with
  NaviHintDebug=2 and the SKSE log, xEdit for quest stages, conditions, comments and their events, overriding or
  disabling built-in entries by id, voices and fill-ins, reading the log's navi-hints lines, shipping a file with a
  location mod). Every JSON example in it was run through check_navi_hints --skyrim-data: 10 examples, 0 problems.
- Shipped with the mod as SKSE\Plugins\OoTBridgeNaviHints\_How to add hints and comments.txt (a copy of the guide; not
  loaded, only .json is). _Template.json.example gained a "comments" section (checked: 0 problems). Linked from
  README.md, the top of docs/NAVI.md and 00_General.json's header; README counts updated (about 270 hints, 48
  comments). Deployed to the MO2 hint folder (text files only, no DLL change).

## 2026-11-29 ~18:15 - Round 20: young Link's tool swings, magic arrows carried, river current, swim dash / dive / breath, age fade
- User: young Link "draws the sword and swings it when RT is held" (slingshot), "some type of attack animation before
  using his tools that have a hold function"; swimming still unaffected by current; swim dash on Y costing stamina; a
  dive in water like OoT; underwater should drain stamina; the age-switch black screen should start sooner and last
  longer ("dont see the skyrim model at all or link being resized"); elemental arrows still not on the arrow's path.
  (The item get now holds the item: log "held at ..., 16 above Link's head".)
- Young Link: log 17:51-17:52 - every RT press with the boomerang / slingshot read as "OoT slash" (OoT raises the same
  swing bit for his item use), and round 18's PutChildToolsAway made that "slash" put the slingshot away and draw his
  sword. Reader: as child, a slash / jump without the sword button in the last second isn't an attack. Plugin:
  OwnsSwing is true for child Link while RT is held or within 0.6 s of a press (g_lastRtPress).
- Magic arrows: no spell flies now. The arrow carries it (OurArrow::element / fxModel): the spell's projectile model
  rides on the arrow as a second flying copy, and when the arrow hits, the spell is launched from 40 units short of the
  hit along the arrow's line, so it lands on what the arrow hit.
- Current: WaterCurrentAt also takes placed river water - an activator with a water type (TESObjectACTI::waterForm,
  velocity NAM0) whose turned bounds hold Link - its velocity turned into the world; logs the first one found ("swim:
  river water ...").
- Swim: Y dashes (0.5 s at 650 u/s along his facing, 15 stamina; the stroke runs twice as fast), A dives (down to 220
  under the surface or the bed at 320 u/s, 1.8 s, then up as after the Iron Boots); with his head 70+ under the surface
  stamina drains 10/s, then health 4/s. (No swim pose under the surface yet: OoT's pose shows while under.)
- Age switch: black from the hotkey request (g_agePreBlackAt; 0.25 s fade), held through OoT's switch and the rebuild,
  0.6 s more on the new model before fading in; back after 12 s if the switch never comes.
- Deployed (Skyrim closed): DLL aaedcb2fd964 (backup .before-round20). Reader restarted (tab c23). Not tested.

## 2026-11-29 ~05:50 - Riding: no float on jumps; OoT's mounted combat (the bow)
- User: "when jumping with epona link floats above saddle"; "need to implemented a mounted combat system like the one in
  oot".
- Float: bake_epona_anims.py (the Epona-model session's) cuts her jump's own body rise (Skl_Root kept at her running
  height; the Skyrim horse does the real jump), while Link's Horse_Jump_Gear_Top kept his Root's rise. rider_pose.inl
  now caps Link's Root height in Horse_Jump* to its highest in the first 0.4 s, and Horse_Free_Fall_Ed to Horse_Wait's.
- The remake's mounted combat is the bow only (no sword clips on horseback; romfs: Horse_Bow_* / Pose_Horse_Bow* in
  Player_Adult_01/03, Horse_Damage / Horse_LockOn_Wait in 02_H). Sampled -> work/link_horse_bow_anims.json (merged into
  link_climb_anims.json); bake_link_anims.py CLIPS + Pose_Horse_Bow, _Gear_3, _Gear_Top, Horse_Bow_Attack_Charge_St,
  _Charge, _Shoot, _Load, Horse_Damage. OoTBridgeLinkAnims.bin 67 -> 75 clips (the other session's 67 kept).
- item_tools.inl: on horseback with Epona's steering (mountedBow) the tools Tick runs (before: off while seated/mounted)
  but only the bow: toolsOk false for every other RT tool, A presses dropped (A spurs). FireArrow aims along Skyrim's
  camera (cameraRoot world Y axis, ray hit like the aim view) instead of the lock-on / Link's facing. New
  MountedBowStage (0 none, 1 held, 2 drawn, 3 shot) and MountedAiming (OoT's reticle drawn by oot_hud.inl).
- rider_pose.inl overlay (all bones but Root, which keeps the gait's bob in step with Epona; 0.15 s crossfades, weight
  eased 0.1 s): held -> Pose_Horse_Bow (_Gear_3 / _Gear_Top with the gait), drawn -> Charge_St then Charge, shot -> Shoot;
  with no bow, Horse_Damage when Skyrim's health drops. Drawing / shooting turns Spine_1 about world up toward the
  camera's yaw relative to the horse (clamped +-1.4 rad, eased).
- plugin.cpp: on horseback (Epona's steering) UpdateSwingAttacks gets "no pad" so the sword button does nothing (OoT);
  INI EponaSwordOnHorse=1 lets Skyrim's mounted swings through.
- Deployed (Skyrim closed): DLL 1f5d1d547a6a (work/crash_builds), OoTBridgeLinkAnims.bin (75 clips), EponaSwordOnHorse
  in both INIs; backups *.before-mounted. Built clean; not tested. Unverified: the camera root's Y axis as the view
  direction, the Spine_1 twist's sign, the bow model showing in his hand on horseback.

## 2026-11-29 ~18:25 - Swimming under the surface
- User: "can you fix link standing when under the surface".
- swim_core.inl: the swim clips' weight also rises while Link is under the surface without the Iron Boots (diving, or
  floating up after them); diving down plays the stroke (Swim_Move). In the Iron Boots he still walks on the bottom.
- Deployed (Skyrim closed): DLL ca85eaee4e6b (backup .before-underswim). Not tested.

## 2026-11-29 ~18:22 - Camera while seated
- User: "when link does things like sit in skyrim i cant move the camera around".
- Cause: seated (chair, bed, crafting station, lean - any sit/sleep state) follow pauses, so FollowCamera stops steering
  Skyrim's camera from OoT's; meanwhile OoT has the pad and the LookHandler hook refused the right stick. Nothing moved it.
- plugin.cpp: PadLookWhileSeated() - while following and in a sit/sleep state (not mounted), the LookHandler hook lets
  gamepad look through, like g_padLookWhileRiding on horseback, so the right stick orbits Skyrim's own sitting camera.
  Read live from the sit state, so it ends when the character is up. Standing up clears lookInputVec.
- Deployed (Skyrim closed): DLL ff451ac04fa6 (backup .before-seatcam). Built clean; not tested in game.

## 2026-11-29 ~18:32 - Fluid Motion compatibility; navmesh as a second ground source
- User installed Fluid Motion - Pathfinding 1.2 + Animations 1.2 (Nexus 194680) and Creature Motion 1.5.0 (200397):
  "make sure my mod is compatible", and improve Link's pathing / ground detection with it.
- Read (DLL exports, INIs, PDB strings; no source or public header published): Pathfinding is NPC-only (path steering,
  jumps, NPC climbing, spiders). Its export FluidMotion_GetAPI is FMApi, the private link to its Animations DLL (climb
  plans, job handlers, player sink), no ground/navmesh query - not used (struct layouts would be guesses, version-pinned).
  Animations has a player layer: [Anim] bPlayerMotion = body faces the move direction (PLAYERHEAD sets the heading),
  speed smoothing, camera spring via its own TESCameraState update hooks, freeRotation, ledge grabs after jumps;
  bPlayer = bone edits on the third-person skeleton (graph bone entries redirected). Those run after follow in the
  frame (pre-render / camera update) and would fight Link's facing, FollowCamera, the mantle, and the Skyrim-driven
  copy of the skeleton (seated / riding). Both hook PlayerCharacter::Update (vtable 0xAD); DLLs load by name, so ours
  wraps Fluid's and the chain holds. Creature Motion is creature-only. No file conflicts in MO2.
- fluid_motion.inl: fluidmotion::ApplyCompat() at kDataLoaded - with FluidMotionPlayer=0 (default) writes
  [Anim] bPlayer / bPlayerMotion = false into FluidMotionAnimation.ini (WritePrivateProfileString; tested on a copy:
  only those two lines change), read back and logged ("fluid motion:" lines). Fluid re-reads its INI on every save
  load. NPCs keep all of Fluid. FluidMotionPlayer=1 leaves it alone.
- navground::SurfaceAt: the highest navmesh triangle under (x, y) within a z range, from the loaded cell there and the
  player's (BSNavmesh vertices/triangles, meshGrid bounds prefilter, deleted triangles skipped). Used only where the
  collision rays found nothing: CheckStep's "no ground" (seams between meshes, a ray starting inside geometry - Link
  slid along a real floor) and GroundBelow (a fall over a seam landed in mid-air). Real ledges: the navmesh ends with
  the floor, falls unchanged. INI NavmeshGround=1. "navmesh ground:" log lines (first 3, then every 200th) and counts
  in the per-second follow line. Assumes NVNM vertices are world space (if not, nothing matches: no change).
- Both INIs got NavmeshGround=1, FluidMotionPlayer=0. Deployed (Skyrim closed): DLL 0bf7f0ad78a0 (backup
  .before-fluidmotion). Built clean; not tested in game.

## 2026-11-29 ~18:55 - Zora and Goron tunics: models with the Kokiri tunic's cloth, Equipment tab row, abilities, child guard
- User: add the Zora and Goron tunics from the "Simple Tunic - Goron / Zora Tunic" mods in <OoT>/modbk (meshes and
  textures), same rigging / cloth physics as adult Link's tunic, switched from the boots (Equipment) tab, a base version
  for users without those mods; Zora = water breathing + frost resistance + no cold-water penalties (Survival Mode and
  mods like it); Goron = high fire resistance; "some type of guard where child link is never in a situation where these
  tunics are equipped".
- Models: the remake draws the tunics as Armor_Adult_Goron / _Zora on Player_Adult's skeleton; every joint they're skinned
  to is one of Link's 327 and their Ph_* cloth bones are the Kokiri tunic's (the cloth file drives the same 67 / 64
  bones; the rest are pose-driven assists, as for the Kokiri tunic). export_oot_skeleton_nif.py bakes them into
  linkadult_oot.nif beside the Kokiri one: shapes Tunic_Kokiri_* (Link's clothing materials + Mt_Inner +
  Mt_Leather_Upper_Metal; renamed from Link_*), Tunic_Goron_*, Tunic_Zora_*; same skinning, thigh slimming on each
  Mt_Inner. DAEs: env OOTR_TUNIC_GORON_DAE / _ZORA_DAE, else the stock exports; OOTR_TUNICS=0 = the old NIF byte for
  byte (252906cf checked). The Simple Tunic mods' own binds of a few skirt bones differ from Link's (Goron
  Ph_SkirtAdult_*_Back_A_R up to 0.036, Zora Ph_SkirtAdult_*_Back 0.016; the stock armors match to 3e-7): skinned to
  Link's bind anyway (rest as modelled, same cloth deltas), reported as tunic_max_inv_bind_err.
- work/tunics/extract.py: decompress + Switch Toolbox export + MatDump of both mods (BfresExport hangs after writing the
  DAE: killed). Goron (vestless): belt, buckle, a small vest piece, hood/cap (Mt_Leather samples Mt_Angin_*_Goron; 85
  bones -> 2 shapes), inner, metal. Zora: rope, belt, metal, flake parts, hood base, vest pattern, inner.
- convert_textures.py <export> <out> <matdump>: armor mode, each material's textures from its MatDump samplers (_a0 _n0
  _rgh0 _ao0 _mt0, alpha-tested = cut out), only materials the DAE uses. Their tex_mtx0 is identity (no woven tile to
  bake, unlike the Kokiri Mt_Angin). -> textures/oot/link/adult/goron, /zora.
- Renders (render_link_preview.py RENDER_TUNIC=Kokiri|Goron|Zora): work/tunics/renders/compare.png (Simple Tunic
  Kokiri | Goron | Zora), stock_compare.png (the base version: the remake's Goron / Zora, with vests).
- build_assets.py: Armor_Adult_Goron / _Zora in LINK_MODELS (base version for everyone), MatDump + convert_textures per
  tunic in the link step, --tunic-goron / --tunic-zora <Longshot mod folder> (saved in ootr_paths.json; the mod's model
  exported as Armor_Adult_<Kind>_Mod, its romfs/Tex dumped over), make_tunics_esp.py in the items step,
  OoTBridgeTunics.esp installed. The user's ootr_paths.json now names the two Simple Tunic folders (and the Young Link
  3.0 bfres, which it lacked: --child 1998 stopped the extract step).
- OoTBridgeTunics.esp (tools/make_tunics_esp.py, ESL, master Skyrim.esm): SPEL OoTBridge_ZoraTunic 0x800 (ability:
  AbWaterbreathing 0xAA01C, AbResistFrost 0x24315 50) and OoTBridge_GoronTunic 0x801 (AbResistFire 0x24314 75).
- Reader: PlayerStatus.EquipArmor (String64; probed live read-only: "Armor_Adult_Normal" = Kokiri) and
  IsGet.Armor_Adult_Goron / _Zora (both owned in the user's save). Published in 8 bytes appended to ItemsBlock (items.h:
  tunicsValid, tunic 0/1/2, tunicsOwned bits; block 3744). Request "tunic <Normal|Goron|Zora>": refused for child Link or
  a tunic not found; else EquipArmor written (value + copy, read back) and the pause pulse (_apply_live). Child guard
  (_tunic_guard, also before an age toggle goes out): child with a special EquipArmor -> Armor_Adult_Normal, remembered,
  put back once he's adult again (tested offline with a fake record; live: read path only, no write made).
- Plugin: item_menu.inl maps the new block length with fallbacks for older readers (g_itemsHasTunics); Equipment tab =
  two rows at 0.75 scale (boots over the Kokiri / Goron / Zora tunics; d-pad up/down between rows), the worn tunic gold +
  "Worn", the remake's names/captions ("Hero's Clothes"...; make_oot_menu.py adds the three icons), child: "Adult Only".
  WornTunic(): the reader's tunic (a tunic put on in OoT's own menu follows), the chosen one meanwhile (4 s), 0 for a
  child. New src/tunics.inl: shows only the worn tunic's Tunic_<Kind>_ shapes (child NIF untouched), gives the worn
  tunic's ability while following adult Link and removes it otherwise (checked every tick, nothing left in a save),
  magnitudes from INI [Tunics] (ZoraTunicFrostResist 50, GoronTunicFireResist 75). Cold water: Survival Mode chills
  through SPEL Survival_FreezingWaterCheckSpell (0x883; effect condition IsSwimming == 1, script adds cold + casts
  Survival_FreezingWaterDamage; it already exempts fire cloaks); at data load each effect of it (and of INI
  ColdWaterSpells=Plugin|0xID,...) gets "HasSpell OoTBridge_ZoraTunic == 0" in front, a runtime condition, never saved.
- swim_core.inl (Round 20's breath): no stamina / health drain under the surface while the player has WaterBreathing
  (the Zora tunic, Argonians, potions).
- Deployed (Skyrim closed) to "OoT Bridge (test)": DLL e3f18108a661 (built from the shared tree; DLL+PDB in
  work/crash_builds), linkadult_oot.nif ce4fbdc9 + json, textures adult/goron + adult/zora, OoTBridgeTunics.esp,
  menu UI/text/icons, [Tunics] appended to the deployed INI; backups *.before-tunics (old NIF also in
  work/tunics/backup_mod). Needs: OoTBridgeTunics.esp ticked in MO2, the reader restarted. Not tested in game.

## 2026-11-29 ~18:50 - SkyParkour, Skyrim's Paraglider, Better Jumping NG with follow mode; glide; mantle ledge rules + vault
- User installed SkyParkour V3 3.6.8 (SkyParkourNG.dll), Skyrim's Paraglider + Loki's AE DLL 2.0.1 (the AE mod wins
  in MO2) and Better Jumping NG: "make sure all theses are compatible with follow mode on", take improvements from them;
  "holding jump is what activates the paraglider when its found"; the mantle "likely needs to be made compatible with
  skyparkor and there is likely stuff withing there that will help with your mantle system".
- Read (DLL strings, INIs, Papyrus sources, ESP records): SkyParkour hooks the Jump/Sneak/Movement/Activate/Look...
  handlers' CanProcess, climbs with its own behaviour + Havok root motion, has iAutoParkour, crouch-slide, land roll,
  and SkyParkourNG_CustomVars.ini: player graph variables that block [Parkour] / [Slide] while true (ships bParaGliding).
  Paraglider: Jump in mid-air with Paragliding.esp MISC 000802 owned -> StartPara / bParaGliding, the DLL holds the
  controller's fall at fFallSpeed -2.30 (Havok u/s, ~161 Skyrim u/s), Tarhiel's Gale (MGEF 010C68) lifts at fGaleSpeed
  15. Better Jumping patches Skyrim's jump state (Hooks_JumpState_Commit / JumpJump_Commit) only.
- Follow refuses Skyrim's Jump and never enters Skyrim's jump / fall state (it sets the position; g_fall is its own),
  so Better Jumping and the Paraglider DLL can't act while following (no change needed). SkyParkour could (auto parkour,
  its jump hook wrapping ours) and would fight follow's SetPosition and the bridge's mantle.
- parkour_compat.inl: PrepareSkyParkourVars() in SKSEPluginLoad (before SkyParkourNG.dll loads - name order) lists
  bOoTBridgeFollow in [Parkour] and [Slide] of SkyParkourNG_CustomVars.ini (SkyParkourBlock=0 removes it); the player's
  IAnimationGraphManagerHolder::GetGraphVariableImpl3 (VTABLE_PlayerCharacter[3], 0x12) answers that name: true while
  follow is engaged. First follow tick logs what the player's graph reads ("skyparkour: ... reads true").
- Follow's glide (Paraglider's trigger kept): while g_fall runs, Jump held >= GlideHoldSeconds (pad read from XInput -
  Skyrim's own Jump binding, Y by default - or Skyrim's input events incl. keyboard), >= GlideMinHeight above ground,
  paraglider owned (graph var hasparaglider or the item in the inventory) -> vz eased to the Paraglider's fall speed
  (from Paraglider.ini / ParagliderCustom.ini, x 1/world scale); Tarhiel's Gale active -> rises at fGaleSpeed (stops
  under a roof); let go -> gravity again; landing closes it. Its sounds (Sound\NickNak\Paraglide*.wav) play.
  glide_pose.inl: Cliff_Hold_Jump's last frame (two-hand hang, root height dropped) over the live pose, 0.2 s blend;
  the Paraglider's meshes\NickNak\ParaGlider.nif (skinned to its own PG_ rig; bounds r 58 u round its origin) over
  the midpoint of Weapon_L/R, turned with the player, GliderPos/Rot/Scale. Orientation is a guess (Y forward, Z up).
- Mantle (mantle_core.inl) with SkyParkour's ledge rules (it logs "Layer / Form / Dist / zNorm" per ledge): the top's
  hit normal must have z >= 0.7 (CastIgnoringActors got an outNormal) and its layer must not be kInvisibleWall,
  kTrees, kDebrisLarge or kStairHelper (clutter already passes through). Vault: a top that falls away behind (was
  refused) with height <= 1.15 m adult, ground 60 u past the face lower than the top, and clear over -> 90cm climb with
  extra forward travel to 45 u past the face+20, then g_fall drops Link down the far side; starts at once when Link
  runs (g_linkSpeed > 3 m/s), like SkyParkour's running vault. INI MantleLedgeRules, MantleVault.
- INI [Parkour] appended to both INIs. Built clean; deployed (Skyrim closed): DLL 646244e23685 (backup .before-parkour).
  NOT tested in game.

## 2026-11-29 ~19:00 - Compatibility with the 18:43 mod batch: SKSE Menu Framework, Detailed MiniMap, collision / combat mods
- User: "ive added even more new skyrim mods, can you do the same thing the other chats are doing for mod comptability
  and potential bridge improvements". The batch installed 18:43-18:44 (SkyParkour / Paraglider / Better Jumping NG are
  the other session's, parkour_compat.inl; Fluid Motion was done at 18:32): Accurate Projectile Collision, BGS Water
  Collision Crash Fix, Stealth Fixes 1.1.4, Variadic Collision Dynamics 1.4.5 (+ Resources), SKSE Menu Framework 3.23,
  powerofthree's Tweaks, Detailed MiniMap 2.8, Core Impact Framework 2.1.1, Dynamic Armor Physics, Accuracy 1.0.1,
  Scrambled Updates 1.2.0, Dynamic Combat Collision. None had run in Skyrim yet (no logs); read from DLL exports /
  strings / code, INIs and docs.
- Conflicts found and handled (new src/mod_compat.inl, namespace modcompat; INI [OtherMods]):
  - SKSE Menu Framework opens with F1 or LB pressed twice and freezes the game, but OoT had the pad while following:
    its window couldn't be driven and Link moved under it. Its export IsAnyBlockingWindowOpened (no args, returns bool -
    disassembled) is now part of SkyrimMenuWantsPad, so Skyrim takes the controller while one of its windows is open
    (OoT's input held, B closes it). That also hides the hearts and holds the item menu / item get, as Skyrim's menus do.
    SmfMenuTakesPad=0 turns it off.
  - Detailed MiniMap's pad binds are D-pad down held + Y / X / A / RT / LT. Skyrim swallows them, OoT doesn't: D-pad down
    is OoT's boots, the rest Link's items / sword / action. At data load, with MiniMapPadCombos=0 (default), every
    ...KeyPad whose ...ModPad is still 267 (D-pad down) is set to 0 in Data\SKSE\Plugins\DetailedMiniMap_User.ini (the
    file its menu saves to, read key by key over DetailedMiniMap.ini); keyboard N / B / L / Shift+wheel stay. Its corner
    was top right (Anchor=1), over the remake's item / action buttons; MiniMapCorner=3 moves it to the bottom right
    (where the remake has its minimap; the bridge's HUD leaves it free) unless _User.ini already has an Anchor.
    Detailed MiniMap loads (and reads its INIs) before our DLL, so the first start's change shows from the next start.
  - Variadic Collision Dynamics and Dynamic Combat Collision both reshape the player's controller hull (VCD presets per
    state, sneak / sit / slide shrink; DCC wider in fights, re-applied when "hull rebuilt (VCD or controller)").
    Neither touches refScale (VCD links CommonLib's SetScale wrapper but nothing references it; DCC has no SetScale ID),
    so they stack on player_hitbox.inl's Link-height refScale. No change; the hitbox's "a second later" line shows the
    capsule they leave.
  - No conflict: Accurate Projectile Collision (the shield's ShieldStopProjectiles is a proximity scan, not collision);
    Accuracy + Core Impact Framework (Link's sword hits already go through the engine melee hit 38627 -> ProcessHit, so
    they get localized damage and hit effects); Stealth Fixes, Dynamic Armor Physics, BGS Water Collision Crash Fix,
    po3's Tweaks. Scrambled Updates only patches Scrambled Bugs / Script Effect Archetype Crash Fix / Vendor Respawn
    Fix, none installed: inactive. Each loaded one gets a "mods:" log line at data load.
- Notes for play: LB pressed twice while playing opens SKSE Menu Framework in Skyrim (its own default); its INI
  ToggleModeGamePad=OFF stops that if it gets in the way.
- Built clean; deployed (Skyrim closed): DLL d0c8a3ef49c9 (backup .before-modcompat; the build also carries the other
  sessions' current parkour / tunics source), [OtherMods] appended to the deployed INI (.before-modcompat). Not tested
  in game. To check in the log: "menu framework:", "minimap:", "mods:" lines at data load; "Skyrim takes the
  controller (..., menu open)" when an SMF window opens while following.

## 2026-11-29 ~19:05 - EVG Animated Traversal, AMR, StepUpOnto, NPC Pathing NG, Community Shaders, SOS/SOS2/UIExt/SPID
- User: "more mods added do the same thing" (installed 18:52-18:53). Split with the other session: its batch is the
  18:43-18:44 mods; this one is mine (told it).
- EVG Animated Traversal: scripted selector ACTIs without a model ("Up", "Over", "Through", "Down", "Ladder"...;
  EVGActivateAnim) put the player in FURN markers whose lever-pull idle OAR swaps for traversal clips (root motion via
  AMR's annotations). Follow's A skipped the selectors (no 3D drawn; the sight ray hits the ledge they sit on): now
  exempt (evgtraversal::IsSelector in FindInFront). In the furniture, follow's seated walk-off (Link moves 0.35 m in OoT
  -> InitiateGetUpPackage / IdleFurnitureExit) would cut a traversal off: skipped while the occupied furniture is from
  EVGAnimatedTraversal.esl; the Skyrim-driven pose lowers the pelvis as standing there. Follow resumes from where the
  traversal leaves the player (existing stand-up re-anchor). Young Link keeps OoT's pose (Skyrim-driven pose is adult-only).
- AnimationMotionRevolution (two folders; the higher one wins), StepUpOntoSKSE (also inside NPC Pathing NG, a
  different build - NPC Pathing's wins), NPCPathingNG: nothing to change while following (follow sets the position;
  follow's step check already refuses ground rising over ~60 degrees, matching StepUpOnto's fMaxSlopeAngle). Logged.
- Community Shaders: hearts_hud.inl warns once when the back buffer is R10G10B10A2 / R16G16B16A16_FLOAT (its HDR):
  the OoT HUD art is sRGB for 8-bit. Frame generation may ghost the HUD. Its SettingsUser.json doesn't exist yet.
- Swiftly Order Squad (Quick Follower Commands): keyboard hotkey ' (dxcode 40), no clash with F7-F10; its scripts
  call JsonUtil (PapyrusUtil), which is NOT installed - its hotkey won't register until it is. Simply Order Summons
  (dialogue - drawn by the OoT talk window), UIExtensions, SPID: nothing touches follow.
- New src/traversal_compat.inl (included before FindInFront). Built clean; deployed (Skyrim closed): DLL adfb49d0b60b
  (backup .before-traversal). NOT tested in game.

## 2026-11-29 ~19:05 - "OoT Bridge / Settings" page in SKSE Menu Framework
- User: "Yes, build it" (an in-game settings page in SKSE Menu Framework instead of editing the INI and restarting).
- New src/smf_settings.inl (namespace smfpage), included after navi_comments.inl; smfpage::Register() at kDataLoaded
  after modcompat::OnDataLoaded. Everything via GetProcAddress on SKSEMenuFramework.dll, as Stealth Fixes / Dynamic
  Combat Collision / Detailed MiniMap do: AddSectionItem("OoT Bridge/Settings", render) (the "Section/Item" path form
  Detailed MiniMap's strings show) and SMF's cimgui exports igCheckbox, igSliderFloat, igSliderInt, igCombo_Str_arr,
  igCollapsingHeader_TreeNodeFlags, igTextWrappedV, igSetTooltipV, igSeparatorText, igSpacing, igIsItemHovered,
  igIsItemDeactivatedAfterEdit. Without SMF: no page, nothing else changes.
- 50 settings the bridge reads live, under headers Follow and camera / Link and HUD / Combat / Navi / Items and tools /
  World / Epona and riding / Parkour / Other mods, each with a tooltip. A status line shows follow on/off, OoT
  connected, young Link. A checkbox / combo change, or a slider once let go, is written to its own key in
  Data\SKSE\Plugins\OoTBridgeSkyrim.ini (WritePrivateProfileStringA: that line only, comments kept) and logged
  "settings page: [Section] Key=value". Left out: settings read only at data load (models, keys, Epona's model...),
  ShowModel (its hotkey toggles the live state), DialogueTextSpeed (parsed but not read anywhere).
- The page works with the pad because SMF windows take the controller from OoT (mod_compat.inl, SmfMenuTakesPad).
- (~19:10) SkyrimMenuWantsPad also hands the pad to Skyrim while SKSE's "CustomMenu" is open (UIExtensions' wheel /
  list menus, Swiftly Order Squad's mfc_menu: pad-driven modal menus). Hull check (peer note): StepUpOnto pushes the
  controller's velocity and EVG plays furniture clips; neither touches the player's scale or hull (player_hitbox.inl
  restores Skyrim's size while seated - so in EVG furniture - as before). Rebuilt with the other session's
  mod_compat.inl in the checkout; deployed DLL 20a5f2609985. NOT tested in game.
- Built clean (19:01 build; DLL 015155c5c069, which also has the other session's traversal / CustomMenu work). The
  deployed DLL in "OoT Bridge (test)" is already this exact file (md5 equal; the other session's deploy compiled
  this source), so nothing more was copied. Not tested in game. To check: the log's "settings page:" line at data
  load, the page under F1 -> OoT Bridge -> Settings, and "settings page: [Section] Key=value" lines on each change.

## 2026-11-29 ~19:20 - Settings as a tab of the Back menu, not an SKSE Menu Framework page
- User: "i dont want oot bridge settings to be bound to a controller input, you can add a new menu tab to the custom
  menu we added with the back button". The SMF page (smf_settings.inl, opened by SMF's own LB double press) is gone:
  file removed, its include and smfpage::Register() call taken out. SmfMenuTakesPad (mod_compat.inl) stays, for SMF's
  own windows.
- New src/settings_tab.inl (namespace settingstab), included where smf_settings.inl was: the item menu's fifth tab,
  Equipment | Items | Shouts | Powers | Settings (LB / RB). 50 settings the bridge reads live, under gold headings
  (Follow and camera, Link and HUD, Combat, Navi, Items and tools, World, Epona and riding, Parkour, Other mods);
  up / down picks (stick with the menu's repeat), left / right sets (off / on, a step, the choice before / after),
  A flips; each change is written to its key in OoTBridgeSkyrim.ini (WritePrivateProfileStringA) and logged
  "settings tab: [Section] Key=value". The list scrolls with the cursor ("..." at a cut end); the info panel shows the
  setting's name and what it does. Layout keys (optional, defaults in code): settings.list x0 x1 y0 rowH rows,
  settings.text px headingPx; words tab.settings.
- Left out: ItemMenu (switching the menu off from inside it would lose the tab). MenuPause is listed, but a change is
  held in itemmenu::g_menuPauseUi and taken over by UpdateMenuTime once no menu holds Skyrim's time, since it undoes the
  pause / slowdown by the mode it started with (changing it while paused would have left Skyrim frozen).
- item_menu.inl: kTabs 5, kTabSettings 4, ThuumTab() for the three places that used page >= kTabShouts (the refresh,
  Tick, Draw), Settings dispatch before them. menu_ui.inl DrawFrame: five tab labels; the spacing and the selected box
  x tabs[3] (default 0.85) so LB / RB stay clear of the hearts (they end near x -1230) and the rupees.
- Built clean; deployed (Skyrim closed): DLL 0cce35917ca4 (backup .before-settingstab). Not tested in game. To check: the
  Settings tab after Shouts / Powers (LB / RB), the five tab labels clear of the hearts, "settings tab:" log lines.
- ~19:10 Extras (user: "Yes, add them"): Zora Tunic - swimming pace x ZoraTunicSwimSpeed (1.5; swim::g_speedMult on the
  follow step and the stroke timing) and the swim dash's stamina x ZoraTunicDashCost (0.5; swim::g_dashCostMult).
  Goron Tunic - hostile fire effects with a duration on the player (MagicDamageFire, detrimental) dispelled after
  GoronTunicBurnMax s (0.5; Skyrim.esm's dragon breath is one 1 s fire effect, no stagger of its own); a stagger starting
  within 0.75 s of a fire hit (TESHitEvent on the player, source spell with a MagicDamageFire effect: dragon fireballs'
  explosions) ended with staggerStop, as the Iron Boots do (GoronTunicFireStagger=1). Keys added to both INIs. Built
  clean, deployed DLL dc22cc33d54c (backup .before-tunicextras). Not tested in game.

## 2026-11-29 ~19:20 - FreeClimb with follow mode; the remake's wall climb on Link's model
User: "i just added the freeclimb mod, now its manadtory ... it adds botw style climbing which is something i would
really like to work with oot bridge, you could even take the climbing animation that link uses in oot and make it
compatible with this mod".
- FreeClimb 0.5.0 (MO2 "FreeClimb 193552 0.5.0 2026", FreeClimb.esp + SKSE\Plugins\FreeClimb.dll/.ini), read from its DLL
  strings / imports, INI and animation pack (no source, no game run): no API (exports SKSEPlugin_* only); takes the
  player's character controller (gravity off on the wall, "restored gravity" on release), moves the player and poses
  Skyrim's skeleton with its own pose layer from animations\FreeClimb\pack.json (an HKX clip per slot: hang, up, down,
  left, right, reach, hop*, kick*, run* wall run, jumpCatch, ledgeCatch, contextMantle, drop, dropBack, backFlipOut).
  Entry: JumpToAttach (jump at a wall) or its chord (W/A/D+Space, pad LB+Y); on the wall stick / WASD, Y hop, LB run,
  B drop. Keyboard via GetAsyncKeyState; input paused while Skyrim isn't the foreground window. Refuses with a weapon
  drawn, sneaking, swimming, mounted, SkyParkourOngoing, synced / animation-driven, movement controls off, low stamina.
  Logs "Motion a -> b" / "Released: why" (whether at its default log level is unknown until a run).
- Follow fought it: SetPosition every frame, Skyrim's Jump and movement refused, OoT owns the pad.
- New src/freeclimb_compat.inl (namespace freeclimb, after parkour_compat.inl): Tick (main loop, before FollowTick)
  reads "on the wall" from the controller's gravity < 0.05 for 2 frames (not mounted, not bParaGliding /
  SkyParkourOngoing) or FreeClimb's log (tailed every 100 ms from the SKSE log folder: Motion lines -> slot, Released
  lines logged), and the motion along the wall (up / right / in, eased) plus a ray to the wall in front.
  FollowPaused (FollowTick, after the engage): whenever FreeClimb holds the player follow returns early like seated
  (prompt cleared, needAnchor), movement controls on (wantControlsOff && !Holding()), SkyrimMenuWantsPad true
  (WantsPad -> Skyrim takes the controller, kWantsPad holds OoT's input). After the release it waits while the player is
  in mid-air (<= 4 s), then follow resumes from the player's position (a fall still going -> g_fall).
  ConsiderWall (follow step, when MantleConsider returned 0 on a wall / climb refusal): a wall 70 u ahead at 1.0 m and
  1.8 m (x scale x MantleSize), not an invisible wall, normal z within FreeClimb's MaxNormalZ, met within 45 degrees of
  head-on -> Link stops at it (1, no slide); FreeClimbPushSeconds of pushing (or an OoT jump, g_jumpLift > 8) -> 2:
  follow pauses, Link faces into the wall, 0.12 s later Skyrim's Jump goes through PlayerControls::jumpHandler
  (ButtonEvent, as sneak.inl does), ActionJump (epona::JumpAction) if he isn't airborne 0.45 s in. No catch within
  FreeClimbCatchSeconds -> follow resumes, 3 s cooldown; FreeClimb's log lines during the catch are copied into ours.
  Weapon drawn / sneaking / stamina below its RequiredToGrab: no handover, logged (every 5 s at most).
- New src/freeclimb_pose.inl (after glide_pose.inl): the remake's Wall_Climb clips over the live pose with
  swim::Overlay(..., keepRootHeight=false) (Root's translation dropped: FreeClimb moves the player). Wait; Move_Slow /
  Move_Fast by sector of the motion (8 directions; OoT -X = Link's right, checked on the baked root motion); hops
  (Jump_U_FootL/R alternating, L, R, UL, UR); Ready at the catch; Up_Ed when he moves in and up (over the top); drop
  slots fade the overlay out. FreeClimb's log slot wins when present (run* = fast, hop/kick = hop, *Catch/reach = Ready,
  *Mantle = Up_Ed, drop/backFlip = fade), else speed: < 12 u/s wait, > FreeClimbFastSpeed fast, > FreeClimbHopSpeed hop.
  Move clips advance by distance moved along the wall / their own root-motion stride (x kModelUnits x root world scale
  x MantleSize), phase kept across move clips; 0.15 s crossfades, 0.18 s minimum hold. The model root moves along the
  facing so Weapon_L/R's forward reach (FK to the root) meets the wall ray (FreeClimbAutoWallGap, +-60 u) plus
  FreeClimbWallOffset. ApplyLinkPose: climbing flag includes it (no jump lift / foot plant). skyrimDrives is false on a
  FreeClimb wall while OoT's pose is fresh (follow off too), so the clips play instead of the retargeted Skyrim pose.
  A "freeclimb: pose ..." line every 2 s on the wall (clip, slot, speeds, wall distance, model offset).
- tools/bake_link_anims.py: + Wall_Climb_Wait / Ready / Up_Ed, Move_Slow_* and Move_Fast_* (U UR R DR D DL L UL),
  Jump_U_FootL/R, L, R, UL, UR - from work/link_climb_anims.json (already sampled). 100 clips, 60.7 MB.
- INI [Parkour]: FreeClimbFollow, FreeClimbPushSeconds 0.35, FreeClimbCatchSeconds 1.5, FreeClimbOoTClips,
  FreeClimbAutoWallGap, FreeClimbWallOffset 0, FreeClimbFastSpeed 220, FreeClimbHopSpeed 480 (keys inserted into the
  deployed INI after MantleVault, its other values left as they were; backup .before-freeclimb).
- Built clean; deployed (Skyrim closed): DLL 0da48fd84d49, PDB, OoTBridgeLinkAnims.bin f73101f9 (backups
  .before-freeclimb). NOT tested in game. Unknowns for the first run: does FreeClimb zero gravity (the "freeclimb: on the
  wall (gravity ...)" line), does its log write Motion lines, does the pressed Jump get caught by JumpToAttach (the
  "freeclimb log:" lines after a handover), the model's distance off the wall.
- ~19:40 The hookshot / longshot onto a bare wall (user: "will i be able to attach to a wall the enter the climbing
  animation", then "try the pulltick change"). item_tools.inl PullTick: hooked high with no top within reach (stage 2,
  which hung kPullHang and dropped) now calls freeclimb::HookCatch first (g_pull.fcWait). HookCatch (not with a weapon
  drawn or below FreeClimb's grab stamina) starts a hook handover: follow paused, Skyrim has the pad, a HUD line
  "Hookshot: LB+Y to climb" (FreeClimb.ini [Gamepad] Entry). FollowPaused holds the player at the claw facing the wall
  (SetPosition each frame; a rise of up to 120 u let through, never a fall: no Skyrim fall damage), presses Skyrim's Jump
  at 0.12 s, and waits FreeClimbHookSeconds (2.0). Caught: the normal climb (the pose starts with Wall_Climb_Ready; PullAnim
  returns none while FreeClimb climbs, the brace held at kPullHang while waiting). When follow is back PullTick reads
  TakeHookResult(): 1 -> the pull ends; else a short brace from where he hung (start = now - (kPullHang - 0.15)) and the
  drop as before. End() for a hook handover leaves follow's g_fall alone (the pull's drop is the fallback). The wall
  lift (an upright face with a top) and the climb onto a ledge just above the claw are unchanged.
  INI [Parkour] FreeClimbHook=1, FreeClimbHookSeconds=2.0 (both INIs; deployed one backed up .before-hookclimb). Built
  clean, deployed DLL (backup .before-hookclimb). NOT tested in game; the open question is whether FreeClimb catches a
  player held in mid-air at a wall (jump press / its chord) - "freeclimb log:" lines show its answer.
- ~20:00 First test (user: "not working in game, link goes still for a moment and link does no climbing"). Bridge log
  19:40-19:50: FreeClimb DID catch - gravity 0.00 after the handover's jump (the JumpHandler press didn't lift him,
  ActionJump 00013006 did, caught 0.16 s later) and by itself when follow ran Link into a tree (its automatic wall contact,
  from the XInput stick it reads itself) - but every catch ended 0.05-0.2 s later. Two causes:
  1) a one-frame "off the wall" with gravity still 0 (gOff also required !IsOnMount && !OtherModHasGravity, which flipped
     for a frame): follow resumed mid-climb, pinned the player and took the pad back - FreeClimb lost him. Fixed: once on
     the wall only the gravity counts, back to normal for 0.25 s before "off"; and after a release follow waits 0.4 s
     (FreeClimb lets go and re-grips within frames) before taking the pad back.
  2) FreeClimb's own releases ~0.2 s in (gravity 1.00 measured): unknown - its log wrote nothing about climbs
     (Diagnostics=0; it logs to Data\SKSE\FreeClimb.log = MO2 overwrite\SKSE, not My Games\...\SKSE where the tail looked,
     and it reads the pad through XInput itself: "XInput controller available=true"). Now: FreeClimb.ini Diagnostics=1
     (backup .before-diagnostics), the tail reads Data\SKSE\FreeClimb.log first and copies its Released / veto / manual /
     invalidated / "restoring native control" lines into ours (<= 300); each "off the wall" logs how long it held, the pad
     buttons down (B drops, Y hops, LB runs in FreeClimb), moveInputVec, midair, bInJumpState, bIsSynced, weapon, sneaking.
  Also: the hearts / OoT HUD went off during the handover (SkyrimMenuWantsPad hides them): freeclimb::WantsPad moved out
  of SkyrimMenuWantsPad into UpdateBackgroundBlock's pad decision only. Built clean, deployed (backup .before-climbfix).

## 2026-11-29 ~19:55 - Riding: seated while shooting the bow
- Test: "link is standing when shooting his bow on horseback". The remake's horseback bow clips (Pose_Horse_Bow*, Horse_Bow_Attack_*, also Horse_Damage) straighten his legs and lift the Waist - up in the stirrups. rider_pose.inl now plays them only on Spine_1 and the bones under it; legs, Waist and Root stay the gait's, seated in step with Epona. Logs "rider: the bow clips move N bones".
- The same test: A at a stand while aiming dismounted, and the arrow flew off the horse. A at a stand with the bow out now puts the bow away (itemtools::PutMountedBowAway); the next A gets off. A while moving still spurs.
- DLL 8e3c346300e3 (deployed; the other session's build of the same sources already put it in the MO2 mod).
- ~20:00 User: "the tunics do not have icons in the menu and when i select them nothing happens". Log 19:37: plugin side
  fine (ESP found, Survival guard applied, 6/7/7 tunic shapes). The reader running was started 18:06, before its tunic
  code: its block is 3736 bytes, but the plugin's 3744-byte view still mapped (views are whole pages; checked: a bigger
  view of an existing smaller section maps), so g_itemsHasTunics was true and tunicsValid read 0 -> Goron / Zora "not
  owned" (empty cells, select refused) and the "restart the reader" note never showed. Now, while the reader doesn't
  publish tunics (TunicsKnown false), all three are offered and the one chosen is worn on the Skyrim side only (model +
  abilities, g_localTunic), with the note "Skyrim side only: restart the reader so OoT Link changes too"; a reader that
  publishes takes over. (The 18:47-18:48 tunic lines in reader.log came from my offline tests, not the game.) Deployed
  DLL afa9adaffaba (backup .before-tunicfix). Not tested in game.

## 2026-11-29 ~19:58 - Hookshot shake, hookshot pull collision, child aim crouch
- User: "when pulling out the hookshot link how shakes" - the 19:41 log had "OoT Link has out his sword -> Skyrim weapon
  drawn" as the longshot came up: OoT's sword-out flag is set while the hookshot is in hand, so Skyrim drew the sword
  under the aim pose. itemtools::HookBusy() (hookshot up, chain out or pull, +0.8 s) now masks kSwordOut for adult Link,
  as ChildToolBusy does for child Link.
- User: "hookshot can pull link though ground and certain objects add a feature that stops the hookshot pull if link
  collides with anything" - PullTick stage 0 checks each step from the last clear spot: knee/waist/head rays (35/80/125
  u, 22 u ahead); a ground bump up to 35 u lifts him onto it; anything else stops the pull there (claw reels back), on his
  feet if at the ground, else the drop. The last 60 u before the claw are not checked. Log: "hookshot pull stopped".
- User: "young link is doing a crouch before he throws his boomerang or shoots his slingshot" - the remake's own child
  charge clips crouch him (Boomerang_Charge / Sling_Attack_Charge: Skl_Root 0.503 m vs Wait's 0.575, knee ~56 deg vs
  ~18), and OoT plays them. Child Wait (Player_Child_04_Animation, frame 0) baked as Child_Wait; ChildAimStandOverlay lays
  it over his hips and legs only (new swim::Overlay lowerOnly) while he readies the boomerang / slingshot and stands
  still. Clip file 101 clips.
- Built and deployed with Skyrim closed: DLL 67affe676adb, clip .bin; backups .before-hookcollide. Not tested in game.

## 2026-11-29 ~21:50 - Relics of Hyrule: the remake's models in its items, its songs from OoT's, the Mirror Shield's magic
- User: "ive installed relics of hyrule, do the mirror shield stuff i also want you to replace all items you can in
  relics of hyrule with the meshes from OOT", then "also the ocarina songs should trigger the relic of hyrule song
  equivalent" and "kokiri sword and shield should be scaled for child link". Relics of Hyrule SE 6.6.3.A.9 in MO2
  ("Relics of Hyrule SE", RelicsofHyruleDragonborn.esp, masters Skyrim/Update/Dawnguard/Dragonborn; scripts in source\).
- Models: tools/export_relics_nifs.py writes the remake's model at each Relics of Hyrule mesh path it covers
  (work/relics_models, for an MO2 mod "OoTBridge Relics Models" ABOVE Relics of Hyrule): Master Sword (5 paths, corrupt
  ones -> Master_Dark), Kokiri Sword (3), Biggoron's Sword / Giant's Knife, Megaton Hammer, Hookshot (4) / Longshot (2),
  Deku / Hylian / dark Hylian shields (the Mirror Shield of the Desert keeps Relics of Hyrule's OotMShield.nif: user,
  "it has the og oot logo on in instead of the new one"), Keaton / Truth / Zora masks (every race NIF, skinned 100% to
  the original's head bone, fitted to its height), ocarinas, nine rupees, token, Heart Container / Piece, Agony, the
  three Spiritual Stones, beans, Lens, scales, Goron's Bracelet, gauntlet / boot ground models. Records, stats and scripts
  stay Relics of Hyrule's. Swords keep the remake's sheath as "Scb" (the remake models it around the sword's grip origin:
  no offset). Collision: the original's rigid body, a convex box shape round the new model; BSXFlags copied. Weapon frame
  (x, z, -y) as weapon_fit_check; shields fitted by face = thinnest axis on the mass side (the bridge's own -Z test,
  front-side margin 1.5 u); misc by box axes. Bows, arrows, bombs, worn body armor and non-OoT items left alone.
- True size: the NIFs carry root NiStringExtraData "OoTBridgeGear" = "true-scale"; MakeGearCopy reads it and PlaceGear
  holds them at scale 1 on Link's joint (no GearScale / ShieldScale), so the Kokiri Sword and Deku Shield are child
  Link's own size. Skyrim's other gear on young Link: new ChildGearScale=0.72.
- Songs: src/relics_compat.inl. ocarina.inl Effect -> relicscompat::OnSong casts the Relics of Hyrule lesser power of the
  same song on the player (local IDs in the Dragonborn esp, by name otherwise): Zelda's Lullaby 0C6113, Saria 783B9E,
  Sun 0A0BBF, Time 0BC222 (its SongofTimeActivateScript opens Blocks of Time), Storms 0B723F, Minuet 0AD303, Bolero
  0AD2FF, Serenade 0AD301, Requiem 0AD306, Nocturne 0AAB29, Prelude 0AD30E; Epona's Song 0A0BBA only with
  RelicsEponaSong=1 or EponaSummon=0. Their effects need GetItemCount(MAGOOTOcarinaOfTimeRoH 0B2478) == 1 OR
  (MAGOOTOcarinaFairyRoH 4F395B) == 1 (CTDA 0x2F), so RelicsOcarina=1 gives one of them when itemmenu::Ocarina() says OoT
  Link owns it (never a second, never removed). Its own cooldown (OcarinaCooldownScript) still applies.
- Mirror Shield: src/mirror_shield.inl. A shield named "Mirror Shield" (not Damaged / Broken) raised (deflect::g_up or
  IsBlocking): PlayerCharacter MagicTarget vtable ([4]) CheckAbsorb (0x0B) hooked - hostile effects from a caster within
  75 degrees in front answer "absorbed" and are queued; spell missiles in front are caught in ShieldStopProjectiles
  (CatchProjectile: bounced = velocity turned at the aim target, shooter Link; absorbed = killed); flame / cone
  projectiles in front are removed (the spray stops at the shield). MirrorShield=3: inside the timed window a catch
  bounces (missiles themselves; sprays answer with Firebolt / Ice Spike / Lightning Bolt every 0.5 s), on a held shield
  it is absorbed: 3 blasts of one element (sprays: 1 per s of contact) charge it, the other element breaks the charge,
  lowering the full shield casts Fireball / Ice Storm / Chain Lightning at 2.5 effectiveness along the aim (Z-target,
  nearest foe in front). 3 stamina per blast. The remake's sounds (make_drop_sounds.py: Weapon_Shield_Mirror charge
  levels Fire/Ice 1-3, ChargeFailure, BeamReflected; MirrorShield_Bullet_FireChargeBeam_BeamTop; Player guard Fire / Ice
  / Thunder / Beam). The charge makes the equipped Mirror Shield's shapes self-lit in its colour (Link's copy
  g_riderLeft, or the player's SHIELD node), pulsing when full; their own emissive goes back after.
- 78 NIFs (126 DDS, 49 MB) in the new MO2 mod "OoTBridge Relics Models" (MO2 was running: not yet enabled or ordered).
- Built and deployed with Skyrim closed (DLL 2f3f3be4d546, backup .before-mirror); sounds and INI keys ([Shield]
  MirrorShield*, [Gear] ChildGearScale, [Relics]) added to the deployed INI without replacing it. Not tested in game.

## 2026-11-29 ~22:10 - Animated Interactions fixed for 1.7.104 and used by follow; Link's own door push / chest opening; the ~21:18 mod batch
- User: "ive added a few new mods again, can you do the compatibility pass on them i know i want Animated Interactions
  to be fully compatible", then mid-pass: "you could use links own door opening animation from oot".
- Batch (MO2 ~21:06-21:19): Animated Interactions 1.8.1, Better Third Person Selection 0.9.0, Skeleton Auto Patch,
  A-Pose Fix, Loot Spillage, Water Collision Crash Fix 1.1.2, Pandora 5 beta (run 21:19 with AI's patch ticked), RDO,
  Disable Havok Script Tweak, BEES, Assorted Mesh Fixes, Azurite III (+Enhanced, CS, GTS CS), Community Shaders 2.0
  add-ons. Relics of Hyrule was already done by another session (relics_compat.inl). Skyrim hasn't run since.
- Animated Interactions (read from its DLL code, ESP, INIs, Nemesis patch; new src/animated_interactions.inl):
  - It would crash 1.7.104 by itself: its Activate hook (write_call at ID 42420 = ActivateHandler::ProcessButton
    +0x1EF) and anim-object hook (ID 43576 +0x22A) use 1.6.x offsets; in 1.7.104 the calls are at +0x1D5 (to
    ActivatePickRef, 40548) / +0x21F (to 15703) - AI's own SE offsets - and +0x1EF / +0x22A are mid-instruction, its
    saved originals garbage. It patches in its SKSEPlugin_Load, before ours. animint::RepairAtLoad (SKSEPluginLoad)
    checks AI's build by its instructions and the game bytes, restores the 5 original bytes at each wrong site, calls
    AI's trampoline from the right one and sets AI's saved original to that site's target. Mismatch: nothing written.
    All other IDs / vtables AI uses exist in the 1.7.104 Address Library (one, CommonLib's log folder string, has a
    fallback).
  - Follow's A on items (ARMO BOOK LIGH MISC APPA WEAP AMMO KEYM ALCH NOTE SLGM SCRL), non-chest containers and corpses
    goes the Activate-button way: target on CrosshairPickData +4, the function at ProcessButton's call site (AI's hook)
    called with the player. Living NPCs, horses, furniture, flora: unchanged. Young Link: unchanged (no rig).
  - While AI's busy flag (its own global, set at the activation, cleared on InteractEnd / IdleStop) is up, Link's model
    copies Skyrim's skeleton: whole body standing (follow stops setting the heading so AI's turn runs), from the spine up
    while Link walks (ApplySkyrimPose upperOnly). AI's "AnimObject*" item node is exempt from HideBodyParts and moved
    from Skyrim's hand onto Link's wrist. Watchdog: AI's TriggerStored if its activation still waits after 3 s.
  - Doors and chests use the remake's clips instead (sampled to work/link_door_anims.json, baked into
    OoTBridgeLinkAnims.bin): DoorPushOpenL_0cm_F_Ang0_FootL (arms and back over the live pose; opened at 0.3 s, a load
    door at 0.6 s; ends ~0.95 s) and Demo_Front_OpenTreasureBox_Adult (whole body; opened at 1.2 s; moving off first
    cancels). Chest = CONT with "chest" in its name or model. Locked ones open at once (lockpick / key).
  - INI [OtherMods] AnimIntRoute, AnimIntPose, OoTDoorClip, OoTChestClip (all 1).
- Better Third Person Selection: its 3D widget marks its own pick while A uses FindInFront's. RequestPluginAPI(0) ->
  BTPS_API; slot 2 HideSelectionWidget(std::string) / slot 3 ShowSelectionWidget (checked from the lambdas each slot
  builds): hidden under source "OoTBridge" while OoT has the pad.
- hearts_hud.inl's HDR warning fired for Community Shaders' 10-bit frame-generation buffer with HDR off: an
  R10G10B10A2 buffer only warns when CommunityShaders\SettingsUser.json has "enableHDR": true.
- No change needed (logged in modcompat::LogOthers where they have a DLL): Skeleton Auto Patch (behaviour character
  data only), A-Pose Fix (only on failed graph loads), Loot Spillage, Water Collision Crash Fix + BGS's (different
  hook points), RDO (dialogue data, drawn by the OoT window), BEES, Disable Havok resource, Assorted Mesh Fixes,
  Azurite, Grass Optimizations (GPU culling; grass_cut.inl unaffected), Post Processing / Upscaling (the HUD hook works
  through its D3D12 proxy - last run's log), the other CS add-ons. CrashLogger is disabled in the profile.
- Built clean; deployed (Skyrim closed): DLL d6ac18e796eb, OoTBridgeLinkAnims.bin (backups .before-animint), keys
  added to both INIs. NOT tested in game. Log lines: "animated interactions: Activate hook moved ...", "... anim object
  hook moved ...", "doors:", "chests:", "selection:".

## 2026-11-29 ~22:40 - The Master Sword: BotW's glow, x1.5 on undead / daedra / dragons, banish
- User (BotW screenshot of the glowing blade): "add a custom glow effect to the master sword ... similar to the glow
  effect that the master sword has in botw/totk ... glow when the enchanment is active ... 1.5x damage to undead, daedra
  and dragons ... banish daedra that are lower level than link, this should scale with his level".
- src/master_sword.inl. Weapons named "Master Sword" (not Corrupt / False / Broken). Damage: shield_deflect.inl's
  ProcessHit wrapper (EngineMeleeHit 38627 +0x4A8) now also hands the player's own melee hits to
  mastersword::OnPlayerHit (installed when Deflect=1 or the Master Sword wants it): totalDamage / physicalDamage x1.5 on
  ActorTypeUndead / ActorTypeDaedra / ActorTypeDragon / Vampire. Banish (main-thread task): daedra with level < the
  player's, not essential, not a boss: Skyrim's own Banish enchantment (the strongest with a kBanish effect) cast with
  the player's level as magnitude; non-summons (MasterSwordBanishWild=1) also KillImmediate.
- Glow: export_relics_nifs.py adds two shells round the Master Sword's blade (Blade_Mark triangles above 0.17 m, pushed
  out 4 mm / 16 mm along the normals; additive, self-lit cyan 0.35 0.85 1.0, black colour map
  textures\oot\relics\mastersword_glow_d.dds, brightness 1.0 / 0.45) under the node "MasterSwordGlow", hidden in the NIF.
  mastersword::Tick shows and fades it (0.6 s) on Link's copy (g_riderRight) and the player's model while the sword is
  drawn with a living foe of those kinds within 3000 u (scanned 4x/s), with a shimmer and a flare on bonus hits; the
  shells' own emissive goes back before hiding. INI [MasterSword].
- Built and deployed with Skyrim closed: DLL 868e444f637b (backup .before-mastersword); the 5 Master Sword NIFs and the
  glow DDS into "OoTBridge Relics Models". Not tested in game.

## 2026-11-29 ~23:00 - Master Sword swing trails
- User: "can you make it have like cyan sword swing trails when you enchanment is active". master_sword.inl TrailTick:
  while the glow is at least half up and the blade tip (glow node world * (0, 72, 0)) moves faster than 450 u/s, deep
  copies of "MasterSwordGlow" ("MasterSwordTrail") are left every 5 u of tip travel (poses between frames lerped;
  rotation lerped + Gram-Schmidt), on Link's model root while following (else the player's model), each fading
  (emissive x (1 - age/0.18 s)^2, core 1.0 / halo 0.45 x MasterSwordGlow x 0.8), at most 64. Jumps over 400 u leave none.
  INI MasterSwordTrails / TrailLife / TrailSpeed / TrailSpacing / TrailGlow.
- Built and deployed with Skyrim closed: DLL 985420ea9569 (backup .before-trails). Not tested in game.

## 2026-11-29 ~23:20 - Master Sword renders; coat layers dropped; softer glow
- User asked for renders of the Master Sword plain and with its effect: work/renders/render_master_sword.py (the
  converter's NIF through export_item_nifs.render; glow shells as masks with a bloom) -> work/renders/master_sword_*.png.
- The renders showed a speckled hilt: the remake's clear-coat mesh Grip_Coart (Mt_Weapon_Sword_Master_Coat) has the same
  vertices as Grip in another order and would z-fight in Skyrim. export_relics_nifs.py drops a *_Coat mesh lying on
  another (order-independent compare); all 78 NIFs rewritten and copied into "OoTBridge Relics Models".
- User: "make the glow a bit less intense": MasterSwordGlow 2.5 -> 1.5 (code default and both INIs; trails follow it).
- Built and deployed with Skyrim closed: DLL 801308b88cee. Not tested in game.
- User: "glow is still too bright": MasterSwordGlow 1.5 -> 0.9 (code default, both INIs, the render). DLL 33af6af3835e deployed.

## 2026-11-29 ~23:40 - The corrupt Master Swords in Dark Link's colours
- Rendered the dark Master Sword (work/renders/render_dark_sword.py): it looked like the normal one - the remake's
  Weapon_Sword_Master_Dark has the normal sword's light colour map (Dark Link's darkness is his shader).
- User (Dark Link Edition replica picture): "yes give it a dark look, it should look like this color paletter wise", then
  (a black / silver scabbard picture) "use the scabbard color palette from this". export_relics_nifs.py recolours the
  albedo by hue (recolor / sheath_recolor on the sword_master_dark entry; copies in work/relics_tints): darklink_sword -
  blue-purple hilt -> black gunmetal, green grip wrap, gold and the warm-grey gem -> red, the cool-grey blade unchanged;
  darklink_sheath - blue body -> black, gold trim -> silver-white, brown strap -> near black. Corrupt / CorruptDeep NIFs
  and their DDS copied into "OoTBridge Relics Models". Not seen in game.
- User: "the scabbard parts look white instead of a steel/silver color": darklink_sheath trim now steel (0.36 + 0.34 x value, faint cool tint) instead of 0.62 + 0.38 x value. Redeployed.

## 2026-11-29 ~23:55 - Mirror Shield: polished mirror plate
- Rendered Relics of Hyrule's Mirror Shield of the Desert (work/renders/render_mirror_shield.py). User: "i feel like the
  metal part in the center should be shinier". export_relics_nifs.py shiny_mirror(): copies of OotMShield.nif /
  OotMShield2.nif (Relics of Hyrule's own mesh and logo kept) where the "Face" shape's EnvMap is Skyrim's
  textures\cubemaps\chrome_e.dds (was shinyglass_e), Env_Map_Scale 1.0 -> 1.6, Glossiness 100 -> 300, Spec 1.5 -> 2.5,
  and textures\oot\relics\mirrorshield\ copies of its colour map (x1.12 + 0.04) and env mask (x1.3 + 0.12). Frame and grip
  unchanged; collision kept. A first try (x1.3 colour, x1.6 mask, scale 2.0) read as a white panel. Copied into
  "OoTBridge Relics Models". Not seen in game.

## 2026-11-30 ~00:10 - The remake's Fairy Bow in Relics of Hyrule's Fairy Bows
- User: "can you also grab the fairy bow from oot?". Skyrim bows are rigged (Bow_MidBone, Lo/UpBone1-2, StringBone1-2;
  the string's middle weighted 0.5 / 0.5 to the string bones, its ends to the outer limb bones, read from Relics of
  Hyrule's FairyBow.nif; behaviour graph Weapons\Iron\IronBow.hkx). export_relics_nifs.py write_bow(): a new NIF with
  that rig copied exactly (bone tree and local transforms, skin-to-bone, global-to-skin) and its root extra data
  (BGED, INV, BSX 202, Prn "WeaponBow"), the remake's Weapon_Range_Bow mesh at its real size turned into the Skyrim bow
  frame (R_MODEL = plugin.cpp kBowMount inverted) and its own skin weights mapped bone for bone (Skl_Root -> MidBone,
  Bow_1/2_L/R -> Lo/UpBone1/2, String_1 tips -> Lo/UpBone2, String_2 middle -> StringBone1/2), "true-scale".
  FairyBow.nif and FairyBowEnhanced.nif. Render (work/renders/render_fairy_bow.py) with the string bones moved back:
  the string pulls into a clean V, beads following. Copied into "OoTBridge Relics Models". Not seen in game.

## 2026-11-29 ~22:15 - Detailed MiniMap: where the remake has its minimap, and the remake's look
- User: "the minimap mod i have is in the wrong location, can you place it where it would be on the screen in oot, could
  you also work on making the minimap more oot like".
- Why it was still top right: the 19:00 fix moved it only when DetailedMiniMap_User.ini had no Anchor, but the mod's
  menu writes every key into that file (Anchor=1 included), so the bridge always took it for the user's own choice.
- The remake's spot, from its own layout (Common.blarc MapMenu_00.buil, BFFH: string table of u64 offsets at 0x650,
  pane records of 0x44 bytes at the pointers in 0x320..0x650: rot xyz, scale xy, ?, trans xy z, ?, size w h):
  P_MiniMapFrame_00 at (+1536, -690) on the 3840x2160 canvas (centre origin, y up), 552 square; the map inside
  (N_VRS_00 / S_MapTex_00) 530. At 1080p: a 265 px map, 60 px from the right edge, 62 from the bottom. Square
  (MiniMapFlame_00 / MiniMapDungeonMask_00 are square), and like OoT's minimaps flat and north up.
- New tools/make_oot_minimap.py -> mod/textures/DetailedMiniMap/frames/OoT/{square,round}.dds (the remake's
  MiniMapFlame_00: white sketched edge + dark grainy vignette, laid on the mod's frame template: band 14..50 px of 512)
  and icons/OoT/*.dds (26: 14 remake map icons - Link's gold arrow for pointer / player, Treasure, ShopTreasure, Door,
  Boss skull for enemies, gold skull for bodies, ShopMedicine pot, fishing, magic bean, frog, the chevron for quests,
  the rupee for loot; the rest copied from the mod's Vanilla set so nothing falls back to its round Default badges).
  The carpenter heads all carry a "rescued" tick, so NPCs keep the plain icon. Wired into build_assets.py (sprites
  step; textures/DetailedMiniMap in INSTALL). Game-derived: stays out of git (whitelist).
- mod_compat.inl: MiniMapCorner replaced by MiniMapOoTLook=1 (MiniMapCorner=-1 still means leave it): writes the
  preset into DetailedMiniMap_User.ini ONCE, recorded in DetailedMiniMap_OoTBridge.txt ([OoTBridge] Look=1) so later
  menu changes stay: Anchor 3, OffsetX 60, OffsetY 62, MinimapSize 265, MinimapRound 0, MinimapCorner 6, tilt 90,
  NorthUp 1, Compass 0, ZoneName 0, DynamicZoom 0, Style 0 with the remake world map's colours (ground .52 .56 .27,
  buildings .80 .70 .48, roads .83 .72 .45, water .24 .38 .36, fog .086), FrameStyle / IconStyle OoT when installed.
- Applied by hand to the user's MO2 overwrite DetailedMiniMap_User.ini too (backup .before-ootlook) with the marker,
  so it shows at the next start instead of the one after. Textures copied into "OoT Bridge (test)". DLL built clean
  and deployed (83ca09b65457, backup .before-ootminimap; carries the other sessions' current source too). Deployed INI:
  MiniMapCorner -> MiniMapOoTLook. Not seen in game yet: whether OffsetX/Y measure to the map or to its frame, and how
  the grainy vignette reads over the map.

## 2026-11-30 ~00:25 - Song effects: Relics of Hyrule's or the bridge's, per song
- User: "remove the bridge side effect for the song of time, sarias song", then "disable the sun song and storm song
  effects on relics of hyrule too". relics_compat.inl: BridgeSongEffectsOff (default TimeSong, SariaSong) - ocarina.inl
  Effect skips the bridge's own effect (no age switch, no Clairvoyance) after casting Relics of Hyrule's song; the replay
  and banner stay. RelicsSongsOff (default SunSong, StormSong) - OnSong casts no Relics of Hyrule spell for them (the
  bridge's time-lapse and storm only). INI [Relics]. DLL 0a8746d2a623 deployed (backup .before-songsoff). Not tested in game.

- 2026-11-29: Stamina wheel off (user: "disable the custom stamina wheel as i downloaded a mod that already does that"). New
  [Combat] StaminaWheel (default 0, also in the Settings tab): off = no wheel, and Skyrim's stamina meter is no longer
  hidden by the HUD, so the other stamina mod owns it. Built and deployed to OoT Bridge (test) (old DLL/INI kept as
  *.before-staminaoff; the deployed INI only got the new line). Not run in game yet.
- ~22:40 User, after the mock-up (work/ui/minimap_on_hud.png): "looks good but i think the minimap should be on the
  lower left instead of the lower right". Preset v2 (kLookVersion 2, so a v1 install gets it once more): Anchor 2,
  OffsetX 60, OffsetY 112 - raised over the bridge's rupee counter (oot_hud.inl hud.rupee: box top ~980 px at 1080p,
  shown 2 s after a pickup). Applied by hand to the MO2 overwrite DetailedMiniMap_User.ini, marker Look=2. DLL rebuilt
  clean and deployed (4957f068cd78). Mock-up redrawn with a rupee counter: no overlap. Not seen in game.
- ~22:55 User: "fix border position". make_oot_minimap.py FRAME_OUTER 14 -> 0: the remake frame fills the whole 512
  texture, its white border on the very edge (at 14 px in, a strip of map showed outside it in the mock-up). Rebuilt;
  frames/OoT/{square,round}.dds copied into "OoT Bridge (test)". Mock-ups (work/ui/minimap_closeup.png,
  minimap_on_hud.png) redrawn. Link's arrow size unchanged. Not seen in game.

## 2026-11-29 ~23:30 - OoT's enemies on Relics of Hyrule's: the remake's models with their own clips; undead flags; Creature Motion kept
- User: "can you replace the custom enemies in relics of hyrule with their oot counterpart from the remake? feel free to
  use the oot animations if you can", then "let me see renders of these enemies too", "keep the creature motion mod i
  have installed for creatures that may need it" ("it lets floating enemies actually float and enable enemies to wall
  run, jump off walls ect") and "also make sure the correct enemy types have the undead flag".
- Route = Epona's: tools/export_enemy_nifs.py writes 21 remake enemies as skinned NIFs on their own skeletons
  (mod/meshes/oot/enemies, textures/oot/enemies; parallel BfresExport with a stop once the DAE is written - the
  exporter hung 10 min on the Dodongo), tinted variants (Fire/Ice/Thunder/Toxic Keese, White/Black Wolfos, White
  Skulltulas, six Tektite colours), fur cards tinted from *_HairColor_* (the Wolfos came out snow white without it).
  tools/bake_enemy_anims.py bakes every clip OoTBridgeEnemies.json names into SKSE\Plugins\OoTBridgeEnemy_<key>.bin
  ("OENM" v1); the remake's enemy clips are in place (Root never moves), so each walk / run loop's ground speed is
  measured from its planted feet (FK). The Gibdo uses the ReDead's clips, the Blue Tektite the Red's.
- mod/SKSE/Plugins/OoTBridgeEnemies.json (hand-written, tracked): enemies (roles idle / combat_idle / walk / run /
  alert / attack / hit / block / die, anchor bone for flyers, lift, rate, topple / vanish deaths, undead) and rules
  (race editor ID / skin mesh / whole-word name). Keese (Chaurus Flyer, anchored to its pelvis), Like Like, Lizalfos
  (Brute -> Dinolfos), Dodongo, ReDead, Gibdo, Skulltula (+Big x1.8), Gold Skulltula, Skulltula Hatchling -> Gohma larva,
  Stalfos / Staltroop, Stalchild, Wolfos, Bubble (Ice Wraith, anchored to IW Head), Moblin, Armos (Titan x3), Tektites,
  Iron Knuckle, Poe / Big Poe (Greater, Master). Left alone: Bokoblins, Darknuts, River Zoras, the Stal variants
  without an OoT counterpart, bosses, cows / cuccos.
- src/oot_enemies.inl: every high-process actor within OoTEnemyRange a rule matches gets its model on its 3D, its own
  geometry hidden each frame (nodes, AI, collision untouched), clips from what it does: dead -> die (held; Lizalfos /
  Dinolfos tip over, Keese / Bubble / Tektite / Poe / Stalfos / Stalchild / Armos vanish after), health drop -> hit
  (block when blocking), attack state rising -> attack (x rate), combat start -> alert, else idle / walk / run by real
  speed timed to the clip's ground speed. Crossfades 0.08-0.25 s.
- Creature Motion 1.5.0 (flight / crawl / burrow / leap, by skeleton: 24 fly, 22 crawl in this load order) keeps
  driving the actors; the model follows the actor (flight, floating, leaps, wall jumps) and, OoTEnemyFollowTilt=1, the
  swing of NPC Root's up axis past ~12 degrees plus its offset (wall / ceiling crawling). Its log names the tilt node:
  check it says NPC Root when a Skulltula climbs.
- Undead: Relics already flags its Stalfos / Stalchild / ReDead / Gibdo races, Hero's Shade and InvisibleRaceUndeadRoH
  Poes; ootenemies::ApplyUndead (kDataLoaded, OoTEnemyUndead=1) adds Skyrim.esm ActorTypeUndead 00013796 to NPC records
  of "undead" enemies that lack it: the Bubbles (BubbleRace) and the Poes on 00071E6A / InvisibleRaceGhostlyRoH / the
  Master Poe 046190CA. Keese, Wolfos, Lizalfos, Skulltulas, Tektites, Moblins, Armos, Iron Knuckles stay living.
- tools/render_enemy_preview.py: CPU-skinned renders posed from the bins the way the plugin does (work/renders/enemies:
  all.png, variants.png, <key>.png with idle / walk / attack / die). build_assets.py items step runs export + bake;
  INSTALL has meshes/oot/enemies + textures/oot/enemies.
- Built and deployed with Skyrim closed (DLL 18ab2531b391, backup .before-ootenemies; [Enemies] section added to the
  deployed INI before [MasterSword]; 35 NIFs, 185 DDS, 21 bins in "OoT Bridge (test)"). Not seen in game yet.
- ~23:10 User: "why does the minimap have a static type look around the edges with white dots everywhere?" -> "drop the
  specs". MiniMapFlame_00's RGB is grey noise with white specks over a smooth alpha fade; drawn as is, the specks read
  as TV static (the remake's layout material most likely tints them; its colours were not read). make_oot_minimap.py
  despeckle(): the near-opaque sketched border (alpha >= ~0.7..0.97 ramp) stays white, the fade becomes plain
  (0.086, 0.086, 0.086) with its alpha blurred 2 px. Rebuilt, frames copied into "OoT Bridge (test)", mock-ups redrawn.
- ~23:20 User: "also remove the vignetting". despeckle() -> border_only(): only the sketched white border is kept
  (alpha ramp 0.70..0.97 of MiniMapFlame_00), everything inside it transparent. Rebuilt, frames copied into "OoT Bridge
  (test)", mock-ups redrawn (the dark patch there is the mock's fog of war, Detailed MiniMap's own Fog=1).

## 2026-11-30 ~00:40 - Outfit Recognition Framework hears Link's look; NPCs' own remarks on Link (child Link above all)
- User: "ive added in outfit recognition framework, can you make it work with oot bridge and have them comment on links
  appearance, some comments about link being a child are important when playing as child link".
- ORF 1.2 (Nexus 163502, "Outfit Recognition Framework.esp", ESL, 34 KYWD ORF_*, 1811 INFO): its hello lines are
  conditioned on WornHasKeyword ORF_<x> run on PlayerRef (2053 of 2445 such conditions; the rest are the NPC's own
  clothes). It has ORF_FromOtherGame (60 lines, "You do know this is Skyrim, right?"), ORF_OutOfPlace, colours, Flimsy.
  None of the lines on those keywords sit behind ORFSuggestiveComments. Nothing about a child player.
- src/outfit_look.inl (new): at data load every ORF_ keyword (not ORF_Ignore) is collected and the WornHasKeyword and
  GetPCIsSex entries of Skyrim's SCRIPT_FUNCTION table get our condition functions (REL::safe_write of the
  conditionFunction pointer; the originals are called for everything else). While following: ORF keywords on the
  player = Link's look (INI [Outfit] OutfitKokiri / OutfitGoron / OutfitZora / OutfitChild), the hidden Skyrim armour's
  ORF keywords don't count (OutfitHideSkyrimGear), GetPCIsSex answers male (OutfitLinkIsMale). A self-test evaluates
  one Link keyword through a TESConditionItem the first time and logs whether Skyrim's conditions go through the hook.
- The bridge's own remarks: SKSE\Plugins\OoTBridgeRemarks\*.json (00_Link.json: 62 lines, 39 for child Link - parents,
  lost, too young for a sword, bedtime, inns, temples, guards, Skyrim's children asking to play - weighted 2-5; adult
  Link: Bosmer / ears, fairy, Goron / Zora tunic, iron / hover boots, Master Sword). Conditions on Link (age, tunic,
  boots, fairy, weapon drawn, Master Sword), the speaker (adult / child / guard, sex, race), location keyword, interior,
  night. An NPC within NpcRemarkRange, facing Link, with line of sight, not hostile / in combat / asleep / already
  speaking (SubtitleManager), rolls NpcRemarkChance once per approach; one line per NPC per NpcRemarkHours game hours,
  never the same line twice a session, NpcRemarkGap s between remarks, none while sneaking or while Navi comments.
  Shown in the remake's balloon over the NPC's head (navi_comments.inl's DrawComment split into DrawBalloon; darker
  fill, warm edge, the NPC's name on the first line), drawn in Navi's overlay slot. Files re-read when they change.
- Settings tab (World): "NPCs see Link's look", "NPC remarks on Link", "Remark chance".
- Built clean and deployed to "OoT Bridge (test)" with Skyrim closed (DLL 8f708c14857e, backups *.before-outfit; the
  deployed INI got only the [Outfit] section, before [Relics]; OoTBridgeRemarks\00_Link.json). Not seen in game yet:
  the log line "outfit: self-test ..." says whether ORF hears Link.

## 2026-11-30 ~01:00 - Relics of Hyrule: new Phantom Sword models (and a Goddess Sword draft, not deployed)
- User: "can you make a better version of the goddess sword to replace the one in relics of hyrule?", then "work on
  the phantom sword instead" (Goddess Sword stopped after several guard redesigns: "its fine"). Phantom Sword
  iterations: "a bit more realistic so a longer thinner blade and the scabbard needs to be completely reworked ...
  similar to the master sword overall" / "in terms of proportions" / "i mean the entire sword"; arms "not the same
  thickness throughout ... uneven"; "the blade should also be thinner"; "make the scabbard fit the blade"; "the blue
  designs on the blade they should be slightly embedded"; then "Deploy it".
- tools/make_hylian_swords.py (new): procedural swords, nothing game-derived (geometry from measured outlines,
  textures painted in numpy). Writes NIFs at Relics of Hyrule's paths, keeping the original's root name, BSXFlags,
  BSInvMarker, "Prn" and collision body (shape -> convex box round the new model); shaders copied from the original's
  shapes (environment-mapped, vanilla cubemaps), "OoTBridgeGear" = "true-scale"; scabbard shape named "Scb" (sheath
  files: "ScbLeft_*" under the original's ScbLeft node). --preview writes OBJ + PNG for tools/render_sword_preview.py
  (new: Blender 5.0 front / guard / three-quarter / blade close-up / sheathed renders); --deploy copies into
  "OoTBridge Relics Models".
- Phantom Sword (Phantom Hourglass's): design from the game model (Hyrule Warriors render measured on the wiki's
  image: collars, hourglass between two posts, arms rising into scroll curls, forked pommel) and the user's replica
  photo; proportions fitted slice by slice to the bridge's Master Sword NIF (guard 2..12.4, grip 2..-11, pommel
  -11..-15.5, blade 10..76.5 at half-width 3.0 / 3.2 base). Steel-blue blade, dark-blue inlay (centre line, keyhole
  and dots, V over the eye-and-crescent) set into a shallow groove in the normal map; arms one constant-width band
  with a matching curl; slim deep-blue scabbard fitted to the blade with gold piping, locket (enamel panel, emblem),
  band and chape (the game has no scabbard: own design). Written to PHPhantomSword / PHPhantomSwordHilt (gold
  hourglass), PHPhantomSwordLesser (empty glass hourglass), PHPhantomSwordBlade (blade + tang) and the two sheaths.
- Deployed to X:\MOSKYRIM\mods\OoTBridge Relics Models (meshes\weapons\hylian\Noble\*.nif - nothing was there
  before - and textures\oot\relics\phantom_*.dds, sword_glow_*.dds). Read back: all textures present. Not seen in
  game yet.
- Goddess Sword: built (work/relics_models, GoddessSword / GoddessSwordsheath / GoddessSwordStatic) but NOT deployed;
  the user wasn't happy with the guard. --only goddess --deploy would ship it.
- ~00:55 User: "can you make an extremely rare comment where someone recognizes link as the hero of time?" Remarks get
  two keys: "rare" (only considered in that share of remarks, rolled each time) and "once" (true, or a group name: one
  line of the group a session, by one NPC). 00_Link.json: four Hero of Time lines (plain, with Navi, with the Master
  Sword, and child Link with Navi - "he grew up in the blink of an eye"), rare 0.005, once "heroOfTime", weight 100 (so
  when the roll lets one in, it wins). Built clean, deployed (DLL 0bc5b060332c). Not seen in game.

## 2026-11-29 ~23:55 - OoT's enemies all over Skyrim; Wolfos for trolls; night Stalchildren; glowing eyes; elemental auras
- User: "it would be a waste to keep these contained to relics of hyrule areas, can you add them to other skyrim areas
  (they should be placed appropriately based on location) stalchilds can spawn at night and tunnel out of the ground
  like in oot", then "for wolfos specifically have a chance for them to replace troll spawn", "also make sure all the
  enemies that would have glowing eyes in oot have glowing eyes in skyrim" and "make stuff like flaming keese have the
  correct elemental effect applied around them".
- Relics of Hyrule already overrides some vanilla lists (Skulltulas in LCharFrostbiteSpider*, Wolfos / Tektites in the
  forest / snow predators, Stalchild + Stalfos in LCharSkeletonMeleeMixed, ReDead / Gibdo in a few SubCharDraugr lists).
  ootenemies::InjectLists (kDataLoaded, OoTEnemySpawns=1) adds the rest at runtime (TESLeveledList entries resized
  through the game allocator, kept sorted, no plugin overrides): OoTBridgeEnemies.json "spawns" - Keese of every
  element + Skulltula hatchlings -> LCharNuisance; Keese / Bubbles -> LCharDraugrCompanion; Keese / Like Like /
  Lizalfos -> LCharFalmerCompanion and LCharChaurus; Ice Keese -> the Frost companion lists; LCharLizalfos + Feral
  Moblin -> LCharAnimalMarshPredator; Moblin -> forest predators; Dodongo -> canyon / hills predators; Wolfos ->
  LCharWolf / plains predators; LCharTektiteCommon -> LCharMudcrab; Bubbles + LCharPoeRoH -> LCharSkeletonMeleeMixed;
  ReDead / Gibdo lists -> draugr melee lists; Iron Knuckle -> draugr boss lists; Armos -> Dwemer automaton / sphere,
  Armos Titan -> centurion lists.
- Trolls: "beside" entries put a Wolfos (White Wolfos for frost trolls) next to every EncTroll / EncTrollFrost entry in
  every leveled list of the load order; troll_swap (OoTEnemyTrollSwap=1) replaces 35% of directly placed trolls (fixed
  hash of the ref's form ID, so the same ones every time) with a Wolfos when their cell loads (troll disabled).
- Night (OoTEnemyNight=1): 19-6 h, exterior, no LocTypeCity/Town/Settlement/Habitation/Dwelling/OrcStronghold/
  MilitaryCamp/Farm/LumberMill/Castle/Inn/PlayerHouse in the location chain: every 5-12 s a Relics Stalchild is placed
  650-1300 units from Link on the ground (GroundBelow), AI off while the remake's Appear plays (starts fully under the
  ground; kTunnelRate 1.25), max 4, every 10th x1.6; 8% Poes (Appear). Dawn / town: the ones not fighting play
  Disappear and are deleted; corpses deleted after 60 s; left-behind ones (6000 u, interiors) deleted. Leftovers after
  a load (FF refs of those bases) are adopted.
- Glowing eyes: export_enemy_nifs.py reads each model's materials (MatDump: ns_enable_emission + _ec*/_em* samplers;
  file names where MatDump crashes - Tektites) and writes eye glow maps (<key>_<mat>_g.dds; Emc colour maps as they are
  plus the Enemy_Eye_Light highlight, Emm masks x the eye albedo, Keese / Poes yellow) on Skyrim's Glow shader (SLSF2
  glow map, own emit x1.2): Keese, Lizalfos, Dinolfos, Dodongo, Gibdo (glint), Skulltulas, Stalfos, Stalchild, Wolfos,
  Bubble, Moblin, Armos, Gohma larva, Poes, Tektites. The ReDead, Iron Knuckle and Like Like have none in the remake.
- Elemental auras: rules carry "fx" (fire / ice / thunder / toxic: the four Keese, Nameless Red / Blue / Green Bubbles);
  StartFx applies Skyrim's cloak hand-effect art (036342 / 042854 / 05B1BD / PoisonCloak01 1046CD) on the OoT model's
  Skl_Root and an effect shader (EnchFire 04E810 / EnchFrost 04FA1D / EnchShock 059EDA / AlchArmorPoison 10BEAD) on the
  actor; finished on death / detach. (Relics' own AbFX* abilities show nothing over the OoT model: script-driven or on
  the hidden body.)
- Built and deployed (DLL b266c179eea3, backup .before-enemyspawns; JSON, NIFs with glow, 21 glow DDS, rebaked
  stalchild / poe bins; INI keys OoTEnemySpawns / TrollSwap / Night added to the deployed INI). Not seen in game.
- ~23:40 Second test (user: "still not working, link just stands still temporarily and nothing happens"). FreeClimb's
  Diagnostics log (Data\SKSE\FreeClimb.log): attachmentsSinceLoad=0 all session - it never attached; its only climb lines
  are "pre-climb-baseline" shape witnesses at load. The bridge's "on the wall" events were controller gravity reading 0
  for 0.27-0.30 s at a time while Link simply ran (cause unknown, not FreeClimb) - each paused follow: the stand-still.
  The handover's Skyrim Jump DID lift the player (no ActionJump fallback needed) at a tree, and FreeClimb ignored it:
  it reads its entry from XInput / GetAsyncKeyState itself, so nothing pressed inside Skyrim starts it.
  Now: gravity alone counts only after 0.45 s at 0 (0.1 s while a handover waits); FreeClimb's "Character rig attached"
  log line counts at once ("Pose release:" ends it). The handover no longer presses a jump: Link stops at the wall,
  Skyrim takes the pad (OoT's input held, so Y / LB don't use OoT items), a HUD line "Climb: Y (or LB+Y)", and the
  player's own press (Skyrim's Jump -> JumpToAttach, or FreeClimb's chord) grabs; stick pulled back / hard sideways ends
  it at once (2 s cooldown); FreeClimbCatchSeconds 2.5 (was 1.5). The hookshot hold no longer presses a jump either
  (its HUD line already asks for the chord). PressJump removed. Built clean, deployed (backup .before-climbpress).

## 2026-11-29 ~23:40 - Animated Interactions removed by the user
- User: "i had to remove animated interactions because it is not compatible with the latest skyrim version" (MO2:
  "-Animated Interactions"). animated_interactions.inl needs nothing: without AnimatedInteractions.dll, RepairAtLoad
  returns at once (g_ai.loaded false), Usable() is false so follow's A activates the old way, and Link's own door push
  / chest opening (OoTDoorClip / OoTChestClip) never depended on it. The 23:22 run (first without it) logged no
  "animated interactions:" lines, as expected.
- Same run: Skyrim crashed at 23:32:23 - access violation reading 0x1F8 at SkyrimSE.exe+0x7964F2 (thread 95032), Link
  standing still, about a minute after the last menu. The frames are all SkyrimSE.exe / skse64; the bridge's +0xAF38D,
  +0xE746A, +0x178B94 were only found on the stack. Not investigated yet.
- ~23:40 User: "the new minimap stuff didnt apply" - in game (23:22 start) the minimap moved to the lower left but kept
  its old look. On disk all was right: _User.ini has Style 0 / FrameStyle OoT / IconStyle OoT / MinimapRound 0, the
  OoT textures in "OoT Bridge (test)", the bridge saw its marker. The one difference from Detailed MiniMap's own frames
  and icons: mine had no mips (flags 0x100F, caps 0x1000) where its own carry the full chain (flags 0x2100F, mips 10 /
  8, caps 0x401008); its loader (frames from Data\Textures\DetailedMiniMap\frames\<style>\<shape>.dds, icons "did not
  load" -> its defaults) most likely refused them. make_oot_minimap.py now writes the full mip chain (alpha-weighted
  halving): headers and sizes byte-identical to its own (1398228 / 87508). Re-installed. Its log stays empty
  (DebugLog=0), so the cause is not confirmed from a log. If it still shows Leather / Vanilla: check whether "OoT" is in
  its menu's frame list (folder enumeration through MO2's VFS) and turn DebugLog on once.
- Same log: a crash at 23:32:23 (access violation in SkyrimSE.exe+0x7964F2, bridge addresses on the stack) right after
  the HUD's RT item flipped none <-> Item_DekuStick several times. Not minimap-related; offered as its own task.

## 2026-11-29 ~23:45 - Follow mode on by default at launch; a Settings tab switch for it
- User: "can you make it so follow mode is enable by default on launch, also add a setting in the menu to disable
  this".
- plugin.cpp: g_settings.followOnLaunch (INI [Follow] FollowOnLaunch=1, default on). At the launch's first
  kPostLoadGame / kNewGame, follow is armed (g_followOnLaunchArmed; once a launch, g_followOnLaunchDone) and FollowTick
  turns g_followWanted on as soon as OoT's Link is there (g_guestAlive + kLinkFound, player 3D loaded, alive), with the
  usual "OoT Bridge: following Link" message. Not straight at load: follow wanted while Longshot isn't running would
  hand OoT a pad nobody reads (UpdateBackgroundBlock gives OoT the pad on g_followWanted alone). The hotkey before then
  cancels it; later loads in the same launch keep whatever the player chose. Log: "follow at launch: ...",
  "follow requested at launch".
- settings_tab.inl: "Follow mode at launch" first in Follow and camera. Both INIs (repo + deployed) got the key and its
  comment after FluidMotionPlayer.
- ~00:10 First in-game test (load slot 0F): table loaded, 60 list entries added (0 missing), 16 NPC records marked
  undead, troll swap and night spawner up; two night Stalchildren tunnelled out, were locked on, hit and killed. Then a
  CRASH 60 s after the first kill (SkyrimSE+0x7964F2; LookupByID / GetWorldspace / cell on the stack): the corpse
  cleanup deleted the actor from inside the player update, and the 2 s leftover scan could adopt it again. Remove() now
  runs Disable + SetDelete from SKSE's task queue, removed IDs are never adopted or touched, cell-less actors dropped.
- User: "when defeated the model just lays there can you make the dead model for them a pile of bones". Two causes: a
  corpse leaves the high process list, which took the OoT model off and showed Relics' own skeleton lying there (now
  every actor wearing a model keeps being processed while loaded, any list); and the death itself. die_opts "pile"
  (Stalchild, Stalfos - OoT's Stalfos collapses too): after the death clip every joint drops over 0.45 s into a heap
  round the feet (fixed scatter per actor), each rigid bone piece laid with its long axis flat and its centre on its
  spot (export_enemy_nifs.py pile_axes -> SKSE\Plugins\OoTBridgeEnemyAxes_<key>.json, PCA of the vertices skinned to the
  joint; a plain random flat turn stood the Stalfos' sword on end), the skull upright on top. Night corpses stay 90 s.
  Preview work/renders/enemies/bone_pile.png. Deployed (DLL 71b5bfa77fbd, backup .before-bonepile).
- Built clean; deployed (Skyrim closed): DLL 71b5bfa77fbd (backup .before-followlaunch). Not tested in game.

## 2026-11-29 ~23:45 - Stalchild corpse-removal crash: delete only after the disable has happened
- User: "skyrim just crashed". OoTBridgeSkyrim.log 23:32:23.609: access violation reading 0x1F8 at SkyrimSE.exe+0x7964F2,
  the same address as the earlier corpse-cleanup crash, about 60 s after the first Stalchild kill (23:31:23). The move to
  SKSE's task queue did not fix it: the stack is SKSE's task hook (skse64+0x1990C) -> the game's task dispatcher (ids
  36891 -> 36991) -> TESObjectREFR::Disable (19801, the one after Enable = 19800) -> 38065 -> 41702.
- Cause (disassembly, address library versionlib-1-7-104-0.bin is format 5: 96-byte header + dense u32 id->offset
  array): an Actor's virtual Disable only queues a game task. Remove() called SetDelete(true) right after it, so the
  delete went first. The queued disable then frees the AIProcess (+0xF8), drops the movement controller (+0x150) and
  builds a new one (0x1D0 bytes). Its constructor stores LookupByID(formID) (14617) at +0x1B8. That was null for the
  deleted actor, and 41702 read [null+0x1F8].
- Fix (oot_enemies.inl): Remove() queues Disable only. PendingDeletes() (every frame from Frame) queues SetDelete(true)
  once the handle reads IsDisabled() and 1 s has passed (gives up after 10 s, disable only). Remove() now logs
  "oot enemies: removing ..." because corpses should stay 90 s and both crashes came at about 60 s. Not explained yet.
- Built clean; deployed (Skyrim closed): DLL 700bc4d00866 (backup .before-deletefix). Not tested in game.
- User: "after all these new enemies are defeated the should disappear in a cloud of smoke like they do in oot after a
  few seconds". Puff (OoTEnemyPuff=1, JSON "puff": after 2.5 s, explosion Skyrim.esm FXdustDropMedExplosion 01A13B):
  2.5 s past the death clip (+0.45 s bone pile) the model is culled, a task places the smoke burst and drops the corpse's
  playable items on the ground, then Remove() (spawned FF refs: disable, delete after the disable - the other session's
  fix for the second crash) or a plain disable (placed refs, quests safe). Not for bodies met already dead or commanded
  actors. Deployed (backup .before-puff).

## 2026-11-29 ~23:58 - Quick select closing itself
- User: "game no longer pausing when using the quick menu so its stopping me from selecting the item i want". The 23:45 and
  23:48 logs: every RB open was followed 0.01-0.9 s later by "quick select: closed (item data gone)" - one frame where
  Snapshot() met the reader mid-write closed it (the reader rewrites the items block often now, with the counts ledger).
  item_menu.inl Tick keeps the last good copy for up to 1.5 s when a frame can't read it (both the quick select and the
  grid). Log: "item menu: item data unreadable this frame; the last copy stands in" (once per 5 s).
- Built and deployed with Skyrim closed; backup .before-quickgap. Not tested in game.
- ~23:55 Now applied in game (the mips were it). User's screenshot (2000x1125): "the white boarder is bigger than the
  actual map, there is also two player arrows in opposite directions on the map, also the map overall is a little big
  and should be lower on the screen and more to the left". Measured: Detailed MiniMap draws the frame texture 1.25x
  the map (border 344 px around a 275 px map = 330 / 264 at 1080p), so the map edge is 51.2 px into the 512 texture.
  - make_oot_minimap.py: FRAME_OUTER = 43 (MAP_EDGE 51.2 less the remake's 11/552 overhang): border at 43..48 px, just
    outside the map as in the remake. player.dds blank: the mod draws it under the turning pointer, and as the same
    arrow it showed a second one, reversed; the pointer stays Link's arrow (if it turns out backwards, flip it).
  - Preset v3 (kLookVersion 3): MinimapSize 225, OffsetX 30, OffsetY 62 (the remake's bottom gap). The rupee counter
    moved beside it: make_oot_menu.py hud.rupee x 0.06 -> 0.272, y 0.93 -> 0.92 (bottom-aligned with the map), also
    patched in OoTBridgeMenuUI.txt (repo + deployed) without rerunning make_oot_menu.py.
  - Applied to the MO2 overwrite DetailedMiniMap_User.ini (backup .before-v3), marker Look=3; textures re-installed;
    DLL built clean and deployed (72399739d5ac). Mock-up (frame 1.25x the map) redrawn. Not seen in game.
- ~23:58 Third test (user: "it still didnt work"). 4 handovers at rock faces (STAT 0005CDCD / 000CBAB3, Terrain layer)
  and one tree; during #2 the user pressed Y six times (pad 0x8000 "Jump"), never LB (0x0100): FreeClimb wrote nothing
  (its pad entry is the chord LB+Y; Y alone only works through a real Skyrim jump, JumpToAttach). And the player slid
  down the rock's base meanwhile (z 12013 -> 11927 over 2.4 s): Skyrim refuses Jump while sliding, so no jump either.
  FreeClimb's only entry diagnostic this session (23:50:24, near-stop at a road ramp, keyboard W): attachmentsSinceLoad=0,
  device=gamepad chord=LB+Y entry=false. Its log also says "AE builds have not been tested in-game" (1.7.104 here).
  Prompt now "Climb: LB+Y (hold LB, then press Y)" (hookshot too); INI text likewise. Built, deployed (.before-lbprompt).
  Not yet known whether FreeClimb climbs at all on this runtime: needs one try with follow off.

## 2026-11-30 ~00:50 - Navi's hints and comments for Relics of Hyrule
- User: "did you add in navi comments and hints for relics of hyrule?" - "Yes, add them". New
  mod/SKSE/Plugins/OoTBridgeNaviHints/40_RelicsOfHyrule.json: 77 hints (99 pages) and 33 comments. Sources read from
  RelicsofHyruleDragonborn.esp: its LCTN records (temples, Kakariko, Lorule, Ruptured Towers and its rooms, Triforce
  Shrine, goddess shrines, Archive, Spider House, Kinolangdanzel, Itnamzand, Kamdelimar, Vetrianaav, the God passages,
  Sea of Ghosts isles, 11 Secret Grottos, the Minish places), its books ("Relic Locations" 1-17 -> hints on 26 vanilla /
  Dragonborn dungeons where its relics are; Shards of Courage, Fragments of Emotion, Relic Song, Lost Art of the Ocarina,
  Great Fairy's Plea, Note on the Goron Forge, Island Ledger, Vigil Orders), its changelog and
  SongofTimeActivateScript (which places have a Block of Time). Comments: entering its places; lockOn / kill for its
  races (by race editor ID - several carry vanilla names, e.g. TrollRaceMoblinRoH "Troll" - plus the unique names).
- navi_hints.inl: a file-level "requires" (a plugin or a list) skips the whole file when the plugin isn't loaded.
  tools/check_navi_hints.py: --plugin-dir, "requires" checked; docs/NAVI.md updated. Lint: 429 hints, 0 problems.
- The JSON is deployed (hot-reloaded, Skyrim was running). The DLL with "requires" is built but NOT deployed yet:
  Skyrim was running. Not tested in game.

## 2026-11-30 ~00:20 - Poes float and look like ghosts; the actors' own visual effects carried onto the OoT models
- Second test: night Stalchildren tunnelled out, piled and puffed, removal disable-first, no crash (user: "worked
  fine"). User: "i did fight a poe i noticed the poe stayed close to the ground, with the mod i mentioned previously the
  poe should be able to float in the air, im also noticing the enemies dont have their visual effects applied, like
  the poe should have a purple glow and be somewhat transparent but its not in game".
- Relics' Poes are a cloak + lantern on InvisibleRaceUndeadRoH (human skeleton) with Invisibility (InvisFXShader,
  InvisFXBody01 art), Dawnguard's DLC1AbKeeperWispCloak and resist / waterwalking abilities. Creature Motion only flies
  creature skeletons it knows, so: "hover" / "bob" (poe 0.9 m, Big Poe 0.7 m, 0.1 m bob) raise the model while alive,
  easing down to the ground on death.
- Effects: GatherFx (once a frame, ProcessLists magic temp effects by target) -> CarryFx re-applies every effect shader
  running on the actor (ApplyEffectShader, for what is left of its lifetime; once per shader; our fx shader skipped)
  after the model is attached, so it covers the model; finished with StopFx (death / detach). HideActor leaves effect art
  (ModelReferenceEffect artObject3D) visible except skinned geometry (body-shaped art such as InvisFXBody01).
- export_enemy_nifs.py "ghost" (poe, poe_big): every shape alpha-blended, material alpha 0.6, purple own-emit (0.62,
  0.36, 1.0) x0.45, two-sided; eyes keep their glow map.
- Built and deployed (backup .before-carryfx). Not seen in game.

## 2026-11-30 ~00:20 - Item data reads, quick select pause/flicker, fall damage, pose smoothing, pickups in the ground
- Root of several reports (child slingshot/boomerang aim "doesnt put it in the right postion and the custom camera for
  aiming isnt activating", quick select flicker): the reader's items publish called _boots/_tunics/_slot_cap (pipe
  reads of OoT) between its seq increments, so the block read as mid-write most of each publish. The 00:05 log: "hud: RT
  item none" / "Weapon_Range_SlingShot" alternating every ~0.4 s, the aim view dropping with it. tools/ootbridge_reader.py
  now computes them before the write opens (restart the reader). itemmenu::Snapshot also falls back to the last good copy
  (< 1.5 s, under a lock: menu_ui reads on the render thread and skipped drawing on a failed read - the flicker); the
  Tick-level fallback of 2026-11-29 removed. Log: "N reads met the reader mid-write in the last 30 s".
- "the game isnt actually pausing": the bridge menus set Main::freezeTime, which doesn't pause the world. Now one count
  on UI::numPausesGame (Skyrim's menu pause); g_bridgePauseHeld keeps that pause from reading as "a Skyrim menu"
  (loaded / host.inGame stay true).
- "link doesnt take fall damage": FallDamage at both follow-fall landings (not into water): Skyrim's GMSTs
  fJumpFallHeightMin / Mult / Exponent, ((h - min) x mult) ^ exp, h capped by the impact speed (v^2/2g, gliding lands
  soft). Log: "fall: N damage".
- "link seems to be displaying at a lower framerate than what is skyrim is actually playing at": OoT runs at the user's
  Longshot cap (60, reader log "frame_rate_cap 0"); each new pose was shown as it came. BlendLivePose reaches each new
  pose over the gap that brought it (quaternion nlerp, positions/scales lerped); gaps over 0.1 s or a new joint count
  snap. Torn pose reads now show the blend instead of the half-copied pose.
- "pickups sometimes fall through the bottom of map": a pickup's rest height was its spawn point's z; now the first
  surface down from 120 u above it (RestGroundZ, actors passed).
- Built and deployed with Skyrim closed: DLL 7bd48076d03b; backup .before-pauseblend. Not tested in game.
- 2026-11-30 ~00:10 User's screenshot: "the minimap is still a little high and not far enough to the left", then a red
  box flush in the lower-left corner, ~200 px tall on their 2000x1125 screen: "the red square is where i want it".
  Measured the v3 result: border 54 px from the left, 86 from the bottom, 232 px box at 1080p - so the offsets are
  measured to the FRAME texture's box (1.25x the map), the border 0.084 of it further in (30 + 23.6 = 53.6). Preset v4:
  MinimapSize 184 (border box ~190), OffsetX / OffsetY -11 (border ~8 px from both edges; if the mod clamps negatives
  to 0 it stops at ~19 px). Rupee counter to x 0.216, y 0.97 (beside it, bottom-aligned). Applied to the MO2 overwrite
  _User.ini (backup .before-v4), marker Look=4. The first build hit C1041 (another session building at once); rebuilt
  clean after it finished, deployed (e9f9deb6a94c). Mock-up redrawn. Not seen in game.
- 2026-11-30 ~00:20 Fourth test: it climbed with follow on (user: "i actually managed to trigger it with follow mode on,
  the issue that LB pauses oot because its used for the weapon menu, i also noticed during the climbing animation link
  was clipping into the cliff"; then "can you rebind freeclimb to something else"). FreeClimb log 00:07:16: Entry input
  begin device=gamepad chord=LB+Y gate 'ready for entry validation' -> Motion 0->8->2->1->2->42 -> "Released: top-out
  complete"; it took the player during normal follow (the chord pressed on the run, before any handover), so OoT saw LB
  too (the reader's exclusive input hold only runs during a handover). Its motions are pack slot NUMBERS (1 hang, 2 up,
  3 down, 4 left, 5 right, 8 reach, 9-11 hops, 15 drop, 16 jumpCatch, 18 dropBack, 19 ledgeCatch, 20-26/34-36 run*,
  27-29 kick*, 37 backFlipOut, 39-41 contextHop*, 42 contextMantle): freeclimb_pose.inl SlotName maps them (42 had shown
  Move_Fast_U, now Up_Ed). Clipping: "wall 65 u, model +48 u toward it" - one chest-height ray met the cliff where it
  leans back; now the nearest of knee / chest / head rays, and the model moves at most 12 u toward the wall (60 away).
  FreeClimbAutoGrab=1 (new): during a handover (and the hookshot hold) the bridge presses FreeClimb's keyboard chord
  ([Controls] Entry, W+A+D+Space, parsed to scan codes) with SendInput while Skyrim is foreground - the keys but the
  last at 0.15 s, the last at 0.25 s, all up at 0.6 s, a second try from 1.3 s; released on catch / End. FreeClimb reads
  the keyboard with GetAsyncKeyState; no pad button, so OoT sees nothing. HUD "Climbing..." / "Hookshot: grabbing the
  wall...". Fixed: End cleared caught before the hook result was taken (a hook catch read as a miss).
  FreeClimb.ini [Gamepad] Entry=LB+Y -> LS (user's pick; backup .before-lsentry); Diagnostics=1 kept for now (the motion
  lines the pose reads only come with it). Built clean, deployed (backup .before-autograb). Not tested in game.
- ~00:50 Fifth test: the auto-grab works - 00:44:29 FreeClimb "Entry input: phase=begin device=keyboard chord=W+A+D+Space
  gate='ready for entry validation'", Motion 0 -> 16 (jumpCatch) -> 1 (hang), the bridge "caught the wall 1.52 s after
  the handover" on the chord's 2nd try. User: "pressing L3 again doesnt deactivate climb it should" - FreeClimb answered
  L3 on the wall with gate 'already attached' (Entry only starts; Drop=B lets go). FreeClimb.ini [Gamepad] Drop=B -> LS
  (backup .before-lsdrop), so L3 grabs off the wall and lets go on it. Also: auto-grabs #2 / #3 had been ended by the
  bridge itself - the chord's A + D read as the stick hard sideways ("the stick turned away from the wall" 0.5 s in);
  the stick-away check now skips while the chord keys are down and 0.3 s after (chordUpAt). Built, deployed
  (.before-lsdrop). Not tested in game: whether FreeClimb takes the same button for Entry and Drop.

## 2026-11-30 - Navi's light only round her
- User: "the light source around navi is too big can you make the light source around her only".
- Her point light (NaviLightFrame) reached NaviLightRadius 220 units (~3 m) and swelled +40% with her flicker, so it lit
  the area round Link. Default + repo/deployed INI NaviLightRadius 220 -> 40 (~0.6 m; indoors x0.75 = 30), flicker swell
  0.4 -> 0.15. Strength, colour and her glow sprites (navi.nif) unchanged.
- Deployed (Skyrim closed): DLL B5432655 (.before-navismalllight; DLL+PDB in work/crash_builds), INI
  (.before-navismalllight). Not tested in game.

## 2026-11-30 ~00:55 - Child aim pose (torso), boomerang aim shake, aim camera check
- User: "the young link aiming stuff from last time is still not fixed". The 00:39 log: the RT item no longer
  flickers and the aim view stays on from RT down to release, so the reader fix held; the pose fault was mine: the
  standing-legs overlay of 2026-11-29 (ChildAimStandOverlay) also replaced Spine_1, which the remake's aim clips turn
  26 deg (Boomerang_Charge) / 53 deg (Sling_Attack_Charge) to point the arms - so they aimed off to the side. Skl_Root's
  branches are Spine_1 (torso) and Waist (legs): swim::LowerBodyBone now covers Skl_Root (height), Waist and the legs only.
- Child_Boomerang_Charge's clavicle tracks dropped as the slingshot clips' are (the arm probe: Clavicle_R 12-26 deg of
  travel per 0.5 s, net ~0, while the stream stood still).
- Aim camera: logs once per aim, 0.4 s in: Skyrim's camera state, how often the third-person hook moved it, how far
  the drawn camera is from the aim spot ("aim camera: in place? ...") - the log says "on" while the user sees none.
- Built and deployed with Skyrim closed: DLL 59f48d026fd0; backup .before-childaim2. Not tested in game.

## 2026-11-30 ~01:30 - Voiced NPC remarks: xVASynth's Skyrim voices, spoken through Skyrim's own dialogue
- User: "is there any way to make these comments voiced?" -> not TTS, "skyrims actual voices" -> "i want it to be my
  custom voicelines" -> "xVASynth Skyrim voices". (A catalog of Skyrim's 43,755 voiced lines - text + voice types, from
  Interface.bsa's ILSTRINGS and Voices_en0.bsa - was made first, work/voices/catalog.tsv, not committed; vanilla lines
  only fit thinly: "milk drinker ... go home to your mother" has 4 voice types, nothing about fairies.)
- tools/make_remark_voices.py: `export` writes work/remark_voices/xvasynth_batch.csv (game_id skyrim, voice_id
  sk_<voicetype>, out_path wav/<voicetype>/<id>.wav; 1551 rows for 40 voice types from the remarks' speaker / sex / race;
  beast races only for their own lines). `build [--install <mod>]` takes the clips that exist (.fuz, or .wav + .lip;
  missing .lip made by the CK's Tools\LipGen\LipGenerator.exe from wav + text - tested), writes OoTBridgeRemarks.esp
  (light; quest OoTBridgeRemarks 0x800 flags 0x11 like ORF's, per voiced remark a CUST topic + one INFO with the text and
  GetIsVoiceType (426) OR-ed for the voice types with a clip), Sound\Voice\OoTBridgeRemarks.esp\<VoiceType>\
  OoTBridgeR_OoTRemarkNNNN_<info>_1.* (quest 10 / topic 15 chars, as ORF's files), Scripts\OoTBridgeRemarkSay.pex
  (mod/scripts/source/OoTBridgeRemarkSay.psc, CK's PapyrusCompiler against Data\Scripts.zip's sources - compiled OK) and
  SKSE\Plugins\OoTBridgeRemarkVoices.json (id -> topic, voice types, clip seconds).
- src/outfit_look.inl: the map is read with the remarks (re-read when it changes); a remark is voiced for an NPC when
  its topic's INFO conditions pass for them (their voice type has a clip). Voiced lines weigh NpcRemarkVoicedWeight x
  more (NpcRemarkVoicedOnly=1: nothing else); the NPC speaks via DispatchStaticCall OoTBridgeRemarkSay.Speak ->
  ObjectReference.Say (Skyrim's voice, lip sync, head tracking); the balloon stays up for the clip's length. The quest is
  started if it isn't running. Log: "outfit remarks: ... (voiced)" / "(text only)".
- Built clean, DLL deployed (3ede18ee997c), INI keys added to the deployed INI. No clips exist yet (xVASynth not
  installed), so nothing voiced has been heard in game.

## 2026-11-30 - Zelda audio overhaul: the remake's UI sounds, Zelda music on Skyrim's music types

User: "can you work on a zelda based music/sound/ui sound overhaul for skyrim", "feel free to use actual music tracks
from OOT", then their BotW / TotK soundtrack downloads (.m4a / .opus) with "try and place the tracks appropriately".

- `tools/make_oot_audio.py` writes `mod/OoTBridgeAudio.esp` (ESL, master Skyrim.esm, from the user's own Skyrim.esm):
  42 SNDR overrides (UI sounds -> `sound/oot/ui/*.wav`, the remake's `SE_Sys_*` / `SE_UI_*` streams, brought to a
  -2 dBFS peak: the remake mixes them ~-18 dBFS), 31 MUSC overrides (flags / priority / fade kept, TNAM replaced) and
  one MUST per track + condition. Conditions: day = GetCurrentTime (func 18) >= 6 AND < 19, night = >= 19 OR < 6;
  normal / boss = the CTDA copied from MUSCombat01 (0x34186) / MUSCombatBoss01 (0x3418B). Silence = Skyrim's
  `_MUSExploreSILENT30TypeSpacer` (0xC7027). Music ANAM is `Data\Music\oot\<track>.wav` while the file is .xwm: the
  same as Skyrim.esm (its records say .wav, `Skyrim - Sounds.bsa` holds mus_*.xwm).
- `tools/oot_music.py`: the sources, the renderer and `MUSIC_MAP` (which track plays where). The remake's BGM table
  `romfs/Sound/Bgm/bgm.Product.111.byml.zs` is a **big-endian** BYML v7 (byml5.py reads LE only; parsed inline): per
  BGM a node graph (Start / Asset / Switch / Random / Fork / Wait / WriteProperty). Segmented pieces (Kakariko, Market,
  Kokiri, Gerudo, Hyrule Field's BGM_SEQ_FIELDRA0-11) chain by each Asset node's `Duration` (seconds or beats at
  BgmDefaultTempo), the segment's tail overlapping the next. BWAV loop points: channel info +0x3C loop end, +0x40
  loop start (0xFFFFFFFF end = no loop). A looping stream with no outgoing transition loops until the BGM stops (the
  dungeon pad, the Ice Cavern base): without that the layered dungeon went silent at 130 s.
- Downloads decoded with ffmpeg (MediaHuman Audio Converter's copy here), everything levelled to -20 dBFS RMS over
  the loud parts (peak <= -0.5 dBFS), encoded by the Creation Kit's `Tools\Audio\xwmaencode.exe -b 192000`. 127
  tracks, 607 MB, ~4 min to build on 11 workers; a manifest skips unchanged tracks. ootr_paths.json keys
  `music_botw`, `music_totk`, `ffmpeg` (build_assets `--music-botw` / `--music-totk` / `--ffmpeg`).
- `src/ui_sounds.inl`: the bridge's own windows had no sounds. It watches the item menu / quick select / Thu'um /
  Settings / dialogue state each frame (no edits to those files) and plays `OoTBridgeUISounds.txt`'s clips 2D through
  BSAudioManager on Skyrim's 2D output model (0xB75FB); OoT's low-health beep at LifeMeter_IsCritical's thresholds.
  INI `[Sounds]`.
- No other active plugin in the profile overrides these MUSC / SNDR records (scanned). The user confirmed the music
  plays in game (2026-11-30); the UI sounds and the low-health beep not reported on yet.

## 2026-11-30 ~01:30 - Map tab: Skyrim's maps in the remake's tapestry style
- User: "can you resdesign skyrims map in OOT style and add it to a menu tab in our custom back menu?" (+ screenshots of
  the remake's world map: the tapestry in a soft cloud frame, compass rose, Navi for Link, Move/Zoom/Current
  Location/Back; zoomed in, names on scroll banners), "zooming in should give us more info like town locations like
  in oot", "dont forget solestheim and the other DLC areas it should also swap to those maps when it needs to".
- New tools/make_skyrim_map.py (build_assets weapons step; needs --skyrim-data): per worldspace (Tamriel, Blackreach,
  DLC01FalmerValley, DLC01SoulCairn, DLC2SolstheimWorld) reads LAND heights (VHGT), water (CELL XCLW; FLT_MAX = the
  world's DNAM water), base textures (BTXT -> LTEX editor ids -> biomes), road chunk REFRs (STAT "*RoadChunk*", joined
  to neighbours < 3000 units), map markers (REFR of 0x10 with XMRK: TNAM 3 city, 2 town as the ESM stores them), form
  ids resolved through each plugin's masters. Renders on the remake map's own parchment margin, the remake's palette,
  soft north-west light + slope hatching, inked shores, wave strokes, pines / round trees, inked peaks at summits
  (local maxima, never on woods, glyphs scaled for small worlds), little red-roofed towns. Tamriel cropped to cells
  -50..58 x -34..47 (the WRLD MNAM is the map camera's), Solstheim framed round its markers (its worldspace also holds
  Skyrim's coast), Soul Cairn without water and tinted. Out: textures\oot\ui\map_<name>.dds, OoTBridgeMap.txt.
- New src/map_ui.inl: the tab (Map | Equipment | Items | Shouts | Powers | Settings; settings_tab.inl's frame call
  moved to 5): the player's worldspace's map (a worldspace with PNAM use-map-data shows its parent's: the walled
  cities), indoors the last outdoor place; LS pans, RS zooms (1-6x), X centres on Link; discovered markers
  (ExtraMapMarker kVisible, the game's names) as the remake's door icon, and from 1.8x every name on the remake's scroll
  banner (towns already from 1.25x); Navi + the facing arrow; the cloud frame (make_oot_menu.py "map clouds"), the
  compass rose; the menu header over it (menu_ui.inl DrawFrame split into DrawHeader).
- Built clean; deployed with Skyrim closed: DLL, menu.dds, menu_icons.dds, OoTBridgeMenuUI/Text.txt, OoTBridgeMap.txt,
  map_*.dds (backups *.before-maptab). NOT seen in game yet.

## 2026-11-30 ~01:50 - Crash on a boomerang throw (enemy effects)
- User: "skyrim crashed as soon as i threw my boomerang". 01:40:10 log: access violation writing 0x9 at
  OoTBridgeSkyrim.dll+0x1884D0; symbolized against the deployed build c85eb1c9a3fb (another session's 01:27 deploy,
  now archived in work/crash_builds): ootenemies::CarryFx (oot_enemies.inl:489-490) storing ApplyEffectShader's result
  in a NiPointer - the engine returned 0x1, the ref count increment wrote to 0x9. oot_enemies.inl: RealFx() treats any
  value under 0x10000 as no effect, at CarryFx and both StartFx calls (ApplyArtObject too).
- Built and deployed with Skyrim closed: DLL b839055c75ab; backup .before-fxguard. Not tested in game.
- ~02:00 Sixth test (user: "L3 didnt let me let go"). FreeClimb's startup line this run: "Experimental controller:
  entry=LB+Y ... drop=B" although its INI said Entry=LS / Drop=LS - it refuses one pad button for both and silently fell
  back to its defaults for the whole pad section. Auto-grab still worked (01:53:11 keyboard chord, caught in 0.59 s,
  Motion 0 -> 8 -> 1; model 2-4 u toward a wall 30 u off - no clipping lines). One handover saw FreeClimb's gate
  'player sneaking': L3 is Skyrim's Sneak, and Skyrim has the pad during a handover.
  Now: FreeClimb.ini Drop=B again (Entry=LS stays); the bridge reads L3 (XInput 0x0040) while FreeClimb holds Link
  (>= 0.4 s after the catch, a click held from the grab ignored) and presses FreeClimb's keyboard push-off - [Controls]
  Backward (S), then Hop (Space) 0.08 s later, both up at 0.4 s (SendInput; released on End). Skyrim's SneakHandler
  refuses input while freeclimb::Holding() (PlayerHandlerHook N == 11). Built, deployed (.before-l3letgo). Unknown:
  whether FreeClimb takes the keyboard push-off while the pad is its selected device.

## 2026-11-30 ~02:05 - The aim camera never moved the camera
- User: "the young link aiming stuff still isnt fixed". The new check in the 01:44 / 01:52 log: "camera state 9 (third
  person), hook moved it 0 times, drawn camera 106-415 u from the aim spot" - for child AND adult aims. The
  ThirdPersonState::GetTranslation vtable hook (slot 5) is never called during play on this setup, so the bow /
  slingshot / boomerang / hookshot aim view has never actually moved Skyrim's camera (matches the 2026-11-27 note "no
  aim view ever came"). aim_camera.inl now also wraps ThirdPersonState::Update (slot 3): after it runs, its translation
  is moved toward the aim spot by the blend. The check line now also counts the Update calls ("N camera updates").
- Fluid Motion: its player camera is vanilla here (bPlayerMotion=false), not the cause.
- Built and deployed with Skyrim closed: DLL 3057958a4a66; backup .before-aimcamupdate. Not tested in game.

## 2026-11-30 - Epona keeps out of fights
- User: "Epona is too brave, she should run away from enemies and never be hostile to link". epona_horse.inl Temper(): on Epona (the song's horse) Aggression 0, Confidence 0 (cowardly), Assistance 0, and PlayerFaction - she starts no fights, flees any she's in, joins none of Link's, and Link's enemies are hers to run from. If she ever targets the player her combat and alarm are dropped. INI EponaTimid=1 (0 = a Skyrim horse's temper). The values sit on her reference (saved with her).
- DLL 819db37fd207 deployed (backup OoTBridgeSkyrim.dll.before-timid).

## 2026-11-30 ~02:20 - Hookshot aim bobbing; what changed in child aiming
- User: "also link is still bobbing up and down when aiming the hookshot". 01:52 log: no sword draw any more (the
  HookBusy mask held), the player's position steady to 0.1 u - the bob was in the model: footplant re-measured the
  ground under each foot every frame and moved the body to the lower foot's ground; turning with the aim on terrain
  swept the feet over different heights. footplant::Apply now keeps its offsets while aimcam::Aiming() and Link stands
  still (measured once as the aim starts), eases over ~0.2 s instead of ~0.08 s, and ignores root changes under 2 u.
- User: "what happened exactly a few builds ago it was working fine". aim_camera.inl and FollowCamera are unchanged
  since commit 6aaf097 except today's additions. What did change for child aiming since the 19:48 test: (1) my 19:58
  standing-legs overlay also replaced Spine_1 (arms aimed off to the side) - fixed 00:55; (2) the reader's items publish
  held the block mid-write while it read boots / tunics from OoT, so the RT item read "none" every ~0.4 s and the aim
  view kept dropping - fixed 00:20 (reader restarted 00:30); (3) the aim view's camera hook is not called now (0 calls
  in every aim since the check exists, 01:44) - whether it was before can't be told from older logs. The 19:48-era DLL
  is in the deploy folder as OoTBridgeSkyrim.dll.before-hookcollide for a side-by-side test if needed.
- Built and deployed with Skyrim closed: DLL 44f2e19de661; backup .before-footaim. Not tested in game.

## 2026-11-30 ~02:45 - Child sword not drawing; aim camera placed on the camera root
- User: "child link not drawing weapon on skyrim side". 02:16-02:20 log: the reader read young Link's sword out
  (02:17:43, 02:18:03, 02:18:22, 02:18:37...) but the plugin's gear showed it in hand once, for 0.3 s; after each
  boomerang catch "put away his sword -> sheathed" three times. ChildToolBusy (the child sword mask) counted the caught
  boomerang's 3.5 s hold plus a 1 s tail. Now: only a tool really in hand / in flight (ChildToolWhy: stick, slingshot,
  boomerang readied or flying, bomb/bombchu in hand), 0.4 s tail; PutChildToolsAway (an OoT sword swing) also ends the
  boomerang hold and the tail. New log: "swing: OoT's sword reads out but stays hidden: <tool>" if it still happens.
  (Before the first catch, 02:17:43-59, the sword also never showed - the new line will name what held it.)
- Aim camera: the Update hook moved ThirdPersonState::translation 14-17 times an aim, yet the drawn camera stayed
  280-410 u off. The hook now also puts PlayerCamera::cameraRoot there (in its parent's frame) and updates it; the check
  line adds where the root was right after ("camera root N u right after the hook").
- Built and deployed with Skyrim closed: DLL 529d041ea56e; backup .before-childsword. Not tested in game.

## 2026-11-30 ~03:15 - Aim view distance and tilt, slingshot aimed sideways, jar on RT, infinite ammo, child sword diagnostics
- User screenshot: the aim view now really moves the camera ("drawn camera 0 u from the aim spot"), but too close (the
  hood filling the screen) and "i cannot control it with the thumbstick". aim_camera.inl: the spot 1.9 m back, 0.55 m
  right, 1.75 m up (x0.72 for child Link); the right stick's vertical axis (InputSink thumbstick -> aimcam::OnRightStick)
  tilts the view +-1 rad at 1.6 rad/s, level at each aim start; FollowCamera takes that tilt while aiming (the OoT
  camera the reader finds isn't OoT's aim camera - its pitch stayed -0.174 through a 7 s aim). Yaw stays Link's facing.
- "link aim his slingshot to the side": the stance overlay (lowerOnly) also replaced Skl_Root's rotation, the body root
  both the torso and the legs hang from; now it takes only Skl_Root's height (swim_pose.inl).
- "i had the jar equipped in oot when it should be the slingshot": 02:51:50 the RT write (SlingShot) was done, but
  _apply_live found OoT's pause counter not at 0 (its own quick select closing on the same RB press) and returned
  silently - OoT kept the pick its quick select put on. Now it logs "OoT is pausing; telling it to take its gear ...
  once that ends" and pulse_pending retries the pulse when the counter is back at 0 ("(retried)").
- "infinite ammo on the skyrim side": the ledger opened 02:50:54 and saw no seed used for 6 min - with the jar live on
  OoT's RT, OoT never fired a seed, so the ledger (which counts OoT's own shots) never dropped. Expected to follow the
  RT fix; the Skyrim-side slingshot itself takes no seed.
- "young link is still not drawing weapons when attacking": the reader read the sword out from 02:50:37 through ~20
  slashes and the "stays hidden" line never fired, so the tool mask isn't it. Two new lines: "OoT's sword out, Skyrim's
  not drawn for 1 s: <each draw condition>" and "young Link's sword state unknown (flags, status)".
- Built and deployed with Skyrim closed: DLL 26e970e79962; backup .before-aimstick. Reader restarted (tab "OoT bridge
  reader"). Not tested in game.

## 2026-11-30 - Navi's ball of glow shrunk to her body
- User screenshot (dusk, outdoors): "navi's brightness is correct but the size of the ball of light is too big" - a white
  disc ~2/3 of her wingspan. It is her inner glow Navi_GlowIn (0.06 m, brightness 2.0, so pure white), wider than her
  body (0.045 m radius), inside the outer Navi_GlowOut (0.11 m); NaviHalo also swelled +30% with her flicker.
- export_navi_nif.py: Navi_GlowIn 0.06 -> 0.035 m (0.045 -> 0.03 m toward the camera), Navi_GlowOut 0.11 -> 0.065 m;
  brightness unchanged (checked in the rebuilt NIF: half widths 0.035 / 0.065 m). Plugin: NaviHalo swell 0.3 -> 0.15,
  new INI [LockOn] NaviGlowSize=1.0 (x the halo, repo + deployed INI).
- Deployed (Skyrim closed): DLL D09F6CF8 (.before-navismallglow; DLL+PDB in work/crash_builds), navi.nif
  (.before-navismallglow; repo copy in work/navi.nif.before-navismallglow) + navi textures, INI (.before-navismallglow).
  Not tested in game.

## 2026-11-30 ~03:35 - Child sword out on attacks; RT pick into shortcut slot 1; aim measurements
- User: "nothing was fixed". 03:13 log (build 26e970e79962 loaded): the aim view sits on its spot (0 u); none of the
  three child sword diagnostics fired - the plugin got "sword known, away". The reader: every child slash logged "sword
  check: attack pose not learned as child Link's grip (43-60 deg off the reference; a tool in hand?)" - mid-swing his
  shield hand is far from the standing grip, so the check said away through all the slashes. Reader: an OoT sword
  attack (attack watch kind != 0; tool swings are 0) now keeps young Link's sword out for 2.5 s (last_sword_attack),
  like the Biggoron Sword's 3 s.
- Jar on RT: OoT's own quick select (and the pause pulse after an RT write) puts shortcut slot 1 on RT; the restore put
  slot 1 back to its old value (the jar at 02:51:50), so the pulse made OoT wear the jar. _restore_shortcuts now puts the
  Skyrim pick into slot 1 on every RT write (slot 2 still put back only after OoT's own quick select). Log "(the RT
  pick)". The infinite seeds are expected to follow (the ledger counts OoT's own shots, and OoT had the jar).
- Aim camera: INI AimCameraBack / AimCameraRight / AimCameraUp (metres at adult size, x0.72 child; defaults 1.9 / 0.55
  / 1.75; deployed INI only - the repo INI has no aim keys). New line once per aim, 1 s in: "hands point N deg from
  the camera's look (+ = right), right stick max, tilt, child" - measures the sideways aim and whether the stick arrives.
- Built and deployed with Skyrim closed: DLL b6c42e1860a7; backup .before-aimmeasure. Reader restarted. Not tested.

## 2026-11-30 ~03:45 - The right stick turns the aim view too
- User: "but i couldnt control the camera either". The aim view's left / right came only from OoT turning Link; the
  right stick drove only the tilt. aim_camera.inl: the right stick's X turns the view (2.2 rad/s, +-3.1 rad off Link's
  facing, straight ahead at each aim start); the spot behind Link and FollowCamera's yaw both take the turn, and the
  camera eases twice as fast while aiming. Shots follow the camera's ray. The aim check line adds the turn and the count
  of right-stick events seen ("N stick events") - 0 would mean the stick never reaches the plugin.
- Built and deployed with Skyrim closed: DLL d66ba634056b; backup .before-aimturn. Not tested in game.

## 2026-11-30 - LT brings up the shield only
- User: "make it so lt doesnt draw the sword and shield in skyrim, just the shield. for 2h weapons since there is no
  shield it would just activate z targeting when applicable". OoT's guard (the remake's ZL) went to GuardTick, which
  drew Skyrim's whole weapon to block, and young Link's gear (his sword state often unknown) followed Skyrim's drawn
  state: sword in hand plus shield.
- item_tools.inl GuardTick: when the guard goes up, the sword's state is noted (OoT's when known, else Skyrim's). While
  the guard is up, the sword wasn't out and no swing has started since, GuardNoSword() / ShieldOnly() are on. Skyrim
  still draws underneath (it blocks only with the weapon out); when the guard ends, a weapon drawn only for the block
  goes back, unless Link swung or OoT has its sword out. A swing during the guard brings the sword out for real.
- plugin.cpp UpdateLinkGear: during it the sword stays on Link's back and only the shield goes to his arm. The OoT
  sword sync skips the guard and 0.5 s after it, because the shield hand's grip can read as "sword out". BigHold (the
  two-handed stance) is off then, so LT with a two-hander does only the lock-on: no block, no draw.
- Known: OoT's own guard pose still plays on adult Link with a two-hander (nothing written to OoT).
- Built with Skyrim closed; the DLL in OoT Bridge (test) carries the change. Not tested in game.

## 2026-11-30 ~04:00 - Glowing eyes are lights; the Stalchild's tunnelling clip shows
- User: "stalchild eyes arent like a glowing light source like they should be, all glowing eyes should be a light
  source". tools/export_enemy_nifs.py eye_light: the lit vertices of each eye glow map (sampled at their UVs), their
  centre in the frame of the head joint (not an eyeball), the glow's mean colour -> SKSE\Plugins\OoTBridgeEnemyEyes_<key>.json
  (gitignored: game-derived). `--no-export --eyes-only` writes just those. 18 enemies glow (Stalchild red on Head;
  Like Like, ReDead, Iron Knuckle none). oot_enemies.inl EyeFrame: one NiPointLight between the eyes, registered with
  the ShadowSceneNode as a dynamic shadowless light (as Navi's), radius 110 x size, strength 1.4, the nearest 12 within
  4500 units (actors now handled nearest first), out as it dies, at once in the smoke puff. JSON "eye_light", INI
  OoTEnemyEyeLight=1. Log "eyes lit".
- User: "the stalchild coming up from the ground animation doesnt play". The night spawner holds the actor's AI off
  while it climbs out, and (most likely) with the AI the engine stops updating its 3D: the model stayed frozen in the Appear clip's
  first frame (under the ground) and popped up standing when the AI came back. The model root is now updated by hand
  during Appear / Disappear (and whenever the AI is off). Log "tunnels out of the ground".
- Built 32fa939b6a3b with Skyrim running: data files deployed; the DLL swapped in once Skyrim closed
  (backup OoTBridgeSkyrim.dll.before-eyelight). Not seen in game.

## 2026-11-30 ~03:55 - Aim camera back to the follow camera (as the adult bow)
- User: "the camera is zoomed in too much", "i can control the camera but i cannot control young links movement
  direction when drawn", "the way the camera functions should be exactly like adult links bow camera". The adult bow's
  camera the user knows is the follow camera turned with Link (the aim view's camera move never ran until today's
  Update hook, 02:45) plus Skyrim's own bow zoom from the real Skyrim bow. Now: AimCameraMove (default 0) - the hooks
  place nothing, Link isn't hidden for OoT's first-person view, the right stick's turn is gone (Link's facing from OoT
  steers, the camera follows him); the right stick's tilt stays (aim up / down; shots follow the camera ray).
  AimCameraMove=1 brings the over-the-shoulder spot back (AimCameraBack / Right / Up).
- Built and deployed with Skyrim closed: DLL 3352d0741139; backup .before-aimfollow; deployed INI got AimCameraMove=0. Not tested.

## 2026-11-30 ~05:00 - The Poe as in the remake (haze, lantern, cyan eyes); other creatures' glows; Iron Knuckle to Dwemer ruins
- User's remake screenshot ("see how the poe looks ... with the purple glow to it?"): a nearly solid pink-purple body
  inside a purple haze reaching well past it, cyan eyes. export_enemy_nifs.py: Poe / Big Poe alpha 0.85 (was 0.6),
  self-glow (0.78, 0.36, 1.0) x 0.55, cyan eye glow (0.45, 0.95, 1.0); "haze": node OoTHaze under the joint nearest the
  body's middle with two planes (BSEffectShader, soft): the outer one an alpha-blended purple veil (radius 1.0 x height,
  opacity 0.85 of a generated wispy radial texture ghost_haze_d.dds), the inner one added light (0.45 x height). The
  plugin turns OoTHaze to the camera each frame and hides it when the Poe dies.
- "it should have a lantern in its hand": the remake's lantern is its own model, Enemy_PoeCantera ("kantera"),
  0.84 m, a 4-joint chain. attach_lantern merges it into poe.nif: its joints under Weapon_R, its meshes skinned to them,
  solid (not ghost) material, the lamp's emission mask lit pink-red (the screenshot's). The plugin keeps Cantera_1
  hanging straight down (JSON "hang") with its rest turn. Its own light: OoTBridgeEnemyEyes_poe.json "extra" (lamp
  joint Cantera_4, radius 2.2 m, strength 1.6) - the light code now handles several lights per enemy.
- "what about the visual effects of the other creatures?": the remake's emission on parts other than eyes now glows
  (BODY_GLOW): Dodongo crystals / body / rock, Armos' active cracks, Tektite crystals and lenses, Moblin lens, Bubble
  skull, Wolfos weak spot, Dinolfos armour / body / spikes, Gohma larva body. "Fake_Specular" / "Refract" maps are
  reflections, no longer counted as glow: the Gibdo's eyes stop glowing (they only had a reflection map). Eye lights take
  eye / lens materials only.
- "take iron knuckle out of the nordic tombs spawn area and move it to the dwemer ruins": out of LCharDraugrBoss 042480
  / LCharDraugrBossNoDragonPriest 0DD9D8, into LCharDwarvenCenturion 10FCE5 (level 20) and LCharDwarvenAutomaton 01E783
  (level 24). Relics' own lists never held it (checked its LVLN records).
- Render: work/renders/enemies/poe_effects_-18.png (front, day / night; software preview). Built d1fa76c4189e and
  deployed with Skyrim closed (backup OoTBridgeSkyrim.dll.before-lantern), meshes / textures / JSON copied. Not seen in
  game.
- (~05:20) User: "you applied the same effects for the great poe correct?" - the haze, cyan eyes and solid body yes, the
  lantern not: now the Big Poe (Relics' Greater / Master Poes) holds the same Enemy_PoeCantera on its Weapon_R, scaled
  1.9x (its arm and hand are ~1.9x the Poe's), lamp light radius 3.6 m, strength 1.8, JSON "hang" too. Render
  work/renders/enemies/poe_big_effects_-18.png. NIFs / JSON deployed (no plugin change).

## 2026-11-30 ~05:40 - Eye lights kept to the eyes
- User's screenshot (two night Stalchildren): the red eye lights lit their whole bodies and a wide patch of the slope -
  "the glow is far too intense ... it should be contained to the eyeballs". OoTBridgeEnemies.json "eye_light": radius
  110 -> 25 units (x the enemy's size: ~40 on a big Stalchild), strength 1.4 -> 0.7 (repo and deployed). The lanterns'
  own lights (extra, per light) unchanged. JSON only; read at game start.
- (~05:50) Next test: "still a bit too bright" (the Stalchild's head lit red) -> radius 25 -> 18 units, strength
  0.7 -> 0.35 (repo and deployed JSON).

## 2026-11-30 ~05:15 - Child sheathe delay; Business Scrub seed pick held
- User: "young link isnt sheathing weapons right away there is a slight delay". The reader's 2.5 s "sword out after an
  attack" (03:35) held it out after OoT put it away: now 0.8 s (a slash is over in ~0.5 s).
- User: "cannot select business scrub in the menu it instantly deselects". 05:04:38 log: picked, then 0.26 s later "OoT's
  RT changed to FireArrow: the Business Scrub seed is off Skyrim's RT" - OoT's own quick select (same RB press) closing
  on its cursor's item before the reader emptied OoT's RT. item_tools.inl: a Skyrim-side RT pick (scrub seed, Ocarina,
  Thu'um) ignores OoT's RT changes for its first 3 s.
- Built and deployed with Skyrim closed: DLL b23fa2ca4d86; backup .before-scrubgrace. Reader restarted (OoT was not
  running; it waits for OoT and restores OoT's frame settings when it connects). Not tested in game.

## 2026-11-30 ~05:35 - Item get: "You found X!" drawn; the held item built like gear, on the Head joint
- User: "when finding a new item the text prompt in oot style still doesnt show up and link doesnt hold the item above
  his head". 04:38 / 04:47 log: the item gets ran (Red Mountain Flower, Rock Warbler Egg; "held at ... 16 above Link's
  head, drawn radius 16").
- Text: ootdialogue::Tick turned g_dialogueWanted off on every frame without a Skyrim conversation, so the system line
  ShowSystemLine set was never drawn. Tick now keeps the window drawn while a line of ours is up.
- Held item: made with LoadSkyrimModelCopy (fade root swapped for a plain node) and hung from Link's root - the same
  route as the Skyrim ammo nock that was "attached, counted as drawn, never seen" four rounds (item_models.inl). Skyrim's
  weapons / shields on Link (MakeGearCopy, fade root kept, hung from his joints) do show. The held item is now made with
  MakeGearCopy(kind 4) and hung from his Head joint (placed in its frame, upright in the world, same size). Log adds
  LogModelState ("item get: the held item: ... N shapes (M hidden)").
- Built and deployed with Skyrim closed: DLL 44d00d6e02c6; backup .before-itemget2. Not tested in game.

## 2026-11-30 - Sword hitbox = Link's actual blade, not a radius
- User: "the hitbox should be links actual weapon not a radius, thats what the mod precision is for".
- Was: at OoT's hitbox going live, OoTSwordHit hit every actor within SwordReach in a SwordArc cone (SpinReach all
  around for a spin) at once, wherever the blade was.
- New src/blade_hit.inl (bladehit): while OoT's hitbox is live (actionFlags kSwordLive; at least BladeHitWindowMs
  after the rising edge, +60 ms grace, 2 s cap) the sword model in Link's hand (g_riderRight on Weapon_L) is swept from
  last frame's place to this frame's (sub-steps every ~6 u of tip travel). Blade = grip (model origin) to tip along the
  axis to the biggest piece's bound centre, length from the visible pieces' bounds in model space (logged once per
  model: "blade hitbox: ... = N Skyrim units from the grip to the tip"). Bodies = each actor's skeleton bones as capsules
  (the root bone = the 3D root's biggest subtree; weapon/shield/quiver/camera/magic nodes and finger/face bones left
  out; radius 0.11 x height torso/neck/pelvis, 0.09 head (+ a ball over a leaf head), 0.06 limbs; no skeleton ->
  upright capsule). Segment-segment distance <= BladeRadius + bone radius = hit on that frame, each actor once a swing.
  No Havok bodies read: same with and without Precision.
- plugin.cpp: OoTSwordHit -> bladehit::Begin; no blade (fists, ShowGear=0, BladeHitbox=0) -> the old cone.
  OoTSwordHitScan(part): kBlade = Skyrim's hit, no magic; kMagic = the Great Spin's magic ring (still a radius, on
  purpose); kAll = the old cone. Grass / pots still use the cone.
- Log: "blade hitbox: OoT slash hitbox live - sweeping ...", "swing: OoT slash blade on NPC R Thigh [RThg] (frame 2) ->
  Skyrim hit on 1", "blade hitbox: swing over (...): the blade touched nobody - closest X's bone (N u short)".
- INI [Combat] BladeHitbox=1, BladeRadius=6, BladeHitWindowMs=150, BladeDebug=0 (repo + deployed).
- Built clean; deployed with Skyrim closed: DLL 58d8e017f174 (backup .before-bladehit). NOT tested in game.

## 2026-11-30 - Blade hitbox: Great Spin follows the sword; made exactly like Precision's attack collision
- User: "the spin and great spin should track the sword and the damage area should be wherever the sword is at the
  time"; then "see how precision and the other mods i have do weapon and attack hitboxes? it should be exactly like
  that"; "make sure you show me the hitbox afterwards".
- Of the installed mods only Precision 2.0.4 makes attack hitboxes (Dynamic Combat Collision / Variadic Collision
  Dynamics size and push character hulls). Read from ersh1/Precision src (AttackCollision.cpp, PrecisionHandler.cpp,
  Havok/ContactListener.cpp, Utils.cpp) and its MCM settings.ini. blade_hit.inl now does the same:
  - capsule from the grip along the model's +Y; length = combined model bound of the visible meshes (radius +
    |centre.y|) x the model's world scale x fWeaponLengthMult (x fPlayerAttackLengthMult, x fMountedAttackLengthMult),
    min fMinWeaponLength x mult; radius fWeaponCapsuleRadius x player scale x fPlayerAttackRadiusMult, min
    fMinWeaponRadius. Steel Sword: mesh 70 u -> 84 u long, radius 16 u (12 x 0.89 x 1.5).
  - lifetime fDefaultCollisionLifetime (x PowerAttackMult for the jump attack) / weaponSpeedMult, and also while OoT's
    hitbox is live (spins ~1 s); 2 s cap.
  - targets: every node's bhk collision body on the BIPED / BIPED_NO_CC layer (capsule, sphere, else its AABB as a
    capsule), posed on the node (+ bhkRigidBodyT offset), Havok's own transform when within 40 u; no bodies -> an
    upright "character capsule".
  - rules: ghosts skipped; humanoid (BodyPartData 0x1D) jumping / in air only at NPC Spine2 and under; while Link is in
    combat (+ fCombatStateLingerTime) teammates / summons skipped unless fighting him; in-combat non-hostile actors
    skipped; killmove = no damage; uSweepAttackMode 1 caps targets (spin = sweep). Once per actor per attack.
  - settings read from Data/MCM/Settings/Precision.ini, else Data/MCM/Config/Precision/settings.ini, else defaults
    (logged: "blade hitbox: Precision's settings from ...").
- Great Spin: no more ring at the start; the capsule drawn out along the blade to GreatSpinReach from Link
  (GreatSpinBand=40 radius, new INI key) is swept with the sword: blade contact = Skyrim hit + magic, drawn-out part
  only = magic only. plugin.cpp OoTSwordHit no longer hits the magic ring at once.
- Removed INI BladeRadius / BladeHitWindowMs (Precision's numbers now). Kept BladeHitbox, BladeDebug.
- Render: work/renders/hitbox/steel_sword_hitbox.png (vanilla SteelSword.nif + skeleton.nif ragdoll from the BSAs,
  scripts hitbox_geometry.py / render_hitbox.py beside it).
- Built clean; deployed with Skyrim closed: DLL 0fafaea98892. NOT tested in game.
- 2026-11-30 ~05:10 Climb speed (user: "links climbing animation is alot faster than the games actual climbing speed can
  you make the speed match the animation"). The pose advances the remake's Wall_Climb clips by the distance FreeClimb
  moves Link over each clip's root-motion stride, so at FreeClimb's speeds they cycled 4-8x their own rate: Move_Slow_U
  travels 0.272 m per 1.0 s cycle (31 frames @ 30 fps) = 19 u/s at Scale 70 (Link 1.68 m = 117 u, matching the hitbox
  log), Slow_L/R 0.275 m = 19.3 u/s, Move_Fast_* 0.666 m (diagonals the same length) = 46.6 u/s. FreeClimb.ini [Movement]
  (backup .before-ootspeed): UpSpeed 100 -> 19, DownSpeed 78 -> 19, SideSpeed 82 -> 19.3, WallRunSpeed 379.5 -> 46.6,
  DiagonalRunMultiplier 1.15 -> 1.0. FreeClimb reads its INI when it loads (before this DLL), so it applies from the next
  start. No bridge rebuild. Not tested in game.
- ~05:20 Correction (user: "why did you make it slower if it was the animation that was faster"): the user wanted the
  climb speed kept and the clips slowed. FreeClimb.ini [Movement] put back exactly as before (UpSpeed 100, DownSpeed 78,
  SideSpeed 82, WallRunSpeed 379.5, DiagonalRunMultiplier 1.15; diffed against .before-ootspeed). freeclimb_pose.inl:
  a move clip now advances by moved / FreeClimb's speed for that direction (NominalSpeed: up / down / side, diagonals
  their mean, wall run x DiagonalRunMultiplier on diagonals; read from FreeClimb.ini at data load) x FreeClimbClipRate
  (new, 1.0) - at full climbing speed the clip plays at its own rate (1 cycle ~1 s), slower when Link moves slower. The
  clip-stride timing (Stride) is gone; the hands no longer match the distance exactly. Built, deployed
  (.before-cliprate). Not tested in game.

## 2026-11-30 ~23:00 - The remake's Mirror Shield (OoT mod original-mirror-shield) in place of Relics of Hyrule's
- User: "work on porting the mirror shield from OOT, use the the one from the mods folder in the OOT game folder, for now
  this mirror shield will replace the relics of hyrule one". <OoT game>/mods/original-mirror-shield is a retexture only
  (romfs Tex: Mt_Weapon_Shield_Mirror Alb/AO/Mtl/Nrm/Rgh with the N64 moon and star on the plate, a light projection
  and the menu icon).
- export_relics_nifs.py: model shield_mirror (Weapon_Shield_Mirror). with_mod_textures() unpacks the mod's bntx that
  the model uses and dumps them to PNG (bntxdump.ps1) over a copy of the export (work/relics_mods/<mod>/); DDS named
  shield_mirror_original_mirror_shield_*. OotMShield.nif <- mod textures, OotMShield2.nif (Gerudo variant) <- the
  remake's own (its plate has a Gerudo emblem). Placed like the other shields (true scale, 40 x 54 units vs Relics'
  50 x 75; front -Z; collision box from Relics' body).
- Mirror plate: mirror_colour() darkens metal in the colour map (x (1 - 0.7 x Mtl): the remake's PBR albedo showed as a
  pale pastel panel) and every shape gets the env-map shader (type 1, SF1 0x80) with chrome_e.dds at 1.3, mask =
  Mtl x sqrt(1 - Rgh) x 1.25 (plate ~0.96, frame / leather ~0). Gloss 120, spec 1.5. Preview:
  work/renders/render_mirror_shield_oot.py -> mirror_shield_oot_renders.png (approved).
- shiny_mirror (Relics' own mesh, polished) is now only the fallback when the OoT mod is missing.
- Deployed into "OoTBridge Relics Models" (2 NIFs, 6 DDS; old NIFs in work/relics_backups/before-oot-mirror). No DLL /
  INI change (mirror_shield.inl works by the name "Mirror Shield"). Not seen in game.

## 2026-11-30 - Enemy health bars (src/enemy_bars.inl)
- User: "oot style enemy healthbars to replace the skyrim ones as well as zelda style floating health bars that can be
  enabled or disabled"; "when these are active skyrims base healthbars should be disabled"; then, of the sprite preview,
  "use the circled style" (the floating bar's pill) - so both bars are pills.
- Target bar, top centre (Skyrim's spot under the compass): the name on the remake's EnemyInfoTitleBase smear, a red pill
  with a pale trail for health just lost. Bosses (ActorTypeDragon, LocRefType Boss 0x130F7): 1.45x longer, orange-red,
  gold name, EnemyInfoDeco corner ornaments. Target = Z-target (hostile or hurt) > last hit by the player (TESHitEvent)
  > hostile actor hurt most lately (health polled: OoT's own swings may send no hit event) > last to hit the player;
  EnemyBarHold s after that. Dead targets stay until their trail drains.
- Floating bars: hostile actors within FloatingBarRange that are hurt and in combat, or hurt lately; LOS every 0.3 s,
  width by distance (hud.float), at most 16.
- Skyrim's meter: _root.HUDMovieBaseInstance.EnemyHealth_mc._visible (name checked in vanilla hudmenu.swf), set every
  frame while either part is on (HUD modes re-show their pieces), restored when off / follow ends / a menu is up.
- INI [Combat] OoTEnemyBar / FloatingHealthBars / FloatingBarRange / EnemyBarHold; both switches on the Settings tab.
  Art: make_oot_menu.py sprites enemy fill / trail / title / deco, float base / fill; layout hud.enemy, hud.float.
  Drawn through a new hearts_hud.inl slot (g_drawEnemyBars), under the hearts and HUD; pills drawn 3-slice.
- Built and deployed (DLL, menu.dds, OoTBridgeMenuUI.txt, keys added to the deployed INI; .before-enemybars backups).
  Not seen in game yet.
- User (in game): "the mirror part of the shield looks like plastic". Cause: a tinted (pastel lilac / blue) plate
  diffuse under Skyrim's blurry painted chrome_e cubemap with a soft white highlight. Now: the plate's env map is a
  Community Shaders Dynamic Cubemaps cube (write_dyncube -> textures\oot\relics\mirror_dyncube_e.dds: 1x1 BGRA cube,
  +Y black = "dynamic", +X = F0 silver (0.93, 0.95, 0.98) linear in Skyrim gamma, alpha = roughness 0.06): CS reflects
  the live scene there (CommunityShaders_AIO active; Dynamic Cubemaps not in Disable at Boot; Lighting.hlsl ~2500).
  Env scale 1.0, gloss 300, spec 1.0; metal darkened x (1 - 0.9 Mtl) and desaturated by as much (plate diffuse ~0.08
  grey). Without CS Dynamic Cubemaps the cube reflects nothing: MIRROR_ENV cubemap back to chrome_e then. Deployed
  (old NIFs in work/relics_backups/before-dyncube). Not seen in game.
- Bosses (user: "bosses shouldnt get a floating healthbar they should get a full oot style healthbar on screen like it
  has for its bosses"). Neither OoT nor the remake has a boss gauge (Common.blarc: only the boss title card, P_Boss /
  BossNameSmoke / N_Boss_GraphicFont), so it is built from the remake's pieces: bottom centre (hud.boss), a wide pill
  with a gold rim ("boss base", same geometry as "float base" so "float fill" lines up), the name in gold on the
  EnemyInfoTitleBase smear, EnemyInfoDeco in all four corners; fills from empty over 1.2 s when it appears. Held on one
  boss for the whole fight (hostile and in combat, or hurt within EnemyBarHold, within 8000 units) until dead and
  drained; first pick = Z-target > hurt most lately > nearest. Bosses get no floating bar and the target bar skips the
  boss shown there. [Combat] BossHealthBar (Settings tab too); off = the old boss style on the target bar + floating.
  Preview rendered offline at 1080p; deployed. Not seen in game.

## 2026-11-30 ~23:10 - Hit reactions by damage type; OoT's knockdown in place of Skyrim's ragdoll (src/hit_react.inl)
- User: "can you add hit reacts for link like in oot, the reaction should be different based on the type of damage link
  takes like in oot", then "also add in oot style ragdolls when link gets hit with a powerful attack, make sure they dont
  function at all like skyrim ragdolls as they are too punishing".
- Clips: the remake's damage set, AnimSample on Player_Adult_01/02_Animation -> work/link_damage_anims.json (local), 23
  clips baked (tools/bake_link_anims.py SRC_DAMAGE; 348 bones, 127 clips, 73.1 MB). Read by forward kinematics: the
  suffix is the side the hit comes from (Damage_S_F = from the front, head thrown back; +x is Link's left), and each
  launch Damage_L_<s> (0.5 s; Root lifted 0.92 m to the hips, body horizontal) lands in Damage_Down_<s>_StandUp (2.7 s;
  hips 0.15-0.2 m at frame 0, past 0.6 m at f52-64). No frozen clip in the remake: frozen holds the live pose.
- Classification (TESHitEvent on the player while following, share = health lost / max): MagicDamageFire/Frost/Shock on
  the spell / enchantment / weapon enchantment -> Damage_Burning + FireFXShader 1B212 / pose held in FrostIceFormFXShader
  DC20D then IceFormBreak01FXS EA519 / Damage_Electric_St + Damage_Electric + ShockFXShader 57C67; physical < 3 % ->
  Damage_Though (upper body); else Damage_S_<side> + 30-unit slide; power attack / bash / stagger / >= 10 % ->
  Damage_M_<side> + 70; >= 25 % (or a big foe's power attack >= 12.5 %) -> knockdown; swimming Damage_Swim (upper body);
  riding untouched (rider_pose's Horse_Damage); blocked hits nothing. FallDamage -> Damage_Land then Damage_Land_Stand.
  OoT's input held while one plays (kWantsPad). After a reaction the same or lesser one waits 0.6 s (1.5 s after the
  elemental ones, so a Flames / Sparks / Frostbite stream doesn't chain them).
- Ragdoll: AIProcess::KnockExplosion (AE 39895, rva 0x7237C0) has 10 callers (offline xref scan of SkyrimSE.exe with the
  address library: ProcessHit 38586+0xF2B, 22463, 34333, 34335, 34414, 36991, 37896, 43849, 43853, 56213). Its entry is
  hooked (prologue 48 89 5C 24 18 checked, stub = that + jmp back; trampoline 64 -> 128): for the player while following
  it doesn't run. OoT's knockdown instead: Damage_L_<side> for 0.45 s with an arc on Root (peak +0.3 m, down to lying),
  thrown HitReactKnockPush (150) units away from the knock's origin through follow's step check (walls stop it), then
  the get-up x1.5; input back at 82 % of it (~1.9 s after the hit). Melee hits do nothing until 0.6 s after
  (hitreact::FilterHit in shield_deflect's ProcessHit wrapper, which now installs for this too). Foot IK off meanwhile.
- INI [HitReacts] (repo INI and appended to the deployed one). Built clean; deployed with Skyrim closed: DLL b3c64bd3
  (.before-hitreact; DLL+PDB work/crash_builds/OoTBridgeSkyrim-hitreact.*), OoTBridgeLinkAnims.bin 8102cd59
  (.before-hitreact; old bake also work/OoTBridgeLinkAnims.bin.before-hitreact). Built from disk, so the other sessions'
  uncommitted work at 23:06 is in it. Not tested in game. Log lines "hit reacts: ...".

## 2026-11-30 ~06:10 - The ReDead's scream plays with its shout
- User: "does stuff like redeads have their custom glare attack?" Relics of Hyrule's ReDeads (RedeadRaceRoH) carry two
  shouts: RedeadShout (VoiceRedeadKino01-03RoH: paralysis 1 / 2 / 4 s + 5 / 10 / 15 damage, recovery 30-40 s) and
  RedeadShoutAlt (slow 70-100 % 1-4 s + 5 damage); its Gibdos DisarmShoutGibdoRoH (disarm 12 / 20 / 30). Our overlay
  never touched their AI, so these go off - but the remake's Shout clip was the "alert" role (combat start), not tied to
  the scream. New role "shout": played when the actor's IsShouting behaviour variable comes on or its voice recovery
  is just set (> 2 s from < 1 s). ReDead / Gibdo: "alert": "Shout" -> "shout": "Shout". Log "shouts".
- Not handled: the paralysis lands on the Skyrim player; nothing freezes OoT's Link (the bridge has no paralysis
  handling).
- Built and deployed with Skyrim closed (backup OoTBridgeSkyrim.dll.before-shout). Not seen in game.

## 2026-11-30 - Riding: Epona's speed lined up with her legs
- User: "the horse movement and speed dont line up yet, also are you sure you ported over eponas movement animations?" Her animations are the remake's (bake_epona_anims.py: four gaits with turn and hill twins, starts, stops, backing, spot turns, jumps); the mismatch was the speed hold. Log 04:56: full stick ~600 u/s (her gallop's own 618, fine), spurred 950 (past the 1.45x her legs play, 896), and after a jump the hold read the air's 400 u/s, pushed SpeedMult to 246 and she landed into 1043 u/s against 555.
- epona_ride.inl: on Epona her targets come from her own gallop (eponahorse::GaitSpeed, Move_Gear_Top's root motion at her size): full stick x EponaCanterRate (1.0), spurred x EponaGallopRate (1.4, inside the 1.45 cap). Other horses keep EponaCanterSpeed / EponaGallopSpeed.
- The hold learns u/s per SpeedMult point (walking/running and sprinting apart, only when steady) and sets SpeedMult straight to the target's value (steps at most a third), frozen in the air and 0.6 s after landing. The stick log shows "u/s per point".
- DLL ca85639ca627 (the other session's build of the same sources is the deployed one).
- ~23:30, fall damage in two tiers (user: "what about the reactions for fall damage" -> "Yes, add tiers"): under
  HitReactFallCollapseShare (0.25) of max health the hard landing as before; more and he collapses - Damage_Land's first
  5 frames (hips 0.74 -> 0.44 m) cross-fading from 0.10 s over 0.12 s into Damage_Down_Half_StandUp (FK: knees on the
  ground, hips 0.39 m, slumped forward at f0; hips past 0.6 m at f33, 0.8 m at f45 of 60), played at HitReactGetUpSpeed
  / 1.5 (1x by default). Input back at f45 (~1.6 s after landing), blended out over the rest; melee invincibility as
  the knockdown's. Baked (128 clips, 73.8 MB). Deployed with Skyrim closed: DLL 2b9ca2c0, OoTBridgeLinkAnims.bin
  6af829d9 (.before-falltiers backups; DLL+PDB work/crash_builds/OoTBridgeSkyrim-falltiers.*), the key and its comment
  added to the deployed INI. Not tested in game. Log: "hit reacts: big fall: collapsed (N fall damage, P% of his health)".

## 2026-11-30 ~23:30 - The ReDead's scream freezes Link (tap X to break free) and lights up its eyes
- User: "Yes, freeze Link", "make sure to add lighting effects to the attack so it looks close to oot", "are you going
  to add the break out function by tapping X like in oot?".
- New src/link_freeze.inl (hit_react.inl left alone: another session was editing it, 23:11): ParalysisEffect vfuncs
  hooked (Update 0x04, Start 0x14, Finish 0x15). On the player while following, Start is skipped (no Skyrim ragdoll
  under Link) and OoT's input is held for the effect's time through kWantsPad (the reader's exclusive neutral hold:
  Link can't move or act), under ParalyzeFxShader 06DE84; Update / Finish skipped for those effects. Each tap of the
  pad's X (XInput, any window focused) takes 0.3 s off; the glow ends with it. A slow on the player under SpeedMult 60
  (the ReDeads' second scream) sets kSneakWalk: Link walks. Logs "link freeze: ... OoT's input held", "broke free".
- Scream lighting, after the remake's Enemy_ReDead effect set (Enm_ReDead_Attack_EyeLights_02 with a PointLight,
  Enm_ReDead_Attack_EyeLensFlare_00 - a streak per eye; their colours sit in compiled Vfx3 expressions I could not
  read, so the colour is chosen: 1.0 0.42 0.3, JSON "flare"): export_enemy_nifs.py add_flare puts OoTFlare under the
  ReDead's / Gibdo's Head between the eyes (generated flare_glow / flare_streak textures, additive, 0.1 m toward the
  camera); the plugin shows it for the Shout clip (up in 0.12 s, flicker, out over the last 0.7 s), faces it to the
  camera and lights a point light there (radius 4.5 m, strength 2.2). Render work/renders/enemies/redead_scream.png.
- Built f15bd62b13fe, deployed with Skyrim closed (backup OoTBridgeSkyrim.dll.before-freeze), redead / gibdo NIFs,
  flare textures, JSON. Not seen in game.

## 2026-11-30 ~23:45 - Link's tools and pickups look like Skyrim objects; the bomb's red glow and OoT's blast
- User: tools "dont look like they fit in skyrim ... bombs and bombchus look extremely flat and kinda matte"; later
  "the base of the bomb should be more shiny and slightly metallic", the hammer's metal for all metal parts ("a blend
  of the two": metal 0.8; option A = ShinyDull for the hammer), pickups touched up, rupees "glass like" (and "less
  transparent"); "the bomb flashing ... a proper red glow, light source style", "a custom explosion, similar to the one
  in oot", "explosions should also be a light source".
- Cause: export_item_nifs.py gave every tool Link's cloth shader numbers (bomb: ~5% specular, glossiness 15, no
  reflections); gold trims (the remake's Mtl = 1) came out as yellow clay.
- look="hard" in export_item_nifs.py (write_nif / material_textures; the tools, hook parts, the band slingshot and the
  drops use it - the drop bomb and the band slingshot share the tools' DDS files, so they must): specular from the
  remake's roughness, Skyrim's environment-map shader with a vanilla cubemap (CUBEMAPS) and a new _m.dds env mask that
  is a Community Shaders complex material (R env, G glossiness scale, B metalness 0.8 x Mtl, A 0): with Extended
  Materials metal reflects in its albedo colour; vanilla reads R only. HARD_SHELL: bomb shell smooth 0.85 metal 0.35,
  heart, magic jars' glass; GLASS: rupees alpha 0.75, one-sided, env 1.0, no metal. Heart: red self-glow 0.3.
  Previews: a numpy renderer of CS's lighting equation (scratch), before/after sheets shown to the user.
- New tools/export_bomb_fx.py: the remake's blast is Vfx3 set Wpn_Explosion_Base_00 (static.vsetb); its textures are
  array flipbooks with packed channels (R heat, G light, A coverage): Explosion_Thick_SingleShot_00_Fca (12 frames)
  coloured as fire dying into smoke, Explosion_Billowy_SingleShot_01_Fca (15) as the cloud, a flash (soft core under
  Flare_Radial_Impact_00_Fi), Flare_Ramp_01_Ring_FiL as a ground ring, Glow_Square_Blur_00_Fi as the fuse halo ->
  meshes/oot/fx/bomb_explosion.nif, bomb_glow.nif (build_assets.py step items extracts and runs it).
- New src/bomb_fx.inl: blasts (flash 0.28 s to 6.5 m, fireball 20 fps 5-7.6 m quads, cloud 12.5 fps from 0.08 s, ring
  to 8 m, an orange point light radius ~1100 strength 8 dying over 0.75 s) placed in world axes under Link's root,
  sprites faced to the camera; the fuse glow: a red point light (radius 360, strength 2.6) and halo at the ball's
  centre, in 0.05 s / out 0.12 s with each flash. item_tools.inl Explode uses it with the remake's
  SE_Item_Bomb_Explosion00/01 (make_drop_sounds.py TOOLS), falling back to the gas-trap explosion if the NIF is missing.
- Built 747a5ff4ed27, deployed with Skyrim closed (backup OoTBridgeSkyrim.dll.before-bombfx), item / drop / fx meshes and
  textures, sounds, JSON. Not seen in game.

## 2026-11-30 ~23:55 - The Deku Nut's burst from the remake; rupees 90% opaque
- User: "port over the deku nut effect and add it to the deku nut"; "rupees are still too transparent, you shouldnt be
  able to fully see through them".
- The remake's nut textures (static.vsetb names them; RctHit_DekuNutStun_00 is the enemy-side stun):
  Flare_Star_DekuNutStun_00_Fi (a star glint, off-centre in its texture: re-centred) and Noise_Streak_DekuNut_Ray_00_Fi
  (streaks, wrapped round a centre as a burst of rays). export_bomb_fx.py -> meshes/oot/fx/dekunut_flash.nif (Core,
  Star, Rays; additive), textures dekunut_star / dekunut_rays (the core reuses bomb_flash).
- bomb_fx.inl SpawnNutFlash: core 0.35 s to 4.5 m, star 0.45 s to 8 m and rays 0.5 s to 7.5 m (both turning slowly,
  random roll), a white point light radius 1200 strength 7 dying over 0.45 s; item_tools.inl's nut (kind 4) uses it
  with the remake's SE_Item_DekuNut_Explosion00 (make_drop_sounds.py TOOLS), Skyrim's light-beam flash as fallback.
  The stun itself (AreaHit) is unchanged.
- GLASS alpha 0.75 -> 0.9.
- Built 8401e034500a, deployed with Skyrim closed (backup .before-dekunut), fx / item / drop files, sound, JSON. Not
  seen in game.

## 2026-11-30 - B-sprint makes Skyrim sprint (sprint footsteps)

- User: "link doesnt make any sounds when sprinting". Link's footsteps are Skyrim's own, from the hidden run clip the
  movement input drives (ApplyAnim). The B-sprint (sprint.inl) only sped up the follow steps, so Skyrim's graph stayed
  in its run (log: running true, Speed 359.9 before and during the sprint): no sprint footsteps, no sprint to Skyrim.
- sprint.inl: while Link sprints, the player really sprints in Skyrim (ActionSprintStart 0x3B4A7, re-asked every
  400 ms while it isn't on; ActionSprintStop when the sprint ends, and while an attack runs so no sprint power attack).
  GMST fSprintStaminaDrainMult is held at 0 meanwhile (restored after), so the cost stays SprintStaminaPerSecond.
  Logs "sprint: Skyrim's sprint asked on / refused"; the anim-mode line now shows "sprinting".
- Built clean, deployed with Skyrim closed: DLL a1e990372ac2 (backup OoTBridgeSkyrim.dll.before-sprintsound). Not
  tested in game.

## 2026-11-30 ~23:50 - The enemies fight as in OoT (src/oot_behave.inl)
- User: "make lizalfos/dinoflos, wolfos, skulltula, bubble, poe, armos and redead/gibdo work like how they do in oot",
  "as well as iron knuckle", "also like likes should work like they do in oot", "you can use the skyrim mods ive
  installed to enable stuff like hopping off walls for the lizfalos" (Creature Motion only moves spider / chaurus /
  hopper / flyer skeletons; Relics' LizalfosRace is the VampireBrute skeleton, so the leaps are ours).
- New src/oot_behave.inl, after oot_enemies.inl; ootbehave::Frame after ootenemies::Frame. Relics' AI still paths and
  swings; this adds: untouchable states through Skyrim's ghost flag (ExtraGhost; Link's blade skips ghosts and now tells
  OnGhostSwing - blade_hit.inl - for the clang / guard clip); its own leaps (actor moved on an arc, AI off meanwhile,
  ground snap at the end); hurting Link directly (health + hitreact::Start's OoT reaction); moves = "m_<name>" roles in
  OoTBridgeEnemies.json (rebaked: lizalfos dinolfos wolfos skulltula bubble poe poe_big armos redead gibdo likelike).
  - Lizalfos / Dinolfos: Link's new swing within 280 and facing -> 65 / 50 % dodge: a back jump (200 u), a side step,
    or with a wall within 230 behind it a wall kick vaulting over Link (RunJump); ghost while airborne. Jump attack from
    280-650 u every 5-9 s (strikes on landing unless Link's shield faces it: Repelled + clang). Side steps while circling.
  - Wolfos: ghost while Link is in its front 70 deg within 500 u, except 1.3 s after its own attack; a swing on it =
    clang + Guard_Shock; after 2 guards a backflip (240 u). Damage from behind x1.5 (+ Damage_Back).
  - Skulltula: ghost unless Link is in its front ~50 deg (armoured back: clang + Damage_Sway); Falling clip when it
    first spots Link.
  - Bubble (Red / Blue / Green = fire / ice / toxic rules): ghost while aflame; Link's shield raised toward it within
    110 u, or a tool's hit (health restored), puts the flames out 5-7 s (StopFx, Stun clip). Its touch while aflame:
    Blue curses the sword 5 s (Link's hits zeroed in shield_deflect.inl's ProcessHit wrapper; frost shader on him), Red
    burns (hitreact Burn), Green stings. White: no flames.
  - Poe / Big Poe: every 7-12 s in a fight (or 60 % after a hit) Vanish -> hidden 2-4 s (culled, ghost, damage undone)
    -> reappears 260-420 u from Link (Appear / GetUp) -> lantern spin leap at him (Attack St/Lp/Ed; the Big Poe's Jump).
  - Armos: a statue at first (AI off, ghost, Disguised mesh, Disguise clip) until Link is within 170 u or strikes it;
    wakes (GetUp, active mesh and eyes, AI on); 0.8 s after it dies it explodes (bombfx blast, Link hurt / knocked
    down within 220 u).
  - ReDead / Gibdo: reaching Link (95 u) while attacking or while he's frozen -> jumps on him: AI off, glued in front,
    Link held 5 s (linkfreeze::Hold, tap X to break), a bite per Attack_Adult loop; lets go with Attack_Ed, 8 s cool.
  - Like Like: touching Link (85 u) -> swallows (Eat_St / Eat_Lp, held 4 s, tap X); after 3.5 s it eats his equipped
    shield (into its inventory: its remains drop it) and spits him out (Eat_Success+Eat_Ed, knockdown); escaped: Eat_Fail.
  - Iron Knuckle: SpeedMult 60 in armour; below half health the armour shapes come off (blast + clang), SpeedMult 130;
    its axe blows (attack clip passing wind-up -> strike) throw dust, the hammer's ground-hit sound and a camera shake.
- Safety: the ghost flag and AI switch are saved with the game, so each actor starts from what it has (cleared) and an
  actor unloaded mid-leap / mid-grab gets its AI back. INI OoTEnemyBehaviours=1 (0: looks and clips only).
- Built f895eac3ed84, deployed with Skyrim closed (backup OoTBridgeSkyrim.dll.before-behave). Not seen in game:
  every number above is a first guess to be tuned in play.

## 2026-11-30 ~23:50 - A Skyward Sword stamina wheel, switchable with the BotW one in the menu
- User: "make another stamina wheel but in the style of skyward sword, and let you switch between styles in the menu",
  with two reference shots, then: almost-empty should still flash red (Skyward Sword's own doesn't), the gauge sits
  lower (by Link's waist), it drains right to left (what's left when low is on the left), and the slice dividers are a
  slightly darker green, not white.
- tools/make_oot_menu.py `sswheel_sprites`: a lime-slice disc (8 rounded slices, darker green dividers and heart,
  darker rind), a dark 3-degree wedge for the used-up part, and a gold rim lit from the top left with a pointer tab at
  ~1 o'clock. Layout `hud.sswheel` (diameter 0.06 H, 0.035 H left of Link's waist).
- src/oot_hud.inl `DrawWheelSS`: one gauge for all of Skyrim's stamina; the face drawn whole, wedges cover the used
  part clockwise from 12. Lime; under 25% it flashes red (faster under 12%); red pulsing while exhausted (as BotW's).
  UpdateWheel anchors it at 0.5 of Link's height (BotW: 0.85).
- Settings tab: new Kind::Choice (names in `fmt`, "A|B"); "Stamina wheel style" = Breath of the Wild | Skyward Sword,
  INI `[Combat] StaminaWheelStyle=0/1`. The wheel itself still needs `StaminaWheel=1` (the user has it off for
  another stamina mod).
- Built, deployed with Skyrim closed. Not seen in game yet.
- (~00:10) User: "make sure the bubbles have their fire effect too if they didnt already" - only the Red one had one
  (Skyrim's fire aura; Blue had the frost aura, Green the poison one); OoT's are all flaming skulls. Bubble variants
  red / blue / green (export_enemy_nifs.py add_flame: node OoTFlame under Head round the skull, three additive flame
  planes - outer, hot inner, back tongue - generated flame_tongues_d.dds, colours 1.0 0.38 0.08 / 0.25 0.55 1.0 /
  0.35 1.0 0.3); rules Nameless Red / Blue / Green -> variant (no Skyrim fx). The plugin (FlameFrame) turns OoTFlame to
  the camera and flickers it; a doused Bubble's flames go out (in.flameOut), back when they relight.
  "also bubbles dont need to disable links sword": the Blue Bubble's curse removed (its touch stings like the Green's;
  shield_deflect.inl back as it was). The flame texture reworked (ragged tongues, hot core; the first was a round blob)
  and all three planes put behind the face (outer 1.04 x 0.95 m): fire round the skull and above it, its face showing.
  Render work/renders/enemies/bubble_flames.png. Built 2427488ba1f7, deployed with Skyrim closed. Not seen in game.

## 2026-12-01 ~00:40 - Bubble fire like the remake's; Bubbles fall when doused; Tektites hop; the gear's material look on the creatures
- User: "the fire effect isnt right, it isnt fitting the bubble like it does in oot". The remake's Bubbles
  (Effect/Enemy_Bubble_Blue / _Green / _White: Enm_Bubble_*_Barrier02, _Barrier_Glow, BarrierStart / Cancellation -
  particles off a sphere round the skull, Miasma_BarrierEmmision; Red: Enm_BubbleRed_Burn_FireLoop_00, Fire_Loop_Core,
  Fire_Top, Fire_Circle_Mesh) wrap the skull in rising flames; the first export was one big sheet behind it. Now
  add_flame: 11 flame tongues on their own nodes Flame00.. round the skull's outline (OoTFlame faces the camera), each
  standing out from the edge and leaning up (longer at the top: 0.2-0.57 m, 0.24-0.34 m wide, overlapping), a glow
  behind; the flame texture reworked (ragged tongues). The plugin flickers each tongue at its own pace. Render
  work/renders/enemies/bubble_flames.png.
- "bubbles should also be able to fly with Creature Motion but should fall to the ground": Relics' BubbleRace is the
  Ice Wraith skeleton, flown by Creature Motion's [IceWraith] profile (bAlwaysFly; its log counts 31 flyers). Doused
  (shield / tool), a Bubble now drops to the ground below (a leap, 0.25-0.9 s), lies there with AI off (Stun_St+Lp+
  Land) where the sword reaches it, and when its flames relight gets up (Stun_Ed) and Creature Motion has it again.
- "apply the oot behavior to tektites": hops in bursts (130-230 u, toward Link from +-50 deg, sometimes away when close,
  never into a wall; Jump_St+Jump_Lp+Landing), pauses, and from within 240 u a pounce (Jump_2_St+Jump_Lp+Attack_Hit)
  that hurts Link on landing unless his shield faces it. Water skating not done (the leaps land on the ground below).
- "apply the fix the other chat did to links gear to make these creatures look they fit in skyrim": export_enemy_nifs.py
  uses export_item_nifs.py's look="hard" for every opaque / cut-out creature shape: specular and glossiness from the
  remake's roughness map, Skyrim's environment-map shader (cubemap ShinyDull; Ore_Steel for the Iron Knuckle, Stalfos,
  Moblin, Lizalfos, Dinolfos; ShinyGlass for the Gold Skulltula) through a Community Shaders complex-material env mask
  (metal reflects in its own colour with Extended Materials). Glowing-eye shapes keep the glow shader, the Poes' ghost
  stays blended, the lantern goes hard. All enemies re-exported.
- Built 422688282986, deployed with Skyrim closed (backup OoTBridgeSkyrim.dll.before-tektite), all enemy meshes / textures, the
  tektite / bubble clips. Not seen in game.

## 2026-12-01 — The remake's Z-target camera, DoF and vignette (src/lock_camera.inl)
- User: "add in oot's lock on camera when i activate z targetting, that includes the DoF effects", "and possible
  vignetting", "remember the camera also adjusts when it needs to".
- Source: the remake's PlayerCamera actor pack (romfs Pack/Actor/PlayerCamera.pack.zs, zstd pack.zsdic):
  GameParameter/PlayerCameraParamLockOn/{LockOn, LockOn_Child, LockOnHuge, LockOnHuge_Child}. LockOn: RadiusNear/Far
  3.8/5.8 m, LngNear/Far 27/5 deg, LatOffsetNear/Far 7/12 deg (_High same), AtOffsetVNear/Far -0.05/-0.6 m
  (_High -0.2/-0.6), DistMin/Max 1/10 m, TargetHeightMin/Max 1.68/3 m, FramingMaxRatio X 0.6 Y 0.7, FramingMinRatio
  Y -1.0, FovyNormal 50 / FovyHigh 60. Child: radius 3.3/5.0, lat 5/10, DistMax 8. Huge (6-9 m targets): radius 4,
  lat -12/-6 (camera low, looking up), AtOffsetV 1.1/0.6, Dist 4/12. Chase RadiusMax 10 m.
- No lock-on DoF preset exists in the data (agl/DepthOfFieldParam: Artwork, IconCapture, MainField, Tapestry, UI,
  Viewer; MainField: far DoF only, vignette black alpha 0.75 but EnableVignettingColor False).
- Camera: orbit spot round Link from those presets (distance and target-height blends, Huge from 4.5-6 m tall), the
  side kept per target; backs off up to 10 m until both Link and the target fit the remake's framing box; eased
  (LockCameraSmoothing 0.10 s), then pulled in front of walls (CastIgnoringActors from Link's head, not eased).
  aim_camera.inl's TpsHook places it (lock-on first, aim view over it); FollowCamera looks from it at the point between
  Link and the target (+AtOffsetV). Swings in / out over LockCameraBlend 0.25 s.
- DoF: Skyrim's image space DoF via ImageSpaceManager overrideBaseData (copy of the current base data, DNAM replaced:
  strength LockDOFStrength 0.8, distance camera-target + LockDOFMargin 150, range LockDOFRange 1400, sky blur radius
  step LockDOFBlur 3); also written into the frame's composite. Once per lock, 0.5 s in, the log says whether the
  rendered DoF matches ("lock camera: DoF check"). The user's SkyrimPrefs has bDoDepthOfField=1. Released on save/load.
- Vignette: menu.dds "lens vignette" (the remake's Vignetting_00 made whole), black at LockVignette 0.5, under the HUD.
- Settings tab (Combat): Z-target camera, Z-target depth of field, Depth of field strength, Z-target vignette.
- Built, deployed with Skyrim closed (DLL + the new INI block inserted into the deployed INI after LockPitch; the rest
  of the user's INI untouched). Not seen in game.
- (~01:20) User: "those flames look even worse the flames should complely cover the bubble", a reference of the remake's
  Red Bubble (the skull inside a fireball aura, flames high above and round it, its face and blue eyes showing), then
  "still not completely covering them" and "the flames make it hard to see the bubble". The aura is now the remake's
  own looping flame, Fire_DekuStick_Loop_01_Fia (romfs Tex -> work/bubblefx/png via BntxDump; 12 frames, R heat, G the
  flame's body), coloured per Bubble (white only at the hottest -> its colour -> dark edge; edges of the frames faded)
  into a 4 x 3 atlas bubble_fire_<red|blue|green>_d.dds. add_flame: 7 sprites Puff0..6 under OoTFlame, each with the 12
  frames as child quads: a 1.0 x 1.45 m flame behind it all, one behind each wing, one rising off the top, three faint
  ones in front over the jaw and wings (brightness 0.16-0.18; behind 0.75-0.85). The plugin plays each at 20 fps from
  its own phase (one frame shown), breathing. Render work/renders/enemies/bubble_flames.png. Built 8494da01482a, deployed with
  Skyrim closed. Not seen in game.
- (2026-12-01) User: "hookshot/longshot is pulling me up objects like intended but its always doing it when possible, i
  just want it to take me all the way up if i aim at the top with the longshot". The wall lift (item_tools.inl
  PlanWallLift) reeled Link up any upright face with a top within HookshotWallLift (1500) units above the claw.
  HookshotWallLift is now 200 (code default, repo INI, deployed INI; backup OoTBridgeSkyrim.ini.before-liftaim): the claw
  has to bite within ~200 u under the top edge (aimed at the top) for the lift; hooked lower he hangs at the claw
  (FreeClimb's chance) and drops as before. INI-only change in game (no DLL rebuild). Not seen in game.

## 2026-12-01 — Talk focus: OoT's Z on a friendly NPC (plugin.cpp lock-on, reader StickTurn)
- User: "add some type of function like in oot where in can focus on a non hostile npc without bringing up my shield or
  the ztargetting arrows, mostly for conversation purposes", "it should use the same button as the regular z
  targetting", "thats how it already works in oot, they use the same button".
- Z with no enemy to target (LockNPCs=0) focuses the best actor Link can talk to (not hostile, race AllowPCDialogue,
  within LockRange / LockAngle, line of sight; followers included); a second Z moves to the next one. Enemies always
  win. g_lock.talk: the lock-on camera / DoF / vignette, Navi's talk colour (green) and her Wait clip; no lock-on arrows,
  no enemy bar, no tool homing (item_tools LockedOn), no Skyrim block (GuardTick). A friendly turning hostile becomes an
  ordinary Z-target. INI / Settings tab TalkFocus=1.
- The shield is OoT's own (the remake raises it on ZL), so host flag kTalkFocus (protocol.h 1<<5) has the reader's
  StickTurn feed OoT an exclusive left stick (the input hold the menus use), so ZL shouldn't reach OoT. Unverified that
  the exclusive stick holds buttons: the log says "talk focus: OoT's shield UP/down N s in" once 0.4 s into each focus.
- Built, DLL + INI line deployed with Skyrim closed. The running reader needs a restart for kTalkFocus. Not seen in game.

## 2026-12-01 ~00:30 - Keese hybrid behaviour; the Blue Tektite on water; paralysis holds Link's pose
- User: "now work on the other tasks, i was also wondering if keese could have some type of hybrid behaviour between how
  they're set up now and in oot".
- Keese (oot_behave.inl Keese): Creature Motion still flies them, Relics' AI still paths them. Out of a fight and far from
  Link, one perches on a wall near it (a ray finds a wall within 450 u; Land, then Wait loops; AI off, back to the wall)
  until Link is within 650 u, it's hurt or a fight starts (Takeoff_Wall_St+Takeoff_Wall). Flying, the model flutters
  about the actor (in.extra: a few sines, 3-14 u; new Inst::extra offset in oot_enemies.inl). In a fight, every 3-6 s
  from 180-750 u: a dive at Link's chest (Attack_St+Attack_Lp) -> on arrival Attack_Ed and its element - Fire burns
  (hitreact Burn; then its flames are gone: StopFx, as in OoT), Ice freezes, Thunder shocks, plain bites (Jolt) - or
  Attack_Miss + clang off his raised shield; then Escape up and back (260 u, +160). A blow it survives knocks it out of
  the air half the time: down to the ground (Stun_St+Lp+Land), 2.5 s, Stun_Ed, flying again.
- Blue Tektite: a hop whose landing is water (TESObjectCELL::GetWaterHeight above the ground) lands on the surface and
  sits there (AI off so it doesn't sink; Wait_Water) until its next hop; the Red Tektite never hops into water.
- Paralysis / grabs hold Link's pose: hit_react.inl (idle since 23:11) got Paralyze(secs) / Unparalyze() - its Freeze
  (the pose snapshot) without the ice shader or the ice break; link_freeze.inl calls it for a paralysis, a ReDead's bite
  and a Like Like's swallow, and ends it when he taps free.
- Built 2992aabf5d8a, deployed with Skyrim closed (backup OoTBridgeSkyrim.dll.before-keese), keese / tektite clips. Not seen in game.

## 2026-12-01 ~00:15 - Link's outfits on the tools' material look
- User: "can you do these style of fixes to link and his outfits, let me see a render of them before you actually
  implement them though"; approved from before/after renders ("sure, i honestly dont see much difference though").
- convert_textures.py look "hard" (default now; OOTR_LINK_LOOK=cloth = old): outfit materials (not skin, face, hair,
  eyes, brows, lashes, teeth, feather; not the woven cloth bake_cloth_tile.py bakes - adult Mt_Angin, child Mt_Cloth /
  Mt_Cloth_Pants, TILE_BAKED) get specular SPEC_HARD x smooth^2.5 (cloth stays matte, leather / fittings sheen), metal
  x smooth, and a <mat>_m.dds CS complex-material env mask (metalness 0.8 x Mtl), "env_mask" / "gloss" in
  materials.json. export_oot_skeleton_nif.py apply_hard_look (env-map shader, Ore_Steel cubemap; child via the same
  write_shape) for new builds.
- The deployed adult NIF was built by hand with env settings the one-click build doesn't set (Simple Tunic clothing
  DAE, tunic DAEs), so new tools/apply_link_look.py patched the built linkadult_oot.nif / linkchild_oot.nif in place
  (PyNifly load + save checked: same 543 / 449 blocks, types, sizes, strings; geometry, skin, nodes unchanged after):
  25 adult shapes (Kokiri, Goron, Zora outfits, boots, gloves), 8 child; 70 texture files from work/linklook. Tunic
  matdumps regenerated into work/linklook_<Kind>_matdump.txt.
- Note: bake_cloth_tile.py is not in the one-click build; a full rebuild would lose the tunic weave (pre-existing).
- Deployed with Skyrim closed (NIF backups .before-linklook; repo backups work/linklook/backup). Not seen in game.
- Follow-up, user: "i should be able to start a dialogue with the lock on camera, and then let go of the trigger and i
  should stay in that camera mode until the dialogue ends". UpdateLockOn: with a lock (talk focus or any) up when
  Skyrim's DialogueMenu opens, g_lock.dialogue holds it on the speaker (MenuTopicManager speaker / lastSpeaker; the lock
  moves to them if it was on someone else) whatever Z, the pad (Skyrim's during dialogue), range or sight do, until the
  menu closes ("lock-on: released (dialogue over)"). The mapping isn't turned meanwhile. Navi keeps her talk colour.
  Built and deployed with Skyrim closed; not seen in game.

## 2026-12-01 - The remake's masks on d-pad up (Equipment tab "D-pad Up" row), Relics of Hyrule's masks, Mask of Truth
- User: "can you port over the mask system from oot, it will also need a menu that lets me unequip the lens of truth so
  it will be triggered with dpad up, these masks will also work as replacers for the relics of hyrule masks".
- The remake's own system (GameData, hashed names checked): PlayerStatus.EquipHeadArmor (String64) names what OoT's
  d-pad up puts on - Armor_GlassTruth (the Lens) or Armor_Child_Mask_<Keaton|Skull|Spooky|Bunny|Goron|Zora|Gerudo|
  Truth|Amiibo0|Amiibo1> ("" nothing); PlayerStatus.IsActiveHeadArmor is set while it is on; IsGet.Armor_Child_Mask_*
  owned. No AnotherEraEquipHeadArmor exists. Amiibo0 = "Fairy-Kid Mask" (N64 Link face), Amiibo1 = "Princess Mask".
- Reader (tools/ootbridge_reader.py ItemWatch): _head publishes headValid / headArmor (0 nothing, 1 Lens, 2+k mask) /
  headActive / masksOwned (items.h, appended at +3744; block 3752 bytes); request "head <GlassTruth|Mask_<kind>>"
  (owned; masks child only) is written by _head once d-pad up's armor is off (as the boots). Age guard: adult Link with
  a mask on d-pad up -> the Lens (or nothing), the child's mask put back when he is a child again.
- Plugin: item_menu.inl Equipment tab re-laid (EquipCellPos): boots + tunics on one row, "D-pad Up" rows (Lens + ten
  masks, six to a row), d-pad walks by nearest cell; RequestHead / DpadHead / HeadOn / MaskOwned. menu_ui.inl
  DrawEquipment draws it (gold = on d-pad up, "Worn" while on). oot_hud.inl: d-pad up shows the slot's icon, lit while a
  mask is on. New masks.inl: Worn() (OoT's d-pad up mask while following, else a Relics of Hyrule mask the player
  wears); Relics of Hyrule's Keaton Mask 3AE702 / Mask of Truth 3A95F7 (MaskofTruthKeywordRoH: Gossip Stones) / Zora
  Mask U 785742 (water breathing) put on with OoT's (added while worn when the player has none, taken back; taken off on
  saving); the Mask of Truth's thoughts on the crosshair actor (relationship rank via GetRelationshipRank conditions,
  bounty, lenstruth::SecretKind, animals). item_models.inl: mask_<kind> on Head_2 (x MaskAdultScale on adult Link).
  outfit_look.inl: remark condition "mask" (none / any / kind); OoTBridgeRemarks/10_Masks.json (44 lines).
  INI [Masks] MasksRelics, MasksRelicsWorn, MaskTruthThoughts, MaskTruthSeconds, MaskAdultScale.
- Models: tools/export_item_nifs.py HEAD_ITEMS mask_<kind> (child armor, rigid in Head_2's bind frame like the Lens;
  previews work/masks/preview: faces +Y, as the Lens). Icons + names: make_oot_menu.py icon_names.
- Gotcha: export_item_nifs.py rewrites OoTBridgeItemModels.json without the keys later tools add (drops, hook_parts,
  nocked_arrow, the slingshot band entry): run alone it drops them. Restored from the deployed copy + the mask entries.
- Relics of Hyrule has no Skull / Spooky / Bunny / Goron / Gerudo mask (searched every plugin in MO2).
- Built a5bc3c1c5bfc, deployed with Skyrim closed (DLL / ItemModels backups .before-masks; INI [Masks] inserted).
  The running reader must be restarted for the head armor fields. Not seen in game; OoT's d-pad up taking a written
  EquipHeadArmor without a pause is unverified (the boots work that way).

## 2026-12-01 ~01:00 - Rupees solid gems; Nayru's Love from the remake's own effect; a stronger Link look drafted
- Rupees (user, with a photo of the remake's blue rupee: "you shouldnt really be able to see through them"): opaque
  (GLASS alpha 1 = drawn opaque, env 1.0, full specular), metalness 0.45 so reflections carry the gem's colour, deeper
  colours (export_drop_nifs.py RUPEES green 0.10/0.80/0.18, blue 0.10/0.28/1.00, red 0.95/0.07/0.07), glow 0.4.
- Nayru's Love (user: photo of the remake's, "can you get the actual nayrus love effect from the game files", "it is a
  diamond"): read romfs/Effect/Item_NayruLove.vsetb (emitters magic_in_01, magic_edge_01, magic_out_01, sp, bg; textures
  Noise_Perlin_Nayru_00_Fc, Noise_Abstract_01/07_Fi, Noise_Fog_Remapped_00_Fi, Noise_Abstract_Distortion_00_Ice/Light_Dst,
  Shape_Gradation_Square_00_Disc_Fi). Its mesh Shape_Octahedron_NayruLove_Mesh_01_Sphere (340 verts at 0x635F0, UV0
  0x645E0, 576 u32 tris 0x61AF0) is an octahedron-topology sphere with a lat-long UV0; the diamond comes from the
  shader and the HardEdge normal map's eight-face layout - so export_nayru_nif.py builds that diamond exactly on the
  normal map's layout, bigger (HALF_W 1.25, HALF_H 1.7 m adult; plugin k 0.82 young Link, at the waist). Two shapes:
  NayruLove_Glass (BSLightingShaderProperty glass: alpha 0.2 pale cyan with the Nayru noise, ShinyGlass cubemap,
  glossiness 180, specular 2, double sided, no depth write) and NayruLove_Crystal (effect shader, additive: face-border
  lines + glow on that layout, falloff). oot_magic.inl fades both (glass materialAlpha), drifts the glass noise.
  The remake's distortion (refraction) and in/out dissolve are not ported. Render scratch nayru_compare.png.
- Link "strong" look drafted only (convert_textures.py OOTR_LINK_LOOK=strong -> work/linklook_strong): smoothness lifted a
  quarter, dielectric specular smooth^1.6, env kept at the deployed level (the first draft's 0.8 dulled the leather).
  Not applied - waiting for the user's OK.
- Built 9cb55394bc0e, deployed with Skyrim closed (DLL and nayru_love.nif .before-nayru), rupee drops and textures,
  Nayru NIF and textures. Not seen in game.
- Majora's Mask: not in the remake's files (every Tex / UI colour texture decoded and ranked by its colours, salesman,
  tapestries, text, Longshot mods: none). Dropped at the user's word ("give up on majoras mask"). Scratch:
  work/masks/majora (thumbnails of every decoded texture, colour scores).

## 2026-12-01 ~01:10 - Link's stronger outfit look applied
- User: "Yes, apply it" (the "strong" draft with the leather colour kept). convert_textures.py's default look is now
  "strong" ("hard" / "cloth" = the earlier ones). tools/apply_link_look.py --from work/linklook_strong put the 70 textures
  in place and re-patched linkadult_oot.nif (25 shapes; glossiness raised on 24, e.g. belts 54 -> 71, boots 38 -> 56) and
  linkchild_oot.nif (8); geometry and skin unchanged, every texture present.
- Deployed with Skyrim closed (NIF backups .before-linkstrong; repo backups work/linklook_strong/backup). Not seen in game.

## 2026-12-01 - Music: no Saria's Song in the wilds, less repetition

User: "can you remove sarias song from the overworld, also overworld tracks seem repetitive".
- Out: the remake's BGM_LostWood and TotK's "Lost Woods" (both Saria's Song). BotW's "Maze Forest" (the Lost Woods
  fog theme) stays: it doesn't quote Saria's Song.
- Repetition: the remake's loops were 240 s (a 30-60 s body 4-6 times in a row), now 150 s; every region shared the
  same three field themes (half of each list), now two field themes and 9-16 region tracks each (31 more: BotW Hyrule
  Castle Town / Lon Lon Ranch / Great Deku Tree / Sheikah Tower / Zora's Domain day, TotK's eight "Outside a Shrine"
  themes, sky fields, Light Dragon, Skyview Tower, Dragonhead Island, Gerudo Ruins, Intense Heat, Lookout Landing for
  towns); Skyrim's 30 s silent spacer after every two tracks (`_spaced`). Only tracks some music type plays are built
  now. 143 tracks, 599 MB.

## 2026-12-01 - Mirror Shield: the witches' beam bounce for sprays; Link held in his guard; the beam hurts all it touches
User: "what about the deflect function i asked you to add for spray type attacks, where link reflects it like the beam in
that boss fight with the two witches" (it only bounced inside the 0.3 s timed window, answering with one Firebolt /
Ice Spike / Lightning Bolt), then "Yes, rework it", then "when redirecting the beam link should do the correct
animation and should be stuck in place, that beam he redirects should damage anything it touches".
- src/mirror_shield.inl: MirrorShield=3 now bounces sprays and beams the whole time the shield is up (MirrorSprayHeld=1,
  the witches' first phase); missiles keep the timed rule, and a held shield still absorbs them (second phase).
- The stream (EmitStreams): while the spray touches the shield (contact from CheckAbsorb / CutStreams within
  MirrorStreamGap 0.3 s), Link casts the caster's own spell (Flames, Frostbite, Sparks...) at his aim every
  MirrorStreamEvery 0.1 s (Z-target, else the nearest foe in front, else the caster). MirrorStream=0: the old bolts.
- The beam's damage (HurtAlongBeam): every actor but Link and his mount within MirrorBeamRadius 60 (+ its bounds) of
  the line from his shield to the aim, up to the spell's projectile range (MirrorBeamRange 2000 at most), in his line
  of sight, takes the spell's hostile value-modifier damage per second x MirrorBeamPower for the time since the last
  cast, after element and magic resistance (each capped at 85 %). The casts then carry hostile effectiveness 0 (they
  draw the beam and turn the one it reaches on Link). MirrorBeamDamage=0: the casts do the damage themselves.
- Held in place (SetHold, MirrorBeamHold=1): following, new host flag kStickHold (protocol.h 1<<6) has the reader's
  StickTurn feed OoT a neutral exclusive stick while its buttons pass, so R keeps OoT's own guard (Guard_Crouch; Z+R
  its standing shield guard) and Link can't step away; lowering the shield lets go. Follow off: Skyrim's block pose,
  its movement handlers refused (g_holdMovement in plugin.cpp) and moveInputVec zeroed.
- Log lines "mirror shield: ... bounces off the shield", "goes at", "hits X", "ends", "Link holds the beam";
  reader "stick turn: stick hold on/off".
- Built clean, deployed with Skyrim closed (DLL FF5F1572F5F5, backups .before-mirrorstream for DLL and INI; new keys
  inserted after MirrorShieldBreath in the deployed INI). The reader needs a restart for kStickHold. Not tested in
  game: whether a concentration spell cast from code every 0.1 s draws a smooth stream is unknown.

## 2026-12-01 ~02:00 - The remake's hit effects on Link's sword hits (src/hit_fx.inl)
- User: "can your work on porting the hit effects from links attacks to skyrim".
- The remake's sets (romfs/Effect/static.vsetb; each emitter's name and textures read from the PtclBin's reflection data,
  method in work/hitfx/README.txt): RctHit_Damage_00 = spark_after / spark_stop_unite / spark_stop_outer
  (Spark_Line_01_Fi streaks) + spark_chip (Spark_Chip_01_Fi); RctHit_Damage_Lethal_00 = those sparks +
  flare_line_dir_bill (Flare_Burst_00_Fi x Noise_Abstract_12_Fi) + flare_burst_add (Flare_Radial_00_Fi) + light
  (_noslow adds flare_burst_center, Flare_Radial_03_Fi); RctHit_Ineffective_Enemy_00 = ripple (Liquid_Specular_00_Fi),
  flash_Circle (Glow_Sphere_02_Fi), flash_flare (Flare_Radial_04_Fi), impact_lens (Flare_Lens_00_Fi);
  RctHit_Ineffective_Ground_00 = impact_ (Flare_Radial_Impact_00_Fi), spark_flare (Glow_Sphere_00_Fi), Smoke /
  Smoke_jet (Smoke_Thin_00_Fca, 8 frames), light. Vfx3 colours / counts / speeds not decoded: OoT's hit-mark colours
  from memory (white-yellow core, orange sparks; white-blue for no effect), timings by eye from the preview.
- New tools/export_hit_fx.py -> meshes/oot/fx/sword_hit.nif (Line_00..11 streaks along +Y, Chip_00..07, Burst, Add,
  Dir, Lens, Circle, Star4, Ripple, Impact, Glow, Smoke_00..07; additive white textures tinted at run time, smoke
  alpha blended) + textures/oot/fx/hit_*.dds. build_assets.py step items extracts the 13 textures and runs it.
- make_drop_sounds.py TOOLS "ReactionHit": SE_ReactionHit_HitSword00, _HitSwordCritical, _Mukou_Metal00,
  _HitObj_Stone00..02 -> sound/oot/items (itemtools::ToolSound).
- New src/hit_fx.inl (hitfx): blade_hit.inl's Strike now passes where the blade met the body (closest points of the
  blade sub-step and the body capsule, on the body's surface) and the swing direction; the hit is held up to 0.12 s for
  Skyrim's TESHitEvent from the player on that target: kHitBlocked -> the Ineffective_Enemy flash + Mukou_Metal;
  else dead / health <= 0 -> Lethal + HitSwordCritical; else Damage (sparks, a small flash and light) + HitSword00.
  No engine melee hit (DoDamage path) resolves next frame. Great Spin reach-only (magic) hits show nothing; fists and
  the reach-cone fallback (BladeHitbox=0) neither. Sprites: streaks axial-billboarded along their flight with drag,
  chips falling, flares camera-facing with roll; point lights as bomb_fx.inl; at most 12 effects alive.
- Wall strikes: while the blade's sweep is active, rays prev tip -> tip and grip -> tip through CastIgnoringActors;
  a hit on a non-floor surface (|normal.z| <= 0.7), once per attack and only if no body was struck -> the
  Ineffective_Ground effect + HitObj_Stone0x.
- INI [Combat] HitEffects=1, HitSounds=1, WallSparks=1 (repo + deployed INI; Skyrim's own impact blood/sound unchanged).
- Built 81ef0b784347 (DLL+PDB in work/crash_builds/81ef0b784347). NIF, DDS, WAVs and INI keys deployed to
  "OoT Bridge (test)"; the DLL NOT deployed: Skyrim was running. Preview: work/hitfx/preview.png. Not seen in game.
- 2026-12-01, from the user's in-game shot (gauge left of Link, on his shield): "it should be on the right side and
  further away from the character, the same distance as the botw one" -> `hud.sswheel` x offset 0.15 H right (BotW's
  `hud.wheel` value), still at waist height. OoTBridgeMenuUI.txt regenerated; DLL rebuilt (fallback default only) but
  not copied, Skyrim was running - the layout file alone moves it after a restart.
- Follow-up, user: "link is trying to draw his shield when using the dialogue lock on he starts and stops the shield
  animation over and over again". Log: "talk focus: OoT's shield UP" for ~25 ms every ~0.43 s - so the exclusive stick
  does hold OoT's buttons, but StickTurn sent each 12-frame stick only after the last one's reply, and in that gap OoT
  read the real pad (ZL). Reader StickTurn now pipelines: QDEPTH 2 sticks of QFRAMES 4 always queued, a new one sent as
  each finishes (also helps kSneakWalk). It logs "stick turn: the queue ran dry N times" from the replies' frame numbers,
  or "queue held for the last 5 s" during a talk focus. A second reader (started by me before OoT, never connected)
  had been writing an empty guest state once a second; stopped. One reader now runs in the Terminal tab "OoT reader".
  Not seen in game (Skyrim was closed).

## 2026-12-01 - Deku Nut burst at Link's feet
- User: "deku nut effect appears too far away from link". The burst (and its stun area) was 200 units ahead, 60 up;
  now 60 ahead, 30 up, from new INI keys DekuNutDistance / DekuNutHeight ([Tools], item_tools.inl).
- Built 732449d41fad, deployed with Skyrim closed (DLL and INI backups .before-nutdist; keys inserted after
  DekuNutRadius in the deployed INI). Not seen in game.

## 2026-12-01 ~02:10 - FreeClimb: Link froze at cliffs; the climb as automatic as the mantle
User: "sometimes when running up towards a cliff and not pressing any input link will just stand completely still and
stop playing animations, also would it be possible to bind links climbing animations like how we have our mantle system
set up, if its too high for an oot style mantle it would activate free climb".
- Log 01:28-01:55: the mantle -> FreeClimb chain already ran (01:45:04 mantle onto a 2.34 m ledge; 01:45:10 a taller rock
  face: handover, the bridge's keyboard chord, caught on try 2 after 1.85 s, climbed, "Released: descending reached
  ground"). Two freezes: (1) FreeClimb refused try 1 / 3 ("Climb entry rejected: body clearance blocked", rock
  RockCliff02) and the bridge waited out FreeClimbCatchSeconds 2.5 s with OoT's input held - Link stood still; (2) 01:46:17
  "FreeClimb took the player" with gravity 0 for ~0.8 s while Link ran up a slope - FreeClimb's log has NO line that
  minute: another false gravity reading, follow paused ~0.75 s. (The 01:50-01:51 "brain stale" lines were the item menu
  pausing Skyrim, not cliffs.)
- Detection: once FreeClimb's log is readable (g.logLive) only its own lines count - "Character rig attached" / any
  "Motion a -> b" (b != 0) on, "Released:" / "Pose release:" / "Motion a -> 0" off; gravity normal 2 s clears a missing
  release; zero gravity >= 1.5 s still counts (a grab it didn't log). No log: gravity >= 0.45 s as before.
- Refusals: "Climb entry rejected: why" during a handover is counted and logged; try 2 starts right after a refusal
  (>= 0.65 s, after try 1's keys are up) instead of at 1.3 s; refused twice, or both tries done and 0.4 s with no catch,
  -> follow resumes at once (2 s cooldown on walls). FreeClimbPushSeconds 0.35 -> 0.25 (code and both INIs; the mantle's
  push is 0.2). Built clean, deployed (.before-logdetect). Not tested in game.
- Follow-up (user: "can you add an option to replace skyrim impact sounds with oot ones?", "this should be toggable on
  and off in the custom menu"): ReplaceImpactSounds=1. hit_fx.inl hooks BGSImpactManager::PlayImpactDataSounds at its
  entry (ID 35317 / 36212, SkyrimSE+642610 on 1.7.104, prologue 48 89 5C 24 08 checked against the exe; stub + branch
  like hitreact's KnockExplosion hook; trampoline 128 -> 192). blade_hit.inl's Strike calls hitfx::ExpectHit right
  before Skyrim's hit: for 0.4 s, impact sounds within 200 u of the contact point or the target's middle are not played
  (flesh hits, shield / weapon blocks); the remake's sound plays instead (needs HitSounds). The "hit fx:" log line
  counts the muted ones. Hit sounds no longer need HitEffects. Settings tab (Combat): Hit effects, OoT hit sounds,
  Replace Skyrim's impact sounds, Sparks on walls - all live.

## 2026-12-01 - OoT's red damage flash on Link (src/damage_flash.inl), toggle on the Settings tab
- User: "can you add an optional feature where link flashes red like in oot when he gets hit, it should be toggleable
  from the custom menu".
- OoT's Player_Draw: while the invincibility timer runs, Link is drawn under red fog (Gfx_SetFog2 255 0 0, far = 4000 -
  cos(phase) x 2000); the phase steps CLAMP(50 - timer, 8, 40) x 256 binary-angle units per 20 fps frame. Here: every
  BSLightingShaderProperty under g_link.root without Own_Emit gets Own_Emit + emissive (1, 0, 0) x DamageFlashStrength
  x (0.2 + 0.8 x (0.5 + 0.5 cos)) for DamageFlashTime s with that phase step (~2.3 -> 3.1 pulses a second); the shapes'
  own colour / multiplier / flag restored after (properties held by NiPointer, so a model swap mid-flash is safe).
  Shapes already self-lit (Master Sword glow shells, a charged Mirror Shield) are skipped, so their own code keeps them.
- Triggered by hitreact::Start (every reaction: Skyrim hits, oot_behave's OoT-enemy attacks, falls, knockdowns) and by
  any unblocked TESHitEvent that took health even with no reaction (climbing, riding, the quiet window).
- INI [HitReacts] DamageFlash=1 / DamageFlashTime=1.0 / DamageFlashStrength=0.85 (repo INI; appended to the deployed
  one); Settings tab: Combat > "Red flash when hurt". Built clean; deployed with Skyrim closed: DLL 38af091f
  (.before-damageflash; DLL+PDB work/crash_builds/OoTBridgeSkyrim-damageflash.*). Built from disk with the other
  sessions' current work. Not tested in game.
- Deployed (Skyrim closed) DLL cae425d3b9bd (DLL+PDB work/crash_builds/cae425d3b9bd; backup .before-hitfx). Note: the
  damage-flash session's deploy at 02:03 (38af091f) and mine landed in the same second, and that DLL had been compiled
  just before damage_flash.inl's include reached plugin.cpp (no "damage flash" strings in it). cae425d3 is rebuilt from
  disk at 02:07 and contains both (checked: damage flash and the impact sound hook strings are in it). Not tested in game.
- Shorter, no pulse (user: "the red glow should last much shorter than that like it does in oot", "no clue why you made
  pulsing effect"): one flash - full red (DamageFlashStrength) at the hit, faded out (x u^2) over DamageFlashTime, now
  0.3 s (was 1 s of OoT-timed pulsing; the repo and deployed INIs say 0.3). Deployed with Skyrim closed: DLL 545bd85e
  (.before-shortflash backups of DLL and INI; DLL+PDB work/crash_builds/OoTBridgeSkyrim-
  shortflash.*). Not tested in game.
- 2026-12-01: the top-centre target bar is gone (user: "you are giving a full healthbar to any named NPC, thats not
  what i wanted just boss enemies, everything else should have just a floating healthbar"). Non-bosses: floating bar
  only (now also while Z-targeted, hit by Link, or hurt lately); bosses: the boss bar. OoTEnemyBar removed from the code,
  both INIs (repo + deployed) and the Settings tab; layout hud.enemy dropped. Built and deployed (DLL, menu.dds, OoTBridgeMenuUI.txt).
  Not seen in game yet.
- Follow-up, user: "link attempts to draw his shield once as soon as pressed then another time when held". Reader log:
  "queue held" every 5 s (the pipelined hold works); no Skyrim guard lines - both draws are OoT's: it reads the pad
  itself and sees ZL before the host decides on a talk focus and the reader starts holding. New host flag kTalkReady
  (protocol.h 1<<7; 1<<6 went to the Mirror Shield's kStickHold meanwhile): the plugin sets it 10x a second while no
  lock is up, no enemy qualifies and PickTalkTarget finds someone. The reader then polls XInput's left trigger every
  2 ms (connection opened ahead) and starts the talk hold at 6/255, before Longshot counts ZL; kTalkFocus follows, or
  after 0.35 s it lets go until the trigger is up. The plugin now logs every OoT guard change during a focus, in ms
  from the press with the guest frame ("talk focus: OoT's shield UP/down N ms after the press").
- Note: exclusive `stick` evidently holds OoT's buttons too (ZL kept from OoT for whole focuses) - kStickHold's comment
  assumes buttons pass with it.
- Built; reader restarted (Terminal tab "OoT reader"); the DLL deploys automatically once Skyrim is closed.

## 2026-12-01 - Steep slopes (user: "link can seemingly just jog up mountains")
- Cause: follow's CheckStep only refused walls (knee/chest rays, lifted by the rising ground ahead) and risers over
  MaxStepUp; a hillside rises a few units per frame-step, so any slope up to ~60+ degrees was walkable.
- Fix (plugin.cpp): the step's ground ray now returns its normal. A step that climbs (grade over 0.25, so walking across
  or down a slope stays free) onto ground steeper than MaxSlopeDegrees (INI, default 50; 0 = off; stair helpers exempt)
  is a wall - the usual slide steers along it and the mantle / FreeClimb get their look. Standing on such ground slides
  Link down it (SlopeSlide=1; 900 u/s^2 to 450 u/s; off an edge = g_fall). Follow log line counts "wall N (steep N)";
  "slope: Link slides down ..." logged on each slide start (first 20).
- Built; INI keys added to repo + deployed INI; DLL waits for Skyrim to close (background copy).
- ~02:30 Test (user: "i triggered it but link got stuck in i couldnt climb up or down despite being in the animation").
  02:18:30 the hookshot onto a bare wall (Architecture STAT) handed over, the keyboard chord grabbed in 0.48 s (FreeClimb:
  "Attached ... Entry animation: slot=ledgeCatch ... explicitAirCatch", Motion 0 -> 19 -> 1) - then FreeClimb logged
  "Traversal input: keyboard": a climb grabbed with the keyboard chord reads only the keyboard, so the pad's stick did
  nothing (player position unchanged for 14 s; Wall_Climb_Wait). No freezes, no false grabs, the mantle fine (2 ledges).
  Now: its "Traversal input: keyboard|gamepad" line is read; while it climbs on keyboard input the bridge passes the
  pad on through SendInput (RelayTick, XInput read directly): stick past 0.35 -> [Controls] Forward / Backward / Left /
  Right, LB -> RunModifier, Y -> Hop (down / up on changes; all up off the wall and on End); B as well as L3 pushes off
  (Backward + Hop) on keyboard climbs. Built, deployed (.before-padrelay). Not tested in game.
- ~02:45 Mantle too eager (user: "the regular oot mantle activates too easy, sometime in combat i am accidentally
  triggering the animation to walk up on a ledge near me, you should have me intentonally walk into the object for a
  short amount of time to trigger it"). MantleConsider started on 0.2 s of push, at once on any jump (g_jumpLift > 8 -
  OoT's sidesteps, backflips and jump attacks lift Link too: e.g. "ledge 78 u ... jumping -> Stair_HandClimb_90cm_Sword"),
  or at once on a running vault. Now: MantlePushSeconds (new [Parkour] key, 0.5; both INIs) of continuous push; the
  jump / running-vault shortcuts only out of combat (sword away and no Z-target, g_lock.active). FreeClimb's handover:
  the jump shortcut not while Z-targeting either (sword out already refused it). kMantlePushSeconds removed. Built,
  deployed (.before-mantlepush). Not tested in game.

## 2026-12-01 ~02:50 - "OoT Remake Look" preset for Open Shaders (tools/make_cs_preset.py)
- User: "could you make a community shades preset that resembles oot remake visuals (lighting, tonemap, ect.)", then
  "i think open shaders would be a better baseline" (Open Shaders = alandtse's CS fork, Nexus 180419, v2.25.0, source
  github.com/alandtse/open-shaders).
- Active today is still CommunityShaders_AIO-2026-10-03 (log: CommunityShaders v1-9-0-0, old Overrides/ system) with
  HT Basic PP's SettingsUser.json. HT's grade is a log-space chain (ACEScct, slope 0.2 / power 0.3, shadowsGain 0,
  per-hue desaturation) - the opposite of the remake, so it is not the base.
- The remake's own env files (romfs/agl, gsys; tools/byml5.py): sun dir_main (1.30, 0.945, 0.654) x 41.3, sky
  DynamicColor (0.816, 0.933, 1.0) x 15.5 (sun:sky ~2.7:1), bloom Threshhold 3.0 / Intensity 0.02, ColorCorrection
  MainField Enable False, CreateAutoExposure False, LocalExposure off, cloud shadow density 0.85, tight SSAO.
- The pack = Open Shaders' "Default Post Processing" pack (Jiaye; OpenDRT "Colorful", exposure per time of day,
  interior/weather/location scene files, image-space forms - all kept) + 15 values: bloom blend 0.4 -> 0.2 with smaller
  mips (threshold 3.0 kept), white point 6500 -> 6800 K, vibrance 1.15, OpenDRT contrast 1.5 -> 1.4 and local contrast
  0.4 -> 0.25, auto-exposure speed 1.5 -> 0.75, Local Exposure / Vignette off, lens flare ghosts 0.3 -> 0.2 and halo
  0.2 -> 0.15, ambientMult 0.32 -> 0.42, SSGI GISaturation 1.0 and AOPower 1.2, cloud shadows 0.85. Every key is checked
  against the base pack (or the feature's NLOHMANN list) because Open Shaders skips a Baseline file with an unknown key.
- Written to X:\MOSKYRIM\mods\OoT Remake Look - Open Shaders (Presets/OoT Remake Look, 217 json). The base pack is read
  from the Open Shaders mod or fetched from the source; nothing of it is in the repo. Not enabled; Open Shaders itself
  is not installed yet (Nexus download is the user's). Not seen in game.
- ~03:00 Open Shaders 2.25.0 is now installed (MO2 "Open Shaders 180419 2.25.0 2026", enabled; the v1.9 AIO disabled;
  HT Basic PP still enabled; not run yet). The Nexus build has no "Default Post Processing" pack - it was added to the
  source after the v2.25.0 tag - so the pack comes from dev and is checked against the installed build: the script
  reads the version from the mod's meta.ini, fetches that tag's src/Features into work/, and drops keys/features the
  build does not serialise (v2.25.0's BaselineManager skips a whole file with an unknown key and warns about unknown
  features). Dropped for 2.25.0: IBL EnableReflectionFallback / ReflectionFallbackDistance, the PhysicalSky and
  ViewAtmosphere files. All 15 OoT values apply. Rebuilt: 215 json. Not enabled in MO2 (MO2 is open), not seen in game.

## 2026-12-01 ~02:50 - Minimap icons: fewer, switchable, Skyrim's where OoT's made no sense; the Map tab works like a map
- User: "the minimap you made feels a bit clutterted with icons, maybe make some of the toggable, also some of the icons
  dont make sense relating to skyrim", then "also the custom map you made in the menu functions nothing like an oot or
  skyrim map, i should also be able to do stuff like place waypoints on that map".
- Minimap (Detailed MiniMap): its [Icons] Show_<kind> switches (also in its own SMF menu, live). New bridge INI key
  MiniMapIcons = the kinds drawn, every other kind switched off; written into DetailedMiniMap_User.ini only when the list
  changes (DetailedMiniMap_OoTBridge.txt [OoTBridge] Icons= remembers the last one), so its menu's switches stay in
  between; "-" leaves them alone. Default enemy,follower,door,destination,quest,chest (what OoT's minimaps show + who
  fights you). Applied by hand to the MO2 overwrite _User.ini too (backup .before-icons) + marker, so it shows next start.
- make_oot_minimap.py: body (Gold Skulltula token), container (Treasure Chest Shop), flora (Magic Bean), fish (Fishing
  Pond), critter (frog minigame) dropped -> Detailed MiniMap's Vanilla icons (skull, bucket, leaf, fish, bug). Kept from
  the remake: pointer, chest, door, enemy, potion, quest, destination, loot. Icons re-copied into "OoT Bridge (test)".
- Map tab (map_ui.inl rewritten): a cursor (LS; the map pans past the edges), snapping onto what it passes when the stick
  is let go, the thing under it named on the scroll banner; RS zooms on the cursor (1-8x); d-pad steps; X = Current
  Location. A on a place you can travel to asks "Travel to ...?" (A yes, B no) -> the menu closes, Game.FastTravel(the
  marker) via the VM (refused in combat / to places not yet travel-discovered, with a notice). A elsewhere sets the
  waypoint (on a place: on it), A or Y on it removes it, Y always sets / moves it. Active quests' targets (questTargets,
  quest->IsActive(), alias refs; indoors via the location's / parent's worldLocMarker) as the remake's gold chevrons.
  The bottom bar shows what A does there.
- Waypoint: world x/y + map, in the co-save (record 'MWPT' through epona_horse.inl's callbacks; cleared on revert). On
  the HUD (compass_ui.inl calls menumap::DrawHud while its compass shows): the remake's archery target on the compass
  bar at its bearing, and over the world when in view, with metres (70 u/m; ground from TES::GetLandHeight once loaded,
  else the player's height). Within 300 u it goes ("Waypoint reached"). Not Skyrim's own custom marker (that needs the
  MapMenu open), so Skyrim's compass / map and Detailed MiniMap don't show it.
- make_oot_menu.py: "map quest" (MapIconArrow), "map pin" (MapIconMiniGameTarget), "map cursor" (drawn ring + dot).
- Built clean (build-mapwaypoint.log). NOT deployed: Skyrim was running (DLL locked). Deployed INI got MiniMapIcons
  (backup .before-mapicons). To deploy with Skyrim closed: DLL, menu.dds, menu_icons.dds, OoTBridgeMenuUI.txt,
  OoTBridgeMenuText.txt. 
- ~03:00 Deployed with Skyrim closed: DLL f5a091909bc0, menu.dds, menu_icons.dds, OoTBridgeMenuUI.txt,
  OoTBridgeMenuText.txt (backups *.before-mapwaypoint). The minimap's [Icons] list was still as set. Not seen in game.
- ~03:05 In game (Open Shaders 2.25.0, HT Basic PP now off; settings in MO2 overwrite): all 12 Baseline files
  loaded at boot, "Active scene preset: 'OoT Remake Look'". User: the pack says "Made for Community Shaders 2.0.0.
  This build (1.9.0) is a major version behind" (the base pack's csVersion; 2.25.0's kSupportedCsVersion is 1.9.0)
  and "the preset also doesnt seem to do anything". The warning is display-only (PresetCompatibility::Evaluate);
  csVersion is now dropped (empty = no check). "Disable Preset" was clicked at 03:00:30 (activePackId "", Baseline
  0 files, PostProcessing set Disabled - a boot setting, applies after a restart). v1's deltas were too close to the
  base (= Open Shaders' own default look) to see, so v1.1 pushes them: white point 7200 K, saturation 1.12 /
  vibrance 1.35, OpenDRT contrast 1.3 / local contrast 0.1 / toe 0.001, exposure +0.5 EV, ambientMult 0.5,
  LinearLighting conversionSaturation 0.92 -> 1.05 (it desaturates every texture). Rebuilt (18 values).
- ~03:00 Top-out (user: "when getting to the top of an object while climbing, link appears at his original climb point
  before doing the animations that pulls him up and warping to the top"). FreeClimb's contextMantle (1.87 s, travel 63.5 u
  in / 133.6 u up) plays most of the climb-over on Skyrim's skeleton and moves the player up late (2026-11-30 log: slot
  42 measured 278 u/s up in a short burst); the model played Up_Ed with Root's translation dropped - on the spot at the
  hang, then a jump to the top. freeclimb_pose.inl: on the switch to Up_Ed (StartTopOut) the player's position / yaw and
  the ledge's top (a ray down 45 u in, from +260 u) are taken; Up_Ed plays over FreeClimb's 1.87 s; each frame the model
  is offset to start + Up_Ed's Root rise / step (as fractions of its rootMotion, 2.0 m up / 0.4 m in) scaled to that
  height and FreeClimb's 63.5 u, minus where the player is now (ModelOffset: x/y/z player-local, / parent scale; the
  hands' wall gap 0 meanwhile; eased out at 10/s after). ApplyLinkPose sets the root's x/y/z from it. Built clean; NOT
  deployed yet (Skyrim running).

## 2026-12-01 - Riding: Epona's legs in step with her speed (the trot glide)
- User: "the movement is just not synced up with epona's animations when she does a trot it looks like shes gliding when her legs go back". Checked the remake's clips (FK of the hooves, scratchpad hooves.py): each gait's root speed matches its planted hooves (trot 2.78 m/s root, hooves back ~2.5; canter 5.60/5.5; gallop 8.33/7.7-8.0). The glide was the 0.85x rate floor (2026-11-29): the trot covers ~100..330 u/s against its own 206, so below ~175 its legs ran faster than she moved.
- epona_horse.inl: the gait plays at exactly speed / the gait's own (0.3..1.6x).
- epona_ride.inl GaitBand: ridden Epona's stick speed is moved into the nearest band where a gait plays 0.85..1.25x (gallop to 1.45x for the spur): walk ~54-79, trot ~175-258, canter ~354-520, gallop ~525-773 u/s. Legs neither crawl nor slide; other horses unchanged.
- DLL 073d048c9c3e deployed 2026-12-01 (backup OoTBridgeSkyrim.dll.before-stride).
  Deployed after Skyrim closed (backup .before-topout). Not tested in game.
- ~03:12 The preset had stayed off: "Done, restarted" was a quit (same session, no Enable), and the saved state listed
  the pack in disabledScenePackIds / disabledBaselinePackIds, which keeps automatic selection off at startup
  (UnifiedPresetCatalog::Select). With Skyrim closed, overwrite/SKSE/Plugins/CommunityShaders SettingsUser.json
  Presets + OpenShadersPresetState.json now have it active/enabled and not disabled (backups .before-ootreenable).
- User: "make sure all the camera settings are turned off for open shaders". The pack now has Lens Flare off too
  (Camera, Depth of Field, Motion Blur, Physical Glare, Physical Lens, Vignette, Border, cinematic_camera were already
  off), and CS Utility's sceneDof / underwaterDof locked at strength 0 (Skyrim's own image-space DoF from weathers).
  No scene file turns any of them back on. Rebuilt (19 values).
- Relaunched 03:12: "Loaded 12 Baseline files", PostProcessing loaded, "Active scene preset: 'OoT Remake Look'" -
  so the pack is active again. User closed the game before any screenshots ("im not ready to test yet").
  Daytime look not seen yet.
- ~03:20 User: "when i said camera effect i meant the literally effects that overhaul skyrims in game camera". In the
  v2.25.0 source the only feature that writes to Skyrim's camera is PostProcessing's Cinematic Camera
  (CinematicCamera.cpp ApplyFOV: sets the world FOV from a simulated lens); the pack keeps it off
  (cinematic_camera.Enabled false, now explicit in REMAKE). Hooks.cpp's sky-reflection fix only reads the camera
  position; the CS menu only suspends the vanity camera while it is open. The image-effect changes from the misread
  are undone: Lens Flare back on (ghosts 0.2, halo 0.15) and CS Utility's sceneDof/underwaterDof locks removed.
  Rebuilt (18 values). Skyrim closed.

## 2026-12-01 - The bomb turns red itself; a stronger blast
- User (screenshot in game): "the bomb has a red glow around it but the bomb itself doesnt gradually turn red like it
  should, also the explosion effects needs to have a bit of a stronger light source and it looks kinda weak still".
- item_models.inl: the bomb's own lit shapes get their emissive driven every frame (red 1/0.08/0.03, mult 1.3 x red^1.3)
  instead of swapping to the red copy (kept only as a fallback): red = smooth pulse on item_tools.inl's flash phase
  (period 1.2 s -> 0.1 s), x (0.5 + 0.5 x fuse progress), plus a steady red building over the last third. BombGlow now
  takes that level (light radius 450, strength 3.5 x level; halo follows). Render scratch bomb_red.png (navy -> tint ->
  red -> glowing).
- bomb_fx.inl blast: light radius 1900 (was 1100), strength 24 (was 8), white-orange cooling to red over 1.1 s (was
  0.75); flash to ~9.5 m at x4 for 0.34 s (was 6.5 m, x2, 0.28 s); fire frames x2.2 -> x1.0 brightness as it cools;
  ring x1.8; export_bomb_fx.py: hotter ramp, the hot core more opaque.
- Built, deployed with Skyrim closed (backup .before-bombred), bomb fx textures. Not seen in game.
- Then "you can turn down the glow radius on the bomb flashing": the fuse light's radius 450 -> 240, the halo 0.7 + 0.25 x
  level metres (was 1.1 + 0.5). Rebuilt, deployed (Skyrim closed; the backup .before-bombred is still the one from
  before this round).

## 2026-12-01 - Bombchus blink red as in OoT
- User: bombchus didn't get the bomb's red ("you applied all these fixes to bombchus as well right?" - "Yes, add it"),
  "use the correct blink settings for bombchus though".
- item_tools.inl: OoT's EnBomChu_Draw blink (zeldaret/oot z_en_bom_chu.c) on the frames left (20/s): a triangle wave
  with a 20-frame cycle while >= 40 are left, 10 frames down to 10 left, 2 frames for the last 10; BombState.chuBlink
  0..1, the remake's SE_Item_BombChu_Blink00 on each peak (make_drop_sounds.py TOOLS). item_models.inl: the bombchu's
  emissive is OoT's env colour (218, 43, 0)/255 x 1.2 x blink, the fuse glow light and halo at its body (0.04 m up).
  The fuse stays the INI's BombchuFuseMs (4000; OoT's timer is 120 frames = 6 s): the blink's stages follow the time
  left, as OoT's do.
- Built, deployed with Skyrim closed (backup .before-chublink), the blink sound. Not seen in game.

## 2026-12-01 - Bomb blasts and the boomerang cut grass and break breakables
- User: "bomb explosions should cut any grass and destroy any objects that are breakable within its explosion radius";
  "also apply the grass fix to the boomerang" - "well apply both fixes to the boomerang".
- grass_cut.inl / smash.inl: Swing's body became Sweep(player, kind, centre, reach, around) - the sword swing calls it as
  before; QueueBlast(at, radius, kind) queues a sweep all round a point, run on the next Tick (main thread). Kinds 5
  "bomb blast" (40 plants / 24 breakables at most), 6 "boomerang". Same rules as the sword: plants per GrassWords,
  owned crops a minor crime, drop tables, regrowth; DEST objects broken (never doors, actors), owner alarm, ootdrops'
  tables. The boomerang's ground-grass pickup roll only every 4th sweep that cut some.
- item_tools.inl: Explode (bombs and bombchus) queues both at the blast over BombRadius (260); the boomerang queues both
  round itself (70 u) every 45 u of its flight, out and back.
- Built, deployed with Skyrim closed (backup .before-blastcut). Not seen in game; logs "grass: bomb blast cut ...",
  "smash: OoT bomb blast breaks ...", "... boomerang ...".

## 2026-12-01 - Heart pickup glow raised
- User: "i cant see the soft glow you're talking about though". export_drop_nifs.py HEART_GLOW 0.3 -> 0.7 (renders of 0.3 /
  0.7 / 1.1: 0.7 reads lit from within and keeps the gloss, 1.1 goes flat). drop_heart.nif rebuilt and deployed.
- Then "is it also a light source? if not make it one but a really weak one, the glow should have no radius to it":
  oot_drops.inl gives each heart pickup a faint red point light at its middle (radius 90 u, strength 0.5; bomb_fx.inl's
  MakeLight / AddLight / SetLight), no halo; at most 6 lit hearts at once; the light goes with the heart (Remove).
  Built, deployed with Skyrim closed (backup .before-heartlight). Not seen in game.

## 2026-12-01 - Young Link's gear size limited to named items; Kokiri Sword and Deku Shield on turning young
- User: "remove swords and shields scaling to young links size unless its the kokiri sword, the razor sword ..., the
  phantom sword ... or the gilded sword from relics of hyrule", then "termian shield, spirit shield, shield of antiquity,
  shield of four swords, mirror shield of the well, mirror shield of termina". plugin.cpp PlaceGear: ChildGearScale (0.72)
  only on gear whose name holds an entry of the new ChildScaledGear (INI, comma-separated, any case); everything else
  keeps its size on young Link. Names checked in RelicsofHyruleDragonborn.esp: the Four Swords shield is "Shield of Four
  Souls"; "Terminan Shield" leaves out "Terminan Hero's Shield"; "Phantom Sword" leaves out "Phantom's Battlesword".
  The remake's true-scale models (Kokiri Sword, Deku Shield, Mirror Shield of the Desert) are unchanged.
- User: "turning into young link will give you the kokiri sword and shield if you do not have it in your inventory
  already or in a personal storage". New child_gear.inl: on g_linkChild false -> true, after the age-switch fade + 1.5 s,
  Relics of Hyrule's Kokiri Sword (0x00D680) and Deku Shield (0x3532BC) are added (equipped into an empty hand) unless one
  (any "Kokiri Sword" / "Deku Shield" by name) is in the inventory or stored: containers the player puts one into outside
  a barter menu are remembered in the co-save (record 'KGST'); in-memory ones that no longer hold it are forgotten,
  unloaded ones count. INI YoungLinkStarterGear=1, YoungLinkStarterEquip=1. Gear stored before this build isn't known.
- Built, deployed DLL + PDB with Skyrim closed (backup .before-childgear); the deployed INI was left as it was (the new
  keys default in code). Not seen in game; logs "young Link's gear: ...".
- ~04:00 Open Shaders + OptiScaler: the frame showed only its 1/1.5 render size in the top-left (OptiScaler's
  winmm.dll proxy intercepts the DLSS/NGX + DXGI calls Open Shaders makes through Streamline). User disabled
  OptiScaler; then "crashing when loading into the inn". No CrashLogger output on 1.7.104 (the newest crash-*.log is
  from 2025, Skyrim 1.6.1170 - ignore it); OoTBridgeSkyrim.log's handler caught it at 03:58:33: access violation in
  dxgi.dll+0x11B5EA <- renodx-dlss.addon64+0x14725 <- CommunityShaders.dll (Open Shaders' present). The RenoDX DLSS
  ReShade add-on (MO2 "ReShade" mod, Root/, added ~03:55) wraps the Streamline swap chain (ReShade.log
  "[RenoDX DLSS] StreamlineSwapchain: wrap accepted") - the same Streamline that Open Shaders uses for DLSS/DLSS-G.
  Fix proposed: take renodx-dlss.addon64 out (Open Shaders does DLSS itself). Not changed yet.

## 2026-12-01 — Object Impact Framework: Link's swings, Din's Fire and bombs hit objects

- User added OIF (AE 1.7.104 build) with Burn The Hay / Burn Those Books / Flammable Alcohol / Fires Off / Fires Hurt /
  Cut Food configs, Grab And Throw, DynamicCandlesNG, Dynamic Things (BOS), Collision Correction, and performance mods
  (Multithreaded Physics NG, Faster Objects, Faster Shadows, LoadAccel, Clean Loading Transitions, PayloadInterpreter).
- OIF reacts to TESHitEvent (HitSink), projectile impacts (arrow / missile / beam / flame / cone hooks), explosions,
  grab / release, activation and destruction stage changes (its PDB). The add-ons' rules match KID keywords given by
  editor ID: firebth, firebearing, firebearingf, firebearingfo (spells/weapons/ammo "*Fire"...), waterbearingfo ("*Ice",
  "*Frost"...). Fire / Ice Arrows already reach it (real Firebolt / Ice Spike impact where the arrow lands).
  Link's swings did not: OoTSwordHit hits actors and smash.inl's DamageObject sends no hit event. Din's Fire and bombs
  hit actors only.
- New src/oif_hits.inl: on OoT's hitbox, every non-actor, non-door, non-destructible object in the sword's reach cone
  (SpinReach round for a spin, max 12) gets a TESHitEvent from the player with the Skyrim weapon in hand (Iron Sword
  when none). Din's Fire (DinsFireRadius) and bomb / bombchu blasts (BombRadius) give everything round them (max 40)
  FireHitBurst=3 hits 0.12 s apart with Firebolt as source (Burn The Hay needs 2-3). Light Arrows aren't fire (user):
  the add-ons' fire keywords are taken off Dawnguard's Sunfire once a game is loaded. hit_fx.inl's sink now takes actor
  targets only (a burst of object hits must not evict a blade hit). INI [Drops] OifHits, OifFireHits, FireHitBurst,
  LightArrowNotFire (added to the repo and deployed INI).
- Lift-and-throw with Grab And Throw is another session's ("Grab and throw object mechanics").
- Built, deployed DLL + PDB with Skyrim closed. Not seen in game; logs "oif hits: ...".
## 2026-12-01 — Underwater NG and Underwater Bubbles with Link's swimming and diving

- User added Underwater NG 1.0.1.4 (visibility, audio, wetness, temperature, disease, buoyancy, a Diving skill with
  perks 0x850-0x856 in UnderwaterNG.esp) and Underwater Bubbles 2.2. Both blow breath bubbles from an art object whose
  NIF attaches to "NPC Head [Head]"; Underwater NG also has drowning bubbles and drips.
- Problem: while following, the hidden Skyrim skeleton stands upright at the player's position, which in water is the
  surface (Link's head is there, his body below). Diving, the Skyrim head is ~1.5 m above Link's: bubbles rose from
  empty water over him. New src/underwater_compat.inl: while Link is in the water (swim::Active or g_bed) the Skyrim
  head node is moved onto Link's Head joint each frame after LinkModelFrame, and put back when he leaves the water.
- Underwater NG's buoyancy drift is undone by follow's SetPosition every frame (Iron Boots do the sinking): no change.
- Deep Lungs (UnderwaterNG_DeepLungsMGEF 0x830) on the player stops Link's stamina-as-air drain, like Water Breathing.
  Its Base swim speed (fBaseSwimSpeedPercent in SKSE\Plugins\UnderwaterNG.ini, read every 5 s) scales Link's swim pace
  (swim::g_baseSpeedMult, plugin.cpp's swim step).
- Both mods loaded = two sets of breath bubbles: logged as a warning; the user picks which to turn off.
- INI [OtherMods] UnderwaterHeadSync, UnderwaterNGDeepLungs, UnderwaterNGSwimSpeed (repo and deployed INI).
- Built clean; the build overlapped the lift-and-throw session's, whose DLL carries these changes - that session
  deploys it. Not seen in game; logs "underwater: ...".
## 2026-12-01 ~04:35 - OoT's lift and throw: pots, barrels, rocks (Grab And Throw's distraction)
- User: "look at the grab and throw mod i added, can you add in the feature to pickup and throw objects from oot when
  holding the interact button ... link holds it over his head and then he can throw it, even at locked on targets and
  will do damage. grab and throw also lets you use thrown weapons as a distraction ... pick and throw objects like
  barrels and pots"; then "once i grab an item it would be RT to throw it just like in oot" and "the throw arc and max
  distance should be the same as in oot as well".
- Grab And Throw (po3, 3.0.0): DLL + po3_GrabAndThrow.ini only ([Events] bDetectionEvent / bHitEventTarget /
  bHitEventThrownObject, [Destruction], [Throw] impulses, [Trajectory]). It works on Skyrim's own Z-key grab of havok
  objects, which follow mode never makes, so its idea is reused instead: a detection event where a thrown thing lands
  (AIProcess::SetActorsDetectionEvent, CommonLib 38311/39286) - NPCs turn to the noise - and TESHitEvent on the actor hit.
  Its INI's bDetectionEvent / bHitEventTarget are read: off there = off here too.
- New src/lift_throw.inl (ootlift), included after smash.inl:
  - A held LiftHoldMs (300) on a pot / urn / barrel / crate / sack / basket / rock (MISC, CONT, ACTI, MSTT; model-path
    words; <= LiftMaxSize x LiftMaxHeight; not persistent, quest-aliased or locked) within LiftReach: lifted. A tapped:
    follow's ActivateInFront as before (opening the barrel, taking the pot). plugin.cpp: OnA before ActivateInFront.
  - Clips: the remake's Lift_Ready / Lift_Up / Pose (+ _Run, by Link's speed; upper body) / Lift_Throw (upper body) /
    Lift_Put_Box for its Pod, Box and Rock sets, child Link's own "Child_" copies. Sampled with AnimSample.exe into
    work/link_lift_anims.json / link_child_lift_anims.json; tools/bake_link_anims.py LIFT_CLIPS -> OoTBridgeLinkAnims.bin
    162 clips (348 bones, 87.3 MB). FK of the clips: Lift_Up ends with the hands 1.64 m up, Pose_Pod holds 1.77 m;
    Lift_Throw's hands come forward at frames 8-10 (release at 9/30 s).
  - RT carrying: thrown (item_tools.inl asks ootlift::TakeRT before any RT item). A carrying: set down below 1.1 OoT
    units/frame, else thrown (Player_CanThrowCarriedActor). A hit reaction, water, a climb: dropped (falls, breaks).
  - OoT's arc, from the decomp (zeldaret/oot z_player.c Player_Action_80846578 / func_8084409C, z_obj_tsubo.c,
    z_obj_kibako.c): speed = Link's speed + 8 units/frame along his facing, velocity.y 12, every 20 fps frame
    velocity.y += -1.2 capped at -20 (pots, rocks) / -13 (boxes), pos += velocity. Simulated frame by frame at 20 fps
    (drawn in between). 1 OoT unit = LiftOoTUnit 0.031 m (sAgeProperties' adult eye line 44.8 vs the remake's 1.41 m
    head joint) x Scale 70: ~2.2 Skyrim units. Standing from over his head it lands ~6 m out. Locked on: OoT's same
    arc along the line to the Z-target (OoT turns Link to it; no aim correction, out of range it falls short).
  - The object: the real reference waits 3000 units under its spot (MISC keyframed) while a MakeGearCopy of its model
    hangs from Link's Head joint between Weapon_L / Weapon_R (bottom 30% of its height under the hands, eased off the
    ground over 0.15 s). Landing: the real one is put there upright; DEST -> ootsmash::CrimeAlarm + DamageObject(health
    + 1) (Destructible Skyrim's break, spill, ootdrops' drops), else it lies there (MISC dynamic again, a dust puff).
    Actors on the path: hostile DoDamage(LiftThrowDamage x MeleeDamage) + stagger (bosses 0.15), neutral the engine's
    melee hit (a crime); TESHitEvent sent. Noise: loud for a break, normal otherwise.
  - Saving puts a lifted / flying one back where it stood; follow off lands what flies and puts back what is held.
- INI [Lift]: LiftThrow, LiftHoldMs, LiftReach, LiftMaxSize, LiftMaxHeight, LiftOoTUnit, LiftThrowDamage, LiftDistract,
  LiftHitEvents (+ optional LiftModelsPot/Box/Rock) in the repo and deployed INI.
- Known: OoT also gets the pad's A - A while running may roll in OoT. The sword (B) still swings in OoT while carrying
  (the pose hides it). RT: see the next entry.
- Built clean; deployed with Skyrim closed: DLL C1B1454E (backup .before-lift; DLL+PDB in work/crash_builds/c1b1454eee58,
  also carries the underwater session's changes), OoTBridgeLinkAnims.bin (backup .before-lift), INI. Not tested in game;
  logs "lift: ...".

## 2026-12-01 ~04:40 - Lift and throw: OIF hits where thrown things land; OoT's RT emptied while carrying
- User: "yes, wire it" (Object Impact Framework hits for thrown pots / barrels, offered after the OIF session's
  oif_hits.inl) and "can you disable RT on the oot side when and item is held".
- OIF: lift_throw.inl is now included after oif_hits.inl. Where a thrown thing lands, the reference its ray struck
  (CastIgnoringActors' hit ref) and up to 4 more within its radius + 30 (oifhits::Gather, Hittable: no actors, doors or
  destructibles smash.inl breaks) get oifhits::SendHit from it (source = the thrown thing's base), and the thrown thing
  itself when it didn't break. Only with OifHits=1. Log "lift: N OIF hit(s) where ... came down".
- RT: Longshot's control pipe has no single-button block (`press` injects; probed: "press: buttons", "not a button",
  `stick` frames 1..216000; no help command), and every host flag bit is taken. So OoT's RT item is emptied instead,
  through the item menu's own request path (requestValue "Empty"; the reader writes OoT's RT record and pulses OoT's
  pause ~0.3 s): at the lift (Lift_Ready, when OoT stops Link anyway), and the saved item is requested back when nothing
  is in Link's hands any more (the throw's / set-down's end, a drop, follow off, saving). Not given back if another RT
  item was chosen meanwhile; nothing done when a Skyrim-side item (potion, scrub seed, shout) has OoT's RT empty already.
  The OoT-event check that puts a lifted thing back now needs the event for 0.6 s (the pause pulse isn't one).
- Built clean (the OIF session told first); deployed with Skyrim closed: DLL C04244F2 (work/crash_builds/c04244f2a6d4;
  .before-lift backup kept from the first deploy). Not tested in game.
- Hit in the air (user: "did you also add the react for if link gets hit in air while hes jumping, if not could you"):
  airborne = g_jumpLift > 8 units (OoT's jump) or g_fall.active (follow's ledge fall). As in OoT a hit there knocks Link
  out of the air: Small / Medium (and Skyrim's knockdowns) become the knockdown with r.air; once the 0.45 s launch is
  over he lies flat in the air (launch's last frame, Root at the lying height over the jump lift) while OoT's jump /
  follow's fall brings him down - getUpAt, the input hold, the blend-out and the melee invincibility move on frame by
  frame until g_jumpLift < 2 and no fall (2 s at most) - then the get-up. Jolts and elemental reactions unchanged.
  A ledge fall's landing damage during it adds no second reaction (down already). INI HitReactAirKnockdown=1 (repo and
  deployed). Deployed with Skyrim closed: DLL 3c681be5 (.before-airhit; DLL+PDB work/crash_builds/OoTBridgeSkyrim-airhit.*).
  Not tested in game.
- More hit reactions (user: "add the react for when link gets hit underwater, and any other relevant hit reacts that
  arent already added"):
  - Under the water (swim::g_bed: Iron Boots on the bottom, or diving): Damage_Underwater (adult: same hip motion as
    Damage_Swim, standing, root at 0) - the whole body on the bottom, the upper body while diving; input held 0.35 s.
    Fire there is a plain hit; shock and frost keep theirs; Skyrim's knockdowns are skipped under water (no ragdoll).
  - Hits on his shield (TESHitEvent kHitBlocked), which played nothing before: Guard_Hit (the three variants have the
    same hips; plain one used) + a 20-unit shove; a blocked power attack / bash / >= HitReactMediumShare -> Knockback
    (root slides 2.32 m back over ~0.85 s; root motion dropped, the bridge slides him 120 units). No input hold (the
    held guard button would drop in OoT) and no red flash.
  - Young Link's own damage set: AnimSample on Player_Child_01/02 -> work/link_child_damage_anims.json, baked as
    "Child_" (tools/bake_link_anims.py SRC_CHILD_DAMAGE / DAMAGE_CLIPS, 26 clips). hitreact keeps an adult and a child
    clip set and uses his while he is young; his launch lifts Root 0.60 m and his get-ups start at hips 0.09-0.13 m, so
    the knockdown's arc uses those (kChildLaunchRootY / kChildLyingHipsY, unscaled). No child Knockback: Guard_Hit
    shoved 70 units.
  - Left out: a wall bonk when rolling into a Skyrim wall (no roll state in the guest flags), letting go of a wall /
    ledge when hit while climbing (FreeClimb / mantle own the model then), OoT's death animations (death hands the
    model to Skyrim's death today).
  - Baked 191 clips (100.5 MB, with the other session's lift clips). Deployed with Skyrim closed: DLL 6a0d5c74,
    OoTBridgeLinkAnims.bin a856d1f1 (.before-morereacts backups; DLL+PDB work/crash_builds/OoTBridgeSkyrim-morereacts.*;
    old bake work/OoTBridgeLinkAnims.bin.before-morereacts). Not tested in game.
- Deaths (user: "add deaths but make sure they work properly in skyrim"). Before: FollowTick's death branch stops follow,
  so adult Link's model copied Skyrim's death ragdoll (skyrimDrives), young Link's (never Skyrim-driven) stood in OoT's
  live pose while dead, and with ModelNeedsFollow=1 the model was removed.
  - Clips (AnimSample -> work/link_death_anims.json, work/link_child_death_anims.json; baked both ages, DEATH_CLIPS +
    adult Die_Heavy_Underwater). FK: Die_L / Die_R / Die_Land / Die_Heavy_Underwater 3 s, end on his knees slumped
    (hips 0.38 m; Die_L leans to his right, Die_R left); Die_Run_Foot* stumble 1.2 m on (Skl_Root z) and collapse;
    Die_Air 0.8 s, Root to 0.92 m (child 0.60) with the body tipped forward - the face-down get-up's first frame
    (Damage_Down_B_StandUp f0) is the lying pose after; Die_Underwater 5.3 s, ends lying on his back. Not baked:
    Die_Lava (hips sink to -3.5 m), Die_Swim (Root rises 0.91 m).
  - hit_react.inl: DeathTick (first in Tick) starts it on the dead edge if follow was engaged the frame before, with
    the frame-before state (follow is already off on the death frame): surface -> Die_Underwater, Root -1.0 m (child
    -0.65); bed -> Die_Heavy_Underwater (Iron Boots, adult) / Die_Underwater; airborne (g_fall, jump lift > 8) or
    mounted -> Die_Air, dropped under kFallGravity to GroundBelow (mounted: 70 units to his left), then the lying
    pose; a landing that hurt < 0.7 s before -> Die_Land; OoT pace > 3 m/s -> Die_Run_FootL/R; else Die_L/R by the
    last reaction's side. Young Link's own clips while young. Clip held at its last frame; ends when alive (a load).
  - plugin.cpp LinkModelFrame: dying -> never skyrimDrives, the model kept (want) whatever follow / ModelNeedsFollow /
    the live pose; no live pose -> bind pose + the death clip. hitreact::PinDeath after the pose: the model root's
    local set from the player 3D's world each frame so its world stays at the death spot / heading (the hidden body's
    death ragdoll can't drag it). Eyes shut by itemmodels::ClosedEyes as before. INI HitReactDeaths=1.
  - Baked 206 clips, 114.0 MB; checked offline: header + all clips parse with 0 bytes left over, every Damage_* /
    Die_* name the plugin looks up is there for both ages. Built clean. Deployed with Skyrim closed: DLL 62c176c5,
    OoTBridgeLinkAnims.bin 4a41304f (.before-deaths backups of DLL, bin, INI; DLL+PDB work/crash_builds/OoTBridgeSkyrim-
    deaths.*). Not tested in game. Log: "hit reacts: death <how> - <clip> ..., pinned at (...)", "alive again".

## 2026-12-01 — True Light + Light Placer: checked, no bridge change needed

- True Light (True Light.esp + CC / USSEP / WSU patches, TL_SWAP.ini for Base Object Swapper fog flags, Luma per-light
  JSONs) and po3's Light Placer (lights hung on models by path from Data\LightPlacer\*.json; also visualEffects and
  addonNodes; Papyrus TogglePlacedLight). True Light's Light Placer configs cover candles, chandeliers, Dwemer, embers,
  lanterns, Nordic halls, torches and window light only - Skyrim's own models.
- The bridge's own models (Link, Navi, the remake's enemies on Relics actors, drops, fx) are loaded by the bridge, not
  as references, so Light Placer never sees them; its lights don't land on Link's gear copies either. The bridge's
  point lights (Navi, bomb glow / blast, Deku Nut, hit flashes, heart drops) are added to the ShadowSceneNode as
  dynamic shadowless lights and are untouched by both mods.
- Open Shaders 2.25 renders True Light's inverse-square lights (LightLimitFix's Attenuation reads the InverseSquare
  light flag; it also has a Light Placer editor). The bridge's lights keep the linear falloff (no ISL flag).
- To watch in game: True Light darkens interiors and dungeons, so Navi's indoor dimming (NaviIndoorLight 0.6, set
  against vanilla interiors) may need raising or lowering.
- Possible follow-ups (not built): a lit Deku Stick that catches fire at torches / campfires and burns through OIF
  (the remake's own Fire_DekuStick_Loop flipbook is in extracted\Tex); Poe lanterns and Fire Keese giving light.
## 2026-12-01 — Lights in True Light's style, the lit Deku Stick, fire enemies' light, the Master Sword's light

- User: "do both" (lit Deku Stick, Poe lantern / Fire Keese lights) and "what about the master sword glow? ... or the
  light sources you made". Poe / Big Poe lanterns already had real lights (OoTBridgeEnemyEyes_poe*.json "extra").
- src/bridge_light.inl: Community Shaders' ISL overlay on the NiLight runtime data (ISLCommon::RuntimeLightDataExt;
  Light Placer's LightData::GenLight writes the same fields): ambient.red = flags (Initialised 1<<8 | InverseSquare
  1<<10), ambient.green = cutoff, ambient.blue = LIGH id (0), radius.z = size 1.414. Open Shaders 2.25's
  LightLimitFix\Attenuation.hlsli: invSq = 0.8*70^2/(d^2+sizeBias), smoothstepped to the radius. Finish() rescales
  each light's fade to match its old brightness at half its radius (0.5625 r^2 / (4*3920)) and sets the cutoff where it
  reaches r. Called in bombfx::SetLight (bombs, nut, hit flashes, heart drops), Navi, enemy eyes / lanterns / flares /
  fire, the Master Sword and the stick. INI [OtherMods] InverseSquareLights. Not seen in game.
- oot_enemies.inl FireLightFrame: Fire Keese (rule fx "fire") and Bubbles with flames carry a flickering 2.5 m light in
  the flame's colour. INI [Enemies] OoTEnemyFireLight.
- master_sword.inl LightTick: a cyan light at the glow shells' bound centre, x glow x pulse (flares with a bonus hit).
  INI MasterSwordLight / MasterSwordLightRadius (220) / MasterSwordLightStrength (1.6).
- src/deku_fire.inl + tools/export_stick_fire.py (meshes\oot\fx\stick_fire.nif: the remake's Fire_DekuStick_Loop
  atlas from the red Bubble, 3 sprites x 12 frames): the held stick's tip (stick model bound, away from the hand)
  catches fire within reach of a fire model - True Light's Light Placer torch / candle / ember / chandelier / lantern
  lists (Data\LightPlacer\**) plus fire-named models, not unlit / _off / ash - then a flickering 260-unit light, fire
  hits (Firebolt) on objects at the tip every 0.3 s through oifhits, out in water / put away / broken; after
  DekuStickBurnSeconds (10) it is spent (DekuStickBurnUp). Ignite sound: SE_Weapon_FireArrow_Shoot00 (no stick-fire
  sound in the extracted remake). INI [Tools] DekuStickFire, DekuStickBurnSeconds, DekuStickBurnUp.
- Built clean, deployed DLL + PDB (backup .before-lights) and stick_fire.nif. Not seen in game.
## 2026-12-01 - Riding: the glide, second pass (Skyrim's walk/run swaps, and the stride phase lag)
- User: "still kinda looks like shes gliding". Log 05:28: at part stick her speed swung 91 -> 939 -> 209 -> 33 -> 170 -> 634 u/s second to second, SpeedMult up to 340: Skyrim's hidden horse swapped between its walk and its run (very different speeds) and the hold chased it.
- epona_ride.inl: on Epona at a trot or faster Skyrim's rider input gets a full stick forward (its run, steady); SpeedMult alone sets her speed. Her walk and other horses keep the stick's pace. The hold's model is per state (walking / running / sprinting), running and sprinting seeded at 4.3 u/s per point (learned 4.2-4.6), so it doesn't hunt at the start. The stick log shows all three and the input.
- epona_horse.inl: the gait's stride phase follows her speed frame by frame (g_vFrame, 0.03 s), not g.speed's 0.12 s ease, so the legs keep up with a Skyrim horse's surges within its stride (rate 0..1.8x).
- DLL dc0638885fe0 built; the deployed one is e8aa67224d4a (another session's 05:41 build of the same sources, with these changes in).
- ~05:45 Frozen on top (user: "the mantling up top works as intended now but when getting to the top link just freezes
  and i cant control him anymore", "i can free link by cancelling the climb despite being on top on the object
  standing"). FreeClimb 05:30:39: "Mantle selected: motion=42 ... reason=sloped surface or crest; height=101.51
  forward=94.10" then "Traversal hold ... motion=42 phase=0.000 reason=mantle support changed" and "Blocked movement"
  every second for 9 s - FreeClimb's own climb-over held for good on a sloped rock top (the bridge's Up_Ed offset showed
  the climb-over meanwhile). LetGoTick: in slot 42 for more than 2.4 s (its clip is 1.87 s) -> the same push-off L3 / B
  give (Backward + Hop), once per climb-over, logged "its climb-over is stuck".
- Pace again (user: "the climb speed is also faster than the animation" - with the clips at their own rate FreeClimb's
  100 u/s outran them; at 19 u/s, the remake's own pace, it was too slow). The move clips follow the distance again
  (one cycle per Root travel x FreeClimbClipRate, which stays 1.0), and FreeClimb.ini [Movement] is set to twice the
  remake's pace (backup .before-2xpace): UpSpeed 38, DownSpeed 38, SideSpeed 38.5, WallRunSpeed 93.2,
  DiagonalRunMultiplier 1.0 - the clips play at 2x and the hands stay in step. INI comment for FreeClimbClipRate
  updated. Built clean; not deployed yet (Skyrim running).

## 2026-12-01 - B-sprint: sprint footsteps without a Skyrim sprint

- User: "since you made it an actual skyrim sprint there is a screenshake and my stamina wheel is out of sync",
  "it also messes with the camera and fov". The real sprint (ActionSprintStart) sets off Skyrim's and other mods'
  sprint camera/FOV effects, and log 2026-12-01 05:29 shows "sprinting true" well after "sprint: off": IsSprinting
  comes up late, the stop was skipped, and Skyrim's own drain (GMST restored) ran on after B was let go.
- sprint.inl: no Skyrim sprint, no GMST change. Skyrim's footstep handler is hooked (BGSImpactManager vtable [0]
  slot 1, its BGSFootstepEvent sink): while Link sprints, the player's FootLeft/FootRight are played as
  FootSprintLeft/FootSprintRight (same footstep set). No player footstep for 0.5 s while sprinting -> our own sprint
  steps at Link's pace (1.7 OoT m per step). A Skyrim sprint seen while following on foot is stopped (once a second).
  Logs: "sprint: footstep hook installed (N FootSprint footsteps loaded)", "sprint: off (...; N footsteps made sprint
  steps, M sprint steps added)", "sprint: stopped a Skyrim sprint under follow mode".
- Rolls (user: "link does a roll sometimes before he sprints, skyrim is counting that roll as sprint"): B also rolls in
  the remake, and B held + moving started the sprint (and its cost) at once. OoT sends no roll flag, so it's read
  from the pose: head above the lower ankle under 0.6 of his standing height (the tallest seen, forgotten at 2 u/s) =
  rolling. The sprint starts after 0.25 s of B held, moving, not rolling; a roll ends one already on. Logs
  "sprint: Link rolls (head N of M units up)", "sprint: off (rolling; ...)".
- Built clean, deployed with Skyrim closed: DLL 36769eb54184 (backup OoTBridgeSkyrim.dll.before-sprintsteps = the
  real-sprint build). Not tested in game.

## 2026-12-01 - Magic arrows: the aim view and reticle again

- User: "when i draw my bow i no longer have my oot crosshair when using elemental arrows, they also do not behave
  like regular arrows when traveling". aim_camera.inl's list of ranged tools (the RT aim view) had "Bow" but never
  FireArrow / IceArrow / LightArrow: with a magic arrow on RT no aim view came up, so no reticle (ShowReticle), and
  FireArrow had no aim ray - the arrow (and the spell it carries) flew flat along Link's facing instead of at the
  reticle like a plain arrow. The three are in the list now.
- Built clean (build-magicarrowaim.log), copied to mod/SKSE/Plugins. Skyrim was running: the MO2 copy
  (mods/OoT Bridge (test)) was locked; deployed there once Skyrim was closed. Not tested in game.
  Deployed after Skyrim closed (backup .before-unstick). Not tested in game.

## 2026-12-01 - The bomb's red, for real this time
- User: "bomb isnt glowing red like you showed, they behave the same as if you did nothing". Cause: Community Shaders adds
  a lit shader's emissive to the light before the albedo multiplies it (Lighting.hlsl: diffuseColor += emitColor), so
  the red emissive on the navy bomb came out near black; the preview had added it on top.
- export_bomb_fx.py red_overlays: meshes/oot/fx/bomb_red.nif, bombchu_red.nif - the item NIF's own shapes pushed 0.25 u
  out along the normals, additive effect shader, texture = the remake's emissive map (Mt_Obj_Bomb_Emm, the bomb's
  cellular heat pattern; Mt_Item_Bombchu_Emm) over a base fill of the body, x the albedo's alpha (the fuse's fibres add
  nothing). item_models.inl loads it per bomb / bombchu and drives its alpha with the red level (bomb: the fuse pulse;
  bombchu: OoT's blink) at x1.6, colours as before; the lit shapes' emissive is no longer touched. The preview now draws
  the additive layer as the game does (scratch bomb_red_layer.png).
- Built, deployed with Skyrim closed (backup .before-redlayer). Not seen in game.
- Rolling into a wall (user: "the roll into wall isnt working, at least with adult link"). There was no bonk for either
  age (listed as left out the turn before; OoT rolls on its open field and the guest flags carry no roll state).
  - The roll is read from the pose: hitreact::SampleRoll (LinkModelFrame, after the pose) - on the ground, OoT pace
    > 2.5 m/s, no reaction of ours on the model, head-from-hips direction < 0.15 up -> a roll for the next 0.35 s.
    Checked offline on the remake's clips (scratchpad roll_check.json): Rolling_Long / _Sword_Shield go to -0.90 for
    17 of 50 frames; Move_Run and Jump never under +0.88; Sword_Attack_Jump_Land bottoms at +0.30; BackFlip -1.00
    (ruled out by moving backward).
  - plugin.cpp follow step: the direct step refused by kWall / kClimb (no mantle) and both 30-degree slides refused
    (still refused, or slid 60+ degrees) -> hitreact::OnRollWall(dx, dy): within the roll window, on the ground, the
    step forward along his facing (> 0.6) -> Kind::Bonk: Wall_Hit (Player_Adult_04 / Player_Child_04: onto his
    backside, hips 0.44 m, dazed, up at 1.8 s; young Link his own), shoved 40 units off the wall, OoT's input held to
    85 %, the remake's SE_Player_Adult_WallHit / SE_Player_Child_WallHit (tools/make_drop_sounds.py TOOLS
    Player_Adult / Player_Child; exported just those two - the script has another session's edits). No red flash.
  - INI HitReactRollBonk=1. Baked 208 clips (115.3 MB). Deployed with Skyrim closed: DLL c58fabd1, OoTBridgeLinkAnims.bin
    736060f6 (.before-bonk backups of DLL, bin, INI; DLL+PDB work/crash_builds/OoTBridgeSkyrim-bonk.*), the two WAVs to
    the mod's Sound\oot\items. Not tested in game. Log: "hit reacts: OoT's Link is rolling", "bonked off a wall".
