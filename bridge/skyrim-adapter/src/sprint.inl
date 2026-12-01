// ---- Link's sprint in Skyrim (user, 2026-11-29: "when sprinting in oot it doesnt feel like im sprinting very fast in
// skyrim, can you fix that and add a stamina cost when sprinting in skyrim") ------------------------------------------
// Included by plugin.cpp after sneak.inl, inside the anonymous namespace.
//
// Follow mode copies Link's steps 1:1 (x Scale), and OoT's B-sprint is only ~20% over its run (2026-11-29 log: run
// 5.4-5.8 m/s, sprint 6.1-6.8), while Skyrim's own sprint is ~1.5x its run - so it read as a jog. Now:
// - Sprinting = the sprint button (SprintButton, Xbox B, read from XInput) held while Link moves at least at a jog,
//   OoT has the pad and nothing else wants it (menus, ocarina, shop, item get), not in an event, swimming, sneaking,
//   seated or riding.
// - Faster: follow steps are SprintBoost times OoT's (plugin.cpp, beside the sneak/swim scales).
// - Stamina: Skyrim's Stamina drains SprintStaminaPerSecond and its regen is held while sprinting (resumes ~1 s
//   after, as after Skyrim's own sprint). At 0 Link is winded: back to OoT's pace until B is let go (and regen waits
//   kWindedDelay, Skyrim-style).
// - Sound (user, 2026-11-30: "link doesnt make any sounds when sprinting"): Link's footsteps are Skyrim's own, from
//   the hidden run clip the movement input plays (ApplyAnim), and the B-sprint only sped up the follow steps, so
//   Skyrim never played its sprint footsteps. A real Skyrim sprint (ActionSprintStart, tried 2026-11-30) brought them,
//   but also Skyrim's and other mods' sprint camera shake, FOV and camera changes, and its own stamina drain lingered
//   after B was let go (its sprint flag comes up late, so the stop was skipped) - user, 2026-12-01: "there is a
//   screenshake and my stamina wheel is out of sync", "it also messes with the camera and fov". So Skyrim stays in its
//   run and only the sound changes: Skyrim's footstep handler (BGSImpactManager's BGSFootstepEvent sink) is hooked,
//   and while Link sprints the player's FootLeft/FootRight become FootSprintLeft/FootSprintRight (the sprint steps of
//   the same footstep set, run list). If no player footstep reaches it for kNoStepGap while Link sprints, sprint
//   steps are made at Link's pace (kStride per step). A Skyrim sprint left over from that build is stopped while
//   following (not riding).
// - Rolls (user, 2026-12-01: "link does a roll sometimes before he sprints, skyrim is counting that roll as sprint"):
//   B also rolls in the remake, so a B press while moving started the sprint (and its stamina cost) during the roll.
//   OoT sends no roll flag; the roll shows in the pose - Link's head drops toward his feet. Rolling = head above the
//   lower ankle under kRollShare of his standing height (the tallest seen, slowly forgotten). The sprint starts only
//   after B has been held, moving and not rolling, for kStartHold; a roll ends a sprint already on.

namespace sprint {

constexpr float kMinJog = 0.6f;        // share of RunSpeed Link must be moving at for the boost
constexpr float kRegenHold = 1.0f;     // s: stamina regen held this long after the last sprinting frame
constexpr float kWindedDelay = 2.0f;   // s: regen delay when the stamina runs out
constexpr float kNoStepGap = 0.5f;     // s without a player footstep while sprinting: make our own
constexpr float kStride = 1.7f;        // OoT metres per sprint step (our own steps' pace)
constexpr float kStartHold = 0.25f;    // s of B held, moving, not rolling before the sprint starts
constexpr float kRollShare = 0.6f;     // head above the feet under this share of his standing height = rolling

std::atomic<bool> g_on{false};         // read by the footstep hook (the animation threads)
std::atomic<RE::FormID> g_playerId{0x14};
std::atomic<std::int64_t> g_lastStepNs{0};  // the last player footstep the hook saw (steady clock, ns)
std::atomic<int> g_turned{0};          // this sprint: footsteps turned into sprint steps (log)
int g_made = 0;                        // this sprint: sprint steps we made (log)
bool g_madeLeft = false;
Clock::time_point g_lastMade{};
Clock::time_point g_lastStop{};
float g_tall = 0.0f;                   // Link's standing height seen (head above the lower ankle, Skyrim units)
float g_ready = 0.0f;                  // s the start conditions have held without a break
bool g_rolling = false;
bool g_winded = false;  // ran out: no boost until the button is let go
Clock::time_point g_last{};
float g_spent = 0.0f;   // stamina spent this sprint (log)
Clock::time_point g_started{};

bool Active() { return g_on; }
float StepScale() { return g_on ? g_settings.sprintBoost : 1.0f; }

bool ButtonHeld() {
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
    if (!get || !g_settings.sprintButton) return false;
    for (std::uint32_t i = 0; i < 4; ++i) {
        Pad pad{};
        if (get(i, &pad) == 0 && (pad.buttons & g_settings.sprintButton)) return true;
    }
    return false;
}

void Set(bool on, const char* why) {
    if (on == g_on) return;
    g_on = on;
    const auto now = Clock::now();
    if (on) {
        g_spent = 0.0f;
        g_started = now;
        g_turned = 0;
        g_made = 0;
        g_lastStepNs = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();  // grace
        spdlog::info("sprint: on ({}; link {:.2f} m/s, steps x{:.2f})", why, g_linkSpeed, g_settings.sprintBoost);
    } else {
        spdlog::info("sprint: off ({}; {:.1f} s, {:.0f} stamina; {} footsteps made sprint steps, {} sprint steps added)",
                     why, std::chrono::duration<float>(now - g_started).count(), g_spent, g_turned.load(), g_made);
    }
}

std::int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

// Skyrim's footstep sound handler. While Link sprints, the player's run steps are played as sprint steps.
struct FootstepHook {
    static RE::BSEventNotifyControl Process(RE::BGSImpactManager* self, const RE::BGSFootstepEvent* ev,
                                            RE::BSTEventSource<RE::BGSFootstepEvent>* src) {
        if (ev && g_on.load(std::memory_order_relaxed)) {
            auto actor = ev->actor.get();
            if (actor && actor->GetFormID() == g_playerId.load(std::memory_order_relaxed)) {
                g_lastStepNs.store(NowNs(), std::memory_order_relaxed);
                const std::string_view tag = ev->tag.c_str() ? ev->tag.c_str() : "";
                const char* sprintTag = tag == "FootLeft" ? "FootSprintLeft" : tag == "FootRight" ? "FootSprintRight" : nullptr;
                if (sprintTag) {
                    RE::BGSFootstepEvent copy = *ev;
                    copy.tag = sprintTag;
                    g_turned.fetch_add(1, std::memory_order_relaxed);
                    return s_original(self, &copy, src);
                }
            }
        }
        return s_original(self, ev, src);
    }
    static void Install() {
        REL::Relocation<std::uintptr_t> vtbl{RE::VTABLE_BGSImpactManager[0]};
        s_original = vtbl.write_vfunc(0x1, Process);
        // the sprint steps exist in this load order? (vanilla footstep sets carry FootSprintLeft/Right in their run list)
        int sprintSteps = 0;
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            for (auto* f : dh->GetFormArray<RE::BGSFootstep>()) {
                if (f && f->tag.c_str() && std::string_view(f->tag.c_str()).starts_with("FootSprint")) ++sprintSteps;
            }
        }
        spdlog::info("sprint: footstep hook installed ({} FootSprint footsteps loaded)", sprintSteps);
    }
    static inline REL::Relocation<decltype(Process)> s_original;
};

// A sprint step of our own (no footstep from Skyrim's clip arrived): through the same handler, alternating feet.
void MakeStep(RE::PlayerCharacter* player) {
    auto* im = RE::BGSImpactManager::GetSingleton();
    if (!im || !player) return;
    RE::BGSFootstepEvent ev{};
    ev.actor = player->GetHandle();
    g_madeLeft = !g_madeLeft;
    ev.tag = g_madeLeft ? "FootSprintLeft" : "FootSprintRight";
    FootstepHook::s_original(im, &ev, nullptr);
    ++g_made;
}

// Main thread, every frame while sprinting: our own steps only when Skyrim's clip gives none.
void StepsTick(RE::PlayerCharacter* player) {
    const auto now = Clock::now();
    const float sinceStep = static_cast<float>(NowNs() - g_lastStepNs.load(std::memory_order_relaxed)) * 1e-9f;
    if (sinceStep < kNoStepGap || g_linkSpeed < 0.5f) return;
    const float interval = std::clamp(kStride / g_linkSpeed, 0.18f, 0.5f);
    if (std::chrono::duration<float>(now - g_lastMade).count() >= interval) {
        g_lastMade = now;
        MakeStep(player);
    }
}

// A Skyrim sprint while following on foot is none of ours to keep (left from the 2026-11-30 build, or a stray one):
// its camera/FOV effects and stamina drain would run under Link. Stopped, at most once a second.
void StopSkyrimSprint(RE::PlayerCharacter* player, bool following) {
    const auto* state = player ? player->AsActorState() : nullptr;
    if (!following || !state || !state->IsSprinting() || g_riding || player->IsOnMount()) return;
    const auto now = Clock::now();
    if (now - g_lastStop < std::chrono::seconds(1)) return;
    g_lastStop = now;
    PerformAction(player, kActionSprintStop);
    spdlog::info("sprint: stopped a Skyrim sprint under follow mode");
}

// Link mid-roll (or flat on the ground): his head down near his feet. From the live pose; no model = not rolling.
bool Rolling(float dt) {
    auto* head = LinkJoint("Head");
    auto* al = LinkJoint("Ankle_L");
    auto* ar = LinkJoint("Ankle_R");
    if (!head || !al || !ar) return false;
    const float h = head->world.translate.z - std::min(al->world.translate.z, ar->world.translate.z);
    g_tall = std::max(h, g_tall - 2.0f * dt);  // forgets slowly (a smaller Link: child, a new scale)
    const bool rolling = g_tall > 1.0f && h < kRollShare * g_tall;
    if (rolling != g_rolling) {
        g_rolling = rolling;
        if (rolling) spdlog::info("sprint: Link rolls (head {:.0f} of {:.0f} units up)", h, g_tall);
    }
    return rolling;
}

// Main thread, every frame (after sneak::Tick). `following`: follow mode engaged with OoT on the pad.
void Tick(RE::PlayerCharacter* player, bool following, bool inEvent) {
    if (player) g_playerId.store(player->GetFormID(), std::memory_order_relaxed);
    StopSkyrimSprint(player, following);
    const auto now = Clock::now();
    const float dt = g_last.time_since_epoch().count() == 0
                         ? 0.0f
                         : std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.1f);
    g_last = now;
    const bool held = ButtonHeld();
    if (!held) g_winded = false;
    auto* av = player ? player->AsActorValueOwner() : nullptr;
    if (!player || !av || player->IsDead() || g_settings.sprintBoost <= 1.0f) {
        Set(false, "off");
        return;
    }
    const bool padBusy = SkyrimMenuWantsPad() || itemmenu::WantsPad() || ootocarina::WantsPad() || ootshop::WantsPad() ||
                         itemget::WantsPad();
    const bool moving = g_linkSpeed >= kMinJog * g_settings.runSpeed;
    const bool rolling = Rolling(dt);
    const bool can = following && held && moving && !rolling && !padBusy && !inEvent && !swim::Active() && !swim::g_bed &&
                     !sneak::Active() && !g_seated && !g_riding;
    g_ready = can ? g_ready + dt : 0.0f;
    const bool want = can && (g_on || g_ready >= kStartHold);  // a B press that rolls doesn't start it
    const float cost = g_settings.sprintStaminaPerSecond;
    if (want && cost > 0.0f && !g_winded && av->GetActorValue(RE::ActorValue::kStamina) <= 0.0f) {
        g_winded = true;
        player->UpdateRegenDelay(RE::ActorValue::kStamina, kWindedDelay);
        Set(false, "out of stamina");
    }
    Set(want && !g_winded, held ? (want ? "B held" : rolling ? "rolling" : "not moving / busy") : "B let go");
    if (g_on) StepsTick(player);  // sprint steps of our own if Skyrim's clip gives none
    if (!g_on || cost <= 0.0f) return;
    const float spend = std::min(cost * dt, std::max(0.0f, av->GetActorValue(RE::ActorValue::kStamina)));
    if (spend > 0.0f) {
        av->DamageActorValue(RE::ActorValue::kStamina, spend);
        g_spent += spend;
    }
    if (player->GetRegenDelay(RE::ActorValue::kStamina) < kRegenHold) {
        player->UpdateRegenDelay(RE::ActorValue::kStamina, kRegenHold);
    }
}

}  // namespace sprint
