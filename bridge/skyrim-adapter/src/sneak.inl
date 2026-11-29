// ---- Link's sneak (user, 2026-11-27: "can we work on some type of sneak function for link") ---------------------
// Included by plugin.cpp after ocarina.inl, inside the anonymous namespace. The user's choices: R3 toggles it; a low
// crouch; Skyrim's own stealth, slower movement and quiet sounds.
//
// - R3 (right stick click, read from XInput) toggles sneak while following, unless the item menu, the ocarina, the
//   scrub shop, an item get or a Skyrim menu has the pad: it presses Skyrim's own Sneak through its SneakHandler, so
//   Skyrim toggles its real sneak itself; Link's sneak follows Skyrim's state (L3 works too). Swimming, riding and
//   death end it.
// - Skyrim stealth: the player is in Skyrim's real sneak state (its Sneak control; ActionSneak, Skyrim.esm AACT 0x13007,
//   as a fallback), so detection, the stealth eye, sneak-attack
//   multipliers and Sneak XP are Skyrim's, and Skyrim's footsteps are its quieter sneak ones.
// - Slower (2026-11-29, user: "the animation is still bad"): OoT kept playing its run cycle while Skyrim moved Link at
//   half its pace, so his legs ran in place under the crouch. Now the host flag kSneakWalk has the reader cap OoT's
//   left stick to a walk (tools/ootbridge_reader.py StickTurn): OoT walks him, his steps are OoT's own walk (1:1), and
//   the walk cycle's low feet suit the crouch. Without a reader that confirms it (guest status kStickTurned), follow
//   steps fall back to kStepScale of OoT's pace (plugin.cpp, beside the swim slow-down).
// - R3 is Skyrim's Toggle POV on the pad: its camera states refuse it while OoT has the pad (plugin.cpp
//   CameraStateHook), so sneaking no longer flips the camera to first person.
// - Quiet: Link's voice lines at kVoiceScale of their volume (link_voices.inl).
// - The crouch (no sneak clip in the remake): after the live pose, the hips (Skl_Root) go down by kCrouch of the leg
//   length, each leg is bent back onto its own ankle by a two-bone IK (Leg_1 hip, Leg_2 knee, Ankle; knees forward)
//   with the foot kept as it was, and the spine leans forward kLean with the head turned back up. Blended over 0.2 s.

namespace sneak {

constexpr float kStepScale = 0.5f, kVoiceScale = 0.35f;
constexpr float kCrouch = 0.18f;   // share of the leg length the hips drop (0.27 looked bad over the run cycle, 2026-11-28;
                                   // 0.14 then; a little deeper now that the legs walk)
constexpr float kLean = 0.22f;     // radians, the spine's forward lean (~13 degrees)
constexpr float kBlendSeconds = 0.2f;
constexpr RE::FormID kActionSneak = 0x13007;

bool g_on = false;
float g_w = 0.0f;  // crouch weight 0..1
Clock::time_point g_last{}, g_lastSync{};
int g_syncTries = 0;
bool g_pending = false;  // a change of ours that Skyrim's sneak hasn't followed yet
bool g_readerWalks = false;  // the reader caps OoT's stick to a walk (kSneakWalk confirmed): steps stay OoT's own

bool Active() { return g_on; }
float StepScale() { return g_on && !g_readerWalks ? kStepScale : 1.0f; }
float VoiceScale() { return g_on ? kVoiceScale : 1.0f; }

bool PollR3() {
    struct Pad {
        std::uint32_t packet;
        std::uint16_t buttons;
        std::uint8_t lt, rt;
        std::int16_t lx, ly, rx, ry;
    };
    using GetState = std::uint32_t(__stdcall*)(std::uint32_t, Pad*);
    static GetState get = [] {
        HMODULE m = LoadLibraryW(L"xinput1_4.dll");
        if (!m) m = LoadLibraryW(L"xinput9_1_0.dll");
        return m ? reinterpret_cast<GetState>(GetProcAddress(m, "XInputGetState")) : nullptr;
    }();
    static bool wasDown = false;
    if (!get) return false;
    bool down = false;
    for (std::uint32_t i = 0; i < 4; ++i) {
        Pad pad{};
        if (get(i, &pad) == 0 && (pad.buttons & 0x0080)) down = true;  // XINPUT_GAMEPAD_RIGHT_THUMB
    }
    const bool pressed = down && !wasDown;
    wasDown = down;
    return pressed;
}

void Set(bool on, const char* why) {
    if (on == g_on) return;
    g_on = on;
    g_syncTries = 0;
    g_lastSync = {};
    spdlog::info("sneak: {} ({})", on ? "on" : "off", why);
}

// One press of Skyrim's own Sneak control, through its SneakHandler (the path L3 takes): Skyrim toggles its real sneak
// itself, the same way on and off. (2026-11-28: ActionSneak only ever started it - every "off" was refused, and the
// state bit set by hand was put back by Skyrim, so the user was stuck sneaking.)
bool PressSkyrimSneak() {
    auto* pc = RE::PlayerControls::GetSingleton();
    auto* ue = RE::UserEvents::GetSingleton();
    if (!pc || !pc->sneakHandler || !ue) return false;
    auto* ev = RE::ButtonEvent::Create(RE::INPUT_DEVICE::kGamepad, ue->sneak, 0x40, 1.0f, 0.0f);
    if (!ev) return false;
    pc->sneakHandler->ProcessButton(ev, &pc->data);
    RE::free(ev);
    return true;
}

// Skyrim's sneak to match ours. While a change we asked for is pending: Skyrim's own Sneak press (up to 3 times, 0.4 s
// apart), then ActionSneak; after that, give up rather than fight Skyrim. Otherwise Skyrim's state is the truth: if it
// changes by itself (L3, a menu, combat...), Link's sneak follows it.
void SyncSkyrim(RE::PlayerCharacter* player, bool following) {
    auto* st = player->AsActorState();
    if (!st) return;
    const bool skyrim = st->IsSneaking();
    if (skyrim == g_on) {
        g_syncTries = 0;
        g_pending = false;
        return;
    }
    if (!g_pending) {  // Skyrim changed by itself: follow it (only while following)
        if (following) {
            g_on = skyrim;
            spdlog::info("sneak: {} (Skyrim's own sneak)", skyrim ? "on" : "off");
        }
        return;
    }
    const auto now = Clock::now();
    if (now - g_lastSync < std::chrono::milliseconds(400)) return;
    g_lastSync = now;
    ++g_syncTries;
    if (g_syncTries <= 3) {
        const bool ok = PressSkyrimSneak();
        spdlog::info("sneak: Skyrim's Sneak pressed {} (want {})", ok ? "" : "- no handler", g_on ? "sneaking" : "standing");
    } else if (g_syncTries == 4) {
        const bool ok = PerformAction(player, kActionSneak);
        spdlog::info("sneak: Skyrim's ActionSneak {} (want {})", ok ? "sent" : "refused", g_on ? "sneaking" : "standing");
    } else {
        spdlog::warn("sneak: Skyrim's sneak stays {}; Link follows it", skyrim ? "on" : "off");
        g_pending = false;
        g_on = skyrim;
    }
}

// Main thread, every frame (after itemtools::Tick).
void Tick(RE::PlayerCharacter* player, bool following, bool inEvent, bool readerWalks) {
    const bool walks = g_on && readerWalks;
    if (walks != g_readerWalks && (g_on || g_readerWalks)) {
        spdlog::info("sneak: {}", walks ? "OoT walks Link (reader caps the stick)" : "steps at half OoT's pace");
    }
    g_readerWalks = walks;
    const auto now = Clock::now();
    const float dt = g_last.time_since_epoch().count() == 0
                         ? 0.0f
                         : std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.1f);
    g_last = now;
    const bool padBusy = SkyrimMenuWantsPad() || itemmenu::WantsPad() || ootocarina::WantsPad() || ootshop::WantsPad() ||
                         itemget::WantsPad();
    const bool r3 = PollR3();  // polled every frame so a press during a menu doesn't toggle afterwards
    const bool wasOn = g_on;
    if (!player || player->IsDead()) {
        Set(false, "dead");
    } else if (following && (swim::Active() || swim::g_bed)) {
        Set(false, "in the water");
    } else if (following && (g_seated || g_riding || epona::Riding())) {
        Set(false, "seated or riding");
    } else if (following && r3 && !padBusy && !inEvent) {
        Set(!g_on, "R3");
    } else if (!following && g_on && g_pending) {
        Set(false, "follow off");
    }
    if (g_on != wasOn) g_pending = true;
    if (player) SyncSkyrim(player, following);
    // the crouch and the slow pace only while following (outside it Skyrim's own sneak is the player's business)
    const bool crouch = g_on && following;
    g_w = std::clamp(g_w + (crouch ? dt : -dt) / kBlendSeconds, 0.0f, 1.0f);
}

// Rotate a joint by `delta` in world space (its children follow).
void TurnWorld(RE::NiAVObject* node, const RE::NiMatrix3& delta) {
    const RE::NiMatrix3 pw = node->parent ? node->parent->world.rotate : RE::NiMatrix3{};
    node->local.rotate = pw.Transpose() * (delta * node->world.rotate);
    RE::NiUpdateData u{};
    node->Update(u);
}

// Bend hip -> knee -> end so the end reaches `target`, the knee toward `pole` (world, unit).
void TwoBone(RE::NiAVObject* hip, RE::NiAVObject* knee, RE::NiAVObject* end, const RE::NiPoint3& target,
             const RE::NiPoint3& pole) {
    const RE::NiPoint3 S = hip->world.translate, E = knee->world.translate, W = end->world.translate;
    const float a = (E - S).Length(), b = (W - E).Length();
    if (a < 1e-3f || b < 1e-3f) return;
    RE::NiPoint3 st = target - S;
    const float d = std::clamp(st.Length(), std::abs(a - b) + 0.01f, a + b - 0.01f);
    st.Unitize();
    RE::NiPoint3 perp = pole - st * pole.Dot(st);
    if (perp.Unitize() < 1e-4f) return;
    const float cosA = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
    const RE::NiPoint3 E2 = S + (st * cosA + perp * std::sqrt(1.0f - cosA * cosA)) * a;
    RE::NiPoint3 from = E - S, to = E2 - S;
    from.Unitize();
    to.Unitize();
    TurnWorld(hip, FromTo(from, to));
    RE::NiPoint3 f2 = end->world.translate - knee->world.translate, t2 = target - knee->world.translate;
    if (f2.Unitize() > 1e-4f && t2.Unitize() > 1e-4f) TurnWorld(knee, FromTo(f2, t2));
}

// After the live pose (itemmodels::Update, before the hammer's arm IK): the crouch.
void Crouch() {
    if (g_w <= 0.0f || !g_link.root) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* hips = LinkJoint("Skl_Root");
    auto* spine = LinkJoint("Spine_1");
    auto* head = LinkJoint("Head");
    RE::NiAVObject* leg[2][3] = {{LinkJoint("Leg_1_L"), LinkJoint("Leg_2_L"), LinkJoint("Ankle_L")},
                                 {LinkJoint("Leg_1_R"), LinkJoint("Leg_2_R"), LinkJoint("Ankle_R")}};
    if (!player || !hips || !hips->parent) return;
    for (auto& l : leg) {
        if (!l[0] || !l[1] || !l[2]) return;
    }
    const float w = g_w * g_w * (3.0f - 2.0f * g_w);
    const float h = player->GetAngleZ();
    const RE::NiPoint3 fwd{std::sin(h), std::cos(h), 0.0f};
    // the feet where the live pose has them
    RE::NiPoint3 ankleAt[2];
    RE::NiMatrix3 ankleRot[2];
    float legLen = 0.0f;
    for (int s = 0; s < 2; ++s) {
        ankleAt[s] = leg[s][2]->world.translate;
        ankleRot[s] = leg[s][2]->world.rotate;
        legLen += ((leg[s][1]->world.translate - leg[s][0]->world.translate).Length() +
                   (leg[s][2]->world.translate - leg[s][1]->world.translate).Length()) * 0.5f;
    }
    // hips down
    const auto& pw = hips->parent->world;
    const float ps = pw.scale > 1e-4f ? pw.scale : 1.0f;
    const RE::NiPoint3 lowered = hips->world.translate - RE::NiPoint3{0.0f, 0.0f, kCrouch * legLen * w};
    hips->local.translate = (pw.rotate.Transpose() * (lowered - pw.translate)) / ps;
    RE::NiUpdateData u{};
    hips->Update(u);
    // legs back onto the feet, knees forward; the feet as they were
    for (int s = 0; s < 2; ++s) {
        TwoBone(leg[s][0], leg[s][1], leg[s][2], ankleAt[s], fwd);
        auto* ankle = leg[s][2];
        const RE::NiMatrix3 apw = ankle->parent ? ankle->parent->world.rotate : RE::NiMatrix3{};
        ankle->local.rotate = apw.Transpose() * ankleRot[s];
        ankle->Update(u);
    }
    // lean forward, the head back up to look ahead
    const RE::NiPoint3 up{0.0f, 0.0f, 1.0f};
    const float lean = kLean * w;
    if (spine) TurnWorld(spine, FromTo(up, up * std::cos(lean) + fwd * std::sin(lean)));
    if (head) TurnWorld(head, FromTo(up, up * std::cos(-lean) + fwd * std::sin(-lean)));
}

}  // namespace sneak
