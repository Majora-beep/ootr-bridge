# OoT Bridge contract (draft, protocol v2)

Route: live passthrough, state exchange, "full brain" (as TwilightBridge): the Longshot OoT recomp runs Link,
Skyrim is the world. See `MODLOG.md` for why and what differs from TwilightBridge.

## Processes
| Side | Process | Our code |
|---|---|---|
| Brain (guest) | `longshot.exe` (Longshot v3.0.0, source 87cb36aa) | `tools/ootbridge_reader.py`; Longshot's own control bridge (`\\.\pipe\ootbridge`, `tools/longshot_control.py`) for memory reads, input and teleports |
| Host | `SkyrimSE.exe` 1.7.104.0 + SKSE | `bridge/skyrim-adapter` → `OoTBridgeSkyrim.dll` |

## Ownership (target)
- The brain owns Link's movement, animation and combat. Skyrim's player actor follows Link (hidden or replaced by the
  OoT Link race model) and Skyrim keeps the camera, world, enemies, menus, saves.
- Control returns to Skyrim when: the brain stops ticking for > 0.5 s (watchdog), a Skyrim menu opens, the player is
  in furniture/dialogue/a mount, loading screens, death. Toggle by hotkey until that is solid.
- Input goes to one game at a time. While the bridge drives Link, Skyrim's movement handlers are blocked and the pad
  goes to the brain (needs input injection into the recomp: later step).
- First slice (v1): no ownership changes at all. Both sides only publish and log.

## Units and axes
- Guest: whatever the recomp stores; to be measured. Expected Y up. Facing: radians once decoded.
- Host: Skyrim units, Z up, ~70 units per metre (same figure SkyCraft/Faith Runner used).
- The guest→host scale is measured from Link's height in guest units vs the OoT Link race height in Skyrim. Until
  then no conversion is done anywhere; v1 publishes raw values.
- Rule (from TwilightBridge): the protocol header is host-agnostic. Hosts convert to/from guest units.

## Channels
| Name | Writer | Contents | When full/late |
|---|---|---|---|
| `Local\OoTBridge_v2`, `ootbridge::Block` (176 B) | both, each its own half | guest: frame, status (+event/loading/adult in v2), Link pos/facing, camera yaw/pitch, life, attack (`action` kind, `actionSeq` +1 per attack, `actionFlags` guard/sword out/sword known/sword hitbox live (`kSwordLive`, 1 << 3: hosts time their hits to it); valid with status `kAction`; `hitSeq` +1 each time OoT's sword hitbox goes live, valid with status `kSwordHits` (1 << 9, in the old pad byte); carved from the reserved words, same size); host: tick, player pos/heading, `stickTurn` (radians, with host flag `kStickTurn` 1 << 2: the reader turns the pad's left stick by it for OoT and reports guest status `kStickTurned` 1 << 10, so the host keeps its own camera) | single slot, latest wins; seqlock per half; readers drop torn copies and keep the last good |

| `Local\OoTBridge_Pose_v1`, `ootbridge::PoseBlock` (41,512 B) | brain | Link's live skeleton: joint names (once, `namesId`), then per game frame one local transform per joint (rot 3x3 column-vector, pos metres, scale), OoT axes | single slot, latest wins; one seqlock; `count` = 0 while no pose (search, loading, child Link); hosts hide their model after 0.5 s without a new `tick` |

Later channels (collision feed, input, events) get their own named blocks with their own version numbers.

## Byte order and versioning
Little-endian x64 on both sides. `magic` = "OOTB", `version` must equal the reader's; mismatch = ignore the block and
log once. Any layout change bumps `kVersion` **and** the mapping name. `tools/ootbridge_reader.py` mirrors the layout and
asserts the same sizes/offsets as `protocol.h`.

## Lifecycle
- Either side may start first; the first to open the name creates it and writes `magic`/`version`.
- A side is "alive" while its tick keeps changing. Stale for > 0.5 s = dead; the other side keeps running.
- Skyrim save load / cell change: host keeps publishing; `inGame` is 0 on menus/loading.
- Recomp quits: reader clears `kReaderUp` and waits for a new `longshot.exe`.
- Both games must keep running unfocused: Skyrim `bAlwaysActive=1` (MO2 profile INI); the recomp keeps running in
  the background on its own (measured 70 frames/s with Skyrim focused).

## Safety
- The brain side reads the game through Longshot's control bridge (`HOS_CONTROL_MEM=ro`); raw `ReadProcessMemory` is a
  fallback only. Memory writes (`rw`) stay off until a step needs them, and then only on a throwaway save.
- The shared mapping admits only this Windows user's SID, SYSTEM and admins.
- Offline single-player only. Guest data comes from the user's own dump and is never committed or published.
