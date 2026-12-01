// ---- Ledge mantle: OoT Link's own climb-up, in Skyrim's world ----------------------------------------------------
// Included by plugin.cpp after CheckStep / UpdateJumpLift and before FollowTick.
//
// User, 2026-11-25: "add the mantle link does when he jumps and grabs something". OoT Link walks a flat safe field, so
// OoT never climbs by itself: follow mode looks for a ledge in front of Link in Skyrim's collision, and when Link pushes
// into one (or jumps at one) it plays OoT's climb clips on the model while it carries the player up onto the ledge.
//   - up to 1.15 m: Stair_HandClimb_90cm (hands on the ledge, step up), root motion scaled to the real height
//   - up to 1.65 m: Stair_HandClimb_140cm
//   - up to kMantleMaxM: Cliff_Hold_Jump (jump up and grab the edge) then Cliff_Climb_Ed (pull up from hanging)
// _Sword variants while OoT's sword is out. Clips: SKSE\Plugins\OoTBridgeLinkAnims.bin, baked from the user's own romfs
// by tools/bake_link_anims.py (local transforms per bone, metres, quaternions; 30 frames/s; Root carries root motion).
// The player follows the root motion (so the camera rises with Link); the model's Root bone is zeroed meanwhile.

constexpr float kMantleMaxM = 2.6f;        // highest ledge Link grabs (OoT adult: hanging root 1.93 m below the top + a jump)
// walking into a ledge g_settings.mantlePushSeconds (MantlePushSeconds) starts the climb; out of combat a jump at once
constexpr float kMantleWallGapM = 0.30f;
// Young Link (2026-11-28, user: "child link mantling not working"): the climbs are adult Link's clips, posed on his own
// bone lengths (mantle_pose.inl). His reach, the clip thresholds, the wall gap and the forward travel are scaled by
// his size (Skl_Root 0.584 / 0.906 m, plugin.cpp kChildClipScale); the height is fitted exactly as for the adult.
namespace swim { bool LinkIsChild(); }  // plugin.cpp (g_linkChild is defined after this file)
inline float MantleSize() { return swim::LinkIsChild() ? 0.645f : 1.0f; }    // the clips have the ledge's face this far in front of Link's root
constexpr float kMantleBlendSeconds = 0.15f;

struct MantleClip {
    std::string name;
    std::uint32_t frames = 0;
    float fps = 30.0f;
    RE::NiPoint3 rootMotion{};   // last frame's Root translation, metres, OoT axes (y up, z forward)
    std::vector<float> data;     // frames x bones x 8 (px py pz qx qy qz qw s)
    float Duration() const { return frames > 1 ? (frames - 1) / fps : 0.0f; }
};

struct MantleAnims {
    bool tried = false, ok = false;
    std::vector<std::string> bones;
    std::vector<MantleClip> clips;
    int rootBone = -1;
    int Find(std::string_view name) const {
        // names are char[32] in the file: one longer than 31 is stored cut (tools/bake_link_anims.py, 2026-11-28)
        const std::string_view key = name.substr(0, std::min<std::size_t>(name.size(), 31));
        for (std::size_t i = 0; i < clips.size(); ++i) {
            if (clips[i].name == key) return static_cast<int>(i);
        }
        return -1;
    }
} g_mantleAnims;

bool LoadMantleAnims() {
    auto& a = g_mantleAnims;
    if (a.tried) return a.ok;
    a.tried = true;
    auto fail = [](const char* why) {
        spdlog::warn("mantle: {} - climbing off", why);
        return false;
    };
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeLinkAnims.bin", std::ios::binary);
    if (!f) return fail("SKSE\\Plugins\\OoTBridgeLinkAnims.bin not found");
    char magic[4]{};
    std::uint32_t version = 0, nb = 0, nc = 0;
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(&version), 4);
    f.read(reinterpret_cast<char*>(&nb), 4);
    f.read(reinterpret_cast<char*>(&nc), 4);
    if (!f || std::memcmp(magic, "LNKA", 4) != 0 || version != 1 || nb == 0 || nb > 1000 || nc == 0 || nc > 256)  /* (64 until 2026-11-29: the file passed 64 clips) */ {
        return fail("OoTBridgeLinkAnims.bin has an unknown layout");
    }
    a.bones.resize(nb);
    for (auto& b : a.bones) {
        char name[32]{};
        f.read(name, 32);
        b.assign(name, strnlen(name, 32));
        if (b == "Root") a.rootBone = static_cast<int>(&b - a.bones.data());
    }
    for (std::uint32_t c = 0; c < nc; ++c) {
        MantleClip clip;
        char name[32]{};
        f.read(name, 32);
        clip.name.assign(name, strnlen(name, 32));
        float rm[3]{};
        f.read(reinterpret_cast<char*>(&clip.frames), 4);
        f.read(reinterpret_cast<char*>(&clip.fps), 4);
        f.read(reinterpret_cast<char*>(rm), 12);
        if (!f || clip.frames == 0 || clip.frames > 20000 || !(clip.fps > 0.0f)) return fail("OoTBridgeLinkAnims.bin is cut short");
        clip.rootMotion = {rm[0], rm[1], rm[2]};
        clip.data.resize(static_cast<std::size_t>(clip.frames) * nb * 8);
        f.read(reinterpret_cast<char*>(clip.data.data()), static_cast<std::streamsize>(clip.data.size() * sizeof(float)));
        if (!f) return fail("OoTBridgeLinkAnims.bin is cut short");
        // Jittering tracks dropped (2026-11-28, young Link's arm "jerking back and forth non stop" over the slingshot /
        // boomerang aim - the arm probe put it in the item overlays at Clavicle_L): the baked clavicle tracks jump
        // frame to frame in nearly every clip (Child_Sling_Attack_Charge Clavicle_L ~36 deg a frame, OoT's own stream
        // ~0). A track whose frame-to-frame turning is over 3x what it turns sampled every 5th frame (and > 2 deg a
        // frame), or > 20 deg a frame on average, is marked untracked: the bone keeps the live pose. Measured on the
        // shipped file: only clavicles qualify (ratios 3.2-7.3 and Child_Guard_Crouch's 31 deg a frame); every other
        // track is <= 2.2 (the swim strokes, hook clips and fingers included).
        if (clip.frames >= 11) {
            const auto F = static_cast<std::size_t>(clip.frames);
            auto turn = [&](std::size_t fa, std::size_t fb, std::size_t b) {
                const float* p = &clip.data[(fa * nb + b) * 8 + 3];
                const float* q = &clip.data[(fb * nb + b) * 8 + 3];
                const float d = std::clamp(std::abs(p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3]), 0.0f, 1.0f);
                return 2.0f * std::acos(d) * 57.29578f;
            };
            std::string dropped;
            for (std::size_t b = 0; b < nb; ++b) {
                if (clip.data[b * 8 + 7] < 0.0f) continue;  // untracked already
                float fine = 0.0f, coarse = 0.0f;
                for (std::size_t fr = 0; fr + 1 < F; ++fr) fine += turn(fr, fr + 1, b);
                const std::size_t steps = (F - 1) / 5;
                for (std::size_t k = 0; k < steps; ++k) coarse += turn(k * 5, k * 5 + 5, b);
                coarse *= static_cast<float>(F - 1) / static_cast<float>(5 * steps);
                const float mean = fine / static_cast<float>(F - 1);
                // young Link's clavicles always (2026-11-29: "the jerking motion was just passed on the the opposite arm
                // now that holds the slingshot" - Child_Sling_Attack_Charge's Clavicle_R jitters ~2-5 deg a frame, under
                // the ratio test, and the arm probe put 64-83 deg of travel per 0.5 s on it from the overlays alone)
                // (only the slingshot's clips: dropping them from all of young Link's clips splayed his arms out over
                // the boomerang's throw / catch / hold - user screenshot 2026-11-29 - the arms' own tracks expect them)
                // and the boomerang's aim hold alone (2026-11-30: its Clavicle_R moved 12-26 deg per 0.5 s with no net
                // turn while the stream's stood still - the same shake; the throw / catch keep theirs, as above)
                const bool childClavicle = (clip.name.starts_with("Child_Sling_") || clip.name == "Child_Boomerang_Charge") &&
                                           a.bones[b].starts_with("Clavicle_");
                if (childClavicle || (mean > 2.0f && fine > 3.0f * std::max(coarse, 1e-3f)) || mean > 20.0f) {
                    for (std::size_t fr = 0; fr < F; ++fr) clip.data[(fr * nb + b) * 8 + 7] = -1.0f;
                    dropped += std::format("{}{} ({:.0f} deg/frame)", dropped.empty() ? "" : ", ", a.bones[b], mean);
                }
            }
            if (!dropped.empty()) spdlog::info("link anims: {}: jittering tracks dropped: {}", clip.name, dropped);
        }
        a.clips.push_back(std::move(clip));
    }
    if (a.rootBone < 0) return fail("OoTBridgeLinkAnims.bin has no Root bone");
    for (const char* need : {"Stair_HandClimb_90cm", "Stair_HandClimb_140cm", "Cliff_Hold_Jump", "Cliff_Climb_Ed"}) {
        if (a.Find(need) < 0) return fail(std::format("clip {} missing from OoTBridgeLinkAnims.bin", need).c_str());
    }
    a.ok = true;
    spdlog::info("mantle: {} climb clips, {} bones loaded", a.clips.size(), nb);
    return true;
}

struct MantleState {
    bool active = false;
    int phase = 0;              // 0 = jump up to the hang (only for tall ledges), 1 = climb
    int clipJump = -1, clipClimb = -1;
    float t = 0.0f;             // seconds into the current phase
    RE::NiPoint3 start{};       // player position when the climb began (on the ground)
    RE::NiPoint3 dir{};         // unit, horizontal: toward the ledge
    float heading = 0.0f;
    float height = 0.0f;        // ledge top above start, Skyrim units
    float approach = 0.0f;      // units to move toward the ledge so its face sits kMantleWallGapM in front
    float hangLift = 0.0f;      // units the jump phase rises (tall ledges)
    float climbScaleY = 1.0f;   // climb clip root height scale (real height / clip height)
    bool vault = false;         // over a thin obstacle (fence, rail, low wall): ends past it, then Link drops down
    float vaultExtra = 0.0f;    // units past the clip's own forward travel, so the end clears the far side
    bool endedVault = false;    // the climb that just ended was a vault (plugin.cpp starts the drop)
    float blend = 0.0f;         // overlay weight 0..1
    int outClip = -1;           // after the end: hold this clip's last frame while blending out
    float pushTime = 0.0f;      // Link walking into a climbable ledge
    Clock::time_point lastTick{}, pushSeen{};
    std::uint64_t climbs = 0;
} g_mantle;

inline float Smooth01(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// Root translation of a clip at time t (metres, OoT axes), linearly between frames.
RE::NiPoint3 MantleRootAt(const MantleClip& c, float t) {
    const auto nb = g_mantleAnims.bones.size();
    const float ff = std::clamp(t * c.fps, 0.0f, static_cast<float>(c.frames - 1));
    const auto f0 = static_cast<std::size_t>(ff);
    const auto f1 = std::min<std::size_t>(f0 + 1, c.frames - 1);
    const float u = ff - static_cast<float>(f0);
    const float* a = &c.data[(f0 * nb + g_mantleAnims.rootBone) * 8];
    const float* b = &c.data[(f1 * nb + g_mantleAnims.rootBone) * 8];
    return {a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u, a[2] + (b[2] - a[2]) * u};
}

// Is there a ledge Link can climb straight ahead of pos (dir: unit, horizontal)? On true: its height above pos.z and
// the distance to its face, Skyrim units.
// SkyParkour's ledge rules (2026-11-29, user: "the mantle system ... likely needs to be made compatible with skyparkour
// and there is likely stuff within there that will help with your mantle system"). SkyParkourNG logs every ledge it
// weighs as "Layer / Form / Dist / zNorm": it refuses tops by collision layer and by how flat the hit surface is, and it
// vaults low thin obstacles instead of climbing onto them. Follow's rays already pass through clutter (IsWalkSolid);
// of what stays solid, an invisible wall's top, a tree, large debris and a stair helper ramp are no ledge.
inline bool LedgeLayerOk(RE::COL_LAYER layer) {
    using L = RE::COL_LAYER;
    return layer != L::kInvisibleWall && layer != L::kTrees && layer != L::kDebrisLarge && layer != L::kStairHelper;
}
constexpr float kLedgeMinNormalZ = 0.7f;  // a top steeper than ~45 degrees is a slope, not a ledge
constexpr float kVaultMaxM = 1.15f;       // vaults: up to Stair_HandClimb_90cm's height (adult metres)
constexpr float kVaultDepth = 60.0f;      // the far side is looked for this far past the face (Skyrim units)

bool ProbeLedge(RE::PlayerCharacter* player, const RE::NiPoint3& pos, const RE::NiPoint3& dir, float& height, float& face,
                bool* vault = nullptr) {
    if (vault) *vault = false;
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float s = g_settings.scale;
    const float minH = g_settings.maxStepUp, maxH = kMantleMaxM * s * MantleSize();
    constexpr float kReach = 70.0f;
    // a face in front, at knee height
    float fw = 2.0f;
    for (const float h : {30.0f, minH + 10.0f}) {
        fw = std::min(fw, CastIgnoringActors(world, filter, {pos.x, pos.y, pos.z + h},
                                             {pos.x + dir.x * kReach, pos.y + dir.y * kReach, pos.z + h}));
    }
    if (fw > 1.0f) return false;
    face = fw * kReach;
    // its top, a little past the face
    const RE::NiPoint3 over{pos.x + dir.x * (face + 20.0f), pos.y + dir.y * (face + 20.0f), 0.0f};
    const float z0 = pos.z + maxH + 40.0f, z1 = pos.z + minH - 5.0f;
    RE::NiPoint3 topNormal{0.0f, 0.0f, 1.0f};
    const float ft = CastIgnoringActors(world, filter, {over.x, over.y, z0}, {over.x, over.y, z1}, nullptr, &topNormal);
    if (ft > 1.0f) return false;  // taller than Link can grab (the ray started inside it), or no top at all
    const auto topLayer = g_lastCastLayer;
    const float topZ = z0 + (z1 - z0) * ft;
    height = topZ - pos.z;
    if (height <= minH || height > maxH) return false;
    if (g_settings.mantleLedgeRules) {
        static int refusedLogs = 0;
        if (!LedgeLayerOk(topLayer)) {
            if (refusedLogs++ < 20) spdlog::info("mantle: ledge refused, its top is collision layer {}", static_cast<int>(topLayer));
            return false;
        }
        if (topNormal.z < kLedgeMinNormalZ) {
            if (refusedLogs++ < 20) spdlog::info("mantle: ledge refused, its top slopes (normal z {:.2f})", topNormal.z);
            return false;
        }
    }
    // a ledge has a top to stand on: 30 units further in, the ground is about as high (a steep hillside keeps rising,
    // and a thin rail or fence top falls away)
    bool thin = false;
    {
        const RE::NiPoint3 in{over.x + dir.x * 30.0f, over.y + dir.y * 30.0f, 0.0f};
        const float a0 = topZ + 40.0f, a1 = topZ - 40.0f;
        const float fi = CastIgnoringActors(world, filter, {in.x, in.y, a0}, {in.x, in.y, a1});
        if (fi <= 1.0f && a0 + (a1 - a0) * fi > topZ + 25.0f) return false;  // a hillside: keeps rising
        // the top falls away behind: a fence, rail or low wall. SkyParkour vaults those; here only low ones, with
        // ground on the far side and nothing in the way over the top (anything else is refused, as before)
        if (fi > 1.0f || a0 + (a1 - a0) * fi < topZ - 25.0f) {
            if (!vault || !g_settings.mantleVault || height > kVaultMaxM * s * MantleSize()) return false;
            const RE::NiPoint3 farPt{pos.x + dir.x * (face + kVaultDepth), pos.y + dir.y * (face + kVaultDepth), 0.0f};
            const float b0 = topZ + 40.0f, b1 = pos.z - g_settings.maxStepDown;
            const float fb = CastIgnoringActors(world, filter, {farPt.x, farPt.y, b0}, {farPt.x, farPt.y, b1});
            if (fb > 1.0f || b0 + (b1 - b0) * fb > topZ - 25.0f) return false;  // over the void, or no drop: no vault
            for (const float h : {30.0f, 90.0f}) {
                if (CastIgnoringActors(world, filter, {pos.x, pos.y, topZ + h},
                                       {farPt.x + dir.x * 20.0f, farPt.y + dir.y * 20.0f, topZ + h}) <= 1.0f) {
                    return false;
                }
            }
            thin = true;
        }
    }
    // room: above Link's head up past the top, and over the ledge for his body
    if (CastIgnoringActors(world, filter, {pos.x, pos.y, pos.z + 90.0f}, {pos.x, pos.y, topZ + 110.0f}) <= 1.0f) return false;
    for (const float h : {30.0f, 100.0f}) {
        if (CastIgnoringActors(world, filter, {pos.x, pos.y, topZ + h},
                               {over.x + dir.x * 25.0f, over.y + dir.y * 25.0f, topZ + h}) <= 1.0f) {
            return false;
        }
    }
    if (vault) *vault = thin;
    return true;
}

// Called by the follow step when Link's step was refused (wall / climb). Returns 1 while Link pushes into a climbable
// ledge (the caller doesn't slide along it: Link stops at it, like in OoT), 2 when the climb started, 0 otherwise.
int MantleConsider(RE::PlayerCharacter* player, const RE::NiPoint3& pos, const RE::NiPoint3& step, bool jumping,
                   bool swordOut) {
    if (g_mantle.active || !LoadMantleAnims()) return 0;
    RE::NiPoint3 dir{step.x, step.y, 0.0f};
    const float len = dir.Length();
    if (len < 1e-4f) return 0;
    dir = dir * (1.0f / len);
    float height = 0.0f, face = 0.0f;
    bool vault = false;
    if (!ProbeLedge(player, pos, dir, height, face, &vault)) {
        g_mantle.pushTime = 0.0f;
        return 0;
    }
    const auto now = Clock::now();
    const float gap = std::chrono::duration<float>(now - g_mantle.pushSeen).count();
    g_mantle.pushTime = gap < 0.15f ? g_mantle.pushTime + gap : 0.0f;
    g_mantle.pushSeen = now;
    const bool runningVault = vault && g_linkSpeed > 3.0f;  // SkyParkour vaults on the run: no stop at the fence
    // 2026-12-01 ("the regular oot mantle activates too easy, sometime in combat i am accidentally triggering the animation
    // to walk up on a ledge near me, you should have me intentonally walk into the object for a short amount of time"):
    // OoT's sidesteps, backflips and jump attacks lift Link, and any lift beside a ledge read as a jump at it. Now a
    // deliberate push of MantlePushSeconds (0.5, was 0.2) starts it; a jump or a running vault start it at once only out
    // of combat (sword away, no Z-target).
    const bool combat = swordOut || g_lock.active;
    const bool quick = !combat && (jumping || runningVault);
    if (!quick && g_mantle.pushTime < g_settings.mantlePushSeconds) return 1;

    const float s = g_settings.scale, k = MantleSize(), hm = height / s / k;  // in adult-Link metres
    auto& m = g_mantle;
    auto pick = [&](const char* base) {
        const int sw = swordOut ? g_mantleAnims.Find(std::string(base) + "_Sword") : -1;
        return sw >= 0 ? sw : g_mantleAnims.Find(base);
    };
    m.clipJump = -1;
    if (hm <= 1.15f || vault) {
        m.clipClimb = pick("Stair_HandClimb_90cm");
    } else if (hm <= 1.65f) {
        m.clipClimb = pick("Stair_HandClimb_140cm");
    } else {
        m.clipJump = g_mantleAnims.Find("Cliff_Hold_Jump");
        m.clipClimb = pick("Cliff_Climb_Ed");
    }
    const auto& climb = g_mantleAnims.clips[m.clipClimb];
    m.hangLift = m.clipJump >= 0 ? std::max(0.0f, height - climb.rootMotion.y * s * k) : 0.0f;
    m.climbScaleY = climb.rootMotion.y > 0.01f ? (height - m.hangLift) / (climb.rootMotion.y * s) : 1.0f;
    m.approach = std::max(0.0f, face - kMantleWallGapM * s * k);
    m.vault = vault;
    m.endedVault = false;
    // a vault ends kVaultDepth - 15 past the face (beyond a fence's far side), on top of the clip's own travel
    m.vaultExtra = vault ? std::max(0.0f, face + kVaultDepth - 15.0f - (m.approach + climb.rootMotion.z * s * k + 10.0f)) : 0.0f;
    m.start = pos;
    m.dir = dir;
    m.heading = std::atan2(dir.x, dir.y);
    m.height = height;
    m.phase = m.clipJump >= 0 ? 0 : 1;
    m.t = 0.0f;
    m.outClip = -1;
    m.active = true;
    m.pushTime = 0.0f;
    m.lastTick = now;
    ++m.climbs;
    spdlog::info("mantle: {} {:.0f} u ({:.2f} m{}) up, face {:.0f} u ahead{} -> {}{} (root x{:.2f}{})",
                 vault ? "vault over" : "ledge", height, hm, k < 1.0f ? " in adult size, young Link" : "", face,
                 jumping ? ", jumping" : runningVault ? ", on the run" : "", m.clipJump >= 0 ? "Cliff_Hold_Jump + " : "",
                 climb.name, m.climbScaleY, vault ? std::format(", {:.0f} u on past the top", m.vaultExtra) : std::string());
    return 2;
}

void MantleCancel(const char* why) {
    if (g_mantle.active) {
        spdlog::info("mantle: stopped ({})", why);
    }
    g_mantle.active = false;
    g_mantle.outClip = -1;
    g_mantle.blend = 0.0f;
    g_mantle.pushTime = 0.0f;
}

// Every follow tick while a climb runs: advances it and returns where the player is to be (true), or false when no
// climb runs (then the caller follows OoT's steps as usual). At the end, sets endPos (the top) and ended = true.
bool MantleTick(RE::NiPoint3& outPos, float& outHeading, bool& ended) {
    ended = false;
    auto& m = g_mantle;
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - m.lastTick).count(), 0.0f, 0.1f);
    m.lastTick = now;
    if (!m.active) {
        if (m.blend > 0.0f) m.blend = std::max(0.0f, m.blend - dt / kMantleBlendSeconds);
        if (m.blend <= 0.0f) m.outClip = -1;
        return false;
    }
    m.blend = std::min(1.0f, m.blend + dt / kMantleBlendSeconds);
    m.t += dt;
    const float s = g_settings.scale;
    RE::NiPoint3 off{};
    if (m.phase == 0) {
        const auto& jump = g_mantleAnims.clips[m.clipJump];
        const float d = jump.Duration();
        const float u = d > 0.0f ? m.t / d : 1.0f;
        const float lift = Smooth01(u / 0.6f);  // up to the hang in the first 60%, then hold on
        off = m.dir * (m.approach * lift);
        off.z = m.hangLift * lift;
        if (m.t >= d) {
            m.phase = 1;
            m.t = 0.0f;
        }
    } else {
        const auto& climb = g_mantleAnims.clips[m.clipClimb];
        const float d = climb.Duration();
        const RE::NiPoint3 r = MantleRootAt(climb, m.t);
        const float approach = m.clipJump >= 0 ? m.approach : m.approach * Smooth01(m.t / 0.25f);
        float extra = 10.0f * Smooth01((m.t / std::max(d, 0.01f) - 0.7f) / 0.3f);  // end clear of the edge
        if (m.vault) extra += m.vaultExtra * Smooth01((m.t / std::max(d, 0.01f) - 0.45f) / 0.55f);  // on over the top
        off = m.dir * (approach + r.z * s * MantleSize() + extra);
        off.z = m.hangLift + r.y * s * m.climbScaleY;
        if (m.t >= d) {
            m.active = false;
            m.outClip = m.clipClimb;
            m.endedVault = m.vault;
            ended = true;
        }
    }
    outPos = m.start + off;
    outHeading = m.heading;
    return true;
}
