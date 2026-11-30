// ---- SkyParkour, Skyrim's Paraglider and Better Jumping NG with follow mode -------------------------------------------
// User, 2026-11-29: "ive added a few mods to skyrim, sky parkour and skyrim paraglider and better jumping NG, i want you
// to make sure all theses are compatible with follow mode on and look for any improvements you can take from these mods
// to apply to the bridge"; "remember holding jump is what activates the paraglider when its found"; "the mantle system
// we added likely needs to be made compatible with skyparkor and there is likely stuff withing there that will help".
// Included by plugin.cpp after mantle_core.inl / swim_core.inl (needs CastIgnoringActors, GroundBelow, g_fall, g_mantle).
// The pose and the glider model are glide_pose.inl's.
//
// What the three mods are (read from their DLLs, INIs, scripts and ESPs; no source shipped):
//  - SkyParkourNG.dll 3.6.8: climbs / vaults / steps / ledge grabs on the player, on Skyrim's Jump (or its own key, or
//    iAutoParkour on the run), with its own behaviour graph and Havok root motion; also crouch-slide and a landing roll.
//    It hooks the Jump, Sneak, Movement, Activate, Look... handlers' CanProcess. While following, the bridge sets the
//    player's position every frame and its own mantle (mantle_core.inl) climbs with OoT's clips, so a SkyParkour climb
//    would fight it (its root motion vs follow's SetPosition, its climb on the hidden Skyrim body under Link's).
//    Its SkyParkourNG_CustomVars.ini lists player graph variables that block [Parkour] and [Slide] while true (it ships
//    with Paraglider's bParaGliding). The bridge adds bOoTBridgeFollow there before SkyParkour loads (SKSE loads
//    plugins in name order: OoTBridgeSkyrim before SkyParkourNG) and answers that variable itself on the player's
//    graph (IAnimationGraphManagerHolder::GetGraphVariableImpl3, vtable 0x12): true while following. No behaviour
//    patch needed; SkyParkour works as before whenever follow is off.
//  - Paraglider.dll (Loki's 2.0.1 AE update of NickNak's Skyrim's Paraglider): on Skyrim's Jump in mid-air with the
//    paraglider (Paragliding.esp MISC 000802 "Paraglider") in the inventory, its behaviour opens the glider and the DLL
//    holds the character controller's fall at fFallSpeed (Paraglider.ini / ParagliderCustom.ini, Havok units/s), and
//    under Tarhiel's Gale (MGEF 010C68) lifts at fGaleSpeed. While following, Skyrim's Jump is refused and the player is
//    never in Skyrim's falling state (follow falls itself: g_fall), so it can't open there. The bridge's own glide:
//    hold the jump button while follow's fall runs (GlideMinHeight above the ground, paraglider owned) and the fall is
//    held at the same speed; Tarhiel's Gale lifts; let go and Link falls again. Link hangs in the remake's
//    Cliff_Hold_Jump pose under the Paraglider's own glider model (glide_pose.inl).
//  - BetterJumpingSE.dll: multi-jumps, momentum, coyote time - patches Skyrim's jump state (Hooks_JumpState_Commit /
//    JumpJump_Commit). Follow refuses Skyrim's Jump and never puts the player in Skyrim's jump state, so it only acts
//    while follow is off; nothing to change. Logged so a play log shows its settings.

namespace parkourcompat {

constexpr const char* kBlockVar = "bOoTBridgeFollow";
bool g_skyParkour = false;
bool g_betterJumping = false;

std::string AbsData(const char* rel) {
    std::error_code ec;
    auto p = std::filesystem::absolute(rel, ec);
    return ec ? std::string(rel) : p.string();
}

// SKSEPluginLoad, before SkyParkourNG.dll is loaded (it reads its CustomVars when it loads or its data loads).
void PrepareSkyParkourVars() {
    const auto ours = AbsData("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    const bool block = ::GetPrivateProfileIntA("Parkour", "SkyParkourBlock", 1, ours.c_str()) != 0;
    const auto vars = AbsData("Data\\SKSE\\Plugins\\SkyParkourNG_CustomVars.ini");
    std::error_code ec;
    if (!std::filesystem::exists(vars, ec)) return;  // SkyParkour not installed
    int changed = 0;
    for (const char* section : {"Parkour", "Slide"}) {
        char buf[16]{};
        ::GetPrivateProfileStringA(section, kBlockVar, "\x7f", buf, sizeof(buf), vars.c_str());
        const bool present = std::string_view(buf) != "\x7f";
        if (block && !present) {
            changed += ::WritePrivateProfileStringA(section, kBlockVar, "", vars.c_str()) != 0;
        } else if (!block && present) {
            changed += ::WritePrivateProfileStringA(section, kBlockVar, nullptr, vars.c_str()) != 0;  // key removed
        }
    }
    spdlog::info("skyparkour: {} {} in [Parkour] and [Slide] of {}{}", kBlockVar,
                 block ? "listed" : "not listed (SkyParkourBlock=0)", vars,
                 changed ? std::format(" ({} section(s) written)", changed) : std::string(" (already so)"));
}

bool Blocking() { return g_settings.skyParkourBlock && g_engaged; }

// The player's graph answers bOoTBridgeFollow (no behaviour file defines it) - what SkyParkour's CustomVars ask.
struct GraphBoolHook {
    static bool Thunk(const RE::IAnimationGraphManagerHolder* a_this, const RE::BSFixedString& a_name, bool& a_out) {
        if (s_name && a_name.c_str() == s_name->c_str()) {
            a_out = Blocking();
            return true;
        }
        return s_original(a_this, a_name, a_out);
    }
    static void Install() {
        s_name = new RE::BSFixedString(kBlockVar);  // pooled: SkyParkour's lookups of the same text get this pointer
        REL::Relocation<std::uintptr_t> vtbl{RE::VTABLE_PlayerCharacter[3]};  // the IAnimationGraphManagerHolder part
        s_original = vtbl.write_vfunc(0x12, Thunk);
    }
    static inline RE::BSFixedString* s_name = nullptr;  // never freed: no teardown order to get wrong
    static inline REL::Relocation<decltype(Thunk)> s_original;
};

void LogBetterJumping() {
    const auto txt = AbsData("Data\\SKSE\\Plugins\\BetterJumpingSE.txt");
    std::ifstream f(txt);
    std::vector<std::string> v;
    std::string line;
    while (f && std::getline(f, line)) {
        line.erase(0, line.find_first_not_of(" \t"));
        if (!line.empty() && line[0] != ';' && line[0] != '\r') v.push_back(line.substr(0, line.find_last_not_of(" \t\r") + 1));
    }
    spdlog::info("better jumping: loaded ({} values: jumps {}, momentum {}, coyote {}); it patches Skyrim's jump state, "
                 "which follow never enters (Jump refused) - it acts only while follow is off",
                 v.size(), v.size() > 0 ? v[0] : "?", v.size() > 7 ? v[7] : "?", v.size() > 8 ? v[8] : "?");
}

}  // namespace parkourcompat

namespace paraglide {

struct State {
    bool ready = false;         // Paragliding.esp's paraglider found
    bool active = false;        // gliding now
    float blend = 0.0f;         // pose / model weight (glide_pose.inl)
    std::uint64_t glides = 0;
    // the jump button as Skyrim's input saw it (keyboard, or the pad when Skyrim gets its events)
    std::atomic<bool> sinkHeld{false};
    std::atomic<std::int64_t> sinkSinceNs{0}, sinkSeenNs{0};
    Clock::time_point padSince{};  // XInput: held since (zero = up)
    bool owned = false;
    Clock::time_point ownedChecked{};
} g;

RE::TESBoundObject* g_item = nullptr;
RE::EffectSetting* g_gale = nullptr;
float g_fallSpeed = 161.0f;   // units/s down (Paraglider.ini fFallSpeed -2.30 Havok units/s)
float g_galeSpeed = 1050.0f;  // units/s up (fGaleSpeed 15.00)
std::uint32_t g_padJump = 0x8000;  // Xbox Y: Skyrim's default Jump on the pad
std::uint32_t g_keyJump = 0x39;    // space
RE::BSSoundHandle g_loop;

std::int64_t NowTicks() { return Clock::now().time_since_epoch().count(); }

void OnDataLoaded() {
    const bool dll = ::GetModuleHandleW(L"Paraglider.dll") != nullptr;
    auto* data = RE::TESDataHandler::GetSingleton();
    const bool esp = data && data->LookupModByName("Paragliding.esp");
    if (!esp) {
        spdlog::info("paraglider: Paragliding.esp not loaded{} - follow's glide off", dll ? " (Paraglider.dll is)" : "");
        return;
    }
    g_item = data->LookupForm<RE::TESBoundObject>(0x000802, "Paragliding.esp");
    g_gale = data->LookupForm<RE::EffectSetting>(0x010C68, "Paragliding.esp");
    // its speeds: Paraglider.ini, then ParagliderCustom.ini over it (Havok units: x 1/world scale = Skyrim units)
    float fall = -2.30f, gale = 15.0f;
    for (const char* ini : {"Data\\SKSE\\Plugins\\Paraglider.ini", "Data\\SKSE\\Plugins\\ParagliderCustom.ini"}) {
        const auto path = parkourcompat::AbsData(ini);
        char buf[32]{};
        if (::GetPrivateProfileStringA("SETTINGS", "fFallSpeed", "", buf, sizeof(buf), path.c_str()) && buf[0]) fall = std::strtof(buf, nullptr);
        if (::GetPrivateProfileStringA("SETTINGS", "fGaleSpeed", "", buf, sizeof(buf), path.c_str()) && buf[0]) gale = std::strtof(buf, nullptr);
    }
    const float ws = RE::bhkWorld::GetWorldScale();
    const float perHk = ws > 1e-6f ? 1.0f / ws : 69.99f;
    g_fallSpeed = g_settings.glideFallSpeed > 0.0f ? g_settings.glideFallSpeed : std::clamp(std::abs(fall) * perHk, 20.0f, 2000.0f);
    g_galeSpeed = g_settings.glideGaleSpeed > 0.0f ? g_settings.glideGaleSpeed : std::clamp(std::abs(gale) * perHk, 0.0f, 5000.0f);
    if (auto* map = RE::ControlMap::GetSingleton()) {
        const auto pad = map->GetMappedKey("Jump", RE::INPUT_DEVICE::kGamepad);
        const auto key = map->GetMappedKey("Jump", RE::INPUT_DEVICE::kKeyboard);
        if (pad != 0 && pad != 0xFF && pad != RE::ControlMap::kInvalid) g_padJump = pad;
        if (key != 0 && key != 0xFF && key != RE::ControlMap::kInvalid) g_keyJump = key;
    }
    if (g_settings.glideButton) g_padJump = g_settings.glideButton;
    g.ready = g_item != nullptr;
    spdlog::info("paraglider: {}{}; follow's glide {}: hold Jump (pad {:#x}, key {:#x}) {:.2f} s while falling, {:.0f} u "
                 "above the ground -> held at {:.0f} u/s down{} ({} u/s up under Tarhiel's Gale)",
                 dll ? "Paraglider.dll + Paragliding.esp" : "Paragliding.esp (no Paraglider.dll)",
                 g_item ? "" : ", its paraglider item NOT found", g.ready && g_settings.glide ? "on" : "off", g_padJump,
                 g_keyJump, g_settings.glideHoldSeconds, g_settings.glideMinHeight, g_fallSpeed,
                 g_settings.glideFallSpeed > 0.0f ? " (GlideFallSpeed)" : " (Paraglider.ini)",
                 g_gale ? std::format("{:.0f}", g_galeSpeed) : std::string("no gale effect,"));
}

// InputSink (plugin.cpp): the jump button's presses and releases; nothing is consumed.
void OnInput(const RE::InputEvent* e) {
    if (!g.ready || !e || e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) return;
    const auto* b = e->AsButtonEvent();
    if (!b) return;
    const auto* ue = RE::UserEvents::GetSingleton();
    const bool isJump = (ue && b->QUserEvent() == ue->jump) ||
                        (e->GetDevice() == RE::INPUT_DEVICE::kGamepad && b->GetIDCode() == g_padJump) ||
                        (e->GetDevice() == RE::INPUT_DEVICE::kKeyboard && b->GetIDCode() == g_keyJump);
    if (!isJump) return;
    const auto now = NowTicks();
    if (b->IsPressed()) {
        if (!g.sinkHeld.exchange(true)) g.sinkSinceNs = now;
        g.sinkSeenNs = now;
    } else if (b->IsUp()) {
        g.sinkHeld = false;
    }
}

bool PadDown(std::uint32_t mask) {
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
    if (!get || mask > 0xFFFF) return false;
    for (std::uint32_t i = 0; i < 4; ++i) {
        Pad pad{};
        if (get(i, &pad) == 0 && (pad.buttons & mask)) return true;
    }
    return false;
}

// How long the jump button has been held (0 = up): the pad read straight from XInput (Skyrim may not get pad events
// while OoT has the controller), or Skyrim's own events (keyboard, focused pad).
float JumpHeldSeconds() {
    const auto now = Clock::now();
    float held = 0.0f;
    if (PadDown(g_padJump)) {
        if (g.padSince.time_since_epoch().count() == 0) g.padSince = now;
        held = std::chrono::duration<float>(now - g.padSince).count();
    } else {
        g.padSince = {};
    }
    if (g.sinkHeld.load()) {
        const auto seen = Clock::duration(g.sinkSeenNs.load()), since = Clock::duration(g.sinkSinceNs.load());
        if (now.time_since_epoch() - seen < std::chrono::milliseconds(400)) {  // no release seen: still held
            held = std::max(held, std::chrono::duration<float>(now.time_since_epoch() - since).count());
        } else {
            g.sinkHeld = false;
        }
    }
    return held;
}

bool Owned(RE::PlayerCharacter* player) {
    const auto now = Clock::now();
    if (now - g.ownedChecked < std::chrono::seconds(1)) return g.owned;
    g.ownedChecked = now;
    std::int32_t has = 0;
    bool owned = player->GetGraphVariableInt("hasparaglider", has) && has != 0;  // set by its pickup script / DLL
    if (!owned && g_item) {
        const auto inv = player->GetInventory([](RE::TESBoundObject& o) { return &o == g_item; });
        owned = !inv.empty() && inv.begin()->second.first > 0;
    }
    if (owned != g.owned) spdlog::info("paraglider: {}", owned ? "found - hold Jump while falling to glide" : "not carried");
    g.owned = owned;
    return owned;
}

void PlaySfx(const char* name, bool keep = false) {
    auto* audio = RE::BSAudioManager::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!audio) return;
    for (const auto& path : {std::format("Sound\\NickNak\\{}.wav", name), std::format("NickNak\\{}.wav", name),
                             std::format("Data\\Sound\\NickNak\\{}.wav", name)}) {
        RE::BSResource::ID id;
        id.GenerateFromPath(path.c_str());
        RE::BSSoundHandle h;
        audio->GetSoundHandleByFile(h, id, 0x1A, 128);
        if (!h.IsValid()) continue;
        if (auto* node = player ? player->Get3D() : nullptr) h.SetObjectToFollow(node);
        if (!h.Play()) continue;
        if (keep) g_loop = h;
        return;
    }
}

void Close(const char* why) {
    if (!g.active) return;
    g.active = false;
    if (g_loop.IsValid()) g_loop.Stop();
    PlaySfx("ParaglideUnequip");
    spdlog::info("paraglider: glide ends ({})", why);
}

bool GaleActive(RE::PlayerCharacter* player) {
    auto* target = g_gale ? player->AsMagicTarget() : nullptr;
    return target && target->HasMagicEffect(g_gale);
}

// Follow's fall step (plugin.cpp, g_fall): vz is down-positive units/s after this tick's gravity; gap = how far the
// ground is below Link (huge when none). Opens, holds and closes the glide.
void FallStep(RE::PlayerCharacter* player, const RE::NiPoint3& pos, float& vz, float dt, float gap) {
    if (!g.ready || !g_settings.glide) return;
    const bool held = JumpHeldSeconds() >= g_settings.glideHoldSeconds;
    if (!g.active) {
        if (!held || gap < g_settings.glideMinHeight || swim::Active() || g_mantle.active || !Owned(player)) return;
        g.active = true;
        ++g.glides;
        PlaySfx("ParaglideEquip");
        PlaySfx("ParaglideIdle", true);
        spdlog::info("paraglider: glide #{} opens {:.0f} u above the ground (falling {:.0f} u/s)", g.glides, gap, vz);
    } else if (!held) {
        Close("jump let go");
        return;
    }
    float target = g_fallSpeed;
    if (GaleActive(player)) {
        target = -g_galeSpeed;  // Tarhiel's Gale: an updraft
        auto* cell = player->GetParentCell();
        if (auto* world = cell ? cell->GetbhkWorld() : nullptr) {  // no rising through a roof
            RE::CFilter filter;
            player->GetCollisionFilterInfo(filter);
            if (CastIgnoringActors(world, filter, {pos.x, pos.y, pos.z + 100.0f}, {pos.x, pos.y, pos.z + 180.0f}) <= 1.0f) {
                target = 0.0f;
            }
        }
    }
    vz += (target - vz) * std::min(1.0f, dt * 6.0f);  // the canopy catches the air in ~0.3 s
}

// After the fall step: a landing (or anything that ended the fall) closes the glider.
void AfterFall(bool falling) {
    if (!falling) Close("landed");
}

bool Active() { return g.active; }

}  // namespace paraglide

namespace parkourcompat {

void OnDataLoaded() {
    g_skyParkour = ::GetModuleHandleW(L"SkyParkourNG.dll") != nullptr;
    g_betterJumping = ::GetModuleHandleW(L"BetterJumpingSE.dll") != nullptr;
    // the graph variable is answered whether or not SkyParkour is here (harmless: no graph defines it)
    GraphBoolHook::Install();
    if (g_skyParkour) {
        int autoParkour = -1;  // its INI's section isn't known: the key read from any line
        std::ifstream ini(AbsData("Data\\SKSE\\Plugins\\SkyParkourNG.ini"));
        for (std::string line; ini && std::getline(ini, line);) {
            if (const auto at = line.find("iAutoParkour"); at != std::string::npos && line.find('=', at) != std::string::npos) {
                autoParkour = std::atoi(line.c_str() + line.find('=', at) + 1);
            }
        }
        spdlog::info("skyparkour: loaded; {} while following (the bridge's mantle climbs then){}",
                     g_settings.skyParkourBlock ? "parkour and slides blocked" : "NOT blocked (SkyParkourBlock=0)",
                     autoParkour >= 0 ? std::format(", its iAutoParkour {}", autoParkour) : std::string());
    }
    if (g_betterJumping) LogBetterJumping();
    paraglide::OnDataLoaded();
}

// Every follow tick: one check that SkyParkour reads the block, and a warning if a parkour move was running at engage.
void FollowTick(RE::PlayerCharacter* player) {
    static bool checked = false;
    if (!g_skyParkour || checked || !g_settings.skyParkourBlock) return;
    checked = true;
    bool v = false;
    const bool ok = player->GetGraphVariableBool(kBlockVar, v);
    bool ongoing = false;
    player->GetGraphVariableBool("SkyParkourOngoing", ongoing);
    spdlog::info("skyparkour: {} reads {} on the player's graph ({}){}", kBlockVar, v ? "true" : "false",
                 ok && v ? "SkyParkour stands down" : "the block is NOT working", ongoing ? "; a parkour move was running" : "");
}

}  // namespace parkourcompat
