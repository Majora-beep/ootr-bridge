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

namespace sprint {

constexpr float kMinJog = 0.6f;        // share of RunSpeed Link must be moving at for the boost
constexpr float kRegenHold = 1.0f;     // s: stamina regen held this long after the last sprinting frame
constexpr float kWindedDelay = 2.0f;   // s: regen delay when the stamina runs out

bool g_on = false;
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
        spdlog::info("sprint: on ({}; link {:.2f} m/s, steps x{:.2f})", why, g_linkSpeed, g_settings.sprintBoost);
    } else {
        spdlog::info("sprint: off ({}; {:.1f} s, {:.0f} stamina)", why,
                     std::chrono::duration<float>(now - g_started).count(), g_spent);
    }
}

// Main thread, every frame (after sneak::Tick). `following`: follow mode engaged with OoT on the pad.
void Tick(RE::PlayerCharacter* player, bool following, bool inEvent) {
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
    const bool want = following && held && moving && !padBusy && !inEvent && !swim::Active() && !swim::g_bed &&
                      !sneak::Active() && !g_seated && !g_riding;
    const float cost = g_settings.sprintStaminaPerSecond;
    if (want && cost > 0.0f && !g_winded && av->GetActorValue(RE::ActorValue::kStamina) <= 0.0f) {
        g_winded = true;
        player->UpdateRegenDelay(RE::ActorValue::kStamina, kWindedDelay);
        Set(false, "out of stamina");
    }
    Set(want && !g_winded, held ? (want ? "B held" : "not moving / busy") : "B let go");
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
