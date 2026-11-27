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
constexpr float kMantlePushSeconds = 0.2f;  // walking into a ledge this long starts the climb (a jump starts it at once)
constexpr float kMantleWallGapM = 0.30f;    // the clips have the ledge's face this far in front of Link's root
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
        for (std::size_t i = 0; i < clips.size(); ++i) {
            if (clips[i].name == name) return static_cast<int>(i);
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
    if (!f || std::memcmp(magic, "LNKA", 4) != 0 || version != 1 || nb == 0 || nb > 1000 || nc == 0 || nc > 64) {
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
bool ProbeLedge(RE::PlayerCharacter* player, const RE::NiPoint3& pos, const RE::NiPoint3& dir, float& height, float& face) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float s = g_settings.scale;
    const float minH = g_settings.maxStepUp, maxH = kMantleMaxM * s;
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
    const float ft = CastIgnoringActors(world, filter, {over.x, over.y, z0}, {over.x, over.y, z1});
    if (ft > 1.0f) return false;  // taller than Link can grab (the ray started inside it), or no top at all
    const float topZ = z0 + (z1 - z0) * ft;
    height = topZ - pos.z;
    if (height <= minH || height > maxH) return false;
    // a ledge has a top to stand on: 30 units further in, the ground is about as high (a steep hillside keeps rising,
    // and a thin rail or fence top falls away)
    {
        const RE::NiPoint3 in{over.x + dir.x * 30.0f, over.y + dir.y * 30.0f, 0.0f};
        const float a0 = topZ + 40.0f, a1 = topZ - 40.0f;
        const float fi = CastIgnoringActors(world, filter, {in.x, in.y, a0}, {in.x, in.y, a1});
        if (fi > 1.0f || std::abs(a0 + (a1 - a0) * fi - topZ) > 25.0f) return false;
    }
    // room: above Link's head up past the top, and over the ledge for his body
    if (CastIgnoringActors(world, filter, {pos.x, pos.y, pos.z + 90.0f}, {pos.x, pos.y, topZ + 110.0f}) <= 1.0f) return false;
    for (const float h : {30.0f, 100.0f}) {
        if (CastIgnoringActors(world, filter, {pos.x, pos.y, topZ + h},
                               {over.x + dir.x * 25.0f, over.y + dir.y * 25.0f, topZ + h}) <= 1.0f) {
            return false;
        }
    }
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
    if (!ProbeLedge(player, pos, dir, height, face)) {
        g_mantle.pushTime = 0.0f;
        return 0;
    }
    const auto now = Clock::now();
    const float gap = std::chrono::duration<float>(now - g_mantle.pushSeen).count();
    g_mantle.pushTime = gap < 0.15f ? g_mantle.pushTime + gap : 0.0f;
    g_mantle.pushSeen = now;
    if (!jumping && g_mantle.pushTime < kMantlePushSeconds) return 1;

    const float s = g_settings.scale, hm = height / s;
    auto& m = g_mantle;
    auto pick = [&](const char* base) {
        const int sw = swordOut ? g_mantleAnims.Find(std::string(base) + "_Sword") : -1;
        return sw >= 0 ? sw : g_mantleAnims.Find(base);
    };
    m.clipJump = -1;
    if (hm <= 1.15f) {
        m.clipClimb = pick("Stair_HandClimb_90cm");
    } else if (hm <= 1.65f) {
        m.clipClimb = pick("Stair_HandClimb_140cm");
    } else {
        m.clipJump = g_mantleAnims.Find("Cliff_Hold_Jump");
        m.clipClimb = pick("Cliff_Climb_Ed");
    }
    const auto& climb = g_mantleAnims.clips[m.clipClimb];
    m.hangLift = m.clipJump >= 0 ? std::max(0.0f, height - climb.rootMotion.y * s) : 0.0f;
    m.climbScaleY = climb.rootMotion.y > 0.01f ? (height - m.hangLift) / (climb.rootMotion.y * s) : 1.0f;
    m.approach = std::max(0.0f, face - kMantleWallGapM * s);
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
    spdlog::info("mantle: ledge {:.0f} u ({:.2f} m) up, face {:.0f} u ahead{} -> {}{} (root x{:.2f})", height, hm, face,
                 jumping ? ", jumping" : "", m.clipJump >= 0 ? "Cliff_Hold_Jump + " : "", climb.name, m.climbScaleY);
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
        const float extra = 10.0f * Smooth01((m.t / std::max(d, 0.01f) - 0.7f) / 0.3f);  // end clear of the edge
        off = m.dir * (approach + r.z * s + extra);
        off.z = m.hangLift + r.y * s * m.climbScaleY;
        if (m.t >= d) {
            m.active = false;
            m.outClip = m.clipClimb;
            ended = true;
        }
    }
    outPos = m.start + off;
    outHeading = m.heading;
    return true;
}
