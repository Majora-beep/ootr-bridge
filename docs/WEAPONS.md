# Weapons, shields and gear (design, 2026-11-22)

Decided with the user: Link uses Skyrim's weapons and shields; damage comes from the Skyrim weapon's stats; shields
feel like OoT (full deflect from the front) but their stats and Block skill matter; combat must work with the
Precision mod (ersh1/Precision) and without it.

## Source of truth
- **Skyrim's inventory** decides the gear: the player equips weapons, shields (and armor) in Skyrim's menus (the
  controller is lent to Skyrim menus already). OoT keeps its own sword and shield, which Link needs for OoT's moves.
- What Link holds is drawn from the equipped Skyrim items; armor counts for Skyrim's armor rating as usual (Link keeps
  his tunic look).

## Models on Link
- Right-hand weapon on OoT joint `Weapon_R` (child of `Wrist_R`), shield on `Weapon_L` (child of `Wrist_L`).
- Sheathed: on Link's back, OoT joint `Pod_A` (child of `Spine_2`, where adult Link's sheath and shield ride);
  `Pod_B` (on `Waist`) is the alternative for daggers/maces.
- Grip offsets per weapon type (sword, dagger, axe, mace, two-hander, shield) are calibrated once from a live OoT
  pose with the sword out (Skyrim weapon NIFs have the grip at the origin).

## Attacks: a real Skyrim attack, aimed by Link's hands
1. Link swings in OoT (any move: slash, thrust, spin, jump attack).
2. The plugin makes the hidden Skyrim body perform a real attack (normal, or power attack for spin/jump attacks), with
   its weapon drawn. Skyrim does everything else: weapon damage incl. smithing, skill, perks, sneak multipliers,
   criticals, enchantments, poisons, stamina for power attacks, sounds, blood, flinches, crimes, skill XP.
3. Aim: the Skyrim skeleton's `WEAPON` and `SHIELD` nodes are moved onto Link's `Weapon_R` / `Weapon_L` joints.
   - **With Precision**: its public API (src/PrecisionAPI.h, IVPrecision4) can't add custom collisions, but it puts its
     attack capsule on the player's `WEAPON` node during a real attack and offers `AddPrePhysicsStepCallback`. In that
     callback the plugin sets `WEAPON`/`SHIELD` to Link's hand transforms, so Precision's capsule sweeps exactly where
     Link's blade is (its length still comes from the Skyrim weapon). `AddPreHitCallback` is available for tuning
     (damage/stagger modifiers, ignoring hits) - e.g. power-attack scaling for OoT's spin attack.
   - **Without Precision**: vanilla hit detection (reach cone in front of the player at the hit frame). The player
     faces Link's direction already.
4. Detecting Link's swing: from the pose we stream (hand/`Weapon_R` speed, arc, vertical drop for jump attacks,
   sustained spin), tuned in one live session where the user swings, spins, jump-attacks and guards. Can be replaced
   by OoT's own attack state if it is found in memory later.

## Shield: OoT feel + Skyrim stats
- Link raising his shield in OoT = the Skyrim body blocks for real (block state), so Skyrim's block sounds, sparks,
  Precision's blocked impulse and block perks behave normally.
- On top of that, a blocked hit from the front is fully deflected (the health Skyrim's formula would still take is
  given back), and costs stamina: `cost = base * (1 - AR/(AR + K)) * (1 - BlockSkill/200)`, power attacks x2. With no
  stamina left the guard breaks and hits go through (OoT-like guard break). Better shields and more Block skill =
  longer guarding.
- Hits from behind/sides are not blocked.

## Phases
1. Weapon and shield models on Link's hands and back (sheathed when Skyrim's weapon is sheathed).
2. Live recording session: OoT poses for slash, thrust, spin, jump attack, guard, sheathe -> swing/guard detectors.
3. Real Skyrim attacks + Precision node mapping (PrePhysicsStep callback); power attacks; stamina.
4. Shield: block state + full-deflect top-up + stamina cost + guard break.
5. Later: two-handers (OoT's Biggoron-style swings), bows (OoT's bow -> Skyrim arrows), magic, OoT items.

## Unarmed (decided 2026-11-22)
- Nothing equipped in Skyrim: Link's OoT swings are Skyrim unarmed attacks (race unarmed damage, Fists of Steel
  gauntlets, Khajiit claws; spin/jump attacks = unarmed power attacks). Link's hands stay empty (OoT has no punches,
  so it reads as an empty-handed slash). Precision: the hidden body punches for real and its hand nodes are moved onto
  Link's hands before each physics step. Brawls work because it is a real unarmed attack.
- Later, optional: OoT's own gear (Kokiri/Master/Biggoron swords, Deku/Hylian/Mirror shields, all in extracted/) as
  real Skyrim weapon and shield items with their own stats.

## OoT magic, HUD and health (decided 2026-11-22: OoT's meters are the real ones)
- OoT's HUD is rebuilt inside Skyrim from OoT's own UI textures, fed live (hearts, magic, rupees, buttons).
- OoT's magic meter is the real one: OoT spends and refills it; Skyrim only reads it (address to be found in a live
  session: cast spells while the scanner watches the meter drop).
- OoT spells -> Skyrim effects at the player: Din's Fire = ring of fire like Fire Storm (Destruction), Nayru's Love =
  damage barrier with a crystal shader while OoT's lasts (Alteration), Farore's Wind = Mark & Recall (the Skyrim player
  returns to the mark when Link warps in OoT), Fire/Ice/Light Arrows = fire/frost/sunlight arrows (bow phase), Great
  Spin = bigger power attack, Lens of Truth = reveal invisible / detect.
- Open (needs HOS_CONTROL_MEM=rw): Skyrim spells cast while following spending OoT magic; Skyrim hits taking OoT
  hearts and OoT death = Skyrim death.

## Link's surroundings in OoT (design note)
- Link moves through OoT's world while the player walks Skyrim's: OoT exits, walls, enemies and cutscenes can
  interfere. Already handled: follow ignores OoT warps (> 10 m jumps), pauses while OoT loads or plays an event, and
  moves the player by Link's steps (OoT's map never has to match Skyrim's).
- Plan: a safe zone + treadmill - park Link in a large flat enemy-free OoT area (Lon Lon Ranch as adult, or a clear
  part of Hyrule Field) and teleport him back to its middle (control bridge `teleport`) before he reaches an exit, wall
  or enemy spot; follow ignores the jump. Long term: an empty custom OoT area with Skyrim's nearby collision, as
  TwilightBridge's white room did, if Longshot can load modified map data (to investigate).
