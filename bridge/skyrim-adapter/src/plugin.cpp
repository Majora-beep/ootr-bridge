// OoT Bridge, Skyrim host adapter (protocol v1): publishes the player's position with a frame counter, reads what
// the brain (guest reader) publishes, and in follow mode (hotkey, default F7) moves the player with OoT Link.
// No hooks: a timer thread queues one task per ~16 ms onto Skyrim's main thread through SKSE's task interface.
#include "mapping.h"
#include "ootbridge/protocol.h"
#include "ootbridge/items.h"

#include <chrono>
#include <fstream>
#include <algorithm>
#include <format>
#include <functional>
#include <random>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <set>
#include <nlohmann/json.hpp>

#include <d3d11.h>
#include <wrl/client.h>
#include <directxtk/CommonStates.h>
#include <directxtk/DDSTextureLoader.h>
#include <directxtk/SpriteBatch.h>
#include <directxtk/SpriteFont.h>
#include <mutex>
#include <DirectXColors.h>
#include <random>
#include <filesystem>
#include <numeric>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#include <psapi.h>
#include <cstring>
#include <bit>

#include <spdlog/sinks/basic_file_sink.h>

namespace {

using Clock = std::chrono::steady_clock;

ootbridge::Block* g_block = nullptr;
const Clock::time_point g_start = Clock::now();
std::atomic<bool> g_taskPending{false};
std::uint64_t g_hostTick = 0;

std::uint64_t g_lastGuestTick = 0;
Clock::time_point g_lastGuestChangeTime{};
// Set once per host tick: true about once a second / four times a second (the tick now runs every Skyrim frame,
// whatever the frame rate, so counting ticks no longer measures time).
bool g_secondTick = false, g_quarterTick = false;
std::atomic<std::int64_t> g_lastFrameTickNs{0};  // when the per-frame hook last ran the host tick
bool g_guestAlive = false;
// Last good copy of the guest half (main thread only). A failed seqlock read is not a lost brain: the Python reader can
// be descheduled (GIL switch, ~5 ms) between its odd and even seq stores, and treating that frame as "no Link" made
// FollowTick re-anchor mid-motion. Liveness still comes only from the guest tick moving (g_guestAlive).
ootbridge::GuestState g_guest{};
std::uint32_t g_guestReadFails = 0;  // since the last 60-tick log line

void SetupLog() {
    auto dir = SKSE::log::log_directory();
    if (!dir) {
        return;
    }
    *dir /= "OoTBridgeSkyrim.log";
    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(dir->string(), true);
    auto log = std::make_shared<spdlog::logger>("global", std::move(sink));
    log->set_level(spdlog::level::info);
    log->flush_on(spdlog::level::info);
    log->set_pattern("[%Y-%m-%d %H:%M:%S.%e] %v");
    spdlog::set_default_logger(std::move(log));
}

#include "crash_report.inl"  // faults with their call stack into this log (2026-11-27)
#include "bridge_light.inl"  // the bridge's point lights with True Light's inverse-square falloff (2026-12-01)

// Skyrim may run elevated (MO2 as admin) while the brain side does not, or the other way round. A mapping made with
// the default DACL of an elevated token admits only admins, so give it one that admits this Windows user (same SID
// in elevated and normal tokens), SYSTEM and admins, and nobody else.
std::wstring CurrentUserSid() {
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return {};
    }
    DWORD len = 0;
    ::GetTokenInformation(token, TokenUser, nullptr, 0, &len);
    std::vector<BYTE> buf(len);
    std::wstring out;
    if (len && ::GetTokenInformation(token, TokenUser, buf.data(), len, &len)) {
        LPWSTR sid = nullptr;
        if (::ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid)) {
            out = sid;
            ::LocalFree(sid);
        }
    }
    ::CloseHandle(token);
    return out;
}

ootbridge::Block* MapBlock() {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, FALSE};
    PSECURITY_DESCRIPTOR sd = nullptr;
    const std::wstring sid = CurrentUserSid();
    if (!sid.empty()) {
        const std::wstring sddl = L"D:(A;;GA;;;" + sid + L")(A;;GA;;;SY)(A;;GA;;;BA)";
        if (::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
            sa.lpSecurityDescriptor = sd;  // kept for the life of the process, like the mapping
        }
    }
    HANDLE mapping = ::CreateFileMappingW(INVALID_HANDLE_VALUE, sd ? &sa : nullptr, PAGE_READWRITE, 0,
                                          static_cast<DWORD>(sizeof(ootbridge::Block)), ootbridge::kShmName);
    if (!mapping) {
        spdlog::error("CreateFileMappingW failed: {}", ::GetLastError());
        return nullptr;
    }
    const bool existed = ::GetLastError() == ERROR_ALREADY_EXISTS;
    void* view = ::MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ootbridge::Block));
    if (!view) {
        spdlog::error("MapViewOfFile failed: {}", ::GetLastError());
        ::CloseHandle(mapping);
        return nullptr;
    }
    auto* block = static_cast<ootbridge::Block*>(view);  // the mapping handle stays open on purpose
    if (block->magic != ootbridge::kMagic) {
        block->version = ootbridge::kVersion;
        block->magic = ootbridge::kMagic;
    }
    spdlog::info("mapped Local\\OoTBridge_v{} ({} bytes, {} by this side), version {}", ootbridge::kVersion,
                 sizeof(ootbridge::Block), existed ? "already created" : "created", block->version);
    return block;
}

bool ReadGuest(ootbridge::GuestState& out) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        const std::uint32_t before = g_block->guestSeq.load(std::memory_order_acquire);
        if (before & 1u) {
            continue;
        }
        std::memcpy(&out, &g_block->guest, sizeof(out));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_block->guestSeq.load(std::memory_order_relaxed) == before) {
            return true;
        }
    }
    return false;
}

void WriteHost(const ootbridge::HostState& in) {
    const std::uint32_t seq = g_block->hostSeq.load(std::memory_order_relaxed);
    g_block->hostSeq.store(seq + 1, std::memory_order_release);  // odd: writing
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(&g_block->host, &in, sizeof(in));
    g_block->hostSeq.store(seq + 2, std::memory_order_release);  // even: done
}

// ---- Skyrim weapons and shields on Link (docs/WEAPONS.md, phase 1) ---------------------------------------------
// The equipped Skyrim weapon and shield are drawn on Link's OoT joints. Frames (tools/weapon_fit_check.py):
// Skyrim weapon NIFs have the grip at the origin, blade +Y, edges +-X; OoT's sword sits on joint Weapon_R with blade
// +Z, edges +-X, so the hand mount turns Skyrim X->X, Y->Z, Z->-Y. Skyrim shield ground models face +Z with up +Y;
// OoT's Hylian Shield on Weapon_L faces +Y, up +Z, centred (0.143, 0.06, 0) m off the joint. Sheathed, the weapon
// (with its own scabbard, "Scb") and the shield ride on Link's back, mounted on Spine_2 (hilt over the right shoulder,
// blade down to the left hip). While the weapon is drawn its empty scabbard stays on the back.
struct GearMount {
    float rot[3][3];
    RE::NiPoint3 pos;
};
// columns = where Skyrim's X, Y, Z axes go in the joint's frame (rot[row][col])
// 2026-11-23 in game: sword and shield were in the wrong hands. OoT Link is left-handed: the sword goes on Weapon_L,
// the shield on Weapon_R. These are the mirror images of the first sword-right / shield-left mounts (bind pose:
// S * Weapon_R = Weapon_L * D, D = diag(1, -1, 1); same derivation as dusklight-adapter link_model.cpp):
//   sword-right {{1,0,0},{0,0,-1},{0,1,0}} pos 0          -> kHandMount (sword on Weapon_L)
//   shield-left {{-1,0,0},{0,0,1},{0,1,0}} pos (10,4.2,0) -> kShieldMount (shield on Weapon_R)
// A Skyrim left-hand weapon (dual wield) goes on Weapon_R with the old sword-right mount.
// 2026-11-24 user screenshot: the shield on the arm showed its inside (hand and bracer in front of it). Skyrim shield
// models face +Z (iron shield: domed front +Z; the Blades shield's deep handle shifts its bound to -Z, but the user saw
// its inside both times its +Z pointed at Link). Live pose, sword out: Weapon_R's +X runs up the forearm to the elbow,
// +Y points away from Link's body (his right), +Z inward-up. So the shield's +Z now goes to joint +Y (front out), its
// up (+Y) along joint +Z, centred 10 up the forearm and 3 out so the arm sits behind it at the handle.
constexpr GearMount kHandMount{{{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}, {0, 0, 0}};
constexpr GearMount kOffHandMount{{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, {0, 0, 0}};
constexpr GearMount kShieldMount{{{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}, {10.0f, 3.0f, 0.0f}};
constexpr const char* kSwordJoint = "Weapon_L";
// OoT's bow in Link's right hand (src/item_tools.inl): Skyrim bow NIFs have the limbs along +Y, grip at the origin and
// the string on -X (arrow +X); on Weapon_R the forearm runs +X to the elbow, so the arrow points out along the arm.
constexpr GearMount kBowMount{{{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}, {0, 0, 0}};
constexpr const char* kShieldJoint = "Weapon_R";
constexpr GearMount kSheathMount{{{0.4679f, -0.8838f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.8838f, 0.4679f, 0.0f}}, {18.96f, -13.3f, -9.1f}};
// 2026-11-23 in game (user screenshots): the first back mount showed the shield's inside. The fix then only rolled it
// 180 degrees in its own plane (X and Y columns reversed): its +Z front still pointed into Link's back (Spine_2 +Y =
// forward). 2026-11-24: front (+Z) now to Spine_2 -Y (out of his back), up (+Y) along the spine (+X).
// 2026-11-26 user: "shields could be a tiny bit lower on links back": 5 units further down the spine (Spine_2 +X up).
constexpr GearMount kShieldBackMount{{{0, 1, 0}, {0, 0, -1}, {-1, 0, 0}}, {-2.84f, -16.8f, 1.4f}};


// ---- Settings: Data\SKSE\Plugins\OoTBridgeSkyrim.ini (key=value; sections and ; comments ignored) ----------
struct Settings {
    float scale = 70.0f;          // Skyrim units per OoT metre
    bool mirror = false;          // true if OoT turns out left-handed (movement mirrored against Link's facing)
    std::uint32_t hotkey = 0x41;  // DirectInput scan code; 0x41 = F7
    bool camera = true;           // Skyrim's third-person camera yaw follows OoT's camera
    float pitchScale = 1.0f;      // multiplier on OoT's camera tilt (0 = keep Skyrim's own tilt)
    float maxPitchDeg = 89.0f;    // tilt limit; OoT's camera was measured from -89 to +84 degrees
    float maxStepUp = 45.0f;      // Skyrim units a single step may climb
    float maxStepDown = 300.0f;   // ground further below than this counts as a drop: the step is refused
    // Steep ground (user, 2026-12-01: "link can seemingly just jog up mountains"): the step check only refused walls
    // and risers, and a hillside rises a few units per step, so any slope was walkable. Ground steeper than this
    // (degrees from level) refuses steps that climb it, as Skyrim's character controller does; 0 = off.
    float maxSlopeDeg = 50.0f;
    bool slopeSlide = true;       // standing on ground steeper than MaxSlopeDegrees slides Link down it
    int animMode = 2;             // starting animation mode (see kAnimModeNames)
    std::uint32_t animKey = 0x42; // F8: cycle animation modes
    float runSpeed = 5.4f;        // Link's running speed in OoT metres/s (measured): full stick
    // Sprint (user, 2026-11-29: "when sprinting in oot it doesnt feel like im sprinting very fast in skyrim ... add a
    // stamina cost"). OoT's B-sprint is only ~20% over its run (log: run 5.4-5.8 m/s, sprint 6.1-6.8), Skyrim's sprint
    // ~1.5x its run. While B is held and Link is moving, follow steps are SprintBoost times OoT's and Skyrim's stamina
    // drains SprintStaminaPerSecond (regen paused, as Skyrim's sprint does); out of stamina, Link is back to OoT's pace
    // until B is let go. sprint.inl.
    float sprintBoost = 1.35f;
    float sprintStaminaPerSecond = 10.0f;
    std::uint32_t sprintButton = 0x2000;  // Xbox B
    bool blockBackgroundPad = true;  // Skyrim ignores the controller while its window is not focused
    bool padToOoTWhenFocused = true; // follow mode gives the controller to OoT even while Skyrim is focused (fullscreen)
    std::uint32_t activateButton = 0x1000;  // gamepad code that activates in front while following (0x1000 = Xbox A)
    bool showModel = true;        // show OoT Link's model, posed live from OoT's own skeleton
    std::uint32_t modelKey = 0x43;  // F9: model on/off
    std::uint32_t ageKey = 0x44;    // F10: ask OoT to switch Link between adult and child (2026-11-25)
    // User, 2026-11-26: "praying at a shrine of akatosh would actually trigger the switch" (Akatosh, the time god,
    // standing in for OoT's Temple of Time). Activating an activator whose name holds this text (case ignored)
    // switches Link's age the same way as AgeKey. Empty = off.
    std::string ageShrine = "Akatosh";
    bool modelNeedsFollow = true; // only while follow mode is on (off: whenever a live pose arrives)
    bool cloth = true;            // spring physics for OoT's cloth bones (cap, skirt, sleeves...) that arrive at rest
    // 2026-11-24 user: hair, cap and tunic physics "still too high". Was 20 / 10 / 0.25 / 40: the cap's 7-bone chain
    // could bend 7 x 40 degrees. Stiffer, damped near critical (2 sqrt(45) = 13.4), little sag, 10 degrees a bone.
    float clothStiffness = 45.0f; // pull back toward the rest pose, per second
    float clothDamping = 18.0f;   // loss of swing, per second
    float clothGravity = 0.1f;    // fraction of real gravity
    float clothMaxAngle = 10.0f;  // degrees one cloth bone may swing away from its rest pose
    // User, 2026-11-26: "watch how oot handles the movement physics on links clothing and hat and copy it correctly".
    // 1 = OoT's own Havok cloth setup (src/oot_cloth.inl, SKSE\Plugins\OoTBridgeCloth_<Age>.json) for the hat, skirt,
    // sleeves, hair...; 0 = the springs above. ClothExtraDamping: extra loss per second on top of OoT's (its 0.001/s
    // left the child's hat swinging while he stood still, offline test).
    bool clothOoT = true;
    float clothExtraDamping = 2.0f;
    // User, 2026-12-01: walking indoors blew Link's hair back and swung his sleeves; that is for running/sprinting.
    // Share of Link's movement the OoT cloth ignores (rides along rigidly) at walk speed and at run speed; past run
    // speed (sprint) it fades to 0 = OoT's full swing. src/oot_cloth.inl.
    float clothWalkFollow = 0.8f;
    float clothRunFollow = 0.35f;
    // Skirt lift for leg poses OoT didn't make (foot IK on slopes, overlays): the skirt's top ring turns with the extra
    // thigh swing as OoT's own clips key it (skirtlift below). 0 = off.
    bool skirtLift = true;
    // Which Ph_* bone groups are cloth or hair (the name part after "Ph_", digits dropped). Other Ph_ bones (eyelids,
    // eyebrows, shoulder/elbow/knee helpers) are not cloth: OoT drives them some other way, and swinging them made
    // Link half-blink.
    bool showGear = true;         // Skyrim weapons and shields on Link (docs/WEAPONS.md)
    float gearScale = 1.0f;       // size of gear on Link (1 = Skyrim's own size)
    float shieldScale = 0.8f;     // extra factor for shields (user, 2026-11-23: "the shield is a little big")
    // Skyrim's own gear on young Link (user, 2026-11-29: "kokiri sword and shield should be scaled for child link"):
    // child Link is ~0.7 of adult Link's height. The remake's own models (tools/export_relics_nifs.py, NIF root extra
    // data "OoTBridgeGear" = "true-scale") are held at their real size instead, with no GearScale / ShieldScale /
    // ChildGearScale: the Kokiri Sword and Deku Shield are already child-sized, the Mirror Shield adult-sized.
    float childGearScale = 0.72f;
    // ...but only on these (user, 2026-12-01: "remove swords and shields scaling to young links size unless its the
    // kokiri sword, the razor sword ..., the phantom sword ... or the gilded sword from relics of hyrule"): a weapon or
    // shield whose name holds one of these (any case) gets ChildGearScale; everything else keeps its own size on young
    // Link. Relics of Hyrule's names: Kokiri Sword (+ Duplicate, Reforged), Razor Sword (+ Duplicate), Phantom Sword /
    // True Phantom Sword (not Phantom's Battlesword), Gilded Sword (+ Duplicate). Then (same day: "termian shield, spirit
    // shield, shield of antiquity, shield of four swords, mirror shield of the well, mirror shield of termina"): Terminan
    // Shield (not Terminan Hero's Shield), Spirit Shield, Shield of Antiquity, Shield of Four Souls (Relics of Hyrule's
    // name for the Four Swords one), Mirror Shield of the Well, Mirror Shield of Termina. Shields keep ShieldScale on top.
    // INI ChildScaledGear, comma-separated.
    std::vector<std::string> childScaledGear{"kokiri sword",        "razor sword",          "phantom sword",
                                             "gilded sword",        "terminan shield",      "spirit shield",
                                             "shield of antiquity", "shield of four souls", "mirror shield of the well",
                                             "mirror shield of termina"};
    // OoT swings -> real Skyrim attacks while following (user, 2026-11-23: "make Link's swings with follow on actually
    // equip the sword and do damage"). OoT's sword button on the pad: 0x4000 = Xbox X (seen in the log 2026-11-23;
    // B = 0x2000 is OoT's sprint/dodge here).
    bool swingAttacks = true;
    std::uint32_t attackButton = 0x4000;
    float autoSheatheSeconds = 10.0f;  // sheathe again after this long without a swing (not while in combat)
    // Timing (user, 2026-11-25: Skyrim's swing showed up "after i've completed the swing already"). OoT swings ~150 ms
    // after its sword button and its hitbox is live ~165-255 ms after it; Skyrim's attack needs its own wind-up before
    // its hit frame. Started at the button, Skyrim hit before OoT swung (2026-11-24); started at OoT's swing, after it
    // had finished. So the Skyrim attack now starts this long after the button press (-1 = at OoT's swing start, the
    // old way). Each swing logs "swing timing" (button -> Skyrim hit frame vs button -> OoT hitbox) to tune it.
    // 2026-11-25 measured (26 swings, real pad): OoT's hitbox is live 30-65 ms after the button, Skyrim's HitFrame came
    // ~365 ms after its attack started. So the attack now starts at the press and, in follow mode only, the hidden
    // Skyrim body's swing plays AttackSpeed times faster (graph variable weaponSpeedMult), so its hit lands with OoT's.
    // 2026-11-26 log (67 swings, AttackSpeed 6, AttackDelayMs 0): sped up, Skyrim's hit frame comes 17-35 ms after its
    // attack starts, but the speed only took on swings chained onto a sped-up one. From rest it hit at ~370 ms (the
    // graph reads weaponSpeedMult as the attack starts, and it had been set just after). Sped-up swings that start at the
    // press hit ~30 ms after the button, while OoT's hitbox goes live 150-330 ms after it, so they came early instead.
    // Now: the speed is held all the time a melee weapon is out in follow mode (HoldAttackSpeed), and the attack starts
    // when OoT's swing starts (-1), which is the frame its hitbox goes live, so Skyrim's hit follows ~20-35 ms later.
    float attackDelayMs = -1.0f;
    float attackSpeed = 6.0f;          // 1 = Skyrim's own speed
    // Link's combat voice from the remake (user, 2026-11-25; src/link_voices.inl), follow mode only
    bool linkVoices = true;
    float voiceVolume = 1.0f;
    // User, 2026-11-26: "the base skyrim character voice would play after links hyaats". While following, the Skyrim
    // character gets a voice type with no lines (its attack/hit/death grunts stay silent); put back when follow ends and
    // before every save (src/link_voices.inl).
    bool muteSkyrimVoice = true;
    // User, 2026-11-26: "swap skyrims ui to be something similar to oot, stuff like dialogue windows". Skyrim's dialogue
    // menu drawn as the remake's talk window and choice buttons (src/dialogue_ui.inl). Works with or without follow.
    bool ootDialogue = true;
    // User, 2026-11-26: "a game UI similar to OOTs for skyrim, so i can see what item i have selected among other
    // things". While following: B/A/RT buttons (sword, action, the RT item), magic meter, rupees (src/oot_hud.inl).
    bool ootHud = true;
    // The BotW stamina wheel beside Link (oot_hud.inl). User, 2026-11-29: "disable the custom stamina wheel as i
    // downloaded a mod that already does that" - off: no wheel, and Skyrim's stamina meter is left to that mod.
    bool staminaWheel = false;
    // Its look (user, 2026-11-30: "make another stamina wheel but in the style of skyward sword, and let you switch
    // between styles in the menu"): 0 = BotW (green ring beside Link's head), 1 = Skyward Sword (a lime-slice disc in
    // a gold rim by his waist, draining right to left).
    int staminaWheelStyle = 0;
    // User, 2026-11-26: "can you do something with the compass" -> "Restyle the compass bar" (src/compass_ui.inl).
    bool ootCompass = true;
    // User, 2026-11-27: "can we get oot bow camera and UI into skyrim when the bow is drawn": while OoT's camera is
    // in close (aiming), Skyrim's camera sits where OoT's does, with the remake's reticle (src/aim_camera.inl).
    bool ootAimCamera = true;
    float aimCameraRadius = 1.2f;  // OoT's camera within this many metres of Link (horizontally) = an aim view
    // the RT aim view's spot behind Link (metres at adult size; x0.72 for child Link): back, right, up (2026-11-30)
    float aimCamBack = 1.9f, aimCamRight = 0.55f, aimCamUp = 1.75f;
    // 2026-11-30 ("the camera is zoomed in too much", "the way the camera functions should be exactly like adult links
    // bow camera"): the aim view no longer moves Skyrim's camera to that spot unless AimCameraMove=1 - the camera stays
    // the follow camera, turned with Link (the adult bow's camera before the move ever worked)
    bool aimCamMove = false;
    // "i want the scrub to physically appear": the Business Scrub's size (x the remake's own: 1 = his real size, leaves
    // ~2.5 m up; 2026-11-29 "he is far too small" at the old ScrubHeight 1 m) and distance in front of Link (metres)
    float scrubScale = 1.0f;
    float scrubDistance = 1.6f;
    float dialogueTextSpeed = 45.0f;  // letters a second the NPC's line types out at
    // OoT's own sword hits (2026-11-24 user: hits landed "before the swing animation actually starts", and "the spin
    // attack doesnt hit in multiple directions"): when the reader sees OoT's sword hitbox go live, hostile actors the
    // blade reaches take the hit right then. Reach from Link's centre to the target's edge, Skyrim units.
    float swordReach = 130.0f;
    float spinReach = 170.0f;
    float swordArcDeg = 150.0f;   // a slash or jump attack reaches this wide in front; a spin attack all around
    // 2026-11-30 (user: "the hitbox should be links actual weapon not a radius", "exactly like" Precision): Precision's
    // attack capsule on the sword in Link's hand, sized and timed by Precision's own settings (src/blade_hit.inl).
    // Off = the reach cone above.
    bool bladeHitbox = true;
    bool bladeDebug = false;       // log every frame of the sweep
    // 2026-12-01 (user: "porting the hit effects from links attacks to skyrim"): the remake's hit effects where the
    // blade lands (src/hit_fx.inl), its hit sounds, and sparks when the blade strikes a wall
    bool hitEffects = true;
    bool hitSounds = true;
    bool replaceImpactSounds = true;  // Skyrim's impact sounds muted on the blade's hits (the remake's play instead)
    bool wallSparks = true;
    // Easing of what follow mode shows (seconds to cover ~63% of the way; 0 = off). User, 2026-11-23: "too shaky".
    float followSmoothing = 0.06f;   // position (and ground height)
    float headingSmoothing = 0.05f;  // the way the player faces
    float cameraSmoothing = 0.08f;   // Skyrim's camera following OoT's camera
    GearMount bowMount = kBowMount;  // INI BowPos / BowRot (see ParseMountKey)
    std::string bowJoint = "Weapon_R";
    GearMount handMount = kHandMount, sheathMount = kSheathMount, shieldMount = kShieldMount,
              shieldBackMount = kShieldBackMount;
    // 2026-11-24 user: the hat "still to high its jerking up and down" even at 10 degrees a bone: the cap groups
    // (Cap, HatFringe, HatString, Feather) are out and keep OoT's own pose.
    std::string clothBones = "SkirtAdult,Sleeve,BackHair,FrontHair,SideHairAdult,Earing,Porch,WaistBelt,Belt,Skirt,SideHair";
    // OoT's Z-targeting, ported (user, 2026-11-25). Measured in OoT 2026-11-25: holding ZL (Xbox LT, Skyrim code 0x9)
    // with nothing to target locks Link's facing and puts the camera behind him; the stick then strafes; letting go
    // frees the facing (hold mode). While ZL is held in follow mode the plugin picks a Skyrim actor the way OoT picks
    // a target and keeps turning the OoT->Skyrim mapping so Link's locked facing points at it: strafing circles it,
    // forward closes in, and Skyrim's attacks land on it. Distances in Skyrim units.
    bool lockOn = true;
    // Back/View on the pad opens Skyrim's menu while following (user, 2026-11-25: "set it to back, but disable the back
    // button in oot when follow mode is on"). OoT doesn't get Back then: Longshot's own binding for it is off
    // (pad_minus=-1) and the reader passes Back on to OoT as Minus only when follow mode isn't driving.
    std::uint32_t menuButton = 0x20;  // Skyrim gamepad code (0x20 = Back/View); 0 = off
    // Holding MenuButton this long opens the OoT item menu instead (src/item_menu.inl; user, 2026-11-25: switch OoT
    // items from Skyrim, "perhaps a seperate menu mimicking oot"). A tap stays Skyrim's menu.
    bool itemMenu = true;
    std::uint32_t itemMenuHoldMs = 350;
    // Songs played on OoT's own ocarina while following (user, 2026-11-28: the passthrough uses "the dpad function for
    // the actual ocarina with animations"): the song lock (tools/make_song_lock.py + the reader) keeps their effects
    // out of OoT and src/ocarina.inl does them here; the song's replay always plays here (the song lock cuts OoT's).
    // OoTSongSound: also ring the success chime here (OoT rings its own).
    // OoTSongBanner: the staff with the song's notes, its crest and title, as the Skyrim-side ocarina shows them.
    bool ootSongs = true;
    bool ootSongSound = false;
    bool ootSongBanner = true;
    // OoTNoteButtons: the pad buttons of OoT's five notes, low D, F, A, B, high D (2026-11-29: "inputs are still not
    // being tracked in skyrim"). From the remake's OcarinaKeyAssign caption (Normal: L R Y X A) through Longshot's
    // positional pad (the remake's A/X/Y = the Xbox pad's B/Y/X): LB RB X Y B. Mirrored onto the staff here while
    // OoT's ocarina is out, and a learned song played on them works here even if OoT doesn't report it.
    std::string ootNoteButtons = "LB,RB,X,Y,B";
    // OcarinaBend: the left stick bends a held note's pitch, up to two semitones at full tilt (OoT's ocarina on the N64,
    // AudioOcarina_BendPitchTwoSemitones; 2026-11-29). 0 = notes at their own pitch only.
    bool ocarinaBend = true;
    // SongReplayDelay: seconds from a correct song to its replay, so OoT's success chime rings out first (2026-11-29:
    // 0.7 cut the chime's last note; the chime is ~1.15 s).
    float songReplayDelay = 1.4f;
    // Unlimited resources while following (user, 2026-11-28: "so there is never the issue in skyrim where link cant do
    // something because he doesnt have the actual resource in OOT"): host flag kUnlimited -> the reader keeps OoT's
    // owned ammo at bag capacity and its magic and life full - OoT's side only ("unlimited refills should be on the oot
    // side NOT the skyrim side"): the counts this side sees and spends are Link's real ones (the reader's ledger).
    bool unlimitedResources = true;
    // OoT's bow on RT -> a Skyrim bow and Skyrim arrows (src/item_tools.inl; user, 2026-11-25: Link should "use skyrim
    // bows he finds"). BowButton: Skyrim gamepad code of OoT's RT (0xA = right trigger). The bow's draw plays
    // BowDrawSpeed times faster (OoT fires ~0.5 s after the press); the melee weapon comes back after BowRestoreSeconds.
    bool ootBow = true;
    std::uint32_t bowButton = 0xA;
    float bowDrawSpeed = 2.0f;
    float bowRestoreSeconds = 4.0f;
    bool hammerTwoHand = true;   // INI HammerTwoHand: Link's right hand put on the hammer's handle as the remake grips it
                                 // (item_models.inl; 2026-11-28 from Wait_Hammer's FK - the first guess twisted the arm)
    std::uint32_t lockButton = 0x9;   // Skyrim gamepad code of OoT's Z button (0x9 = left trigger = Switch ZL)
    float lockRange = 1500.0f;        // a new target must be this close (~21 m)
    float lockKeepRange = 2200.0f;    // the lock breaks beyond this
    float lockAngleDeg = 70.0f;       // a new target must be within this angle of where the camera looks
    // Non-hostile people can be targeted too (OoT targets NPCs). Off (user, 2026-11-29: "lock on function should not
    // work on non hostile targets, hitting left trigger should still bring up shield though"): Z then locks enemies
    // only, a lock lets go when its target stops being hostile, and LT with no enemy is OoT's free Z (the shield is
    // OoT's guard flag, GuardTick in item_tools.inl, so it comes up either way).
    bool lockNPCs = false;
    bool lockTeammates = false;       // followers
    // Talk focus (user, 2026-12-01: "like in oot where in can focus on a non hostile npc without bringing up my shield or
    // the ztargetting arrows, mostly for conversation purposes" - on the same button as Z-targeting): Z with no enemy to
    // target focuses someone Link can talk to (followers too): the lock-on camera and Navi in her talk colour, no arrows,
    // no Skyrim block, no tool homing; host flag kTalkFocus has the reader hold OoT's buttons (the left stick still
    // walks Link round them), so OoT never sees ZL and doesn't raise the shield. INI TalkFocus.
    bool talkFocus = true;
    float lockLostSeconds = 1.5f;     // the lock breaks after this long without line of sight
    float lockTurnSmoothing = 0.08f;  // seconds: how fast Link swings round to face a new target
    bool lockPitch = true;            // the camera tilts toward the target
    // Navi (user, 2026-11-25: "use navi as the lock on"): the remake's own Navi model and animations
    // (meshes\oot\navi\navi.nif, SKSE\Plugins\OoTBridgeNavi.bin) float beside Link and fly to the Z-target.
    // Hitbox (user, 2026-11-29: "make skyrim player hitbox match child/adult link when follow mode is on"): while
    // following, the player's Skyrim scale makes its height Link's (collision capsule, hit shapes, reach); player_hitbox.inl
    bool hitboxMatchLink = true;
    // FollowOnLaunch (user, 2026-11-29: "make it so follow mode is enable by default on launch, also add a setting in the
    // menu to disable this"): follow starts by itself once per launch, at the first save load, as soon as OoT is there
    bool followOnLaunch = true;
    float linkHeightAdult = 1.68f;    // metres (exported Player_Adult skeleton, MODLOG)
    float linkHeightChild = 1.08f;    // metres (1.68 x child/adult Skl_Root 0.584 / 0.906)
    bool showNavi = true;
    float naviScale = 1.5f;           // x her real size (her body is 9 cm across)
    RE::NiPoint3 naviOffset{-25.0f, -10.0f, 135.0f};  // idle spot from the player: right, forward, up (Skyrim units)
    float naviWander = 0.5f;          // share of her own OoT drifting path (Fly_Adult_L) round that spot
    // Navi as a light source (user, 2026-11-29: "she should be a light source like in oot, she looks very flat"): a
    // real point light on her in her colour, and her glow layers (core, glow, aura, glint, fur) brightness
    bool naviLight = true;
    float naviLightRadius = 40.0f;    // Skyrim units (70 a metre); 2026-11-30 user: "too big ... the light source around her only" (was 220)
    float naviLightStrength = 1.0f;   // the light's fade (brightness) in her colour
    float naviGlow = 1.0f;            // x the glow layers' brightness (0 = none: just her body and wings)
    // indoors (an interior cell) she is dimmer (user, 2026-11-29: "navi is too bright indoors"): x glow, x light, x radius
    float naviIndoorGlow = 0.6f;
    float naviIndoorLight = 0.6f;
    float naviIndoorRadius = 0.75f;
    float naviIndoorSize = 0.85f;     // x the glow's size indoors
    float naviGlowSize = 1.0f;        // x the size of her glow ball (navi.nif's NaviHalo), 2026-11-30
    float naviPulse = 1.0f;           // x her breathing flicker (0 = steady)
    bool naviDust = true;             // her fairy dust trail (user, 2026-11-29: "give her the fairy dust trail")
    // OoT's lock-on arrows next to Navi (user, 2026-11-25: "add back in the arrows ... make the arrows red"): drawn on
    // screen round the target (src/hearts_hud.inl), so they are always lit (the 3D triangles came out black).
    bool lockArrows = true;
    // 2026-11-29 (user's remake screenshot: "make my ztargetting arrows and navi glow color when locked on look closer
    // to this"): the remake's pale salmon (sampled 222,167,154) and a dim red-orange halo; was 1.0 0.15 0.1, no halo
    RE::NiColor lockArrowColor{0.88f, 0.66f, 0.61f};
    RE::NiColor lockArrowGlow{0.62f, 0.24f, 0.13f};
    // OoT hearts in place of Skyrim's health bar while following (user, 2026-11-25; src/hearts_hud.inl)
    bool showHearts = true;
    int heartContainers = 0;          // 0 = as many as Link has in OoT (10 while unknown)
    float heartSize = 0.041f;         // heart height, share of the screen height (the remake's HUD, 2026-11-29)
    float heartsX = 0.0417f, heartsY = 0.031f;  // top left corner of the first heart, share of the screen
    // Her glow (user, 2026-11-25: "make her glow red when targeting"): beside Link, over an enemy, over anyone else
    // Navi's hints (src/navi_hints.inl; user, 2026-11-28: "pressing right on the dpad has navi give you a hint in
    // skyrim"): NaviHintButton (Skyrim gamepad code, 0x8 = D-pad right) while following (NaviHintNeedsFollow), or
    // NaviHintKey (keyboard scan code, 0 = none) at any time. Hints: SKSE\Plugins\OoTBridgeNaviHints\*.json.
    bool naviHints = true;
    std::uint32_t naviHintButton = 0x8;
    std::uint32_t naviHintKey = 0;
    bool naviHintNeedsFollow = true;
    float naviTextSpeed = 40.0f;      // letters a second
    float naviReadSeconds = 2.5f;     // a page stays at least this long once typed
    bool naviVoice = true;            // "Hey!" / "Listen!" (Sound\oot\navi)
    // what she says on every hint request (user, 2026-11-28: "have navi play the Hey! voiceline", "make it either hey
    // or listen"): clip groups or exact clips, space separated, one picked at random; empty = each hint's own "voice"
    std::string naviHintVoice = "Attention";
    // her little comments in the remake's speech balloon (src/navi_comments.inl): on, seconds between two, size, and
    // the balloon's fill (its glowing edge is NaviColorIdle)
    bool naviComments = true;
    float naviCommentGap = 20.0f;
    float naviCommentScale = 1.0f;
    RE::NiColor naviCommentFill{0.05f, 0.10f, 0.22f};
    bool naviQuestHints = true;       // her first hint: the quest tracked in the journal (not before a dungeon's own)
    bool naviAlerts = true;           // she calls out on walking into a place with an unread "alert" hint
    float naviAlertCooldown = 45.0f;  // seconds between two call-outs
    int naviHintDebug = 0;            // 1: log the place (location chain, keywords, cell) on each press; 2: also show it
    RE::NiColor naviColorTalk{0.55f, 1.0f, 0.55f};  // her glow while talking / wanting to talk
    RE::NiColor naviColorIdle{0.75f, 0.95f, 1.0f};  // her light's colour in the remake (Effect/Dm_Npc_Navi PointLight)
    // 2026-11-29 (the remake screenshot): her lock-on glow is orange, red-orange halo (sampled 170,84,50) round a warm
    // near-white core (her inner layers mix toward white); was 1.0 0.12 0.08
    RE::NiColor naviColorEnemy{1.0f, 0.5f, 0.25f};
    RE::NiColor naviColorOther{1.0f, 0.5f, 0.25f};
    int fluidMotionPlayer = 0;  // FluidMotionPlayer: 0 = Fluid Motion's player layer switched off (fluid_motion.inl), 1 = left alone
    bool navmeshGround = true;  // NavmeshGround: Skyrim's navmesh as ground where follow's collision rays find none
    // [Parkour] (parkour_compat.inl, 2026-11-29: SkyParkour, Skyrim's Paraglider, Better Jumping NG)
    bool skyParkourBlock = true;   // SkyParkourBlock: SkyParkour stands down while following (the bridge's mantle climbs)
    bool glide = true;             // Glide: hold jump while falling (paraglider found) glides, like Skyrim's Paraglider
    std::uint32_t glideButton = 0; // GlideButton: gamepad code; 0 = Skyrim's own Jump button on the pad
    float glideHoldSeconds = 0.15f;
    float glideMinHeight = 150.0f; // GlideMinHeight: units of fall below Link before the glider may open
    float glideFallSpeed = 0.0f;   // GlideFallSpeed: units/s down while gliding; 0 = Paraglider.ini's fFallSpeed
    float glideGaleSpeed = 0.0f;   // GlideGaleSpeed: units/s up under Tarhiel's Gale; 0 = Paraglider.ini's fGaleSpeed
    std::string gliderModel = "NickNak\\ParaGlider.nif";  // GliderModel: drawn over Link's hands (empty = none)
    RE::NiPoint3 gliderPos{0.0f, 0.0f, 25.0f};  // GliderPos: x right, y forward, z up from the hands (Skyrim units)
    RE::NiPoint3 gliderRot{0.0f, 0.0f, 0.0f};   // GliderRot: degrees, Euler XYZ in the glider's own frame
    float gliderScale = 1.0f;
    float mantlePushSeconds = 0.5f;  // MantlePushSeconds: pushing into a ledge this long starts the mantle
    bool mantleVault = true;       // MantleVault: low thin obstacles (fences, rails, low walls) climbed over, not onto
    bool mantleLedgeRules = true;  // MantleLedgeRules: SkyParkour's ledge checks (flat top, no invisible walls/trees)
} g_settings;

#include "mod_compat.inl"  // SKSE Menu Framework windows take the pad; Detailed MiniMap's pad combos / corner (2026-11-29)
namespace animint {  // Animated Interactions + Link's own door / chest clips: animated_interactions.inl (2026-11-29)
bool ParseKey(const std::string& key, const std::string& value);
bool OnActivate(RE::PlayerCharacter* player, RE::TESObjectREFR* ref);
bool HoldsHeading();
bool KeepVisible(RE::NiAVObject* o);
}  // namespace animint
namespace freeclimb {  // freeclimb_compat.inl (FreeClimb with follow mode; included with follow mode below)
bool ParseKey(const std::string& key, const std::string& value);
bool WantsPad();
bool Holding();
}  // namespace freeclimb

// [Parkour] keys (own function: the main else-if chain is at MSVC's nesting limit, C1061)
bool ParseParkourKey(const std::string& key, const std::string& value) {
    auto vec = [](const std::string& v) {
        std::istringstream in(v);
        float x = 0, y = 0, z = 0;
        in >> x >> y >> z;
        return RE::NiPoint3{x, y, z};
    };
    if (key == "SkyParkourBlock") {
        g_settings.skyParkourBlock = std::stoi(value) != 0;
    } else if (key == "Glide") {
        g_settings.glide = std::stoi(value) != 0;
    } else if (key == "GlideButton") {
        g_settings.glideButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
    } else if (key == "GlideHoldSeconds") {
        g_settings.glideHoldSeconds = std::clamp(std::stof(value), 0.0f, 2.0f);
    } else if (key == "GlideMinHeight") {
        g_settings.glideMinHeight = std::clamp(std::stof(value), 0.0f, 5000.0f);
    } else if (key == "GlideFallSpeed") {
        g_settings.glideFallSpeed = std::clamp(std::stof(value), 0.0f, 2000.0f);
    } else if (key == "GlideGaleSpeed") {
        g_settings.glideGaleSpeed = std::clamp(std::stof(value), 0.0f, 5000.0f);
    } else if (key == "GliderModel") {
        g_settings.gliderModel = value;
    } else if (key == "GliderPos") {
        g_settings.gliderPos = vec(value);
    } else if (key == "GliderRot") {
        g_settings.gliderRot = vec(value);
    } else if (key == "GliderScale") {
        g_settings.gliderScale = std::clamp(std::stof(value), 0.05f, 10.0f);
    } else if (key == "MantleVault") {
        g_settings.mantleVault = std::stoi(value) != 0;
    } else if (key == "MantlePushSeconds") {
        g_settings.mantlePushSeconds = std::clamp(std::stof(value), 0.0f, 3.0f);
    } else if (key == "MantleLedgeRules") {
        g_settings.mantleLedgeRules = std::stoi(value) != 0;
    } else {
        return false;
    }
    return true;
}

// "HandPos=x y z" (Skyrim units, joint frame) moves a mount; "HandRot=x y z" (degrees, Euler XYZ in the gear's own
// frame) turns the gear on it. Mounts: Hand, Sheath (weapon on the back), Shield (on the arm), ShieldBack.
// ClothOoT / SkirtLift / ClothExtraDamping (own function: the settings parser's else-if chain is at MSVC's nesting
// limit, C1061)
bool ParseClothKey(const std::string& key, const std::string& value) {
    if (key == "ClothOoT") {
        g_settings.clothOoT = std::stoi(value) != 0;
    } else if (key == "SkirtLift") {
        g_settings.skirtLift = std::stoi(value) != 0;
    } else if (key == "ClothExtraDamping") {
        g_settings.clothExtraDamping = std::clamp(std::stof(value), 0.0f, 50.0f);
    } else if (key == "ClothWalkFollow") {
        g_settings.clothWalkFollow = std::clamp(std::stof(value), 0.0f, 1.0f);
    } else if (key == "ClothRunFollow") {
        g_settings.clothRunFollow = std::clamp(std::stof(value), 0.0f, 1.0f);
    } else {
        return false;
    }
    return true;
}

bool ParseMountKey(const std::string& key, const std::string& value) {
    GearMount* m = nullptr;
    std::string_view k(key);
    for (auto [prefix, mount] : {std::pair<const char*, GearMount*>{"Hand", &g_settings.handMount}, {"Sheath", &g_settings.sheathMount},
                                 {"ShieldBack", &g_settings.shieldBackMount}, {"Shield", &g_settings.shieldMount},
                                 {"Bow", &g_settings.bowMount}}) {
        if (k.rfind(prefix, 0) == 0 && (k.substr(std::strlen(prefix)) == "Pos" || k.substr(std::strlen(prefix)) == "Rot")) {
            m = mount;
            k.remove_prefix(std::strlen(prefix));
            break;
        }
    }
    if (!m) return false;
    std::istringstream in(value);
    float x = 0, y = 0, z = 0;
    in >> x >> y >> z;
    if (!in) return false;
    if (k == "Pos") {
        m->pos = {x, y, z};
    } else {
        RE::NiMatrix3 e;
        const float d2r = 3.14159265f / 180.0f;
        e.SetEulerAnglesXYZ(x * d2r, y * d2r, z * d2r);
        float out[3][3];
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                out[a][b] = m->rot[a][0] * e.entry[0][b] + m->rot[a][1] * e.entry[1][b] + m->rot[a][2] * e.entry[2][b];
        std::memcpy(m->rot, out, sizeof(out));
    }
    return true;
}

void LoadSettings() {
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (f && std::getline(f, line)) {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[' || eq == std::string::npos) {
            continue;
        }
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            s.erase(0, s.find_first_not_of(" \t"));
            s.erase(s.find_last_not_of(" \t\r") + 1);
        };
        trim(key);
        trim(value);
        try {
            // outside the else-if chain below: one more link there passes MSVC's nesting limit (C1061)
            if (key == "OcarinaBend") {
                g_settings.ocarinaBend = std::stoi(value) != 0;
                continue;
            }
            if (key == "SongReplayDelay") {
                g_settings.songReplayDelay = std::clamp(std::stof(value), 0.0f, 5.0f);
                continue;
            }
            if (key == "FollowOnLaunch") {
                g_settings.followOnLaunch = std::stoi(value) != 0;
                continue;
            }
            if (key == "FluidMotionPlayer") {
                g_settings.fluidMotionPlayer = std::stoi(value) != 0 ? 1 : 0;
                continue;
            }
            if (key == "NavmeshGround") {
                g_settings.navmeshGround = std::stoi(value) != 0;
                continue;
            }
            if (key == "MaxSlopeDegrees") {
                g_settings.maxSlopeDeg = std::clamp(std::stof(value), 0.0f, 89.0f);
                continue;
            }
            if (key == "SlopeSlide") {
                g_settings.slopeSlide = std::stoi(value) != 0;
                continue;
            }
            if (ParseParkourKey(key, value)) {
                continue;
            }
            if (freeclimb::ParseKey(key, value)) {  // [Parkour] FreeClimb* (freeclimb_compat.inl)
                continue;
            }
            if (modcompat::ParseKey(key, value)) {  // [OtherMods] (mod_compat.inl)
                continue;
            }
            if (animint::ParseKey(key, value)) {  // [OtherMods] AnimInt* / OoTDoorClip / OoTChestClip
                continue;
            }
            if (key == "Scale") {
                g_settings.scale = std::stof(value);
            } else if (key == "MirrorZ") {
                g_settings.mirror = std::stoi(value) != 0;
            } else if (key == "Hotkey") {
                g_settings.hotkey = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "MaxPitchDegrees") {
                g_settings.maxPitchDeg = std::clamp(std::stof(value), 0.0f, 89.9f);
            } else if (key == "PitchScale") {
                g_settings.pitchScale = std::stof(value);
            } else if (key == "Camera") {
                g_settings.camera = std::stoi(value) != 0;
            } else if (key == "MaxStepUp") {
                g_settings.maxStepUp = std::stof(value);
            } else if (key == "MaxStepDown") {
                g_settings.maxStepDown = std::stof(value);
            } else if (key == "AnimMode") {
                g_settings.animMode = std::clamp(std::stoi(value), 0, 3);
            } else if (key == "AnimKey") {
                g_settings.animKey = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "ActivateButton") {
                g_settings.activateButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "BlockBackgroundPad") {
                g_settings.blockBackgroundPad = std::stoi(value) != 0;
            } else if (key == "PadToOoTWhenFocused") {
                g_settings.padToOoTWhenFocused = std::stoi(value) != 0;
            } else if (key == "ShowModel") {
                g_settings.showModel = std::stoi(value) != 0;
            } else if (key == "AgeShrine") {
                g_settings.ageShrine = value;
            } else if (key == "AgeKey") {
                g_settings.ageKey = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "ModelKey") {
                g_settings.modelKey = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "ClothPhysics") {
                g_settings.cloth = std::stoi(value) != 0;
            } else if (key == "ClothStiffness") {
                g_settings.clothStiffness = std::max(0.0f, std::stof(value));
            } else if (key == "ClothDamping") {
                g_settings.clothDamping = std::max(0.0f, std::stof(value));
            } else if (key == "ClothGravity") {
                g_settings.clothGravity = std::stof(value);
            } else if (key == "ShowGear") {
                g_settings.showGear = std::stoi(value) != 0;
            } else if (key == "GearScale") {
                g_settings.gearScale = std::clamp(std::stof(value), 0.1f, 5.0f);
            } else if (key == "SwingAttacks") {
                g_settings.swingAttacks = std::stoi(value) != 0;
            } else if (key == "AttackButton") {
                g_settings.attackButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "SwordReach") {
                g_settings.swordReach = std::clamp(std::stof(value), 10.0f, 1000.0f);
            } else if (key == "SpinReach") {
                g_settings.spinReach = std::clamp(std::stof(value), 10.0f, 1000.0f);
            } else if (key == "SwordArc") {
                g_settings.swordArcDeg = std::clamp(std::stof(value), 10.0f, 360.0f);
            } else if (key == "BladeHitbox") {
                g_settings.bladeHitbox = std::stoi(value) != 0;
            } else if (key == "BladeDebug") {
                g_settings.bladeDebug = std::stoi(value) != 0;
            } else if (key == "HitEffects") {
                g_settings.hitEffects = std::stoi(value) != 0;
            } else if (key == "HitSounds") {
                g_settings.hitSounds = std::stoi(value) != 0;
            } else if (key == "ReplaceImpactSounds") {
                g_settings.replaceImpactSounds = std::stoi(value) != 0;
            } else if (key == "WallSparks") {
                g_settings.wallSparks = std::stoi(value) != 0;
            } else if (key == "LinkVoices") {
                g_settings.linkVoices = std::stoi(value) != 0;
            } else if (key == "AimCamera") {
                g_settings.ootAimCamera = std::stoi(value) != 0;
            } else if (key == "AimCameraRadius") {
                g_settings.aimCameraRadius = std::clamp(std::stof(value), 0.1f, 5.0f);
            } else if (key == "AimCameraMove") {
                g_settings.aimCamMove = std::stoi(value) != 0;
            } else if (key == "AimCameraBack") {
                g_settings.aimCamBack = std::clamp(std::stof(value), 0.0f, 8.0f);
            } else if (key == "AimCameraRight") {
                g_settings.aimCamRight = std::clamp(std::stof(value), -3.0f, 3.0f);
            } else if (key == "AimCameraUp") {
                g_settings.aimCamUp = std::clamp(std::stof(value), 0.0f, 4.0f);
            } else if (key == "ScrubScale") {
                g_settings.scrubScale = std::clamp(std::stof(value), 0.2f, 3.0f);
            } else if (key == "ScrubHeight") {
                spdlog::info("ini: ScrubHeight is no longer used (ScrubScale: x the remake's size, 1 = his real size)");
            } else if (key == "ScrubDistance") {
                g_settings.scrubDistance = std::clamp(std::stof(value), 0.5f, 6.0f);
            } else if (key == "OoTCompass") {
                g_settings.ootCompass = std::stoi(value) != 0;
            } else if (key == "OoTHud") {
                g_settings.ootHud = std::stoi(value) != 0;
            } else if (key == "StaminaWheel") {
                g_settings.staminaWheel = std::stoi(value) != 0;
            } else if (key == "StaminaWheelStyle") {
                g_settings.staminaWheelStyle = std::clamp(std::stoi(value), 0, 1);
            } else if (key == "OoTDialogue") {
                g_settings.ootDialogue = std::stoi(value) != 0;
            } else if (key == "DialogueTextSpeed") {
                g_settings.dialogueTextSpeed = std::clamp(std::stof(value), 5.0f, 1000.0f);
            } else if (key == "MuteSkyrimVoice") {
                g_settings.muteSkyrimVoice = std::stoi(value) != 0;
            } else if (key == "VoiceVolume") {
                g_settings.voiceVolume = std::clamp(std::stof(value), 0.0f, 2.0f);
            } else if (key == "AttackSpeed") {
                g_settings.attackSpeed = std::clamp(std::stof(value), 1.0f, 12.0f);
            } else if (key == "AttackDelayMs") {
                g_settings.attackDelayMs = std::clamp(std::stof(value), -1.0f, 400.0f);
            } else if (key == "AutoSheatheSeconds") {
                g_settings.autoSheatheSeconds = std::max(0.0f, std::stof(value));
            } else if (key == "FollowSmoothing") {
                g_settings.followSmoothing = std::clamp(std::stof(value), 0.0f, 1.0f);
            } else if (key == "HeadingSmoothing") {
                g_settings.headingSmoothing = std::clamp(std::stof(value), 0.0f, 1.0f);
            } else if (key == "CameraSmoothing") {
                g_settings.cameraSmoothing = std::clamp(std::stof(value), 0.0f, 1.0f);
            } else if (key == "ShieldScale") {
                g_settings.shieldScale = std::clamp(std::stof(value), 0.1f, 5.0f);
            } else if (key == "ChildGearScale") {
                g_settings.childGearScale = std::clamp(std::stof(value), 0.1f, 2.0f);
            } else if (key == "ChildScaledGear") {
                g_settings.childScaledGear.clear();
                std::string cur;
                for (char c : value + ",") {
                    if (c == ',' || c == ';') {
                        const auto a = cur.find_first_not_of(" 	"), b = cur.find_last_not_of(" 	");
                        if (a != std::string::npos) {
                            std::string name = cur.substr(a, b - a + 1);
                            for (auto& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                            g_settings.childScaledGear.push_back(std::move(name));
                        }
                        cur.clear();
                    } else {
                        cur += c;
                    }
                }
            } else if (ParseMountKey(key, value)) {
            } else if (ParseClothKey(key, value)) {
            } else if (key == "ClothMaxAngle") {
                g_settings.clothMaxAngle = std::clamp(std::stof(value), 0.0f, 170.0f);
            } else if (key == "ClothBones") {
                g_settings.clothBones = value;
            } else if (key == "ModelNeedsFollow") {
                g_settings.modelNeedsFollow = std::stoi(value) != 0;
            } else if (key == "RunSpeed") {
                g_settings.runSpeed = std::max(0.5f, std::stof(value));
            } else if (key == "SprintBoost") {
                g_settings.sprintBoost = std::clamp(std::stof(value), 1.0f, 3.0f);
            } else if (key == "SprintStaminaPerSecond") {
                g_settings.sprintStaminaPerSecond = std::clamp(std::stof(value), 0.0f, 200.0f);
            } else if (key == "SprintButton") {
                g_settings.sprintButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "LockOn") {
                g_settings.lockOn = std::stoi(value) != 0;
            } else if (key == "TalkFocus") {
                g_settings.talkFocus = std::stoi(value) != 0;
            } else if (key == "MenuButton") {
                g_settings.menuButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "ItemMenu") {
                g_settings.itemMenu = std::stoi(value) != 0;
            } else if (key == "ItemMenuHoldMs") {
                g_settings.itemMenuHoldMs = static_cast<std::uint32_t>(std::clamp(std::stoi(value), 100, 2000));
            } else if (key == "OoTSongs") {
                g_settings.ootSongs = std::stoi(value) != 0;
            } else if (key == "OoTSongSound") {
                g_settings.ootSongSound = std::stoi(value) != 0;
            }
            // (the chain split in two: one else-if chain this long hits MSVC's C1061 nesting limit; keys are unique)
            if (key == "OoTSongBanner") {
                g_settings.ootSongBanner = std::stoi(value) != 0;
            } else if (key == "OoTNoteButtons") {
                g_settings.ootNoteButtons = value;
            } else if (key == "UnlimitedResources") {
                g_settings.unlimitedResources = std::stoi(value) != 0;
            } else if (key == "HammerTwoHand") {
                g_settings.hammerTwoHand = std::stoi(value) != 0;
            } else if (key == "BowJoint") {
                g_settings.bowJoint = value;
            } else if (key == "OoTBow") {
                g_settings.ootBow = std::stoi(value) != 0;
            } else if (key == "BowButton") {
                g_settings.bowButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "BowDrawSpeed") {
                g_settings.bowDrawSpeed = std::clamp(std::stof(value), 1.0f, 6.0f);
            } else if (key == "BowRestoreSeconds") {
                g_settings.bowRestoreSeconds = std::clamp(std::stof(value), 0.5f, 60.0f);
            } else if (key == "LockButton") {
                g_settings.lockButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "LockRange") {
                g_settings.lockRange = std::clamp(std::stof(value), 100.0f, 10000.0f);
            } else if (key == "LockKeepRange") {
                g_settings.lockKeepRange = std::clamp(std::stof(value), 100.0f, 15000.0f);
            } else if (key == "LockAngle") {
                g_settings.lockAngleDeg = std::clamp(std::stof(value), 5.0f, 180.0f);
            } else if (key == "LockNPCs") {
                g_settings.lockNPCs = std::stoi(value) != 0;
            } else if (key == "LockTeammates") {
                g_settings.lockTeammates = std::stoi(value) != 0;
            } else if (key == "LockLostSeconds") {
                g_settings.lockLostSeconds = std::clamp(std::stof(value), 0.0f, 30.0f);
            } else if (key == "LockTurnSmoothing") {
                g_settings.lockTurnSmoothing = std::clamp(std::stof(value), 0.0f, 1.0f);
            } else if (key == "LockPitch") {
                g_settings.lockPitch = std::stoi(value) != 0;
            } else if (key == "ShowNavi") {
                g_settings.showNavi = std::stoi(value) != 0;
            } else if (key == "NaviScale") {
                g_settings.naviScale = std::clamp(std::stof(value), 0.1f, 10.0f);
            } else if (key == "NaviOffset") {
                std::istringstream in(value);
                float x = 0, y = 0, z = 0;
                in >> x >> y >> z;
                if (in) g_settings.naviOffset = {x, y, z};
            } else if (key == "NaviColorIdle" || key == "NaviColorEnemy" || key == "NaviColorOther") {
                std::istringstream in(value);
                float r = 0, g = 0, b = 0;
                in >> r >> g >> b;
                if (in) {
                    const RE::NiColor c{std::clamp(r, 0.0f, 4.0f), std::clamp(g, 0.0f, 4.0f), std::clamp(b, 0.0f, 4.0f)};
                    (key == "NaviColorIdle" ? g_settings.naviColorIdle
                     : key == "NaviColorEnemy" ? g_settings.naviColorEnemy : g_settings.naviColorOther) = c;
                }
            } else if (key == "ShowHearts") {
                g_settings.showHearts = std::stoi(value) != 0;
            } else if (key == "HeartContainers") {
                g_settings.heartContainers = std::clamp(std::stoi(value), 0, 20);
            } else if (key == "HeartSize") {
                g_settings.heartSize = std::clamp(std::stof(value), 0.005f, 0.3f);
            } else if (key == "HeartsX") {
                g_settings.heartsX = std::clamp(std::stof(value), 0.0f, 1.0f);
            } else if (key == "HeartsY") {
                g_settings.heartsY = std::clamp(std::stof(value), 0.0f, 1.0f);
            } else if (key == "LockArrows") {
                g_settings.lockArrows = std::stoi(value) != 0;
            } else if (key == "LockArrowColor" || key == "LockArrowGlow") {
                std::istringstream in(value);
                float r = 0, g = 0, b = 0;
                in >> r >> g >> b;
                if (in) {
                    (key == "LockArrowColor" ? g_settings.lockArrowColor : g_settings.lockArrowGlow) =
                        RE::NiColor{std::clamp(r, 0.0f, 2.0f), std::clamp(g, 0.0f, 2.0f), std::clamp(b, 0.0f, 2.0f)};
                }
            } else if (key == "NaviHints") {
                g_settings.naviHints = std::stoi(value) != 0;
            } else if (key == "NaviHintButton") {
                g_settings.naviHintButton = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "NaviHintKey") {
                g_settings.naviHintKey = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
            } else if (key == "NaviHintNeedsFollow") {
                g_settings.naviHintNeedsFollow = std::stoi(value) != 0;
            } else if (key == "NaviTextSpeed") {
                g_settings.naviTextSpeed = std::clamp(std::stof(value), 5.0f, 1000.0f);
            } else if (key == "NaviReadSeconds") {
                g_settings.naviReadSeconds = std::clamp(std::stof(value), 0.5f, 30.0f);
            } else if (key == "NaviHintVoice") {
                g_settings.naviHintVoice = value;
            } else if (key == "NaviVoice") {
                g_settings.naviVoice = std::stoi(value) != 0;
            } else if (key == "NaviComments") {
                g_settings.naviComments = std::stoi(value) != 0;
            } else if (key == "NaviCommentGap") {
                g_settings.naviCommentGap = std::clamp(std::stof(value), 0.0f, 3600.0f);
            } else if (key == "NaviCommentScale") {
                g_settings.naviCommentScale = std::clamp(std::stof(value), 0.3f, 3.0f);
            } else if (key == "NaviCommentFill") {
                std::istringstream in(value);
                RE::NiColor c;
                in >> c.red >> c.green >> c.blue;
                if (in) g_settings.naviCommentFill = c;
            } else if (key == "NaviQuestHints") {
                g_settings.naviQuestHints = std::stoi(value) != 0;
            } else if (key == "NaviAlerts") {
                g_settings.naviAlerts = std::stoi(value) != 0;
            } else if (key == "NaviAlertCooldown") {
                g_settings.naviAlertCooldown = std::clamp(std::stof(value), 0.0f, 3600.0f);
            } else if (key == "NaviHintDebug") {
                g_settings.naviHintDebug = std::clamp(std::stoi(value), 0, 2);
            } else if (key == "NaviColorTalk") {
                std::istringstream in(value);
                RE::NiColor c;
                in >> c.red >> c.green >> c.blue;
                if (in) g_settings.naviColorTalk = c;
            } else if (key == "HitboxMatchLink") {
                g_settings.hitboxMatchLink = std::stoi(value) != 0;
            } else if (key == "LinkHeightAdult") {
                g_settings.linkHeightAdult = std::clamp(std::stof(value), 0.3f, 4.0f);
            } else if (key == "LinkHeightChild") {
                g_settings.linkHeightChild = std::clamp(std::stof(value), 0.3f, 4.0f);
            } else if (key == "NaviWander") {
                g_settings.naviWander = std::clamp(std::stof(value), 0.0f, 3.0f);
            } else if (key == "NaviLight") {
                g_settings.naviLight = std::stoi(value) != 0;
            } else if (key == "NaviLightRadius") {
                g_settings.naviLightRadius = std::clamp(std::stof(value), 20.0f, 4000.0f);
            } else if (key == "NaviLightStrength") {
                g_settings.naviLightStrength = std::clamp(std::stof(value), 0.0f, 20.0f);
            } else if (key == "NaviGlow") {
                g_settings.naviGlow = std::clamp(std::stof(value), 0.0f, 10.0f);
            } else if (key == "NaviDust") {
                g_settings.naviDust = std::stoi(value) != 0;
            } else if (key == "NaviPulse") {
                g_settings.naviPulse = std::clamp(std::stof(value), 0.0f, 5.0f);
            } else if (key == "NaviIndoorGlow") {
                g_settings.naviIndoorGlow = std::clamp(std::stof(value), 0.0f, 10.0f);
            } else if (key == "NaviIndoorLight") {
                g_settings.naviIndoorLight = std::clamp(std::stof(value), 0.0f, 10.0f);
            } else if (key == "NaviIndoorRadius") {
                g_settings.naviIndoorRadius = std::clamp(std::stof(value), 0.05f, 10.0f);
            } else if (key == "NaviGlowSize") {
                g_settings.naviGlowSize = std::clamp(std::stof(value), 0.1f, 5.0f);
            } else if (key == "NaviIndoorSize") {
                g_settings.naviIndoorSize = std::clamp(std::stof(value), 0.05f, 10.0f);
            }
        } catch (...) {
            spdlog::warn("ini: bad value for {}: {}", key, value);
        }
    }
    spdlog::info("settings: Scale={} MirrorZ={} Hotkey={:#x} Camera={} MaxStepUp={} MaxStepDown={} AnimMode={} AnimKey={:#x} "
                 "RunSpeed={} SprintBoost={} SprintStaminaPerSecond={} SprintButton={:#x} BlockBackgroundPad={} "
                 "PadToOoTWhenFocused={} ShowModel={} ModelKey={:#x} ModelNeedsFollow={}",
                 g_settings.scale, g_settings.mirror, g_settings.hotkey, g_settings.camera, g_settings.maxStepUp,
                 g_settings.maxStepDown, g_settings.animMode, g_settings.animKey, g_settings.runSpeed,
                 g_settings.sprintBoost, g_settings.sprintStaminaPerSecond, g_settings.sprintButton,
                 g_settings.blockBackgroundPad, g_settings.padToOoTWhenFocused, g_settings.showModel, g_settings.modelKey, g_settings.modelNeedsFollow);
    spdlog::info("settings: LockOn={} LockButton={:#x} LockRange={} LockKeepRange={} LockAngle={} LockNPCs={} "
                 "LockTeammates={} LockLostSeconds={} LockTurnSmoothing={} LockPitch={} ShowNavi={} NaviScale={} NaviWander={}",
                 g_settings.lockOn, g_settings.lockButton, g_settings.lockRange, g_settings.lockKeepRange,
                 g_settings.lockAngleDeg, g_settings.lockNPCs, g_settings.lockTeammates, g_settings.lockLostSeconds,
                 g_settings.lockTurnSmoothing, g_settings.lockPitch, g_settings.showNavi, g_settings.naviScale,
                 g_settings.naviWander);
    spdlog::info("settings: HitboxMatchLink={} LinkHeightAdult={} LinkHeightChild={}", g_settings.hitboxMatchLink,
                 g_settings.linkHeightAdult, g_settings.linkHeightChild);
    spdlog::info("settings: NaviHints={} NaviHintButton={:#x} NaviHintKey={:#x} NaviHintNeedsFollow={} NaviTextSpeed={} "
                 "NaviVoice={} NaviAlerts={} NaviAlertCooldown={} NaviHintDebug={}",
                 g_settings.naviHints, g_settings.naviHintButton, g_settings.naviHintKey, g_settings.naviHintNeedsFollow,
                 g_settings.naviTextSpeed, g_settings.naviVoice, g_settings.naviAlerts, g_settings.naviAlertCooldown,
                 g_settings.naviHintDebug);
    spdlog::info("settings: NaviLight={} NaviLightRadius={} NaviLightStrength={} NaviGlow={} NaviPulse={}",
                 g_settings.naviLight, g_settings.naviLightRadius, g_settings.naviLightStrength, g_settings.naviGlow,
                 g_settings.naviPulse);
    spdlog::info("settings: NaviIndoorGlow={} NaviIndoorLight={} NaviIndoorRadius={} NaviIndoorSize={}",
                 g_settings.naviIndoorGlow, g_settings.naviIndoorLight, g_settings.naviIndoorRadius, g_settings.naviIndoorSize);
}

// ---- Follow mode: the Skyrim player follows OoT Link (toggle with the hotkey) -------------------------------
std::atomic<bool> g_followToggle{false};
bool g_followWanted = false;
// FollowOnLaunch: armed at the launch's first save load / new game, taken when OoT's Link is first there (follow
// wanted while OoT isn't running would hand OoT a pad nobody reads); the hotkey before then cancels it. Once a launch.
bool g_followOnLaunchArmed = false;
bool g_followOnLaunchDone = false;
bool g_engaged = false;
bool g_needAnchor = false;
bool g_controlsOff = false;
ootmap::FollowMap g_map;
std::uint64_t g_lastFollowGuestTick = 0;
float g_lastGuestX = 0, g_lastGuestZ = 0;
std::uint64_t g_followMoves = 0;
RE::NiPoint3 g_followPos{};   // where follow mode keeps the player (Skyrim's own movement is overwritten)
// Falling off a ledge while following (2026-11-28): vertical speed (units/s, down) and where it started.
struct FallState {
    bool active = false;
    float vz = 0.0f, fromZ = 0.0f;
} g_fall;
constexpr float kFallGravity = 1500.0f;  // units/s^2 (OoT falls brisker than 9.8 m/s^2 x 70)
// a step down further than this is a fall, not a step (stairs are ~20); 2026-11-29: 40 -> 26 ("still not falling of
// certain edges ... only ones with a very small drop")
constexpr float kFallStartDrop = 26.0f;
RE::NiPoint3 g_lastSetPos{};
// What is shown eases toward g_followPos / Link's heading (see the pin in FollowTick).
RE::NiPoint3 g_shownPos{};
bool g_shownValid = false;
float g_targetHeading = 0.0f, g_shownHeading = 0.0f;
std::chrono::steady_clock::time_point g_lastShowTime{};

// Exponential easing, frame-rate independent: the fraction to move this frame so that after `tau` seconds about 63%
// of the way is covered. tau <= 0 means no easing.
float Ease(float dt, float tau) { return tau <= 0.0f ? 1.0f : 1.0f - std::exp(-dt / tau); }
float EaseAngle(float from, float to, float k) {
    float d = std::fmod(to - from, 6.28318531f);
    if (d > 3.14159265f) d -= 6.28318531f;
    if (d < -3.14159265f) d += 6.28318531f;
    return from + d * k;
}
double g_lastGuestTime = 0.0;
float g_linkSpeed = 0.0f;     // Link's ground speed, OoT metres per second (smoothed)
// item_menu.inl: Skyrim paused by a bridge menu (the quick select / the item grid) - one count on UI::numPausesGame,
// as Skyrim's own menus pause it; that pause is not "a Skyrim menu" for the bridge (loaded stays true)
std::uint32_t g_bridgePauseHeld = 0;

// Animation experiment (F8 cycles): which way of making Skyrim play walk/run while the player follows Link.
std::atomic<bool> g_animCycle{false};
int g_animMode = 2;
constexpr const char* kAnimModeNames[] = {"off", "graph variables", "movement input", "movement input, controls on"};

// The pad's Activate button seen by Skyrim even while Skyrim is in the background and its controls are off.
std::atomic<bool> g_activatePressed{false};
std::atomic<int> g_attackPresses{0};     // OoT's sword button pressed (handled on the main thread)
std::atomic<long long> g_attackPressNs{0};      // when it was last pressed (steady clock, ns)
std::atomic<long long> g_skyrimHitFrameNs{0};   // the player's last "HitFrame" animation event (Skyrim's swing lands)
std::atomic<long long> g_bowDrawnNs{0};         // ... "BowDrawn" (the bow is fully drawn; src/item_tools.inl)
std::atomic<long long> g_arrowReleaseNs{0};     // ... "arrowRelease" (the arrow left the bow)
std::atomic<long long> g_playerStaggerNs{0};    // ... "staggerStart" (Iron Boots end it; src/item_tools.inl)
long long NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}
std::atomic<bool> g_modelToggle{false};  // model hotkey pressed (handled on the main thread)
std::atomic<bool> g_ageToggle{false};    // age hotkey pressed (handled on the main thread)
const char* g_ageToggleSource = "hotkey";  // what asked: the hotkey or the shrine (HUD message / log)

// Praying at a Shrine of Akatosh (AgeShrine) switches Link's age: the player activating an activator named for it.
class ShrineSink : public RE::BSTEventSink<RE::TESActivateEvent> {
public:
    static ShrineSink* Get() {
        static ShrineSink instance;
        return &instance;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent* a_event,
                                          RE::BSTEventSource<RE::TESActivateEvent>*) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_event || !player || g_settings.ageShrine.empty() || a_event->actionRef.get() != player ||
            !a_event->objectActivated) {
            return RE::BSEventNotifyControl::kContinue;
        }
        auto* base = a_event->objectActivated->GetBaseObject();
        if (!base || !base->Is(RE::FormType::Activator)) return RE::BSEventNotifyControl::kContinue;
        const char* raw = a_event->objectActivated->GetDisplayFullName();
        std::string name = raw ? raw : "", want = g_settings.ageShrine;
        auto lower = [](std::string& t) {
            for (auto& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        };
        lower(name);
        lower(want);
        if (name.find(want) != std::string::npos) {
            spdlog::info("age: prayed at \"{}\" ({:08X}) -> age switch", raw ? raw : "", a_event->objectActivated->GetFormID());
            g_ageToggleSource = "shrine";
            g_ageToggle = true;
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
std::atomic<bool> g_menuPressed{false};  // MenuButton pressed on the pad (handled on the main thread)
std::atomic<bool> g_lockHeld{false};     // OoT's Z button (LockButton) is held on the pad
std::atomic<int> g_lockPresses{0};       // ...and how often it went down (handled on the main thread)

namespace itemmenu {
bool OnInput(RE::InputEvent* e);  // src/item_menu.inl: MenuButton tap/hold, and every pad input while the grid is up
}
namespace ootshop {               // src/scrub_shop.inl: the Business Scrub's shop (the seed on RT)
bool OnInput(RE::InputEvent* e);  // every pad input while the shop is up
bool WantsPad();                  // the shop is up: OoT's pad is held
}
namespace itemtools {             // src/item_tools.inl: OoT's bow -> the Skyrim bow
void OnTrigger(float value);      // OoT's RT (BowButton) moved
void OnStickButton();             // the sword button with the Deku Stick out: a stick swing
bool BowBusy();                   // a bow shot is under way, or the bow we equipped is still in hand
bool BlocksSwing();               // ...or the melee weapon is just coming back: no Skyrim melee attack now
RE::TESObjectWEAP* BowToShow();   // the bow in Link's hand while OoT Link aims (gear), or nullptr
RE::TESObjectWEAP* SavedMelee();  // the melee weapon the bow replaced in Skyrim's hands, or nullptr
RE::TESObjectWEAP* HammerToShow();  // the Megaton Hammer stand-in during a swing, or nullptr
bool PullTick(RE::PlayerCharacter* player, RE::NiPoint3& outPos, float& outHeading);  // hookshot pull (as a mantle)
int HoverAllow(const RE::NiPoint3& from, RE::NiPoint3& target);   // Hover Boots over a step with no ground: 1 hover, 2 ran out
bool HoverBackToLedge(RE::NiPoint3& target);                        // ...ran out over the void
void HoverGrounded(const RE::NiPoint3& at);                         // a step on ground
bool ToolInHand();                // an OoT tool (hammer, hookshot) is in Link's sword hand
bool OwnsSwing();                 // OoT's swing is a tool's (hammer out, bomb lifted/thrown...): no sword attack for it
void OnOoTSwing();                // ...OoT started that swing (the hammer swings on the sword button)
void OnOoTHitbox();               // ...and its attack hitbox went live (the hammer lands)
void NoteOoTSword(int ootSword);  // OoT Link's sword out/away (the sword coming out puts the hammer away)
void PutHammerAway(const char* why);  // Link puts the Megaton Hammer away (swimming...)
void ReleaseStuns(const char* why);   // the hookshot's stunned (AI-off) actors get their AI back
void OnPadA();                        // the pad's A went down (OoT puts a held item away)
int SlingAnim(float& t);              // child Link's slingshot: 0 none, 1 raised / aiming, 2 shot + reload (t: since)
bool BoomerangAiming();               // RT held with the boomerang and the aim view up
const char* ChildShot(float& t);      // a one-shot clip on child Link's upper body (boomerang throw / catch, Deku Nut)
const char* ChildHold(float& t, bool& loop);  // ...and what he holds between them (bomb lifted, bombchu, boomerang)
void OnBigSwing(int kind);            // OoT's sword swing started (0 slash, 1 spin, 2 jump): the Biggoron set's swing
const char* BigShot(float& t);        // ...the two-handed swing playing (nullptr: none)
bool BigHold();                       // adult, Skyrim two-hander in hand, OoT's sword out: the two-handed stance
bool BoomerangInHand();               // the boomerang is in Link's hand
bool ChildToolInHand();               // the Deku Stick or slingshot is out
bool ChildToolBusy();                 // ...or any child tool in use or just used (boomerang out / flying, bombs in hand)
bool HookBusy();                      // the hookshot up, its chain out or Link pulled (and 0.8 s after)
const char* ChildToolWhy();           // which child tool keeps ChildToolBusy up (nullptr: none, the 0.4 s tail)
void PutChildToolsAway(const char* why);  // the slingshot / Deku Stick away (an OoT sword swing)
bool GuardNoSword();                  // OoT's guard (LT) is up with the sword away: the guard draws no sword (and 0.5 s after)
bool ShieldOnly();                    // ...with a Skyrim shield: the shield on Link's arm, the sword on his back
}
namespace deflect {               // src/shield_deflect.inl: OoT's shield deflect (timed block -> attacker staggers)
void NoteGuard(bool up);          // OoT's shield up / down this tick (GuardTick): the raise's timing
bool TryReflect(RE::PlayerCharacter* player, RE::Projectile* proj);  // a timed block: the shot goes back (true)
}
namespace ootgrass {              // src/grass_cut.inl: grass cut by OoT's swings, with drops
void OnHitbox(std::uint8_t kind); // OoT's attack hitbox went live (slash, spin...): cut what it reaches
void PlaceAll();                  // the flying leaves shown where they are (LinkModelFrame: Link's root is current)
}
namespace ootsmash {              // src/smash.inl: OoT's swings break destructible things (Destructible Skyrim)
void OnHitbox(std::uint8_t kind); // OoT's attack hitbox went live: break what it reaches
}
namespace oifhits {               // src/oif_hits.inl: Skyrim hits on objects for Object Impact Framework (2026-12-01)
void OnHitbox(std::uint8_t kind); // OoT's attack hitbox went live: hit the objects in reach
}
namespace ootdrops {              // src/oot_drops.inl: OoT-style pickups
void PlaceAll();                  // the pickups shown where they are (LinkModelFrame: Link's root is current)
void ForgetAll();                 // another game loaded: the pickups go (at the next Tick)
}
namespace greatspin {             // src/great_spin.inl: the Great Spin perk (OoT's charged magic spin attack)
void OnSwingStart(RE::PlayerCharacter* p, std::uint8_t kind, std::uint8_t flags);  // an OoT swing started (0: no sword)
bool Active();                    // the current spin is the Great Spin
float SpinReach();                // the current spin's reach (GreatSpinReach or SpinReach)
float MagicMult();                // the Great Spin's magic damage, x a slash (0 for any other swing)
void MagicHit(RE::PlayerCharacter* p, RE::Actor* target, float amount);  // that magic damage, as a spell
float Stagger(float plain);       // ...and its stagger
}
namespace hitreact {              // src/hit_react.inl: OoT's hit reactions, OoT's knockdown in place of the ragdoll
void OnFallDamage(RE::PlayerCharacter* player, float dmg);  // a landing that hurt: the hard landing
bool PushStep(RE::NiPoint3& step);  // this frame's slide / throw away from a hit (follow applies it)
void PushBlocked();                           // the throw met a wall
void OnRollWall(RE::PlayerCharacter* player, float dx, float dy);  // a step refused by a wall: a roll bonks off it
}
namespace itemget {               // src/item_get.inl: OoT's item get (a key, quest item or new ingredient held up)
bool Active();                    // playing: Link's gear goes on his back
float FrontBlend();               // 0..1: Skyrim's camera swung round to Link's front
}
namespace ootocarina {            // src/ocarina.inl: the ocarina played in Skyrim (Ocarina on RT)
bool OnInput(RE::InputEvent* e);  // every pad input while it is out
bool WantsPad();                  // out (or a song's cutscene): OoT's pad is held
bool LookOverride(float& look);   // the Sun's Song's look up at the sky
void SetOoTOcarinaOut(bool out);  // guest status kOcarinaOut: OoT's own ocarina is out (d-pad left)
bool InHands();                   // OoT's ocarina or ours is out: its model in Link's hands (item_models.inl)
}
namespace ootmagic {              // src/oot_magic.inl: OoT's magic (costs, no regen, Nayru's Love, Farore's Wind)
bool OnInput(RE::InputEvent* e);  // every pad input while Farore's Wind's menu is up
bool WantsPad();                  // its menu or its return warp: OoT's pad is held
}
namespace lenstruth {             // src/lens_truth.inl: the Lens of Truth (OoT's d-pad up), 2026-11-29
struct Mark {                     // a secret the Lens shows
    RE::NiPoint3 head;            // world point just above the head
    int kind;                     // 1 vampire, 2 werewolf
};
bool Active();                    // the Lens is on (OoT's PlayerStatus.IsActiveGlassTruth, while following, magic left)
float Blend();                    // 0..1: the overlay's fade in / out (0.25 s each way)
const std::vector<Mark>& Marks(); // secret vampires / werewolves in view, nearest first (empty when off)
}
namespace masks {                 // src/masks.inl: the remake's masks on d-pad up (2026-12-01)
int Worn();                       // the mask Link wears: ootbridge::kMaskKinds index, -1 none
bool FromRelics();                // ...worn because the player put on a Relics of Hyrule mask (not OoT's d-pad up)
float AdultScale();               // the remake's (child-sized) mask drawn this much larger on adult Link (MaskAdultScale)
}
namespace navihints {             // src/navi_hints.inl: Navi's hints on D-pad right (2026-11-28)
bool OnInput(RE::InputEvent* e);  // counts the hint button / key; never swallows the event
bool Talking();                   // her hint window is up: she flies in front of Link
float Alerting();                 // 1 while she has an unread hint for this place (0 = none)
}
namespace aimcam {                // src/aim_camera.inl: OoT's aim camera (bow, slingshot, hookshot)
bool Aiming();                    // OoT is aiming (RT with a ranged tool, or its camera in close): the aim view
void OnRightStick(float x, float y);  // the right stick (the aim view's turn and tilt)
float AimLook();                  // the aim view's tilt as Skyrim's look angle
float AimYaw();                   // ...and its turn off Link's facing (Skyrim heading radians)
void OnTrigger(float value);      // RT moved (InputSink)
float YawGuest();                 // ...and faces this way (guest yaw)
}
namespace swim {                  // src/swim_core.inl: Link swims in Skyrim's water
bool Active();                    // swimming now
void Reset();                     // follow mode stopped
void RequestDash();               // Y while swimming: a burst forward (stamina)
void RequestDive();               // A while swimming: down under the surface and back up
float DashSpeed();                // units/s of the burst now (0: none)
}
namespace sneak {                 // src/sneak.inl: Link's sneak (R3), 2026-11-27
bool Active();
float StepScale();                // follow steps: share of OoT's pace
float VoiceScale();               // Link's voice volume
void Crouch();                    // the crouch over the posed model (itemmodels::Update)
void Tick(RE::PlayerCharacter* player, bool following, bool inEvent, bool readerWalks);
}
namespace sprint {                // src/sprint.inl: B-sprint, faster steps and a stamina cost (2026-11-29)
bool Active();
float StepScale();                // follow steps: multiple of OoT's pace
void Tick(RE::PlayerCharacter* player, bool following, bool inEvent);
}
namespace ootlift {                        // src/lift_throw.inl: OoT's lift and throw (pots, barrels...) (2026-12-01)
bool OnA(RE::PlayerCharacter* player);     // follow's A with OoT's action free: a hold lifts / carrying: put down or throw
bool TakeRT(int presses);                  // item_tools' RT presses: true when they throw what Link carries
void PoseOverlay();                        // the remake's lift / carry / throw clips on Link (after the live pose)
void PlaceHeld();                          // the lifted thing in his hands and what flies (after the model's update)
void OnSaveOrLoad(const char* why);        // the real reference back before a save
}
namespace itemmodels {
void Update(RE::PlayerCharacter* player);  // src/item_models.inl: the remake's tool models on Link (after posing)
void PoseOverlay();                         // ...and Pose_Hook on the model while the hookshot pulls Link
void PoseOverlays();                        // ...all of the item code's pose overlays (hookshot pull, item get)
void ClosedEyes();                          // ...and Link's eyes shut (the Skyrim character is dead)
void DropAll();                             // ...every item piece hung on Link dropped (age switch: old model going)
}
namespace paraglide {
void OnInput(const RE::InputEvent* e);  // src/parkour_compat.inl: the jump button held for follow's glide
}

class InputSink : public RE::BSTEventSink<RE::InputEvent*> {
public:
    static InputSink* Get() {
        static InputSink instance;
        return &instance;
    }
    RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override {
        for (auto* e = a_event ? *a_event : nullptr; e; e = e->next) {
            if (ootmagic::OnInput(e) || ootocarina::OnInput(e) || ootshop::OnInput(e) || itemmenu::OnInput(e)) {
                continue;
            }
            navihints::OnInput(e);  // D-pad right: Navi's hint (the event goes on as before)
            paraglide::OnInput(e);  // Jump held: follow's glide (parkour_compat.inl; the event goes on as before)
            // swimming (2026-11-29): Y dashes ("link should be able to do a dash by pressing Y ... make it cost stamina"),
            // A dives ("link should also have a dive function like in oot when in water")
            if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kButton && e->GetDevice() == RE::INPUT_DEVICE::kGamepad &&
                swim::Active()) {
                if (const auto* sb = e->AsButtonEvent(); sb && sb->IsDown()) {
                    if (sb->GetIDCode() == 0x8000) swim::RequestDash();
                    if (sb->GetIDCode() == 0x1000) swim::RequestDive();
                }
            }
            if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {  // the aim view's tilt (aim_camera.inl)
                if (auto* t = static_cast<RE::ThumbstickEvent*>(e); t->IsRight()) aimcam::OnRightStick(t->xValue, t->yValue);
            }
            if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) {
                continue;
            }
            if (e->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
                const auto* pad = e->AsButtonEvent();
                // OoT's Z button (a trigger: analog value, so pressed/released by its value, not just IsDown/IsUp)
                if (pad && g_settings.bowButton && pad->GetIDCode() == g_settings.bowButton) {
                    aimcam::OnTrigger(pad->Value());  // the aim view while a ranged tool is drawn
                    itemtools::OnTrigger(pad->Value());
                    continue;
                }
                if (pad && pad->GetIDCode() == g_settings.lockButton) {
                    const bool held = pad->Value() > 0.25f;
                    if (held && !g_lockHeld.exchange(true)) {
                        ++g_lockPresses;
                    } else if (!held) {
                        g_lockHeld = false;
                    }
                    continue;
                }
                if (!pad || !pad->IsDown()) {
                    continue;
                }
                const auto* events = RE::UserEvents::GetSingleton();
                const auto& userEvent = pad->QUserEvent();
                const bool byEvent = events && userEvent == events->activate;
                const bool byCode = pad->GetIDCode() == g_settings.activateButton;
                if (byEvent || byCode) {
                    g_activatePressed = true;
                }
                if (byCode) {
                    itemtools::OnPadA();  // also read from XInput in item_tools.inl; Skyrim saw presses XInput missed
                }
                const bool attack = pad->GetIDCode() == g_settings.attackButton;
                if (attack) {
                    ++g_attackPresses;
                    g_attackPressNs = NowNs();
                }
                static int logged = 0;
                if (logged < 40) {  // diagnostic: the first few presses only
                    ++logged;
                    spdlog::info("pad button down: code {:#x} user event \"{}\" -> {}", pad->GetIDCode(),
                                 userEvent.c_str() ? userEvent.c_str() : "",
                                 byEvent || byCode ? "activate" : attack ? "attack" : "-");
                }
                continue;
            }
            if (e->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
                continue;
            }
            const auto* button = e->AsButtonEvent();
            if (button && button->IsDown() && button->GetIDCode() == g_settings.hotkey) {
                g_followToggle = true;
            }
            if (button && button->IsDown() && button->GetIDCode() == g_settings.animKey) {
                g_animCycle = true;
            }
            if (button && button->IsDown() && button->GetIDCode() == g_settings.modelKey) {
                g_modelToggle = true;
            }
            if (button && button->IsDown() && button->GetIDCode() == g_settings.ageKey) {
                g_ageToggle = true;
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// Skyrim keeps running in the background (bAlwaysActive) and then still reads the gamepad, so the controller
// would drive both games. Input is refused at Skyrim's own input handlers (CanProcess returns false) rather than
// by switching player controls off: Skyrim's AI won't attack a player whose controls are disabled, and the HUD
// hides its activate prompt while Activate is disabled (both learned from TwilightBridge / this project).
// Keyboard and mouse already only reach the focused window.
// Who has the controller is decided by follow mode, not by focus: with PadToOoTWhenFocused=1 Skyrim can stay focused
// (fullscreen) while Longshot reads the pad in the background (Longshot option "Controller in background" = On).
std::atomic<bool> g_blockMovement{false};  // follow mode: move, sprint, run, auto-move, jump refuse input
std::atomic<bool> g_holdMovement{false};   // follow off: the Mirror Shield holds a beam (mirror_shield.inl) - same refusal
std::atomic<bool> g_blockGameplay{false};  // OoT has the pad: every gameplay handler + menu opening refuses input
std::atomic<bool> g_blockPadOnly{false};   // ...but only gamepad events (Skyrim focused: keyboard/mouse stay Skyrim's)
int g_padBlockState = -1;                  // last applied: 0 none, 1 pad only, 2 everything
// Riding while following (src/epona_ride.inl sets it): the pad's look input (right stick) goes to Skyrim's LookHandler,
// so Skyrim's own horse camera turns with it (user, 2026-11-29: "still cannot control camera when on horse").
std::atomic<bool> g_padLookWhileRiding{false};

inline bool RefuseGameplay(const RE::InputEvent* a_event) {
    if (g_blockGameplay.load(std::memory_order_relaxed)) {
        return true;
    }
    return g_blockPadOnly.load(std::memory_order_relaxed) && a_event &&
           a_event->GetDevice() == RE::INPUT_DEVICE::kGamepad;
}

// Seated while following (chair, bench, bed, crafting station, lean...): follow is paused there, so OoT's camera no
// longer steers Skyrim's and the right stick goes to Skyrim's LookHandler instead, orbiting Skyrim's own sitting
// camera (user, 2026-11-29: "when link does things like sit in skyrim i cant move the camera around"). Read live from
// the sit state, so it ends the moment the character is up again. Horseback is g_padLookWhileRiding's (EponaCamera).
inline bool PadLookWhileSeated() {
    if (!g_engaged) return false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || player->IsOnMount()) return false;
    const auto* state = player->AsActorState();
    return state && state->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal;
}

// Skyrim's free camera: the console's tfc, and Photo Mode (which also pauses the game). It flies on Skyrim's own movement
// and look input, so follow stands aside while it is on (user, 2026-12-01: "when follow mode is on my keyboard functions
// dont work for stuff like moving the camera in tfc", and Photo Mode "completely broken").
inline bool SkyrimFreeCamera() {
    auto* cam = RE::PlayerCamera::GetSingleton();
    return cam && cam->IsInFreeCameraMode();
}

template <int N, bool Movement>
struct PlayerHandlerHook {
    static bool CanProcess(RE::PlayerInputHandler* a_this, RE::InputEvent* a_event) {
        if constexpr (N == 6) {  // LookHandler: the right stick turns the horse camera while riding, or seated
            if (a_event && a_event->GetDevice() == RE::INPUT_DEVICE::kGamepad &&
                (g_padLookWhileRiding.load(std::memory_order_relaxed) || PadLookWhileSeated())) {
                return s_original(a_this, a_event);
            }
        }
        if constexpr (N == 11) {  // SneakHandler: L3 (Skyrim's Sneak) is FreeClimb's grab / the bridge's let-go while it
            if (freeclimb::Holding()) return false;  // holds Link - sneaking would make FreeClimb refuse (2026-11-30 log)
        }
        if (RefuseGameplay(a_event) || (Movement && !SkyrimFreeCamera() &&
                                        (g_blockMovement.load(std::memory_order_relaxed) ||
                                         g_holdMovement.load(std::memory_order_relaxed)))) {
            return false;
        }
        return s_original(a_this, a_event);
    }
    static void Install(REL::VariantID a_vtable) {
        REL::Relocation<std::uintptr_t> vtbl{a_vtable};
        s_original = vtbl.write_vfunc(0x1, CanProcess);
    }
    static inline REL::Relocation<decltype(CanProcess)> s_original;
};

template <int N>
struct MenuHandlerHook {
    static bool CanProcess(RE::MenuEventHandler* a_this, RE::InputEvent* a_event) {
        if (RefuseGameplay(a_event)) {
            return false;
        }
        return s_original(a_this, a_event);
    }
    static void Install(REL::VariantID a_vtable) {
        REL::Relocation<std::uintptr_t> vtbl{a_vtable};
        s_original = vtbl.write_vfunc(0x1, CanProcess);
    }
    static inline REL::Relocation<decltype(CanProcess)> s_original;
};

// Skyrim's camera states read Toggle POV themselves (PlayerCamera hands input to the current state, not through
// PlayerControls' TogglePOVHandler), and Skyrim's pad binds Toggle POV to R3 - which is Link's sneak while following
// (user, 2026-11-29: sneak "forces me into first person because of the button binding"). While OoT has the pad, a
// gamepad Toggle POV is refused by the third-person, first-person and horse camera states too.
inline bool RefusePadPOV(const RE::InputEvent* a_event) {
    if (!a_event || a_event->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
    if (!g_blockGameplay.load(std::memory_order_relaxed) && !g_blockPadOnly.load(std::memory_order_relaxed)) return false;
    auto* ue = RE::UserEvents::GetSingleton();
    return ue && a_event->QUserEvent() == ue->togglePOV;
}

template <int N>
struct CameraStateHook {
    static bool CanProcess(RE::PlayerInputHandler* a_this, RE::InputEvent* a_event) {
        if (RefusePadPOV(a_event)) {
            return false;
        }
        return s_original(a_this, a_event);
    }
    static void Install(REL::VariantID a_vtable) {
        REL::Relocation<std::uintptr_t> vtbl{a_vtable};
        s_original = vtbl.write_vfunc(0x1, CanProcess);
    }
    static inline REL::Relocation<decltype(CanProcess)> s_original;
};

void InstallInputHooks() {
    PlayerHandlerHook<0, true>::Install(RE::VTABLE_MovementHandler[0]);
    PlayerHandlerHook<1, true>::Install(RE::VTABLE_SprintHandler[0]);
    PlayerHandlerHook<2, true>::Install(RE::VTABLE_RunHandler[0]);
    PlayerHandlerHook<3, true>::Install(RE::VTABLE_AutoMoveHandler[0]);
    PlayerHandlerHook<4, true>::Install(RE::VTABLE_ToggleRunHandler[0]);
    PlayerHandlerHook<5, true>::Install(RE::VTABLE_JumpHandler[0]);
    PlayerHandlerHook<6, false>::Install(RE::VTABLE_LookHandler[0]);
    PlayerHandlerHook<7, false>::Install(RE::VTABLE_ReadyWeaponHandler[0]);
    PlayerHandlerHook<8, false>::Install(RE::VTABLE_ActivateHandler[0]);
    PlayerHandlerHook<9, false>::Install(RE::VTABLE_ShoutHandler[0]);
    PlayerHandlerHook<10, false>::Install(RE::VTABLE_AttackBlockHandler[0]);
    PlayerHandlerHook<11, false>::Install(RE::VTABLE_SneakHandler[0]);
    PlayerHandlerHook<12, false>::Install(RE::VTABLE_TogglePOVHandler[0]);
    MenuHandlerHook<0>::Install(RE::VTABLE_MenuOpenHandler[0]);
    MenuHandlerHook<1>::Install(RE::VTABLE_FavoritesHandler[0]);
    CameraStateHook<0>::Install(RE::VTABLE_ThirdPersonState[1]);  // [1]: the PlayerInputHandler part
    CameraStateHook<1>::Install(RE::VTABLE_FirstPersonState[1]);
    CameraStateHook<2>::Install(RE::VTABLE_HorseCameraState[1]);
    spdlog::info("input handler hooks installed (13 gameplay, 2 menu, 3 camera-state POV)");
}

void SetMovementControls(bool enable) {
    g_controlsOff = !enable;
    g_blockMovement = !enable;
}

void SetMoveInput(float forward) {
    if (auto* pc = RE::PlayerControls::GetSingleton()) {
        pc->data.moveInputVec = RE::NiPoint2{0.0f, forward};
    }
}

bool SkyrimIsForeground() {
    DWORD pid = 0;
    ::GetWindowThreadProcessId(::GetForegroundWindow(), &pid);
    return pid == ::GetCurrentProcessId();
}

// A Skyrim menu that needs the controller (opened by activating something while playing in OoT).
bool SkyrimMenuWantsPad() {
    auto* ui = RE::UI::GetSingleton();
    if (!ui) {
        return false;
    }
    static constexpr std::string_view kMenus[] = {
        RE::DialogueMenu::MENU_NAME, RE::ContainerMenu::MENU_NAME, RE::BarterMenu::MENU_NAME,
        RE::GiftMenu::MENU_NAME,     RE::LockpickingMenu::MENU_NAME, RE::BookMenu::MENU_NAME,
        RE::MessageBoxMenu::MENU_NAME, RE::SleepWaitMenu::MENU_NAME, RE::CraftingMenu::MENU_NAME,
        RE::TrainingMenu::MENU_NAME, RE::TweenMenu::MENU_NAME,     RE::InventoryMenu::MENU_NAME,
        RE::MagicMenu::MENU_NAME,    RE::FavoritesMenu::MENU_NAME, RE::MapMenu::MENU_NAME,
        RE::JournalMenu::MENU_NAME,  RE::StatsMenu::MENU_NAME,     RE::LevelUpMenu::MENU_NAME,
        // SKSE's custom menu: UIExtensions' wheel / list / selection menus and SWF menus mods open with
        // UI.OpenCustomMenu (Swiftly Order Squad's mfc_menu) - pad-driven, modal (2026-11-29, traversal_compat.inl)
        "CustomMenu"};
    if (modcompat::SmfWindowOpen()) {  // an SKSE Menu Framework window (F1 / LB twice): driven with the pad, B closes it
        return true;
    }
    for (const auto name : kMenus) {
        if (ui->IsMenuOpen(name)) {
            return true;
        }
    }
    return false;
}

bool g_menuHasPad = false;  // Skyrim has the controller: OoT's input is held by the reader meanwhile (kWantsPad)
bool g_ootHasPad = false;   // OoT drives: Skyrim refuses the pad, A activates in front, the follow prompt shows

void UpdateBackgroundBlock() {
    const bool foreground = SkyrimIsForeground();
    // A Skyrim menu that needs the controller (opened by activating something while following) always gets it.
    // ...and so does FreeClimb while follow has handed Link to it (stick, Y, LB, B climb; the OoT HUD stays up)
    // ...and so does Skyrim's free camera (tfc, Photo Mode): the sticks fly it, OoT's Link holds still meanwhile
    const bool menu = g_followWanted && (SkyrimMenuWantsPad() || freeclimb::WantsPad() || SkyrimFreeCamera());
    bool ootHasPad;
    if (foreground) {
        ootHasPad = g_settings.padToOoTWhenFocused && g_followWanted && !menu;
    } else {
        ootHasPad = !menu;  // the pad belongs to the focused window (Longshot)
    }
    g_ootHasPad = ootHasPad;
    // Skyrim focused with the pad: hold OoT's input so a background Longshot doesn't move Link too.
    const bool skyrimHasPad = !ootHasPad && (foreground || menu);
    if (skyrimHasPad != g_menuHasPad) {
        g_menuHasPad = skyrimHasPad;
        spdlog::info("Skyrim {} the controller ({}{})", skyrimHasPad ? "takes" : "gives back",
                     foreground ? "focused" : "background", menu ? ", menu open" : "");
    }
    // Focused: refuse only the pad, so Esc/keyboard/mouse still work in Skyrim. Background: refuse everything
    // (keyboard and mouse don't arrive there anyway).
    const int state = !ootHasPad ? 0 : foreground ? 1 : (g_settings.blockBackgroundPad ? 2 : 0);
    if (state == g_padBlockState) {
        return;
    }
    g_padBlockState = state;
    g_blockGameplay = state == 2;
    g_blockPadOnly = state == 1;
    if (state != 0) {
        // sticks held at the moment the pad left would otherwise keep the player walking / the camera turning
        if (auto* pc = RE::PlayerControls::GetSingleton()) {
            if (!g_engaged) {
                pc->data.moveInputVec = RE::NiPoint2{0.0f, 0.0f};
            }
            pc->data.lookInputVec = RE::NiPoint2{0.0f, 0.0f};
        }
    }
    static constexpr const char* kStates[] = {"accepted", "pad refused (OoT drives, Skyrim focused)",
                                              "refused (Skyrim in background)"};
    spdlog::info("Skyrim gameplay input {}", kStates[state]);
}

void StopFollow(const char* why) {
    if (g_controlsOff) {
        SetMovementControls(true);
    }
    if (g_engaged && g_animMode >= 2) {
        SetMoveInput(0.0f);
    }
    swim::Reset();
    if (g_engaged) {
        spdlog::info("follow off ({}), {} moves", why, g_followMoves);
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->IsInThirdPerson() && cam->currentState) {
            static_cast<RE::ThirdPersonState*>(cam->currentState.get())->freeRotationEnabled = false;
        }
    }
    g_engaged = false;
}

std::uint64_t g_refusedNoGround = 0, g_refusedWall = 0, g_refusedClimb = 0, g_refusedActor = 0, g_followSlides = 0;
std::uint64_t g_refusedSteep = 0;  // uphill steps refused on ground steeper than MaxSlopeDegrees (counted as walls too)
std::string g_lastWallHit;  // what the last wall ray hit (logged with the follow line)

// Layers a walking character actually stands on or bumps into. Everything else is passed through: trigger volumes,
// actor zones, clutter, water, actors... (2026-11-25 log: every false "wall" that made follow steps slide on flat ground
// was an ACTI ref - trigger boxes of activators, invisible and walk-through in Skyrim; user: "link getting stuck on
// skyrim ground collision is a big issue").
bool IsWalkSolid(RE::COL_LAYER layer) {
    using L = RE::COL_LAYER;
    switch (layer) {
        case L::kStatic:
        case L::kAnimStatic:
        case L::kTransparent:
        case L::kTrees:
        case L::kProps:
        case L::kTerrain:
        case L::kGround:
        case L::kDebrisLarge:
        case L::kInvisibleWall:
        case L::kStairHelper:
            return true;
        default:
            return false;
    }
}
RE::COL_LAYER g_lastCastLayer = RE::COL_LAYER::kUnidentified;  // layer of the last solid hit (for the wall log)

#include "fluid_motion.inl"  // Fluid Motion compatibility; Skyrim's navmesh as a second ground source (2026-11-29)

// One ray through Skyrim's collision that passes through actors (the player's own capsule included) and anything a
// character walks through (IsWalkSolid), after TwilightBridge. Returns the hit fraction along from->to, or 2 when nothing
// was hit.
float CastIgnoringActors(RE::bhkWorld* world, const RE::CFilter& filter, RE::NiPoint3 from, const RE::NiPoint3& to,
                         RE::TESObjectREFR** outHit = nullptr, RE::NiPoint3* outNormal = nullptr) {
    const float s = RE::bhkWorld::GetWorldScale();
    if (outHit) {
        *outHit = nullptr;
    }
    const RE::NiPoint3 full = to - from;
    float travelled = 0.0f;
    // 16: a ray near the player passes its capsule and up to a dozen ragdoll bones (kBiped, one collidable each); 4
    // attempts ran out on them and read as "no ground" (2026-11-25 log: seconds of every step refused, no ground 68).
    for (int attempt = 0; attempt < 16; ++attempt) {
        RE::bhkPickData pick;
        pick.rayInput.from = RE::hkVector4(from.x * s, from.y * s, from.z * s, 0.0f);
        pick.rayInput.to = RE::hkVector4(to.x * s, to.y * s, to.z * s, 0.0f);
        pick.rayInput.filterInfo = filter;
        world->PickObject(pick);
        if (!pick.rayOutput.HasHit()) {
            return 2.0f;
        }
        const float hitAt = travelled + (1.0f - travelled) * pick.rayOutput.hitFraction;
        auto* ref = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
        const auto layer = pick.rayOutput.rootCollidable->GetCollisionLayer();
        if ((!ref || !ref->IsActor()) && IsWalkSolid(layer)) {
            if (outHit) {
                *outHit = ref;
            }
            if (outNormal) {  // the surface's normal at the hit (mantle: SkyParkour's flat-top test, parkour_compat.inl)
                const auto& n = pick.rayOutput.normal;
                *outNormal = {n.quad.m128_f32[0], n.quad.m128_f32[1], n.quad.m128_f32[2]};
            }
            g_lastCastLayer = layer;
            return hitAt;
        }
        travelled = hitAt + 0.01f;  // an actor or a walk-through volume: continue just past it
        if (travelled >= 1.0f) {
            return 2.0f;
        }
        from = to - full * (1.0f - travelled);
    }
    return 2.0f;
}

enum class StepCheck { kOk, kNoGround, kWall, kClimb, kActor };

// Follow mode sets the player's position itself, so Skyrim's capsules never push it off other actors (user,
// 2026-11-24: Link "can walk through npcs"). A step that brings the player closer to a living actor than their two
// radii is refused like a wall (the slide then steers around); stepping away from one is always allowed.
bool StepIntoActor(RE::PlayerCharacter* player, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) {
        return false;
    }
    constexpr float kPlayerRadius = 20.0f;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* actor = ptr.get();
        if (!actor || actor == player || actor->IsDead() || actor->IsDisabled() || !actor->Is3DLoaded()) {
            continue;
        }
        const auto ap = actor->GetPosition();
        if (std::abs(ap.z - to.z) > 150.0f) {
            continue;
        }
        const auto bmin = actor->GetBoundMin(), bmax = actor->GetBoundMax();
        const float r = std::clamp(0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y) * actor->GetScale(), 15.0f, 80.0f);
        const float limit = 0.8f * r + kPlayerRadius;
        const float dTo = std::hypot(to.x - ap.x, to.y - ap.y), dFrom = std::hypot(from.x - ap.x, from.y - ap.y);
        if (dTo < limit && dTo < dFrom) {
            return true;
        }
    }
    return false;
}

// The ground straight below `at` (down to `depth` units under it), ignoring actors.
bool GroundBelow(RE::PlayerCharacter* player, const RE::NiPoint3& at, float depth, float& groundZ) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float top = at.z + 20.0f, bottom = at.z - depth;
    const float f = CastIgnoringActors(world, filter, {at.x, at.y, top}, {at.x, at.y, bottom});
    if (f > 1.0f) {
        // the ray slipped through a seam (a fall over one landed in mid-air): the navmesh floor below, if any
        if (!navground::SurfaceAt(player, at.x, at.y, top, bottom, groundZ)) return false;
        navground::LogRescue("ground below", at.x, at.y, groundZ, ++navground::g_rescuedBelow);
        return true;
    }
    groundZ = top + (bottom - top) * f;
    return true;
}

// The water current where Link swims (user, 2026-11-29: "both young and adult link arent effected by the water current
// when swimming"): Skyrim's rivers are placed water with ExtraWaterCurrentZoneData (linearVelocity, units/s); the zone
// whose bounds (scaled, its own turn ignored) hold the point wins, the smallest if several. Looked up at most every
// 0.5 s; zero where there is none.
RE::NiPoint3 WaterCurrentAt(RE::PlayerCharacter* player, const RE::NiPoint3& at) {
    static RE::NiPoint3 cached{};
    static std::chrono::steady_clock::time_point next{};
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return cached;
    next = now + std::chrono::milliseconds(500);
    cached = {};
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !player) return cached;
    float bestArea = 1e30f;
    static bool loggedWater = false;
    tes->ForEachReferenceInRange(player, 8000.0f, [&](RE::TESObjectREFR* r) {
        if (!r) return RE::BSContainer::ForEachResult::kContinue;
        // placed river water (2026-11-29, second try - "when swimming link is still uneffected by current": no current
        // zone data was ever found): an activator with a water type; its velocity (NAM0) turned by the ref's rotation,
        // where the point is inside the ref's turned bounds
        if (auto* acti = r->GetBaseObject() ? r->GetBaseObject()->As<RE::TESObjectACTI>() : nullptr; acti && acti->waterForm) {
            const RE::NiPoint3 v = acti->waterForm->linearVelocity;
            if (std::hypot(v.x, v.y) > 0.5f) {
                const float sc = r->GetScale(), a = r->GetAngleZ(), ca = std::cos(a), sa = std::sin(a);
                const RE::NiPoint3 c = r->GetPosition(), lo = r->GetBoundMin() * sc, hi = r->GetBoundMax() * sc;
                const float dx = at.x - c.x, dy = at.y - c.y;
                const float lx = dx * ca - dy * sa, ly = dx * sa + dy * ca;  // into the ref's frame
                if (lx >= lo.x && lx <= hi.x && ly >= lo.y && ly <= hi.y) {
                    const float area = (hi.x - lo.x) * (hi.y - lo.y);
                    if (area < bestArea) {
                        bestArea = area;
                        cached = {v.x * ca + v.y * sa, -v.x * sa + v.y * ca, 0.0f};  // back to the world
                        if (!loggedWater) {
                            loggedWater = true;
                            spdlog::info("swim: river water {:08X} ({}): velocity ({:.0f}, {:.0f}) in its frame",
                                         r->GetFormID(), acti->waterForm->GetFormEditorID() ? acti->waterForm->GetFormEditorID() : "",
                                         v.x, v.y);
                        }
                    }
                }
            }
            return RE::BSContainer::ForEachResult::kContinue;
        }
        auto* zone = r->extraList.GetByType<RE::ExtraWaterCurrentZoneData>();
        if (!zone) return RE::BSContainer::ForEachResult::kContinue;
        const float sc = r->GetScale();
        const RE::NiPoint3 lo = r->GetBoundMin() * sc, hi = r->GetBoundMax() * sc, c = r->GetPosition();
        const float hx = std::max(std::abs(lo.x), std::abs(hi.x)), hy = std::max(std::abs(lo.y), std::abs(hi.y));
        if (std::abs(at.x - c.x) <= hx && std::abs(at.y - c.y) <= hy && hx * hy < bestArea) {
            bestArea = hx * hy;
            cached = zone->linearVelocity;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    const float sp = std::hypot(cached.x, cached.y);
    if (sp > 400.0f) cached = cached * (400.0f / sp);
    cached.z = 0.0f;
    static bool logged = false;
    if (sp > 1.0f && !logged) {
        logged = true;
        spdlog::info("swim: a water current here ({:.0f}, {:.0f}) units/s", cached.x, cached.y);
    }
    return cached;
}

// Ground steeper than MaxSlopeDegrees (n: the ground's normal from a downward ray).
bool TooSteep(const RE::NiPoint3& n, RE::COL_LAYER layer) {
    if (g_settings.maxSlopeDeg <= 0.0f || layer == RE::COL_LAYER::kStairHelper) return false;
    return n.z > 0.05f && n.z < std::cos(g_settings.maxSlopeDeg * ootmap::kPi / 180.0f);
}

// The ground's normal right under a standing point; false where nothing is hit close below.
bool GroundNormalAt(RE::PlayerCharacter* player, const RE::NiPoint3& at, RE::NiPoint3& n, RE::COL_LAYER& layer) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    if (CastIgnoringActors(world, filter, {at.x, at.y, at.z + 20.0f}, {at.x, at.y, at.z - 40.0f}, nullptr, &n) > 1.0f) return false;
    layer = g_lastCastLayer;
    return true;
}

// May the player take this step in Skyrim's world? On kOk, target.z is set to the ground there.
StepCheck CheckStep(RE::PlayerCharacter* player, const RE::NiPoint3& pos, RE::NiPoint3& target) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) {
        return StepCheck::kOk;  // no collision world to ask (should not happen in a loaded cell)
    }
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);

    const float top = pos.z + g_settings.maxStepUp + 20.0f;
    const float bottom = pos.z - g_settings.maxStepDown;
    RE::NiPoint3 groundN{0.0f, 0.0f, 1.0f};  // the ground's normal under the step (navmesh rescue: taken as level)
    const float f = CastIgnoringActors(world, filter, {target.x, target.y, top}, {target.x, target.y, bottom}, nullptr, &groundN);
    RE::COL_LAYER groundLayer = g_lastCastLayer;
    float groundZ = top + (bottom - top) * f;
    if (f > 1.0f) {
        groundN = {0.0f, 0.0f, 1.0f};
        // Nothing below: a drop, the void outside a room - or the ray started inside steep ground or a rock (a ray
        // doesn't hit a surface from behind). Look again from higher up before calling it a drop.
        const float high = pos.z + g_settings.maxStepUp + 250.0f;
        const float f2 = CastIgnoringActors(world, filter, {target.x, target.y, high}, {target.x, target.y, bottom}, nullptr, &groundN);
        if (f2 <= 1.0f) {
            groundZ = high + (bottom - high) * f2;
            groundLayer = g_lastCastLayer;
        } else if (navground::SurfaceAt(player, target.x, target.y, top, bottom, groundZ)) {
            // no collision hit, but the navmesh has a floor here within a step (a seam between meshes): walk on it
            navground::LogRescue("step", target.x, target.y, groundZ, ++navground::g_rescuedSteps);
        } else {
            return StepCheck::kNoGround;
        }
    }
    if (groundZ - pos.z > g_settings.maxStepUp) {
        return StepCheck::kClimb;
    }
    // Too steep to walk up (MaxSlopeDegrees): a step that climbs (grade over ~14 degrees, so walking across the slope
    // or down it stays free) onto ground steeper than the limit is a wall - the slide below steers along it, and the
    // mantle / FreeClimb get their look as at any wall. Stair helpers are ramps placed to be walked.
    if (const float rise = groundZ - pos.z, run = std::hypot(target.x - pos.x, target.y - pos.y);
        TooSteep(groundN, groundLayer) && rise > 0.25f * run + 0.5f) {
        g_lastWallHit = std::format("steep ground ({:.0f} deg, limit {:.0f})",
                                    std::acos(std::clamp(groundN.z, -1.0f, 1.0f)) * 180.0f / ootmap::kPi, g_settings.maxSlopeDeg);
        ++g_refusedSteep;
        return StepCheck::kWall;
    }
    // Walls: look a body-width past the step at knee and chest height, measured from the ground THERE. The rays used
    // to end at the step's own ground height, so on stairs and steep slopes the rising ground or the next riser 30
    // units on counted as a wall: the step slid sideways at 30-85 degrees and Link crawled or stopped (user,
    // 2026-11-24: "still gets stuck when trying to walk up stairs or up/down sloped ground"; log: whole seconds of
    // slid == moves with the player moving 2-40 units while Link ran 300+). Ground ahead that rises by a climbable step
    // lifts the rays; a real wall (taller than a step) leaves the ray starting inside it, so it finds the floor and
    // the rays still hit the wall.
    RE::NiPoint3 dir = target - pos;
    dir.z = 0.0f;
    const float len = dir.Length();
    if (len > 0.001f) {
        dir = dir * (1.0f / len);
        const RE::NiPoint3 ahead{target.x + dir.x * 30.0f, target.y + dir.y * 30.0f, 0.0f};
        float aheadZ = groundZ;
        const float aTop = groundZ + g_settings.maxStepUp + 20.0f, aBottom = groundZ - 80.0f;
        const float fa = CastIgnoringActors(world, filter, {ahead.x, ahead.y, aTop}, {ahead.x, ahead.y, aBottom});
        if (fa <= 1.0f) {
            aheadZ = std::max(groundZ, aTop + (aBottom - aTop) * fa);
        }
        // stepping down (2026-11-28 "link is still unable to fall from certain distances, especially when jumping"):
        // the rays ran from Link's height down toward the lower ground ahead and clipped the ledge's own edge, so a
        // drop within MaxStepDown read as a wall; going down they stay level at Link's height
        const float rayFrom = std::max(pos.z, groundZ);
        const float rayTo = groundZ < pos.z - 20.0f ? std::max(aheadZ, rayFrom) : aheadZ;
        for (const float h : {55.0f, 100.0f}) {
            RE::TESObjectREFR* hit = nullptr;
            if (CastIgnoringActors(world, filter, {pos.x, pos.y, rayFrom + h},
                                   {ahead.x, ahead.y, rayTo + h}, &hit) <= 1.0f) {
                auto* base = hit ? hit->GetBaseObject() : nullptr;
                g_lastWallHit = std::format("{} {:08X} layer {} at knee+{:.0f} (ground ahead {:+.0f})",
                                            base ? RE::FormTypeToString(base->GetFormType()) : "landscape/none",
                                            hit ? hit->GetFormID() : 0u, RE::CollisionLayerToString(g_lastCastLayer),
                                            h, aheadZ - groundZ);
                return StepCheck::kWall;
            }
        }
    }
    if (StepIntoActor(player, pos, target)) {
        return StepCheck::kActor;
    }
    target.z = groundZ;
    return StepCheck::kOk;
}

// ---- Lock-on: OoT's Z-targeting on Skyrim actors (user, 2026-11-25: "port the OoT lock-on system") ----------
// OoT side, measured 2026-11-25 by driving Link: holding Z (ZL) with no OoT target freezes Link's facing (68.0 deg
// through a whole strafe), turns OoT's camera behind him, and the stick strafes/backs off relative to that facing;
// letting go frees it. The safe field has nothing for OoT to target, so OoT is always in that mode, and the Skyrim side
// supplies the target: while Z is held the follow mapping's yaw offset is turned every frame so Link's frozen facing
// points at the Skyrim target. A strafe step then moves at right angles to the target (Link circles it, as in OoT),
// stick forward closes in, back/backflip moves away, and Skyrim's camera looks at the target from behind Link.
RE::NiNode* LoadModelCopy(const char* path);  // defined with OoT Link's model below
float g_followCamYaw = 0.0f;  // world heading Skyrim's camera looks along while following (FollowCamera)
bool g_followCamYawValid = false;

struct LockOnState {
    RE::ActorHandle target;
    bool active = false;
    bool hostile = false;
    bool talk = false;     // talk focus: a friendly NPC, no shield / arrows / homing (Settings::talkFocus)
    bool dialogue = false; // held through Skyrim's dialogue with the target (Z may be let go meanwhile)
    float bearing = 0.0f;  // Skyrim heading from the player to the target
    float look = 0.0f;     // camera tilt that frames it (Skyrim look angle, negative = up)
    Clock::time_point since{}, lastSeen{}, lastLosCheck{}, releasedAt{}, lastFrame{};
    RE::ActorHandle lastTarget;               // for OoT's quick re-press = next target
    bool talkReady = false;                   // a Z now would be a talk focus (host flag kTalkReady: the reader holds
                                              // OoT's input as soon as the trigger starts to move, before OoT sees ZL)
    int emptyPresses = 0;
} g_lock;

constexpr float kTwoPi = 2.0f * ootmap::kPi;

float HeadingTo(const RE::NiPoint3& from, const RE::NiPoint3& to) {
    return ootmap::WrapAngle(std::atan2(to.x - from.x, to.y - from.y));
}

float AngleBetween(float a, float b) {
    float d = std::fmod(a - b, kTwoPi);
    if (d > ootmap::kPi) d -= kTwoPi;
    if (d < -ootmap::kPi) d += kTwoPi;
    return std::abs(d);
}

// Where the camera and the tilt aim on a target: its upper chest.
RE::NiPoint3 LockPoint(RE::Actor* a) {
    auto p = a->GetPosition();
    p.z += 0.7f * std::clamp(a->GetHeight(), 40.0f, 600.0f);
    return p;
}

// OoT prefers what is close and near the middle of the view, enemies before anyone else. Lower is better, < 0 = no.
float LockScore(RE::PlayerCharacter* player, RE::Actor* a, float viewYaw, bool* hostileOut = nullptr) {
    if (!a || a == player || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded()) return -1.0f;
    if (!g_settings.lockTeammates && a->IsPlayerTeammate()) return -1.0f;
    const bool hostile = a->IsHostileToActor(player);
    if (!hostile && !g_settings.lockNPCs) return -1.0f;
    const auto pp = player->GetPosition(), ap = a->GetPosition();
    const float dist = (ap - pp).Length();
    if (dist > g_settings.lockRange) return -1.0f;
    const float maxOff = g_settings.lockAngleDeg * ootmap::kPi / 180.0f;
    const float off = AngleBetween(HeadingTo(pp, ap), viewYaw);
    if (off > maxOff && dist > 150.0f) return -1.0f;  // right beside Link counts at any angle
    if (hostileOut) *hostileOut = hostile;
    return dist * (1.0f + 1.5f * std::min(off / maxOff, 1.0f)) * (hostile ? 1.0f : 3.0f);
}

RE::Actor* PickLockTarget(RE::PlayerCharacter* player, RE::Actor* exclude) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return nullptr;
    const float viewYaw = g_followCamYawValid ? g_followCamYaw : player->GetAngleZ();
    std::vector<std::pair<float, RE::Actor*>> cands;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* a = ptr.get();
        if (a == exclude) continue;
        const float s = LockScore(player, a, viewYaw);
        if (s >= 0.0f) cands.emplace_back(s, a);
    }
    std::sort(cands.begin(), cands.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    int checks = 0;
    for (auto& [score, a] : cands) {
        if (++checks > 8) break;
        bool unused = false;
        if (player->HasLineOfSight(a, unused)) return a;
    }
    return nullptr;
}

// Talk focus candidates: not hostile, of a race the player can talk to, close and near the middle of the view.
RE::Actor* PickTalkTarget(RE::PlayerCharacter* player, RE::Actor* exclude) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return nullptr;
    const float viewYaw = g_followCamYawValid ? g_followCamYaw : player->GetAngleZ();
    const float maxOff = g_settings.lockAngleDeg * ootmap::kPi / 180.0f;
    const auto pp = player->GetPosition();
    std::vector<std::pair<float, RE::Actor*>> cands;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* a = ptr.get();
        if (!a || a == exclude || a == player || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded()) continue;
        if (a->IsHostileToActor(player)) continue;
        auto* race = a->GetRace();
        if (!race || !race->data.flags.all(RE::RACE_DATA::Flag::kAllowPCDialogue)) continue;
        const auto ap = a->GetPosition();
        const float dist = (ap - pp).Length();
        if (dist > g_settings.lockRange) continue;
        const float off = AngleBetween(HeadingTo(pp, ap), viewYaw);
        if (off > maxOff && dist > 150.0f) continue;
        cands.emplace_back(dist * (1.0f + 1.5f * std::min(off / maxOff, 1.0f)), a);
    }
    std::sort(cands.begin(), cands.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    int checks = 0;
    for (auto& [score, a] : cands) {
        if (++checks > 8) break;
        bool unused = false;
        if (player->HasLineOfSight(a, unused)) return a;
    }
    return nullptr;
}

void LockRelease(const char* why) {
    if (!g_lock.active) return;
    const auto now = Clock::now();
    spdlog::info("lock-on: released ({}) after {:.1f} s{}", why, std::chrono::duration<float>(now - g_lock.since).count(),
                 g_lock.talk ? " (talk focus)" : "");
    g_lock.talk = false;
    g_lock.dialogue = false;
    g_lock.lastTarget = g_lock.target;
    g_lock.target = {};
    g_lock.active = false;
    g_lock.releasedAt = now;
}

void LockAcquire(RE::PlayerCharacter* player, RE::Actor* a, bool switched, bool talk = false) {
    const auto now = Clock::now();
    g_lock.target = a->GetHandle();
    g_lock.active = true;
    g_lock.talk = talk;
    g_lock.hostile = a->IsHostileToActor(player);
    g_lock.since = g_lock.lastSeen = g_lock.lastLosCheck = now;
    g_lock.bearing = HeadingTo(player->GetPosition(), a->GetPosition());
    spdlog::info("lock-on: {} {} ({:08X}, {}) at {:.0f} u", switched ? "switched to" : "locked on", a->GetName(),
                 a->GetFormID(), talk ? "talk focus" : g_lock.hostile ? "enemy" : "not hostile",
                 (a->GetPosition() - player->GetPosition()).Length());
}

// Runs every frame in follow mode, before Link's step is mapped (so the step uses this frame's rotation).
void UpdateLockOn(RE::PlayerCharacter* player, const ootbridge::GuestState& guest) {
    const auto now = Clock::now();
    const float dt = g_lock.lastFrame.time_since_epoch().count() == 0
                         ? 0.0f
                         : std::clamp(std::chrono::duration<float>(now - g_lock.lastFrame).count(), 0.0f, 0.1f);
    g_lock.lastFrame = now;
    const int presses = g_lockPresses.exchange(0);
    const bool held = g_lockHeld.load();
    namespace gs = ootbridge::guest_status;
    // Skyrim's dialogue started while locked on (user, 2026-12-01: "i should be able to start a dialogue with the lock on
    // camera, and then let go of the trigger and i should stay in that camera mode until the dialogue ends"): the lock
    // goes to the speaker and holds - Z let go, the pad Skyrim's, range and sight aside - until the dialogue menu closes.
    {
        RE::Actor* speaker = nullptr;
        RE::NiPointer<RE::TESObjectREFR> speakerRef;
        auto* ui = RE::UI::GetSingleton();
        auto* tm = RE::MenuTopicManager::GetSingleton();
        if (g_settings.lockOn && g_engaged && ui && tm && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
            speakerRef = (tm->speaker ? tm->speaker : tm->lastSpeaker).get();
            speaker = speakerRef ? speakerRef->As<RE::Actor>() : nullptr;
            if (speaker == player || (speaker && (speaker->IsDead() || !speaker->Is3DLoaded()))) speaker = nullptr;
        }
        if (g_lock.active && speaker) {
            auto cur = g_lock.target.get();
            if (!g_lock.dialogue) {
                g_lock.dialogue = true;
                spdlog::info("lock-on: dialogue with {} - the lock-on camera holds until it ends (Z may be let go)",
                             speaker->GetName());
            }
            if (cur.get() != speaker) {
                spdlog::info("lock-on: the speaker is {}, not {} - the lock goes to them", speaker->GetName(),
                             cur ? cur->GetName() : "nobody");
                g_lock.target = speaker->GetHandle();
                g_lock.hostile = speaker->IsHostileToActor(player);
            }
            g_lock.lastSeen = now;
            g_lock.bearing = HeadingTo(player->GetPosition(), speaker->GetPosition());
            return;  // Link's facing / the mapping stay as they were: OoT's input is held while Skyrim talks
        }
        if (g_lock.dialogue) {
            LockRelease("dialogue over");
            g_lock.emptyPresses = 0;
            return;
        }
    }
    const bool allowed = g_settings.lockOn && g_engaged && g_ootHasPad && !(guest.status & (gs::kInEvent | gs::kLoading));
    // talk-ready, 10 times a second while nothing is locked (2026-12-01: "link attempts to draw his shield once as soon as
    // pressed" - OoT reads the pad itself and saw ZL before this side had decided on a talk focus)
    {
        static Clock::time_point lastReady{};
        if (!allowed || g_lock.active || !g_settings.talkFocus || g_settings.lockNPCs) {
            g_lock.talkReady = false;
        } else if (now - lastReady > std::chrono::milliseconds(100)) {
            lastReady = now;
            const bool ready = !PickLockTarget(player, nullptr) && PickTalkTarget(player, nullptr) != nullptr;
            if (ready != g_lock.talkReady) spdlog::info("talk focus: {}", ready ? "ready (someone to talk to, no enemy)" : "not ready");
            g_lock.talkReady = ready;
        }
    }
    if (!allowed) {
        LockRelease("follow paused / OoT busy");
        return;
    }
    if (!held) {
        LockRelease("Z let go");
        return;
    }
    if (presses > 0) {
        // OoT: a quick second press of Z moves to the next target.
        auto lastPtr = g_lock.lastTarget.get();
        RE::Actor* last = lastPtr.get();
        RE::Actor* exclude = nullptr;
        if (g_lock.active) {
            auto cur = g_lock.target.get();
            exclude = cur.get();
        } else if (last && now - g_lock.releasedAt < std::chrono::milliseconds(600)) {
            exclude = last;
        }
        RE::Actor* pick = PickLockTarget(player, exclude);
        if (!pick && exclude && LockScore(player, exclude, player->GetAngleZ()) >= 0.0f) pick = exclude;
        // no enemy: someone to talk to (talk focus; Z-target anyone off - with it on they are ordinary targets)
        RE::Actor* talkPick = nullptr;
        if (!pick && g_settings.talkFocus && !g_settings.lockNPCs) {
            talkPick = PickTalkTarget(player, exclude);
            if (!talkPick && exclude && g_lock.talk) talkPick = exclude;  // nobody else: stay on them
        }
        if (pick) {
            LockAcquire(player, pick, exclude != nullptr && pick != exclude);
        } else if (talkPick) {
            LockAcquire(player, talkPick, exclude != nullptr && talkPick != exclude, true);
        } else if (++g_lock.emptyPresses <= 20) {
            spdlog::info("lock-on: Z with nothing to target in range (OoT's free Z: Link keeps facing ahead)");
        }
    }
    if (!g_lock.active) return;
    auto ptr = g_lock.target.get();
    RE::Actor* a = ptr.get();
    if (!a || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded()) {
        LockRelease(a && a->IsDead() ? "target down" : "target gone");
        return;
    }
    const auto pp = player->GetPosition(), ap = a->GetPosition();
    if ((ap - pp).Length() > g_settings.lockKeepRange) {
        LockRelease("out of range");
        return;
    }
    if (now - g_lock.lastLosCheck > std::chrono::milliseconds(250)) {
        g_lock.lastLosCheck = now;
        bool unused = false;
        if (player->HasLineOfSight(a, unused)) g_lock.lastSeen = now;
    }
    if (g_settings.lockLostSeconds > 0.0f &&
        now - g_lock.lastSeen > std::chrono::duration<float>(g_settings.lockLostSeconds)) {
        LockRelease("lost sight");
        return;
    }
    g_lock.hostile = a->IsHostileToActor(player);
    if (g_lock.talk && g_lock.hostile) {
        g_lock.talk = false;  // they turned on Link: an ordinary Z-target now (OoT gets ZL back: the shield comes up)
        spdlog::info("lock-on: {} turned hostile - talk focus becomes a Z-target", a->GetName());
    } else if (!g_lock.talk && !g_lock.hostile && !g_settings.lockNPCs) {
        LockRelease("target no longer hostile");
        return;
    }
    if (g_lock.talk) {  // does the reader's hold keep ZL from OoT? (OoT's guard flag: its shield)
        static bool lastGuard = false;
        static Clock::time_point reportAt{};
        namespace af = ootbridge::guest_action_flags;
        const bool guard = (guest.status & ootbridge::guest_status::kAction) && (guest.actionFlags & af::kGuard);
        const float in = std::chrono::duration<float>(now - g_lock.since).count();
        if (guard != lastGuard || reportAt < g_lock.since) {  // every change, timed from the press
            spdlog::info("talk focus: OoT's shield {} {:.0f} ms after the press (guest frame {})", guard ? "UP" : "down",
                         in * 1000.0f, guest.tick);
            lastGuard = guard;
            reportAt = now;
        }
    }
    g_lock.bearing = HeadingTo(pp, ap);
    // Link's facing (frozen by OoT while Z is held) maps onto the bearing: turn the whole OoT->Skyrim mapping. Steps
    // and the camera use the same offset, so after Z is let go everything carries on from the new rotation.
    const float want = ootmap::WrapAngle(g_lock.bearing - g_map.BaseHeading(guest.linkFacing));
    g_map.yawOffset = ootmap::WrapAngle(EaseAngle(g_map.yawOffset, want, Ease(dt, g_settings.lockTurnSmoothing)));
    const auto tp = LockPoint(a);
    const float eye = pp.z + 0.9f * std::clamp(player->GetHeight(), 60.0f, 300.0f);
    const float horiz = std::max(std::hypot(tp.x - pp.x, tp.y - pp.y), 50.0f);
    const float limit = 35.0f * ootmap::kPi / 180.0f;
    g_lock.look = std::clamp(-0.6f * std::atan2(tp.z - eye, horiz), -limit, limit);
    if (g_secondTick) {
        spdlog::info("lock-on: {} at {:.0f} u, bearing {:.3f}, Link facing {:.3f} -> yaw offset {:.3f}", a->GetName(),
                     (ap - pp).Length(), g_lock.bearing, guest.linkFacing, g_map.yawOffset);
    }
}

// A follow step while locked on: the part across the line to the target becomes an arc round it (same length), the
// part along it closes in or backs off. Without this, OoT's straight strafe steps would spiral slowly outward.
RE::NiPoint3 LockArcStep(const RE::NiPoint3& from, const ootmap::Vec2& d) {
    RE::NiPoint3 to{from.x + d.x, from.y + d.y, from.z};
    if (!g_lock.active) return to;
    auto ptr = g_lock.target.get();
    RE::Actor* a = ptr.get();
    if (!a) return to;
    const auto c = a->GetPosition();
    const float rx = from.x - c.x, ry = from.y - c.y, r = std::hypot(rx, ry);
    if (r < 60.0f) return to;
    const float ux = rx / r, uy = ry / r;            // outward from the target
    const float radial = d.x * ux + d.y * uy;         // + = away
    const float tangent = d.x * -uy + d.y * ux;       // + = counter-clockwise
    const float nr = std::max(r + radial, 30.0f), ang = tangent / r;
    const float ca = std::cos(ang), sa = std::sin(ang);
    return {c.x + (ux * ca - uy * sa) * nr, c.y + (ux * sa + uy * ca) * nr, from.z};
}

#include "lock_camera.inl"  // the remake's Z-target camera: framing, reframing, DoF, vignette (2026-11-30)

// Point Skyrim's third-person camera the way OoT's camera looks (same rotation as Link's facing).
void FollowCamera(RE::PlayerCharacter* player, const ootbridge::GuestState& guest) {
    if (!g_settings.camera) {
        return;
    }
    auto* cam = RE::PlayerCamera::GetSingleton();
    if (!cam || !cam->IsInThirdPerson() || !cam->currentState) {
        return;
    }
    auto* tps = static_cast<RE::ThirdPersonState*>(cam->currentState.get());
    // Eased toward OoT's camera (FollowSmoothing comment): world-space yaw and the tilt.
    static float camYaw = 0.0f, camPitch = 0.0f;
    static std::chrono::steady_clock::time_point last{};
    const auto nowT = std::chrono::steady_clock::now();
    const bool first = last.time_since_epoch().count() == 0 || nowT - last > std::chrono::milliseconds(500);
    const float k = first ? 1.0f
                          : Ease(std::clamp(std::chrono::duration<float>(nowT - last).count(), 0.0f, 0.1f),
                                 g_settings.cameraSmoothing);
    last = nowT;
    // Locked on: look at the target from behind Link (OoT's Z camera), whatever OoT's own camera is still doing.
    // aiming (aim_camera.inl): the way OoT's camera faces, not the camera->Link direction
    const float ootYaw = aimcam::Aiming() ? aimcam::YawGuest() : guest.cameraYaw;
    // the remake's lock-on camera (lock_camera.inl): it looks from its orbit spot at the point between Link and the target
    const bool lockCam = g_lock.active && lockcam::Active();
    camYaw = ootmap::WrapAngle(EaseAngle(camYaw, lockCam ? lockcam::Yaw() : g_lock.active ? g_lock.bearing : g_map.Heading(ootYaw) + aimcam::AimYaw(),
                                         lockCam || aimcam::Aiming() ? std::min(1.0f, k * 2.0f) : k));
    g_followCamYaw = camYaw;
    g_followCamYawValid = true;
    float rel = camYaw - player->GetAngleZ();
    rel = ootmap::WrapAngle(rel);
    if (rel > ootmap::kPi) {
        rel -= 2.0f * ootmap::kPi;
    }
    // the item get: the camera swings round in front of Link, looking at him (OoT's item get camera)
    if (const float fb = itemget::FrontBlend(); fb > 0.0f) {
        float d = ootmap::kPi - rel;
        while (d > ootmap::kPi) d -= 2.0f * ootmap::kPi;
        while (d < -ootmap::kPi) d += 2.0f * ootmap::kPi;
        rel += d * fb;
    }
    tps->freeRotationEnabled = true;
    tps->freeRotation.x = rel;

    // Tilt: OoT's camera pitch (+ = looking up) read from its camera block by the reader. Skyrim's third-person
    // camera tilts with the player's look angle (rotation X, negative = up). Kept inside Skyrim's usual range.
    if (lockCam) {
        camPitch = first ? lockcam::Look() : camPitch + (lockcam::Look() - camPitch) * std::min(1.0f, k * 2.0f);
        player->SetLooking(camPitch);
    } else if (g_lock.active && g_settings.lockPitch) {
        camPitch = first ? g_lock.look : camPitch + (g_lock.look - camPitch) * k;
        player->SetLooking(camPitch);
    } else if (aimcam::Aiming()) {  // aiming: the right stick's tilt (aim_camera.inl)
        camPitch += (aimcam::AimLook() - camPitch) * std::min(1.0f, k * 2.0f);
        player->SetLooking(camPitch);
    } else if (guest.status & ootbridge::guest_status::kCameraPitch) {
        const float limit = g_settings.maxPitchDeg * ootmap::kPi / 180.0f;
        const float look = std::clamp(-guest.cameraPitch * g_settings.pitchScale, -limit, limit);
        camPitch = first ? look : camPitch + (look - camPitch) * k;
        player->SetLooking(camPitch);
    }
    if (float ov = 0.0f; ootocarina::LookOverride(ov)) {  // the Sun's Song pans up to the sky
        camPitch = ov;
        player->SetLooking(ov);
    }
}

#include "traversal_compat.inl"  // EVG Animated Traversal, AMR, StepUpOnto, NPC Pathing, Community Shaders (2026-11-29)

// The nearest useful thing in front of the player (people, doors, containers, items): what the action button
// would use while playing in OoT. After TwilightBridge's approach.
// Any geometry under o that is drawn (not app-culled, not hidden)?
bool HasVisibleGeometry(RE::NiAVObject* o, int depth) {
    if (!o || depth > 24 || o->GetAppCulled()) return false;
    if (o->AsGeometry()) return true;
    if (auto* n = o->AsNode()) {
        for (auto& ch : n->GetChildren()) {
            if (HasVisibleGeometry(ch.get(), depth + 1)) return true;
        }
    }
    return false;
}

RE::TESObjectREFR* FindInFront(RE::PlayerCharacter* player, float* outDist = nullptr) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes) {
        return nullptr;
    }
    const auto origin = player->GetPosition();
    const float h = player->GetAngleZ();
    const float fx = std::sin(h), fy = std::cos(h);
    struct Candidate {
        float score, dist;
        RE::TESObjectREFR* ref;
    };
    std::vector<Candidate> found;
    // Reach and cone close to Skyrim's own activation (fActivatePickLength is about 180 from the camera).
    constexpr float kReach = 160.0f, kNear = 60.0f, kMaxDz = 130.0f, kMinCos = 0.707f;  // 0.707 = 45 degrees
    tes->ForEachReferenceInRange(player, kReach, [&](RE::TESObjectREFR* ref) {
        // EVG Animated Traversal's selectors have no model: exempt from the 3D and drawn checks (traversal_compat.inl)
        const bool evgSelector = ref && evgtraversal::IsSelector(ref);
        if (!ref || ref == player || ref->IsDisabled() || ref->IsDeleted() || (!ref->Get3D() && !evgSelector)) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        const auto* base = ref->GetBaseObject();
        if (!base) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        if ((base->GetFormType() == RE::FormType::Activator || base->GetFormType() == RE::FormType::Furniture) &&
            !(ref->GetDisplayFullName() && *ref->GetDisplayFullName())) {
            return RE::BSContainer::ForEachResult::kContinue;  // nameless: a trigger or spawner, nothing to use
        }
        // nothing drawn (2026-11-27 screenshot: "Use - This should not be visible", an invisible helper activator)
        if (base->GetFormType() == RE::FormType::Activator && !evgSelector && !HasVisibleGeometry(ref->Get3D(), 0)) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        // no "Talk" to enemies (user, 2026-11-29: "dialogue showing a talk prompt for enemies it should not do that"):
        // a living actor hostile to the player or fighting him is no one to use; the dead can still be searched
        if (auto* actor = ref->As<RE::Actor>(); actor && !actor->IsDead() &&
            (actor->IsHostileToActor(player) || (actor->IsInCombat() && actor->GetActorRuntimeData().currentCombatTarget.get().get() == player))) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        switch (base->GetFormType()) {
            case RE::FormType::NPC:
            case RE::FormType::Door:
            case RE::FormType::Container:
            case RE::FormType::Activator:
            case RE::FormType::Flora:
            case RE::FormType::Furniture:
            case RE::FormType::Weapon:
            case RE::FormType::Armor:
            case RE::FormType::Misc:
            case RE::FormType::Book:
            case RE::FormType::Ingredient:
            case RE::FormType::AlchemyItem:
            case RE::FormType::KeyMaster:
            case RE::FormType::Ammo:
            case RE::FormType::Scroll:
            case RE::FormType::SoulGem:
                break;
            default:
                return RE::BSContainer::ForEachResult::kContinue;
        }
        const auto p = ref->GetPosition();
        const float dx = p.x - origin.x, dy = p.y - origin.y;
        const float d = std::hypot(dx, dy);
        const float cosA = d > 1.0f ? (dx * fx + dy * fy) / d : 1.0f;
        if (d > kReach || std::fabs(p.z - origin.z) > kMaxDz || !(cosA > kMinCos || d < kNear)) {
            return RE::BSContainer::ForEachResult::kContinue;
        }
        found.push_back({d * (2.0f - cosA), d, ref});
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.score < b.score; });

    // Line of sight: a ray from the player's chest to the thing must reach it (or hit the thing itself).
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    RE::TESObjectREFR* best = nullptr;
    float bestDist = 0.0f;
    int checked = 0;
    for (const auto& c : found) {
        if (++checked > 6) {
            break;
        }
        if (world && !evgtraversal::IsSelector(c.ref)) {  // an EVG selector sits on the ledge it climbs: no sight test
            const auto p = c.ref->GetPosition();
            const auto bmin = c.ref->GetBoundMin(), bmax = c.ref->GetBoundMax();
            const float midZ = c.ref->IsActor() ? p.z + 100.0f : p.z + 0.5f * (bmin.z + bmax.z) * c.ref->GetScale();
            RE::TESObjectREFR* hit = nullptr;
            const float f =
                CastIgnoringActors(world, filter, {origin.x, origin.y, origin.z + 100.0f}, {p.x, p.y, midZ}, &hit);
            if (f <= 0.9f && hit != c.ref) {
                continue;  // something else is in the way
            }
        }
        best = c.ref;
        bestDist = c.dist;
        break;
    }
    if (outDist) {
        *outDist = bestDist;
    }
    return best;
}

// What pressing the button will do, in Skyrim's words ("Talk", "Open", "Take", "Steal"...).
std::string ActionText(RE::TESObjectREFR* ref) {
    const auto type = ref->GetBaseObject()->GetFormType();
    std::string verb;
    switch (type) {
        case RE::FormType::NPC:
            verb = ref->IsDead() ? "Search" : "Talk";
            break;
        case RE::FormType::Door:
            verb = "Open";
            break;
        case RE::FormType::Container:
            verb = "Search";
            break;
        case RE::FormType::Activator:
            verb = "Activate";
            break;
        case RE::FormType::Flora:
        case RE::FormType::Tree:
            verb = "Harvest";
            break;
        case RE::FormType::Book:
            verb = "Read";
            break;
        case RE::FormType::Furniture:
            verb = "Use";
            break;
        default:
            verb = "Take";
            break;
    }
    if (ref->IsCrimeToActivate()) {
        verb = (type == RE::FormType::Door || type == RE::FormType::NPC) ? verb + " (crime)" : "Steal";
    }
    const char* name = ref->GetDisplayFullName();
    return std::format("A: {} - {}", verb, name && *name ? name : RE::FormTypeToString(type));
}

extern bool g_linkChild;  // below: OoT Link is a child (the child model)

// Activate it, as if the player pressed Activate in Skyrim. Used when OoT's action button has nothing to do.
void ActivateInFront(RE::PlayerCharacter* player) {
    float dist = 0.0f;
    RE::TESObjectREFR* best = FindInFront(player, &dist);
    if (!best) {
        spdlog::info("activate: nothing to use in front of the player");
        return;
    }
    // young Link doesn't ride (user, 2026-11-29: "stops child link from ... riding horses in skyrim"; OoT's child
    // can't ride Epona either)
    if (g_linkChild && best->IsHorse()) {
        RE::SendHUDMessage::ShowHUDMessage("Young Link is too small to ride a horse.", nullptr, false);
        spdlog::info("activate: {:08X} is a horse - young Link doesn't ride", best->GetFormID());
        return;
    }
    // doors / chests: Link's own clip, opened at the push; items, containers, corpses: through Animated Interactions'
    // Activate hook when it is installed (animated_interactions.inl)
    if (animint::OnActivate(player, best)) {
        return;
    }
    const std::string what = ActionText(best);
    const bool ok = best->ActivateRef(player, 0, nullptr, 1, false);
    spdlog::info("activate: {} {:08X} [{}] at {:.0f} units -> {}", RE::FormTypeToString(best->GetBaseObject()->GetFormType()),
                 best->GetFormID(), what, dist, ok ? "ok" : "refused");
}

// A Skyrim action (e.g. ActionRightAttack, form 0x13005 in Skyrim.esm) run through the engine's own action
// processor, as if the player had pressed the button: animation, stamina, hit detection and damage are Skyrim's (and
// Precision's, when installed). One action-data object is made once and reused (it comes from the game's heap).
bool PerformAction(RE::Actor* actor, RE::FormID actionID) {
    static RE::TESActionData* data = RE::TESActionData::Create();
    auto* action = RE::TESForm::LookupByID<RE::BGSAction>(actionID);
    if (!data || !action || !actor) {
        return false;
    }
    data->source = RE::NiPointer<RE::TESObjectREFR>(actor);
    data->target.reset();
    data->action = action;
    return data->Process();
}

constexpr RE::FormID kActionRightAttack = 0x13005;
// User, 2026-11-26: "jump attacks doing double damage" (OoT's jump slash does twice a slash's damage). OoT's jump
// attack starts a Skyrim power attack (Skyrim.esm AACT ActionRightPowerAttack): double damage and a stagger through
// Skyrim's own systems; refused (no stamina...) it falls back to the normal attack.
constexpr RE::FormID kActionRightPowerAttack = 0x13383;
bool g_attackPower = false;  // the pending attack is OoT's jump attack
constexpr RE::FormID kActionRightRelease = 0x13454;  // Skyrim.esm AACT ActionRightRelease (a bow's shot)

// Swing state (follow mode): a press of OoT's sword button draws the Skyrim weapon if needed, then attacks once it's out.
bool IsSkyrimSeated(RE::PlayerCharacter* player);  // defined with follow mode below
bool g_attackPending = false;
bool g_drawRequested = false;
std::chrono::steady_clock::time_point g_attackQueued{}, g_lastSwing{};
long long g_skyrimAttackNs = 0, g_ootHitboxNs = 0;  // timing log: Skyrim attack started / OoT's hitbox went live

// The player's animation events: "HitFrame" is where Skyrim's swing lands (its hit), measured for the timing log.
class AttackAnimSink : public RE::BSTEventSink<RE::BSAnimationGraphEvent> {
public:
    static AttackAnimSink* Get() {
        static AttackAnimSink instance;
        return &instance;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_event,
                                          RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override {
        if (a_event && a_event->tag.c_str()) {
            const std::string_view tag(a_event->tag.c_str());
            auto is = [&](std::string_view want) {
                return tag.size() == want.size() &&
                       std::equal(tag.begin(), tag.end(), want.begin(), [](char a, char b) {
                           return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                       });
            };
            if (tag == "HitFrame") {
                g_skyrimHitFrameNs = NowNs();
            } else if (is("BowDrawn")) {
                g_bowDrawnNs = NowNs();
            } else if (is("arrowRelease")) {
                g_arrowReleaseNs = NowNs();
            } else if (is("staggerStart")) {
                g_playerStaggerNs = NowNs();
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// OoT's sword hitbox just went live (GuestState::hitSeq): hostile actors OoT's swing reaches take the hit now, via
// Actor::DoDamage plus a stagger, so the damage lands on the frame OoT's sword does (user, 2026-11-26: "attack damage
// still not lining up with the animation" - Skyrim's own attack, started on the hidden body, hit 30-740 ms after the
// button against OoT's hitbox at 113-312 ms, and was often refused). A slash or jump attack reaches swordArcDeg in
// front, a spin attack all around (user, 2026-11-24: "the spin attack doesnt hit in multiple directions"). The jump
// attack does double damage (user, 2026-11-26: "jump attacks doing double damage"), the spin 1.5x. Friendly and
// neutral actors are left to Skyrim's own attack (crime, aggression), which UpdateSwingAttacks starts only when one is
// in reach (SwingReachesNeutral).
// History: 02:10 build hit hostile-only with no Skyrim attack at all; the user's target was a neutral guard ("now the
// attacks dont work at all"), hence the Skyrim attack for neutral actors.
struct SwingScan {
    std::vector<std::pair<RE::Actor*, float>> hostile;  // actor, distance
    std::vector<std::pair<RE::Actor*, float>> neutrals;
    std::vector<RE::Actor*> outer;  // the Great Spin: beyond the blade's own SpinReach, reached by its magic only
    int neutral = 0;
    std::string skipped, nearest;
};

SwingScan ScanSwing(RE::PlayerCharacter* player, std::uint8_t kind) {
    SwingScan out;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists || !player) {
        return out;
    }
    const bool spin = kind == ootbridge::guest_action::kSpin;
    const float reach = spin ? greatspin::SpinReach() : g_settings.swordReach;
    const float cosFront = std::cos(0.5f * g_settings.swordArcDeg * ootmap::kPi / 180.0f);
    const auto pp = player->GetPosition();
    const float heading = player->GetAngleZ();
    const float fx = std::sin(heading), fy = std::cos(heading);
    float nearestDist = 1e9f;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* actor = ptr.get();
        if (!actor || actor == player || actor->IsDead() || actor->IsDisabled() || !actor->Is3DLoaded()) {
            continue;
        }
        const auto ap = actor->GetPosition();
        const float dx = ap.x - pp.x, dy = ap.y - pp.y, dist = std::hypot(dx, dy);
        if (dist < nearestDist) {
            nearestDist = dist;
            out.nearest = std::format("{} at {:.0f} u", actor->GetName(), dist);
        }
        if (std::abs(ap.z - pp.z) > 160.0f) {
            continue;
        }
        const auto bmin = actor->GetBoundMin(), bmax = actor->GetBoundMax();
        const float r = std::clamp(0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y) * actor->GetScale(), 15.0f, 80.0f);
        if (dist - r > reach) {
            continue;
        }
        const float facing = dist > 1.0f ? (dx * fx + dy * fy) / dist : 1.0f;
        if (!spin && facing < cosFront) {
            continue;
        }
        if (spin && dist - r > g_settings.spinReach) {
            out.outer.push_back(actor);
        }
        if (actor->IsPlayerTeammate()) {
            if (out.skipped.size() < 120) out.skipped += std::format("{}{} (teammate)", out.skipped.empty() ? "" : ", ", actor->GetName());
            continue;
        }
        if (!actor->IsHostileToActor(player)) {
            ++out.neutral;
            out.neutrals.emplace_back(actor, dist);
            continue;
        }
        out.hostile.emplace_back(actor, dist);
    }
    return out;
}

// Skyrim's own melee hit of one actor on another (user, 2026-11-26: "you need to fix hitting them first" and "fix it
// so enchantments and poison work"). In SkyrimSE 1.7.104 this is ID 38627: it builds the HitData (HitData::Ctor 43995,
// HitData::Populate 44001: weapon, perks, sneak, power attack, block) and hands it to ProcessHit (ID 38586, the call at
// +0x4A8), the path a real swing's hit takes - damage, enchantment, poison, crime/assault, blood, sounds, skill XP.
// Arguments (from the code): attacker, target, an optional pointer (non-null takes another HitData::Populate; null for
// a melee swing), left hand. Checked against the bytes at startup; any mismatch (another game version) turns it off
// and the old DoDamage + Skyrim-attack way is used instead.
using MeleeHitFn = void (*)(RE::Actor* attacker, RE::Actor* target, void* unk, bool leftHand);
MeleeHitFn EngineMeleeHit() {
    static int state = 0;  // 0 not checked, 1 ok, -1 off
    static MeleeHitFn fn = nullptr;
    if (state != 0) return fn;
    state = -1;
    if (!REL::Module::IsAE()) {
        spdlog::info("swing: engine melee hit: only known for AE builds; DoDamage fallback");
        return nullptr;
    }
    const std::uintptr_t hit = REL::ID(38627).address(), processHit = REL::ID(38586).address();
    const auto* b = reinterpret_cast<const std::uint8_t*>(hit);
    const auto* call = b + 0x4A8;
    const bool prologue = b[0] == 0x48 && b[1] == 0x85 && b[2] == 0xD2 && b[3] == 0x0F && b[4] == 0x84;  // test rdx,rdx; je
    std::int32_t rel = 0;
    std::memcpy(&rel, call + 1, 4);
    const bool callsProcessHit = call[0] == 0xE8 && reinterpret_cast<std::uintptr_t>(call + 5) + rel == processHit;
    if (!prologue || !callsProcessHit) {
        spdlog::warn("swing: engine melee hit at {:#x} does not look as expected (prologue {}, ProcessHit call {}); "
                     "DoDamage fallback", hit - REL::Module::get().base(), prologue, callsProcessHit);
        return nullptr;
    }
    fn = reinterpret_cast<MeleeHitFn>(hit);
    state = 1;
    spdlog::info("swing: engine melee hit found at {:#x} (OoT's swings hit through Skyrim's own hit code)",
                 hit - REL::Module::get().base());
    return fn;
}

// A neutral (not hostile, not a teammate) actor is within OoT's swing and the engine hit is not available: Skyrim's
// own attack has to do that hit.
bool SwingReachesNeutral(RE::PlayerCharacter* player, std::uint8_t kind) {
    return !EngineMeleeHit() && ScanSwing(player, kind).neutral > 0;
}

// What a hit lands (2026-11-30, the blade hitbox): kAll - the old reach cone (blade and the Great Spin's magic at once);
// kBlade - the blade touched these bodies (Skyrim's hit, no magic); kMagic - the Great Spin's magic ring only.
enum class SwordHitPart { kAll, kBlade, kMagic };
void OoTSwordHitScan(RE::PlayerCharacter* player, std::uint8_t kind, const SwingScan& scan, SwordHitPart part,
                     const char* how);
namespace bladehit {
bool Begin(RE::PlayerCharacter* player, std::uint8_t kind);  // src/blade_hit.inl: false = no blade to sweep
}

void OoTSwordHit(RE::PlayerCharacter* player, std::uint8_t kind) {
    // the blade hits as it touches bodies (bladehit::Tick), the Great Spin's magic as the blade drawn out to
    // GreatSpinReach sweeps over them (2026-11-30: "the damage area should be wherever the sword is at the time")
    if (bladehit::Begin(player, kind)) return;
    OoTSwordHitScan(player, kind, ScanSwing(player, kind), SwordHitPart::kAll, "hitbox live (reach)");
}

void OoTSwordHitScan(RE::PlayerCharacter* player, std::uint8_t kind, const SwingScan& scan, SwordHitPart part,
                     const char* how) {
    const bool spin = kind == ootbridge::guest_action::kSpin, jump = kind == ootbridge::guest_action::kJump;
    float damage = 4.0f;  // fists
    float baseDamage = 0.0f;
    RE::ActorValue skill = RE::ActorValue::kOneHanded;
    RE::TESObjectWEAP* weap = nullptr;
    auto* avo = player->AsActorValueOwner();
    if (auto* form = player->GetEquippedObject(false); form && form->Is(RE::FormType::Weapon)) {
        weap = form->As<RE::TESObjectWEAP>();
        const bool twoHanded = weap->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandSword ||
                               weap->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe;
        skill = twoHanded ? RE::ActorValue::kTwoHanded : RE::ActorValue::kOneHanded;
        const float level = avo ? avo->GetActorValue(skill) : 15.0f;
        baseDamage = std::max(1.0f, static_cast<float>(weap->GetAttackDamage()));
        damage = baseDamage * (1.0f + level / 200.0f);
    } else if (avo) {
        damage = std::max(1.0f, avo->GetActorValue(RE::ActorValue::kUnarmedDamage));
    }
    // The Great Spin (src/great_spin.inl; user, 2026-11-29: "can you make the extra damage and radius from great spin
    // do magic damage in skyrim"): within SpinReach the blade hits as a plain spin, and everything the Great Spin adds
    // on top (GreatSpinDamage - 1.5 x a slash) is magic damage - a spell cast on the target, so Magic Resistance and
    // Spell Absorption count; actors in the wider ring (SpinReach .. GreatSpinReach) take that magic damage only.
    // The blade hitbox (blade_hit.inl) lands the blade's hit (kBlade) and the magic ring (kMagic) apart.
    const bool great = spin && greatspin::Active() && part != SwordHitPart::kBlade;
    const float magic = great ? damage * greatspin::MagicMult() : 0.0f;
    auto isOuter = [&](RE::Actor* a) {
        if (part == SwordHitPart::kMagic) return true;  // the magic only: no blade hit
        return great && std::find(scan.outer.begin(), scan.outer.end(), a) != scan.outer.end();
    };
    const float spinMult = 1.5f;
    if (spin) {
        damage *= spinMult;  // OoT's spin attack hits harder than a slash
    } else if (jump) {
        damage *= 2.0f;  // and the jump attack twice as hard
    }
    std::string names;
    const auto pp = player->GetPosition();
    if (auto hitFn = EngineMeleeHit()) {
        // Skyrim's own hit on everyone in reach (hostile or not: a neutral one is assaulted, as by a Skyrim swing);
        // OoT's harder swings add the rest of their damage on top (jump x2, spin x1.5)
        auto targets = scan.hostile;
        targets.insert(targets.end(), scan.neutrals.begin(), scan.neutrals.end());
        // damage already holds the mult; Skyrim's own hit is about one slash, the rest comes on top
        const float extra = jump ? damage * 0.5f : spin ? damage * (1.0f - 1.0f / spinMult) : 0.0f;
        int outerHits = 0;
        for (auto [actor, dist] : targets) {
            const bool outer = isOuter(actor);
            if (!outer) {
                hitFn(player, actor, nullptr, false);
                if (extra > 0.0f && !actor->IsDead()) {
                    actor->DoDamage(extra, player, false);
                }
            } else {
                ++outerHits;
            }
            if (magic > 0.0f && !actor->IsDead()) {
                greatspin::MagicHit(player, actor, magic);
            }
            if (jump || spin) {
                actor->SetGraphVariableFloat("staggerMagnitude", spin ? greatspin::Stagger(0.5f) : 0.5f);
                actor->NotifyAnimationGraph("staggerStart");
            }
            if (names.size() < 120) {
                names += std::format("{}{} ({:.0f} u)", names.empty() ? "" : ", ", actor->GetName(), dist);
            }
        }
        static constexpr const char* kKindsE[] = {"attack", "slash", "stab", "spin attack", "jump attack"};
        spdlog::info("swing: OoT {} {} -> Skyrim hit on {}{}{}{}{}; nearest actor {}",
                     great ? "GREAT SPIN" : kKindsE[kind < 5 ? kind : 0], how,
                     targets.size() - outerHits,
                     (extra > 0.0f ? std::format(" (+{:.1f})", extra) : std::string()) +
                         (great ? std::format(", {:.1f} magic on {} ({} by the magic only)", magic, targets.size(),
                                              outerHits)
                                : std::string()),
                     targets.empty() ? "" : ": ", names, scan.skipped.empty() ? "" : "; in reach, not hit: " + scan.skipped,
                     scan.nearest.empty() ? "none" : scan.nearest);
        return;
    }
    for (auto [actor, dist] : scan.hostile) {
        if (!isOuter(actor)) actor->DoDamage(damage, player, false);
        if (magic > 0.0f && !actor->IsDead()) greatspin::MagicHit(player, actor, magic);
        actor->SetGraphVariableFloat("staggerMagnitude", spin ? greatspin::Stagger(0.5f) : jump ? 0.5f : 0.25f);
        actor->NotifyAnimationGraph("staggerStart");
        // Skyrim's hit look and sound (blood, the weapon's impact) where the blade meets the body
        if (weap && weap->impactDataSet && !isOuter(actor)) {
            if (auto* impacts = RE::BGSImpactManager::GetSingleton()) {
                auto dir = actor->GetPosition() - pp;
                dir.z = 0.0f;
                if (dir.Unitize() > 0.0f) {
                    impacts->PlayImpactEffect(actor, weap->impactDataSet, "NPC Spine2 [Spn2]", dir, 128.0f, false, false);
                }
            }
        }
        if (names.size() < 120) {
            names += std::format("{}{} ({:.0f} u)", names.empty() ? "" : ", ", actor->GetName(), dist);
        }
    }
    if (!scan.hostile.empty() && baseDamage > 0.0f && part != SwordHitPart::kMagic) {
        player->AddSkillExperience(skill, baseDamage);  // as a Skyrim weapon hit would (its base damage)
    }
    static constexpr const char* kKinds[] = {"attack", "slash", "stab", "spin attack", "jump attack"};
    spdlog::info("swing: OoT {} {} -> {} hit for {:.1f}{}{}{}{}; nearest actor {}",
                 great ? "GREAT SPIN" : kKinds[kind < 5 ? kind : 0], how,
                 scan.hostile.size(), damage,
                 great ? std::format(" + {:.1f} magic ({} beyond the blade)", magic, scan.outer.size()) +
                             (scan.hostile.empty() ? "" : ": ")
                       : std::string(scan.hostile.empty() ? "" : ": "),
                 names,
                 scan.skipped.empty() ? "" : "; in reach, not hit: ", scan.skipped,
                 scan.nearest.empty() ? "none" : scan.nearest);
}

// ootSword: OoT Link's sword measured by the reader (1 out, 0 away, -1 unknown). Known, the Skyrim weapon is drawn
// and sheathed with it (2026-11-23, user: sheathed in OoT, the Skyrim weapons "stay floating in his hands").
// ootHits: the reader watches OoT's attacks (actionSeq/hitSeq valid). Then each OoT attack starts a Skyrim attack
// when OoT's swing starts (actionSeq; OoT swings ~150 ms after the button, and the old press-triggered attack hit
// before Link swung), and a spin attack's hitbox also hits all around (OoTSwordHit). Otherwise a press of the sword
// button still makes a Skyrim attack.
void PlayLinkVoice(const char* event);       // src/link_voices.inl
bool g_pressScheduled = false;               // a Skyrim attack waits for AttackDelayMs after the button
std::chrono::steady_clock::time_point g_pressAt{}, g_pressCreditTime{};
int g_pressCredits = 0;                      // button-started Skyrim attacks not yet matched to an OoT swing

void UpdateSwingAttacks(RE::PlayerCharacter* player, bool ootHasPad, bool ootInEvent, int ootSword, bool ootHits,
                        std::uint8_t action, std::uint8_t actionSeq, std::uint8_t hitSeq, std::uint8_t actionFlags) {
    const int presses = g_attackPresses.exchange(0);
    static bool hitSeqKnown = false;
    static std::uint8_t lastHitSeq = 0, lastActionSeq = 0;
    if (!g_settings.swingAttacks || !player) {
        hitSeqKnown = false;
        return;
    }
    auto* state = player->AsActorState();
    if (!state) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto ws = state->GetWeaponState();
    const bool canAct = ootHasPad && !ootInEvent && !IsSkyrimSeated(player) && !swim::Active();  // no swings while swimming
    itemtools::NoteOoTSword(ootSword);
    if (!ootHits) {
        hitSeqKnown = false;
    } else if (!hitSeqKnown) {
        hitSeqKnown = true;
        lastHitSeq = hitSeq;
        lastActionSeq = actionSeq;
    } else {
        if (actionSeq != lastActionSeq) {
            lastActionSeq = actionSeq;
            // a charged spin may become the Great Spin (perk, magic: src/great_spin.inl) before its hit lands below
            const bool swordSwing = canAct && !itemtools::OwnsSwing() && !itemtools::BowBusy();
            greatspin::OnSwingStart(player, swordSwing ? action : 0, actionFlags);
            if (canAct && itemtools::OwnsSwing()) {
                // a tool's animation (hammer swing, bomb lift or throw), not the sword: no slash shout, no attack
                spdlog::info("swing: OoT swing is a tool's (no sword attack)");
                itemtools::OnOoTSwing();
            } else if (canAct && !itemtools::BowBusy()) {
                static constexpr const char* kKinds[] = {"attack", "slash", "stab", "spin attack", "jump attack"};
                if (g_linkChild) itemtools::PutChildToolsAway("an OoT sword swing");
                itemtools::OnBigSwing(action == ootbridge::guest_action::kSpin ? 1 : action == ootbridge::guest_action::kJump ? 2 : 0);
                // Link's shout as OoT's swing starts; every third slash of a quick combo is the big one
                static int combo = 0;
                static std::chrono::steady_clock::time_point lastSlash{};
                if (action == ootbridge::guest_action::kSpin) {
                    PlayLinkVoice("spin");
                } else if (action == ootbridge::guest_action::kJump) {
                    PlayLinkVoice("jump");
                } else {
                    combo = now - lastSlash < std::chrono::milliseconds(900) ? combo + 1 : 1;
                    lastSlash = now;
                    PlayLinkVoice(combo % 3 == 0 ? "slash_big" : "slash");
                }
                if (g_pressCredits > 0 && now - g_pressCreditTime < std::chrono::milliseconds(600)) {
                    --g_pressCredits;  // its Skyrim attack was already started from the button press
                    spdlog::info("swing: OoT {} starts (Skyrim attack started from the button)", kKinds[action < 5 ? action : 0]);
                } else if (!SwingReachesNeutral(player, action)) {
                    // hostile actors take OoT's hit when its hitbox goes live (OoTSwordHit); nobody else in reach
                    spdlog::info("swing: OoT {} starts (hits on OoT's hitbox)", kKinds[action < 5 ? action : 0]);
                    g_lastSwing = now;
                } else {
                    spdlog::info("swing: OoT {} starts -> Skyrim {}attack", kKinds[action < 5 ? action : 0],
                                 action == ootbridge::guest_action::kJump ? "power " : "");
                    g_attackPending = true;
                    g_attackPower = action == ootbridge::guest_action::kJump;
                    g_attackQueued = now;
                    g_lastSwing = now;
                }
            }
        }
        if (hitSeq != lastHitSeq) {
            lastHitSeq = hitSeq;
            g_ootHitboxNs = NowNs();
            if (canAct && !itemtools::BowBusy()) ootgrass::OnHitbox(action);  // grass in reach is cut (2026-11-29)
            if (canAct && !itemtools::BowBusy()) ootsmash::OnHitbox(action);  // pots, barrels... break (2026-11-29)
            if (canAct && !itemtools::BowBusy()) oifhits::OnHitbox(action);  // other objects take a hit: OIF (2026-12-01)
            if (canAct && itemtools::OwnsSwing()) {
                itemtools::OnOoTHitbox();
            } else if (canAct && !itemtools::BowBusy()) {
                OoTSwordHit(player, action);
            }
        }
    }
    if (presses > 0 && ootHasPad && !ootInEvent) itemtools::OnStickButton();  // (only with the Deku Stick out)
    if (presses > 0 && !ootHits && ootHasPad && !ootInEvent && !IsSkyrimSeated(player) && !itemtools::OwnsSwing()) {
        PlayLinkVoice("slash");  // OoT's swings unknown: the button is all there is
        g_attackPending = true;
        g_attackPower = false;
        g_attackQueued = now;
        g_lastSwing = now;
    }
    // OoT's swings known: start Skyrim's attack AttackDelayMs after the button, so its hit frame lands while OoT's
    // hitbox is live; the OoT swing that follows (actionSeq) is then matched to it instead of starting another.
    if (now - g_pressCreditTime > std::chrono::milliseconds(600)) {
        g_pressCredits = 0;  // a press OoT never swung for (rolling, shield up...)
    }
    if (presses > 0 && ootHits && canAct && g_settings.attackDelayMs >= 0.0f && !g_pressScheduled &&
        !itemtools::OwnsSwing()) {
        g_pressScheduled = true;
        g_pressAt = now + std::chrono::microseconds(static_cast<long long>(g_settings.attackDelayMs * 1000.0f));
        ++g_pressCredits;
        g_pressCreditTime = now;
    }
    if (g_pressScheduled && now >= g_pressAt) {
        g_pressScheduled = false;
        g_attackPending = true;
        g_attackPower = false;
        g_attackQueued = now;
        g_lastSwing = now;
        spdlog::info("swing: OoT sword button -> Skyrim attack ({:.0f} ms after the press)",
                     (NowNs() - g_attackPressNs.load()) / 1e6);
    }
    // The faster swing is held by HoldAttackSpeed (every tick while a melee weapon is out in follow mode).
    // Timing log, once per press: button -> Skyrim attack start / Skyrim hit frame / OoT hitbox live.
    {
        static long long loggedPress = 0;
        const long long press = g_attackPressNs.load(), nowNs = NowNs(), hitFrame = g_skyrimHitFrameNs.load();
        const bool bothIn = hitFrame > press && g_ootHitboxNs > press;
        if (press != 0 && press != loggedPress && (bothIn || nowNs - press > 1500000000LL)) {
            loggedPress = press;
            auto ms = [&](long long t) { return t > press ? std::format("{:.0f} ms", (t - press) / 1e6) : std::string("-"); };
            spdlog::info("swing timing (after the button): Skyrim attack started {}, Skyrim hit frame {}, OoT hitbox "
                         "live {}; AttackDelayMs {}, AttackSpeed {}", ms(g_skyrimAttackNs), ms(hitFrame),
                         ms(g_ootHitboxNs), g_settings.attackDelayMs, g_settings.attackSpeed);
        }
    }
    static std::chrono::steady_clock::time_point firstTry{};
    static bool trying = false;
    if (!g_attackPending) g_attackPower = false;  // dropped or done: the next attack is a normal one
    if (!g_attackPending || ws != RE::WEAPON_STATE::kDrawn) {
        trying = false;
    }
    if (g_attackPending && itemtools::BlocksSwing()) {
        // the bow is in hand (it goes back on this press, src/item_tools.inl) or the melee weapon is coming back
        if (now - g_attackQueued > std::chrono::seconds(3)) {
            spdlog::info("swing: the bow never made way for the weapon; attack dropped");
            g_attackPending = false;
            g_drawRequested = false;
        }
    } else if (g_attackPending) {
        if (ws == RE::WEAPON_STATE::kDrawn) {
            // Refused while Skyrim's previous swing still plays (2026-11-25 log: 39 of 81 OoT slashes refused - OoT
            // chains slashes faster than Skyrim's attack animation): keep trying each frame until Skyrim's combo
            // window opens, for up to 0.4 s, so a quick OoT combo becomes a Skyrim combo instead of lost swings.
            if (!trying) {
                trying = true;
                firstTry = now;  // counted from the first try, not the queue time (a draw may come first)
            }
            // the speed must be in the graph before the attack starts: the clip takes it as it begins
            float speedBefore = 0.0f;
            player->GetGraphVariableFloat("weaponSpeedMult", speedBefore);
            if (g_settings.attackSpeed > 1.0f) player->SetGraphVariableFloat("weaponSpeedMult", g_settings.attackSpeed);
            bool ok = false, power = false;
            if (g_attackPower) {
                ok = power = PerformAction(player, kActionRightPowerAttack);
            }
            if (!ok) ok = PerformAction(player, kActionRightAttack);
            if (ok) {
                g_skyrimAttackNs = NowNs();
                if (g_settings.attackSpeed > 1.0f) player->SetGraphVariableFloat("weaponSpeedMult", g_settings.attackSpeed);
            }
            const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(now - firstTry).count();
            if (ok || waited > 400) {
                trying = false;
                spdlog::info("swing: Skyrim right {}attack: {} (after {} ms, weaponSpeedMult was {:.2f}){}",
                             power ? "power " : "", ok ? "done" : "refused", waited, speedBefore,
                             g_attackPower && !power && ok ? " - power attack refused, normal attack instead" : "");
                g_attackPower = false;
                g_attackPending = false;
                g_drawRequested = false;
            }
        } else if (!g_drawRequested && (ws == RE::WEAPON_STATE::kSheathed || ws == RE::WEAPON_STATE::kWantToSheathe ||
                                        ws == RE::WEAPON_STATE::kSheathing)) {
            player->DrawWeaponMagicHands(true);
            g_drawRequested = true;
            spdlog::info("swing: drawing the weapon first");
        } else if (now - g_attackQueued > std::chrono::seconds(3)) {
            spdlog::info("swing: weapon never came out (state {}); attack dropped", static_cast<int>(ws));
            g_attackPending = false;
            g_drawRequested = false;
        }
    }
    static std::chrono::steady_clock::time_point mismatchSince{}, lastSync{};
    if (ootSword < 0 && g_linkChild) {  // (2026-11-30) young Link's sword state not arriving at all
        static std::chrono::steady_clock::time_point said{};
        if (now - said > std::chrono::seconds(10)) {
            said = now;
            spdlog::info("swing: young Link's sword state unknown (action flags 0x{:02X}, status 0x{:X})", actionFlags,
                         g_guest.status);
        }
    }
    if (ootSword >= 0) {
        const bool skyrimOut = ws == RE::WEAPON_STATE::kDrawn || ws == RE::WEAPON_STATE::kWantToDraw ||
                               ws == RE::WEAPON_STATE::kDrawing;
        const bool settled = ws == RE::WEAPON_STATE::kDrawn || ws == RE::WEAPON_STATE::kSheathed;
        const bool mismatch = (ootSword == 1) != skyrimOut && settled && !g_attackPending && ootHasPad && !ootInEvent &&
                              !IsSkyrimSeated(player) && !itemtools::BlocksSwing() &&  // Link holds OoT's bow, not his sword
                              !itemtools::GuardNoSword();  // LT's shield only: Skyrim's weapon is out for the block alone
        {  // 2026-11-30 ("young link is still not drawing weapons when attacking"): which condition holds the draw back
            static std::chrono::steady_clock::time_point outSince{}, said{};
            if (ootSword == 1 && !skyrimOut) {
                if (outSince.time_since_epoch().count() == 0) outSince = now;
                if (now - outSince > std::chrono::seconds(1) && now - said > std::chrono::seconds(5)) {
                    said = now;
                    auto* eq = player->GetEquippedObject(false);
                    spdlog::info("swing: OoT's sword out, Skyrim's not drawn for 1 s: weapon state {}, attack pending {}, "
                                 "OoT has pad {}, event {}, seated {}, bow/restore busy {}, right hand {}, child {}",
                                 static_cast<int>(ws), g_attackPending, ootHasPad, ootInEvent, IsSkyrimSeated(player),
                                 itemtools::BlocksSwing(), eq ? eq->GetName() : "empty", g_linkChild);
                }
            } else {
                outSince = {};
            }
        }
        if (!mismatch) {
            mismatchSince = {};
        } else if (mismatchSince.time_since_epoch().count() == 0) {
            mismatchSince = now;
        } else if (now - mismatchSince > std::chrono::milliseconds(100) && now - lastSync > std::chrono::milliseconds(700)) {
            player->DrawWeaponMagicHands(ootSword == 1);
            lastSync = now;
            mismatchSince = {};
            spdlog::info("swing: OoT Link {} his sword -> Skyrim weapon {}", ootSword == 1 ? "has out" : "put away",
                         ootSword == 1 ? "drawn" : "sheathed");
        }
        return;  // OoT decides; no timer
    }
    if (ws == RE::WEAPON_STATE::kDrawn && !g_attackPending && g_settings.autoSheatheSeconds > 0.0f && ootHasPad &&
        !itemtools::BowBusy() &&
        g_lastSwing.time_since_epoch().count() != 0 &&
        now - g_lastSwing > std::chrono::duration<float>(g_settings.autoSheatheSeconds) && !player->IsInCombat()) {
        player->DrawWeaponMagicHands(false);
        g_lastSwing = {};
        spdlog::info("swing: no swing for {:.0f} s, weapon sheathed", g_settings.autoSheatheSeconds);
    }
}

// Skyrim's own activate prompt (name, button, "Talk"/"Open"/"Take") is drawn for the crosshair target, which
// while playing in OoT points wherever the camera looks. Tell the HUD our target instead, the same way the engine
// does: an HUDData message of type kSetCrosshairTarget to the HUD menu (CommonLib's SetHUDMode uses this route).
void SendCrosshairPrompt(RE::TESObjectREFR* ref) {
    auto* queue = RE::UIMessageQueue::GetSingleton();
    auto* strings = RE::InterfaceStrings::GetSingleton();
    if (!queue || !strings) {
        return;
    }
    if (auto* data = static_cast<RE::HUDData*>(queue->CreateUIMessageData(strings->hudData))) {
        data->type = RE::HUD_MESSAGE_TYPE::kSetCrosshairTarget;
        data->crosshairRef = ref ? ref->GetHandle() : RE::ObjectRefHandle{};
        data->show = ref != nullptr;
        // The rollover text ("Open\nWooden Door", "Steal" in red...) comes from the object, as when the engine
        // sends this message. The message data is reused, so always overwrite it (it showed "InventoryMode").
        RE::BSString text;
        if (ref) {
            if (auto* base = ref->GetBaseObject()) {
                base->GetActivateText(ref, text);
            }
        }
        data->text = text.c_str() ? text.c_str() : "";
        queue->AddMessage(RE::HUDMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kUpdate, data);
    }
}

RE::FormID g_promptRef = 0;

void UpdatePrompt(RE::PlayerCharacter* player, const ootbridge::GuestState& guest) {
    // User, 2026-11-26: "getting hud prompts for objects that were far off" - Skyrim's camera crosshair picked far
    // things and its prompt showed until the next 4 Hz re-send. Now ours is also re-sent the frame Skyrim's pick changes.
    static RE::ObjectRefHandle lastPick{};
    bool pickChanged = false;
    if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
        const auto now = pick->GetActiveTarget();
        pickChanged = now != lastPick;
        lastPick = now;
    }
    if (!g_quarterTick && !pickChanged) {  // ~4 times a second; re-sent so Skyrim's own crosshair updates don't win
        return;
    }
    if (!g_quarterTick) {  // only Skyrim's pick moved: put ours back over it, same target
        auto* ref = g_promptRef ? RE::TESForm::LookupByID<RE::TESObjectREFR>(g_promptRef) : nullptr;
        SendCrosshairPrompt(g_settings.ootHud ? nullptr : ref);
        return;
    }
    RE::TESObjectREFR* ref = nullptr;
    if ((guest.status & ootbridge::guest_status::kPromptEmpty) && !(guest.status & ootbridge::guest_status::kInEvent)) {
        ref = FindInFront(player);
    }
    const RE::FormID id = ref ? ref->GetFormID() : 0;
    if (id != g_promptRef) {
        g_promptRef = id;
        spdlog::info("prompt: {}", ref ? ActionText(ref) : std::string("none"));
    }
    // Re-sent ~4 Hz either way: with nothing in front, Skyrim's own crosshair would otherwise show a prompt for
    // whatever the camera looks at, which the action button would not use. With the OoT HUD on, its A prompt names the
    // target (src/oot_hud.inl) and Skyrim's stays empty (user, 2026-11-29: "the skyrim prompt still shows up as well,
    // you should remove that and add text to your own prompt").
    SendCrosshairPrompt(g_settings.ootHud ? nullptr : ref);
}

void ClearPrompt() {
    if (g_promptRef) {
        g_promptRef = 0;
        SendCrosshairPrompt(nullptr);
    }
}

// Make Skyrim animate the follow (experiment; F8 cycles the mode). Runs every tick while following.
void ApplyAnim(RE::PlayerCharacter* player) {
    const float speedUnits = g_linkSpeed * g_settings.scale;  // Skyrim units per second
    if (g_animMode == 1) {
        player->SetGraphVariableFloat("Speed", speedUnits);
        player->SetGraphVariableFloat("SpeedSampled", speedUnits);
        player->SetGraphVariableFloat("Direction", 0.0f);
    } else if (g_animMode >= 2) {
        float mag = std::clamp(g_linkSpeed / g_settings.runSpeed, 0.0f, 1.0f);
        if (mag < 0.05f) {
            mag = 0.0f;
        }
        SetMoveInput(mag);  // "stick forward": the player always faces the way Link faces, so forward is right
    }
}

void LogAnim(RE::PlayerCharacter* player) {
    float speedVar = -1.0f, sampled = -1.0f, direction = -1.0f;
    player->GetGraphVariableFloat("Speed", speedVar);
    player->GetGraphVariableFloat("SpeedSampled", sampled);
    player->GetGraphVariableFloat("Direction", direction);
    const auto* state = player->AsActorState();
    auto* pc = RE::PlayerControls::GetSingleton();
    spdlog::info("anim mode {} ({}): link speed {:.2f} m/s; graph Speed {:.1f} SpeedSampled {:.1f} Direction {:.2f}; "
                 "state walking {} running {} sprinting {} forward {}; moveInput ({:.2f}, {:.2f}); controls {}",
                 g_animMode, kAnimModeNames[g_animMode], g_linkSpeed, speedVar, sampled, direction,
                 state ? state->IsWalking() : false, state ? state->IsRunning() : false,
                 state ? state->IsSprinting() : false,
                 state ? static_cast<bool>(state->actorState1.movingForward) : false,
                 pc ? pc->data.moveInputVec.x : 0.0f, pc ? pc->data.moveInputVec.y : 0.0f, g_controlsOff ? "off" : "on");
}

// Sitting, sleeping, using furniture (chairs, beds, crafting stations...) or riding: Skyrim's animation owns the body.
bool IsSkyrimSeated(RE::PlayerCharacter* player) {
    if (!player) {
        return false;
    }
    const auto* state = player->AsActorState();
    return (state && state->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) || player->IsOnMount();
}

bool g_seated = false;
bool g_seatWasTraversal = false;  // the last seated tick was in an EVG traversal (traversal_compat.inl)
float g_seatLinkX = 0.0f, g_seatLinkZ = 0.0f;
int g_standTries = 0;
Clock::time_point g_standAskedAt{};

// ---- Skyrim horses (user, 2026-11-27: "link cannot ride skyrim horses") ------------------------------------------
// Mounting is Skyrim's own (A on a horse: "Ride"). Mounted, follow mode used to pause like a chair, and Skyrim could
// not steer because OoT has the controller. Now OoT Link rides it: his facing turns the horse (its heading eased
// toward the way Link faces), his pace in OoT is the horse's forward input (walk / run), running at full pace for a
// moment gallops (ActionSprintStart; stopping or slowing ends it). A gets off (the engine's dismount: Papyrus
// Actor.Dismount's target, ID 37906 in SkyrimSE 1.7.104, its prologue checked; else Skyrim's own Activate).
using DismountFn = bool (*)(RE::Actor* rider);
DismountFn EngineDismount() {
    static int state = 0;
    static DismountFn fn = nullptr;
    if (state != 0) return fn;
    state = -1;
    if (!REL::Module::IsAE()) return nullptr;
    const auto a = REL::ID(37906).address();
    const auto* b = reinterpret_cast<const std::uint8_t*>(a);
    // push rbp, rbx, rsi, rdi, with or without a REX prefix on push rbp (1.7.104: 40 55 53 56 57; read 2026-11-29 -
    // the old check wanted 55 first, so A never got off)
    const std::uint8_t* q = b[0] == 0x40 ? b + 1 : b;
    if (q[0] == 0x55 && q[1] == 0x53 && q[2] == 0x56 && q[3] == 0x57) {
        fn = reinterpret_cast<DismountFn>(a);
        state = 1;
    }
    spdlog::info("ride: engine dismount {}", fn ? "found" : "not as expected; A dismounts through Skyrim's Activate");
    return fn;
}

bool g_riding = false, g_galloping = false;
float g_rideLastX = 0.0f, g_rideLastZ = 0.0f, g_rideSpeed = 0.0f;
double g_rideLastT = 0.0;
Clock::time_point g_rideFastSince{};
constexpr RE::FormID kActionSprintStart = 0x3B4A7, kActionSprintStop = 0x13219;  // Skyrim.esm AACT

void RideStop(RE::PlayerCharacter* player, const char* why) {
    if (!g_riding) return;
    g_riding = false;
    if (g_galloping && player) PerformAction(player, kActionSprintStop);
    g_galloping = false;
    SetMoveInput(0.0f);
    spdlog::info("ride: off the horse ({})", why);
}

void RideTick(RE::PlayerCharacter* player, const ootbridge::GuestState& guest, float gx, float gz) {
    RE::NiPointer<RE::Actor> mount;
    if (!player->GetMount(mount) || !mount) return;
    if (!g_riding) {
        g_riding = true;
        g_galloping = false;
        g_rideLastX = gx;
        g_rideLastZ = gz;
        g_rideLastT = guest.time;
        g_rideSpeed = 0.0f;
        spdlog::info("ride: Link rides {} - OoT steers it", mount->GetName());
    }
    if (guest.time != g_rideLastT) {
        const float dt = static_cast<float>(std::max(1e-3, guest.time - g_rideLastT));
        const float step = std::hypot(gx - g_rideLastX, gz - g_rideLastZ);
        if (step < 10.0f) g_rideSpeed = 0.8f * g_rideSpeed + 0.2f * std::min(step / dt, 20.0f);
        g_rideLastX = gx;
        g_rideLastZ = gz;
        g_rideLastT = guest.time;
    }
    const bool moving = g_rideSpeed > 0.4f;
    // the horse turns toward the way OoT Link faces (eased; turning on the spot too)
    const float want = g_map.Heading(guest.linkFacing);
    float diff = std::fmod(want - mount->GetAngleZ(), kTwoPi);
    if (diff > ootmap::kPi) diff -= kTwoPi;
    if (diff < -ootmap::kPi) diff += kTwoPi;
    if (std::abs(diff) > 0.02f) mount->SetHeading(mount->GetAngleZ() + std::clamp(diff, -0.06f, 0.06f));
    float forward = moving ? std::clamp(g_rideSpeed / 4.0f, 0.35f, 1.0f) : 0.0f;
    if (std::abs(diff) > 2.0f) forward *= 0.3f;  // turning round first
    if (auto* pc = RE::PlayerControls::GetSingleton()) pc->data.moveInputVec = RE::NiPoint2{0.0f, forward};
    // gallop: OoT Link at full run for 1.2 s
    const auto now = Clock::now();
    if (g_rideSpeed > 4.6f) {
        if (g_rideFastSince.time_since_epoch().count() == 0) g_rideFastSince = now;
        if (!g_galloping && now - g_rideFastSince > std::chrono::milliseconds(1200)) {
            g_galloping = PerformAction(player, kActionSprintStart);
            spdlog::info("ride: gallop {}", g_galloping ? "on" : "refused");
        }
    } else {
        g_rideFastSince = {};
        if (g_galloping && g_rideSpeed < 3.0f) {
            PerformAction(player, kActionSprintStop);
            g_galloping = false;
            spdlog::info("ride: gallop off");
        }
    }
}

#include "epona_ride.inl"  // horses ridden like Epona: stick steering, carrot spurs, fence jumps (2026-11-29)

// OoT Link's height above his floor, in Skyrim units, shown by lifting the model (user, 2026-11-25: "links normal
// jump doesnt seem to be getting very much height at all" - follow keeps the player on Skyrim's ground and only the
// pose's own root bob showed). The floor is where Link last stood: it drops at once when Link goes lower and creeps
// up slowly (0.15 m/s), so a jump's arc stays almost whole while a raised OoT floor is caught up with in a few seconds.
// Only the model moves: the player stays on the ground (no Skyrim falling state or fall damage).
float g_jumpLift = 0.0f;
void UpdateJumpLift(float y, double t) {
    static float floorY = 0.0f;
    static double lastT = 0.0;
    static bool known = false;
    const float dt = static_cast<float>(std::clamp(t - lastT, 0.0, 0.25));
    lastT = t;
    if (!known || std::abs(y - floorY) > 6.0f) {  // first sample, or a warp / area change in OoT
        known = true;
        floorY = y;
    } else if (y < floorY) {
        floorY = y;
    } else {
        floorY = std::min(y, floorY + 0.15f * dt);
    }
    g_jumpLift = std::max(0.0f, y - floorY) * g_settings.scale;
}

#include "mantle_core.inl"  // ledge mantle: detection, timing, root motion (2026-11-25)
#include "swim_core.inl"    // swimming in Skyrim's water: surface steps, swim state (2026-11-26)
#include "parkour_compat.inl"  // SkyParkour / Paraglider / Better Jumping with follow mode; follow's glide (2026-11-29)
#include "freeclimb_compat.inl"  // FreeClimb with follow mode: walls too tall to mantle handed to it (2026-11-29)

// Fall damage (2026-11-30: "link doesnt take fall damage" - follow mode places the player, so Skyrim's own landing never
// happens). Skyrim's settings, its curve: nothing up to fJumpFallHeightMin, then ((h - min) x fJumpFallHeightMult) ^
// fJumpFallHeightExponent. h is the drop, but no more than the impact speed would give (v^2 / 2g): a glide's slow
// landing hurts as little as its speed says. Water landings never come here (swimming).
void FallDamage(RE::PlayerCharacter* player, float drop, float vz) {
    if (!player || drop <= 0.0f) return;
    static float minH = -1.0f, mult = 0.1f, expo = 1.45f;
    if (minH < 0.0f) {
        minH = 600.0f;
        if (auto* gs = RE::GameSettingCollection::GetSingleton()) {
            if (auto* v = gs->GetSetting("fJumpFallHeightMin")) minH = v->GetFloat();
            if (auto* v = gs->GetSetting("fJumpFallHeightMult")) mult = v->GetFloat();
            if (auto* v = gs->GetSetting("fJumpFallHeightExponent")) expo = v->GetFloat();
        }
        spdlog::info("fall: damage past {:.0f} units, (h - min) x {:.3f} ^ {:.2f} (Skyrim's settings)", minH, mult, expo);
    }
    const float h = std::min(drop, vz * vz / (2.0f * kFallGravity));
    if (h <= minH || player->IsGodMode() || player->IsDead()) return;
    const float dmg = std::pow((h - minH) * mult, expo);
    if (dmg < 1.0f) return;
    player->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kHealth, dmg);
    hitreact::OnFallDamage(player, dmg);  // the remake's hard landing (hit_react.inl)
    spdlog::info("fall: {:.0f} damage ({:.0f} units down, impact {:.0f} u/s)", dmg, drop, vz);
}

void FollowTick(RE::PlayerCharacter* player, const ootbridge::GuestState& guest, bool loaded) {
    if (g_animCycle.exchange(false)) {
        if (g_animMode >= 2) {
            SetMoveInput(0.0f);
        }
        g_animMode = (g_animMode + 1) % 4;
        const std::string msg = std::format("OoT Bridge: animation mode {} ({})", g_animMode, kAnimModeNames[g_animMode]);
        RE::SendHUDMessage::ShowHUDMessage(msg.c_str(), nullptr, false);
        spdlog::info("anim mode -> {} ({})", g_animMode, kAnimModeNames[g_animMode]);
    }
    if (g_followOnLaunchArmed && g_guestAlive && (guest.status & ootbridge::guest_status::kLinkFound) && player &&
        player->Is3DLoaded() && !player->IsDead() && !g_followToggle.load()) {
        g_followOnLaunchArmed = false;
        if (g_settings.followOnLaunch && !g_followWanted) {
            g_followWanted = true;
            RE::SendHUDMessage::ShowHUDMessage("OoT Bridge: following Link", nullptr, false);
            spdlog::info("follow requested at launch (FollowOnLaunch=1; OoT's Link is there)");
        }
    }
    if (g_followToggle.exchange(false)) {
        if (g_followOnLaunchArmed) {
            g_followOnLaunchArmed = false;
            spdlog::info("follow at launch: cancelled by the hotkey");
        }
        g_followWanted = !g_followWanted;
        RE::SendHUDMessage::ShowHUDMessage(g_followWanted ? "OoT Bridge: following Link" : "OoT Bridge: follow off",
                                           nullptr, false);
        spdlog::info("follow {} by hotkey", g_followWanted ? "requested" : "stopped");
        if (!g_followWanted) {
            StopFollow("hotkey");
        }
    }
    if (!g_followWanted || !player || !g_ootHasPad) {
        g_activatePressed = false;  // Skyrim handles its own Activate when it has the pad
        g_menuPressed = false;      // ...and its own Back
    }
    if (!g_followWanted || !player) {
        ClearPrompt();
        return;
    }
    // The Skyrim character died: let go of it (user, 2026-11-25: "when i die as link in skyrim i can still control
    // the character" - follow kept placing and turning the body and starting attacks). Follow off hands the pad back to
    // Skyrim and the model to Skyrim's death animation; follow stays wanted, so it picks up again after the reload.
    if (player->IsDead()) {
        if (g_engaged) {
            StopFollow("the Skyrim character died");
        }
        ClearPrompt();
        g_activatePressed = false;
        g_needAnchor = true;
        return;
    }
    // Skyrim's free camera (tfc, Photo Mode): follow stands aside - movement input back to Skyrim (Photo Mode pauses the
    // game, so this has to come before the !loaded hold below), no walk input written, no prompt. Re-anchors afterwards.
    {
        static bool wasFree = false;
        const bool freeCam = SkyrimFreeCamera();
        if (freeCam != wasFree) {
            wasFree = freeCam;
            if (freeCam && g_engaged && g_animMode >= 2) SetMoveInput(0.0f);
            spdlog::info("free camera {}: follow {}", freeCam ? "on (tfc / Photo Mode)" : "off",
                         freeCam ? "stands aside, Skyrim has keyboard and pad" : "resumes");
        }
        if (freeCam) {
            if (g_controlsOff) SetMovementControls(true);
            ClearPrompt();
            g_activatePressed = false;
            g_menuPressed = false;
            g_needAnchor = true;
            return;
        }
    }
    const bool linkOk = g_guestAlive && (guest.status & ootbridge::guest_status::kLinkFound);
    if (!linkOk) {
        g_needAnchor = true;  // OoT is loading / changed area / reader gone: hold, and re-anchor when it is back
        return;
    }
    if (!loaded) {
        return;  // Skyrim menu or load: hold
    }
    const bool wantControlsOff = g_animMode != 3 && !freeclimb::Holding();  // FreeClimb climbs on Skyrim's movement input
    if (wantControlsOff != g_controlsOff) {
        SetMovementControls(!wantControlsOff);
    }
    const auto pos = player->GetPosition();
    const float gx = guest.linkPos.x, gz = guest.linkPos.z;
    UpdateJumpLift(guest.linkPos.y, guest.time);
    if (!g_engaged) {
        g_map.scale = g_settings.scale;
        g_map.mirror = g_settings.mirror;
        g_map.Engage(pos.x, pos.y, player->GetAngleZ(), gx, gz, guest.linkFacing);
        g_engaged = true;
        g_needAnchor = false;
        g_followMoves = g_refusedNoGround = g_refusedWall = g_refusedClimb = g_refusedActor = g_followSlides = g_refusedSteep = 0;
        g_lastGuestX = gx;
        g_lastGuestZ = gz;
        g_followPos = pos;
        g_lastSetPos = pos;
        g_shownValid = false;  // start the eased display at the player, facing as Link does
        g_targetHeading = g_map.Heading(guest.linkFacing);
        g_lastGuestTime = guest.time;
        g_linkSpeed = 0.0f;
        MantleCancel("follow engaged");
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->IsInFirstPerson()) {
            cam->ForceThirdPerson();
        }
        spdlog::info("follow engaged: player ({:.1f}, {:.1f}, {:.1f}) heading {:.3f} <- link ({:.2f}, {:.2f}) facing "
                     "{:.3f}; yaw offset {:.3f}, scale {}, mirror {}",
                     pos.x, pos.y, pos.z, player->GetAngleZ(), gx, gz, guest.linkFacing, g_map.yawOffset, g_map.scale,
                     g_map.mirror);
    }
    // FreeClimb holds the player (or is catching the wall follow handed it): follow keeps its hands off, Skyrim has the
    // pad and the movement input; when FreeClimb lets go follow resumes from there (freeclimb_compat.inl).
    if (freeclimb::FollowPaused(player)) {
        ClearPrompt();
        g_activatePressed = false;
        g_menuPressed = false;
        g_needAnchor = true;
        return;
    }
    // Backstop for the camera-state POV hooks: following with OoT on the pad, Skyrim's camera stays third person (Link's
    // model is the body; R3, Link's sneak, is Skyrim's Toggle POV on the pad).
    if (g_ootHasPad) {
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->IsInFirstPerson()) {
            cam->ForceThirdPerson();
            spdlog::info("camera: Skyrim went first person while following; back to third person");
        }
    }
    if (g_ootHasPad && !player->IsOnMount()) {  // on horseback A is the horse's (the prompt found the horse itself)
        UpdatePrompt(player, guest);
    } else {
        ClearPrompt();
    }
    // Back on the pad while OoT drives: Skyrim's menu (Skills / Items / Map / Magic). Once it is open the pad belongs to
    // Skyrim (SkyrimMenuWantsPad) and OoT's input is held until it closes.
    if (g_menuPressed.exchange(false) && g_ootHasPad) {
        auto* ui = RE::UI::GetSingleton();
        auto* queue = RE::UIMessageQueue::GetSingleton();
        if (ui && queue && !ui->GameIsPaused() && !SkyrimMenuWantsPad()) {
            queue->AddMessage(RE::TweenMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kShow, nullptr);
            spdlog::info("menu: Back -> Skyrim's menu");
        }
    }
    if (g_activatePressed.exchange(false) && g_ootHasPad) {
        if (guest.status & ootbridge::guest_status::kInEvent) {
            spdlog::info("activate: ignored, OoT is in a cutscene/event");
        } else if (player->IsOnMount() && epona::OnA(player)) {
            // Epona's A: a carrot spur while moving, get off at a stand (whatever OoT Link stands by in OoT)
        } else if (!(guest.status & ootbridge::guest_status::kPromptEmpty)) {
            spdlog::info("activate: OoT uses its action button here");
        } else if (player->IsOnMount()) {
            // A on horseback: get off
            bool ok = false;
            if (auto fn = EngineDismount()) ok = fn(player);
            RideStop(player, "A pressed");
            spdlog::info("ride: dismount {}", ok ? "started" : "asked of the engine; not confirmed");
        } else if (!ootlift::OnA(player)) {  // held A lifts a pot / barrel; carrying, A puts down or throws
            ActivateInFront(player);
        }
    }
    {
        namespace af = ootbridge::guest_action_flags;
        const bool known = (guest.status & ootbridge::guest_status::kAction) && (guest.actionFlags & af::kSwordKnown);
        // on horseback OoT has no sword (Epona: the bow only); EponaSwordOnHorse=1 lets Skyrim's mounted swings through
        const bool swordBlocked = player->IsOnMount() && epona::Riding() && !epona::C().swordOnHorse;
        UpdateSwingAttacks(player, g_ootHasPad && !swordBlocked, (guest.status & ootbridge::guest_status::kInEvent) != 0,
                           known ? ((guest.actionFlags & af::kSwordOut) ? 1 : 0) : -1,
                           (guest.status & ootbridge::guest_status::kSwordHits) != 0, guest.action, guest.actionSeq,
                           guest.hitSeq, guest.actionFlags);
    }
    // Seated (chair, bed, furniture, horse): Skyrim's animation owns the body, follow mode keeps its hands off. When
    // Link walks off in OoT, Skyrim's character gets up; follow mode then carries on from where Skyrim put it.
    if (player->IsOnMount() && g_ootHasPad && !(guest.status & ootbridge::guest_status::kInEvent)) {
        // Epona's steering (the stick, carrots: src/epona_ride.inl); without a pad OoT Link's own steps steer
        RE::NiPointer<RE::Actor> mount;
        if (player->GetMount(mount) && mount && epona::Tick(player, mount.get())) {
            if (g_riding) RideStop(player, "Epona's steering");
        } else {
            RideTick(player, guest, gx, gz);  // OoT steers the horse; Skyrim moves horse and rider
        }
        g_needAnchor = true;
        return;
    }
    if (g_riding) RideStop(player, player->IsOnMount() ? "OoT busy" : "dismounted");
    if (IsSkyrimSeated(player)) {
        if (!g_seated) {
            g_seated = true;
            g_seatLinkX = gx;
            g_seatLinkZ = gz;
            g_standTries = 0;
            spdlog::info("seated in Skyrim: follow paused, the right stick turns Skyrim's camera (Link at {:.2f}, {:.2f})",
                         gx, gz);
        }
        // EVG Animated Traversal's furniture ends by itself at the far side: never cut short (traversal_compat.inl)
        const bool traversal = evgtraversal::InTraversal(player);
        if (traversal && !g_seatWasTraversal) spdlog::info("evg traversal: the player is in one; follow waits for its end");
        g_seatWasTraversal = traversal;
        const bool walkedOff = !traversal && std::hypot(gx - g_seatLinkX, gz - g_seatLinkZ) > 0.35f;
        const auto* state = player->AsActorState();
        const bool furniture = state && state->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSitting && !player->IsOnMount();
        const bool inFurniture = state && state->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal && !player->IsOnMount();
        if (walkedOff && inFurniture && g_standTries < 3 &&
            (g_standTries == 0 || Clock::now() - g_standAskedAt > std::chrono::milliseconds(1500))) {
            ++g_standTries;
            g_standAskedAt = Clock::now();
            if (g_standTries == 1) {
                player->InitiateGetUpPackage();
            } else {
                player->NotifyAnimationGraph(furniture ? "IdleChairExitStart" : "IdleFurnitureExit");
            }
            spdlog::info("Link walked off in OoT: asking Skyrim's character to get up (try {}, sit state {})", g_standTries,
                         static_cast<int>(state->GetSitSleepState()));
        }
        g_needAnchor = true;
        return;
    }
    if (g_seated) {
        g_seated = false;
        // the right stick was Skyrim's while seated (PadLookWhileSeated): a stick still held now would keep turning
        if (auto* pc = RE::PlayerControls::GetSingleton()) pc->data.lookInputVec = RE::NiPoint2{0.0f, 0.0f};
        g_followPos = player->GetPosition();
        g_lastSetPos = g_followPos;
        spdlog::info("stood up in Skyrim: follow resumes from ({:.1f}, {:.1f}, {:.1f})", g_followPos.x, g_followPos.y,
                     g_followPos.z);
    }
    if (g_needAnchor) {
        // OoT was away (loading, area change, reader restart): its next position may be far from the last one.
        g_lastGuestX = gx;
        g_lastGuestZ = gz;
        g_needAnchor = false;
        spdlog::info("follow resumed at link ({:.2f}, {:.2f})", gx, gz);
    }
    // Skyrim moved the player far on its own (a load door, fast travel, a script): carry on from there.
    if ((pos - g_lastSetPos).Length() > 400.0f) {
        g_followPos = pos;
        g_shownValid = false;
        MantleCancel("Skyrim moved the player");
        spdlog::info("follow: Skyrim moved the player to ({:.1f}, {:.1f}, {:.1f}); continuing from there", pos.x, pos.y,
                     pos.z);
    }

    UpdateLockOn(player, guest);  // turns the mapping toward a Z-target before this frame's step is mapped

    // Ledge mantle (mantle_core.inl): while a climb runs, the clip's root motion places the player and OoT's steps are
    // not followed (they are consumed, so nothing jumps when the climb ends).
    bool mantleEnded = false;
    RE::NiPoint3 mantlePos{};
    float mantleHeading = 0.0f;
    bool mantling = MantleTick(mantlePos, mantleHeading, mantleEnded);
    if (!mantling) {
        mantling = itemtools::PullTick(player, mantlePos, mantleHeading);  // the hookshot pulls Link like a climb
    }
    if (mantling) {
        g_followPos = mantlePos;
        g_targetHeading = mantleHeading;
        g_shownValid = false;  // shown exactly at the clip's root, so the hands stay on the ledge
        g_lastFollowGuestTick = guest.tick;
        g_lastGuestX = gx;
        g_lastGuestZ = gz;
        g_lastGuestTime = guest.time;
        if (mantleEnded) {
            spdlog::info("mantle: on top at ({:.1f}, {:.1f}, {:.1f})", mantlePos.x, mantlePos.y, mantlePos.z);
            if (g_mantle.endedVault && !g_fall.active) {  // over the fence: down the far side (parkour_compat.inl)
                g_mantle.endedVault = false;
                g_fall = {true, 0.0f, mantlePos.z};
                spdlog::info("mantle: vaulted - Link drops down the far side");
            }
        }
    }

    if (!mantling && guest.tick != g_lastFollowGuestTick) {
        g_lastFollowGuestTick = guest.tick;
        // Step by step: move by Link's step since the last frame, if Skyrim's world allows that step.
        const float sx = gx - g_lastGuestX, sz = gz - g_lastGuestZ;
        g_lastGuestX = gx;
        g_lastGuestZ = gz;
        const float dt = static_cast<float>(std::max(1e-3, guest.time - g_lastGuestTime));
        g_lastGuestTime = guest.time;
        const float stepLen = std::hypot(sx, sz);
        if (stepLen < 10.0f) {  // > 10 m in one frame = a warp in OoT: don't follow it
            g_linkSpeed = 0.75f * g_linkSpeed + 0.25f * std::min(stepLen / dt, 20.0f);
        }
        g_targetHeading = g_map.Heading(guest.linkFacing);
        if (stepLen > 0.005f && stepLen < 10.0f) {
            auto d = g_map.Delta(sx, sz);
            if (swim::Active()) {  // swimming is slower than OoT's walk on its field (faster in the Zora Tunic)
                d.x *= swim::kSwimSpeed * swim::g_speedMult * swim::g_baseSpeedMult;  // x Underwater NG's Base swim speed
                d.y *= swim::kSwimSpeed * swim::g_speedMult * swim::g_baseSpeedMult;
            }
            d.x *= sneak::StepScale() * sprint::StepScale();  // sneaking: slower (sneak.inl); sprinting: faster (sprint.inl)
            d.y *= sneak::StepScale() * sprint::StepScale();
            RE::NiPoint3 target = LockArcStep(g_followPos, d);
            // in deep water the step stays on the surface (swim_core.inl); leaving it, it is measured from the bottom
            RE::NiPoint3 stepFrom = g_followPos;
            StepCheck check = swim::StepInWater(player, stepFrom, target) ? StepCheck::kOk : CheckStep(player, stepFrom, target);
            if (check == StepCheck::kOk) {
                // Hover Boots off a lower edge too (2026-11-29: "hover boots arent working from certain edge heights" -
                // only a step with no ground within MaxStepDown hovered; a drop with ground below just fell): a step
                // down further than a fall's start keeps Link level for the boots' second, then he falls as usual
                const bool drop = !g_fall.active && !swim::Active() && target.z < g_followPos.z - kFallStartDrop;
                RE::NiPoint3 level = target;
                const int hover = drop ? itemtools::HoverAllow(g_followPos, level) : 0;
                if (hover == 1) {
                    target = level;
                } else if (!drop) {
                    itemtools::HoverGrounded(target);
                }
            } else if (check == StepCheck::kNoGround) {
                const int hover = itemtools::HoverAllow(g_followPos, target);
                if (hover == 1) {
                    check = StepCheck::kOk;  // Hover Boots: level over the gap for a moment
                } else if (hover == 2) {
                    // ran out: Link drops to the ground below, as in OoT (the void: back on the ledge)
                    float groundZ = 0.0f;
                    if (GroundBelow(player, target, 6000.0f, groundZ)) {
                        spdlog::info("tools: Hover Boots ran out: Link drops {:.0f} units", g_followPos.z - groundZ);
                        target.z = groundZ;
                        itemtools::HoverGrounded(target);
                        check = StepCheck::kOk;
                    } else if (itemtools::HoverBackToLedge(target)) {
                        check = StepCheck::kOk;
                    }
                } else if (!swim::Active()) {
                    // off a ledge (user, 2026-11-28: "link is unable to fall in skyrim" - a drop deeper than MaxStepDown
                    // was refused, so Link slid along every edge): with ground below he steps off at his height and
                    // falls to it (g_fall, below); over the void (no ground within 6000 units) the edge still holds
                    float groundZ = 0.0f;
                    if (GroundBelow(player, target, 6000.0f, groundZ)) {
                        target.z = g_followPos.z;
                        if (!g_fall.active) {
                            g_fall = {true, 0.0f, g_followPos.z};
                            spdlog::info("fall: Link steps off a ledge, {:.0f} units to the ground", g_followPos.z - groundZ);
                        }
                        check = StepCheck::kOk;
                    }
                }
            }
            int mantle = 0;  // 1: pushing into a climbable ledge (stop at it, no slide), 2: the climb started
            if ((check == StepCheck::kWall || check == StepCheck::kClimb) && g_ootHasPad &&
                !(guest.status & ootbridge::guest_status::kInEvent)) {
                namespace af = ootbridge::guest_action_flags;
                const bool swordOut = (guest.status & ootbridge::guest_status::kAction) && (guest.actionFlags & af::kSwordOut);
                mantle = MantleConsider(player, g_followPos, target - g_followPos, g_jumpLift > 8.0f, swordOut);
                if (mantle == 0) {  // too tall for the mantle: FreeClimb's (1 = stop at it, 2 = handed over)
                    mantle = freeclimb::ConsiderWall(player, g_followPos, target - g_followPos, g_jumpLift > 8.0f);
                }
            }
            // a wall nearly head-on (the direct step and both 30-degree slides refused): a roll bonks off it (hit_react.inl)
            const bool wallAhead = (check == StepCheck::kWall || check == StepCheck::kClimb) && mantle == 0;
            float slidDeg = 0.0f;
            if (check != StepCheck::kOk && mantle == 0) {
                // Slide along the obstacle instead of stopping dead (user, 2026-11-23: "getting stuck on the terrain"):
                // the step turned 30/60/85 degrees either way, shortened to its share of the movement (cos). Since
                // 2026-11-24 also along drops and around actors (stuck 5 s on one spot with only "no ground" refusals).
                for (const float deg : {30.0f, -30.0f, 60.0f, -60.0f, 85.0f, -85.0f}) {
                    const float a = deg * ootmap::kPi / 180.0f, ca = std::cos(a), sa = std::sin(a);
                    RE::NiPoint3 slide{g_followPos.x + (d.x * ca - d.y * sa) * ca,
                                       g_followPos.y + (d.x * sa + d.y * ca) * ca, g_followPos.z};
                    if (CheckStep(player, g_followPos, slide) == StepCheck::kOk) {
                        target = slide;
                        check = StepCheck::kOk;
                        slidDeg = deg;
                        ++g_followSlides;
                        break;
                    }
                }
            }
            if (wallAhead && (check != StepCheck::kOk || std::abs(slidDeg) >= 60.0f)) hitreact::OnRollWall(player, d.x, d.y);
            // falls (2026-11-28: "still not falling from certain heights link just instantly appears below the fall"):
            // a step that drops more than a stair's riser (any drop within MaxStepDown was a plain step: Link snapped
            // down, too far for the shown position to ease) starts a fall at his height; while falling no step snaps
            // him down - gravity does (g_fall, below) - and ground level with or above him lands him
            if (check == StepCheck::kOk && !swim::Active()) {
                if (g_fall.active) {
                    // only ground ABOVE his height lands him here (2026-11-29: a step off an edge is taken at his height,
                    // and "level" counted as landed the same frame - he walked on in mid-air past bridges); the rest of
                    // the way down is the fall's own (below)
                    if (target.z <= g_followPos.z + 0.5f) {
                        target.z = g_followPos.z;
                    } else {
                        g_fall.active = false;
                        spdlog::info("fall: landed ({:.0f} units down)", g_fall.fromZ - target.z);
                        FallDamage(player, g_fall.fromZ - target.z, g_fall.vz);
                    }
                } else if (target.z < g_followPos.z - kFallStartDrop) {
                    spdlog::info("fall: Link drops off an edge, {:.0f} units", g_followPos.z - target.z);
                    g_fall = {true, 0.0f, g_followPos.z};
                    target.z = g_followPos.z;
                }
            }
            if (check == StepCheck::kOk) {
                g_followPos = target;
                ++g_followMoves;
            } else if (check == StepCheck::kNoGround) {
                ++g_refusedNoGround;
            } else if (check == StepCheck::kWall) {
                ++g_refusedWall;
            } else if (check == StepCheck::kActor) {
                ++g_refusedActor;
            } else {
                ++g_refusedClimb;
            }
        }
        // swimming: the dash's burst along his facing
        if (const float dash = swim::DashSpeed(); dash > 0.0f && swim::Active() && !g_fall.active) {
            const float ddt = std::clamp(static_cast<float>(dt), 0.0f, 0.1f), yaw = player->GetAngleZ();
            RE::NiPoint3 from = g_followPos,
                         to{g_followPos.x + std::sin(yaw) * dash * ddt, g_followPos.y + std::cos(yaw) * dash * ddt, g_followPos.z};
            if (swim::StepInWater(player, from, to)) g_followPos = to;
        }
        // swimming: the river's current carries him (a drift step the swim step check allows)
        if (swim::Active() && !g_fall.active) {
            const RE::NiPoint3 cur = WaterCurrentAt(player, g_followPos);
            if (cur.x != 0.0f || cur.y != 0.0f) {
                const float cdt = std::clamp(static_cast<float>(dt), 0.0f, 0.1f);
                RE::NiPoint3 from = g_followPos, drift{g_followPos.x + cur.x * cdt, g_followPos.y + cur.y * cdt, g_followPos.z};
                if (swim::StepInWater(player, from, drift)) g_followPos = drift;
            }
        }
        // falling (stepped off a ledge): gravity on the follow height until the ground under Link
        if (g_fall.active) {
            const float fdt = std::clamp(static_cast<float>(dt), 0.0f, 0.1f);
            g_fall.vz += kFallGravity * fdt;
            float groundZ = 0.0f;
            const bool ground = GroundBelow(player, g_followPos, 6000.0f, groundZ);
            // holding Jump with the paraglider: the fall held at its glide speed, or lifted by Tarhiel's Gale
            paraglide::FallStep(player, g_followPos, g_fall.vz, fdt, ground ? g_followPos.z - groundZ : 1.0e6f);
            g_followPos.z -= g_fall.vz * fdt;
            if (!ground || swim::Active() || g_followPos.z <= groundZ) {
                if (ground) g_followPos.z = std::max(g_followPos.z, groundZ);
                g_fall.active = false;
                spdlog::info("fall: landed ({:.0f} units down)", g_fall.fromZ - g_followPos.z);
                if (ground && !swim::Active()) FallDamage(player, g_fall.fromZ - g_followPos.z, g_fall.vz);
            }
        }
        // standing on ground steeper than MaxSlopeDegrees: Link slides down it (SlopeSlide), speeding up to
        // kSlopeSlideMax, as OoT's Link and Skyrim's character controller both do; off the bottom or a cliff, he falls
        {
            static float slideV = 0.0f;
            static std::uint64_t slideLogs = 0;
            RE::NiPoint3 n{};
            RE::COL_LAYER layer{};
            const bool steep = g_settings.slopeSlide && !g_fall.active && !swim::Active() &&
                               !(guest.status & ootbridge::guest_status::kInEvent) &&
                               GroundNormalAt(player, g_followPos, n, layer) && TooSteep(n, layer);
            if (!steep) {
                slideV = 0.0f;
            } else {
                constexpr float kSlopeSlideAccel = 900.0f, kSlopeSlideMax = 450.0f;  // units/s^2, units/s
                const float sdt = std::clamp(static_cast<float>(dt), 0.0f, 0.1f);
                if (slideV == 0.0f && slideLogs++ < 20) {
                    spdlog::info("slope: Link slides down {:.0f} deg ground at ({:.0f}, {:.0f}, {:.0f})",
                                 std::acos(n.z) * 180.0f / ootmap::kPi, g_followPos.x, g_followPos.y, g_followPos.z);
                }
                slideV = std::min(slideV + kSlopeSlideAccel * sdt, kSlopeSlideMax);
                const float nh = std::hypot(n.x, n.y);
                RE::NiPoint3 to{g_followPos.x + n.x / nh * slideV * sdt, g_followPos.y + n.y / nh * slideV * sdt, g_followPos.z};
                const StepCheck sc = CheckStep(player, g_followPos, to);
                float groundZ = 0.0f;
                if (sc == StepCheck::kOk) {
                    if (to.z < g_followPos.z - kFallStartDrop) {  // off a lip: fall from his height
                        g_fall = {true, 0.0f, g_followPos.z};
                        to.z = g_followPos.z;
                    }
                    g_followPos = to;
                } else if (sc == StepCheck::kNoGround && GroundBelow(player, to, 6000.0f, groundZ)) {
                    g_fall = {true, 0.0f, g_followPos.z};  // slid off a cliff
                    to.z = g_followPos.z;
                    g_followPos = to;
                    spdlog::info("slope: slid off an edge, {:.0f} units to the ground", g_followPos.z - groundZ);
                } else {
                    slideV = 0.0f;  // a rock or a wall at the bottom holds him
                }
            }
        }
    }
    // a hit's slide / knockdown throw (hit_react.inl): stepped like a walk, stopped by walls and drops
    if (!mantling) {
        RE::NiPoint3 kick{};
        if (hitreact::PushStep(kick)) {
            RE::NiPoint3 from = g_followPos, to{g_followPos.x + kick.x, g_followPos.y + kick.y, g_followPos.z};
            const bool ok = swim::Active() ? swim::StepInWater(player, from, to) : CheckStep(player, from, to) == StepCheck::kOk;
            if (ok) g_followPos = to;
            else hitreact::PushBlocked();
        }
    }
    paraglide::AfterFall(g_fall.active);    // landed (any way): the glider closes
    parkourcompat::FollowTick(player);      // once: SkyParkour reads its block while following
    swim::Tick(player, g_followPos, g_linkSpeed, !mantling);
    if (g_lock.active && !mantling) {
        g_targetHeading = g_map.Heading(guest.linkFacing);  // the mapping turns every frame while locked on
    }
    // Pin the player where follow mode says (also undoes whatever Skyrim's own movement did since last tick). What is
    // SHOWN eases toward that target (user, 2026-11-23: follow mode "too shaky and frequent"): OoT's ~90 frames/s land
    // unevenly on Skyrim's 60, so steps came 0, 1 or 2 at a time, and each step snapped to the ground height.
    {
        const auto nowT = std::chrono::steady_clock::now();
        const float frameDt = g_lastShowTime.time_since_epoch().count() == 0
                                  ? 0.0f
                                  : std::clamp(std::chrono::duration<float>(nowT - g_lastShowTime).count(), 0.0f, 0.1f);
        g_lastShowTime = nowT;
        if (!g_shownValid || (g_followPos - g_shownPos).Length() > 150.0f) {
            g_shownPos = g_followPos;  // first frame or a jump (load door, warp): no easing across it
            g_shownHeading = g_targetHeading;
            g_shownValid = true;
        } else {
            g_shownPos = g_shownPos + (g_followPos - g_shownPos) * Ease(frameDt, g_settings.followSmoothing);
            g_shownHeading = EaseAngle(g_shownHeading, g_targetHeading, Ease(frameDt, g_settings.headingSmoothing));
        }
    }
    if ((pos - g_shownPos).Length() > 0.05f) {
        player->SetPosition(g_shownPos, true);
    }
    if (animint::HoldsHeading()) {
        // Animated Interactions' clip has the whole body: its turn toward the object runs; follow eases on from there
        g_shownHeading = player->GetAngleZ();
    } else {
        player->SetHeading(g_shownHeading);
    }
    g_lastSetPos = g_shownPos;
    ApplyAnim(player);
    FollowCamera(player, guest);

    if (g_secondTick) {
        LogAnim(player);
        const float heading = g_map.Heading(guest.linkFacing);
        const auto now = player->GetPosition();
        spdlog::info("camera: OoT pitch {} -> Skyrim look angle now {:.3f}",
                     (guest.status & ootbridge::guest_status::kCameraPitch) ? std::format("{:.3f}", guest.cameraPitch) : "n/a",
                     player->GetAngleX());
        spdlog::info("follow: link ({:.2f}, {:.2f}) facing {:.3f} cam {:.3f} -> heading {:.3f}; player ({:.1f}, {:.1f}, "
                     "{:.1f}); moves {} (slid {}) refused: no ground {}, wall {} (steep {}), climb {}, actor {}; navmesh floor "
                     "steps {} / below {}; last wall: {}",
                     gx, gz, guest.linkFacing, guest.cameraYaw, heading, now.x, now.y, now.z, g_followMoves,
                     g_followSlides, g_refusedNoGround, g_refusedWall, g_refusedSteep, g_refusedClimb, g_refusedActor,
                     navground::g_rescuedSteps, navground::g_rescuedBelow, g_lastWallHit.empty() ? "-" : g_lastWallHit);
    }
}

// ---- OoT Link's model, posed live from OoT's own skeleton ------------------------------------------------------
// The brain streams the local transform of every joint OoT draws Link with (PoseBlock). The NIF
// (meshes\oot\link\bridge\linkadult_oot.nif, tools/export_oot_skeleton_nif.py) has exactly those joints as nodes, in
// OoT's axes and in metres x 70, so each node's local transform is copied 1:1 every frame. One root node above it
// turns OoT's frame (Y up, Link faces +Z) into the player's (Z up, faces +Y) and applies Scale/70. The Skyrim body
// is hidden meanwhile (TwilightBridge does the same).
constexpr const char* kLinkNodeName = "OoTBridgeLink";
constexpr const char* kNaviNodeName = "OoTBridgeNavi";  // Navi hangs on the player's 3D too (never hidden)
constexpr const char* kLinkModelPath = "oot\\link\\bridge\\linkadult_oot.nif";  // relative to Data\meshes
constexpr const char* kLinkChildModelPath = "oot\\link\\bridge\\linkchild_oot.nif";  // tools/export_child_nif.py
constexpr float kModelUnits = 70.0f;  // the NIF's units per OoT metre

ootbridge::PoseBlock* g_pose = nullptr;
bool g_modelWanted = true;

struct LinkModel {
    RE::NiPointer<RE::NiNode> root;
    std::vector<RE::NiAVObject*> joints;  // by pose index; owned by root's tree
    std::uint32_t namesId = 0;
    std::uint64_t lastTick = 0;
    Clock::time_point lastNewPose{};
    bool loadFailed = false;
    bool shown = false;
    std::uint32_t count = 0;  // joints in the last good pose
    std::uint64_t tornReads = 0;
    // cloth: per joint
    std::vector<RE::NiTransform> bind;   // the NIF's bind local (OoT's rest pose)
    std::vector<int> parent;             // pose index of the parent joint, -1 = the model's root node
    std::vector<RE::NiPoint3> tip;       // a point the bone points at, in its own frame (first child's offset)
    std::vector<char> isCloth;           // OoT physics bone (Ph_*) with a usable tip
    std::vector<RE::NiPoint3> pt, prev;  // simulated tip, world space
    std::vector<char> ptValid;
    std::vector<RE::NiTransform> world;  // scratch
    std::uint64_t simulated = 0;
    std::uint64_t frames = 0;
    bool poseNamesOk = false;            // the brain's joint names match the model's joint order
    // Skyrim-driven mode (sitting, beds, furniture, riding, follow off): per joint
    std::vector<RE::NiAVObject*> skyNode;  // the Skyrim bone it follows (nullptr = keep OoT's/bind local)
    std::vector<RE::NiMatrix3> skyK;       // world rotation offset: W_oot = W_sky * K
    int pelvisJoint = -1;
    RE::NiAVObject* skyPelvis = nullptr;
    bool skyrimDrives = false;
} g_link;

ootbridge::PoseJoint g_poseJoints[ootbridge::kMaxJoints];
char g_poseNames[ootbridge::kMaxJoints][ootbridge::kJointNameLen];

// Model joint order (OoT's skeleton order, Data\SKSE\Plugins\OoTBridgeJoints.txt) and the Skyrim -> OoT table
// (OoTBridgeSky2OoT.txt), both written by tools/make_sky2oot.py.
std::vector<std::string> g_jointNames;
// Child Link (2026-11-25, the user's "1998 - Link" Longshot mod; tools/export_child_nif.py): his own joint list
// (OoTBridgeJointsChild.txt) and model. The brain's joint names say which Link OoT has; g_jointNames is the active list.
// The Skyrim animation rig (g_rig, OoTBridgeSky2OoT.txt) is adult Link's: child Link is only posed by OoT.
std::vector<std::string> g_jointNamesAdult, g_jointNamesChild;
bool g_linkChild = false;
constexpr float kChildClipScale = 0.645f;  // child / adult Skl_Root height (0.584 / 0.906 m): adult clips on child Link
namespace swim { bool LinkIsChild() { return g_linkChild; } }
bool g_linkAgeChanged = false;  // the model must be rebuilt for the other age (LinkModelFrame)
// Full-screen black over everything (0..1), drawn last by hearts_hud.inl's Present pass: the age switch's fade.
std::atomic<float> g_screenBlack{0.0f};
struct RigEntry {
    std::string oot, sky;
    RE::NiMatrix3 K;
};
std::vector<RigEntry> g_rig;
float g_pelvisDz = 0.0f;

void LoadSkyrimRig() {
    {
        std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeJoints.txt");
        std::string line;
        while (f && std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] != '#') g_jointNames.push_back(line);
        }
    }
    g_jointNamesAdult = g_jointNames;
    {
        std::ifstream fc("Data\\SKSE\\Plugins\\OoTBridgeJointsChild.txt");
        std::string line;
        while (fc && std::getline(fc, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] != '#') g_jointNamesChild.push_back(line);
        }
        spdlog::info("child Link: {} model joints", g_jointNamesChild.size());
    }
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSky2OoT.txt");
    std::string line;
    while (f && std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto a = line.find('|');
        const auto b = line.find('|', a + 1);
        if (a == std::string::npos) continue;
        if (line.substr(0, a) == "pelvis_dz") {
            g_pelvisDz = std::stof(line.substr(a + 1));
            continue;
        }
        if (b == std::string::npos) continue;
        RigEntry e{line.substr(0, a), line.substr(a + 1, b - a - 1), {}};
        std::istringstream in(line.substr(b + 1));
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) in >> e.K.entry[r][c];
        if (in) g_rig.push_back(std::move(e));
    }
    spdlog::info("Skyrim animation rig: {} model joints, {} follow Skyrim bones, pelvis offset {:.2f}", g_jointNames.size(),
                 g_rig.size(), g_pelvisDz);
}

const char* JointName(std::uint32_t i) {
    return i < g_jointNames.size() ? g_jointNames[i].c_str() : g_poseNames[i];
}


void* MapShared(const wchar_t* name, std::size_t size, bool& existed) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, FALSE};
    PSECURITY_DESCRIPTOR sd = nullptr;
    const std::wstring sid = CurrentUserSid();
    if (!sid.empty()) {
        const std::wstring sddl = L"D:(A;;GA;;;" + sid + L")(A;;GA;;;SY)(A;;GA;;;BA)";
        if (::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
            sa.lpSecurityDescriptor = sd;
        }
    }
    HANDLE mapping = ::CreateFileMappingW(INVALID_HANDLE_VALUE, sd ? &sa : nullptr, PAGE_READWRITE, 0,
                                          static_cast<DWORD>(size), name);
    if (!mapping) {
        spdlog::error("CreateFileMappingW failed: {}", ::GetLastError());
        return nullptr;
    }
    existed = ::GetLastError() == ERROR_ALREADY_EXISTS;
    void* view = ::MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!view) {
        spdlog::error("MapViewOfFile failed: {}", ::GetLastError());
        ::CloseHandle(mapping);
    }
    return view;  // the mapping handle stays open on purpose
}

ootbridge::PoseBlock* MapPose() {
    bool existed = false;
    auto* pose = static_cast<ootbridge::PoseBlock*>(MapShared(ootbridge::kPoseShmName, sizeof(ootbridge::PoseBlock), existed));
    if (pose) {
        spdlog::info("mapped Local\\OoTBridge_Pose_v{} ({} bytes, {} by this side)", ootbridge::kPoseVersion,
                     sizeof(ootbridge::PoseBlock), existed ? "already created" : "created");
    }
    return pose;
}

// Copies the latest pose (and the joint names when they changed) into g_poseJoints. Returns the joint count the
// brain reports (0 = it has no pose), or -1 if every attempt landed mid-write: then g_poseJoints keeps the last good
// pose. (Treating a mid-write read as "no pose" made the Skyrim body flash for a frame and the model reload.)
int ReadPose(std::uint64_t& tick) {
    if (!g_pose || g_pose->magic != ootbridge::kPoseMagic || g_pose->version != ootbridge::kPoseVersion) {
        return 0;
    }
    for (int attempt = 0; attempt < 64; ++attempt) {
        const std::uint32_t before = g_pose->seq.load(std::memory_order_acquire);
        if (before & 1u) {
            YieldProcessor();
            continue;
        }
        const std::uint32_t count = std::min(g_pose->count, ootbridge::kMaxJoints);
        tick = g_pose->tick;
        const std::uint32_t namesId = g_pose->namesId;
        std::memcpy(g_poseJoints, g_pose->joints, count * sizeof(ootbridge::PoseJoint));
        const bool newNames = namesId != g_link.namesId;
        if (newNames) {
            std::memcpy(g_poseNames, g_pose->names, sizeof(g_poseNames));
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_pose->seq.load(std::memory_order_relaxed) == before) {
            if (newNames) {
                g_link.namesId = namesId;
                // Adult or child: whichever joint list the brain's names are (names only: count may be 0 for now).
                auto namesAre = [](const std::vector<std::string>& list) {
                    if (list.empty() || list.size() > ootbridge::kMaxJoints) return false;
                    for (std::size_t i = 0; i < list.size(); ++i) {
                        if (list[i] != std::string_view(g_poseNames[i], strnlen(g_poseNames[i], ootbridge::kJointNameLen)))
                            return false;
                    }
                    return list.size() == ootbridge::kMaxJoints || g_poseNames[list.size()][0] == '\0';
                };
                const bool child = namesAre(g_jointNamesChild);
                const bool adult = !child && namesAre(g_jointNamesAdult);
                spdlog::info("pose names {}: {} ({} joints in the pose)", namesId, child ? "child Link's" : adult ? "adult Link's" : "neither list",
                             count);
                if (child != g_linkChild && (child || adult)) {
                    g_linkChild = child;
                    g_jointNames = child ? g_jointNamesChild : g_jointNamesAdult;
                    g_linkAgeChanged = true;
                    g_link.loadFailed = false;
                    spdlog::info("OoT Link is {} now: {} model", child ? "a child" : "an adult", child ? "child" : "adult");
                }
                bool ok = g_jointNames.empty() || count == g_jointNames.size();
                for (std::uint32_t i = 0; ok && i < count && i < g_jointNames.size(); ++i) {
                    ok = g_jointNames[i] == std::string_view(g_poseNames[i], strnlen(g_poseNames[i], ootbridge::kJointNameLen));
                }
                g_link.poseNamesOk = ok;
                spdlog::info("brain's joint names {} the model's joints ({} joints)", ok ? "match" : "DO NOT match", count);
                if (g_jointNames.empty()) {
                    g_link.joints.clear();  // no joint file: the model's joints come from the brain's names
                }
            }
            return static_cast<int>(count);
        }
    }
    return -1;
}

RE::NiNode* LoadModelCopy(const char* path) {
    RE::NiPointer<RE::NiNode> model;
    RE::BSModelDB::DBTraits::ArgsType args{};
    (void)RE::BSModelDB::Demand(path, model, args);
    if (!model) {
        return nullptr;
    }
    auto* copy = model->Clone();  // models from the database are shared: attach a private copy
    return copy ? copy->AsNode() : nullptr;
}

// Hide everything the player's 3D DRAWS except our model: only geometry (and the FaceGen head) is culled, never the
// skeleton's nodes, so Skyrim keeps animating its bones for the Skyrim-driven mode to copy. Skyrim adds parts after
// reloads, equipment changes and while swimming, so this runs every frame. Only what we culled is shown again.
std::vector<RE::NiPointer<RE::NiAVObject>> g_hiddenByUs;

void HideBodyParts(RE::NiAVObject* o, int depth) {
    if (!o || depth > 48 || std::string_view(o->name.c_str()) == kLinkNodeName ||
        std::string_view(o->name.c_str()) == kNaviNodeName || animint::KeepVisible(o)) {  // AI's item in hand
        return;
    }
    auto* n = o->AsNode();
    const bool faceGen = o->GetRTTI() && std::string_view(o->GetRTTI()->GetName()) == "BSFaceGenNiNode";
    if (!n || faceGen) {
        if (!o->GetAppCulled()) {
            o->SetAppCulled(true);
            g_hiddenByUs.emplace_back(o);
        }
        return;
    }
    for (auto& c : n->GetChildren()) {
        HideBodyParts(c.get(), depth + 1);
    }
}

void SetPlayerBodyHidden(RE::NiNode* player3D, bool hidden) {
    if (hidden) {
        HideBodyParts(player3D, 0);
        if (g_hiddenByUs.size() > 512) {  // drop parts Skyrim has removed since
            std::erase_if(g_hiddenByUs, [](const auto& o) { return !o || !o->parent; });
        }
        return;
    }
    for (auto& o : g_hiddenByUs) {
        if (o && o->GetAppCulled()) {
            o->SetAppCulled(false);
        }
    }
    g_hiddenByUs.clear();
}

void ClearGearRiders();  // defined with the gear code below

void RemoveLinkModel(RE::NiNode* player3D, const char* why) {
    if (player3D) {
        if (auto* existing = player3D->GetObjectByName(kLinkNodeName)) {
            player3D->DetachChild(existing);
        }
        SetPlayerBodyHidden(player3D, false);
    }
    if (g_link.shown) {
        spdlog::info("OoT model hidden ({})", why);
    }
    ClearGearRiders();
    g_link.root.reset();
    g_link.joints.clear();
    g_link.shown = false;
}

// "Ph_Cap_3" -> group "Cap", "Ph_SkirtAdult_2_Front_B_R" -> "SkirtAdult"; true if the group is in ClothBones.
bool IsClothBoneName(const char* name) {
    std::string_view n(name);
    if (n.rfind("Ph_", 0) != 0) {
        return false;
    }
    n.remove_prefix(3);
    std::string group;
    for (char ch : n.substr(0, n.find('_'))) {
        if (ch < '0' || ch > '9') {
            group += ch;
        }
    }
    std::string_view list(g_settings.clothBones);
    while (!list.empty()) {
        const auto comma = list.find(',');
        std::string_view item = list.substr(0, comma);
        while (!item.empty() && item.front() == ' ') item.remove_prefix(1);
        while (!item.empty() && item.back() == ' ') item.remove_suffix(1);
        if (item == group) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        list.remove_prefix(comma + 1);
    }
    return false;
}

bool BuildLinkModel(RE::NiNode* player3D, std::uint32_t count) {
    if (!g_jointNames.empty()) {
        count = static_cast<std::uint32_t>(g_jointNames.size());
    }
    const char* modelPath = g_linkChild ? kLinkChildModelPath : kLinkModelPath;
    auto* model = LoadModelCopy(modelPath);
    if (!model) {
        spdlog::error("could not load meshes\\{}", modelPath);
        RE::SendHUDMessage::ShowHUDMessage("OoT Bridge: Link's model is missing (meshes\\oot\\link\\bridge)", nullptr, false);
        g_link.loadFailed = true;
        return false;
    }
    auto* root = RE::NiNode::Create(1);
    root->name = kLinkNodeName;
    auto& m = root->local.rotate;
    // columns: OoT x -> Skyrim -x, OoT y (up) -> Skyrim z, OoT z (Link's forward) -> Skyrim y (the player's forward)
    m.entry[0][0] = -1.0f; m.entry[0][1] = 0.0f; m.entry[0][2] = 0.0f;
    m.entry[1][0] = 0.0f;  m.entry[1][1] = 0.0f; m.entry[1][2] = 1.0f;
    m.entry[2][0] = 0.0f;  m.entry[2][1] = 1.0f; m.entry[2][2] = 0.0f;
    root->local.scale = g_settings.scale / kModelUnits;
    root->AttachChild(model, true);
    player3D->AttachChild(root, true);
    g_link.root.reset(root);
    g_link.joints.assign(count, nullptr);
    int missing = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::string name(JointName(i), strnlen(JointName(i), ootbridge::kJointNameLen));
        g_link.joints[i] = model->GetObjectByName(RE::BSFixedString(name.c_str()));
        missing += g_link.joints[i] ? 0 : 1;
    }
    // cloth setup
    g_link.bind.assign(count, RE::NiTransform{});
    g_link.parent.assign(count, -1);
    g_link.tip.assign(count, RE::NiPoint3{});
    g_link.isCloth.assign(count, 0);
    g_link.pt.assign(count, RE::NiPoint3{});
    g_link.prev.assign(count, RE::NiPoint3{});
    g_link.ptValid.assign(count, 0);
    g_link.world.assign(count, RE::NiTransform{});
    std::unordered_map<RE::NiAVObject*, int> indexOf;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (g_link.joints[i]) {
            indexOf[g_link.joints[i]] = static_cast<int>(i);
            g_link.bind[i] = g_link.joints[i]->local;
        }
    }
    int cloth = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        auto* node = g_link.joints[i];
        if (!node) {
            continue;
        }
        if (auto it = indexOf.find(node->parent); it != indexOf.end()) {
            g_link.parent[i] = it->second;
        }
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        if (g_link.parent[i] >= 0 && g_link.parent[i] >= static_cast<int>(i)) {
            spdlog::warn("joint {} comes before its parent: cloth off", i);
            g_link.isCloth.assign(count, 0);
            return true;
        }
        if (!g_link.joints[i] || !IsClothBoneName(JointName(i))) {
            continue;
        }
        RE::NiPoint3 tip{};
        for (std::uint32_t c = i + 1; c < count; ++c) {  // first child with a real offset
            if (g_link.parent[c] == static_cast<int>(i) && g_link.bind[c].translate.Length() > 0.3f) {
                tip = g_link.bind[c].translate;
                break;
            }
        }
        if (tip.Length() < 0.3f && g_link.bind[i].translate.Length() > 0.3f) {  // a chain's end: carry straight on
            tip = g_link.bind[i].rotate.Transpose() * g_link.bind[i].translate;
        }
        if (tip.Length() >= 0.3f) {
            g_link.tip[i] = tip;
            g_link.isCloth[i] = 1;
            ++cloth;
        }
    }
    // Skyrim-driven mode: which Skyrim bone each mapped joint follows
    g_link.skyNode.assign(count, nullptr);
    g_link.skyK.assign(count, RE::NiMatrix3{});
    g_link.pelvisJoint = -1;
    g_link.skyPelvis = nullptr;
    int rigged = 0;
    for (const auto& e : g_rig) {
        std::uint32_t j = 0;
        while (j < count && e.oot != JointName(j)) ++j;
        auto* sky = player3D->GetObjectByName(RE::BSFixedString(e.sky.c_str()));
        if (j >= count || !sky) {
            continue;
        }
        g_link.skyNode[j] = sky;
        g_link.skyK[j] = e.K;
        ++rigged;
        if (e.oot == "Skl_Root") {
            g_link.pelvisJoint = static_cast<int>(j);
            g_link.skyPelvis = sky;
        }
    }
    spdlog::info("OoT model attached: {} joints, {} not in the NIF, {} cloth bones, {} follow Skyrim bones when Skyrim "
                 "animates", count, missing, cloth, rigged);
    return true;
}

// OoT turns Link freely (running toward the camera, quick 180s); Skyrim's player turning can lag or refuse. The
// model's root turns by whatever is left between the heading Link's facing maps to and the player's actual heading.
void FaceLikeLink(RE::PlayerCharacter* player) {
    float d = 0.0f;
    const ootbridge::GuestState& guest = g_guest;  // last good copy, refreshed by MainThreadTick
    if (!g_link.skyrimDrives && g_engaged && g_guestAlive && (guest.status & ootbridge::guest_status::kLinkFound)) {
        d = ootmap::WrapAngle(g_map.Heading(guest.linkFacing) - player->GetAngleZ());
    }
    // heading d turns forward (0, 1) to (sin d, cos d): columns x -> (cos d, -sin d), y -> (sin d, cos d)
    const float c = std::cos(d), sn = std::sin(d);
    const float turn[3][3] = {{c, sn, 0.0f}, {-sn, c, 0.0f}, {0.0f, 0.0f, 1.0f}};
    // base: OoT x -> Skyrim -x, OoT y (up) -> Skyrim z, OoT z (Link's forward) -> Skyrim y
    const float base[3][3] = {{-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}};
    auto& m = g_link.root->local.rotate;
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) {
            m.entry[r][k] = turn[r][0] * base[0][k] + turn[r][1] * base[1][k] + turn[r][2] * base[2][k];
        }
    }
}

// Every joint back to the model's bind (OoT's rest pose): the base for the Skyrim-driven mode without an OoT pose.
void ApplyBindPose() {
    for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
        if (g_link.joints[i]) {
            g_link.joints[i]->local = g_link.bind[i];
        }
    }
}

#include "mantle_pose.inl"  // ledge mantle: the climb clip blended over the live pose (2026-11-25)
#include "swim_pose.inl"    // swimming: the remake's swim clips over the live pose (2026-11-26)
#include "rider_pose.inl"   // riding: the remake's rider clips on Link's model, on the saddle (2026-11-29)
#include "glide_pose.inl"   // gliding: the hang under the Paraglider's glider on Link's model (2026-11-29)
#include "freeclimb_pose.inl"  // FreeClimb: the remake's Wall_Climb clips on Link's model (2026-11-29)
#include "animated_interactions.inl"  // Animated Interactions fixed for 1.7.104 and used by follow's A; Link's door / chest clips (2026-11-29)
#include "damage_flash.inl"  // OoT's red flash on Link when he is hurt; Settings tab toggle (2026-12-01)
#include "hit_react.inl"  // OoT's hit reactions by damage type; OoT's knockdown in place of Skyrim's ragdoll (2026-11-30)
#include "link_freeze.inl"  // a paralysis on the player freezes OoT's Link (the ReDead's scream); a heavy slow walks him (2026-11-30)

// ---- arm jitter probe (2026-11-28) ----
// User: young Link's pulling arm "was jerking back and forth non stop" with the slingshot or boomerang - "its not on
// the oot side its on the skyrim side". While a child tool is out, each frame's arm joint locals are sampled after each
// stage that can write them (0 OoT's streamed pose, 1 the climb / swim overlays, 2 the item overlays, 3 after cloth and
// gear); every 0.5 s the joint that moved most is logged per stage as travel (sum of frame-to-frame turns) / net (start
// to end), with the child tool flags. A stage whose travel jumps far above its net is where the jerking comes from.
namespace armprobe {
constexpr const char* kJoints[] = {"Clavicle_R", "Arm_1_R", "Arm_2_R", "Wrist_R", "Clavicle_L", "Arm_1_L", "Arm_2_L", "Wrist_L"};
constexpr int kJ = 8, kStages = 4;
constexpr const char* kStageNames[kStages] = {"stream", "mantle/swim", "item overlays", "cloth+gear"};
int g_idx[kJ];
std::size_t g_idxFor = static_cast<std::size_t>(-1);
RE::NiMatrix3 g_prev[kStages][kJ], g_first[kStages][kJ];
bool g_have[kStages] = {};
float g_travel[kStages][kJ] = {};
Clock::time_point g_windowStart{};
bool g_on = false;

float Angle(const RE::NiMatrix3& a, const RE::NiMatrix3& b) {
    float tr = 0.0f;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) tr += a.entry[r][c] * b.entry[r][c];  // trace(A^T B)
    return std::acos(std::clamp((tr - 1.0f) * 0.5f, -1.0f, 1.0f)) * 57.29578f;
}

bool Active() {
    return g_linkChild && (itemtools::ChildToolInHand() || itemtools::BoomerangInHand() || itemtools::BoomerangAiming());
}

void Sample(int stage) {
    if (stage == 0) g_on = Active();
    if (!g_on) return;
    if (g_idxFor != g_link.joints.size()) {
        g_idxFor = g_link.joints.size();
        for (int k = 0; k < kJ; ++k) {
            g_idx[k] = -1;
            for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
                if (std::strncmp(JointName(static_cast<std::uint32_t>(i)), kJoints[k], ootbridge::kJointNameLen) == 0) {
                    g_idx[k] = static_cast<int>(i);
                    break;
                }
            }
        }
        std::memset(g_have, 0, sizeof(g_have));
    }
    for (int k = 0; k < kJ; ++k) {
        auto* node = g_idx[k] >= 0 ? g_link.joints[g_idx[k]] : nullptr;
        if (!node) continue;
        const auto& m = node->local.rotate;
        if (!g_have[stage]) {
            g_first[stage][k] = m;
        } else {
            g_travel[stage][k] += Angle(g_prev[stage][k], m);
        }
        g_prev[stage][k] = m;
    }
    g_have[stage] = true;
}

void Flush() {
    const auto now = Clock::now();
    if (!g_on) {
        g_windowStart = {};
        std::memset(g_have, 0, sizeof(g_have));
        std::memset(g_travel, 0, sizeof(g_travel));
        return;
    }
    if (g_windowStart.time_since_epoch().count() == 0) g_windowStart = now;
    if (now - g_windowStart < std::chrono::milliseconds(500)) return;
    int worst = 0;
    for (int k = 1; k < kJ; ++k) {
        if (g_travel[kStages - 1][k] > g_travel[kStages - 1][worst]) worst = k;
    }
    std::string stages;
    for (int s = 0; s < kStages; ++s) {
        const float net = g_have[s] && g_idx[worst] >= 0 ? Angle(g_first[s][worst], g_prev[s][worst]) : 0.0f;
        stages += fmt::format("{}{} {:.0f}/{:.0f}", s ? ", " : "", kStageNames[s], g_travel[s][worst], net);
    }
    float st = 0.0f;
    const int sling = itemtools::SlingAnim(st);
    spdlog::info("arm probe: {} travel/net deg over 0.5 s: {} | sling phase {} t {:.2f}, boomerang aiming {} in hand {}, "
                 "aim view {}", kJoints[worst], stages, sling, st, itemtools::BoomerangAiming(),
                 itemtools::BoomerangInHand(), aimcam::Aiming());
    g_windowStart = now;
    std::memset(g_have, 0, sizeof(g_have));
    std::memset(g_travel, 0, sizeof(g_travel));
}
}  // namespace armprobe

RE::NiMatrix3 FromTo(const RE::NiPoint3& a, const RE::NiPoint3& b);  // below
RE::NiNode* LinkJoint(const char* name);                              // below

// Feet on Skyrim's ground (user, 2026-11-29: "in certain areas of the map link isnt correctly placed on the ground and
// floats slightly above", screenshot: on a sloping rock). OoT's pose is made on the safe field's flat floor, so on a
// slope one foot hangs over the ground and Link stands on the model root's single ground point. Here, after the pose:
// the ground under each foot (between ankle and toe) against the root's height; the whole model goes down to the lower
// foot's ground (up to 45 units; up 15 over a dip) and the other leg bends to put its foot on its own ground (a
// two-bone IK on Leg_1 / Leg_2, keeping the knee's bend plane). Eased over ~0.1 s; off while falling, jumping,
// swimming or climbing (the offsets ease back to nothing).
namespace footplant {
float g_rootDz = 0.0f, g_lift[2] = {0.0f, 0.0f};
Clock::time_point g_last{};

void RotateWorld(RE::NiAVObject* node, const RE::NiMatrix3& delta) {
    const RE::NiMatrix3 pw = node->parent ? node->parent->world.rotate : RE::NiMatrix3{};
    node->local.rotate = pw.Transpose() * (delta * node->world.rotate);
    RE::NiUpdateData u{};
    node->Update(u);
}

void Leg(const char* hipName, const char* kneeName, const char* ankleName, const RE::NiPoint3& target,
         const RE::NiPoint3& forward) {
    auto* hip = LinkJoint(hipName);
    auto* knee = LinkJoint(kneeName);
    auto* ankle = LinkJoint(ankleName);
    if (!hip || !knee || !ankle) return;
    const RE::NiPoint3 S = hip->world.translate, E = knee->world.translate, W = ankle->world.translate;
    const float a = (E - S).Length(), b = (W - E).Length();
    if (a < 1e-3f || b < 1e-3f) return;
    RE::NiPoint3 st = target - S;
    const float d = std::clamp(st.Length(), std::abs(a - b) + 0.01f, a + b - 0.01f);
    st.Unitize();
    RE::NiPoint3 perp = (E - S) - st * (E - S).Dot(st);  // the knee's own bend plane
    if (perp.Unitize() < 1e-4f) {
        perp = forward - st * forward.Dot(st);
        if (perp.Unitize() < 1e-4f) return;
    }
    const float cosA = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
    const RE::NiPoint3 E2 = S + (st * cosA + perp * std::sqrt(1.0f - cosA * cosA)) * a;
    RE::NiPoint3 from = E - S, to = E2 - S;
    if (from.Unitize() < 1e-4f || to.Unitize() < 1e-4f) return;
    const RE::NiMatrix3 ankleRot = ankle->world.rotate;  // the foot keeps its turn in the world
    RotateWorld(hip, FromTo(from, to));
    RE::NiPoint3 f2 = ankle->world.translate - knee->world.translate, t2 = target - knee->world.translate;
    if (f2.Unitize() > 1e-4f && t2.Unitize() > 1e-4f) RotateWorld(knee, FromTo(f2, t2));
    RotateWorld(ankle, ankleRot * ankle->world.rotate.Transpose());
}

float GroundUnderFoot(RE::PlayerCharacter* player, const char* ankleName, const char* toeName, float rootZ, bool& ok) {
    ok = false;
    auto* ankle = LinkJoint(ankleName);
    auto* toe = LinkJoint(toeName);
    if (!ankle) return 0.0f;
    RE::NiPoint3 p = ankle->world.translate;
    if (toe) p = (p + toe->world.translate) * 0.5f;
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return 0.0f;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float top = rootZ + 60.0f, bottom = rootZ - 80.0f;
    const float f = CastIgnoringActors(world, filter, {p.x, p.y, top}, {p.x, p.y, bottom});
    if (f > 1.0f) return 0.0f;
    ok = true;
    return top + (bottom - top) * f - rootZ;
}

void Apply(bool active) {
    const auto now = Clock::now();
    const float dt = g_last.time_since_epoch().count() == 0 ? 0.0f
                                                          : std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.1f);
    g_last = now;
    auto* player = RE::PlayerCharacter::GetSingleton();
    float wantRoot = 0.0f, wantLift[2] = {0.0f, 0.0f};
    // aiming a tool and standing still (2026-11-30: "link is still bobbing up and down when aiming the hookshot"): Link
    // turns with the aim, his feet sweep over uneven ground and the body rode up and down with what was under them -
    // the offsets stay as they were until he moves or the aim ends
    static bool held = false;
    const bool hold = active && aimcam::Aiming() && g_linkSpeed < 0.3f;
    bool measure = active && player && g_link.root;
    if (hold && held) {  // the first frame of the aim measures once more; then the offsets are kept
        wantRoot = g_rootDz;
        wantLift[0] = g_lift[0];
        wantLift[1] = g_lift[1];
        measure = false;
    }
    held = hold;
    if (measure) {
        const float rootZ = g_link.root->world.translate.z;
        bool okL = false, okR = false;
        float dL = GroundUnderFoot(player, "Ankle_L", "Toe_L", rootZ, okL);
        float dR = GroundUnderFoot(player, "Ankle_R", "Toe_R", rootZ, okR);
        if (!okL) dL = 0.0f;
        if (!okR) dR = 0.0f;
        dL = std::clamp(dL, -45.0f, 45.0f);
        dR = std::clamp(dR, -45.0f, 45.0f);
        wantRoot = std::clamp(std::min(dL, dR), -45.0f, 15.0f);
        wantLift[0] = std::clamp(dL - wantRoot, 0.0f, 45.0f);
        wantLift[1] = std::clamp(dR - wantRoot, 0.0f, 45.0f);
    }
    // eased over ~0.2 s, and changes under 2 units left alone (a foot's ray flicking between two surfaces of a rock)
    const float k = std::min(1.0f, dt * 6.0f);
    if (active && std::abs(wantRoot - g_rootDz) < 2.0f) wantRoot = g_rootDz;
    g_rootDz += (wantRoot - g_rootDz) * k;
    for (int i = 0; i < 2; ++i) g_lift[i] += (wantLift[i] - g_lift[i]) * k;
    if (std::abs(g_rootDz) < 0.05f && g_lift[0] < 0.05f && g_lift[1] < 0.05f) return;
    const float ps = g_link.root->parent && g_link.root->parent->world.scale > 1e-4f ? g_link.root->parent->world.scale : 1.0f;
    g_link.root->local.translate.z += g_rootDz / ps;  // world units in the parent's frame (Skyrim's z is up there too)
    RE::NiUpdateData u{};
    g_link.root->Update(u);
    const float yaw = player ? player->GetAngleZ() : 0.0f;
    const RE::NiPoint3 fwd{std::sin(yaw), std::cos(yaw), 0.0f};
    const char* legs[2][3] = {{"Leg_1_L", "Leg_2_L", "Ankle_L"}, {"Leg_1_R", "Leg_2_R", "Ankle_R"}};
    for (int i = 0; i < 2; ++i) {
        if (g_lift[i] < 0.5f) continue;
        auto* ankle = LinkJoint(legs[i][2]);
        if (!ankle) continue;
        Leg(legs[i][0], legs[i][1], legs[i][2], ankle->world.translate + RE::NiPoint3{0.0f, 0.0f, g_lift[i]}, fwd);
    }
    g_link.root->Update(u);
}
}  // namespace footplant

// Skirt lift (user, 2026-11-29, vestless Simple Tunic: "links legs ... are clipping through the tunic when moving",
// screenshot walking up a slope). OoT's clips key the skirt's top ring (Ph_SkirtAdult_1_* / child Ph_Skirt_1_*) to
// lift with the thighs, and its cloth's reference mesh follows those bones; the bridge streams them, so OoT's own steps
// are covered. A thigh swing OoT didn't make (the foot IK above on slopes, mantle/swim/item overlays) got no lift, the
// cloth's thigh capsules alone can't push the coarse skirt out, and the thigh came through the front (reproduced
// offline, work/simpletunic/clip_eval.py; the vest used to hide it). So: each thigh's forward swing as OoT streamed it
// (Capture, before the overlays) against the final one (Apply, after the foot IK); the extra swing turns the ring bones
// about Link's side axis with the gains fitted to OoT's Move_Run/Move_Walk keys (lift = gL * dL + gR * dR, in degrees;
// front panels ~0.9 with their own thigh, centre 0.41 with each, back panels drop 0.45). The cloth runs after this.
namespace skirtlift {
float g_oot[2] = {0.0f, 0.0f};
bool g_captured = false;

struct Gain {
    const char* suffix;
    float l, r;
};
constexpr Gain kGains[] = {{"Front", 0.41f, 0.41f},     {"Front_A_L", 0.90f, -0.20f}, {"Front_A_R", -0.20f, 0.90f},
                           {"Front_B_L", 0.90f, -0.20f}, {"Front_B_R", -0.20f, 0.90f}, {"L", 0.12f, -0.40f},
                           {"R", -0.40f, 0.12f},         {"Back", -0.45f, -0.45f},     {"Back_A_L", -0.45f, -0.45f},
                           {"Back_A_R", -0.45f, -0.45f}, {"Back_B_L", -0.45f, -0.45f}, {"Back_B_R", -0.45f, -0.45f}};

// a joint's transform in Link's model frame (OoT axes: Y up, +Z forward), from the local transforms up to the root
RE::NiTransform ToModel(RE::NiAVObject* n) {
    RE::NiTransform t = n->local;
    for (auto* p = n->parent; p && p != g_link.root.get(); p = p->parent) {
        RE::NiTransform c;
        c.rotate = p->local.rotate * t.rotate;
        c.translate = p->local.translate + p->local.rotate * (t.translate * p->local.scale);
        c.scale = p->local.scale * t.scale;
        t = c;
    }
    return t;
}

// forward swing of each thigh (hip -> knee) in degrees, 0 = straight down; false if a leg joint is missing
bool Thighs(float out[2]) {
    const char* legs[2][2] = {{"Leg_1_L", "Leg_2_L"}, {"Leg_1_R", "Leg_2_R"}};
    for (int i = 0; i < 2; ++i) {
        auto* hip = LinkJoint(legs[i][0]);
        auto* knee = LinkJoint(legs[i][1]);
        if (!hip || !knee) return false;
        const RE::NiPoint3 d = ToModel(knee).translate - ToModel(hip).translate;
        out[i] = std::atan2(d.z, -d.y) * 57.2957795f;
    }
    return true;
}

void Capture() { g_captured = g_settings.skirtLift && Thighs(g_oot); }

void Apply() {
    float now[2];
    if (!g_captured || !Thighs(now)) return;
    g_captured = false;
    const float dL = std::max(now[0], 0.0f) - std::max(g_oot[0], 0.0f);
    const float dR = std::max(now[1], 0.0f) - std::max(g_oot[1], 0.0f);
    if (std::abs(dL) < 0.5f && std::abs(dR) < 0.5f) return;
    const std::string prefix = g_linkChild ? "Ph_Skirt_1_" : "Ph_SkirtAdult_1_";
    for (const auto& gn : kGains) {
        auto* bone = LinkJoint((prefix + gn.suffix).c_str());
        if (!bone || !bone->parent) continue;
        const float a = std::clamp(gn.l * dL + gn.r * dR, -60.0f, 75.0f) / 57.2957795f;
        // about the model's side axis, so a downward panel swings forward: Rx(-a)
        RE::NiMatrix3 rx;
        rx.entry[0][0] = 1.0f; rx.entry[0][1] = 0.0f; rx.entry[0][2] = 0.0f;
        rx.entry[1][0] = 0.0f; rx.entry[1][1] = std::cos(a); rx.entry[1][2] = std::sin(a);
        rx.entry[2][0] = 0.0f; rx.entry[2][1] = -std::sin(a); rx.entry[2][2] = std::cos(a);
        const RE::NiMatrix3 pm = ToModel(bone->parent).rotate;
        bone->local.rotate = pm.Transpose() * (rx * (pm * bone->local.rotate));
    }
    RE::NiUpdateData u{};
    g_link.root->Update(u);
}
}  // namespace skirtlift

// OoT's poses come at OoT's frame rate (the user's Longshot cap, 60), Skyrim draws faster (2026-11-30: "link seems to be
// displaying at a lower framerate than what is skyrim is actually playing at"): each new pose is reached over the gap
// that brought it, from the one before - Link drawn up to one OoT frame behind, moving every Skyrim frame. A gap over
// kPoseBlendMaxGap (a stall, a load) or a new joint count shows the new pose at once.
ootbridge::PoseJoint g_posePrev[ootbridge::kMaxJoints], g_poseCur[ootbridge::kMaxJoints];
std::uint32_t g_poseBlendCount = 0;
std::chrono::steady_clock::time_point g_poseCurAt{};
float g_poseGap = 0.0f;  // s between the last two poses (0: no blend)
constexpr float kPoseBlendMaxGap = 0.1f;

void BlendLivePose(std::uint32_t count, bool newPose, std::chrono::steady_clock::time_point now) {
    if (count == 0 || count > ootbridge::kMaxJoints) {
        g_poseBlendCount = 0;
        return;
    }
    if (newPose) {
        const float gap = g_poseCurAt.time_since_epoch().count() == 0 ? 1.0f
                                                                       : std::chrono::duration<float>(now - g_poseCurAt).count();
        if (g_poseBlendCount == count && gap <= kPoseBlendMaxGap) {
            std::memcpy(g_posePrev, g_poseCur, count * sizeof(ootbridge::PoseJoint));
            g_poseGap = std::max(gap, 0.004f);
        } else {
            std::memcpy(g_posePrev, g_poseJoints, count * sizeof(ootbridge::PoseJoint));
            g_poseGap = 0.0f;
        }
        std::memcpy(g_poseCur, g_poseJoints, count * sizeof(ootbridge::PoseJoint));
        g_poseCurAt = now;
        g_poseBlendCount = count;
    }
    if (g_poseBlendCount != count) return;
    const float u = g_poseGap > 0.0f ? std::clamp(std::chrono::duration<float>(now - g_poseCurAt).count() / g_poseGap, 0.0f, 1.0f)
                                     : 1.0f;
    if (u >= 1.0f) {
        std::memcpy(g_poseJoints, g_poseCur, count * sizeof(ootbridge::PoseJoint));
        return;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto& a = g_posePrev[i];
        const auto& b = g_poseCur[i];
        auto& o = g_poseJoints[i];
        RE::NiMatrix3 ma, mb;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                ma.entry[r][c] = a.rot[r][c];
                mb.entry[r][c] = b.rot[r][c];
            }
        }
        const RE::NiMatrix3 m = QuatToMat(Nlerp(MatToQuat(ma), MatToQuat(mb), u));
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) o.rot[r][c] = m.entry[r][c];
        }
        for (int k = 0; k < 3; ++k) {
            o.pos[k] = a.pos[k] + (b.pos[k] - a.pos[k]) * u;
            o.scale[k] = a.scale[k] + (b.scale[k] - a.scale[k]) * u;
        }
    }
}

void ApplyLinkPose(std::uint32_t count) {
    if (!g_link.poseNamesOk) {
        ApplyBindPose();
        RE::NiUpdateData update{};
        g_link.root->Update(update);
        return;
    }
    const std::uint32_t n = std::min<std::uint32_t>(count, static_cast<std::uint32_t>(g_link.joints.size()));
    for (std::uint32_t i = 0; i < n; ++i) {
        auto* node = g_link.joints[i];
        if (!node) {
            continue;
        }
        const auto& j = g_poseJoints[i];
        auto& t = node->local;
        // a joint with a NaN / absurd value keeps its bind: NaN in a node's transform (and so its bounds) can take the
        // renderer down (2026-11-27: the child swap crashed one frame after the child model attached, no log after)
        bool sane = true;
        for (const float v : {j.rot[0][0], j.rot[0][1], j.rot[0][2], j.rot[1][0], j.rot[1][1], j.rot[1][2], j.rot[2][0],
                              j.rot[2][1], j.rot[2][2], j.pos[0], j.pos[1], j.pos[2], j.scale[0], j.scale[1], j.scale[2]}) {
            sane = sane && std::isfinite(v) && std::abs(v) < 1.0e4f;
        }
        if (!sane) {
            static std::set<std::uint32_t> warned;
            if (warned.size() < 64 && warned.insert(i).second) {
                spdlog::warn("pose: joint {} ({}) has a non-finite or huge value; kept at its bind", i, JointName(i));
            }
            t = g_link.bind[i];
            continue;
        }
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                t.rotate.entry[r][c] = j.rot[r][c];
            }
        }
        t.translate = {j.pos[0] * kModelUnits, j.pos[1] * kModelUnits, j.pos[2] * kModelUnits};
        const float sc = (j.scale[0] + j.scale[1] + j.scale[2]) / 3.0f;
        t.scale = sc > 1e-4f ? sc : 1.0f;
    }
    skirtlift::Capture();  // the thighs as OoT streamed them, before the overlays and the foot IK
    armprobe::Sample(0);
    MantleOverlay();
    swim::PoseOverlay();
    armprobe::Sample(1);
    itemmodels::PoseOverlays();
    paraglide::PoseOverlay();  // gliding: hanging under the glider (glide_pose.inl)
    freeclimb::PoseOverlay();  // on a wall with FreeClimb: the remake's Wall_Climb clips (freeclimb_pose.inl)
    animint::PoseOverlay();    // Link's own door push / chest opening (animated_interactions.inl)
    ootlift::PoseOverlay();    // lifting, carrying, throwing pots and barrels (lift_throw.inl)
    hitreact::PoseOverlay();   // hit reactions, last: frozen holds everything above (hit_react.inl)
    armprobe::Sample(2);
    const bool climbing = g_mantle.active || g_mantle.blend > 0.0f || freeclimb::OverlayActive();  // the climb carries the height itself
    // OoT jump (UpdateJumpLift), Skyrim units in the player's frame (scaled by the hitbox: player_hitbox.inl); on a
    // FreeClimb wall, moved along his facing so his hands are on it
    const float ps = g_link.root->parent && g_link.root->parent->world.scale > 1e-4f ? g_link.root->parent->world.scale : 1.0f;
    const RE::NiPoint3 fcOff = freeclimb::ModelOffset();  // on a FreeClimb wall / over its top (freeclimb_pose.inl)
    g_link.root->local.translate = {fcOff.x, fcOff.y,
                                    fcOff.z + (g_engaged && !climbing && !swim::Active() ? g_jumpLift / ps : 0.0f)};
    RE::NiUpdateData update{};
    g_link.root->Update(update);
    paraglide::PlaceGlider();  // the glider over his hands, now that they have their world positions
    ootlift::PlaceHeld();      // the pot / barrel between his hands, and the ones in the air (lift_throw.inl)
    footplant::Apply(g_engaged && !climbing && !swim::Active() && !g_fall.active && g_jumpLift < 1.0f && !hitreact::Grounded());
    skirtlift::Apply();  // the skirt's top ring turns with any extra thigh swing (before the cloth step)
}

// Skyrim animates the body (chair, bed, crafting, horse, or follow off): every mapped OoT joint takes the world
// rotation of the Skyrim bone it follows times its offset (tools/make_sky2oot.py: W_oot = W_sky * K); the pelvis goes
// where Skyrim's pelvis is (lowered for Link's shorter legs unless seated). Other joints (face, cloth, finger ends)
// keep their local pose, so their OoT animation or rest pose rides along.
// upperOnly (2026-11-29, Animated Interactions' clips while Link walks): only the joints that follow Skyrim's spine,
// neck, head, clavicles, arms, hands and fingers; the hips and legs keep OoT's pose, the root its height.
bool SkyUpperBone(const RE::NiAVObject* sky) {
    const std::string_view n = sky && sky->name.c_str() ? sky->name.c_str() : "";
    for (const char* k : {"Spine", "Neck", "Head", "Clavicle", "Arm", "Hand", "Finger"}) {
        if (n.find(k) != std::string_view::npos) return true;
    }
    return false;
}

void ApplySkyrimPose(bool seated, bool upperOnly = false) {
    if (!upperOnly) {
        paraglide::HideGlider();  // no follow, no glide
        g_link.root->local.translate = {0.0f, 0.0f, 0.0f};  // no OoT jump lift while Skyrim animates the body
    }
    const auto n = static_cast<std::uint32_t>(g_link.joints.size());
    const float dz = seated ? 0.0f : g_pelvisDz * g_link.root->world.scale;
    for (std::uint32_t i = 0; i < n; ++i) {
        auto* node = g_link.joints[i];
        if (!node) {
            continue;
        }
        const int pi = g_link.parent[i];
        const RE::NiTransform& pw = pi >= 0 ? g_link.world[pi] : node->parent->world;
        RE::NiTransform w = pw * node->local;
        if (auto* sky = g_link.skyNode[i]; sky && (!upperOnly || SkyUpperBone(sky))) {
            w.rotate = sky->world.rotate * g_link.skyK[i];
            if (static_cast<int>(i) == g_link.pelvisJoint && g_link.skyPelvis) {
                w.translate = g_link.skyPelvis->world.translate + RE::NiPoint3{0.0f, 0.0f, dz};
            }
            node->local = pw.Invert() * w;
        }
        g_link.world[i] = w;
    }
    RE::NiUpdateData update{};
    g_link.root->Update(update);
}

// Rotation turning unit vector a onto unit vector b (column vectors).
RE::NiMatrix3 FromTo(const RE::NiPoint3& a, const RE::NiPoint3& b) {
    RE::NiPoint3 axis = a.Cross(b);
    const float sn = axis.Length();
    const float cs = std::clamp(a.Dot(b), -1.0f, 1.0f);
    RE::NiMatrix3 r;  // identity
    if (sn < 1e-6f) {
        return r;
    }
    axis = axis / sn;
    const float x = axis.x, y = axis.y, z = axis.z, t = 1.0f - cs;
    r.entry[0][0] = cs + x * x * t;     r.entry[0][1] = x * y * t - z * sn; r.entry[0][2] = x * z * t + y * sn;
    r.entry[1][0] = y * x * t + z * sn; r.entry[1][1] = cs + y * y * t;     r.entry[1][2] = y * z * t - x * sn;
    r.entry[2][0] = z * x * t - y * sn; r.entry[2][1] = z * y * t + x * sn; r.entry[2][2] = cs + z * z * t;
    return r;
}

// OoT simulates Link's cloth bones (cap, skirt, sleeves, hair...) after the pose we read, so they arrive at their rest
// pose. Each such bone gets its own spring tip here, measured against the ANIMATED pose: it lags behind its own
// motion, sags a little and is pulled back to rest; its swing is applied as a turn in its own frame, so a chain still
// bends as a whole (the small angles add up). The first version chased targets that moved with the already-simulated
// parent: down the cap's 7-bone chain the wobbles fed each other and the cap spun by itself while Link stood still
// (reproduced offline: tools/cloth_sim_test.py). Bones OoT's animation moves keep the animation.
void SimulateCloth(std::uint32_t count, float dt, bool poseValid) {
    if (!g_settings.cloth || g_link.isCloth.size() != count || dt <= 0.0f) {
        return;
    }
    dt = std::min(dt, 0.05f);
    const float pull = 1.0f - std::exp(-g_settings.clothStiffness * dt);
    const float keep = std::exp(-g_settings.clothDamping * dt);
    const float worldScale = g_link.root->world.scale;
    const RE::NiPoint3 gravity{0.0f, 0.0f, -9.81f * kModelUnits * worldScale * g_settings.clothGravity * dt * dt};
    const float maxAngle = g_settings.clothMaxAngle * 3.14159265f / 180.0f;
    const float cosMax = std::cos(maxAngle), sinMax = std::sin(maxAngle);
    bool changed = false;
    for (std::uint32_t i = 0; i < count; ++i) {
        auto* node = g_link.joints[i];
        if (!node) {
            continue;
        }
        const int pi = g_link.parent[i];
        // animated world (the pose as OoT sent it; locals are only changed below for this very bone)
        const RE::NiTransform& pa = pi >= 0 ? g_link.world[pi] : node->parent->world;
        const RE::NiTransform a = pa * node->local;
        g_link.world[i] = a;
        if (!g_link.isCloth[i]) {
            continue;
        }
        const auto& j = g_poseJoints[i];
        const auto& bind = g_link.bind[i];
        float diff = 0.0f;
        for (int r = 0; poseValid && r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                diff = std::max(diff, std::abs(j.rot[r][c] - bind.rotate.entry[r][c]));
            }
        }
        if (diff >= 2e-4f) {  // OoT's animation moves this one: keep it
            g_link.ptValid[i] = 0;
            continue;
        }
        const RE::NiPoint3 origin = a.translate;
        const RE::NiPoint3 target = a * g_link.tip[i];
        RE::NiPoint3 restDir = target - origin;
        const float len = restDir.Length();
        if (len < 1e-4f) {
            continue;
        }
        restDir = restDir / len;
        auto& p = g_link.pt[i];
        auto& q = g_link.prev[i];
        if (!g_link.ptValid[i] || (p - target).Length() > 4.0f * len + 50.0f) {  // new model, teleport
            p = q = target;
            g_link.ptValid[i] = 1;
        }
        const RE::NiPoint3 vel = (p - q) * keep;
        q = p;
        p = p + vel + (target - p) * pull + gravity;
        RE::NiPoint3 dir = p - origin;
        const float dl = dir.Length();
        if (dl < 1e-4f) {
            p = q = target;
            continue;
        }
        dir = dir / dl;
        const float cs = restDir.Dot(dir);
        if (cs < cosMax) {  // swung too far: hold it at the limit and drop its speed (no flips, no spinning)
            RE::NiPoint3 perp = dir - restDir * cs;
            const float pl = perp.Length();
            dir = pl > 1e-5f ? restDir * cosMax + perp * (sinMax / pl) : restDir;
            p = q = origin + dir * len;
        } else {
            p = origin + dir * len;
        }
        // world-space turn rest -> simulated, expressed in the bone's own (animated) frame
        const RE::NiMatrix3 turn = FromTo(restDir, dir);
        node->local.rotate = node->local.rotate * (a.rotate.Transpose() * turn * a.rotate);
        changed = true;
        ++g_link.simulated;
    }
    if (changed) {
        RE::NiUpdateData update{};
        g_link.root->Update(update);
    }
}

#include "oot_cloth.inl"  // OoT's own cloth (Havok setup from the remake) for the Ph_ bones; SimulateCloth is the fallback

struct GearRider {
    RE::FormID formID = 0;
    int kind = 0;                       // what the copy shows: 1 weapon only, 2 weapon + scabbard, 3 scabbard only, 4 shield
    RE::NiPointer<RE::NiNode> node;
    RE::NiPointer<RE::NiNode> host;     // the Link joint it hangs on (held: a rebuilt Link can't leave it dangling)
    RE::NiPoint3 centre{};              // shields: bound centre in model space (moved onto the mount point)
    bool frontNegZ = false;             // shields: this model's front faces -Z (mounts are made for +Z)
    bool trueScale = false;             // the remake's own model at its real size ("OoTBridgeGear" = "true-scale")
    bool childScaled = false;           // on young Link: ChildGearScale (its name is in ChildScaledGear)
    void Clear() {
        if (node && host) host->DetachChild(node.get());
        node.reset();
        host.reset();
        formID = 0;
        kind = 0;
        frontNegZ = false;
        trueScale = false;
        childScaled = false;
    }
};
GearRider g_riderRight, g_riderScabbard, g_riderLeft, g_riderBow;

RE::NiNode* LinkJoint(const char* name) {
    if (!g_link.root) return nullptr;
    for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
        if (g_link.joints[i] && std::string_view(JointName(static_cast<std::uint32_t>(i))) == name) {
            return g_link.joints[i]->AsNode();
        }
    }
    return nullptr;
}

std::string LowerStr(std::string_view v) {
    std::string out(v);
    for (auto& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

// A private copy of a Skyrim model for Link: no collision, the "skinned" shader flag cleared on unskinned pieces
// (vanilla ground shields carry it and draw nowhere otherwise - TwilightBridge), and the scabbard ("Scb") and blood
// pieces shown or hidden for the kind of copy.
RE::NiNode* MakeGearCopy(const char* path, int kind) {
    auto* model = LoadModelCopy(path);
    if (!model) return nullptr;
    model->name = "OoTBridgeGear";
    model->SetAppCulled(false);
    std::function<void(RE::NiAVObject*)> tidy = [&](RE::NiAVObject* o) {
        if (!o) return;
        o->collisionObject.reset();
        const std::string n = LowerStr(o->name.c_str());
        const bool scabbard = n == "scb" || n.rfind("scb", 0) == 0;
        if (kind != 4) {
            const bool wantScb = kind == 2 || kind == 3;
            if (scabbard) {
                o->SetAppCulled(!wantScb);
            } else if (kind == 3 && o->AsGeometry()) {
                o->SetAppCulled(true);  // scabbard-only copy: every other piece hidden
            }
        }
        if (auto* geo = o->AsGeometry()) {
            auto& rd = geo->GetGeometryRuntimeData();
            auto* shader = rd.shaderProperty.get();
            if (shader && !rd.skinInstance && shader->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kSkinned)) {
                shader->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kSkinned, false);
            }
        }
        if (auto* nn = o->AsNode()) {
            for (auto& ch : nn->GetChildren()) tidy(ch.get());
        }
    };
    tidy(model);
    return model;
}

void PlaceGear(GearRider& r, const GearMount& m) {
    if (!r.node || !g_link.root) return;
    RE::NiMatrix3 rot;
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) rot.entry[a][b] = m.rot[a][b];
    // Link's joints are in his NIF units (Skyrim units x Scale/70 through the root); gear keeps Skyrim's size.
    // (the root's world scale is Scale/70 whatever the player's own scale is: LinkModelFrame keeps it so, hitbox)
    const float rootScale = g_settings.scale / kModelUnits;
    const float sc = r.trueScale ? 1.0f  // already in Link's NIF units (OoT metres x 70)
                                 : g_settings.gearScale * (r.kind == 4 ? g_settings.shieldScale : 1.0f) *
                                       (g_linkChild && r.childScaled ? g_settings.childGearScale : 1.0f) / rootScale;
    if (r.kind == 4 && r.frontNegZ) {  // turn the shield 180 degrees about its own up axis (Y): X and Z reversed
        for (int a = 0; a < 3; ++a) {
            rot.entry[a][0] = -rot.entry[a][0];
            rot.entry[a][2] = -rot.entry[a][2];
        }
    }
    r.node->local.rotate = rot;
    r.node->local.scale = sc;
    r.node->local.translate = m.pos - (rot * r.centre) * sc;
}

void ShowGear(GearRider& r, RE::NiNode* host, RE::TESForm* form, const char* path, int kind, const GearMount& m,
              const char* what) {
    const RE::FormID want = form ? form->GetFormID() : 0;
    if (r.node && (want != r.formID || kind != r.kind || host != r.host.get() || !host)) r.Clear();
    if (r.node) {
        PlaceGear(r, m);
        return;
    }
    if (!form || !host || !path || !*path) return;
    auto* model = MakeGearCopy(path, kind);
    if (!model) {
        static RE::FormID warned = 0;
        if (warned != want) {
            warned = want;
            spdlog::warn("gear: could not load meshes\\{} for {}", path, form->GetName());
        }
        return;
    }
    r.centre = RE::NiPoint3{};
    {
        const std::string name = LowerStr(form->GetName());
        r.childScaled = std::any_of(g_settings.childScaledGear.begin(), g_settings.childScaledGear.end(),
                                    [&](const std::string& k) { return !k.empty() && name.find(k) != std::string::npos; });
    }
    if (auto* ed = model->GetExtraData<RE::NiStringExtraData>("OoTBridgeGear");
        ed && ed->value && std::string_view(ed->value) == "true-scale") {
        r.trueScale = true;  // the remake's own model (tools/export_relics_nifs.py): its real size on Link
        spdlog::info("gear: {} is the remake's own model: held at its real size", form->GetName());
    }
    if (kind == 4) {  // shields: centre the model on the mount point (ground models aren't centred on the grip)
        model->local = RE::NiTransform{};
        RE::NiUpdateData u0{};
        model->Update(u0);
        model->UpdateWorldBound();
        r.centre = model->worldBound.center;
        // Which side is the front? Skyrim shields differ: the iron shield's dome faces +Z, the Blades shield's -Z
        // (user, 2026-11-24: turned to +Z out, both arm and back faced "the wrong direction"). The bulging front
        // pulls the main mesh's bound centre its way (iron +0.6, Blades -4.3, from the NIFs).
        float best = -1.0f, frontZ = 0.0f;
        std::function<void(RE::NiAVObject*)> scan = [&](RE::NiAVObject* o) {
            if (!o || o->GetAppCulled()) return;
            if (o->AsGeometry() && o->worldBound.radius > best) {
                best = o->worldBound.radius;
                frontZ = o->worldBound.center.z;
            }
            if (auto* nn = o->AsNode()) {
                for (auto& ch : nn->GetChildren()) scan(ch.get());
            }
        };
        scan(model);
        r.frontNegZ = frontZ < -1.0f;
        spdlog::info("gear: shield {} front faces {} (main mesh bound centre z {:.2f})", form->GetName(),
                     r.frontNegZ ? "-Z" : "+Z", frontZ);
    }
    host->AttachChild(model, true);
    r.node.reset(model);
    r.host.reset(host);
    r.formID = want;
    r.kind = kind;
    PlaceGear(r, m);
    RE::NiUpdateData u{};
    model->Update(u);
    spdlog::info("gear: {} {} on {} ({})", what, form->GetName(), host->name.c_str(), path);
}

void ClearGear() {
    g_riderRight.Clear();
    g_riderScabbard.Clear();
    g_riderLeft.Clear();
    g_riderBow.Clear();
}
void ClearGearRiders() { ClearGear(); }

bool HeldInHand(RE::TESObjectWEAP* w) {
    if (!w) return false;
    switch (w->GetWeaponType()) {
        case RE::WEAPON_TYPE::kOneHandSword:
        case RE::WEAPON_TYPE::kOneHandDagger:
        case RE::WEAPON_TYPE::kOneHandAxe:
        case RE::WEAPON_TYPE::kOneHandMace:
        case RE::WEAPON_TYPE::kTwoHandSword:
        case RE::WEAPON_TYPE::kTwoHandAxe:
        case RE::WEAPON_TYPE::kStaff:
            return true;
        default:
            return false;  // fists; bows and crossbows come with OoT's bow later
    }
}

// Once per frame while Link's model is shown, after he is posed.
void UpdateLinkGear(RE::PlayerCharacter* player) {
    if (!g_settings.showGear || !player) {
        ClearGear();
        return;
    }
    auto* swordHand = LinkJoint(kSwordJoint);
    auto* shieldHand = LinkJoint(kShieldJoint);
    auto* back = LinkJoint("Spine_2");
    const auto* state = player->AsActorState();
    bool drawn = state && state->IsWeaponDrawn() && !swim::Active();  // swimming: sword and shield on his back
    // While following, the gear shows OoT's sword state the moment the reader sees it (user, 2026-11-24: drawing and
    // sheathing "has a delay before it shows up in links hand/back" - Skyrim's weapon state flips only after its own
    // draw/sheathe animation, ~0.6 s after the sync asked, which itself waited 0.3 s).
    {
        namespace af = ootbridge::guest_action_flags;
        if (g_engaged && g_guestAlive && (g_guest.status & ootbridge::guest_status::kAction) &&
            (g_guest.actionFlags & af::kSwordKnown)) {
            drawn = (g_guest.actionFlags & af::kSwordOut) != 0;
        }
    }

    RE::TESObjectWEAP* weap = nullptr;
    if (auto* w = player->GetEquippedObject(false); w && w->Is(RE::FormType::Weapon)) weap = w->As<RE::TESObjectWEAP>();
    if (!HeldInHand(weap)) weap = nullptr;
    if (!weap) weap = itemtools::SavedMelee();  // the bow took its place in Skyrim's hands: still on Link's back
    if (itemtools::ToolInHand()) {  // OoT's hammer / hookshot in his sword hand: the sword goes on his back
        if (auto* hammer = itemtools::HammerToShow()) {  // no OoT hammer model: a Skyrim stand-in
            weap = hammer;
            drawn = true;
        } else {
            drawn = false;
        }
    }
    const char* weapPath = weap ? weap->GetModel() : nullptr;
    // LT's guard with the sword away (itemtools::GuardTick): the sword stays on his back, only the shield comes out
    const bool shieldOnly = itemtools::ShieldOnly();
    if (itemtools::GuardNoSword()) drawn = false;
    if (itemget::Active()) drawn = false;  // holding a found item up: sword and shield on his back
    // OoT's bow up: the bow in his right hand, sword and shield on his back (as in OoT)
    auto* bow = itemtools::BowToShow();
    if (bow) {
        drawn = false;
        ShowGear(g_riderBow, LinkJoint(g_settings.bowJoint.c_str()), bow, bow->GetModel(), 1, g_settings.bowMount,
                 "bow in hand:");
    } else {
        g_riderBow.Clear();
    }
    if (drawn) {
        ShowGear(g_riderRight, swordHand, weap, weapPath, 1, g_settings.handMount, "weapon in hand:");
        ShowGear(g_riderScabbard, back, weap, weapPath, 3, g_settings.sheathMount, "scabbard on back:");
    } else {
        ShowGear(g_riderRight, back, weap, weapPath, 2, g_settings.sheathMount, "weapon sheathed:");
        g_riderScabbard.Clear();
    }

    // left hand: a shield, or a second one-handed weapon (dual wield)
    RE::TESObjectARMO* shield = nullptr;
    RE::TESObjectWEAP* left = nullptr;
    if (auto* l = player->GetEquippedObject(true)) {
        if (l->Is(RE::FormType::Armor)) shield = l->As<RE::TESObjectARMO>();
        if (l->Is(RE::FormType::Weapon)) left = l->As<RE::TESObjectWEAP>();
    }
    // a two-hander is "equipped" in both hands: the same weapon in the left one isn't a second weapon (2026-11-29:
    // "when switching too a 2h weapon, it show a duplicate of that weapon in links hand" - log: Steel Greatsword on
    // Weapon_L and again as the left-hand weapon on Weapon_R)
    if (left && left == player->GetEquippedObject(false)) left = nullptr;
    if (!shield) {
        if (auto* worn = player->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kShield)) shield = worn;
    }
    if (shield) {
        const char* path = nullptr;
        if (const char* g = shield->worldModels[RE::SEXES::kMale].GetModel(); g && *g) path = g;
        for (auto* aa : shield->armorAddons) {
            if (path || !aa) break;
            if (const char* b = aa->bipedModels[RE::SEXES::kMale].GetModel(); b && *b) path = b;
        }
        const bool onArm = drawn || (shieldOnly && !itemget::Active() && !bow && !swim::Active());
        ShowGear(g_riderLeft, onArm ? shieldHand : back, shield, path, 4, onArm ? g_settings.shieldMount : g_settings.shieldBackMount,
                 onArm ? "shield on arm:" : "shield on back:");
    } else if (left && HeldInHand(left) && drawn) {
        ShowGear(g_riderLeft, shieldHand, left, left->GetModel(), 1, kOffHandMount, "left-hand weapon:");
    } else {
        g_riderLeft.Clear();
    }
    itemmodels::Update(player);
}

// The age switch as a black transition with a full reset (user, 2026-11-27, for the child switch crash: the old model
// was freed and the new one built, posed, clothed and geared in one frame, with everything that hangs on Link
// re-homing at once). Stages: 1 fade to black with the old model frozen (it can't take the other age's pose); 2 black:
// the item pieces and gear dropped, the old model detached (kept alive a while, so nothing can touch freed memory),
// no Link model for a few frames until OoT's new pose is live; 3 black: the new model built and posed by OoT (its
// cloth settles meanwhile), no gear yet; 4 gear back, fade in. OoT itself goes black while it reloads the scene.
struct AgeSwap {
    int stage = 0;  // 0 none, 1..4 as above
    Clock::time_point since{}, began{};
    int frames = 0;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, int>> graveyard;  // detached old roots, frames left to keep
} g_ageSwap;
constexpr float kAgeFadeOut = 0.25f, kAgeFadeIn = 0.35f;
// black from the moment the switch is asked for (2026-11-29: "the black screen ... should happen sooner and last longer
// so players dont see the skyrim model at all or link being resized" - the fade began only when OoT's new pose came in,
// ~7 s after the hotkey, and the old model, Skyrim's body and the resize showed meanwhile); off again after 12 s if the
// switch never comes
Clock::time_point g_agePreBlackAt{};
float AgePreBlack() {
    if (g_agePreBlackAt.time_since_epoch().count() == 0) return 0.0f;
    const float t = std::chrono::duration<float>(Clock::now() - g_agePreBlackAt).count();
    if (t > 12.0f) {
        g_agePreBlackAt = {};
        spdlog::warn("age switch: asked 12 s ago and nothing came; screen back");
        return 0.0f;
    }
    return std::clamp(t / kAgeFadeOut, 0.0f, 1.0f);
}
constexpr int kAgeEmptyFrames = 8, kAgePoseFrames = 12;

void AgeSwapTo(int stage, const std::string& what) {
    g_ageSwap.stage = stage;
    g_ageSwap.since = Clock::now();
    g_ageSwap.frames = 0;
    spdlog::info("age switch: {}", what);
}

float AgeSwapT() { return std::chrono::duration<float>(Clock::now() - g_ageSwap.since).count(); }

// Once per Skyrim frame, right after the player updates (main thread).
#include "player_hitbox.inl"  // the player's Skyrim scale = Link's height while following: capsule, hit shapes (2026-11-29)
#include "underwater_compat.inl"  // Underwater NG / Underwater Bubbles: bubbles from Link's head, Deep Lungs, swim speed (2026-12-01)

void LinkModelFrame(RE::PlayerCharacter* player, float dt) {
    // detached old models are let go 1.5 s after the switch, when nothing can still be holding them
    for (auto& e : g_ageSwap.graveyard) --e.second;
    std::erase_if(g_ageSwap.graveyard, [](const auto& e) { return e.second <= 0; });
    if (g_ageSwap.stage == 0 && g_agePreBlackAt.time_since_epoch().count() != 0) {
        g_screenBlack = AgePreBlack();  // asked for: black already, while OoT switches
        if (g_agePreBlackAt.time_since_epoch().count() == 0) g_screenBlack = 0.0f;
    }
    if (g_ageSwap.stage) {
        ++g_ageSwap.frames;
        if (Clock::now() - g_ageSwap.began > std::chrono::seconds(8)) {  // never leave the screen black
            spdlog::warn("age switch: took over 8 s (stage {}); screen back", g_ageSwap.stage);
            g_ageSwap.stage = 0;
            g_screenBlack = 0.0f;
        }
    }
    if (g_modelToggle.exchange(false)) {
        g_modelWanted = !g_modelWanted;
        g_link.loadFailed = false;  // a toggle retries a failed load
        RE::SendHUDMessage::ShowHUDMessage(g_modelWanted ? "OoT Bridge: OoT model on" : "OoT Bridge: OoT model off",
                                           nullptr, false);
        spdlog::info("OoT model {} by hotkey", g_modelWanted ? "on" : "off");
    }
    auto* obj = player ? player->Get3D(false) : nullptr;
    auto* player3D = obj ? obj->AsNode() : nullptr;
    if (!player3D) {
        g_link.root.reset();
        g_link.joints.clear();
        g_link.shown = false;
        if (g_ageSwap.stage) {  // the player's 3D went (load screen): the switch ends with it
            g_ageSwap.stage = 0;
            g_screenBlack = 0.0f;
        }
        return;
    }
    // 2026-11-28 (back to adult, "the base skyrim model appeared with young link voicelines"): the brain's new names
    // were never taken as adult Link's though they matched. While following with no live model for 2 s, the names are
    // read and judged again (the remembered names id dropped).
    {
        static Clock::time_point lastRetry{}, badSince{};
        static int retries = 0;
        const auto nowR = Clock::now();
        const bool bad = g_engaged && (!g_link.shown || !g_link.poseNamesOk ||
                                       (g_link.count != 0 && g_link.count != g_jointNames.size()));
        if (!bad) {
            badSince = {};
            retries = 0;
        } else if (badSince.time_since_epoch().count() == 0) {
            badSince = nowR;
        } else if (nowR - badSince > std::chrono::seconds(2) && nowR - lastRetry > std::chrono::seconds(2) && retries < 5) {
            lastRetry = nowR;
            ++retries;
            spdlog::info("pose names: no Link model for 2 s ({} pose joints, {} listed); reading the brain's names again",
                         g_link.count, g_jointNames.size());
            g_link.namesId = 0;
        }
    }
    std::uint64_t tick = 0;
    const int got = ReadPose(tick);
    const auto now = Clock::now();
    if (got < 0) {
        ++g_link.tornReads;  // keep showing the last good pose
    } else if (got == 0) {
        g_link.count = 0;    // the brain says it has no pose (searching, loading, child Link)
    } else {
        g_link.count = static_cast<std::uint32_t>(got);
        const bool newPose = tick != g_link.lastTick;
        if (newPose) {
            g_link.lastTick = tick;
            g_link.lastNewPose = now;
        }
        BlendLivePose(g_link.count, newPose, now);  // in-between poses at Skyrim's frame rate
    }
    if (got < 0) BlendLivePose(g_link.count, false, now);  // a torn read: the blend goes on from the last two
    const std::uint32_t count = g_link.count;
    // An OoT pose counts as live for a full second: brief stalls in the brain must not flash the Skyrim body.
    const bool fresh = count > 0 && now - g_link.lastNewPose < std::chrono::milliseconds(1000);
    // Skyrim owns the body while sitting, sleeping, using furniture or riding, and whenever follow mode is off.
    const bool seated = IsSkyrimSeated(player);
    // ...except on a FreeClimb wall with OoT's pose live: OoT's stream under the remake's own Wall_Climb clips
    // (freeclimb_pose.inl), follow on or off
    // ...and while Animated Interactions' clip plays after follow's A: the whole body standing, from the spine up when
    // Link walks (animated_interactions.inl)
    const int aiPose = animint::PoseMode();
    // ...and never while he lies dead: the remake's death clip, pinned where he fell (hit_react.inl), with the model
    // kept whether or not follow (stopped by the death) or a live pose is there
    const bool dying = hitreact::Dying();
    const bool skyrimDrives = !g_rig.empty() && !g_linkChild && (seated || aiPose == 2 || !g_engaged || !fresh) &&
                              !(fresh && !seated && freeclimb::OverlayWanted()) && !dying;
    const bool want = g_modelWanted && !g_link.loadFailed && (g_engaged || !g_settings.modelNeedsFollow || dying) &&
                      (fresh || skyrimDrives || dying);
    if (skyrimDrives != g_link.skyrimDrives && want) {
        spdlog::info("OoT model now posed by {}", skyrimDrives ? (seated ? "Skyrim (seated / furniture / mount)" :
                                                                  aiPose == 2 ? "Skyrim (Animated Interactions)" :
                                                                  !g_engaged ? "Skyrim (follow off)" : "Skyrim (no OoT pose)")
                                                               : "OoT");
    }
    g_link.skyrimDrives = skyrimDrives;

    auto* existing = player3D->GetObjectByName(kLinkNodeName);
    if (g_linkAgeChanged) {
        g_linkAgeChanged = false;
        if (!existing && g_ageSwap.stage == 0) {
            spdlog::info("age switch: no Link model shown; the next one is built for the new age");
            itemmodels::DropAll();
            ClearGearRiders();
            g_link.root.reset();
            g_link.joints.clear();
        } else if (g_ageSwap.stage == 0 || g_ageSwap.stage == 4) {
            g_ageSwap.began = Clock::now();
            AgeSwapTo(1, fmt::format("to {} Link: fading out", g_linkChild ? "young" : "adult"));
        }  // already mid-switch: it carries on, and the build below reads the age then
    }
    if (g_ageSwap.stage == 1) {  // fading out; the old model stays as it was (frozen), the Skyrim body hidden
        g_screenBlack = std::max(std::clamp(AgeSwapT() / kAgeFadeOut, 0.0f, 1.0f), AgePreBlack());
        if (existing) SetPlayerBodyHidden(player3D, true);
        if (AgeSwapT() < kAgeFadeOut) return;
        itemmodels::DropAll();
        ClearGearRiders();
        if (existing) {
            // kept for the rest of the session, not released after 90 frames (2026-11-28: Skyrim crashed 40-47 s after
            // both age switches of a test, SkyrimSE.exe+0x199FC3 reading a null object's +0x1F8 with none of our code on
            // the stack - a Skyrim system still pointing into the released model is the likely cause); one model each
            g_ageSwap.graveyard.emplace_back(RE::NiPointer<RE::NiAVObject>(existing), std::numeric_limits<int>::max());
            player3D->DetachChild(existing);
            existing = nullptr;
        }
        g_link.root.reset();
        g_link.joints.clear();
        g_link.shown = false;
        g_screenBlack = 1.0f;
        AgeSwapTo(2, "black; the old model and everything on it dropped");
    }
    if (g_ageSwap.stage == 2) {  // black, no Link model: wait a few frames, and for OoT's new pose
        g_screenBlack = 1.0f;
        if (g_ageSwap.frames < kAgeEmptyFrames || !want) {
            if (AgeSwapT() <= 4.0f) return;
            g_agePreBlackAt = {};
            AgeSwapTo(4, "no live pose for the new model after 4 s; fading in without it");
        } else {
            AgeSwapTo(3, "building the new model");
        }
    }
    if (g_ageSwap.stage == 3) {
        g_screenBlack = 1.0f;
        if (g_ageSwap.frames >= kAgePoseFrames && AgeSwapT() >= 0.6f) {  // a little longer black on the new model
            g_agePreBlackAt = {};
            AgeSwapTo(4, "gear back; fading in");
        }
    }
    if (g_ageSwap.stage == 4) {
        g_screenBlack = 1.0f - std::clamp(AgeSwapT() / kAgeFadeIn, 0.0f, 1.0f);
        if (AgeSwapT() >= kAgeFadeIn) {
            g_screenBlack = 0.0f;
            g_ageSwap.stage = 0;
            spdlog::info("age switch: done");
        }
    }
    if (!want) {
        if (existing || g_link.shown) {
            RemoveLinkModel(player3D, !g_modelWanted ? "hotkey" : !(g_engaged || !g_settings.modelNeedsFollow) ? "follow off"
                                                                                                               : "no live pose");
        }
        return;
    }
    const std::size_t jointCount = g_jointNames.empty() ? count : g_jointNames.size();
    if (!existing || existing != g_link.root.get() || g_link.joints.size() != jointCount) {
        if (existing) {
            player3D->DetachChild(existing);
        }
        if (!BuildLinkModel(player3D, count)) {
            return;
        }
        g_link.shown = true;
    }
    SetPlayerBodyHidden(player3D, true);
    // Link at his own size whatever the player's scale (the hitbox shrinks the player to Link's height: player_hitbox.inl)
    g_link.root->local.scale = g_settings.scale / kModelUnits / (player3D->world.scale > 1e-4f ? player3D->world.scale : 1.0f);
    FaceLikeLink(player);
    const bool usePose = fresh && g_link.poseNamesOk;
    if (usePose) {
        ApplyLinkPose(count);
    } else {
        ApplyBindPose();
        if (dying) hitreact::PoseOverlay();  // no live OoT pose: the death clip over the bind pose
        RE::NiUpdateData update{};
        g_link.root->Update(update);
    }
    if (skyrimDrives && !rider::Pose(player, player3D, dt)) {  // on horseback: the remake's rider clips
        ApplySkyrimPose(seated && !evgtraversal::InTraversal(player));  // EVG's clips stand: pelvis lowered as standing
    } else if (!skyrimDrives && aiPose == 1 && usePose) {
        ApplySkyrimPose(false, true);  // Animated Interactions' clip from the spine up, OoT's legs walking
    }
    animint::AfterPose(player3D);  // AI's item in hand onto Link's wrist
    hitreact::PinDeath(g_link.root.get());  // dead: the model stays where he fell (hit_react.inl)
    hitreact::SampleRoll();  // mid-roll? (for the bonk off a wall, hit_react.inl)
    if (player->IsDead()) {
        itemmodels::ClosedEyes();
    }
    if (!ootcloth::Simulate(dt, usePose)) {  // OoT's cloth setup; the old springs if it isn't there
        SimulateCloth(static_cast<std::uint32_t>(g_link.joints.size()), dt, usePose);
    }
    if (g_ageSwap.stage != 3) UpdateLinkGear(player);  // a new model gets its gear once it has settled
    ootdrops::PlaceAll();  // pickups and grass leaves hang on Link's root: placed now that it is where it's drawn
    ootgrass::PlaceAll();
    if (usePose) {
        armprobe::Sample(3);
        armprobe::Flush();
    }
    if (++g_link.frames % 600 == 1) {
        const auto& at = g_link.root->world.translate;
        spdlog::info("OoT model: pose tick {}, {} joints, model root at ({:.1f}, {:.1f}, {:.1f}), torn reads so far {}, "
                     "cloth bone updates {}", g_link.lastTick, count, at.x, at.y, at.z, g_link.tornReads, g_link.simulated);
    }
}

// ---- Navi: the lock-on's guide, from the remake's own model and animations (user, 2026-11-25) ------------------
// meshes\oot\navi\navi.nif (tools/export_navi_nif.py: her body, wings, 16 animated bones, a glow sprite under
// NaviHalo) and SKSE\Plugins\OoTBridgeNavi.bin (tools/bake_navi_anims.py: her OoT clips, 30 frames/s). She drifts
// near Link's head on her own OoT flight path (Fly_Adult_L, Run while he runs). On Z she flies to hover over the
// target (LockOn_St, then LockOn_Enemy over enemies, Wait over others) and glows red while targeting (INI
// NaviColor*; OoT used yellow over enemies, green over
// everyone else, pale blue beside Link, as OoT colours her. Hung on the player's 3D with a computed local transform.
struct NaviClip {
    std::string name;
    std::uint32_t frames = 0;
    float fps = 30.0f;
    std::vector<float> data;  // frames x bones x 12: rotation 3x3 (row-major, column vectors), translation (metres)
    float Duration() const { return frames > 1 ? (frames - 1) / fps : 0.0f; }
};

struct NaviData {
    std::vector<std::string> bones;
    std::vector<NaviClip> clips;
    int rootBone = -1;
    bool loaded = false, failed = false;
    int Find(std::string_view n) const {
        for (std::size_t i = 0; i < clips.size(); ++i)
            if (clips[i].name == n) return static_cast<int>(i);
        return -1;
    }
} g_naviData;

bool LoadNaviAnims() {
    if (g_naviData.loaded) return true;
    if (g_naviData.failed) return false;
    auto fail = [](const char* why) {
        g_naviData.failed = true;
        spdlog::warn("navi: {}; Navi stays hidden", why);
        return false;
    };
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeNavi.bin", std::ios::binary);
    if (!f) return fail("SKSE\\Plugins\\OoTBridgeNavi.bin not found");
    char magic[4]{};
    std::uint32_t hdr[3]{};
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (!f || std::memcmp(magic, "NAVA", 4) != 0 || hdr[0] != 1 || hdr[1] == 0 || hdr[1] > 64 || hdr[2] == 0 || hdr[2] > 64)
        return fail("OoTBridgeNavi.bin has an unknown layout");
    const std::uint32_t bones = hdr[1];
    for (std::uint32_t i = 0; i < bones; ++i) {
        char name[33]{};
        f.read(name, 32);
        g_naviData.bones.emplace_back(name);
    }
    for (std::uint32_t i = 0; i < hdr[2]; ++i) {
        NaviClip c;
        char name[33]{};
        f.read(name, 32);
        f.read(reinterpret_cast<char*>(&c.frames), 4);
        f.read(reinterpret_cast<char*>(&c.fps), 4);
        if (!f || c.frames == 0 || c.frames > 20000 || !(c.fps > 0.0f)) return fail("OoTBridgeNavi.bin is cut short");
        c.name = name;
        c.data.resize(static_cast<std::size_t>(c.frames) * bones * 12);
        f.read(reinterpret_cast<char*>(c.data.data()), static_cast<std::streamsize>(c.data.size() * sizeof(float)));
        if (!f) return fail("OoTBridgeNavi.bin is cut short");
        g_naviData.clips.push_back(std::move(c));
    }
    for (std::size_t i = 0; i < g_naviData.bones.size(); ++i)
        if (g_naviData.bones[i] == "Root") g_naviData.rootBone = static_cast<int>(i);
    g_naviData.loaded = true;
    spdlog::info("navi: {} clips, {} bones loaded", g_naviData.clips.size(), bones);
    return true;
}

// One bone's local transform at time t of a clip (looped, or held on its last frame), frames interpolated.
void NaviSample(const NaviClip& c, std::size_t bone, float t, bool loop, float out[12]) {
    const std::size_t nb = g_naviData.bones.size();
    const float last = static_cast<float>(c.frames - 1);
    float ft = std::max(0.0f, t * c.fps);
    ft = loop && last > 0.0f ? std::fmod(ft, last) : std::min(ft, last);
    const auto i0 = static_cast<std::uint32_t>(ft);
    const auto i1 = std::min(i0 + 1, c.frames - 1);
    const float a = ft - static_cast<float>(i0);
    const float* p0 = &c.data[(static_cast<std::size_t>(i0) * nb + bone) * 12];
    const float* p1 = &c.data[(static_cast<std::size_t>(i1) * nb + bone) * 12];
    for (int k = 0; k < 12; ++k) out[k] = p0[k] + (p1[k] - p0[k]) * a;
}

struct NaviState {
    RE::NiPointer<RE::NiNode> root;  // our node: world placement; the model copy hangs under it
    RE::NiPointer<RE::NiNode> host;  // the player's 3D it is attached to
    RE::NiPointer<RE::NiNode> halo;  // glow sprite node, turned to the camera
    std::vector<RE::NiNode*> nodes;  // per animated bone (g_naviData.bones order); owned by the model copy
    std::vector<RE::BSLightingShaderProperty*> shaders;
    std::vector<float> shaderMult;   // per lit shader: the NIF's emissive multiplier (dimmed indoors)
    std::vector<float> shaderWhite;  // per lit shader: share of white mixed into her colour (her body: a hot core)
    // her light layers (2026-11-29): unlit additive effect shaders, tinted and breathed every frame
    struct Fx {
        RE::BSEffectShaderMaterial* mat;
        float scale;   // the NIF's own brightness
        float white;   // share of white mixed into her colour
    };
    std::vector<Fx> fx;
    RE::NiPointer<RE::NiNode> glowIn, glowOut;  // her two glows' nodes, spun against each other (churning noise)
    // her fairy dust (the remake's FairyDust_Follow / _NotFollow): sparkles left along her path, each placed in the world
    struct Dust {
        RE::NiPoint3 pos{}, vel{};
        float age = 0.0f, life = 0.0f, size = 1.0f, phase = 0.0f;
    };
    RE::NiPointer<RE::NiNode> dustRoot;
    std::vector<RE::NiNode*> dustNodes;  // owned by the model copy
    std::vector<Dust> dust;
    RE::NiPoint3 dustLast{};
    bool dustLastValid = false;
    float dustTravel = 0.0f, dustIdle = 0.0f;
    std::size_t dustNext = 0;
    RE::NiPointer<RE::NiPointLight> light;  // her real light, hung under root
    RE::ShadowSceneNode* lightScene = nullptr;  // the scene it is registered with (null = not registered)
    float lightCheck = 0.0f;
    float clock = 0.0f;
    float indoor = 0.0f;  // 0 outdoors .. 1 in an interior cell, eased
    bool failed = false, posValid = false, wasLocked = false, wasTalking = false, wasChatting = false, wasNear = false;
    float still = 0.0f, stillTime = 0.0f;  // Link standing still: 0..1 eased, and for how long
    RE::NiPoint3 pos{};
    float yaw = 0.0f;
    RE::NiColor color{0.75f, 0.88f, 1.0f};
    int clip = -1, prevClip = -1;
    bool loop = true, prevLoop = true;
    float t = 0.0f, prevT = 0.0f, blend = 1.0f;
    float wander[3]{};  // the mean of her Fly_Adult_L path: the path is used relative to it
    RE::ActorHandle lockedOn;
    std::uint64_t frames = 0;
} g_navi;

// Her point light (2026-11-29): an NiPointLight under her node, registered with the world's ShadowSceneNode as a
// dynamic, shadowless light (as light-placing mods do). Off while she is hidden; re-registered when the scene dropped
// it (loading / cell changes can clear the scene's lights).
RE::ShadowSceneNode* NaviScene() { return RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]; }

void NaviLightOff() {
    if (g_navi.light && g_navi.lightScene) {
        g_navi.lightScene->RemoveLight(g_navi.light.get());
        spdlog::info("navi: light off");
    }
    g_navi.lightScene = nullptr;
}

bool NaviLightRegistered(RE::ShadowSceneNode* ssn) {
    auto& rd = ssn->GetRuntimeData();
    RE::BSSpinLockGuard lock(rd.lightQueueLock);
    for (auto& l : rd.activeLights)
        if (l && l->light.get() == g_navi.light.get()) return true;
    for (auto& l : rd.lightQueueAdd)
        if (l && l->light.get() == g_navi.light.get()) return true;
    return false;
}

void NaviLightFrame(float dt, float pulse) {
    if (!g_settings.naviLight || !g_navi.root) {
        NaviLightOff();
        return;
    }
    auto* ssn = NaviScene();
    if (!ssn) return;
    if (!g_navi.light) {
        auto* l = RE::NiPointLight::Create();
        if (!l) {
            g_settings.naviLight = false;
            spdlog::warn("navi: could not make her light; NaviLight off");
            return;
        }
        l->name = "OoTBridgeNaviLight";
        g_navi.light.reset(l);
        g_navi.root->AttachChild(l, true);
    }
    auto& light = *g_navi.light;
    // her node is scaled by NaviScale; keep the light at world scale 1 so its radius is in Skyrim units
    light.local.scale = 1.0f / std::max(0.01f, g_settings.naviScale);
    auto& ld = light.GetLightRuntimeData();
    const auto& c = g_navi.color;
    ld.ambient = {0.0f, 0.0f, 0.0f};
    ld.diffuse = {c.red * 0.85f + 0.15f, c.green * 0.85f + 0.15f, c.blue * 0.85f + 0.15f};
    auto indoorMul = [](float m) { return 1.0f + (m - 1.0f) * g_navi.indoor; };
    const float r = g_settings.naviLightRadius * indoorMul(g_settings.naviIndoorRadius) * (1.0f + 0.15f * pulse);  // swells little: stays round her
    ld.radius = {r, r, r};
    light.SetLightAttenuation(r);
    ld.fade = g_settings.naviLightStrength * indoorMul(g_settings.naviIndoorLight) * (1.0f + pulse);
    bridgelight::Finish(g_navi.light.get());  // True Light's inverse-square falloff (bridge_light.inl)

    g_navi.lightCheck -= dt;
    if (g_navi.lightScene != ssn || (g_navi.lightCheck <= 0.0f && !NaviLightRegistered(ssn))) {
        if (g_navi.lightScene && g_navi.lightScene != ssn) g_navi.lightScene->RemoveLight(g_navi.light.get());
        RE::ShadowSceneNode::LIGHT_CREATE_PARAMS p{};
        p.dynamic = true;
        p.shadowLight = false;
        p.portalStrict = false;
        p.affectLand = true;
        p.affectWater = true;
        p.neverFades = true;
        p.fov = 1.0472f;
        p.falloff = 1.0f;
        p.nearDistance = 5.0f;
        p.depthBias = 1.0f;
        p.sceneGraphIndex = 0;
        p.restrictedNode = nullptr;
        p.lensFlareData = nullptr;
        auto* bs = ssn->AddLight(g_navi.light.get(), p);
        g_navi.lightScene = ssn;
        spdlog::info("navi: light on (radius {:.0f}, strength {:.2f}){}", g_settings.naviLightRadius,
                     g_settings.naviLightStrength, bs ? "" : " - the scene returned no light");
    }
    if (g_navi.lightCheck <= 0.0f) g_navi.lightCheck = 1.0f;
}

void HideNavi() {
    NaviLightOff();
    if (g_navi.root && g_navi.host) {
        g_navi.host->DetachChild(g_navi.root.get());
        spdlog::info("navi: hidden");
    }
    g_navi.host.reset();
    g_navi.posValid = false;
    for (auto& d : g_navi.dust) d.life = 0.0f;
    for (auto* n : g_navi.dustNodes) n->GetFlags().set(RE::NiAVObject::Flag::kHidden);
    g_navi.dustLastValid = false;
}

// A rotation whose +Z points from `from` at the eye (for camera-facing sprites), in world space.
RE::NiMatrix3 NaviFaceCamera(const RE::NiPoint3& from, const RE::NiPoint3& eye) {
    RE::NiPoint3 z = eye - from;
    if (z.Length() < 1e-3f) z = {0.0f, -1.0f, 0.0f};
    z.Unitize();
    RE::NiPoint3 x = RE::NiPoint3{0.0f, 0.0f, 1.0f}.Cross(z);
    if (x.Length() < 1e-3f) x = {1.0f, 0.0f, 0.0f};
    x.Unitize();
    const RE::NiPoint3 y = z.Cross(x);
    RE::NiMatrix3 m;
    for (int r = 0; r < 3; ++r) {
        m.entry[r][0] = (&x.x)[r];
        m.entry[r][1] = (&y.x)[r];
        m.entry[r][2] = (&z.x)[r];
    }
    return m;
}

// Her fairy dust: a sparkle every few units she flies (and now and then while she hovers), drifting a little and
// sinking, popping in, twinkling and shrinking away over ~1 s. Each sparkle node is placed in world space under NaviDust.
void NaviDustFrame(float dt, const RE::NiPoint3& eye) {
    if (!g_navi.dustRoot || g_navi.dustNodes.empty()) return;
    static std::minstd_rand rng{0x0A71};
    auto rnd = [](float a, float b) { return a + (b - a) * std::uniform_real_distribution<float>(0.0f, 1.0f)(rng); };
    const RE::NiPoint3 src = g_navi.halo ? g_navi.halo->world.translate : g_navi.pos;
    if (g_settings.naviDust) {
        if (!g_navi.dustLastValid) {
            g_navi.dustLast = src;
            g_navi.dustLastValid = true;
        }
        const float moved = (src - g_navi.dustLast).Length();
        g_navi.dustLast = src;
        if (moved < 200.0f) g_navi.dustTravel += moved;  // not across a teleport
        g_navi.dustIdle += dt;
        int spawn = 0;
        const float step = 5.0f * g_settings.naviScale;
        while (g_navi.dustTravel >= step && spawn < 4) {
            g_navi.dustTravel -= step;
            ++spawn;
        }
        g_navi.dustTravel = std::min(g_navi.dustTravel, step);
        if (g_navi.dustIdle >= 0.2f) {
            g_navi.dustIdle = 0.0f;
            ++spawn;
        }
        for (; spawn > 0; --spawn) {
            auto& d = g_navi.dust[g_navi.dustNext];
            g_navi.dustNext = (g_navi.dustNext + 1) % g_navi.dust.size();
            const float sc = g_settings.naviScale;
            d.pos = src + RE::NiPoint3{rnd(-2.5f, 2.5f) * sc, rnd(-2.5f, 2.5f) * sc, rnd(-2.5f, 2.5f) * sc};
            d.vel = {rnd(-5.0f, 5.0f), rnd(-5.0f, 5.0f), rnd(-3.0f, 5.0f)};
            d.age = 0.0f;
            d.life = rnd(0.7f, 1.3f);
            d.size = rnd(0.6f, 1.15f);
            d.phase = rnd(0.0f, 6.283f);
        }
    }
    const auto& pw = g_navi.dustRoot->world;
    const float ps = pw.scale > 1e-4f ? pw.scale : 1.0f;
    const RE::NiMatrix3 inv = pw.rotate.Transpose();
    for (std::size_t i = 0; i < g_navi.dustNodes.size() && i < g_navi.dust.size(); ++i) {
        auto* node = g_navi.dustNodes[i];
        auto& d = g_navi.dust[i];
        if (d.life <= 0.0f || d.age >= d.life) {
            d.life = 0.0f;
            node->GetFlags().set(RE::NiAVObject::Flag::kHidden);
            continue;
        }
        d.age += dt;
        d.vel.z -= 10.0f * dt;
        d.vel = d.vel * (1.0f - std::min(1.0f, 1.2f * dt));
        d.pos = d.pos + d.vel * dt;
        const float t = std::min(1.0f, d.age / d.life);
        const float grow = std::min(1.0f, t / 0.12f);
        const float twinkle = 0.7f + 0.3f * std::sin(d.age * 22.0f + d.phase);
        const float world = g_settings.naviScale * d.size * grow * (1.0f - t) * twinkle;
        node->local.rotate = inv * NaviFaceCamera(d.pos, eye);
        node->local.translate = (inv * (d.pos - pw.translate)) / ps;
        node->local.scale = std::max(1e-4f, world / ps);
        node->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
    }
    RE::NiUpdateData u{};
    g_navi.dustRoot->Update(u);
}

bool BuildNavi() {
    auto* model = LoadModelCopy("oot\\navi\\navi.nif");
    if (!model) {
        g_navi.failed = true;
        spdlog::warn("navi: meshes\\oot\\navi\\navi.nif not found; Navi stays hidden");
        return false;
    }
    auto* root = RE::NiNode::Create(1);
    root->name = kNaviNodeName;
    root->AttachChild(model, true);
    g_navi.root.reset(root);
    g_navi.nodes.assign(g_naviData.bones.size(), nullptr);
    int found = 0;
    for (std::size_t i = 0; i < g_naviData.bones.size(); ++i) {
        auto* o = model->GetObjectByName(g_naviData.bones[i]);
        g_navi.nodes[i] = o ? o->AsNode() : nullptr;
        found += g_navi.nodes[i] != nullptr;
    }
    auto* halo = model->GetObjectByName("NaviHalo");
    g_navi.halo.reset(halo ? halo->AsNode() : nullptr);
    auto* glowIn = model->GetObjectByName("NaviGlowIn");
    auto* glowOut = model->GetObjectByName("NaviGlowOut");
    g_navi.glowIn.reset(glowIn ? glowIn->AsNode() : nullptr);
    g_navi.glowOut.reset(glowOut ? glowOut->AsNode() : nullptr);
    auto* dustRoot = model->GetObjectByName("NaviDust");
    g_navi.dustRoot.reset(dustRoot ? dustRoot->AsNode() : nullptr);
    g_navi.dustNodes.clear();
    for (int k = 0; k < 100; ++k) {
        auto* o = model->GetObjectByName(std::format("NaviDust{:02d}", k));
        auto* n = o ? o->AsNode() : nullptr;
        if (!n) break;
        n->GetFlags().set(RE::NiAVObject::Flag::kHidden);
        g_navi.dustNodes.push_back(n);
    }
    g_navi.dust.assign(g_navi.dustNodes.size(), {});
    g_navi.shaders.clear();
    g_navi.shaderWhite.clear();
    g_navi.shaderMult.clear();
    g_navi.fx.clear();
    std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
        if (!o) return;
        o->collisionObject.reset();
        if (auto* geo = o->AsGeometry()) {
            auto* prop = geo->GetGeometryRuntimeData().shaderProperty.get();
            const std::string_view nm = o->name.c_str();
            if (auto* lit = netimmerse_cast<RE::BSLightingShaderProperty*>(prop); lit && lit->emissiveColor) {
                g_navi.shaders.push_back(lit);
                // her body in her colour; her wings white (their glow map carries their own colours, as in the remake)
                g_navi.shaderWhite.push_back(nm == "Navi_Body" ? 0.4f : nm == "Navi_Wings" ? 1.0f : 0.0f);
                g_navi.shaderMult.push_back(lit->emissiveMult);
            } else if (auto* fx = netimmerse_cast<RE::BSEffectShaderProperty*>(prop)) {
                if (auto* mat = static_cast<RE::BSEffectShaderMaterial*>(fx->GetBaseMaterial())) {
                    const float white = nm == "Navi_GlowIn"          ? 0.75f  // white-hot core, as in the remake
                                        : nm.starts_with("Navi_Dust") ? 0.5f
                                        : nm == "Navi_Fur"            ? 0.15f
                                                                      : 0.0f;
                    g_navi.fx.push_back({mat, mat->baseColorScale, white});
                }
            }
        }
        if (auto* n = o->AsNode())
            for (auto& ch : n->GetChildren()) walk(ch.get());
    };
    walk(model);
    if (const int fly = g_naviData.Find("Fly_Adult_L"); fly >= 0 && g_naviData.rootBone >= 0) {
        const auto& c = g_naviData.clips[fly];
        double sum[3]{};
        for (std::uint32_t f = 0; f < c.frames; ++f)
            for (int k = 0; k < 3; ++k)
                sum[k] += c.data[(static_cast<std::size_t>(f) * g_naviData.bones.size() + g_naviData.rootBone) * 12 + 9 + k];
        for (int k = 0; k < 3; ++k) g_navi.wander[k] = static_cast<float>(sum[k] / c.frames);
    }
    spdlog::info("navi: model built, {}/{} animated bones found, glow {}, {} tintable shaders, {} light layers, glows {}",
                 found, g_naviData.bones.size(), g_navi.halo ? "yes" : "missing", g_navi.shaders.size(), g_navi.fx.size(),
                 g_navi.glowIn && g_navi.glowOut ? "yes" : "missing");
    return true;
}

void NaviPlay(const char* name, bool loop) {
    const int c = g_naviData.Find(name);
    if (c < 0 || (c == g_navi.clip && loop == g_navi.loop)) return;
    g_navi.prevClip = g_navi.clip;
    g_navi.prevT = g_navi.t;
    g_navi.prevLoop = g_navi.loop;
    g_navi.clip = c;
    g_navi.loop = loop;
    g_navi.t = 0.0f;
    g_navi.blend = g_navi.prevClip >= 0 ? 0.0f : 1.0f;
}

void OrthonormalizeColumns(float m[9]) {
    // columns c0, c1, c2 of a row-major 3x3
    auto col = [&](int c) { return RE::NiPoint3{m[c], m[3 + c], m[6 + c]}; };
    auto put = [&](int c, const RE::NiPoint3& v) { m[c] = v.x; m[3 + c] = v.y; m[6 + c] = v.z; };
    RE::NiPoint3 x = col(0), y = col(1);
    if (x.Length() < 1e-6f || y.Length() < 1e-6f) return;
    x.Unitize();
    y = y - x * x.Dot(y);
    if (y.Length() < 1e-6f) return;
    y.Unitize();
    put(0, x);
    put(1, y);
    put(2, x.Cross(y));
}

void NaviFrame(RE::PlayerCharacter* player, float dt) {
    auto* obj = player ? player->Get3D(false) : nullptr;
    auto* p3 = obj ? obj->AsNode() : nullptr;
    const bool want = g_settings.showNavi && g_engaged && !g_seated && p3 && !g_navi.failed;
    if (!want || !LoadNaviAnims() || (!g_navi.root && !BuildNavi())) {
        HideNavi();
        return;
    }
    if (g_navi.host.get() != p3) {
        HideNavi();
        p3->AttachChild(g_navi.root.get(), true);
        g_navi.host.reset(p3);
        spdlog::info("navi: shown beside Link");
    }
    dt = std::clamp(dt, 0.0f, 0.1f);

    // what she is doing
    auto tptr = g_lock.target.get();
    RE::Actor* target = g_lock.active ? tptr.get() : nullptr;
    const bool locked = target != nullptr;
    const bool playingOnce = !g_navi.loop && g_navi.clip >= 0 && g_navi.t < g_naviData.clips[g_navi.clip].Duration();
    // Link talking to someone (user, 2026-11-29: "when im talking to an npc, navi should hover above that npc and
    // return to link once the dialogue is done", as in OoT): Skyrim's dialogue menu and its speaker
    RE::NiPointer<RE::TESObjectREFR> chatRef;
    RE::Actor* chatWith = nullptr;
    if (!locked) {
        auto* ui = RE::UI::GetSingleton();
        auto* tm = RE::MenuTopicManager::GetSingleton();
        if (ui && tm && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
            chatRef = (tm->speaker ? tm->speaker : tm->lastSpeaker).get();
            chatWith = chatRef ? chatRef->As<RE::Actor>() : nullptr;
            if (chatWith == player || (chatWith && !chatWith->Get3D())) chatWith = nullptr;
        }
    }
    const bool chatting = chatWith != nullptr;
    // someone close enough to talk to (user, 2026-11-29: "make her hover over an npc that gets within range to bring up
    // the talk dialogue prompt"): the bridge's action prompt target (g_promptRef, FindInFront) when it is a live,
    // friendly actor that can talk
    RE::Actor* nearNpc = nullptr;
    if (!locked && !chatting && g_promptRef) {
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(g_promptRef);
            a && a != player && a->Get3D() && !a->IsDead() && !a->IsHostileToActor(player) && a->CanTalkToPlayer())
            nearNpc = a;
    }
    // her hint (src/navi_hints.inl): she darts in front of Link and talks to him; the lock-on and a dialogue win
    const bool talking = !locked && !chatting && navihints::Talking();
    const bool nearby = nearNpc && !talking;
    // Link standing still (user, 2026-11-29: "add bobbing in place when you stand still"): after ~0.6 s under 0.3 m/s
    g_navi.stillTime = g_linkSpeed < 0.3f ? g_navi.stillTime + dt : 0.0f;
    g_navi.still += ((g_navi.stillTime > 0.6f ? 1.0f : 0.0f) - g_navi.still) * Ease(dt, g_navi.stillTime > 0.6f ? 0.6f : 0.15f);
    if (locked && (!g_navi.wasLocked || target->GetHandle() != g_navi.lockedOn)) {
        g_navi.lockedOn = target->GetHandle();
        NaviPlay("LockOn_St", false);
        spdlog::info("navi: flies to {} ({})", target->GetName(), g_lock.hostile ? "enemy" : "not hostile");
    } else if (chatting && !g_navi.wasChatting) {
        NaviPlay("Dash_To_Attention_NPC", false);
        spdlog::info("navi: hovers over {} (dialogue)", chatWith->GetName());
    } else if (talking && !g_navi.wasTalking) {
        NaviPlay("Dash_To_Attention_NPC", false);
    } else if (nearby && !g_navi.wasNear) {
        NaviPlay("Dash_To_Attention_NPC", false);
        spdlog::info("navi: hovers over {} (in talk range)", nearNpc->GetName());
    } else if (!playingOnce) {
        const char* talkClip = g_naviData.Find("Evt_Talk_1") >= 0 ? "Evt_Talk_1" : "Wait";
        NaviPlay(locked ? (g_lock.hostile ? "LockOn_Enemy" : "Wait")
                 : chatting || nearby ? "Wait"
                 : talking ? talkClip
                 : g_linkSpeed > 2.5f ? "Run"
                 : g_navi.still > 0.5f ? "Wait"  // hovering in place beside a still Link
                 : "Fly_Adult_L", true);
    }
    if (!chatting && g_navi.wasChatting) spdlog::info("navi: back to Link (dialogue over)");
    g_navi.wasChatting = chatting;
    g_navi.wasNear = nearby;
    g_navi.wasTalking = talking;
    if (!locked) g_navi.lockedOn = {};
    g_navi.wasLocked = locked;
    g_navi.t += dt;
    g_navi.prevT += dt;
    g_navi.blend = std::min(1.0f, g_navi.blend + dt / 0.2f);

    // her pose: every animated bone; the Root bone's path moves her whole spot instead (scaled by NaviWander)
    float rootPath[3]{};
    if (g_navi.clip >= 0) {
        const auto& cur = g_naviData.clips[g_navi.clip];
        for (std::size_t b = 0; b < g_navi.nodes.size(); ++b) {
            float m[12], p[12];
            NaviSample(cur, b, g_navi.t, g_navi.loop, m);
            if (g_navi.blend < 1.0f && g_navi.prevClip >= 0) {
                NaviSample(g_naviData.clips[g_navi.prevClip], b, g_navi.prevT, g_navi.prevLoop, p);
                for (int k = 0; k < 12; ++k) m[k] = p[k] + (m[k] - p[k]) * g_navi.blend;
            }
            OrthonormalizeColumns(m);
            auto* node = g_navi.nodes[b];
            if (static_cast<int>(b) == g_naviData.rootBone) {
                for (int k = 0; k < 3; ++k) rootPath[k] = m[9 + k];
                m[9] = m[10] = m[11] = 0.0f;
            }
            if (!node) continue;
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) node->local.rotate.entry[r][c] = m[r * 3 + c];
            node->local.translate = {m[9] * kModelUnits, m[10] * kModelUnits, m[11] * kModelUnits};
        }
    }

    // where she flies
    const auto pp = player->GetPosition();
    const float h = player->GetAngleZ(), ch = std::cos(h), sh = std::sin(h);
    auto fromPlayer = [&](float right, float fwd, float up) {
        return RE::NiPoint3{pp.x + right * ch + fwd * sh, pp.y - right * sh + fwd * ch, pp.z + up};
    };
    RE::NiPoint3 anchor;
    float wantYaw = h;
    if (locked || chatting || nearby) {
        // over the target / the one Link talks to / someone in talk range, a little toward Link
        RE::Actor* over = locked ? target : chatting ? chatWith : nearNpc;
        auto tp = over->GetPosition();
        tp.z += std::clamp(over->GetHeight(), 40.0f, 600.0f) + 22.0f * g_settings.naviScale;
        RE::NiPoint3 toward{pp.x - tp.x, pp.y - tp.y, 0.0f};
        if (toward.Length() > 1.0f) toward.Unitize();
        anchor = tp + toward * 25.0f;
        wantYaw = HeadingTo(anchor, pp);  // she faces Link from over the target
    } else if (talking) {
        // in front of Link's face, turned to him (and so to the camera behind him)
        const float up = g_linkChild ? 0.7f : 1.0f;
        anchor = fromPlayer(-10.0f, 55.0f, g_settings.naviOffset.z * up * 0.92f);
        wantYaw = HeadingTo(anchor, pp);
    } else {
        // OoT path (x left?, y up, z forward in Link's frame) -> right = -x, forward = z, up = y
        const float w = g_settings.naviWander * kModelUnits;
        const auto& o = g_settings.naviOffset;
        const float up = g_linkChild ? 0.7f : 1.0f;  // child Link is ~1.2 m tall
        // Link standing still: her drifting path settles and she bobs gently in place, as OoT's Navi does
        const float ws = w * (1.0f - 0.85f * g_navi.still);
        const float tb = g_navi.clock;
        const float bob = g_navi.still * g_settings.naviScale * (3.2f * std::sin(tb * 3.3f) + 0.8f * std::sin(tb * 7.1f));
        const float sway = g_navi.still * g_settings.naviScale * 1.2f * std::sin(tb * 1.6f);
        anchor = fromPlayer(o.x - (rootPath[0] - g_navi.wander[0]) * ws + sway, o.y + (rootPath[2] - g_navi.wander[2]) * ws,
                            o.z * up + (rootPath[1] - g_navi.wander[1]) * ws + bob);
    }
    if (!g_navi.posValid || (anchor - g_navi.pos).Length() > 3000.0f) {
        g_navi.pos = anchor;
        g_navi.yaw = wantYaw;
        g_navi.posValid = true;
    } else {
        g_navi.pos = g_navi.pos + (anchor - g_navi.pos) * Ease(dt, locked ? 0.12f : chatting ? 0.18f : talking ? 0.2f : nearby ? 0.25f
                                                       : g_navi.still > 0.5f ? 0.15f : 0.35f);
        g_navi.yaw = ootmap::WrapAngle(EaseAngle(g_navi.yaw, wantYaw, Ease(dt, 0.2f)));
    }

    // world transform: OoT axes (x -> -x, y up -> z, z forward -> y) turned to her yaw, at her spot
    RE::NiMatrix3 world;
    {
        const float c = std::cos(g_navi.yaw), s = std::sin(g_navi.yaw);
        const float turn[3][3] = {{c, s, 0.0f}, {-s, c, 0.0f}, {0.0f, 0.0f, 1.0f}};
        const float base[3][3] = {{-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}};
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                world.entry[r][k] = turn[r][0] * base[0][k] + turn[r][1] * base[1][k] + turn[r][2] * base[2][k];
    }
    const auto& pw = p3->world;
    const float ps = pw.scale > 1e-4f ? pw.scale : 1.0f;
    const RE::NiMatrix3 inv = pw.rotate.Transpose();
    auto& root = *g_navi.root;
    root.local.rotate = inv * world;
    root.local.translate = (inv * (g_navi.pos - pw.translate)) / ps;
    root.local.scale = g_settings.naviScale / ps;

    // her light flickers on the remake's own curve (Effect/Dm_Npc_Navi: 5 keys over 100 frames, 1 / 0.803 @29 / 1 @51
    // / 0.899 @75 / 1 @100, taken as 60 frames a second); pulse = curve - 1 (0 .. -0.2)
    g_navi.clock += dt;
    const float tc = g_navi.clock;
    float pulse = 0.0f;
    {
        static constexpr float kT[] = {0.0f, 29.0f, 51.0f, 75.0f, 100.0f};
        static constexpr float kV[] = {1.0f, 0.803f, 1.0f, 0.899f, 1.0f};
        const float f = std::fmod(tc * 60.0f, 100.0f);
        int k = 0;
        while (k < 3 && f > kT[k + 1]) ++k;
        const float a = (f - kT[k]) / (kT[k + 1] - kT[k]);
        const float sm = a * a * (3.0f - 2.0f * a);
        pulse = g_settings.naviPulse * (kV[k] + (kV[k + 1] - kV[k]) * sm - 1.0f);
    }
    if (g_navi.halo)
        g_navi.halo->local.scale = g_settings.naviGlowSize * (1.0f + 0.15f * pulse) *  // swells less (was 0.3)
                                   (1.0f + (g_settings.naviIndoorSize - 1.0f) * g_navi.indoor);
    // her glows spin slowly against each other, so their noise churns like the remake's scrolling noise
    auto spin = [](RE::NiNode* n, float a) {
        if (!n) return;
        const float c = std::cos(a), s = std::sin(a);
        auto& m = n->local.rotate;
        m.entry[0][0] = c;
        m.entry[0][1] = -s;
        m.entry[0][2] = 0.0f;
        m.entry[1][0] = s;
        m.entry[1][1] = c;
        m.entry[1][2] = 0.0f;
        m.entry[2][0] = 0.0f;
        m.entry[2][1] = 0.0f;
        m.entry[2][2] = 1.0f;
    };
    spin(g_navi.glowIn.get(), tc * 0.9f);
    spin(g_navi.glowOut.get(), -tc * 0.4f);
    {
        auto* cell = player->GetParentCell();
        const float want = cell && cell->IsInteriorCell() ? 1.0f : 0.0f;
        if (g_navi.frames == 0) g_navi.indoor = want;
        g_navi.indoor += (want - g_navi.indoor) * Ease(dt, 0.5f);
    }
    NaviLightFrame(dt, pulse);
    RE::NiUpdateData update{};
    root.Update(update);

    // glow sprite faces the camera
    if (g_navi.halo && g_navi.halo->parent) {
        auto* cam = RE::PlayerCamera::GetSingleton();
        const RE::NiPoint3 eye = cam && cam->cameraRoot ? cam->cameraRoot->world.translate : pp;
        RE::NiPoint3 z = eye - g_navi.halo->world.translate;
        if (z.Length() > 1.0f) {
            z.Unitize();
            RE::NiPoint3 x = RE::NiPoint3{0.0f, 0.0f, 1.0f}.Cross(z);
            if (x.Length() < 1e-3f) x = {1.0f, 0.0f, 0.0f};
            x.Unitize();
            const RE::NiPoint3 y = z.Cross(x);
            RE::NiMatrix3 bw;
            for (int r = 0; r < 3; ++r) {
                bw.entry[r][0] = (&x.x)[r];
                bw.entry[r][1] = (&y.x)[r];
                bw.entry[r][2] = (&z.x)[r];
            }
            g_navi.halo->local.rotate = g_navi.halo->parent->world.rotate.Transpose() * bw;
            g_navi.halo->Update(update);
        }
    }
    {
        auto* cam = RE::PlayerCamera::GetSingleton();
        NaviDustFrame(dt, cam && cam->cameraRoot ? cam->cameraRoot->world.translate : pp);
    }

    // her colour
    RE::NiColor wantColor = !locked ? g_settings.naviColorIdle
                            : g_lock.hostile ? g_settings.naviColorEnemy : g_settings.naviColorOther;
    if (talking || chatting || nearby || (locked && (g_lock.talk || g_lock.dialogue))) {  // over someone Link can talk to: green, as OoT colours her over a friendly NPC
        wantColor = g_settings.naviColorTalk;
    } else if (!locked && navihints::Alerting() > 0.0f) {  // she has something to say: pulses toward her talk colour
        const float k = 0.5f + 0.5f * std::sin(std::chrono::duration<float>(Clock::now() - g_start).count() * 6.0f);
        const auto& a = g_settings.naviColorIdle;
        const auto& b = g_settings.naviColorTalk;
        wantColor = {a.red + (b.red - a.red) * k, a.green + (b.green - a.green) * k, a.blue + (b.blue - a.blue) * k};
    }
    const float kc = Ease(dt, 0.15f);
    g_navi.color.red += (wantColor.red - g_navi.color.red) * kc;
    g_navi.color.green += (wantColor.green - g_navi.color.green) * kc;
    g_navi.color.blue += (wantColor.blue - g_navi.color.blue) * kc;
    auto mixWhite = [&](float w) {
        const auto& c = g_navi.color;
        return RE::NiColor{c.red + (1.0f - c.red) * w, c.green + (1.0f - c.green) * w, c.blue + (1.0f - c.blue) * w};
    };
    for (std::size_t i = 0; i < g_navi.shaders.size(); ++i)
    {
        *g_navi.shaders[i]->emissiveColor = mixWhite(i < g_navi.shaderWhite.size() ? g_navi.shaderWhite[i] : 0.0f);
        if (i < g_navi.shaderMult.size())  // her body and wings a little dimmer indoors too
            g_navi.shaders[i]->emissiveMult = g_navi.shaderMult[i] * (1.0f - 0.35f * g_navi.indoor);
    }
    for (const auto& f : g_navi.fx) {
        const auto c = mixWhite(f.white);
        f.mat->baseColor = {c.red, c.green, c.blue, 1.0f};
        f.mat->baseColorScale = f.scale * g_settings.naviGlow *
                                 (1.0f + (g_settings.naviIndoorGlow - 1.0f) * g_navi.indoor) * (1.0f + 0.6f * pulse);
    }

    if (++g_navi.frames % 600 == 1) {
        spdlog::info("navi: at ({:.0f}, {:.0f}, {:.0f}), {} from the player, clip {}{}", g_navi.pos.x, g_navi.pos.y,
                     g_navi.pos.z, static_cast<int>((g_navi.pos - pp).Length()),
                     g_navi.clip >= 0 ? g_naviData.clips[g_navi.clip].name : "-", locked ? ", over the target" : "");
    }
}

#include "hearts_hud.inl"  // OoT hearts in place of the health bar (follow mode)
#include "link_voices.inl"  // Link's combat voice (follow mode)
#include "item_menu.inl"  // OoT item menu: hold Back while following (draws through hearts_hud.inl's overlay hook)
#include "item_tools.inl"  // OoT's tools in Skyrim: the bow on RT -> a Skyrim bow (follow mode)
#include "item_models.inl"  // the remake's tool models on Link
#include "bomb_fx.inl"  // the bomb's red fuse glow (a light) and the remake's explosion, with its light (2026-11-30)
#include "hit_fx.inl"   // the remake's hit effects where Link's blade lands: sparks, flares, blocked flash (2026-12-01)
#include "tunics.inl"  // the Zora and Goron tunics: Link's look, water breathing / resistances, cold water (2026-11-29)
#include "dialogue_ui.inl"  // OoT-style dialogue window over Skyrim's dialogue menu (draws through hearts_hud.inl)
#include "thuum_menu.inl"  // the item menu's Thu'um page: Skyrim shouts and powers on RT (2026-11-27)
#include "menu_ui.inl"  // the remake-style item menu (Items / Thu'um pages) and the art the HUD shares (2026-11-29)
#include "map_ui.inl"  // the bridge menu's Map tab: Skyrim's maps in the remake's style (2026-11-30)
#include "item_get.inl"  // OoT's item get on key / quest item pickups: pose, held item, fanfare (2026-11-27)
#include "aim_camera.inl"  // OoT's aim camera (bow...): Skyrim's camera where OoT's is; reticle in oot_hud.inl
#include "oot_hud.inl"  // OoT-style HUD while following: buttons, magic meter, rupees (draws through hearts_hud.inl)
#include "compass_ui.inl"  // Skyrim's compass bar restyled like the remake (draws through hearts_hud.inl)
#include "enemy_bars.inl"  // OoT-style enemy health: the target's bar, floating bars; Skyrim's meter hidden (2026-11-30)
#include "scrub_shop.inl"  // the Business Scrub's shop in Skyrim (seed on RT; draws through the dialogue window)
#include "epona_horse.inl"  // Epona herself: the remake's model and clips on her own horse, called by Epona's Song (2026-11-29)
#include "oot_enemies.inl"  // the remake's enemies (model + OoT clips) on Relics of Hyrule's enemies (2026-11-29)
#include "oot_behave.inl"  // OoT's behaviours for those enemies: guards, dodges, grabs, vanishing... (2026-11-30)
// For rider_pose.inl: the clip Epona's model plays on this horse right now (her name), its phase 0..1 and her size.
namespace eponahorse {
bool RiderSync(const RE::Actor* horse, const char*& clip, float& phase, bool& loop, float& size) {
    if (!IsEpona(horse) || !g.root || !g.host || !g.cur.Valid()) return false;
    if (g.cur.gait) {  // her gait (epona_horse.inl Locomote): the gear's own clip at the shared stride phase
        const int base = g_gears[g.cur.gear].base;
        if (base < 0) return false;
        clip = g_data.clips[base].name.c_str();
        loop = true;
        phase = g.cur.phase;
    } else {
        if (g.cur.clip >= static_cast<int>(g_data.clips.size())) return false;
        const auto& c = g_data.clips[g.cur.clip];
        const float d = c.Duration();
        clip = c.name.c_str();
        loop = g.cur.loop;
        phase = d > 0.0f ? (g.cur.loop ? std::fmod(g.cur.t, d) / d : std::min(g.cur.t / d, 1.0f)) : 0.0f;
    }
    size = C().scale > 0.0f ? C().scale : g.fitScale;
    return true;
}
// For epona_ride.inl: a gait's own speed (its root motion) at her size on this horse, Skyrim units a second; 0 when the
// horse isn't Epona with her model and clips
float GaitSpeed(const RE::Actor* horse, int gear) {
    if (!IsEpona(horse) || !C().model || !g.root || gear < 0 || gear > 3) return 0.0f;
    InitGears();
    if (g_gears[gear].base < 0) return 0.0f;
    const float size = C().scale > 0.0f ? C().scale : g.fitScale;
    return g_gears[gear].speed * kModelUnits * size;
}
}  // namespace eponahorse
#include "ocarina.inl"  // the ocarina played in Skyrim: notes, songs and their effects (Ocarina on RT)
#include "oot_magic.inl"  // OoT's magic: costs from the one meter, no regen, Nayru's Love, Farore's Wind (2026-11-28)
#include "lens_truth.inl"  // the Lens of Truth: invisible actors seen, secret vampires / werewolves found (2026-11-29)
#include "shield_deflect.inl"  // OoT's shield deflect: a timed block staggers the attacker, sends arrows back (2026-11-29)
#include "mirror_shield.inl"  // the Mirror Shield bounces / absorbs spells, Twinrova style; charged beam on lowering (2026-11-29)
#include "master_sword.inl"  // the Master Sword: x1.5 on undead / daedra / dragons, banish, BotW's blade glow (2026-11-29)
#include "relics_compat.inl"  // Relics of Hyrule: OoT's songs cast its song spells; its ocarinas follow OoT's (2026-11-29)
#include "masks.inl"  // the remake's masks on d-pad up: on Link's head, Relics of Hyrule's masks, the Mask of Truth (2026-12-01)
#include "child_gear.inl"  // turning into young Link gives the Kokiri Sword and Deku Shield if he has none (2026-12-01)
#include "oot_drops.inl"  // OoT-style drops from broken things (Destructible Skyrim), no health regen (2026-11-28)
#include "grass_cut.inl"  // grass cut by the sword: plants hidden, leaves fly, OoT drops (2026-11-29)
#include "smash.inl"      // OoT's swings break destructibles (pots, barrels: Destructible Skyrim) (2026-11-29)
#include "great_spin.inl"  // the Great Spin perk: charged spin + magic -> bigger, harder, OoT's whirl (2026-11-29)
#include "blade_hit.inl"   // sword hits from Link's actual blade, swept while OoT's hitbox is live (2026-11-30)
#include "oif_hits.inl"    // Skyrim hits on objects (swings, Din's Fire, bombs) for Object Impact Framework (2026-12-01)
#include "lift_throw.inl"  // OoT's lift and throw: hold A on a pot / barrel, RT throws (Grab And Throw's distraction) (2026-12-01)
#include "deku_fire.inl"   // the lit Deku Stick: catches fire at torches / campfires (True Light's lists), burns, lights (2026-12-01)
#include "double_defense.inl"  // the Double Defense perk: half damage taken, gold-rimmed hearts (2026-11-29)
#include "sneak.inl"  // Link's sneak: R3, a crouch, Skyrim's stealth, slower and quieter (2026-11-27)
#include "sprint.inl"  // B-sprint: faster follow steps than OoT's, Skyrim stamina cost (2026-11-29)
#include "navi_hints.inl"  // Navi's hints on D-pad right, from SKSE\Plugins\OoTBridgeNaviHints\*.json (2026-11-28)
#include "navi_comments.inl"  // Navi's little comments in the remake's speech balloon (2026-11-29; same namespace)
#include "outfit_look.inl"  // NPCs notice Link's look: ORF's keywords answered for Link, the bridge's own remarks (2026-11-29)
#include "settings_tab.inl"  // the item menu's Settings tab: bridge settings switched in game, saved to the INI (2026-11-29)
#include "ui_sounds.inl"  // the remake's UI sounds on the bridge's own windows, OoT's low-health beep (2026-11-30)

// The hidden Skyrim body's faster swing (AttackSpeed): weaponSpeedMult is held every tick while following with a
// melee weapon (or fists) out, so it is already in the graph when an attack starts. Not with a bow, crossbow, staff or
// spell in the right hand (their draw/cast has its own speed), not during the other session's bow use (BowBusy).
// When it stops being wanted, the value the graph had before goes back once.
void HoldAttackSpeed(RE::PlayerCharacter* player, bool loaded) {
    static bool holding = false;
    static float before = 1.0f;
    bool want = false;
    if (player && loaded && g_engaged && g_settings.attackSpeed > 1.0f && !itemtools::BowBusy()) {
        auto* state = player->AsActorState();
        const auto ws = state ? state->GetWeaponState() : RE::WEAPON_STATE::kSheathed;
        const bool out = ws == RE::WEAPON_STATE::kDrawn || ws == RE::WEAPON_STATE::kDrawing ||
                         ws == RE::WEAPON_STATE::kWantToDraw;
        auto* obj = player->GetEquippedObject(false);
        auto* weap = obj ? obj->As<RE::TESObjectWEAP>() : nullptr;
        const bool melee = !obj || (weap && !weap->IsBow() && !weap->IsCrossbow() && !weap->IsStaff());
        want = out && melee;
    }
    if (want) {
        if (!holding) {
            holding = true;
            before = 1.0f;
            player->GetGraphVariableFloat("weaponSpeedMult", before);
            if (before <= 0.0f || before > 4.0f) before = 1.0f;  // already ours (or junk): Skyrim's normal speed
            spdlog::info("swing: holding weaponSpeedMult {:.1f} (was {:.2f})", g_settings.attackSpeed, before);
        }
        player->SetGraphVariableFloat("weaponSpeedMult", g_settings.attackSpeed);
    } else if (holding) {
        holding = false;
        if (player && loaded) player->SetGraphVariableFloat("weaponSpeedMult", before);
        spdlog::info("swing: weaponSpeedMult back to {:.2f}", before);
    }
}

void MainThreadTick();

struct PlayerUpdateHook {
    static void Update(RE::PlayerCharacter* a_this, float a_delta) {
        s_update(a_this, a_delta);
        // Follow runs here, every frame, right after Skyrim moved the player (2026-11-23: from the 16 ms timer it
        // missed frames, and on those Skyrim's own locomotion turned and moved the character: the shaking).
        g_lastFrameTickNs = Clock::now().time_since_epoch().count();
        MainThreadTick();
        animint::Tick(a_this, a_delta);  // door / chest clips, Animated Interactions' clip (animated_interactions.inl)
        hitreact::Tick(a_this, a_delta);  // hit reactions: what hit him, the running one (hit_react.inl)
        damageflash::Frame(a_delta);  // OoT's red pulse on Link after a hit (damage_flash.inl)
        linkfreeze::Tick();  // tapping X breaks a paralysis sooner (link_freeze.inl)
        btps::Tick();  // Better Third Person Selection's widget hidden while OoT has the pad
        hitbox::Tick(a_this);
        LinkModelFrame(a_this, a_delta);
        uwcompat::Frame(a_this);  // bubbles from Link's head in the water; Underwater NG's swim speed (underwater_compat.inl)
        dekufire::Frame(a_this, a_delta);  // the lit Deku Stick's flame, light, fire hits and burn-down (deku_fire.inl)
        NaviFrame(a_this, a_delta);
        eponahorse::Frame(a_this, a_delta);
        ootenemies::Frame(a_this, a_delta);
        ootbehave::Frame(a_this, a_delta);  // their OoT behaviours (oot_behave.inl)
    }
    static void Install() {
        REL::Relocation<std::uintptr_t> vtbl{RE::VTABLE_PlayerCharacter[0]};
        s_update = vtbl.write_vfunc(0xAD, Update);
    }
    static inline REL::Relocation<decltype(Update)> s_update;
};

// Runs on Skyrim's main thread.
void MainThreadTick() {
    g_taskPending = false;
    if (!g_block) {
        return;
    }
    ++g_hostTick;
    {
        static Clock::time_point lastSecond{}, lastQuarter{};
        const auto nowC = Clock::now();
        g_secondTick = nowC - lastSecond >= std::chrono::seconds(1);
        if (g_secondTick) lastSecond = nowC;
        g_quarterTick = nowC - lastQuarter >= std::chrono::milliseconds(250);
        if (g_quarterTick) lastQuarter = nowC;
    }

    ootbridge::HostState host{};
    host.tick = g_hostTick;
    host.time = std::chrono::duration<double>(Clock::now() - g_start).count();
    host.hostPid = ::GetCurrentProcessId();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    const bool loaded = player && player->Is3DLoaded() && !(ui && ui->numPausesGame > g_bridgePauseHeld);
    host.inGame = loaded ? 1 : 0;
    {
        // Age hotkey: one request per press, at most every 15 s (OoT allows one switch per 8 s and loads a map).
        static std::uint8_t ageRequest = 0;
        static Clock::time_point lastAgeRequest{};
        if (g_ageToggle.exchange(false)) {
            const auto nowA = Clock::now();
            struct SourceReset {
                ~SourceReset() { g_ageToggleSource = "hotkey"; }
            } sourceReset;
            if (!g_guestAlive) {
                RE::SendHUDMessage::ShowHUDMessage("OoT Bridge: OoT isn't connected, can't switch Link's age", nullptr, false);
            } else if (lastAgeRequest.time_since_epoch().count() != 0 && nowA - lastAgeRequest < std::chrono::seconds(15)) {
                RE::SendHUDMessage::ShowHUDMessage("OoT Bridge: wait a moment before switching age again", nullptr, false);
            } else {
                ++ageRequest;
                lastAgeRequest = nowA;
                const bool shrine = std::string_view(g_ageToggleSource) == "shrine";
                RE::SendHUDMessage::ShowHUDMessage(
                    g_linkChild ? (shrine ? "Akatosh turns time forward: Link grows up..." : "OoT Bridge: Link grows up...")
                                : (shrine ? "Akatosh turns time back: Link turns young..." : "OoT Bridge: Link turns young..."),
                    nullptr, false);
                spdlog::info("age switch requested by the {} ({} -> {}), request {}", g_ageToggleSource,
                             g_linkChild ? "child" : "adult", g_linkChild ? "adult" : "child", ageRequest);
                g_agePreBlackAt = Clock::now();  // black from now (LinkModelFrame)
            }
        }
        host.ageRequest = ageRequest;
    }
    host.hostFlags = static_cast<std::uint8_t>((g_menuHasPad || itemmenu::WantsPad() || ootshop::WantsPad() || itemget::WantsPad() || hitreact::WantsPad() || linkfreeze::WantsPad() || ootocarina::WantsPad() || ootmagic::WantsPad() ? ootbridge::host_flags::kWantsPad : 0) |
                                               (g_followWanted && g_ootHasPad ? ootbridge::host_flags::kFollowing : 0) |
                                               (g_followWanted && g_ootHasPad && g_settings.unlimitedResources ? ootbridge::host_flags::kUnlimited : 0) |
                                               (g_followWanted && g_ootHasPad && (sneak::Active() || linkfreeze::Slowed()) ? ootbridge::host_flags::kSneakWalk : 0) |
                                               (g_followWanted && g_ootHasPad && g_lock.active && g_lock.talk ? ootbridge::host_flags::kTalkFocus : 0) |
                                               (g_followWanted && g_ootHasPad && g_lock.talkReady ? ootbridge::host_flags::kTalkReady : 0) |
                                               (g_followWanted && g_ootHasPad && mirrorshield::Holding() ? ootbridge::host_flags::kStickHold : 0));
    if (player) {
        const auto p = player->GetPosition();
        host.playerPos = {p.x, p.y, p.z};
        host.playerHeading = player->GetAngleZ();
    }
    WriteHost(host);

    bool gotGuest = false;
    if (g_block->magic == ootbridge::kMagic && g_block->version == ootbridge::kVersion) {
        ootbridge::GuestState fresh{};
        gotGuest = ReadGuest(fresh);
        if (gotGuest) {
            g_guest = fresh;
            // child Link with a tool busy: OoT's sword isn't out, whatever the reader's grip check reads (2026-11-29:
            // "young link still drawing and swinging sword when using a tool" - the slingshot sits in the hand the
            // check watches, and its "out" drew his sword and put the slingshot away)
            if (g_linkChild && itemtools::ChildToolBusy()) {
                // said when OoT's sword reads "out" but stays hidden over a second (2026-11-30: the child sword never drew)
                static std::chrono::steady_clock::time_point hiddenSince{}, said{};
                const auto nowH = std::chrono::steady_clock::now();
                if (g_guest.actionFlags & ootbridge::guest_action_flags::kSwordOut) {
                    if (hiddenSince.time_since_epoch().count() == 0) hiddenSince = nowH;
                    if (nowH - hiddenSince > std::chrono::seconds(1) && nowH - said > std::chrono::seconds(5)) {
                        said = nowH;
                        const char* why = itemtools::ChildToolWhy();
                        spdlog::info("swing: OoT's sword reads out but stays hidden: {}", why ? why : "a tool just put away");
                    }
                } else {
                    hiddenSince = {};
                }
                g_guest.actionFlags &= static_cast<std::uint8_t>(~ootbridge::guest_action_flags::kSwordOut);
            }
            // the same with the hookshot up (2026-11-29: "when pulling out the hookshot link shakes": the sword drew)
            if (!g_linkChild && itemtools::HookBusy())
                g_guest.actionFlags &= static_cast<std::uint8_t>(~ootbridge::guest_action_flags::kSwordOut);
        } else {
            ++g_guestReadFails;  // keep the last good copy
        }
    } else {
        g_guest = {};  // wrong layout: nothing in it is usable
    }
    const ootbridge::GuestState& guest = g_guest;
    if (gotGuest && guest.tick != g_lastGuestTick) {
        g_lastGuestTick = guest.tick;
        g_lastGuestChangeTime = Clock::now();
        if (!g_guestAlive) {
            g_guestAlive = true;
            spdlog::info("brain up: reader pid {}, guest tick {}, status {:#x}", guest.readerPid, guest.tick, guest.status);
        }
    } else if (g_guestAlive && Clock::now() - g_lastGuestChangeTime > std::chrono::milliseconds(500)) {
        g_guestAlive = false;
        spdlog::info("brain stale: guest tick stuck at {}", g_lastGuestTick);
    }

    UpdateBackgroundBlock();
    freeclimb::Tick(player);  // is FreeClimb holding the player, and how does it move him (freeclimb_compat.inl)
    FollowTick(player, guest, loaded);
    epona::Frame(player);  // lets go of a horse Epona's steering no longer rides
    UpdateHearts(player, guest, loaded);
    UpdateVoices(player, loaded);
    UpdateMoveVoices(guest);
    UpdatePlayerVoiceMute(player, loaded);
    HoldAttackSpeed(player, loaded);
    if (!g_drawOverlay) {
        g_drawOverlay = &itemmenu::DrawCallback;
    }
    itemmenu::Tick(player, loaded);
    if (!g_drawDialogue) g_drawDialogue = &ootdialogue::DrawCallback;
    ootdialogue::Tick();
    if (!g_drawHud) g_drawHud = &oothud::DrawCallback;
    aimcam::Tick(player, guest, loaded);
    lockcam::Tick(player, loaded);  // the remake's Z-target camera, its DoF and vignette (lock_camera.inl)
    oothud::Tick(player, loaded, guest);
    ootocarina::SetOoTOcarinaOut(gotGuest && (guest.status & ootbridge::guest_status::kOcarinaOut) != 0);
    lenstruth::SetOoTLens(gotGuest && (guest.status & ootbridge::guest_status::kLensActive) != 0);
    if (!g_drawCompass) g_drawCompass = &ootcompass::DrawCallback;
    ootcompass::Tick();
    enemybars::Tick(player, loaded);  // the enemy health bars (draws through hearts_hud.inl)
    ootshop::Tick(player, loaded);  // after ootdialogue::Tick: the shop uses the dialogue window
    if (!g_drawOcarina) g_drawOcarina = &ootocarina::DrawCallback;
    ootocarina::Tick(player, loaded);
    ootmagic::Tick(player, loaded);  // after ootshop::Tick (both may use the dialogue window)
    lenstruth::Tick(player, loaded);  // after ootmagic::Tick (the Lens drains its meter)
    ootsmash::Tick(player, loaded);  // OoT's swings break pots / barrels (their breaks reach ootdrops::Tick next)
    oifhits::Tick(player, loaded);   // ...and hit other objects (OIF: hay burns, campfires relight, food is cut)
    ootlift::Tick(player, loaded, gotGuest && (guest.status & ootbridge::guest_status::kInEvent) != 0);  // lift / carry / throw
    ootdrops::Tick(player, loaded);  // after ootmagic::Tick (magic jars use its units)
    mirrorshield::Tick(player, loaded);  // the Mirror Shield's catches (queued by its CheckAbsorb hook), charge, release
    relicscompat::Tick(player, loaded);  // Relics of Hyrule: its ocarinas kept with OoT's
    masks::Tick(player, loaded);  // the mask Link wears; Relics of Hyrule's for OoT's; the Mask of Truth's thoughts
    childgear::Tick(player, loaded);  // young Link's Kokiri Sword and Deku Shield, given once the age switch is done
    mastersword::Tick(player, loaded);   // the Master Sword's glow near undead / daedra / dragons
    ootgrass::Tick(player, loaded);  // after ootdrops::Tick (its cuts spawn ootdrops' pickups)
    greatspin::Tick(player, loaded,
                    (guest.status & ootbridge::guest_status::kAction) ? guest.actionFlags : std::uint8_t{0},
                    (guest.status & ootbridge::guest_status::kInEvent) != 0);
    bladehit::Tick(player, loaded && g_engaged,  // the sword's sweep while OoT's hitbox is live (after the gear moved)
                   (guest.status & ootbridge::guest_status::kAction) ? guest.actionFlags : std::uint8_t{0});
    hitfx::Resolve();  // the blade's hits this frame -> the remake's hit effects (hit_fx.inl)
    hitfx::Frame();
    doubledefense::Tick(player, loaded);  // the hearts' gold rim while the perk is owned
    tunics::Tick(player, loaded);  // the worn tunic's shapes and ability (after itemmenu::Tick: a tunic chosen there)
    itemmenu::CheckAck();
    itemtools::Tick(player, loaded, (guest.status & ootbridge::guest_status::kInEvent) != 0);
    sneak::Tick(player, g_engaged && loaded, (guest.status & ootbridge::guest_status::kInEvent) != 0,
                (guest.status & ootbridge::guest_status::kStickTurned) != 0);
    sprint::Tick(player, g_engaged && loaded && g_ootHasPad, (guest.status & ootbridge::guest_status::kInEvent) != 0);
    itemget::Tick(player, loaded);
    if (!g_drawNavi) g_drawNavi = &navihints::DrawCallback;
    navihints::Tick(player, loaded, (guest.status & ootbridge::guest_status::kInEvent) != 0);  // after the other windows
    uisounds::Tick(player, loaded);  // after every window it listens to (src/ui_sounds.inl)
    if (g_lock.active && (!player || !g_engaged || g_seated)) {
        LockRelease(!g_engaged ? "follow off" : "seated");
    }

    if (g_secondTick) {
        spdlog::info("host tick {} t={:.2f} inGame={} player=({:.1f}, {:.1f}, {:.1f}) heading={:.3f} | guest {} tick {} "
                     "status {:#x} link=({:.2f}, {:.2f}, {:.2f}) readfails={}",
                     host.tick, host.time, host.inGame, host.playerPos.x, host.playerPos.y, host.playerPos.z,
                     host.playerHeading, g_guestAlive ? "alive" : "absent", guest.tick, guest.status, guest.linkPos.x,
                     guest.linkPos.y, guest.linkPos.z, g_guestReadFails);
        g_guestReadFails = 0;
    }
}

void TimerThread() {
    auto* tasks = SKSE::GetTaskInterface();
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        // Only while the per-frame hook is quiet (menus, loading, pause): the heartbeat and pad hand-over go on.
        const auto sinceFrame = Clock::now().time_since_epoch().count() - g_lastFrameTickNs.load();
        if (sinceFrame < std::chrono::duration_cast<Clock::duration>(std::chrono::milliseconds(100)).count()) {
            continue;
        }
        if (!g_taskPending.exchange(true)) {
            tasks->AddTask(MainThreadTick);
        }
    }
}

void OnMessage(SKSE::MessagingInterface::Message* message) {
    if (message->type == SKSE::MessagingInterface::kDataLoaded) {
        g_block = MapBlock();
        g_pose = MapPose();
        LoadSettings();
        fluidmotion::ApplyCompat();  // Fluid Motion's player layer off before the first save load re-reads its INI
        parkourcompat::OnDataLoaded();  // SkyParkour's block variable, Better Jumping, the Paraglider's glide
        traversalcompat::OnDataLoaded();  // EVG Animated Traversal, AMR, StepUpOnto, NPC Pathing, Community Shaders
        modcompat::OnDataLoaded();  // SKSE Menu Framework, Detailed MiniMap, the collision / combat mods (mod_compat.inl)
        animint::OnDataLoaded();  // Animated Interactions: repair result and settings (animated_interactions.inl)
        btps::OnDataLoaded();  // Better Third Person Selection's API (animated_interactions.inl)
        freeclimb::OnDataLoaded();  // FreeClimb: its settings; follow's handover and Link's wall climb (freeclimb_compat.inl)
        ootenemies::ApplyUndead();  // ActorTypeUndead on Relics of Hyrule's Bubbles and Poes (oot_enemies.inl)
        ootenemies::InjectLists();  // Relics of Hyrule's enemies in Skyrim's encounter lists (oot_enemies.inl)
        g_modelWanted = g_settings.showModel;
        LoadSkyrimRig();
        InstallInputHooks();
        sprint::FootstepHook::Install();  // B-sprint: the player's run steps sound as sprint steps (sprint.inl)
        PlayerUpdateHook::Install();
        aimcam::TpsHook::Install();
        InstallPresentHook();
        g_animMode = g_settings.animMode;
        if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
            input->AddEventSink(InputSink::Get());
        }
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESActivateEvent>(ShrineSink::Get());
            spdlog::info("age: shrine prayers watched (AgeShrine \"{}\")", g_settings.ageShrine);
        }
        greatspin::InstallPerk();  // the Great Spin perk into the One-Handed tree (OoTBridgeGreatSpin.esp)
        doubledefense::InstallPerk();  // the Double Defense perk into the Light Armor tree (OoTBridgeDoubleDefense.esp)
        tunics::Install();  // the tunics' abilities (OoTBridgeTunics.esp) and the cold-water guards
        hitreact::Install();  // the hit watch and the remake's damage clips (hit_react.inl)
        linkfreeze::Install();  // paralysis on the player -> OoT's Link frozen (link_freeze.inl)
        enemybars::Install();  // the enemy health bars' settings and hit watch (enemy_bars.inl)
        lockcam::LoadSettings();  // the lock-on camera's settings (lock_camera.inl)
        outfitlook::Install();  // Outfit Recognition Framework hears Link's look; NPC remarks (outfit_look.inl)
        std::thread(TimerThread).detach();
        spdlog::info("data loaded; timer started");
    } else if (message->type == SKSE::MessagingInterface::kSaveGame) {
        RestorePlayerVoice("saving");  // never saved with the borrowed voice type; the next tick puts it back
        itemtools::ReleaseStuns("saving");  // never saved with an actor's AI off
        hitbox::Restore(RE::PlayerCharacter::GetSingleton(), "saving");  // never saved small; the next frame shrinks again
        lenstruth::OnSaveOrLoad("saving");  // never saved with an invisibility suspended by the Lens
        masks::OnSaveOrLoad("saving");  // never saved with a Relics of Hyrule mask added for OoT's
        lockcam::Restore("saving");  // the lock-on DoF override let go
        ootlift::OnSaveOrLoad("saving");  // a lifted / flying pot or barrel back where it stood (never saved underground)
    } else if (message->type == SKSE::MessagingInterface::kPreLoadGame) {
        RestorePlayerVoice("loading");
        itemtools::ReleaseStuns("loading");
        hitbox::Restore(RE::PlayerCharacter::GetSingleton(), "loading");
        lenstruth::OnSaveOrLoad("loading");
        masks::OnSaveOrLoad("loading");
        lockcam::Restore("loading");
        ootlift::OnSaveOrLoad("loading");
    } else if (message->type == SKSE::MessagingInterface::kPostLoadGame ||
               message->type == SKSE::MessagingInterface::kNewGame) {
        if (!g_followOnLaunchDone) {  // the launch's first load: follow starts once OoT's Link is there
            g_followOnLaunchDone = true;
            g_followOnLaunchArmed = g_settings.followOnLaunch;
            spdlog::info("follow at launch: {}", g_settings.followOnLaunch ? "armed (starts when OoT's Link is there)"
                                                                           : "off (FollowOnLaunch=0)");
        }
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            player->RemoveAnimationGraphEventSink(AttackAnimSink::Get());
            const bool ok = player->AddAnimationGraphEventSink(AttackAnimSink::Get());
            spdlog::info("player animation events {} (swing timing)", ok ? "watched" : "NOT watched");
        }
    }
}

}  // namespace

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SKSE::Init(skse, {.trampoline = true, .trampolineSize = 192});  // the deflect hook's call (14 bytes), the knockdown hook (14 + 19), the impact sound hook (14 + 19)
    SetupLog();
    parkourcompat::PrepareSkyParkourVars();  // before SkyParkourNG.dll loads (name order) and reads its CustomVars
    animint::RepairAtLoad();  // Animated Interactions' two call hooks are misplaced on 1.7.104 (it loaded before us)
    crashreport::Install();
    mastersword::LoadSettings();  // (before deflect::Install: the Master Sword needs its ProcessHit wrapper too)
    damageflash::LoadSettings();  // OoT's red flash when hurt (src/damage_flash.inl)
    hitreact::LoadSettings();  // (before deflect::Install: the knockdown's invincibility needs the ProcessHit wrapper)
    hitreact::InstallKnockHook();  // Skyrim's knockdowns of the player -> OoT's (src/hit_react.inl)
    hitfx::InstallImpactSoundHook();  // Skyrim's impact sounds muted on Link's blade hits (src/hit_fx.inl)
    deflect::Install(mastersword::WantsHitHook() || hitreact::WantsHitHook());  // the timed-block check on melee hits (src/shield_deflect.inl)
    mirrorshield::Install();  // the Mirror Shield's check on hostile spells (src/mirror_shield.inl)
    const auto ver = skse->RuntimeVersion();
    spdlog::info("OoTBridgeSkyrim loaded, protocol v{}, runtime {}", ootbridge::kVersion, ver.string());
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    eponahorse::RegisterSerialization();  // Epona's reference in the co-save (src/epona_horse.inl)
    return true;
}
