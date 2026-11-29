// OoT's aim camera in Skyrim (bow, slingshot, hookshot...). User, 2026-11-27: "can we get oot bow camera and UI into
// skyrim when the bow is drawn". Included by plugin.cpp inside its anonymous namespace before oot_hud.inl (which draws
// the reticle); FollowCamera (plugin.cpp) takes the yaw from here while aiming.
//
// The reader publishes where OoT's camera is relative to Link and which way it faces (GuestState.reserved: offset in
// guest metres + forward yaw; NaN = unknown). When OoT's camera comes in close to Link at head height (horizontally
// within AimCameraRadius) OoT is aiming: Skyrim's third-person camera is moved to the same spot (ThirdPersonState::
// GetTranslation hook, eased in/out over 0.15 s) and turned the way OoT's camera faces; whatever OoT does - first
// person or over the shoulder - is copied, not guessed. Camera inside Link's head (first person): Link's model is
// hidden while it lasts, as OoT shows none. The reticle (the remake's BowPointer pieces) is drawn by the OoT HUD.

namespace aimcam {

struct State {
    bool known = false;      // OoT's camera offset is published
    bool aiming = false;     // OoT's camera is in close: an aim view
    float blend = 0.0f;      // 0 Skyrim's own camera .. 1 OoT's aim camera
    float yawGuest = 0.0f;   // OoT camera's forward yaw (guest convention)
    RE::NiPoint3 desired{};  // where Skyrim's camera goes (world)
    bool firstPerson = false;
    std::int64_t lastNs = 0;
} g;

float Bits(std::uint32_t b) {
    float f;
    std::memcpy(&f, &b, sizeof(f));
    return f;
}

// RT, as InputSink sees it (the same value item_tools gets)
std::atomic<float> g_rt{0.0f};
void OnTrigger(float value) { g_rt = value; }

bool Aiming() { return g.blend > 0.5f; }
float YawGuest() { return g.yawGuest; }
bool ShowReticle() { return g.aiming && g.blend > 0.9f; }

// The rendered camera's position and forward (world, unit): the line through the reticle's centre. False if there
// is no camera. (For item_tools' arrows while aiming.)
bool CameraRay(RE::NiPoint3& origin, RE::NiPoint3& dir) {
    auto* cam = RE::Main::WorldRootCamera();
    if (!cam) return false;
    origin = cam->world.translate;
    const auto& r = cam->world.rotate;  // the camera looks down its own X axis
    dir = {r.entry[0][0], r.entry[1][0], r.entry[2][0]};
    const float len = dir.Length();
    if (len < 1e-6f) return false;
    dir = dir / len;
    return true;
}

// Main thread, every frame (after the follow step).
void Tick(RE::PlayerCharacter* player, const ootbridge::GuestState& guest, bool loaded) {
    const std::int64_t now = NowNs();
    const float dt = g.lastNs ? std::clamp(static_cast<float>(now - g.lastNs) / 1e9f, 0.0f, 0.1f) : 0.0f;
    g.lastNs = now;
    const float ox = Bits(guest.reserved[0]), oy = Bits(guest.reserved[1]), oz = Bits(guest.reserved[2]),
                fy = Bits(guest.reserved[3]);
    g.known = std::isfinite(ox) && std::isfinite(oy) && std::isfinite(oz) && std::isfinite(fy) &&
              (guest.status & ootbridge::guest_status::kCameraPitch);
    const bool usable = g_settings.ootAimCamera && player && loaded && g_engaged && g_settings.camera && g.known &&
                        !(guest.status & (ootbridge::guest_status::kInEvent | ootbridge::guest_status::kLoading));
    const float horiz = std::hypot(ox, oz);
    // 2026-11-27 test: through three bow shots OoT's camera (the one the reader finds) stayed 4-5 m behind Link, so
    // the remake's aim view isn't that camera. The aim view now also comes from RT held with a ranged tool on it:
    // a close over-the-shoulder view facing the way Link faces (his arrows follow its line: item_tools CameraRay).
    static ootbridge::ItemsBlock items{};
    static std::int64_t rtSince = 0, lastItems = 0;
    static bool ranged = false;
    if (now - lastItems > 250'000'000LL) {
        lastItems = now;
        ranged = false;
        if (itemmenu::Snapshot(items)) {
            const std::string_view v(items.rtValue);
            ranged = v == "Bow" || v == "SlingShot" || v == "Hookshot" || v == "Longshot" || v == "Boomerang";
        }
    }
    const bool rtHeld = g_rt.load() > 0.5f;
    if (!rtHeld) rtSince = 0;
    else if (rtSince == 0) rtSince = now;
    // not while Z-targeting (user, 2026-11-29: "i feel like bows arent locking on"): in OoT a locked bow / slingshot /
    // hookshot / boomerang stays in the Z camera and goes at the target (item_tools LockedOn); the shoulder view here
    // took the camera off the target and its ray steered the shot
    const bool rtAim = g_settings.ootAimCamera && player && loaded && g_engaged && g_settings.camera && ranged && rtHeld &&
                       now - rtSince > 120'000'000LL && !g_lock.active &&
                       !(guest.status & (ootbridge::guest_status::kInEvent | ootbridge::guest_status::kLoading));
    // 2026-11-27 test: no aim view ever came - the reader had no camera data that session. Say when it comes and goes,
    // and where OoT's camera sits now and then, so the next test shows what OoT's aim camera does.
    static bool lastKnown = false;
    static std::int64_t lastOffsetLog = 0;
    if (g.known != lastKnown) {
        lastKnown = g.known;
        spdlog::info("aim camera: OoT's camera data {}", g.known ? "arriving" : "not arriving (reader has no camera block)");
    }
    if (g.known && now - lastOffsetLog > 2'000'000'000LL) {
        lastOffsetLog = now;
        spdlog::info("aim camera: OoT's camera {:.2f} m out, {:.2f} m up from Link", horiz, oy);
    }
    const bool wasAiming = g.aiming;
    const bool ootClose = usable && horiz < g_settings.aimCameraRadius && oy > 0.5f && oy < 2.5f;
    g.aiming = ootClose || rtAim;
    if (g.aiming != wasAiming) {
        spdlog::info("aim camera: {} ({}; OoT's camera {:.2f} m out, {:.2f} m up)", g.aiming ? "on" : "off",
                     rtAim ? "RT held with a ranged tool" : ootClose ? "OoT's camera in close" : "-", horiz, oy);
    }
    g.blend = std::clamp(g.blend + (g.aiming ? 1.0f : -1.0f) * dt / 0.15f, 0.0f, 1.0f);
    if (rtAim && player && !ootClose) {
        // over Link's right shoulder, looking where he faces (child Link: a smaller frame)
        const float u = g_settings.scale, k = g_linkChild ? 0.72f : 1.0f;
        const float h = g_map.Heading(guest.linkFacing);
        const float fx = std::sin(h), fy2 = std::cos(h), rx = std::cos(h), ry = -std::sin(h);
        const auto p = player->GetPosition();
        const float back = 0.95f * k * u, right = 0.38f * k * u, up = 1.55f * k * u;
        g.desired = {p.x - fx * back + rx * right, p.y - fy2 * back + ry * right, p.z + up};
        g.yawGuest = guest.linkFacing;
        g.known = true;
    } else if (g.known && player) {
        const float u = g_settings.scale;  // world units per OoT metre
        const float h = g_map.Heading(std::atan2(ox, oz));
        const auto p = player->GetPosition();
        g.desired = {p.x + std::sin(h) * horiz * u, p.y + std::cos(h) * horiz * u, p.z + oy * u};
        g.yawGuest = fy;
    }
    // first person: OoT's camera inside Link's head -> Link's model hidden meanwhile
    const bool fp = ootClose && horiz < 0.3f;
    if (fp != g.firstPerson && g_link.root) {
        g.firstPerson = fp;
        if (fp) {
            g_link.root->GetFlags().set(RE::NiAVObject::Flag::kHidden);
        } else {
            g_link.root->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
        }
    }
}

// Skyrim asks its third-person camera state where the camera is; while aiming, OoT's spot.
struct TpsHook {
    static void GetTranslation(RE::ThirdPersonState* self, RE::NiPoint3& out) {
        s_get(self, out);
        if (g.blend > 0.0f && g.known) out = out + (g.desired - out) * g.blend;
    }
    static void Install() {
        REL::Relocation<std::uintptr_t> vtbl{RE::VTABLE_ThirdPersonState[0]};
        s_get = vtbl.write_vfunc(0x5, GetTranslation);
        spdlog::info("aim camera: third-person camera hooked");
    }
    static inline REL::Relocation<decltype(GetTranslation)> s_get;
};

}  // namespace aimcam
