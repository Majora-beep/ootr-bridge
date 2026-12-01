// ---- A paralysis on the player freezes OoT's Link; a heavy slow makes him walk ----------------------------------
// User, 2026-11-30 (Relics of Hyrule's ReDeads scream a paralysing shout, its Gibdos a disarming one): "Yes, freeze
// Link" - in OoT a ReDead's scream stops Link where he stands. Included by plugin.cpp after hit_react.inl.
//
// While following (OoT has the pad), a ParalysisEffect starting on the player (ParalysisEffect::Start, vfunc 0x14) does
// not run Skyrim's paralysis - its ragdoll would throw the player's body about under Link - but holds OoT's input for
// the effect's time (kWantsPad: the reader holds OoT's pad, so Link can neither move nor act) under Skyrim's paralysis
// glow (ParalyzeFxShader). Its Update / Finish are skipped as well for the effects whose Start was (they would
// undo a modifier that was never applied). Follow off: Skyrim's own paralysis.
// A slow on the player (its SpeedMult under LinkSlowWalkBelow %, the ReDeads' second scream: 70-100 % slower) caps
// OoT's stick to a walk (kSneakWalk), as Skyrim's sneak does. Log "link freeze".
// Breaking free (user, 2026-11-30: "are you going to add the break out function by tapping X like in oot?"): each
// tap of the pad's X (read straight from XInput, whichever window has focus) takes kTapCut s off the freeze; the
// paralysis glow ends with it.
namespace linkfreeze {

using Clock = std::chrono::steady_clock;
std::atomic<long long> g_untilNs{0};
std::mutex g_mx;
std::unordered_set<RE::ActiveEffect*> g_skipped;  // effects whose Start was skipped: their Update / Finish too
constexpr RE::FormID kParalyzeFx = 0x6DE84;       // Skyrim.esm EFSH ParalyzeFxShader
constexpr float kSlowWalkBelow = 60.0f;           // SpeedMult (%) under which Link walks
constexpr float kTapCut = 0.3f;                   // s off the freeze per tap of X
RE::NiPointer<RE::BSTempEffect> g_glow;           // the paralysis glow on him (main thread only)
int g_taps = 0;

long long Now() { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); }

bool Following() { return g_followWanted && g_ootHasPad; }

bool OnPlayer(RE::ActiveEffect* e) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return e && player && e->target == player->AsMagicTarget();
}

bool Skipped(RE::ActiveEffect* e) {
    std::lock_guard lock(g_mx);
    return g_skipped.contains(e);
}

struct Hooks {
    static void Start(RE::ActiveEffect* e) {
        if (OnPlayer(e) && Following()) {
            const float secs = std::max(0.3f, e->duration - e->elapsedSeconds);
            {
                std::lock_guard lock(g_mx);
                g_skipped.insert(e);
            }
            const long long until = Now() + static_cast<long long>(secs * 1.0e9f);
            if (until > g_untilNs.load()) g_untilNs = until;
            const auto* base = e->GetBaseObject();
            spdlog::info("link freeze: {} on Link - OoT's input held {:.1f} s (Skyrim's ragdoll skipped)",
                         base && base->GetFullName() ? base->GetFullName() : "paralysis", secs);
            if (auto* tasks = SKSE::GetTaskInterface())
                tasks->AddTask([secs]() {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    hitreact::Paralyze(player, secs);  // his pose held where the scream caught him
                    if (auto* fx = RE::TESForm::LookupByID<RE::TESEffectShader>(kParalyzeFx); fx && player) {
                        auto* e = player->ApplyEffectShader(fx, secs);
                        g_glow.reset(reinterpret_cast<std::uintptr_t>(e) >= 0x10000 ? e : nullptr);  // (0x1 = none)
                    }
                });
            g_taps = 0;
            return;
        }
        s_start(e);
    }
    static void Update(RE::ActiveEffect* e, float dt) {
        if (Skipped(e)) return;
        s_update(e, dt);
    }
    static void Finish(RE::ActiveEffect* e) {
        {
            std::lock_guard lock(g_mx);
            if (g_skipped.erase(e)) return;
        }
        s_finish(e);
    }
    static inline REL::Relocation<decltype(Start)> s_start;
    static inline REL::Relocation<decltype(Update)> s_update;
    static inline REL::Relocation<decltype(Finish)> s_finish;
};

void Install() {
    REL::Relocation<std::uintptr_t> vtbl{RE::VTABLE_ParalysisEffect[0]};
    Hooks::s_update = vtbl.write_vfunc(0x04, Hooks::Update);
    Hooks::s_start = vtbl.write_vfunc(0x14, Hooks::Start);
    Hooks::s_finish = vtbl.write_vfunc(0x15, Hooks::Finish);
    spdlog::info("link freeze: paralysis on the player freezes OoT's Link while following (ParalysisEffect hooked)");
}

// OoT's input held: a paralysis is running
bool WantsPad() { return Now() < g_untilNs.load(); }

// A grab (oot_behave.inl: a ReDead biting, a Like Like swallowing): Link held up to `secs`, taps of X break it sooner.
// Held(): still held. Release(): the grabber let go.
int g_tapsNeeded = 0;  // (log only)
void Hold(float secs) {
    const long long until = Now() + static_cast<long long>(secs * 1.0e9f);
    if (until > g_untilNs.load()) g_untilNs = until;
    g_taps = 0;
    hitreact::Paralyze(RE::PlayerCharacter::GetSingleton(), secs);  // held still in its grip
}
bool Held() { return WantsPad(); }
void Release() {
    g_untilNs = 0;
    hitreact::Unparalyze();
}

// each frame (main thread): taps of X while frozen break him free sooner
void Tick() {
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
    bool down = false;
    if (get)
        for (std::uint32_t i = 0; i < 4; ++i) {
            Pad pad{};
            if (get(i, &pad) == 0 && (pad.buttons & 0x4000)) down = true;  // XINPUT_GAMEPAD_X
        }
    const bool tapped = down && !wasDown;
    wasDown = down;
    if (!WantsPad()) {
        if (g_glow) {  // over (or broken free): the glow goes with it
            if (auto* r = skyrim_cast<RE::ReferenceEffect*>(g_glow.get())) r->finished = true;
            g_glow.reset();
        }
        return;
    }
    if (tapped) {
        ++g_taps;
        const long long now = Now(), left = g_untilNs.load() - now;
        g_untilNs = now + std::max(0LL, left - static_cast<long long>(kTapCut * 1.0e9f));
        if (!WantsPad()) {
            spdlog::info("link freeze: Link broke free ({} taps of X)", g_taps);
            hitreact::Unparalyze();
        }
    }
}

// a heavy slow on the player: Link walks
bool Slowed() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !Following()) return false;
    return player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSpeedMult) < kSlowWalkBelow;
}

}  // namespace linkfreeze
