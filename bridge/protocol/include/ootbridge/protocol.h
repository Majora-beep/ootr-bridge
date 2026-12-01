// OoT Bridge protocol: shared by the brain side (Longshot recomp reader) and every host adapter (Skyrim now).
// Contract: docs/CONTRACT.md. Bump kVersion and the mapping name on ANY layout change.
// Layout is asserted below and mirrored byte-for-byte in tools/ootbridge.py; keep them in step.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ootbridge {

inline constexpr std::uint32_t kMagic = 0x42544F4F;  // "OOTB" little-endian
inline constexpr std::uint32_t kVersion = 2;
inline constexpr wchar_t kShmName[] = L"Local\\OoTBridge_v2";

struct Vec3 {
    float x, y, z;
};

// Written by the brain (guest side). Guest units and axes, exactly as found in the recomp's memory.
namespace guest_status {
inline constexpr std::uint32_t kReaderUp = 1u << 0;   // reader is running and attached to longshot.exe
inline constexpr std::uint32_t kBaseFound = 1u << 1;  // guest address space located in the process
inline constexpr std::uint32_t kLinkFound = 1u << 2;  // Link's position is valid this tick
inline constexpr std::uint32_t kInEvent = 1u << 3;    // v2: a cutscene / event is running in the guest
inline constexpr std::uint32_t kLoading = 1u << 4;    // v2: the guest is loading an area
inline constexpr std::uint32_t kAdult = 1u << 5;      // v2: adult Link (else child)
inline constexpr std::uint32_t kPromptEmpty = 1u << 6;  // v2: OoT's action button has nothing to do right now
inline constexpr std::uint32_t kCameraPitch = 1u << 7;  // v2: cameraPitch is valid
inline constexpr std::uint32_t kAction = 1u << 8;       // v2: action / actionSeq / actionFlags are valid
inline constexpr std::uint32_t kSwordHits = 1u << 9;    // v2: hitSeq is valid (the reader watches OoT's sword hitbox)
inline constexpr std::uint32_t kOcarinaOut = 1u << 11;  // (2026-11-28) OoT's ocarina is out (d-pad left: GameData Enum
                                                        // #126, the full-screen UI, reads "Ocarina")
inline constexpr std::uint32_t kStickTurned = 1u << 10; // v2: the reader feeds OoT the pad's left stick turned by the
                                                        // host's stickTurn (host flag kStickTurn): the host keeps its
                                                        // own camera, stick directions follow it
inline constexpr std::uint32_t kLensActive = 1u << 12;  // (2026-11-29) OoT's Lens of Truth is on (d-pad up: GameData
                                                        // Bool PlayerStatus.IsActiveGlassTruth)
}  // namespace guest_status

// OoT Link's current attack (GuestState::action). A new attack bumps actionSeq even when the kind repeats.
namespace guest_action {
inline constexpr std::uint8_t kNone = 0;
inline constexpr std::uint8_t kSlash = 1;
inline constexpr std::uint8_t kStab = 2;
inline constexpr std::uint8_t kSpin = 3;
inline constexpr std::uint8_t kJump = 4;
}  // namespace guest_action

namespace guest_action_flags {
inline constexpr std::uint8_t kGuard = 1u << 0;     // shield up
inline constexpr std::uint8_t kSwordOut = 1u << 1;  // sword in hand
inline constexpr std::uint8_t kSwordKnown = 1u << 2;  // kSwordOut is measured (from the shield hand's grip in the pose)
inline constexpr std::uint8_t kSwordLive = 1u << 3;   // OoT's sword hitbox is live right now (valid with kAction)
// (2026-11-29, Great Spin perk) how long the sword button (OoT's B) has been held, in quarter seconds, capped at 7
// (1.75 s): counts up while it is held and keeps the last hold's length after release until the next press, so a spin
// attack that starts on the release carries its charge time.
inline constexpr std::uint8_t kChargeShift = 4;
inline constexpr std::uint8_t kChargeMask = 0x7u << kChargeShift;
inline constexpr float kChargeUnit = 0.25f;           // seconds per step
inline constexpr std::uint8_t kCharging = 1u << 7;    // the sword button is held right now (a spin may be charging)
}  // namespace guest_action_flags

namespace host_flags {
inline constexpr std::uint8_t kFollowing = 1u << 1;  // v2: follow mode drives the host from OoT (OoT has the pad): the
                                                     // pad's Back button belongs to the host (its menu), not to OoT
inline constexpr std::uint8_t kWantsPad = 1u << 0;  // v2: the host game has the controller (its menu, or focused and not following): brain holds OoT's input
inline constexpr std::uint8_t kStickTurn = 1u << 2;  // v2: stickTurn is valid: while set, the brain turns the pad's left
                                                     // stick by it before OoT reads it (guest status kStickTurned)
inline constexpr std::uint8_t kUnlimited = 1u << 3;  // (2026-11-28) with kFollowing: the brain keeps OoT Link's owned ammo
                                                     // at bag capacity and his magic and life full (items.h unlimited)
inline constexpr std::uint8_t kSneakWalk = 1u << 4;  // (2026-11-29) the host's character sneaks: the brain feeds OoT the
                                                     // pad's left stick capped to a walk (guest status kStickTurned), so
                                                     // Link walks instead of running in place at the host's sneak pace
inline constexpr std::uint8_t kTalkFocus = 1u << 5;  // (2026-12-01) the host focuses a friendly NPC on OoT's Z button:
                                                     // the brain holds OoT's buttons (ZL would raise its shield) and
                                                     // feeds it only the pad's left stick, as for kSneakWalk uncapped
inline constexpr std::uint8_t kStickHold = 1u << 6;  // (2026-12-01) Link holds a beam on the Mirror Shield: the brain feeds
                                                     // OoT a neutral left stick (exclusive) and passes its buttons, so R
                                                     // keeps the shield up in OoT's own guard pose and he can't step away
inline constexpr std::uint8_t kTalkReady = 1u << 7;  // (2026-12-01) a Z press now would be a talk focus: the brain starts
                                                     // the kTalkFocus hold the moment the pad's left trigger starts to
                                                     // move, before OoT counts it as ZL; kTalkFocus follows, or it lets go
}  // namespace host_flags

struct GuestState {
    std::uint64_t tick;      // guest frame counter; stops changing when the reader or the game stops
    double time;             // seconds since the reader started (steady clock)
    std::uint32_t status;    // guest_status:: bits
    std::uint32_t readerPid;
    std::uint64_t guestBase; // host virtual address of guest address 0 (0 = unknown)
    Vec3 linkPos;            // guest world position, metres, Y up (valid with kLinkFound)
    float linkFacing;        // radians: 0 = +Z, positive toward +X (Link's motion is (sin f, cos f) on x, z)
    float cameraYaw;         // v2: the game's camera angle, radians, as reported (see docs/CONTRACT.md)
    std::int16_t life;       // v2: the game's "life" value, -1 = unknown
    std::int16_t maxLife;    // v2
    float cameraPitch;       // v2: the game camera's tilt, radians, + = looking up (valid with kCameraPitch)
    std::uint8_t action;     // v2: guest_action:: kind of the current/last attack (valid with kAction)
    std::uint8_t actionSeq;  // v2: +1 at the start of every attack
    std::uint8_t actionFlags;  // v2: guest_action_flags::
    std::uint8_t hitSeq;     // v2: +1 each time OoT's sword hitbox goes live (valid with kSwordHits)
    std::uint32_t reserved[4];
};

// Written by the host every frame. First slice: raw host values, Skyrim units (Z up).
// Later versions convert to guest units on the host side, as TwilightBridge does.
struct HostState {
    std::uint64_t tick;      // host frame counter
    double time;             // seconds since the host plugin started
    std::uint32_t hostPid;
    std::uint8_t inGame;     // 1 while a save is loaded and the player exists
    std::uint8_t hostFlags;  // v2: host_flags:: bits
    std::uint8_t ageRequest; // v2: +1 each time the host asks the brain to switch Link's age (hotkey); the brain sends
                             // one age toggle per change, only while the game is settled (carved from reserved0)
    std::uint8_t reserved0;
    Vec3 playerPos;          // Skyrim world units
    float playerHeading;     // Skyrim heading, radians
    float stickTurn;         // v2: radians to turn the pad's left stick by before OoT reads it (with host flag
                             // kStickTurn): host camera look yaw minus OoT's camera look yaw mapped into host angles,
                             // in OoT's angle sense (0 = +Z, + toward +X). Carved from reserved, same size.
    std::uint32_t reserved[7];
};

// Each half has its own seqlock: odd = being written. Readers retry until they see the same even value
// before and after copying.
struct Block {
    std::uint32_t magic;
    std::uint32_t version;
    std::atomic<std::uint32_t> guestSeq;
    std::uint32_t pad0;
    GuestState guest;
    std::atomic<std::uint32_t> hostSeq;
    std::uint32_t pad1;
    HostState host;
};

// ---- Link's live skeleton pose (separate mapping; written by the brain, read by hosts) -----------------------
// One local transform per joint of OoT's model skeleton, in the order and with the names the brain lists here. A
// host model built with the same joints (mod/meshes/oot/link/bridge/linkadult_oot.nif) copies them 1:1.
inline constexpr std::uint32_t kPoseMagic = 0x504F4F4F;  // "OOOP" little-endian
inline constexpr std::uint32_t kPoseVersion = 1;
inline constexpr wchar_t kPoseShmName[] = L"Local\\OoTBridge_Pose_v1";
inline constexpr std::uint32_t kMaxJoints = 384;
inline constexpr std::uint32_t kJointNameLen = 48;

struct PoseJoint {     // relative to the parent joint; guest metres and axes (Y up, Link faces +Z)
    float rot[3][3];   // rot[row][col], column vectors: v' = rot * v (scale not included)
    float pos[3];
    float scale[3];
};

struct PoseBlock {
    std::uint32_t magic;
    std::uint32_t version;
    std::atomic<std::uint32_t> seq;  // seqlock over everything below (odd = being written)
    std::uint32_t count;             // joints with a valid name and transform; 0 = no pose right now
    std::uint64_t tick;              // +1 for every pose written
    double time;                     // brain clock, seconds
    std::uint32_t namesId;           // changes whenever names[] changes (hosts rebuild their joint table)
    std::uint32_t flags;             // reserved
    char names[kMaxJoints][kJointNameLen];  // NUL-terminated
    PoseJoint joints[kMaxJoints];
};

static_assert(sizeof(PoseJoint) == 60);
static_assert(offsetof(PoseBlock, names) == 40);
static_assert(offsetof(PoseBlock, joints) == 40 + kMaxJoints * kJointNameLen);
static_assert(sizeof(PoseBlock) == 40 + kMaxJoints * (kJointNameLen + 60));

static_assert(sizeof(GuestState) == 80);
static_assert(sizeof(HostState) == 72);
static_assert(offsetof(Block, guest) == 16);
static_assert(offsetof(Block, hostSeq) == 96);
static_assert(offsetof(Block, host) == 104);
static_assert(sizeof(Block) == 176);

}  // namespace ootbridge
