// The remake's Z-target camera in Skyrim (user, 2026-11-30: "add in oot's lock on camera when i activate z targetting,
// that includes the DoF effects", "and possible vignetting", "remember the camera also adjusts when it needs to").
// Included by plugin.cpp inside its anonymous namespace after the lock-on (g_lock) and before FollowCamera, which takes
// its yaw / tilt from here; aim_camera.inl's TpsHook puts Skyrim's third-person camera where Desired() says.
//
// Framing from the remake's own lock-on camera presets (romfs Pack/Actor/PlayerCamera.pack.zs,
// GameParameter/PlayerCameraParamLockOn/LockOn, LockOn_Child, LockOnHuge, LockOnHuge_Child; remake metres):
//   the camera orbits Link RadiusNear..RadiusFar m out, LngNear..LngFar degrees round from straight behind him (to the
//   side it was already on), LatOffsetNear..Far degrees up, all blended by the Link-target distance DistMin..DistMax;
//   tall targets (TargetHeightMin..Max) blend in the _High values; huge ones (6..9 m) use LockOnHuge (camera low,
//   looking up). The look point sits between Link and the target, raised by AtOffsetV.
// "Adjusts when it needs to": every frame, besides that blend, the camera backs off (up to the remake's RadiusMax
// 10 m) until Link and the target both sit inside the remake's framing box (FramingMaxRatio: 60% of the half-width,
// 70% up / 100% down of the half-height), and comes in front of walls between Link and it (a ray through Skyrim's
// collision; the pull-in is not eased, so it never clips).
// DoF: the remake's data has no lock-on preset of its own (agl DepthOfFieldParam: MainField only), so this is Skyrim's
// own depth of field (ImageSpaceBaseData DNAM through ImageSpaceManager's overrideBaseData): sharp up to just past the
// target, blurring to full over LockDOFRange behind it. Vignette: the remake's Vignetting_00 (menu.dds "lens vignette"),
// black, at LockVignette - the remake's DoF param has a vignette (black, alpha 0.75) but MainField leaves it off.

extern bool g_linkChild;  // plugin.cpp: OoT Link is a child (the child presets)

namespace lockcam {

struct Cfg {
    bool camera = true;          // LockCamera: the remake's framing (off: Skyrim's camera just turns to the target)
    bool dof = true;             // LockDOF
    float dofStrength = 0.8f;    // LockDOFStrength (Skyrim's DoF strength, 0..1)
    float dofMargin = 150.0f;    // LockDOFMargin: Skyrim units past the target that stay sharp
    float dofRange = 1400.0f;    // LockDOFRange: Skyrim units over which the blur ramps to full
    int dofBlur = 3;             // LockDOFBlur: Skyrim's sky blur radius step 0..7 (the blur's size)
    float vignette = 0.5f;       // LockVignette: the black vignette's strength (0 = none)
    float blendSeconds = 0.25f;  // LockCameraBlend: seconds to swing into / out of the lock-on camera
    float smoothing = 0.10f;     // LockCameraSmoothing: seconds to cover ~63% of a reframe
} g_cfg;

void LoadSettings() {
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) continue;
        auto trim = [](std::string v) {
            const auto a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
        };
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        try {
            if (key == "LockCamera") g_cfg.camera = std::stoi(value) != 0;
            if (key == "LockDOF") g_cfg.dof = std::stoi(value) != 0;
            if (key == "LockDOFStrength") g_cfg.dofStrength = std::clamp(std::stof(value), 0.0f, 1.0f);
            if (key == "LockDOFMargin") g_cfg.dofMargin = std::clamp(std::stof(value), 0.0f, 3000.0f);
            if (key == "LockDOFRange") g_cfg.dofRange = std::clamp(std::stof(value), 50.0f, 20000.0f);
            if (key == "LockDOFBlur") g_cfg.dofBlur = std::clamp(std::stoi(value), 0, 7);
            if (key == "LockVignette") g_cfg.vignette = std::clamp(std::stof(value), 0.0f, 1.0f);
            if (key == "LockCameraBlend") g_cfg.blendSeconds = std::clamp(std::stof(value), 0.0f, 2.0f);
            if (key == "LockCameraSmoothing") g_cfg.smoothing = std::clamp(std::stof(value), 0.0f, 1.0f);
        } catch (...) {
        }
    }
    spdlog::info("lock camera: LockCamera={} LockDOF={} (strength {:.2f}, margin {:.0f}, range {:.0f}, blur {}) "
                 "LockVignette={:.2f} blend {:.2f} s, smoothing {:.2f} s",
                 g_cfg.camera, g_cfg.dof, g_cfg.dofStrength, g_cfg.dofMargin, g_cfg.dofRange, g_cfg.dofBlur, g_cfg.vignette,
                 g_cfg.blendSeconds, g_cfg.smoothing);
}

// One of the remake's lock-on presets (metres, degrees). Near = DistMin, Far = DistMax; _High at TargetHeightMax.
struct Preset {
    float distMin, distMax;
    float radiusNear, radiusFar;
    float lngNear, lngFar;
    float latNear, latFar, latNearHigh, latFarHigh;
    float atVNear, atVFar, atVNearHigh, atVFarHigh;
    float heightMin, heightMax;
};
constexpr Preset kLockOn{1, 10, 3.8f, 5.8f, 27, 5, 7, 12, 7, 12, -0.05f, -0.6f, -0.2f, -0.6f, 1.68f, 3.0f};
constexpr Preset kLockOnChild{1, 8, 3.3f, 5.0f, 27, 5, 5, 10, 5, 10, 0.1f, 0.0f, 0.5f, 0.0f, 1.17f, 3.0f};
constexpr Preset kLockOnHuge{4, 12, 4.0f, 4.0f, 27, 5, -12, -6, -15, -5, 1.1f, 0.6f, 2.0f, 0.6f, 6.0f, 9.0f};
constexpr Preset kLockOnHugeChild{4, 12, 3.5f, 3.5f, 27, 5, -14, -3, -15, -5, 1.5f, 0.3f, 3.0f, 0.8f, 6.0f, 9.0f};
constexpr float kRadiusMax = 10.0f;  // the remake's chase camera RadiusMax

struct Frame {
    float radius, lng, lat, atV;  // m, deg, deg, m
};

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

Frame Evaluate(const Preset& p, float distM, float heightM) {
    const float t = std::clamp((distM - p.distMin) / std::max(p.distMax - p.distMin, 0.01f), 0.0f, 1.0f);
    const float hi = std::clamp((heightM - p.heightMin) / std::max(p.heightMax - p.heightMin, 0.01f), 0.0f, 1.0f);
    return {Lerp(p.radiusNear, p.radiusFar, t), Lerp(p.lngNear, p.lngFar, t),
            Lerp(Lerp(p.latNear, p.latNearHigh, hi), Lerp(p.latFar, p.latFarHigh, hi), t),
            Lerp(Lerp(p.atVNear, p.atVNearHigh, hi), Lerp(p.atVFar, p.atVFarHigh, hi), t)};
}

struct State {
    float blend = 0.0f;          // 0 Skyrim's camera .. 1 the lock-on camera
    bool valid = false;          // desired is set
    RE::NiPoint3 desired{};      // where the camera goes (world), walls already taken into account
    RE::NiPoint3 eased{};        // the eased ideal spot, before walls
    RE::NiPoint3 at{};           // where it looks
    float yaw = 0.0f, look = 0.0f;  // Skyrim heading / look angle (negative = up) from desired to at
    float side = 1.0f;           // which side of the Link-target line the camera orbits on
    RE::ActorHandle framed;      // the target the side was picked for
    bool wasActive = false;
    std::int64_t lastNs = 0, since = 0;
    float focus = 0.0f;          // camera-target distance (Skyrim units) for the DoF
    bool dofReported = false;
} g;

std::atomic<float> g_vignette{0.0f};  // read by the HUD pass (render thread): oot_hud.inl DrawLensCallback draws it
std::atomic<float> g_aspect{16.0f / 9.0f};  // the screen's width / height, from that same pass

bool Active() { return g.blend > 0.0f && g.valid; }
float Blend() { return g.valid ? g.blend : 0.0f; }
const RE::NiPoint3& Desired() { return g.desired; }
float Yaw() { return g.yaw; }
float Look() { return g.look; }

// ---- depth of field: Skyrim's image space DoF through overrideBaseData --------------------------------------------
RE::ImageSpaceBaseData g_dofData{};
RE::ImageSpaceBaseData* g_prevOverride = nullptr;
bool g_dofApplied = false;

void DofRelease() {
    if (!g_dofApplied) return;
    if (auto* ism = RE::ImageSpaceManager::GetSingleton()) {
        auto& ov = ism->GetOverrideBaseData();
        if (ov == &g_dofData) ov = g_prevOverride;
    }
    g_dofApplied = false;
    g_prevOverride = nullptr;
    spdlog::info("lock camera: depth of field off");
}

void DofApply(float amount, float focus) {
    auto* ism = RE::ImageSpaceManager::GetSingleton();
    if (!ism) return;
    auto& ov = ism->GetOverrideBaseData();
    if (!g_dofApplied) {
        g_prevOverride = ov == &g_dofData ? nullptr : ov;
        g_dofApplied = true;
        g.dofReported = false;
        spdlog::info("lock camera: depth of field on (override was {})", g_prevOverride ? "set by someone else" : "free");
    } else if (ov != &g_dofData && ov != g_prevOverride) {
        g_prevOverride = ov;  // someone else set an override meanwhile: build on theirs
    }
    const RE::ImageSpaceBaseData* src = g_prevOverride ? g_prevOverride : ism->GetCurrentBaseData();
    if (!src) return;
    g_dofData = *src;  // this frame's weather / cell look, with the DoF replaced
    using Sky = RE::ImageSpaceBaseData::DepthOfField::SkyBlurRadius;
    static constexpr Sky kSky[8] = {Sky::kRadius0, Sky::kRadius1, Sky::kRadius2, Sky::kRadius3,
                                    Sky::kRadius4, Sky::kRadius5, Sky::kRadius6, Sky::kRadius7};
    auto& d = g_dofData.depthOfField;
    d.strength = std::max(src->depthOfField.strength * (1.0f - amount), g_cfg.dofStrength * amount);
    d.distance = focus + g_cfg.dofMargin;
    d.range = g_cfg.dofRange;
    d.flags = 0;
    d.skyBlurRadius = REX::EnumSet<Sky, std::uint16_t>(kSky[g_cfg.dofBlur]);
    ov = &g_dofData;
    ism->GetImageSpaceData().baseData.depthOfField = d;  // also this frame's composite, in case it is already built
}

// Once per lock, 0.5 s in: does Skyrim keep the DoF (the composite it renders from)?
void DofReport() {
    if (g.dofReported || !g_dofApplied) return;
    g.dofReported = true;
    auto* ism = RE::ImageSpaceManager::GetSingleton();
    if (!ism) return;
    const auto& d = ism->GetImageSpaceData().baseData.depthOfField;
    spdlog::info("lock camera: DoF check - override ours {}, rendered DoF strength {:.2f} distance {:.0f} range {:.0f} "
                 "(wanted {:.2f} / {:.0f} / {:.0f}), camera-target {:.0f} u",
                 ism->GetOverrideBaseData() == &g_dofData, d.strength, d.distance, d.range, g_dofData.depthOfField.strength,
                 g_dofData.depthOfField.distance, g_dofData.depthOfField.range, g.focus);
}

// ---- the camera ---------------------------------------------------------------------------------------------------
// Main thread, every frame (after the follow step: FollowCamera uses the previous frame's yaw / tilt, TpsHook this one's).
void Tick(RE::PlayerCharacter* player, bool loaded) {
    const std::int64_t now = NowNs();
    const float dt = g.lastNs ? std::clamp(static_cast<float>(now - g.lastNs) / 1e9f, 0.0f, 0.1f) : 0.0f;
    g.lastNs = now;
    auto tptr = g_lock.target.get();
    RE::Actor* target = g_lock.active ? tptr.get() : nullptr;
    const bool want = target && player && loaded && g_engaged && g_settings.camera;
    const float step = g_cfg.blendSeconds > 0.0f ? dt / g_cfg.blendSeconds : 1.0f;
    g.blend = std::clamp(g.blend + (want ? step : -step), 0.0f, 1.0f);
    if (want && !g.wasActive) g.since = now;
    g.wasActive = want;

    // DoF and vignette follow the lock (even with LockCamera off)
    g_vignette = g_cfg.vignette * g.blend;
    if (!want && g.blend <= 0.0f) {
        g.valid = false;
        g.framed = {};
        DofRelease();
        g_vignette = 0.0f;
        return;
    }
    if (!want) {  // swinging back to Skyrim's camera: keep the last spot, fade the DoF out
        if (g_cfg.dof && g.focus > 0.0f) DofApply(g.blend, g.focus);
        return;
    }

    const float u = g_settings.scale;  // Skyrim units per remake metre
    const RE::NiPoint3 p = player->GetPosition(), tp = target->GetPosition();
    const float linkH = std::clamp(player->GetHeight(), 40.0f, 300.0f);
    const float targetH = std::clamp(target->GetHeight(), 20.0f, 4000.0f);
    const RE::NiPoint3 pivot{p.x, p.y, p.z + 0.85f * linkH};
    const RE::NiPoint3 aim = LockPoint(target);
    const float distM = std::hypot(tp.x - p.x, tp.y - p.y) / u, heightM = targetH / u;

    // the remake's preset for this target: LockOn, blended into LockOnHuge from 4.5 m tall (huge from its 6 m)
    const Preset& normal = g_linkChild ? kLockOnChild : kLockOn;
    const Preset& huge = g_linkChild ? kLockOnHugeChild : kLockOnHuge;
    const Frame a = Evaluate(normal, distM, heightM), b = Evaluate(huge, distM, heightM);
    const float wHuge = std::clamp((heightM - 4.5f) / 1.5f, 0.0f, 1.0f);
    Frame fr{Lerp(a.radius, b.radius, wHuge), Lerp(a.lng, b.lng, wHuge), Lerp(a.lat, b.lat, wHuge),
             Lerp(a.atV, b.atV, wHuge)};

    // behind Link, away from the target
    float bx = p.x - tp.x, by = p.y - tp.y;
    const float bl = std::hypot(bx, by);
    if (bl < 1.0f) {
        bx = -std::sin(player->GetAngleZ());
        by = -std::cos(player->GetAngleZ());
    } else {
        bx /= bl;
        by /= bl;
    }
    // a new target: stay on the side of the line the camera is on now (the remake keeps its side)
    if (g.framed != target->GetHandle()) {
        g.framed = target->GetHandle();
        if (auto* cam = RE::Main::WorldRootCamera()) {
            const RE::NiPoint3 c = cam->world.translate;
            const float cross = bx * (c.y - p.y) - by * (c.x - p.x);
            g.side = cross >= 0.0f ? 1.0f : -1.0f;
        }
        if (!g.valid) g.eased = RE::NiPoint3{};  // first frame: no easing from nowhere
        spdlog::info("lock camera: framing {} ({:.1f} m tall, {:.1f} m away; preset {}{}), camera on the {}",
                     target->GetName(), heightM, distM, wHuge >= 1.0f ? "LockOnHuge" : wHuge > 0.0f ? "LockOn/Huge" : "LockOn",
                     g_linkChild ? " child" : "", g.side > 0.0f ? "left" : "right");
    }

    auto place = [&](float radiusM, RE::NiPoint3& cam, RE::NiPoint3& at) {
        const float ang = g.side * fr.lng * ootmap::kPi / 180.0f, lat = fr.lat * ootmap::kPi / 180.0f;
        const float rx = bx * std::cos(ang) - by * std::sin(ang), ry = bx * std::sin(ang) + by * std::cos(ang);
        const float r = radiusM * u;
        cam = {pivot.x + rx * r * std::cos(lat), pivot.y + ry * r * std::cos(lat), pivot.z + r * std::sin(lat)};
        at = {(pivot.x + aim.x) * 0.5f, (pivot.y + aim.y) * 0.5f, (pivot.z + aim.z) * 0.5f + fr.atV * u};
    };
    // framing: back off until Link (head to feet) and the target (top to feet) are inside the remake's box
    auto* pc = RE::PlayerCamera::GetSingleton();
    const float hfov = std::clamp(pc ? pc->GetRuntimeData2().worldFOV : 80.0f, 40.0f, 130.0f) * ootmap::kPi / 180.0f;
    const float aspect = std::clamp(g_aspect.load(), 1.0f, 4.0f);
    const float halfH = std::atan(std::tan(hfov * 0.5f) / aspect);
    auto fits = [&](const RE::NiPoint3& cam, const RE::NiPoint3& at) {
        const float yawAt = std::atan2(at.x - cam.x, at.y - cam.y);
        const float pitchAt = std::atan2(at.z - cam.z, std::hypot(at.x - cam.x, at.y - cam.y));
        auto inside = [&](const RE::NiPoint3& q) {
            float dy = std::atan2(q.x - cam.x, q.y - cam.y) - yawAt;
            while (dy > ootmap::kPi) dy -= kTwoPi;
            while (dy < -ootmap::kPi) dy += kTwoPi;
            const float dp = std::atan2(q.z - cam.z, std::hypot(q.x - cam.x, q.y - cam.y)) - pitchAt;
            return std::abs(dy) <= 0.6f * hfov * 0.5f && dp <= 0.7f * halfH && dp >= -1.0f * halfH;
        };
        return inside({tp.x, tp.y, tp.z + targetH}) && inside(tp) && inside({p.x, p.y, p.z + linkH}) && inside(p);
    };
    RE::NiPoint3 cam{}, at{};
    float radius = fr.radius;
    place(radius, cam, at);
    for (int i = 0; i < 10 && !fits(cam, at) && radius < kRadiusMax; ++i) {
        radius = std::min(radius * 1.12f, kRadiusMax);
        place(radius, cam, at);
    }
    // eased toward the ideal spot (the remake's cushions), then pulled in front of walls at once
    const float k = g.eased.x == 0.0f && g.eased.y == 0.0f && g.eased.z == 0.0f ? 1.0f : Ease(dt, g_cfg.smoothing);
    g.eased = g.eased + (cam - g.eased) * k;
    g.at = g.at + (at - g.at) * (k >= 1.0f ? 1.0f : Ease(dt, g_cfg.smoothing * 0.6f));
    RE::NiPoint3 c = g.eased;
    auto* cell = player->GetParentCell();
    if (auto* world = cell ? cell->GetbhkWorld() : nullptr) {
        RE::CFilter filter;
        player->GetCollisionFilterInfo(filter);
        const RE::NiPoint3 d = c - pivot;
        const float len = d.Length();
        const float hit = len > 1.0f ? CastIgnoringActors(world, filter, pivot, c) : 2.0f;
        if (hit <= 1.0f) {
            const float keep = std::max(0.0f, hit * len - 18.0f) / len;  // a little in front of the wall
            c = pivot + d * std::max(keep, 0.08f);
        }
    }
    g.desired = g_cfg.camera ? c : RE::NiPoint3{};
    g.valid = g_cfg.camera;
    const RE::NiPoint3 look = g_cfg.camera ? c : pivot;
    g.yaw = ootmap::WrapAngle(std::atan2(g.at.x - look.x, g.at.y - look.y));
    const float limit = 80.0f * ootmap::kPi / 180.0f;
    g.look = std::clamp(-std::atan2(g.at.z - look.z, std::hypot(g.at.x - look.x, g.at.y - look.y)), -limit, limit);
    g.focus = (aim - (g_cfg.camera ? c : pivot)).Length();

    if (g_cfg.dof) {
        DofApply(g.blend, g.focus);
        if (now - g.since > 500'000'000LL) DofReport();
    } else {
        DofRelease();
    }
    if (g_secondTick) {
        spdlog::info("lock camera: {:.1f} m out (preset {:.1f}), {:.0f} deg round, {:.0f} deg up, wall cut {:.0f} u, "
                     "blend {:.2f}, focus {:.0f} u", radius, fr.radius, fr.lng, fr.lat, (g.eased - c).Length(), g.blend,
                     g.focus);
    }
}

void Restore(const char* why) {
    if (g_dofApplied) spdlog::info("lock camera: DoF off ({})", why);
    DofRelease();
    g.blend = 0.0f;
    g.valid = false;
    g.framed = {};
    g_vignette = 0.0f;
}

}  // namespace lockcam
