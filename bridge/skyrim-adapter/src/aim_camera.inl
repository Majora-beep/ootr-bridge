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
    std::atomic<int> hookCalls{0};    // camera placements by the hooks below (TpsHook)
    std::atomic<int> updateCalls{0};  // ThirdPersonState::Update calls seen (TpsHook)
    float rootOff = -1.0f;            // the camera root's distance from the aim spot right after the hook placed it
} g;

float Bits(std::uint32_t b) {
    float f;
    std::memcpy(&f, &b, sizeof(f));
    return f;
}

// RT, as InputSink sees it (the same value item_tools gets)
std::atomic<float> g_rt{0.0f};
void OnTrigger(float value) { g_rt = value; }
// The right stick while aiming tilts the aim view up / down (2026-11-30: "i cannot control it with the thumbstick" - the
// tilt came from the OoT camera the reader finds, which isn't OoT's aim camera and never moved). Yaw stays Link's facing.
std::atomic<float> g_rsX{0.0f}, g_rsY{0.0f};
std::atomic<int> g_rsEvents{0};  // right-stick events seen (the aim check line)
void OnRightStick(float x, float y) {
    g_rsX = x;
    g_rsY = y;
    ++g_rsEvents;
}
float g_aimPitch = 0.0f;  // radians, up +
float g_aimYaw = 0.0f;    // radians added to Link's facing (Skyrim heading, + = right) - 2026-11-30: "i couldnt control
                          // the camera either" - left / right came only from OoT turning Link
float AimLook() { return -g_aimPitch; }  // Skyrim's look angle (negative = up)
float AimYaw() { return g.aiming || g.blend > 0.0f ? g_aimYaw : 0.0f; }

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
            // the magic arrows are the bow too (2026-12-01: "when i draw my bow i no longer have my oot crosshair when
            // using elemental arrows" - without the aim view they also flew flat along Link's facing, not at the reticle)
            ranged = v == "Bow" || v == "FireArrow" || v == "IceArrow" || v == "LightArrow" || v == "SlingShot" ||
                     v == "Hookshot" || v == "Longshot" || v == "Boomerang";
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
    if (g.aiming && !wasAiming) {  // each aim starts level, straight ahead
        g_aimPitch = 0.0f;
        g_aimYaw = 0.0f;
        g_rsEvents = 0;
    }
    static float stickMax = 0.0f;
    if (g.aiming && !wasAiming) stickMax = 0.0f;
    if (g.aiming) {
        const float y = g_rsY.load();
        stickMax = std::max(stickMax, std::abs(y));
        if (std::abs(y) > 0.15f) g_aimPitch = std::clamp(g_aimPitch + y * 1.6f * dt, -1.0f, 1.0f);
        const float x = g_rsX.load();
        stickMax = std::max(stickMax, std::abs(x));
        // (no turn from the stick since 2026-11-30: "i cannot control young links movement direction when drawn" -
        // the view turned away from Link's facing; OoT turns Link and the camera follows him, as for the adult bow)
    }
    // 2026-11-30 ("the custom camera for aiming isnt activating" while the log said "on"): once per aim, 0.4 s in, what
    // Skyrim's camera is doing - its state, whether the hook moved it, how far the drawn camera is from the aim spot
    {
        static std::int64_t onSince = 0, aimMeasureAt = 0;
        static bool reported = false;
        if (aimMeasureAt != 0 && now >= aimMeasureAt && g.aiming) {
            // where Link's hands point (the draw hand to the slingshot / boomerang hand), against the camera's look
            aimMeasureAt = 0;
            auto* wl = LinkJoint("Wrist_L");
            auto* wr = LinkJoint("Wrist_R");
            auto* cam = RE::Main::WorldRootCamera();
            if (wl && wr && cam) {
                const RE::NiPoint3 hands = wl->world.translate - wr->world.translate;
                const auto& r = cam->world.rotate;
                const float handsYaw = std::atan2(hands.x, hands.y), camYaw = std::atan2(r.entry[0][0], r.entry[1][0]);
                float d = (handsYaw - camYaw) * 180.0f / 3.14159265f;
                while (d > 180.0f) d -= 360.0f;
                while (d < -180.0f) d += 360.0f;
                spdlog::info("aim camera: hands point {:.0f} deg from the camera's look (+ = right), right stick max {:.2f}, "
                             "tilt {:.2f} rad, turn {:.2f} rad, {} stick events, child {}", d, stickMax, g_aimPitch,
                             g_aimYaw, g_rsEvents.load(), g_linkChild);
            }
        }
        if (!g.aiming) {
            onSince = 0;
            reported = false;
        } else if (onSince == 0) {
            onSince = now;
            g.hookCalls = 0;
            g.updateCalls = 0;
        } else if (!reported && now - onSince > 400'000'000LL) {
            reported = true;
            auto* pc = RE::PlayerCamera::GetSingleton();
            const int state = pc && pc->currentState ? static_cast<int>(pc->currentState->id) : -1;
            auto* cam = RE::Main::WorldRootCamera();
            const float off = cam ? (cam->world.translate - g.desired).Length() : -1.0f;
            aimMeasureAt = now + 600'000'000LL;
            spdlog::info("aim camera: in place? camera state {} (9 = third person), {} camera updates, moved {} times, "
                         "drawn camera {:.0f} u from the aim spot (camera root {:.0f} u right after the hook), blend {:.2f}, "
                         "child {}", state, g.updateCalls.load(), g.hookCalls.load(), off, g.rootOff, g.blend, g_linkChild);
        }
    }
    if (rtAim && player && !ootClose) {
        // over Link's right shoulder, looking where he faces (child Link: a smaller frame). 2026-11-30 (screenshot: the
        // hood filled the screen, the first time this view really moved the camera): further back and up, a little more
        // to the side
        const float u = g_settings.scale, k = g_linkChild ? 0.72f : 1.0f;
        const float h = g_map.Heading(guest.linkFacing) + g_aimYaw;
        const float fx = std::sin(h), fy2 = std::cos(h), rx = std::cos(h), ry = -std::sin(h);
        const auto p = player->GetPosition();
        const float back = g_settings.aimCamBack * k * u, right = g_settings.aimCamRight * k * u,
                    up = g_settings.aimCamUp * k * u;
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
    const bool fp = g_settings.aimCamMove && ootClose && horiz < 0.3f;  // (Link hidden only if the camera goes there)
    if (fp != g.firstPerson && g_link.root) {
        g.firstPerson = fp;
        if (fp) {
            g_link.root->GetFlags().set(RE::NiAVObject::Flag::kHidden);
        } else {
            g_link.root->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
        }
    }
}

// While aiming, the third-person camera goes to the aim spot. 2026-11-30 ("the young link aiming stuff still isnt
// fixed"; the new check: "hook moved it 0 times" for child and adult alike): this Skyrim never asked the state's
// GetTranslation (slot 5) during play, so the aim view never moved the camera. Now its Update (slot 3) is wrapped as
// well: after it has placed the camera (vanilla or whoever else wraps it), its translation - what PlayerCamera then
// puts the camera at - is moved. GetTranslation stays hooked too, in case something does ask it.
struct TpsHook {
    // the lock-on camera first (lock_camera.inl: the remake's Z-target framing), the aim view over it
    static bool Place(RE::NiPoint3& t) {
        bool moved = false;
        if (const float lb = lockcam::Blend(); lb > 0.0f) {
            t = t + (lockcam::Desired() - t) * lb;
            moved = true;
        }
        if (g_settings.aimCamMove && g.blend > 0.0f && g.known) {
            t = t + (g.desired - t) * g.blend;
            ++g.hookCalls;
            moved = true;
        }
        return moved;
    }
    static void GetTranslation(RE::ThirdPersonState* self, RE::NiPoint3& out) {
        s_get(self, out);
        Place(out);
    }
    static void Update(RE::ThirdPersonState* self, RE::BSTSmartPointer<RE::TESCameraState>& next) {
        s_update(self, next);
        ++g.updateCalls;
        const bool moved = Place(self->translation);
        // 2026-11-30: the translation alone left the drawn camera 280-410 u from the spot (moved 14-17 times an aim):
        // the camera's root node is put there as well, its children (the rendered camera) updated with it
        if (moved) {
            auto* pc = RE::PlayerCamera::GetSingleton();
            auto* root = pc ? pc->cameraRoot.get() : nullptr;
            if (root) {
                const RE::NiPoint3 want = self->translation;
                RE::NiPoint3 local = want;
                if (auto* par = root->parent) {
                    const RE::NiPoint3 d = want - par->world.translate;
                    const float sc = par->world.scale > 1e-4f ? par->world.scale : 1.0f;
                    local = (par->world.rotate.Transpose() * d) / sc;
                }
                root->local.translate = local;
                RE::NiUpdateData u{};
                root->Update(u);
                g.rootOff = (root->world.translate - g.desired).Length();
            }
        }
    }
    static void Install() {
        REL::Relocation<std::uintptr_t> vtbl{RE::VTABLE_ThirdPersonState[0]};
        s_update = vtbl.write_vfunc(0x3, Update);
        s_get = vtbl.write_vfunc(0x5, GetTranslation);
        spdlog::info("aim camera: third-person camera hooked (Update and GetTranslation)");
    }
    static inline REL::Relocation<decltype(GetTranslation)> s_get;
    static inline REL::Relocation<decltype(Update)> s_update;
};

}  // namespace aimcam
