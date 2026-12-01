// OoT's tools in Skyrim, starting with the bow (user, 2026-11-25: use the tools "as fast and as easily as i can in
// OOT", but "bows would have to be excluded since i would like link to be able to use skyrim bows he finds").
// Included by plugin.cpp after item_menu.inl, inside the anonymous namespace.
//
// The bow: with OoT's bow (or a magic arrow) on RT, RT while following draws a Skyrim bow and fires a Skyrim arrow,
// the way OoT's own bow goes (measured 2026-11-25 through the pipe: OoT draws while RT is held and fires ~0.07 s after
// it is let go, at the earliest ~0.5 s after the press). The Skyrim bow is the one already in Link's hands, else the
// last bow the player used, else the strongest one in the inventory; it is equipped for the shot and the melee
// weapon / shield / spells come back on OoT's sword button, when follow mode stops, or after BowRestoreSeconds without
// a shot. Arrows are Skyrim's (the equipped ones if they fit the bow, else the strongest that do); the reader keeps
// OoT's own arrow count from dropping while following (ItemWatch, docs/ITEMS.md).

namespace itemtools {

// ---- input (InputSink thread) ----
std::atomic<bool> rtHeld{false};
std::atomic<int> rtPresses{0};

void OnTrigger(float value) {
    const bool held = value > 0.25f;
    if (held && !rtHeld.exchange(true)) {
        ++rtPresses;
    } else if (!held) {
        rtHeld = false;
    }
}

// ---- main thread ----
enum class Phase { kIdle, kArming, kDrawing, kReleasing };
const char* PhaseName(Phase p) {
    switch (p) {
        case Phase::kArming: return "arming";
        case Phase::kDrawing: return "drawing";
        case Phase::kReleasing: return "releasing";
        default: return "idle";
    }
}

struct Saved {
    RE::TESForm* right = nullptr;
    RE::TESForm* left = nullptr;
    RE::ExtraDataList* rightX = nullptr;
    RE::ExtraDataList* leftX = nullptr;
    RE::TESAmmo* ammo = nullptr;
};

Phase g_phase = Phase::kIdle;
Saved g_saved;
bool g_bowOurs = false;          // we equipped the bow (g_saved holds what to give back)
bool g_wantShot = false;         // an RT press waits for the bow
bool g_drawnSeen = false;
RE::FormID g_preferredBow = 0;   // the last bow the player had in hand themselves
Clock::time_point g_phaseAt{}, g_lastShot{}, g_restoredAt{}, g_tryFrom{};
long long g_drawStartNs = 0;
// Link's model holds the bow while OoT Link aims (user, 2026-11-26: "link never holds up the bow in his hand" - the
// gear only drew melee weapons): the Skyrim bow in hand or the one Arm would pick, shown even without arrows.
RE::TESObjectWEAP* g_showBow = nullptr;
Clock::time_point g_showUntil{};
// User, 2026-11-26: "it doesnt stay in hand like hammer". OoT Link keeps the bow out after a shot until he puts it away:
// from the RT press until the sword button, A standing still, another RT item, OoT's sword grip, or BowRestoreSeconds
// without a shot. Skyrim keeps the bow equipped meanwhile (the next shot needs no re-equip).
bool g_bowOut = false;
long long g_bowSinceNs = 0;        // the RT press that took it out (a sword press after this puts it away)
Clock::time_point g_bowLastUse{};
std::atomic<int> g_aPresses{0};    // the pad's A: OoT puts a held item away with it
void OnPadA() { ++g_aPresses; }

// The pad's A read straight from XInput (any pad; works whichever window has focus, as OoT gets the pad). xinput1_4
// is loaded on first use, so the plugin does not link it.
bool PollPadA() {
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
        if (get(i, &pad) == 0 && (pad.buttons & 0x1000)) down = true;  // XINPUT_GAMEPAD_A
    }
    const bool pressed = down && !wasDown;
    wasDown = down;
    return pressed;
}

bool BowBusy() { return g_phase != Phase::kIdle || g_bowOurs; }
bool BlocksSwing() { return BowBusy() || Clock::now() - g_restoredAt < std::chrono::milliseconds(600); }

void Notice(const char* text) {
    static Clock::time_point last{};
    static std::string lastText;
    const auto now = Clock::now();
    if (text == lastText && now - last < std::chrono::seconds(5)) return;
    last = now;
    lastText = text;
    RE::SendHUDMessage::ShowHUDMessage(text, nullptr, false);
}

RE::TESObjectWEAP* AsBow(RE::TESForm* f) {
    auto* w = f ? f->As<RE::TESObjectWEAP>() : nullptr;
    return w && (w->IsBow() || w->IsCrossbow()) ? w : nullptr;
}

// The worn instance's extra data (tempering, enchantment, name), so the same item comes back.
RE::ExtraDataList* WornExtra(RE::PlayerCharacter* player, bool left) {
    auto* entry = player->GetEquippedEntryData(left);
    if (!entry || !entry->extraLists) return nullptr;
    for (auto* x : *entry->extraLists) {
        if (x && (left ? x->HasType(RE::ExtraDataType::kWornLeft) : x->HasType(RE::ExtraDataType::kWorn))) return x;
    }
    return nullptr;
}

// Still in the inventory (and that extra list still belongs to it)? Returns the count; fixes x to nullptr if stale.
int Owned(RE::PlayerCharacter* player, RE::TESForm* form, RE::ExtraDataList*& x) {
    auto* obj = form ? form->As<RE::TESBoundObject>() : nullptr;
    if (!obj) return 0;
    auto inv = player->GetInventory([obj](RE::TESBoundObject& o) { return &o == obj; });
    auto it = inv.find(obj);
    if (it == inv.end() || it->second.first <= 0) {
        x = nullptr;
        return 0;
    }
    bool found = false;
    if (x && it->second.second && it->second.second->extraLists) {
        for (auto* l : *it->second.second->extraLists) found = found || l == x;
    }
    if (!found) x = nullptr;
    return it->second.first;
}

RE::TESObjectWEAP* PickBow(RE::PlayerCharacter* player) {
    auto inv = player->GetInventory([](RE::TESBoundObject& o) { return o.IsWeapon(); });
    RE::TESObjectWEAP* best = nullptr;
    float bestDamage = -1.0f;
    for (auto& [obj, data] : inv) {
        auto* w = AsBow(obj);
        if (!w || data.first <= 0) continue;
        if (w->GetFormID() == g_preferredBow) return w;
        const float d = static_cast<float>(w->GetAttackDamage());
        if (d > bestDamage) {
            bestDamage = d;
            best = w;
        }
    }
    return best;
}

// For Link's gear (plugin.cpp UpdateLinkGear): the bow in his hand while OoT Link aims, else nullptr.
RE::TESObjectWEAP* BowToShow() { return g_bowOut || Clock::now() < g_showUntil ? g_showBow : nullptr; }
// The melee weapon the bow replaced in Skyrim's hands (his sword stays on his back meanwhile), or nullptr.
RE::TESObjectWEAP* SavedMelee() {
    return g_bowOurs && g_saved.right ? g_saved.right->As<RE::TESObjectWEAP>() : nullptr;
}

bool Fits(RE::TESAmmo* ammo, RE::TESObjectWEAP* bow) {
    return ammo && (ammo->IsBolt() == bow->IsCrossbow());
}

// Arrows for this bow: the equipped ones if they fit and are there, else the strongest that fit. nullptr = none.
RE::TESAmmo* PickAmmo(RE::PlayerCharacter* player, RE::TESObjectWEAP* bow, bool& alreadyOn) {
    auto inv = player->GetInventory([](RE::TESBoundObject& o) { return o.IsAmmo(); });
    auto* cur = player->GetCurrentAmmo();
    alreadyOn = false;
    if (Fits(cur, bow)) {
        auto it = inv.find(cur);
        if (it != inv.end() && it->second.first > 0) {
            alreadyOn = true;
            return cur;
        }
    }
    RE::TESAmmo* best = nullptr;
    float bestDamage = -1.0f;
    for (auto& [obj, data] : inv) {
        auto* a = obj->As<RE::TESAmmo>();
        if (!a || data.first <= 0 || !Fits(a, bow)) continue;
        if (a->GetRuntimeData().data.flags.any(RE::AMMO_DATA::Flag::kNonPlayable)) continue;
        const float d = a->GetRuntimeData().data.damage;
        if (d > bestDamage) {
            bestDamage = d;
            best = a;
        }
    }
    return best;
}

int InvCount(RE::PlayerCharacter* player, RE::TESBoundObject* obj) {
    auto inv = player->GetInventory([obj](RE::TESBoundObject& o) { return &o == obj; });
    auto it = inv.find(obj);
    return it == inv.end() ? 0 : it->second.first;
}

const RE::BGSEquipSlot* HandSlot(bool left) {
    // Skyrim.esm EQUP LeftHand / RightHand (by form ID: windows.h turns BGSDefaultObjectManager::GetObject into GetObjectW)
    return RE::TESForm::LookupByID<RE::BGSEquipSlot>(left ? 0x13F43 : 0x13F42);
}

void EquipHand(RE::PlayerCharacter* player, RE::TESForm* form, RE::ExtraDataList* x, bool left) {
    auto* em = RE::ActorEquipManager::GetSingleton();
    if (!em || !form) return;
    if (auto* spell = form->As<RE::SpellItem>()) {
        em->EquipSpell(player, spell, HandSlot(left));
        return;
    }
    auto* obj = form->As<RE::TESBoundObject>();
    if (!obj || Owned(player, form, x) <= 0) {
        spdlog::info("bow: {} is gone from the inventory; not put back", form->GetName());
        return;
    }
    const RE::BGSEquipSlot* slot = nullptr;
    if (form->IsWeapon()) slot = HandSlot(left);  // a shield (armor) goes to its own slot
    em->EquipObject(player, obj, x, 1, slot, false, false, true, true);
}

// Give back what the bow replaced.
void Restore(RE::PlayerCharacter* player, const char* why) {
    if (!g_bowOurs) return;
    g_bowOurs = false;
    g_phase = Phase::kIdle;
    g_wantShot = false;
    g_restoredAt = Clock::now();
    auto* em = RE::ActorEquipManager::GetSingleton();
    if (!player || !em) return;
    auto* bow = AsBow(player->GetEquippedObject(false));
    if (g_saved.right) {
        EquipHand(player, g_saved.right, g_saved.rightX, false);
    } else if (bow) {
        em->UnequipObject(player, bow, nullptr, 1, nullptr, false, false, true, true);
    }
    if (g_saved.left && g_saved.left != g_saved.right) {
        EquipHand(player, g_saved.left, g_saved.leftX, true);
    }
    if (g_saved.ammo && g_saved.ammo != player->GetCurrentAmmo()) {
        RE::ExtraDataList* none = nullptr;
        if (const int n = Owned(player, g_saved.ammo, none); n > 0) {
            em->EquipObject(player, g_saved.ammo, nullptr, static_cast<std::uint32_t>(n), nullptr, false, false, false, true);
        }
    }
    spdlog::info("bow: {} -> back to {}{}{}", why, g_saved.right ? g_saved.right->GetName() : "empty hands",
                 g_saved.left && g_saved.left != g_saved.right ? " + " : "",
                 g_saved.left && g_saved.left != g_saved.right ? g_saved.left->GetName() : "");
    g_saved = {};
}

void CancelPendingShot(const char* why);  // below, with the shot's state

void PutBowAway(RE::PlayerCharacter* player, const char* why) {
    // put away while drawn (user, 2026-11-28: "holstering bow when drawn still fires the arrow"): A put the bow away
    // but RT was still held, so letting RT go afterwards started the shot (g_rtDownAt survived). The draw ends here.
    CancelPendingShot(why);
    const bool was = g_bowOut || g_bowOurs;
    g_bowOut = false;
    g_showUntil = {};
    if (g_bowOurs) {
        Restore(player, why);
    } else if (was) {
        spdlog::info("bow: put away ({})", why);
    }
}

// RT pressed: get a bow and arrows in hand. False (with a notice) if there is none.
bool Arm(RE::PlayerCharacter* player) {
    auto* em = RE::ActorEquipManager::GetSingleton();
    if (!em) return false;
    auto* inHand = AsBow(player->GetEquippedObject(false));
    auto* bow = inHand ? inHand : PickBow(player);
    if (!bow) {
        Notice("Link has no Skyrim bow");
        spdlog::info("bow: RT with OoT's bow, but no Skyrim bow in the inventory");
        return false;
    }
    bool ammoOn = false;
    auto* ammo = PickAmmo(player, bow, ammoOn);
    if (!ammo) {
        Notice(bow->IsCrossbow() ? "Link has no bolts" : "Link has no arrows");
        std::string carried;
        auto inv = player->GetInventory([](RE::TESBoundObject& o) { return o.IsAmmo(); });
        for (auto& [obj, data] : inv) {
            auto* a = obj->As<RE::TESAmmo>();
            const bool np = a && a->GetRuntimeData().data.flags.any(RE::AMMO_DATA::Flag::kNonPlayable);
            carried += std::format("{}{} x{} ({}{})", carried.empty() ? "" : ", ", obj->GetName(), data.first,
                                   a && a->IsBolt() ? "bolts" : "arrows", np ? ", non-playable" : "");
        }
        spdlog::info("bow: no {} for {}; ammo carried: {}", bow->IsCrossbow() ? "bolts" : "arrows", bow->GetName(),
                     carried.empty() ? "none" : carried);
        return false;
    }
    if (!inHand) {
        if (!g_bowOurs) {
            g_saved.right = player->GetEquippedObject(false);
            g_saved.left = player->GetEquippedObject(true);
            g_saved.rightX = WornExtra(player, false);
            g_saved.leftX = WornExtra(player, true);
            g_saved.ammo = player->GetCurrentAmmo();
            g_bowOurs = true;
        }
        em->EquipObject(player, bow, nullptr, 1, nullptr, false, false, true, true);
        spdlog::info("bow: {} equipped for OoT's bow (was {})", bow->GetName(),
                     g_saved.right ? g_saved.right->GetName() : "empty hands");
    }
    if (!ammoOn) {
        em->EquipObject(player, ammo, nullptr, static_cast<std::uint32_t>(std::max(1, InvCount(player, ammo))), nullptr,
                        false, false, false, true);
        spdlog::info("bow: {} equipped", ammo->GetName());
    }
    return true;
}

}  // namespace itemtools
namespace aimcam {  // src/aim_camera.inl: OoT's first-person aim camera in Skyrim
bool Aiming();
bool CameraRay(RE::NiPoint3& origin, RE::NiPoint3& dir);

}
namespace itemtools {
bool g_boomOut = false;  // the boomerang is in Link's hand (taken out by RT; thrown at once)

// The Z-target every aimed tool goes for (user, 2026-11-29: "make sure all project based oot tools are tracking whats
// locked on with the ztargetting ... i feel like bows arent locking on"). As in OoT, a lock beats free aim: the bow,
// slingshot, boomerang, hookshot/longshot and the magic arrows all go at it, ahead of the aim view's ray (that view
// stays shut while locked - aim_camera.inl - but its last ray is kept 0.3 s, and OoT's own close camera may still be up).
RE::Actor* LockedOn() {
    if (!g_lock.active || g_lock.talk) return nullptr;  // a talk focus isn't something to shoot at
    auto ptr = g_lock.target.get();
    RE::Actor* a = ptr.get();
    return a && !a->IsDead() && !a->IsDisabled() && a->Is3DLoaded() ? a : nullptr;
}
RE::NiPoint3 AimDirection(RE::PlayerCharacter* player, const RE::NiPoint3& origin);  // child tools, below

// ---- the other tools (user, 2026-11-26: "get the other adult link gear running in game? like the hammer, bombs,
// bombchus ect." - bottles not yet). OoT does its own part in OoT; this is the Skyrim part, from OoT's RT item and
// Skyrim's view of the RT trigger. Damage and stagger only touch hostile actors (as OoTSwordHit: no crimes); the
// explosions are vanilla effects placed for the look. Timings follow OoT by settings ([Tools] in the INI), unmeasured.
struct ToolSettings {
    bool on = true;
    float hammerDelayMs = 400.0f, hammerRadius = 200.0f, hammerMult = 2.0f;
    float hammerHoldSeconds = 20.0f;  // Link keeps the hammer out this long after its last swing (if nothing else ends it)
    float bombFuseMs = 3500.0f, bombThrow = 350.0f, bombRadius = 260.0f, bombDamage = 40.0f;
    float bombThrowDelayMs = 150.0f, bombThrowUp = 300.0f;  // throw animation to release; upward speed (u/s) of the arc
    float chuSpeed = 300.0f, chuFuseMs = 4000.0f, chuDropDelayMs = 300.0f;
    float hookshotRange = 850.0f, longshotRange = 1700.0f, chainSpeed = 2400.0f, pullSpeed = 1000.0f;
    // the hookshot's wall lift: only when the claw bites within wallLift units under the top (aimed at the top; 0 off)
    float wallLift = 200.0f, wallLiftSpeed = 800.0f;
    float dinDelayMs = 900.0f, dinRadius = 600.0f, dinDamage = 50.0f;
    float nayruDelayMs = 1200.0f;
    float nutDelayMs = 400.0f, nutRadius = 500.0f;
    // where the nut bursts, from Link (user, 2026-12-01: "deku nut effect appears too far away from link" - was 200 / 60)
    float nutDistance = 60.0f, nutHeight = 30.0f;
    bool magicArrows = true;
} g_tools;

void LoadToolSettings() {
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
            auto num = [&](const char* k, float& out, float lo, float hi) {
                if (key == k) out = std::clamp(std::stof(value), lo, hi);
            };
            if (key == "OoTTools") g_tools.on = std::stoi(value) != 0;
            if (key == "MagicArrows") g_tools.magicArrows = std::stoi(value) != 0;
            num("HammerDelayMs", g_tools.hammerDelayMs, 0, 2000);
            num("HammerRadius", g_tools.hammerRadius, 50, 1000);
            num("HammerDamageMult", g_tools.hammerMult, 0, 10);
            num("HammerHoldSeconds", g_tools.hammerHoldSeconds, 1, 600);
            num("BombThrowDelayMs", g_tools.bombThrowDelayMs, 0, 1000);
            num("BombThrowUp", g_tools.bombThrowUp, 0, 1500);
            num("BombchuDropDelayMs", g_tools.chuDropDelayMs, 0, 1500);
            num("BombFuseMs", g_tools.bombFuseMs, 500, 10000);
            num("BombThrow", g_tools.bombThrow, 0, 1500);
            num("BombRadius", g_tools.bombRadius, 50, 1000);
            num("BombDamage", g_tools.bombDamage, 0, 1000);
            num("BombchuSpeed", g_tools.chuSpeed, 50, 1500);
            num("BombchuFuseMs", g_tools.chuFuseMs, 500, 15000);
            num("HookshotRange", g_tools.hookshotRange, 100, 5000);
            num("LongshotRange", g_tools.longshotRange, 100, 8000);
            num("HookshotPullSpeed", g_tools.pullSpeed, 200, 5000);
            num("HookshotWallLift", g_tools.wallLift, 0, 10000);
            num("HookshotWallLiftSpeed", g_tools.wallLiftSpeed, 100, 5000);
            num("DinsFireDelayMs", g_tools.dinDelayMs, 0, 3000);
            num("DinsFireRadius", g_tools.dinRadius, 100, 2000);
            num("DinsFireDamage", g_tools.dinDamage, 0, 1000);
            num("NayrusLoveDelayMs", g_tools.nayruDelayMs, 0, 3000);
            num("DekuNutDelayMs", g_tools.nutDelayMs, 0, 2000);
            num("DekuNutRadius", g_tools.nutRadius, 50, 2000);
            num("DekuNutDistance", g_tools.nutDistance, 0, 500);
            num("DekuNutHeight", g_tools.nutHeight, 0, 200);
        } catch (...) {
        }
    }
    spdlog::info("tools: OoTTools={} hammer {:.0f} ms r {:.0f} x{:.1f}, bomb fuse {:.0f} ms throw {:.0f} r {:.0f} dmg {:.0f}, "
                 "chu {:.0f} u/s {:.0f} ms, hookshot {:.0f} / longshot {:.0f} pull {:.0f} u/s lift {:.0f} u at {:.0f} u/s, din {:.0f} ms r {:.0f} dmg {:.0f}, "
                 "nayru {:.0f} ms, nut {:.0f} ms r {:.0f}, magic arrows {}",
                 g_tools.on, g_tools.hammerDelayMs, g_tools.hammerRadius, g_tools.hammerMult, g_tools.bombFuseMs,
                 g_tools.bombThrow, g_tools.bombRadius, g_tools.bombDamage, g_tools.chuSpeed, g_tools.chuFuseMs,
                 g_tools.hookshotRange, g_tools.longshotRange, g_tools.pullSpeed, g_tools.wallLift,
                 g_tools.wallLiftSpeed, g_tools.dinDelayMs, g_tools.dinRadius,
                 g_tools.dinDamage, g_tools.nayruDelayMs, g_tools.nutDelayMs, g_tools.nutRadius, g_tools.magicArrows);
}

// Skyrim.esm / Dawnguard.esm forms (EDIDs from the plugins, 2026-11-26)
constexpr RE::FormID kExplFireball = 0x12EB5;   // Fireball01ImpactExplosion: the fireball's boom, 2 damage
// User, 2026-11-26: "the debris from the hammer strike is way to big and way too much" (FXDragonDustExplosion 0xD5100,
// r 500, force 25). FXdustDropSmExplosion: Effects\FXdustBurstSm.nif, no damage, no force.
constexpr RE::FormID kExplDust = 0x1A13C;
// User, 2026-11-26: "hammer has no visual effects at all when swung" - the small burst alone was hard to see. Also the
// medium burst and FXdartDustExplosion (Effects\FXdustBurstMed.nif with an impact sound, no damage, no force).
constexpr RE::FormID kExplDustMedSound = 0x33242;
constexpr RE::FormID kExplFireStorm = 0x8196B;  // FireStormExplosion: Fire Storm's ring, 1 damage
constexpr RE::FormID kExplFlash = 0x10A292;     // MG07LightBeamImpactExplosion: a bright flash, no damage
// User, 2026-11-26: "bomb explosion seems underwhelming" (it was Fireball01ImpactExplosion). TrapExplosiveGasExplosion01:
// Effects\FXGasTrapBlast.nif, the gas trap's big fire burst (r 500, force 240, 5 damage), plus a dust cloud.
constexpr RE::FormID kExplBombBlast = 0xFE687;
constexpr RE::FormID kExplDustMed = 0x1A13B;    // FXdustDropMedExplosion: Effects\FXdustBurstMed.nif, no damage
constexpr RE::FormID kSpellDragonhide = 0xCDB70, kSpellFirebolt = 0x12FD0, kSpellIceSpike = 0x2B96C,
                     kSpellLightning = 0x2DD29;
constexpr RE::FormID kSunFireLocal = 0x3F52;    // Dawnguard.esm DLC1SunFire
constexpr RE::FormID kWeapDwarvenWarhammer = 0x1399A;  // Link's Megaton Hammer stand-in (golden head)

// The melee hit Link's equipped (or saved) weapon makes, as OoTSwordHit counts it.
float MeleeDamage(RE::PlayerCharacter* player) {
    auto* avo = player->AsActorValueOwner();
    RE::TESForm* form = player->GetEquippedObject(false);
    if (AsBow(form)) form = g_saved.right;
    if (auto* weap = form ? form->As<RE::TESObjectWEAP>() : nullptr) {
        const bool twoHanded = weap->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandSword ||
                               weap->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe;
        const float skill =
            avo ? avo->GetActorValue(twoHanded ? RE::ActorValue::kTwoHanded : RE::ActorValue::kOneHanded) : 15.0f;
        return std::max(1.0f, static_cast<float>(weap->GetAttackDamage())) * (1.0f + skill / 200.0f);
    }
    return avo ? std::max(4.0f, avo->GetActorValue(RE::ActorValue::kUnarmedDamage)) : 4.0f;
}

// Damage (falling to half at the edge) and a stagger to the hostile actors within radius of centre.
int AreaHit(RE::PlayerCharacter* player, const RE::NiPoint3& centre, float radius, float damage, float stagger,
            const char* what) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return 0;
    int hits = 0;
    std::string names;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* actor = ptr.get();
        if (!actor || actor == player || actor->IsDead() || actor->IsDisabled() || !actor->Is3DLoaded()) continue;
        if (actor->IsPlayerTeammate() || !actor->IsHostileToActor(player)) continue;
        const auto ap = actor->GetPosition();
        const float d = std::hypot(ap.x - centre.x, ap.y - centre.y);
        if (d > radius || std::abs(ap.z - centre.z) > std::max(160.0f, radius * 0.6f)) continue;
        if (damage > 0.0f) actor->DoDamage(damage * (1.0f - 0.5f * d / radius), player, false);
        if (stagger > 0.0f) {
            actor->SetGraphVariableFloat("staggerMagnitude", stagger);
            actor->NotifyAnimationGraph("staggerStart");
        }
        ++hits;
        if (names.size() < 120) names += std::format("{}{} ({:.0f} u)", names.empty() ? "" : ", ", actor->GetName(), d);
    }
    spdlog::info("tools: {} at ({:.0f}, {:.0f}, {:.0f}) r {:.0f} -> {} hit for up to {:.1f}{}{}", what, centre.x, centre.y,
                 centre.z, radius, hits, damage, hits ? ": " : "", names);
    return hits;
}

void SpawnExplosion(RE::PlayerCharacter* player, RE::FormID id, const RE::NiPoint3& pos) {
    auto* expl = RE::TESForm::LookupByID<RE::BGSExplosion>(id);
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!expl || !dh || !player->GetParentCell()) return;
    const auto h = dh->CreateReferenceAtLocation(expl, pos, RE::NiPoint3{}, player->GetParentCell(), player->GetWorldspace(),
                                                 nullptr, nullptr, RE::ObjectRefHandle(), false, true);
    if (auto ref = h.get()) {
        if (auto* e = ref->AsExplosion()) e->GetExplosionRuntimeData().actorOwner = player->GetHandle();
    }
}

void CastOnSelf(RE::PlayerCharacter* player, RE::SpellItem* spell, RE::TESObjectREFR* target, const char* what) {
    auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
    if (!spell || !caster) {
        spdlog::info("tools: {}: no spell or caster", what);
        return;
    }
    caster->CastSpellImmediate(spell, false, target, 1.0f, false, 0.0f, player);
    spdlog::info("tools: {} -> {}", what, spell->GetName());
}

// The ground under (x, y) near z (Skyrim collision, actors ignored); z itself when nothing is found.
float GroundZ(RE::PlayerCharacter* player, float x, float y, float z) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return z;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float top = z + 150.0f, bottom = z - 600.0f;
    const float f = CastIgnoringActors(world, filter, {x, y, top}, {x, y, bottom});
    return f <= 1.0f ? top + (bottom - top) * f : z;
}

// The same, but `none` when there is no ground within 2000 units below (2026-11-29: "bombs have no sense of edges
// either, when i try to throw them over a bridge for example they just float in the air" - GroundZ answers "no ground"
// with the height asked about, so a bomb thrown past an edge landed on thin air at its own height).
float GroundZOr(RE::PlayerCharacter* player, float x, float y, float z, float none) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return none;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float top = z + 150.0f, bottom = z - 2000.0f;
    const float f = CastIgnoringActors(world, filter, {x, y, top}, {x, y, bottom});
    return f <= 1.0f ? top + (bottom - top) * f : none;
}

// First solid thing on a ray (fraction 0..1, 2 = none); actors are passed (checked separately).
float RayHit(RE::PlayerCharacter* player, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return 2.0f;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    return CastIgnoringActors(world, filter, from, to);
}

RE::NiPoint3 Forward(RE::PlayerCharacter* player) {
    const float h = player->GetAngleZ();
    return {std::sin(h), std::cos(h), 0.0f};
}

int SlotCount(const ootbridge::ItemsBlock& snap, std::string_view value) {
    for (std::uint32_t i = 0; i < snap.slotCount && i < ootbridge::kMaxItemSlots; ++i) {
        if (value == snap.slots[i].value) return snap.slots[i].owned ? snap.slots[i].count : 0;
    }
    return -1;  // not in the grid: unknown
}

// A bomb or bombchu: lit in Link's hands (OoT lights both as they come out), released on the next RT press after the
// throw/set-down animation (releaseAt), then flying (bomb: an arc with bounces) or running (bombchu).
struct BombState {
    int id = 0;
    bool chu = false, thrown = false;
    Clock::time_point lit{}, releaseAt{};
    RE::NiPoint3 pos{}, dir{}, vel{};
    float flashPhase = 0.0f;
    float chuBlink = 0.0f;  // a bombchu's blink, 0..1 (OoT's EnBomChu_Draw; item_models.inl reddens it by this)
    bool flash = false;  // the red flash is on (item_models.inl draws the red copy)
    bool place = false;  // set down at Link's feet (A standing still) instead of thrown
};
std::vector<BombState> g_bombs;
std::vector<BombState>& ChildBombs() { return g_bombs; }
int g_nextBombId = 1;
Clock::time_point g_toolBusyUntil{};  // OoT's attack watch reads tool animations (lifting, throwing) as sword swings
RE::NiPoint3 g_lastPlayerPos{}, g_playerVel{};
bool g_lastPlayerPosValid = false;
struct Scheduled {
    Clock::time_point at{};
    int kind = 0;  // 1 hammer, 2 din's fire, 3 nayru's love, 4 deku nut
};
std::vector<Scheduled> g_scheduled;
// OoT's magic (lock-on session's oot_magic.inl, 2026-11-28): costs from the one magic meter, Nayru's Love, Farore's
// Wind. Set at runtime from oot_magic.inl (included after this file); unset = the old free casts.
struct MagicHooks {
    std::function<bool(std::string_view rtItem)> trySpend;  // pays the spell's / magic arrow's cost, or refuses
    std::function<void(RE::PlayerCharacter*)> nayru;         // Nayru's Love takes effect
    std::function<void(RE::PlayerCharacter*)> farore;        // RT with Farore's Wind
    std::function<float(RE::PlayerCharacter*)> dinScale;     // Din's Fire damage multiplier (Destruction skill)
};
MagicHooks g_magic;
// The Megaton Hammer: out from its first RT press until Link puts it away (user, 2026-11-26: "link also doesnt hold
// the hammer after the intial swing like he does in oot"). While it is out, OoT's swings (RT or the sword button) are
// hammer swings, and each lands when OoT's attack hitbox goes live (OnOoTHitbox); a timer stands in when it never does.
bool g_hammerHeld = false;
Clock::time_point g_hammerLastUse{}, g_lastHammer{}, g_hammerFallbackAt{}, g_lastHammerImpact{};
int g_ootSword = -1;
Clock::time_point g_rtDownAt{};

// The hookshot's pull (user, 2026-11-26: "the pull effect and animation dont feel at all like oot"): Link flies
// straight at the claw at a constant speed, held in the remake's Pose_Hook (item_models.inl PoseOverlay), facing it.
// Hooked high on a wall he then climbs onto the top if there is one within reach, else drops to the ground below.
struct Pull {
    bool active = false;
    // 0 pulled to the claw, 1 climbing onto the ledge above it, 2 dropping to the ground, 3 reeled up the wall,
    // 4 pulled up over the wall's lip onto the top (Hook_Move_Cliff_Ed_U90)
    int stage = 0;
    float pitch = 0.0f;  // the pull's slope (radians, up +): which Hook_Move angle flies him in
    RE::NiPoint3 from{}, to{}, hook{}, dir{};
    Clock::time_point start{};
    float delay = 0.0f, dur = 0.0f, heading = 0.0f;
    bool high = false;     // hooked above Link's reach from the ground: hanging below the claw when he gets there
    bool surface = false;  // the claw bit the world (not a big actor): a wall it can lift Link up
    bool fcWait = false;   // stage 2 handed to FreeClimb (freeclimb_compat.inl HookCatch): follow is paused meanwhile
    // stage 3: Link's feet up the face (path, pathLen long), the claw hopping from clawFrom to the lip (edge), then the
    // climb onto the top at climbTo
    std::vector<RE::NiPoint3> path;
    float pathLen = 0.0f;
    RE::NiPoint3 clawFrom{}, edge{}, climbTo{};
    // stage 0: where Link was last placed clear of the world (PullBlocked checks each step from here)
    RE::NiPoint3 last{};
    bool lastSet = false;
} g_pull;
// The remake's hookshot clips on Link through the pull (user, 2026-11-28: "port over the animation link does when hes
// being pulled by the hookshot"). The remake has no clip named for the pull; its hookshot set has Wall_Hit_Hook
// (braced against the wall, hookshot arm up, then dropping to his feet) and Cliff_Climb_Ed_Hook (up over a ledge,
// hookshot in hand). Flying in: Wall_Hit_Hook frame 0 held; hooked high with nothing above: Wall_Hit_Hook on, hanging
// kPullHang s, then the drop; a ledge above: Cliff_Climb_Ed_Hook's climb; a plain pull: Wall_Hit_Hook's last frames
// as he lands. The tail plays the clip's end after the pull itself is over, fading out.
// 2026-11-29 ("link only ever plays the forward animation when being moved by the hookshot i need link to play a better
// animation when going upward like the one in oot"): the remake's own flight set from Player_Adult_02_H_Animation -
// flying in: Hook_Move, picked by the pull's slope (PullPitch: D90 D45 level U45 U90, the two nearest blended);
// reeled up a wall: Hook_Move_U90 (hookshot arm straight up, body hanging under it); the wall lift's end:
// Hook_Move_Cliff_Ed_U90 (pulled up onto the ledge); a plain pull's landing: Hook_Move_Ed at the same slope.
// Wall_Hit_Hook stays for hanging and dropping, Cliff_Climb_Ed_Hook for the climb onto a ledge just over the claw.
enum PullClip {
    kPullClipNone = 0, kPullClipWallHit = 1, kPullClipClimb = 2, kPullClipMove = 3, kPullClipMoveEd = 4, kPullClipCliffUp = 5
};
constexpr float kPullCliffUpDur = 0.5f;  // Hook_Move_Cliff_Ed_U90's 15 frames at the clip's own speed
constexpr float kPullCliffUpSink = 16.0f;  // that clip ends with his soles 0.23 m over its origin: the origin this far down
constexpr float kPullLiftBody = 71.0f;  // Hook_Move_U90 holds the hookshot 0.70 m up: the body raised to put it at his hands
constexpr float kPullClipFps = 30.0f;
constexpr float kPullHang = 0.6f;  // hanging on the wall (Wall_Hit_Hook's brace, frames 0-20) before the drop
struct PullTail {
    int clip = kPullClipNone;
    Clock::time_point start{};
    float from = 0.0f, end = 0.0f;  // clip seconds
    float pitch = 0.0f;              // kPullClipMoveEd: the slope he flew in at
} g_pullTail;
void StartPullTail(int clip, float fromFrame, float endFrame) {
    g_pullTail.clip = clip;
    g_pullTail.pitch = g_pull.pitch;
    g_pullTail.start = Clock::now();
    g_pullTail.from = fromFrame / kPullClipFps;
    g_pullTail.end = endFrame / kPullClipFps;
}

// The claw and chain in flight (item_models.inl draws them from the muzzle to HookTip).
struct HookFlight {
    int phase = 0;      // 0 none, 1 flying out, 2 hooked (Link is pulled), 3 reeling back
    bool longshot = false;
    int kind = 0;       // what it flies at: 0 nothing, 1 a surface, 2 an actor, 3 a loose item
    RE::NiPoint3 dir{}, hit{};
    float dist = 0.0f, stopDist = 0.0f;
    RE::ActorHandle target;
    RE::ObjectRefHandle item;  // kind 3: grabbed, reeled in with the claw and picked up
    bool carrying = false;
} g_hook;

// ---- the hookshot in combat (user, 2026-11-26: "how about using the hookshot in combat?" - OoT's stun, "stun
// shouldn't work on boss or giant enemies", pull Link to big enemies, grab loot).
// OoT's stun: the enemy freezes (AI off) for kStunSeconds under Skyrim's paralysis glow; small critters (skeevers,
// mudcrabs, chickens: shorter than kSmallHeight) die. Bosses (location ref type Boss) and giant-sized actors (taller
// than kBigHeight: giants, mammoths, dragons) are never stunned: a big one pulls Link to it like a surface. AI is put
// back when the stun ends, when follow stops and before every save or load, so a frozen actor is never saved.
constexpr float kStunSeconds = 2.5f;
constexpr float kSmallHeight = 55.0f, kBigHeight = 220.0f;  // Skyrim units, bound height x scale
constexpr RE::FormID kParalyzeShader = 0x6DE84;             // Skyrim.esm EFSH ParalyzeFxShader
constexpr RE::FormID kLocRefBoss = 0x130F7;                 // Skyrim.esm LCRT Boss

struct Stun {
    RE::ActorHandle actor;
    Clock::time_point until;
    RE::NiPoint3 pos{};  // where the stun caught it: kept there (2026-11-29: "after freezing something with the
                         // boomerang, when going up to hit it the target teleports away" - with its AI off the actor's
                         // reference drifted on with its last movement while its 3D stood still, and a hit showed it
                         // where it really was)
};
std::vector<Stun> g_stuns;

float ActorHeight(RE::Actor* a) {
    const auto mn = a->GetBoundMin(), mx = a->GetBoundMax();
    return (mx.z - mn.z) * a->GetScale();
}
bool IsBoss(RE::Actor* a) {
    auto* x = a->extraList.GetByType<RE::ExtraLocationRefType>();
    return x && x->locRefType && x->locRefType->GetFormID() == kLocRefBoss;
}

void StunActor(RE::Actor* a) {
    const auto until = Clock::now() + std::chrono::milliseconds(static_cast<int>(kStunSeconds * 1000.0f));
    for (auto& st : g_stuns) {
        if (st.actor.get().get() == a) {
            st.until = until;  // stunned again: longer
            return;
        }
    }
    if (!a->IsAIEnabled()) return;  // a script or scene holds it: not ours to touch
    a->StopMoving(1.0f);
    a->EnableAI(false);
    if (auto* fx = RE::TESForm::LookupByID<RE::TESEffectShader>(kParalyzeShader)) a->ApplyEffectShader(fx, kStunSeconds);
    g_stuns.push_back({a->GetHandle(), until, a->GetPosition()});
}

void ReleaseStuns(const char* why) {
    for (auto& st : g_stuns) {
        if (auto a = st.actor.get()) a->EnableAI(true);
    }
    if (!g_stuns.empty()) spdlog::info("tools: hookshot stun ends for {} ({})", g_stuns.size(), why);
    g_stuns.clear();
}

void StunFrame() {
    const auto now = Clock::now();
    for (std::size_t i = 0; i < g_stuns.size();) {
        auto a = g_stuns[i].actor.get();
        if (!a || now >= g_stuns[i].until || a->IsDead()) {
            if (a) a->EnableAI(true);
            g_stuns.erase(g_stuns.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            const RE::NiPoint3 p = a->GetPosition(), at = g_stuns[i].pos;
            if ((p - at).Length() > 2.0f) a->SetPosition(at, true);  // frozen means staying put
            ++i;
        }
    }
}

// A loose item the claw can grab (OoT grabs rupees and hearts): an unowned item lying in the world.
bool Grabbable(RE::TESObjectREFR* r) {
    if (!r || r->IsDisabled() || r->IsMarkedForDeletion() || !r->Is3DLoaded() || r->IsCrimeToActivate()) return false;
    auto* base = r->GetBaseObject();
    if (!base) return false;
    switch (base->GetFormType()) {
        case RE::FormType::Weapon:
        case RE::FormType::Armor:
        case RE::FormType::Ammo:
        case RE::FormType::Misc:
        case RE::FormType::AlchemyItem:
        case RE::FormType::Ingredient:
        case RE::FormType::Book:
        case RE::FormType::KeyMaster:
        case RE::FormType::SoulGem:
        case RE::FormType::Scroll:
            return true;
        default:
            return false;
    }
}

// User, 2026-11-26: "make sure bosses have the ability to block the hookshot". A boss already blocking, or facing Link
// (within 70 degrees) with a weapon or shield in hand and not reeling, blocks kBossBlockChance of the time: it raises
// its guard (blockStart, dropped again after kBossBlockSeconds) and the claw glances off with no damage.
constexpr float kBossBlockChance = 0.6f, kBossBlockSeconds = 0.8f;
struct GuardDown {
    RE::ActorHandle actor;
    Clock::time_point at;
};
std::vector<GuardDown> g_guardsDown;

bool BossBlocks(RE::PlayerCharacter* player, RE::Actor* boss) {
    if (boss->IsBlocking()) {
        boss->NotifyAnimationGraph("blockHitStart");
        return true;
    }
    if (boss->IsStaggering() || boss->IsInKillMove()) return false;
    const bool armed = boss->GetEquippedObject(false) || boss->GetEquippedObject(true);
    if (!armed) return false;
    const auto bp = boss->GetPosition(), pp = player->GetPosition();
    const float toLink = std::atan2(pp.x - bp.x, pp.y - bp.y);
    float diff = std::fmod(std::abs(toLink - boss->GetAngleZ()), 2.0f * ootmap::kPi);
    if (diff > ootmap::kPi) diff = 2.0f * ootmap::kPi - diff;
    if (diff > 70.0f * ootmap::kPi / 180.0f) return false;
    static std::mt19937 rng{std::random_device{}()};
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) >= kBossBlockChance) return false;
    boss->NotifyAnimationGraph("blockStart");
    g_guardsDown.push_back({boss->GetHandle(), Clock::now() + std::chrono::milliseconds(static_cast<int>(kBossBlockSeconds * 1000.0f))});
    return true;
}

void GuardFrame() {
    const auto now = Clock::now();
    for (std::size_t i = 0; i < g_guardsDown.size();) {
        if (now < g_guardsDown[i].at) {
            ++i;
            continue;
        }
        if (auto a = g_guardsDown[i].actor.get()) a->NotifyAnimationGraph("blockStop");
        g_guardsDown.erase(g_guardsDown.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// The remake's own tool models (item_models.inl) are drawn when OoTBridgeItemModels.json loaded; else stand-ins.
bool g_useOotModels = false;
Clock::time_point g_hookShowUntil{};
int g_hookKind = 0;  // 1 hookshot, 2 longshot
bool HammerActive() { return g_hammerHeld; }
// The remake's Wait_Hammer hold over Link's arms while the hammer is out and no swing is under way (item_models.inl):
// OoT's own pose is back in plain Wait between swings. 0 during a swing (its hitbox delay + 0.7 s), in over 0.25 s.
float HammerHoldWeight() {
    if (!g_hammerHeld || g_linkChild) return 0.0f;
    const float since = std::chrono::duration<float>(Clock::now() - g_lastHammer).count();
    const float swing = g_tools.hammerDelayMs / 1000.0f + 0.7f;
    return std::clamp((since - swing) / 0.25f, 0.0f, 1.0f);
}
int HookShown() { return Clock::now() < g_hookShowUntil ? g_hookKind : 0; }
// The hookshot / longshot up, its chain out or Link pulled, and 0.8 s after: OoT's sword is not out, whatever its flags
// say (2026-11-29: "when pulling out the hookshot link shakes" - the log had "OoT Link has out his sword -> Skyrim
// weapon drawn" as the longshot came up, Skyrim's draw fighting the aim pose).
bool HookBusy() {
    static Clock::time_point lastBusy{};
    const auto now = Clock::now();
    if (HookShown() != 0 || g_hook.phase != 0 || g_pull.active) lastBusy = now;
    return lastBusy.time_since_epoch().count() != 0 && now - lastBusy < std::chrono::milliseconds(800);
}
bool ChildToolInHand();  // the Deku Stick or slingshot (child tools, below)
bool ToolInHand() { return HammerActive() || HookShown() != 0 || ChildToolInHand(); }
int HookPhase() { return g_hook.phase; }
bool HookLongshot() { return g_hook.longshot; }
// Where the claw is, for a chain from the muzzle (world).
RE::NiPoint3 HookTip(const RE::NiPoint3& muzzle) {
    if (g_hook.phase == 2) return g_hook.hit;
    RE::NiPoint3 dir = g_hook.dir;
    if (g_hook.kind == 2) {
        if (auto t = g_hook.target.get()) {
            auto tp = t->GetPosition();
            tp.z += 80.0f;
            RE::NiPoint3 d = tp - muzzle;
            if (d.Unitize() > 1.0f) dir = d;
        }
    }
    return muzzle + dir * g_hook.dist;
}
// The pull's clip on the model (item_models.inl PoseOverlay): which (PullClip), at clip time t (s), weight w.
int PullAnim(float& t, float& w) {
    const auto now = Clock::now();
    if (g_pull.active) {
        const float s = std::chrono::duration<float>(now - g_pull.start).count() - g_pull.delay;
        w = 1.0f;
        if (g_pull.stage == 3) {  // reeled up the wall: Hook_Move_U90 (PullPitch says straight up)
            t = std::max(0.0f, s);
            return kPullClipMove;
        }
        if (g_pull.stage == 4) {  // over the lip: Hook_Move_Cliff_Ed_U90 through to its last frame
            const float k = std::clamp(s / kPullCliffUpDur, 0.0f, 1.0f);
            t = k * 14.0f / kPullClipFps;
            return kPullClipCliffUp;
        }
        if (g_pull.stage == 0) {  // flying in: Hook_Move at the pull's slope, already up as the claw bites
            w = std::clamp(s / 0.12f + 1.0f, 0.0f, 1.0f);
            t = std::max(0.0f, s);
            return w > 0.0f ? kPullClipMove : kPullClipNone;
        }
        if (g_pull.stage == 1) {  // the climb's rise and step onto the top (frames 7-45) over the climb
            const float k = g_pull.dur > 0.0f ? std::clamp(s / g_pull.dur, 0.0f, 1.0f) : 1.0f;
            t = (7.0f + 38.0f * k) / kPullClipFps;
            return kPullClipClimb;
        }
        if (g_pull.fcWait) {  // waiting on FreeClimb: the brace held; on the wall the Wall_Climb clips take over
            if (freeclimb::Climbing()) return kPullClipNone;
            t = std::clamp(s, 0.0f, kPullHang);
            return kPullClipWallHit;
        }
        t = std::clamp(s, 0.0f, 52.0f / kPullClipFps);  // stage 2: on the wall, then the drop
        return kPullClipWallHit;
    }
    if (g_pullTail.clip == kPullClipNone) return kPullClipNone;
    t = g_pullTail.from + std::chrono::duration<float>(now - g_pullTail.start).count();
    if (t >= g_pullTail.end) {
        g_pullTail.clip = kPullClipNone;
        return kPullClipNone;
    }
    w = std::clamp((g_pullTail.end - t) / 0.2f, 0.0f, 1.0f);
    return g_pullTail.clip;
}
// The slope the flight clip is picked by (radians, up +): straight up while reeled up a wall; the landing keeps the
// slope he flew in at.
float PullPitch() {
    if (g_pull.active) return g_pull.stage == 3 ? 0.5f * ootmap::kPi : g_pull.pitch;
    return g_pullTail.pitch;
}
// How far into the landing tail (0..1), so the flight's raised body settles back onto his feet over it.
float PullTailProgress() {
    if (g_pull.active || g_pullTail.clip == kPullClipNone || g_pullTail.end <= g_pullTail.from) return 0.0f;
    const float t = g_pullTail.from + std::chrono::duration<float>(Clock::now() - g_pullTail.start).count();
    return std::clamp((t - g_pullTail.from) / (g_pullTail.end - g_pullTail.from), 0.0f, 1.0f);
}
RE::TESObjectWEAP* HammerToShow() {
    return HammerActive() && !g_useOotModels ? RE::TESForm::LookupByID<RE::TESObjectWEAP>(kWeapDwarvenWarhammer) : nullptr;
}

// The ground under p (actors ignored), searched far down; p.z when there is none.
float FarGroundZ(RE::PlayerCharacter* player, const RE::NiPoint3& p) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return p.z;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float top = p.z + 20.0f, bottom = p.z - 4000.0f;
    const float f = CastIgnoringActors(world, filter, {p.x, p.y, top}, {p.x, p.y, bottom});
    return f <= 1.0f ? top + (bottom - top) * f : p.z;
}

// The wall lift (user, 2026-11-29: "make it so the hookshot can lift me up vertical surfaces"): when the claw bites an
// upright face, Link is reeled up it to the top and climbs over (Cliff_Climb_Ed_Hook), instead of hanging and dropping.
// The face is walked up from Link's hands in kLiftStep steps, kLiftGap off it (it may lean either way); it ends where a
// level ray at hand height finds no face (or the face steps far back), and a top just beyond is the ledge. An overhang,
// no top within HookshotWallLift units above the claw, or a surface that is not upright (floor, ceiling, gentle slope):
// the plain pull as before (stand at the claw, or hang and drop).
// 2026-12-01 (user: "its always doing it when possible, i just want it to take me all the way up if i aim at the
// top"): HookshotWallLift went 1500 -> 200, so the lift only happens when the claw lands near the top edge; hooked
// lower down a tall face, Link hangs at the claw (FreeClimb's chance) and drops as before.
constexpr float kLiftStep = 40.0f, kLiftGap = 45.0f, kLiftHands = 120.0f, kLiftProbeBack = 100.0f;
constexpr float kLiftClawHop = 0.15f;  // the claw hops up to the lip before the reel starts (s)

// Horizontal distance from p along flat to the first solid thing within reach; negative when there is none.
float WallAhead(RE::PlayerCharacter* player, const RE::NiPoint3& p, const RE::NiPoint3& flat, float reach) {
    const float f = RayHit(player, p, p + flat * reach);
    return f <= 1.0f ? f * reach : -1.0f;
}

bool PlanWallLift(RE::PlayerCharacter* player, const RE::NiPoint3& feet) {
    if (g_tools.wallLift <= 0.0f || !g_pull.surface) return false;
    RE::NiPoint3 flat{g_pull.dir.x, g_pull.dir.y, 0.0f};
    if (flat.Unitize() < 0.2f) return false;  // fired almost straight up or down: no face to climb
    const RE::NiPoint3 up{0.0f, 0.0f, 1.0f}, hook = g_pull.hook;
    // upright at the claw: level rays a little above and below it both meet the face near the claw, at about one depth
    const float reach = kLiftProbeBack + 80.0f;
    const float above = WallAhead(player, hook - flat * kLiftProbeBack + up * 30.0f, flat, reach);
    const float below = WallAhead(player, hook - flat * kLiftProbeBack - up * 30.0f, flat, reach);
    if (above < 0.0f || below < 0.0f || std::abs(above - below) > 45.0f ||
        std::abs(0.5f * (above + below) - kLiftProbeBack) > 50.0f) {
        spdlog::info("tools: hookshot: not an upright face (above {:.0f} below {:.0f}): no wall lift", above, below);
        return false;
    }
    const float maxZ = hook.z + g_tools.wallLift;
    std::vector<RE::NiPoint3> path{feet};
    RE::NiPoint3 hands{feet.x, feet.y, feet.z + kLiftHands};
    for (int i = 0; i < 1000; ++i) {
        RE::NiPoint3 next = hands;
        next.z += kLiftStep;
        if (next.z > maxZ) {
            spdlog::info("tools: hookshot: no top within {:.0f} u above the claw: no wall lift", g_tools.wallLift);
            return false;
        }
        const RE::NiPoint3 from = next - flat * kLiftProbeBack;
        const float d = WallAhead(player, from, flat, kLiftProbeBack + 160.0f);
        if (d < 0.0f || d - kLiftProbeBack > kLiftGap + 80.0f) {
            // the face ends here: the top just beyond the lip
            const RE::NiPoint3 over = hands + flat * (kLiftGap + 45.0f) + up * 200.0f;
            const float topZ = FarGroundZ(player, over);
            if (topZ < hands.z - 80.0f || topZ > over.z - 10.0f) {
                spdlog::info("tools: hookshot: the face ends at {:.0f} with no top to stand on: no wall lift", hands.z);
                return false;
            }
            const RE::NiPoint3 hang{hands.x, hands.y, topZ - kLiftHands};
            if (hang.z > path.back().z) path.push_back(hang);
            g_pull.path = std::move(path);
            g_pull.pathLen = 0.0f;
            for (std::size_t k = 1; k < g_pull.path.size(); ++k) g_pull.pathLen += (g_pull.path[k] - g_pull.path[k - 1]).Length();
            g_pull.clawFrom = hook;
            g_pull.edge = {hands.x + flat.x * kLiftGap, hands.y + flat.y * kLiftGap, topZ};
            g_pull.climbTo = {over.x, over.y, topZ};
            return true;
        }
        // follow the face, kLiftGap off it
        RE::NiPoint3 nextHands = from + flat * (d - kLiftGap);
        nextHands.z = next.z;
        RE::NiPoint3 shift = nextHands - hands;
        shift.z = 0.0f;
        if (-shift.Dot(flat) > kLiftStep * 1.5f) {
            spdlog::info("tools: hookshot: the face juts out at {:.0f} (an overhang): no wall lift", next.z);
            return false;
        }
        if (RayHit(player, hands, nextHands + up * 30.0f) <= 1.0f) {  // something over Link's head on the way up
            spdlog::info("tools: hookshot: blocked overhead at {:.0f}: no wall lift", next.z);
            return false;
        }
        hands = nextHands;
        path.push_back({hands.x, hands.y, hands.z - kLiftHands});
    }
    return false;
}

// Where Link's feet are after s units along the wall lift's path.
RE::NiPoint3 LiftPathAt(float s) {
    const auto& p = g_pull.path;
    for (std::size_t k = 1; k < p.size(); ++k) {
        const RE::NiPoint3 seg = p[k] - p[k - 1];
        const float len = seg.Length();
        if (s <= len && len > 0.0f) return p[k - 1] + seg * (s / len);
        s -= len;
    }
    return p.empty() ? RE::NiPoint3{} : p.back();
}

// The pull meeting the world on its way (2026-11-29: "hookshot can pull link though ground and certain objects add a
// feature that stops the hookshot pull if link collides with anything"). Each step of the flight, from where he was
// placed last to where the pull puts him now: level rays at his knees, waist and head (kPullBodyH, feet up), reaching
// kPullBodyR ahead for his body. The ground first lifts him over a bump up to kPullStepUp tall (he slides along it, as
// the follow does); anything else in the way stops him where he was. The last kPullFreeEnd units before the claw are
// not checked (the face the claw is in).
constexpr float kPullBodyH[] = {35.0f, 80.0f, 125.0f};
constexpr float kPullBodyR = 22.0f, kPullStepUp = 35.0f, kPullFreeEnd = 60.0f;

// The ground right under p, lifted to at most kPullStepUp above it: p with that height (p itself: no bump).
RE::NiPoint3 PullOverGround(RE::PlayerCharacter* player, RE::NiPoint3 p) {
    const RE::NiPoint3 top{p.x, p.y, p.z + kPullStepUp}, bottom{p.x, p.y, p.z - 2.0f};
    const float f = RayHit(player, top, bottom);
    if (f <= 1.0f) p.z = top.z + (bottom.z - top.z) * f;
    return p;
}

// Something solid between Link at a and at b (actors pass)? what: the height it was met at.
bool PullBlocked(RE::PlayerCharacter* player, const RE::NiPoint3& a, const RE::NiPoint3& b, float& what) {
    RE::NiPoint3 d = b - a;
    const float len = d.Unitize();
    if (len < 0.5f) return false;
    for (const float h : kPullBodyH) {
        const RE::NiPoint3 up{0.0f, 0.0f, h};
        if (RayHit(player, a + up, b + up + d * kPullBodyR) <= 1.0f) {
            what = h;
            return true;
        }
    }
    return false;
}

// FollowTick, like a mantle: while the hookshot pulls, this places the player (OoT's steps are not followed).
bool PullTick(RE::PlayerCharacter* player, RE::NiPoint3& outPos, float& outHeading) {
    if (!g_pull.active || !player) return false;
    const auto now = Clock::now();
    if (g_pull.fcWait) {  // follow is back after the FreeClimb handover (freeclimb_compat.inl FollowPaused)
        g_pull.fcWait = false;
        if (freeclimb::TakeHookResult() == 1) {
            g_pull.active = false;  // he climbed off the claw: the pull is over
            spdlog::info("tools: hookshot: FreeClimb took Link onto the wall; the pull ends");
            return false;
        }
        g_pull.from = player->GetPosition();  // not taken: a short brace from where he hung, then the drop
        g_pull.start = now - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(kPullHang - 0.15f));
        g_pull.delay = 0.0f;
    }
    const float t = std::chrono::duration<float>(now - g_pull.start).count() - g_pull.delay;
    if (t < 0.0f) return false;  // the chain is still flying out
    outHeading = g_pull.heading;
    if (g_pull.stage == 0) {
        const float k = g_pull.dur > 0.0f ? std::min(1.0f, t / g_pull.dur) : 1.0f;
        outPos = g_pull.from + (g_pull.to - g_pull.from) * k;
        if ((g_pull.to - outPos).Length() > kPullFreeEnd) {
            const RE::NiPoint3 prev = g_pull.lastSet ? g_pull.last : g_pull.from;
            outPos = PullOverGround(player, outPos);  // not under the ground: over the bump
            float at = 0.0f;
            if (PullBlocked(player, prev, outPos, at)) {
                // stopped where he was: on his feet if that is the ground, else a fall from there
                outPos = prev;
                g_hook.phase = 3;  // the claw lets go and reels back
                const float ground = FarGroundZ(player, prev);
                spdlog::info("tools: hookshot pull stopped: something in the way at {:.0f} u up, {:.0f} u short of the claw "
                             "({:.0f} u over the ground)", at, (g_pull.to - prev).Length(), prev.z - ground);
                if (prev.z - ground < 30.0f) {
                    g_pull.active = false;
                    outPos.z = std::max(prev.z, ground);
                    StartPullTail(kPullClipMoveEd, 0.0f, 17.0f);
                } else {
                    g_pull.stage = 2;
                    g_pull.from = prev;
                    g_pull.to = {prev.x, prev.y, ground};
                    g_pull.fcWait = false;
                    g_pull.delay = 0.0f;
                    g_pull.start = now - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(kPullHang));
                }
                return true;
            }
            g_pull.last = outPos;
            g_pull.lastSet = true;
        }
        if (k < 1.0f) return true;
        if (PlanWallLift(player, outPos)) {
            g_pull.stage = 3;
            g_pull.start = now;
            g_pull.delay = 0.0f;
            spdlog::info("tools: hookshot: reeled up the wall {:.0f} u to the top at {:.0f}", g_pull.pathLen, g_pull.climbTo.z);
            return true;
        }
        if (!g_pull.high) {
            g_pull.active = false;
            StartPullTail(kPullClipMoveEd, 0.0f, 17.0f);  // Hook_Move_Ed at his slope: out of the flight onto his feet
            spdlog::info("tools: hookshot pull done at ({:.0f}, {:.0f}, {:.0f})", outPos.x, outPos.y, outPos.z);
            return true;
        }
        // hanging under the claw: a top to climb onto just above it (OoT's hookshot targets on ledges), else drop
        RE::NiPoint3 flat{g_pull.dir.x, g_pull.dir.y, 0.0f};
        if (flat.Unitize() < 0.1f) flat = Forward(player);
        const RE::NiPoint3 over{g_pull.hook.x + flat.x * 45.0f, g_pull.hook.y + flat.y * 45.0f, g_pull.hook.z + 170.0f};
        const float topZ = FarGroundZ(player, over);
        g_pull.from = outPos;
        g_pull.start = now;
        g_pull.delay = 0.0f;
        if (topZ > g_pull.hook.z - 40.0f && topZ < over.z - 10.0f) {
            g_pull.stage = 1;
            g_pull.to = {over.x, over.y, topZ};
            g_pull.dur = 0.9f;  // Cliff_Climb_Ed_Hook's climb (38 frames) at 1.4x (was 0.45 s with no clip)
            spdlog::info("tools: hookshot: climbing onto the top at {:.0f}", topZ);
        } else {
            g_pull.stage = 2;
            g_pull.to = outPos;
            g_pull.to.z = FarGroundZ(player, outPos);
            // FreeClimb (2026-11-29: "will i be able to attach to a wall then enter the climbing animation"): held at
            // the claw for FreeClimb to take him onto the wall; if it doesn't, the hang and drop below as before
            g_pull.fcWait = freeclimb::HookCatch(player, outPos, g_pull.heading);
            spdlog::info("tools: hookshot: nothing to climb onto; {} {:.0f} u", g_pull.fcWait ? "FreeClimb's chance, else dropping" : "dropping",
                         outPos.z - g_pull.to.z);
        }
        return true;
    }
    if (g_pull.stage == 3) {  // the claw hops up to the lip, then Link is reeled up the face to it
        g_hook.hit = g_pull.clawFrom + (g_pull.edge - g_pull.clawFrom) * std::min(1.0f, t / kLiftClawHop);
        const float s = std::max(0.0f, t - kLiftClawHop) * g_tools.wallLiftSpeed;
        outPos = LiftPathAt(s);
        if (s >= g_pull.pathLen) {  // hands at the lip: pulled up over it onto the top (Hook_Move_Cliff_Ed_U90)
            // the player goes up kPullLiftBody as Hook_Move_U90's raise is dropped: the model stays where it was
            g_pull.stage = 4;
            g_pull.from = outPos + RE::NiPoint3{0.0f, 0.0f, kPullLiftBody};
            g_pull.to = g_pull.climbTo;
            g_pull.start = now;
            g_pull.dur = kPullCliffUpDur;
            outPos = g_pull.from;
        }
        return true;
    }
    if (g_pull.stage == 4) {  // up to the clip's origin under the top, then forward onto it as he swings his legs over
        const float k = std::min(1.0f, t / g_pull.dur);
        const float up = std::min(1.0f, k / 0.4f), fwd = std::clamp((k - 0.3f) / 0.7f, 0.0f, 1.0f);
        const float upS = up * up * (3.0f - 2.0f * up);
        const float endZ = g_pull.to.z - kPullCliffUpSink;
        outPos = {g_pull.from.x + (g_pull.to.x - g_pull.from.x) * fwd, g_pull.from.y + (g_pull.to.y - g_pull.from.y) * fwd,
                  g_pull.from.z + (endZ - g_pull.from.z) * upS};
        if (k >= 1.0f) {
            g_pull.active = false;
            outPos = g_pull.to;
            StartPullTail(kPullClipCliffUp, 14.0f, 20.0f);  // its last frame held, fading into OoT's own pose
            spdlog::info("tools: hookshot: pulled up onto the top at ({:.0f}, {:.0f}, {:.0f})", outPos.x, outPos.y, outPos.z);
        }
        return true;
    }
    if (g_pull.stage == 1) {  // up over the edge, then forward onto it
        const float k = std::min(1.0f, t / g_pull.dur);
        const float up = std::min(1.0f, k / 0.6f), fwd = std::clamp((k - 0.4f) / 0.6f, 0.0f, 1.0f);
        outPos = {g_pull.from.x + (g_pull.to.x - g_pull.from.x) * fwd, g_pull.from.y + (g_pull.to.y - g_pull.from.y) * fwd,
                  g_pull.from.z + (g_pull.to.z - g_pull.from.z) * up};
    } else {  // hanging on the wall for kPullHang (Wall_Hit_Hook's brace), then a fall under gravity
        const float ft = std::max(0.0f, t - kPullHang);
        const float drop = 0.5f * 1100.0f * ft * ft;
        outPos = g_pull.from;
        outPos.z = std::max(g_pull.to.z, g_pull.from.z - drop);
        if (outPos.z <= g_pull.to.z) {
            g_pull.active = false;
            StartPullTail(kPullClipWallHit, std::min(t * kPullClipFps, 44.0f), 53.0f);  // the clip on to his feet
            spdlog::info("tools: hookshot: landed at ({:.0f}, {:.0f}, {:.0f})", outPos.x, outPos.y, outPos.z);
            return true;
        }
        return true;
    }
    if (t >= g_pull.dur) {
        g_pull.active = false;
        StartPullTail(kPullClipClimb, 45.0f, 59.0f);  // Cliff_Climb_Ed_Hook's settle on top
        spdlog::info("tools: hookshot: on top at ({:.0f}, {:.0f}, {:.0f})", outPos.x, outPos.y, outPos.z);
    }
    return true;
}

// The tools' own sounds (user, 2026-11-29: "stuff like arrows and the hammer have no audio cues at all"): the remake's
// clips (tools/make_drop_sounds.py TOOLS -> Data\Sound\oot\items\<name>.wav), played at the player.
void ToolSound(const char* name) {
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!audio || !name) return;
    for (const char* fmt : {"Sound\\oot\\items\\{}.wav", "oot\\items\\{}.wav", "Data\\Sound\\oot\\items\\{}.wav"}) {
        const std::string f = std::vformat(fmt, std::make_format_args(name));
        RE::BSResource::ID id;
        id.GenerateFromPath(f.c_str());
        RE::BSSoundHandle h;
        audio->GetSoundHandleByFile(h, id, 0x1A, 128);
        if (!h.IsValid()) continue;
        if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Get3D()) h.SetObjectToFollow(p->Get3D());
        if (h.Play()) return;
    }
    static int warned = 0;
    if (warned++ < 5) spdlog::warn("tools: sound {} not found under Sound\\oot\\items", name);
}

void HammerImpact(RE::PlayerCharacter* player, const char* why) {
    const auto now = Clock::now();
    g_hammerFallbackAt = {};
    if (now - g_lastHammerImpact < std::chrono::milliseconds(350)) return;  // one strike, one impact
    g_lastHammerImpact = now;
    ToolSound("SE_Player_Adult_Hammer_GroundHit_Stone00");
    g_hammerLastUse = now;
    const auto pp = player->GetPosition();
    RE::NiPoint3 c = pp + Forward(player) * 100.0f;
    c.z = GroundZ(player, c.x, c.y, pp.z + 50.0f);
    SpawnExplosion(player, kExplDust, c);
    SpawnExplosion(player, 0x1A13B, c);  // FXdustDropMedExplosion
    SpawnExplosion(player, kExplDustMedSound, c);
    RE::ShakeCamera(0.55f, c, 0.4f);
    spdlog::info("tools: hammer strike ({})", why);
    // User, 2026-11-26: the hammer "should also do as much damage as a power attack of whatever melee weapon is
    // equipped". Everyone (not followers) within the radius takes Skyrim's own hit with the equipped weapon (perks,
    // enchantment, poison, crime: EngineMeleeHit in plugin.cpp) and the same again on top, as a power attack doubles a
    // hit, plus a heavy stagger. Without the engine hit (another game version): hostile-only DoDamage as before.
    if (auto hitFn = EngineMeleeHit()) {
        auto* lists = RE::ProcessLists::GetSingleton();
        const float extra = (g_tools.hammerMult - 1.0f) * MeleeDamage(player);
        int hits = 0;
        std::string names;
        if (lists) for (auto& handle : lists->highActorHandles) {
            auto ptr = handle.get();
            auto* a = ptr.get();
            if (!a || a == player || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded() || a->IsPlayerTeammate()) continue;
            const auto ap = a->GetPosition();
            const float d = std::hypot(ap.x - c.x, ap.y - c.y);
            if (d > g_tools.hammerRadius || std::abs(ap.z - c.z) > 160.0f) continue;
            hitFn(player, a, nullptr, false);
            if (extra > 0.0f && !a->IsDead()) a->DoDamage(extra, player, false);
            a->SetGraphVariableFloat("staggerMagnitude", 0.8f);
            a->NotifyAnimationGraph("staggerStart");
            ++hits;
            if (names.size() < 120) names += std::format("{}{} ({:.0f} u)", names.empty() ? "" : ", ", a->GetName(), d);
        }
        spdlog::info("tools: hammer -> Skyrim hit on {} (+{:.1f} each){}{}", hits, extra, hits ? ": " : "", names);
    } else {
        AreaHit(player, c, g_tools.hammerRadius, g_tools.hammerMult * MeleeDamage(player), 0.8f, "hammer");
    }
}

void PutHammerAway(const char* why) {
    if (!g_hammerHeld) return;
    g_hammerHeld = false;
    g_hammerFallbackAt = {};
    spdlog::info("tools: hammer put away ({})", why);
}

// OoT's swing belongs to a tool: no sword attack or slash shout for it (plugin.cpp UpdateSwingAttacks).
bool g_stickHeldFwd = false;  // set from the Deku Stick code (declared later)
Clock::time_point g_lastRtPress{};
bool OwnsSwing() {
    if (g_hammerHeld || g_stickHeldFwd) return true;
    // child Link's item button: OoT raises the same swing bit for the slingshot / boomerang as for a slash, so a swing
    // starting while RT is held or just pressed is the tool's (2026-11-29: "for the slingshot specifically he draws the
    // sword and swings it when RT is held" - the "slash" put the slingshot away and drew his sword)
    if (g_linkChild && (rtHeld.load() || Clock::now() - g_lastRtPress < std::chrono::milliseconds(600))) return true;
    for (auto& b : g_bombs) {
        if (!b.thrown) return true;
    }
    return Clock::now() < g_toolBusyUntil;
}

// OoT started a swing while a tool owns it: with the hammer out, the sword button swings the hammer.
void OnOoTSwing() {
    if (!g_hammerHeld) return;
    const auto now = Clock::now();
    g_hammerLastUse = now;
    if (now - g_lastHammer > std::chrono::milliseconds(400)) {  // an RT press already shouted for this one
        PlayLinkVoice("hammer");
        g_hammerFallbackAt = now + std::chrono::milliseconds(static_cast<int>(g_tools.hammerDelayMs) + 500);
        spdlog::info("tools: hammer swing (sword button)");
        ToolSound("SE_Weapon_Hammer_AttackSwing00");
    }
    g_lastHammer = now;
}

// OoT's attack hitbox went live while a tool owns the swing: with the hammer out, that is the hammer landing.
void StickImpact(RE::PlayerCharacter* player);  // below (child tools)
void OnOoTHitbox() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (g_hammerHeld && player) HammerImpact(player, "OoT's hitbox");
    if (g_stickHeldFwd && player) StickImpact(player);
}

// OoT Link's sword (1 out, 0 away, -1 unknown; the reader's grip check). Holding the hammer reads as "away"; the
// sword coming out means the hammer went away.
// The Biggoron Sword's look (user, 2026-11-28/29: "Link should use biggoron sword animations when 2 handed weapons are
// equipped", "the biggoron sword switch for oot isnt working"): the reader's EquipWeapon write is taken (read back), but
// OoT keeps the sword it has until a reload - the 01:55 run drew it a second after the write, unchanged. So with a
// Skyrim greatsword / battleaxe / warhammer in adult Link's hands the remake's two-handed set plays over him: Pose_LSword
// while OoT's sword is out, and on each OoT swing an LSword attack - three slashes in turn, a wide one for the spin,
// the jump attack's landing. OoT's own hitbox still lands the hits.
bool g_ootRealBiggoron = false;  // OoT itself holds the Biggoron Sword (the equip mod confirmed it)
bool BiggoronLook() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || g_linkChild || !g_engaged || g_ootRealBiggoron) return false;  // OoT's own moves when it holds it
    auto* obj = player->GetEquippedObject(false);
    auto* weap = obj ? obj->As<RE::TESObjectWEAP>() : nullptr;
    return weap && (weap->IsTwoHandedSword() || weap->IsTwoHandedAxe());
}
const char* g_bigShot = nullptr;
Clock::time_point g_bigShotAt{};
void OnBigSwing(int kind) {
    if (!BiggoronLook()) return;
    static int n = 0;
    static Clock::time_point last{};
    const auto now = Clock::now();
    if (now - last > std::chrono::milliseconds(1100)) n = 0;  // a new combo
    last = now;
    static constexpr const char* kSlashes[] = {"LSword_Attack_Horizontal1_From_L", "LSword_Attack_Horizontal2_From_R",
                                               "LSword_Attack_Vertical1_From_L"};
    g_bigShot = kind == 1 ? "LSword_Attack_Horizontal6_From_R" : kind == 2 ? "LSword_Attack_Jump_Land" : kSlashes[n++ % 3];
    g_bigShotAt = now;
    spdlog::info("tools: Biggoron look: {}", g_bigShot);
}
const char* BigShot(float& t) {
    if (!g_bigShot || !BiggoronLook()) return nullptr;
    t = std::chrono::duration<float>(Clock::now() - g_bigShotAt).count();
    return g_bigShot;
}
bool GuardNoSword();
bool BigHold() { return g_ootSword == 1 && BiggoronLook() && !GuardNoSword(); }  // (LT with a two-hander: Z-target only)

void NoteOoTSword(int ootSword) {
    if (ootSword == 1 && g_ootSword != 1) PutHammerAway("OoT Link has his sword out");
    g_ootSword = ootSword;
}

void Explode(RE::PlayerCharacter* player, const BombState& b);
}  // namespace itemtools
namespace bombfx {  // src/bomb_fx.inl (included later): the OoT-style blast / nut burst (false: model missing)
bool SpawnBlast(const RE::NiPoint3& at);
bool SpawnNutFlash(const RE::NiPoint3& at);
}
namespace ootgrass {  // src/grass_cut.inl (included later): a blast / the boomerang (kind 6) cuts the grass round it
void QueueBlast(const RE::NiPoint3& at, float radius, int kind);
}
namespace ootsmash {  // src/smash.inl (included later): a blast / the boomerang (kind 6) breaks the destructibles round it
void QueueBlast(const RE::NiPoint3& at, float radius, int kind);
}
namespace oifhits {  // src/oif_hits.inl (included later): fire hits on the objects round it (Object Impact Framework)
void QueueFire(const RE::NiPoint3& at, float radius, const char* what);
}
namespace itemtools {
// 2026-11-30 (user: "a custom explosion, similar to the one in oot if not a direct port"): the remake's own blast
// (bomb_fx.inl: its flipbooks, flash, ring and a light) and its explosion sound; Skyrim's gas-trap burst only when the
// blast's model is missing.
void Explode(RE::PlayerCharacter* player, const BombState& b) {
    static int sound = 0;
    if (bombfx::SpawnBlast(b.pos)) {
        ToolSound((sound++ & 1) ? "SE_Item_Bomb_Explosion01" : "SE_Item_Bomb_Explosion00");
    } else {
        SpawnExplosion(player, kExplBombBlast, b.pos);
        SpawnExplosion(player, kExplDustMed, b.pos);
    }
    RE::ShakeCamera(0.9f, b.pos, 0.6f);
    AreaHit(player, b.pos, g_tools.bombRadius, g_tools.bombDamage, 0.6f, b.chu ? "bombchu" : "bomb");
    // as in OoT, the blast cuts the grass and breaks what can break within its radius (2026-12-01)
    ootgrass::QueueBlast(b.pos, g_tools.bombRadius, 5);
    ootsmash::QueueBlast(b.pos, g_tools.bombRadius, 5);
    oifhits::QueueFire(b.pos, g_tools.bombRadius, b.chu ? "bombchu" : "bomb");  // hay, books, bottles, campfires (OIF)
}

// OoT's pickups (oot_drops.inl, included later): the hookshot's claw and the boomerang grab them as in OoT (user,
// 2026-11-29: "the hookshot and boomerang should be able to grab these drops"). Carrier 1 the claw, 2 the boomerang.
}  // namespace itemtools
namespace ootdrops {
int GrabNear(const RE::NiPoint3& at, float radius, int carrier);       // pickups this close ride on the carrier
float NearestOnLine(const RE::NiPoint3& from, const RE::NiPoint3& dir, float maxAlong, float radius);  // -1 none
void CarryTo(int carrier, const RE::NiPoint3& at);                     // each frame, where the carrier is
int Deliver(int carrier);                                              // back at Link: collected
}  // namespace ootdrops
namespace mirrorshield {  // src/mirror_shield.inl (included later): spell missiles on the raised Mirror Shield
bool CatchProjectile(RE::PlayerCharacter* player, RE::Projectile* proj);
}  // namespace mirrorshield
namespace itemtools {
constexpr int kCarrierHook = 1, kCarrierBoom = 2;

void FireHookshot(RE::PlayerCharacter* player, bool longshot) {
    const float range = longshot ? g_tools.longshotRange : g_tools.hookshotRange;
    const auto pp = player->GetPosition();
    const RE::NiPoint3 eye{pp.x, pp.y, pp.z + 100.0f};
    // at the Z-target (out of reach: still aimed at it, as in OoT, and falls short), else through the aim view
    RE::NiPoint3 dir = AimDirection(player, eye);
    RE::Actor* target = nullptr;
    if (auto* t = LockedOn(); t && (t->GetPosition() - pp).Length() < range) target = t;
    const RE::NiPoint3 end = eye + dir * range;
    const float f = RayHit(player, eye, end);
    const float wallDist = f <= 1.0f ? f * range : range + 1.0f;
    // the nearest hostile actor close to the line, before the wall
    if (!target) {
        float best = wallDist;
        if (auto* lists = RE::ProcessLists::GetSingleton()) {
            for (auto& handle : lists->highActorHandles) {
                auto ptr = handle.get();
                auto* a = ptr.get();
                if (!a || a->IsDead() || !a->Is3DLoaded() || !a->IsHostileToActor(player)) continue;
                auto ap = a->GetPosition();
                ap.z += 80.0f;
                const RE::NiPoint3 rel = ap - eye;
                const float along = rel.Dot(dir);
                if (along < 0.0f || along > best) continue;
                if ((rel - dir * along).Length() < 70.0f) {
                    best = along;
                    target = a;
                }
            }
        }
    }
    const char* name = longshot ? "longshot" : "hookshot";
    PlayLinkVoice("hookshot");
    // a loose item nearer than what the claw would hit: grabbed on the way
    float itemAlong = target ? (target->GetPosition() - pp).Length() : std::min(wallDist, range);
    RE::TESObjectREFR* item = nullptr;
    if (auto* tes = RE::TES::GetSingleton()) {
        tes->ForEachReferenceInRange(player, range + 50.0f, [&](RE::TESObjectREFR* r) {
            if (r && r != player && Grabbable(r)) {
                const RE::NiPoint3 rel = r->GetPosition() - eye;
                const float along = rel.Dot(dir);
                if (along > 40.0f && along < itemAlong && (rel - dir * along).Length() < 55.0f) {
                    itemAlong = along;
                    item = r;
                }
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
    // an OoT pickup on the line, nearer than all that: the claw flies to it (grabbed on the way, HookFrame)
    const float dropAlong = ootdrops::NearestOnLine(eye, dir, itemAlong, 60.0f);
    g_hook = {};
    g_hook.phase = 1;
    g_hook.longshot = longshot;
    g_hook.dir = dir;
    if (dropAlong > 0.0f) {
        g_hook.kind = 4;
        g_hook.stopDist = dropAlong + 30.0f;
        spdlog::info("tools: {} fired at an OoT pickup {:.0f} u away", name, dropAlong);
    } else if (item) {
        g_hook.kind = 3;
        g_hook.item = item->GetHandle();
        g_hook.stopDist = itemAlong;
        spdlog::info("tools: {} fired at {} {:.0f} u away", name, item->GetName(), itemAlong);
    } else if (target) {
        auto tp = target->GetPosition();
        tp.z += 80.0f;
        g_hook.kind = 2;
        g_hook.target = target->GetHandle();
        g_hook.stopDist = (tp - eye).Length();
        spdlog::info("tools: {} fired at {} {:.0f} u away", name, target->GetName(), g_hook.stopDist);
    } else if (wallDist <= range && wallDist > 150.0f) {
        g_hook.kind = 1;
        g_hook.stopDist = wallDist;
        g_hook.hit = eye + dir * wallDist;
        spdlog::info("tools: {} fired at a surface {:.0f} u ahead (layer {})", name, wallDist,
                     static_cast<int>(g_lastCastLayer));
    } else {
        g_hook.stopDist = range;
        spdlog::info("tools: {} fired; nothing within {:.0f} u", name, range);
    }
}

// The claw's flight: out at chainSpeed; at a surface Link is pulled to it, at an actor it bites (damage, stun) and
// reels back, at nothing it reels back from full length.
void HookFrame(RE::PlayerCharacter* player, float dt) {
    auto& h = g_hook;
    if (h.phase == 0) return;
    g_hookShowUntil = Clock::now() + std::chrono::milliseconds(500);  // the hookshot stays up while the chain is out
    const char* name = h.longshot ? "longshot" : "hookshot";
    if (h.phase == 1) {
        h.dist = std::min(h.stopDist, h.dist + g_tools.chainSpeed * dt);
        {  // an OoT pickup the claw touches comes back on it (the claw reels in at once, as in OoT)
            const auto pp = player->GetPosition();
            const RE::NiPoint3 tip = pp + RE::NiPoint3{0.0f, 0.0f, 100.0f} + h.dir * h.dist;
            if (const int n = ootdrops::GrabNear(tip, 55.0f, kCarrierHook); n > 0) {
                spdlog::info("tools: {} grabs {} OoT pickup(s) {:.0f} u out", name, n, h.dist);
                h.phase = 3;
                return;
            }
        }
        if (h.dist < h.stopDist) return;
        if (h.kind == 1) {
            const auto pp = player->GetPosition();
            RE::NiPoint3 to = h.hit - h.dir * 45.0f;
            const float gz = GroundZ(player, to.x, to.y, to.z);
            const bool high = to.z - gz > 250.0f;
            to.z = high ? h.hit.z - 120.0f : gz;  // low: stand at the claw; high: hang under it
            g_pull = {};
            g_pull.active = true;
            g_pull.from = pp;
            g_pull.to = to;
            g_pull.hook = h.hit;
            g_pull.dir = h.dir;
            g_pull.high = high;
            g_pull.surface = true;
            g_pull.start = Clock::now();
            g_pull.dur = (to - pp).Length() / g_tools.pullSpeed;
            g_pull.heading = std::atan2(h.dir.x, h.dir.y);
            g_pull.pitch = std::atan2(to.z - pp.z, std::hypot(to.x - pp.x, to.y - pp.y));  // the flight clip's slope
            h.phase = 2;
            spdlog::info("tools: {} bites -> pulled to ({:.0f}, {:.0f}, {:.0f}){}", name, to.x, to.y, to.z,
                         high ? ", hanging" : "");
        } else if (h.kind == 2 && h.target.get() && ActorHeight(h.target.get().get()) > kBigHeight) {
            // a big enemy: the claw bites and pulls Link to it, like a surface (no stun)
            auto t = h.target.get();
            const bool hostile = t->IsHostileToActor(player);
            if (hostile) t->DoDamage(0.5f * MeleeDamage(player), player, false);
            const auto pp = player->GetPosition();
            auto tp = t->GetPosition();
            const auto bmin = t->GetBoundMin(), bmax = t->GetBoundMax();
            const float r = 0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y) * t->GetScale();
            RE::NiPoint3 flat = tp - pp;
            flat.z = 0.0f;
            const float d = flat.Unitize();
            RE::NiPoint3 to = pp + flat * std::max(0.0f, d - r - 50.0f);
            const float gz = GroundZ(player, to.x, to.y, tp.z + 50.0f);
            to.z = gz;
            const bool high = (tp.z + 80.0f) - gz > 400.0f;  // a flying dragon: Link reaches it in the air, then drops
            if (high) to.z = tp.z;
            g_pull = {};
            g_pull.active = true;
            g_pull.from = pp;
            g_pull.to = to;
            g_pull.hook = tp;
            g_pull.dir = h.dir;
            g_pull.high = high;
            g_pull.start = Clock::now();
            g_pull.dur = (to - pp).Length() / g_tools.pullSpeed;
            g_pull.heading = std::atan2(flat.x, flat.y);
            g_pull.pitch = std::atan2(to.z - pp.z, std::hypot(to.x - pp.x, to.y - pp.y));  // the flight clip's slope
            h.hit = tp + RE::NiPoint3{0.0f, 0.0f, 80.0f};
            h.phase = 2;
            spdlog::info("tools: {} bites {} (big, {:.0f} u tall) -> Link pulled to it", name, t->GetName(),
                         ActorHeight(t.get()));
        } else {
            if (h.kind == 2) {
                if (auto t = h.target.get(); t && !t->IsDead()) {
                    const bool hostile = t->IsHostileToActor(player);
                    const float height = ActorHeight(t.get());
                    const bool boss = IsBoss(t.get());
                    if (boss && BossBlocks(player, t.get())) {
                        spdlog::info("tools: {} blocked by {} (a boss)", name, t->GetName());
                    } else if (hostile && height < kSmallHeight && !boss) {
                        t->DoDamage(t->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth) + 10.0f, player, false);
                        spdlog::info("tools: {} kills {} (small, {:.0f} u)", name, t->GetName(), height);
                    } else {
                        if (hostile) t->DoDamage(0.5f * MeleeDamage(player), player, false);
                        if (boss) {
                            t->SetGraphVariableFloat("staggerMagnitude", 0.3f);
                            t->NotifyAnimationGraph("staggerStart");
                            spdlog::info("tools: {} hits {} (a boss: no stun)", name, t->GetName());
                        } else {
                            StunActor(t.get());
                            spdlog::info("tools: {} stuns {} for {:.1f} s{}", name, t->GetName(), kStunSeconds,
                                         hostile ? "" : " (not hostile: no damage)");
                        }
                    }
                }
            } else if (h.kind == 3) {
                if (auto it = h.item.get(); it && Grabbable(it.get())) {
                    h.carrying = true;
                    spdlog::info("tools: {} grabs {}", name, it->GetName());
                }
            }
            h.phase = 3;
        }
    } else if (h.phase == 2) {
        // reeled in as Link arrives (up a wall: once his hands reach the lip)
        if (!g_pull.active || (g_pull.stage != 0 && g_pull.stage != 3)) h.phase = 0;
    } else if (h.phase == 3) {
        h.dist -= g_tools.chainSpeed * 1.25f * dt;
        auto it = h.carrying ? h.item.get() : RE::NiPointer<RE::TESObjectREFR>{};
        const auto pp = player->GetPosition();
        const RE::NiPoint3 tip = pp + RE::NiPoint3{0.0f, 0.0f, 100.0f} + h.dir * std::max(0.0f, h.dist);
        if (it) it->SetPosition(tip);  // the item rides on the claw
        ootdrops::CarryTo(kCarrierHook, tip);
        if (h.dist <= 0.0f) {
            h.phase = 0;
            if (const int n = ootdrops::Deliver(kCarrierHook); n > 0)
                spdlog::info("tools: {} brings back {} OoT pickup(s)", name, n);
            if (it && Grabbable(it.get())) {
                const int count = std::max(1, static_cast<int>(it->extraList.GetCount()));
                spdlog::info("tools: hookshot brings back {} x{}", it->GetName(), count);
                player->PickUpObject(it.get(), count, false, true);
            }
            h.carrying = false;
        }
    }
}

// A one-shot clip of the remake over child Link's upper body (2026-11-29: "the actual throw animation is still shoot a
// bow", "deku nuts dont have there own animation when playing as child link, they should use OOTs animation of link
// throwing it on the floor"): Child_Boomerang_Throw / _Catch, Child_DekuNut_Throw, from the moment it is asked for.
const char* g_childShot = nullptr;
Clock::time_point g_childShotAt{};
void PlayChildShot(const char* clip) {
    if (!g_linkChild) return;
    g_childShot = clip;
    g_childShotAt = Clock::now();
}
// What young Link holds between the one-shots: a bomb lifted overhead (Lift_Up_Bomb, held on its last frame), a
// bombchu at his side (Pose_BombChu), the boomerang for 3.5 s after the catch (Pose_Boomerang; 2026-11-29: "after the
// boomerang is thrown, the animation of link holding it in his hand is the animation of him holding a bow").
Clock::time_point g_boomHoldUntil{};
std::vector<BombState>& ChildBombs();
const char* ChildHold(float& t, bool& loop) {
    if (!g_linkChild) return nullptr;
    const auto now = Clock::now();
    for (auto& b : ChildBombs()) {
        if (b.thrown || b.releaseAt.time_since_epoch().count() != 0) continue;
        t = std::chrono::duration<float>(now - b.lit).count();
        loop = b.chu;
        return b.chu ? "Child_Pose_BombChu" : "Child_Lift_Up_Bomb";
    }
    if (now < g_boomHoldUntil) {
        t = 3.5f - std::chrono::duration<float>(g_boomHoldUntil - now).count();
        loop = true;
        return "Child_Pose_Boomerang";
    }
    return nullptr;
}

const char* ChildShot(float& t) {
    if (!g_childShot) return nullptr;
    t = std::chrono::duration<float>(Clock::now() - g_childShotAt).count();
    return g_childShot;
}

void UseTool(RE::PlayerCharacter* player, std::string_view rt, const ootbridge::ItemsBlock& snap) {
    const auto now = Clock::now();
    if (rt == "Hammer") {
        if (now - g_lastHammer < std::chrono::milliseconds(500)) return;
        g_lastHammer = now;
        g_hammerLastUse = now;
        if (!g_hammerHeld) spdlog::info("tools: hammer out");
        g_hammerHeld = true;
        // lands on OoT's hitbox (OnOoTHitbox); this timer only if that never comes (attack watch off)
        g_hammerFallbackAt = now + std::chrono::milliseconds(static_cast<int>(g_tools.hammerDelayMs) + 500);
        spdlog::info("tools: hammer swing (RT)");
        ToolSound("SE_Weapon_Hammer_AttackSwing00");
        PlayLinkVoice("hammer");
    } else if (rt == "Bomb" || rt == "Bombchu") {
        g_toolBusyUntil = now + std::chrono::milliseconds(1200);
        // something in Link's hands: this press throws the bomb / sets the bombchu down (after the animation)
        for (auto& b : g_bombs) {
            if (!b.thrown) {
                if (b.releaseAt.time_since_epoch().count() == 0) {
                    b.releaseAt = now + std::chrono::milliseconds(
                                            static_cast<int>(b.chu ? g_tools.chuDropDelayMs : g_tools.bombThrowDelayMs));
                    spdlog::info("tools: {}", b.chu ? "setting the bombchu down" : "throwing the bomb");
                    PlayChildShot(b.chu ? "Child_Lift_Put_BombChu" : "Child_Lift_Throw_Bomb");
                    if (!b.chu) PlayLinkVoice("bomb_throw");
                }
                return;
            }
        }
        if (SlotCount(snap, rt) == 0) {
            spdlog::info("tools: no {}s left in OoT", rt);
            return;
        }
        const bool chu = rt == "Bombchu";
        BombState b;
        b.id = g_nextBombId++;
        b.chu = chu;
        b.lit = now;
        b.dir = Forward(player);
        b.pos = player->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 110.0f};
        g_bombs.push_back(b);
        spdlog::info("tools: {} lit, in Link's hands", chu ? "bombchu" : "bomb");
    } else if (rt == "DinFire") {
        if (g_magic.trySpend && !g_magic.trySpend(rt)) return;
        g_toolBusyUntil = now + std::chrono::milliseconds(static_cast<int>(g_tools.dinDelayMs) + 800);
        PlayLinkVoice("dins_fire");
        g_scheduled.push_back({now + std::chrono::milliseconds(static_cast<int>(g_tools.dinDelayMs)), 2});
    } else if (rt == "FaroreWind") {
        if (g_magic.farore) g_magic.farore(player);
    } else if (rt == "NayruLove") {
        if (g_magic.trySpend && !g_magic.trySpend(rt)) return;
        g_toolBusyUntil = now + std::chrono::milliseconds(static_cast<int>(g_tools.nayruDelayMs) + 800);
        PlayLinkVoice("nayrus_love");
        g_scheduled.push_back({now + std::chrono::milliseconds(static_cast<int>(g_tools.nayruDelayMs)), 3});
    } else if (rt == "DekuNut") {
        if (SlotCount(snap, rt) == 0) return;
        g_toolBusyUntil = now + std::chrono::milliseconds(1000);
        PlayLinkVoice("nut_throw");
        PlayChildShot("Child_DekuNut_Throw");
        g_scheduled.push_back({now + std::chrono::milliseconds(static_cast<int>(g_tools.nutDelayMs)), 4});
    }
}

void ToolsFrame(RE::PlayerCharacter* player, float dt) {
    const auto now = Clock::now();
    // scheduled effects
    for (std::size_t i = 0; i < g_scheduled.size();) {
        if (now < g_scheduled[i].at) {
            ++i;
            continue;
        }
        const int kind = g_scheduled[i].kind;
        g_scheduled.erase(g_scheduled.begin() + static_cast<std::ptrdiff_t>(i));
        const auto pp = player->GetPosition();
        if (kind == 2) {
            SpawnExplosion(player, kExplFireStorm, pp);
            const float dinMult = g_magic.dinScale ? g_magic.dinScale(player) : 1.0f;  // user: scales with Destruction
            AreaHit(player, pp, g_tools.dinRadius, g_tools.dinDamage * dinMult, 0.7f, "Din's Fire");
            oifhits::QueueFire(pp, g_tools.dinRadius, "Din's Fire");  // sets hay, books, campfires alight (OIF)
        } else if (kind == 3) {
            if (g_magic.nayru) {
                g_magic.nayru(player);  // OoT's: no damage for its duration (oot_magic.inl)
            } else {
                CastOnSelf(player, RE::TESForm::LookupByID<RE::SpellItem>(kSpellDragonhide), player, "Nayru's Love");
            }
        } else if (kind == 4) {
            RE::NiPoint3 c = pp + Forward(player) * g_tools.nutDistance;  // OoT: thrown at Link's feet
            c.z += g_tools.nutHeight;
            // the remake's nut burst and its sound (bomb_fx.inl, 2026-11-30); Skyrim's light-beam flash without the model
            if (bombfx::SpawnNutFlash(c)) {
                ToolSound("SE_Item_DekuNut_Explosion00");
            } else {
                SpawnExplosion(player, kExplFlash, c);
            }
            AreaHit(player, c, g_tools.nutRadius, 0.0f, 1.0f, "Deku Nut flash");
        }
    }
    HookFrame(player, dt);
    StunFrame();
    GuardFrame();
    // the hammer: the stand-in strike when OoT's hitbox never came; put away after a while unused
    if (g_hammerFallbackAt.time_since_epoch().count() != 0 && now >= g_hammerFallbackAt) {
        HammerImpact(player, "timer: no OoT hitbox seen");
    }
    if (g_hammerHeld && now - g_hammerLastUse > std::chrono::duration<float>(g_tools.hammerHoldSeconds)) {
        PutHammerAway("not used for a while");
    }
    // Link's own speed (OoT throws harder on the run)
    const auto ppNow = player->GetPosition();
    if (g_lastPlayerPosValid && dt > 0.001f) {
        const RE::NiPoint3 v = (ppNow - g_lastPlayerPos) / dt;
        g_playerVel = (v.Length() < 1500.0f) ? g_playerVel * 0.7f + v * 0.3f : RE::NiPoint3{};
    }
    g_lastPlayerPos = ppNow;
    g_lastPlayerPosValid = true;
    // bombs and bombchus
    constexpr float kGravity = 1100.0f;  // u/s^2: OoT's bombs drop faster than Skyrim's 9.8 m/s^2
    for (std::size_t i = 0; i < g_bombs.size();) {
        auto& b = g_bombs[i];
        const float age = std::chrono::duration<float, std::milli>(now - b.lit).count();
        const float fuse = b.chu ? g_tools.chuFuseMs : g_tools.bombFuseMs;
        bool boom = false;
        // OoT's bomb flashes red, faster as the fuse runs down (about 1.2 s apart when lit, 0.1 s at the end)
        if (!b.chu) {
            const float k = std::clamp(age / fuse, 0.0f, 1.0f);
            const float period = 1.2f - 1.1f * std::pow(k, 0.6f);
            b.flashPhase += dt / period;
            b.flash = std::fmod(b.flashPhase, 1.0f) > 0.6f;
        } else {
            // OoT's bombchu blink (2026-12-01: "Yes, add it", "use the correct blink settings for bombchus though"),
            // zeldaret/oot z_en_bom_chu.c EnBomChu_Draw: a triangle wave on the frames left on its timer (20 per
            // second) - a 20-frame cycle while 40 or more are left, 10 frames down to 10 left, 2 frames for the last
            // 10 - whose intensity takes the env colour from (9, 9, 35) to (218, 43, 0). The remake's blink sound on
            // each peak.
            const int timer = std::max(0, static_cast<int>((fuse - age) / 50.0f));
            int phase = 0, half = 1;
            if (timer >= 40) {
                phase = timer % 20;
                half = 10;
            } else if (timer >= 10) {
                phase = timer % 10;
                half = 5;
            } else {
                phase = timer & 1;
                half = 1;
            }
            if (phase > half) phase = 2 * half - phase;
            const float blink = static_cast<float>(phase) / static_cast<float>(half);
            if (blink >= 0.999f && b.chuBlink < 0.999f) ToolSound("SE_Item_BombChu_Blink00");
            b.chuBlink = blink;
        }
        if (!b.thrown) {
            b.dir = Forward(player);
            b.pos = ppNow + RE::NiPoint3{0.0f, 0.0f, 110.0f};  // in Link's hands (item_models.inl draws it there)
            boom = age >= fuse;
            if (!boom && b.releaseAt.time_since_epoch().count() != 0 && now >= b.releaseAt) {
                b.thrown = true;
                g_toolBusyUntil = now + std::chrono::milliseconds(800);
                if (b.chu) {
                    b.pos = ppNow + b.dir * 60.0f;
                    b.pos.z = GroundZ(player, b.pos.x, b.pos.y, ppNow.z + 50.0f);
                    spdlog::info("tools: bombchu set down, running");
                } else if (b.place) {
                    b.pos = ppNow + b.dir * 45.0f;
                    b.pos.z = GroundZ(player, b.pos.x, b.pos.y, ppNow.z + 50.0f);
                    b.vel = {};
                    spdlog::info("tools: bomb set down at Link's feet");
                } else {
                    // an arc that lands bombThrow ahead on flat ground, plus Link's own speed
                    const float h = 110.0f, up = g_tools.bombThrowUp;
                    const float t = (up + std::sqrt(up * up + 2.0f * kGravity * h)) / kGravity;
                    const float speed = t > 0.01f ? g_tools.bombThrow / t : 0.0f;
                    b.pos = ppNow + b.dir * 30.0f + RE::NiPoint3{0.0f, 0.0f, h};
                    b.vel = b.dir * speed + RE::NiPoint3{g_playerVel.x, g_playerVel.y, up};
                    spdlog::info("tools: bomb thrown ({:.0f} u/s forward, {:.0f} up, Link moving {:.0f} u/s)", speed, up,
                                 std::hypot(g_playerVel.x, g_playerVel.y));
                }
            }
        } else if (b.chu) {
            boom = age >= g_tools.chuFuseMs;
            const RE::NiPoint3 step = b.dir * (g_tools.chuSpeed * dt);
            RE::NiPoint3 next = b.pos + step;
            const RE::NiPoint3 up{0.0f, 0.0f, 30.0f};
            if (RayHit(player, b.pos + up, next + up) <= 1.0f) {
                boom = true;  // ran into a wall
            } else {
                next.z = GroundZ(player, next.x, next.y, b.pos.z + 40.0f);
                b.pos = next;
            }
            if (auto* lists = RE::ProcessLists::GetSingleton(); !boom && lists) {
                for (auto& handle : lists->highActorHandles) {
                    auto ptr = handle.get();
                    auto* a = ptr.get();
                    if (!a || a->IsDead() || !a->Is3DLoaded() || !a->IsHostileToActor(player)) continue;
                    if ((a->GetPosition() - b.pos).Length() < 80.0f) {
                        boom = true;
                        break;
                    }
                }
            }
        } else {
            boom = age >= fuse;
            // flight: gravity, walls bounce it back, the ground takes most of its speed, then it rolls to a stop
            if (b.vel.Length() > 5.0f) {
                b.vel.z -= kGravity * dt;
                RE::NiPoint3 next = b.pos + b.vel * dt;
                const RE::NiPoint3 lift{0.0f, 0.0f, 15.0f};
                if (RayHit(player, b.pos + lift, RE::NiPoint3{next.x, next.y, b.pos.z} + lift) <= 1.0f) {
                    b.vel.x *= -0.4f;
                    b.vel.y *= -0.4f;
                    next.x = b.pos.x;
                    next.y = b.pos.y;
                }
                const float gz = GroundZOr(player, next.x, next.y, std::max(b.pos.z, next.z), -1.0e9f);  // none: it falls on
                if (next.z <= gz) {
                    next.z = gz;
                    if (b.vel.z < -150.0f) {
                        b.vel.z *= -0.35f;
                        b.vel.x *= 0.6f;
                        b.vel.y *= 0.6f;
                    } else {
                        b.vel.z = 0.0f;
                        const float keep = std::exp(-5.0f * dt);
                        b.vel.x *= keep;
                        b.vel.y *= keep;
                    }
                }
                b.pos = next;
            }
        }
        if (boom) {
            Explode(player, b);
            g_bombs.erase(g_bombs.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

// ---- the special boots (user, 2026-11-26: "do include the special boots though"). Since 2026-11-27 ("when i hit
// down on the dpad it should play the required effect like in oot") which boots OoT Link wears comes from OoT itself
// (the reader: PlayerStatus.IsActiveBoot + .EquipBoot -> ItemsBlock::boots), so D-pad down, RT or OoT's menu all count.
// Only while the reader doesn't publish it is it followed from RT presses with a boot on RT (as before).
// Iron Boots: Link sinks to the bottom of Skyrim's water and walks there (swim_core.inl), no stagger. Hover Boots:
// level over a gap for a moment (HoverAllow).
int g_boots = 0;  // 0 Link's own, 1 Iron Boots, 2 Hover Boots
Clock::time_point g_hoverStart{};
RE::NiPoint3 g_lastGround{};
bool g_lastGroundValid = false;
const char* BootsName(int b) { return b == 1 ? "Iron Boots" : b == 2 ? "Hover Boots" : "his own boots"; }
int Boots() { return g_boots; }

// The boots go on: Skyrim's armour equip sound (Skyrim.esm SNDR ITMGenericArmorUpSD 0x3E609, the only armour "up"
// sound it has; read from the esm 2026-11-27).
void BootsOnEffect(RE::PlayerCharacter* player, int boots) {
    if (!player) return;
    constexpr RE::FormID snd = 0x3E609;  // ITMGenericArmorUpSD
    (void)boots;
    if (auto* d = RE::TESForm::LookupByID<RE::BGSSoundDescriptorForm>(snd)) {
        RE::BSSoundHandle h;
        if (auto* audio = RE::BSAudioManager::GetSingleton()) {
            audio->GetSoundHandle(h, d);
            if (h.IsValid()) {
                h.SetPosition(player->GetPosition());
                h.Play();
            }
        }
    } else {
        spdlog::info("tools: boots sound {:#x} is not a sound descriptor here", snd);
    }
}

// Follow mode: a step was taken on ground.
void HoverGrounded(const RE::NiPoint3& at) {
    g_hoverStart = {};
    g_lastGround = at;
    g_lastGroundValid = true;
}
// Follow mode: a step has no ground under it. Hover Boots carry Link level over it for a second (OoT: about that),
// then he drops (1 = hovering, 2 = ran out: the caller drops him to the ground below, or back to the last ground if
// there is none; 0 = no Hover Boots). 2026-11-28: putting him back on the ledge every time the second ran out made
// him snap back again and again while OoT Link walked on.
int HoverAllow(const RE::NiPoint3& from, RE::NiPoint3& target) {
    if (g_boots != 2) return 0;
    const auto now = Clock::now();
    if (g_hoverStart.time_since_epoch().count() == 0) {
        g_hoverStart = now;
        spdlog::info("tools: Hover Boots: over a gap at ({:.0f}, {:.0f}, {:.0f})", from.x, from.y, from.z);
    }
    if (now - g_hoverStart < std::chrono::milliseconds(1000)) {
        target.z = from.z;
        return 1;
    }
    return 2;
}
// ...the drop found no ground: back on the last ground (the void outside a room).
bool HoverBackToLedge(RE::NiPoint3& target) {
    g_hoverStart = {};
    if (!g_lastGroundValid) return false;
    target = g_lastGround;
    spdlog::info("tools: Hover Boots ran out over the void: back on the ledge");
    return true;
}

// The magic arrows' spell flies WITH the arrow (2026-11-29, user unlocked Fire Arrows: "make sure fire arrows from oot
// are added to skyrim"): launched from the arrow's spot along the arrow's line and held at the arrow's speed (ArrowFrame),
// so the fire / ice / light lands where the arrow does. CastSpellImmediate aimed it along Skyrim's own look direction,
// which isn't OoT's aim ray: without a Z-target the bolt and the arrow went different ways.
struct ArrowLine {
    RE::NiPoint3 origin, dir;
    float pitch = 0.0f, heading = 0.0f;
    RE::ProjectileHandle arrow;  // the arrow it rides on (the magic follows it each frame: ArrowFrame)
};
void MagicArrow(RE::PlayerCharacter* player, std::string_view rt, const ArrowLine* line);
void MagicArrow(RE::PlayerCharacter* player, std::string_view rt) { MagicArrow(player, rt, nullptr); }

// ---- OoT's arrow in Skyrim (user, 2026-11-26: "arrow is delayed after firing bow, arrow also follows skyrim physics
// id like it to follow oot"). No Skyrim draw any more (it added 1.2-1.9 s and was often refused): the plugin launches
// a Skyrim arrow itself (Projectile::Launch with the bow and arrows Link carries: damage, perks, the bow's enchantment
// and poison are Skyrim's) when OoT's arrow leaves - 70 ms after RT is let go, never before 0.63 s after the press
// (measured 2026-11-26) - from Link's bow hand, along Link's facing and OoT's aim pitch (or at the Z-target). It then
// flies straight at a constant speed like OoT's arrows (its velocity is held each frame: no drop) until it hits.
constexpr float kArrowSpeed = 4200.0f;  // Skyrim units/s: fast and straight like OoT's, still visible in flight
Clock::time_point g_fireAt{};
std::string g_fireRt;

// The bow put away: no shot from this draw (neither one waiting to leave nor one RT's release would start).
void CancelPendingShot(const char* why) {
    const bool armed = g_rtDownAt.time_since_epoch().count() != 0 || g_fireAt.time_since_epoch().count() != 0;
    g_rtDownAt = {};
    g_fireAt = {};
    g_wantShot = false;
    if (armed) spdlog::info("bow: shot cancelled ({})", why);
}
struct OurArrow {
    RE::ProjectileHandle handle;
    RE::NiPoint3 vel;
    Clock::time_point until;
    RE::NiPoint3 from;
    Clock::time_point at;
    bool traced = false;
    std::string model;  // the ammo's model: item_models.inl shows a copy on the arrow in flight
    // a magic arrow's spell: pinned to its arrow each frame (2026-11-29: "elemental arrows arent traveling like they do
    // in oot, they should travel just like how regular arrows currently are" - Skyrim moved the Firebolt / Ice Spike /
    // Sun Fire its own way beside the arrow); it lands where the arrow does
    RE::ProjectileHandle follow;
    // since the second try (same day, "elemental arrows are still not functioning the same as regular arrows in terms of
    // trajectory"): no spell flies at all - the arrow carries it. Its projectile model rides on the arrow (fxModel, drawn
    // like the ammo copy) and the spell is launched where the arrow hits, from just short of it along the arrow's line
    RE::SpellItem* element = nullptr;
    std::string fxModel;  // 2026-11-27 "now it doesnt show when shot": where it is 0.15 s on, and its 3D
};
std::vector<OurArrow> g_arrows;

bool AimRay(RE::NiPoint3& o, RE::NiPoint3& d);  // the aim view's ray, or its last for 0.3 s (below)
// ---- the bow on horseback (Epona's steering riding) ----
bool g_mountedBow = false;
std::atomic<bool> g_mountedAiming{false};  // the reticle (oot_hud.inl, render thread)
// Skyrim's camera: where it is and the way it looks (its root node's Y axis)
bool MountedAimRay(RE::NiPoint3& o, RE::NiPoint3& d) {
    auto* cam = RE::PlayerCamera::GetSingleton();
    auto* node = cam ? cam->cameraRoot.get() : nullptr;
    if (!node) return false;
    o = node->world.translate;
    d = {node->world.rotate.entry[0][1], node->world.rotate.entry[1][1], node->world.rotate.entry[2][1]};
    return d.Unitize() > 0.5f;
}
bool MountedAiming() { return g_mountedAiming.load(); }
// For rider_pose.inl: 0 no bow, 1 held, 2 drawn (RT held or the shot pending; since = seconds drawn), 3 just shot
// (since = seconds since the arrow).
int MountedBowStage(float& since);
void MagicArrow(RE::PlayerCharacter* player, std::string_view rt, const ArrowLine* line) {
    if (!g_tools.magicArrows) return;
    if (rt != "FireArrow" && rt != "IceArrow" && rt != "LightArrow") return;  // a plain arrow
    // not enough magic: the arrow flies as a plain one, as in OoT
    if (g_magic.trySpend && !g_magic.trySpend(rt)) return;
    RE::SpellItem* spell = nullptr;
    if (rt == "FireArrow") spell = RE::TESForm::LookupByID<RE::SpellItem>(kSpellFirebolt);
    if (rt == "IceArrow") spell = RE::TESForm::LookupByID<RE::SpellItem>(kSpellIceSpike);
    if (rt == "LightArrow") {
        if (auto* dh = RE::TESDataHandler::GetSingleton()) spell = dh->LookupForm<RE::SpellItem>(kSunFireLocal, "Dawnguard.esm");
        if (!spell) spell = RE::TESForm::LookupByID<RE::SpellItem>(kSpellLightning);
    }
    const char* what = rt == "FireArrow" ? "fire arrow" : rt == "IceArrow" ? "ice arrow" : "light arrow";
    if (!spell) {
        spdlog::info("tools: {}: no spell found", what);
        return;
    }
    if (line) {
        for (auto& a : g_arrows) {
            if (a.handle != line->arrow) continue;
            a.element = spell;
            for (auto* e : spell->effects) {  // the spell's own projectile model, on the arrow in flight
                auto* proj = e && e->baseEffect ? e->baseEffect->data.projectileBase : nullptr;
                if (proj && proj->GetModel() && *proj->GetModel()) {
                    a.fxModel = proj->GetModel();
                    break;
                }
            }
            spdlog::info("tools: {} -> {} carried by the arrow{}", what, spell->GetName(),
                         a.fxModel.empty() ? "" : std::format(" ({})", a.fxModel));
            return;
        }
        RE::ProjectileHandle h;
        RE::Projectile::LaunchSpell(&h, player, spell, line->origin, RE::Projectile::ProjectileRot{line->pitch, line->heading});
        if (auto proj = h.get()) {
            if (proj->Is(RE::FormType::ProjectileMissile)) {  // a beam (Lightning Bolt) has no flight to hold
                auto& pd = proj->GetProjectileRuntimeData();
                pd.linearVelocity = line->dir * kArrowSpeed;
                pd.velocity = pd.linearVelocity;
                // no model: the flying-arrow copy (ArrowsInFlight) skips it; traced: no "bow: arrow after" line for it
                g_arrows.push_back({h, pd.linearVelocity, Clock::now() + std::chrono::seconds(3), line->origin, Clock::now(), true, "",
                                    line->arrow});
            }
            spdlog::info("tools: {} -> {} along the arrow", what, spell->GetName());
            return;
        }
        spdlog::info("tools: {}: {} didn't launch along the arrow; cast instead", what, spell->GetName());
    }
    CastOnSelf(player, spell, LockedOn(), what);
}

void FireArrow(RE::PlayerCharacter* player, std::string_view rt) {
    auto* inHand = AsBow(player->GetEquippedObject(false));
    auto* bow = inHand ? inHand : (g_showBow ? g_showBow : PickBow(player));
    if (!bow) {
        Notice("Link has no Skyrim bow");
        spdlog::info("bow: OoT fired, but there is no Skyrim bow in the inventory");
        return;
    }
    bool ammoOn = false;
    auto* ammo = PickAmmo(player, bow, ammoOn);
    if (!ammo) {
        Notice(bow->IsCrossbow() ? "Link has no bolts" : "Link has no arrows");
        spdlog::info("bow: OoT fired, but there are no {} for {}", bow->IsCrossbow() ? "bolts" : "arrows", bow->GetName());
        return;
    }
    // from the bow hand, along Link's facing and OoT's aim (Skyrim's look angle is OoT's pitch negated)
    RE::NiPoint3 origin = player->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 110.0f} + Forward(player) * 40.0f;
    if (auto* hand = LinkJoint("Weapon_R")) origin = hand->world.translate + Forward(player) * 20.0f;
    float heading = player->GetAngleZ();
    float pitch = 0.0f;  // Skyrim angle X: positive looks down
    // OoT's camera tilt only while OoT aims (the aim camera up): in third person it is the camera looking down at
    // Link, and arrows went into the ground at his feet (2026-11-27 log: pitch 0.52; screenshot: an arrow on the ground)
    if (aimcam::Aiming() && g_guestAlive && (g_guest.status & ootbridge::guest_status::kCameraPitch)) pitch = -g_guest.cameraPitch;
    // Z-targeting: at the target (OoT's lock-on bow). It used to come second to the aim view's ray, and holding RT
    // opened that view even while locked, so locked shots flew along the shoulder camera's line instead.
    RE::Actor* aimAt = g_mountedBow ? nullptr : LockedOn();
    RE::NiPoint3 mcO, mcD;
    if (g_mountedBow && MountedAimRay(mcO, mcD)) {
        // on horseback: where Skyrim's horse camera looks (the reticle at the screen's centre)
        float hit = 3000.0f;
        if (const float f = RayHit(player, mcO, mcO + mcD * 3000.0f); f <= 1.0f) hit = std::max(60.0f, f * 3000.0f);
        RE::NiPoint3 d = mcO + mcD * hit - origin;
        if (d.Unitize() > 1.0f) {
            heading = std::atan2(d.x, d.y);
            pitch = -std::atan2(d.z, std::hypot(d.x, d.y));
        }
    } else if (aimAt) {
        const RE::NiPoint3 d = LockPoint(aimAt) - origin;
        heading = std::atan2(d.x, d.y);
        pitch = -std::atan2(d.z, std::hypot(d.x, d.y));
    } else if (RE::NiPoint3 camO, camD; AimRay(camO, camD)) {
        // OoT's first-person aim camera up (aim_camera.inl): from the bow hand to where the reticle points
        float hit = 3000.0f;
        if (const float f = RayHit(player, camO, camO + camD * 3000.0f); f <= 1.0f) hit = std::max(60.0f, f * 3000.0f);
        RE::NiPoint3 d = camO + camD * hit - origin;
        if (d.Unitize() > 1.0f) {
            heading = std::atan2(d.x, d.y);
            pitch = -std::atan2(d.z, std::hypot(d.x, d.y));
        }
    }
    pitch = std::clamp(pitch, -1.2f, 1.2f);
    RE::Projectile::ProjectileRot rot{pitch, heading};
    RE::Projectile::LaunchData data(player, origin, rot, ammo, bow);
    data.desiredTarget = aimAt;
    data.power = 1.0f;
    data.noDamageOutsideCombat = false;
    // the bow's enchantment and poison (the instance in hand, else the first one carried)
    RE::InventoryEntryData* entry = inHand ? player->GetEquippedEntryData(false) : nullptr;
    auto inv = player->GetInventory([bow](RE::TESBoundObject& o) { return &o == bow; });  // kept: entry points into it
    if (!entry) {
        if (auto it = inv.find(bow); it != inv.end() && it->second.second) entry = it->second.second.get();
    }
    if (entry) {
        data.enchantItem = entry->GetEnchantment();
        if (entry->extraLists) {
            for (auto* x : *entry->extraLists) {
                if (auto* pz = x ? x->GetByType<RE::ExtraPoison>() : nullptr; pz && pz->poison) {
                    data.poison = pz->poison;
                    break;
                }
            }
        }
    }
    if (!data.enchantItem && bow->formEnchanting) data.enchantItem = bow->formEnchanting;
    RE::ProjectileHandle handle;
    RE::Projectile::Launch(&handle, data);
    const RE::NiPoint3 dir{std::sin(heading) * std::cos(pitch), std::cos(heading) * std::cos(pitch), -std::sin(pitch)};
    if (auto proj = handle.get()) {
        auto& pd = proj->GetProjectileRuntimeData();
        pd.linearVelocity = dir * kArrowSpeed;
        pd.velocity = pd.linearVelocity;
        g_arrows.push_back({handle, pd.linearVelocity, Clock::now() + std::chrono::seconds(3), origin, Clock::now(), false,
                            ammo->GetModel() ? ammo->GetModel() : ""});
    }
    player->RemoveItem(ammo, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    g_bowLastUse = Clock::now();
    ToolSound("SE_Weapon_Range_Bow_Release00");
    spdlog::info("bow: arrow ({}) from {}{}{}, pitch {:.2f}{}", ammo->GetName(), bow->GetName(),
                 data.enchantItem ? std::format(", {}", data.enchantItem->GetName()) : std::string(),
                 data.poison ? std::format(", poisoned ({})", data.poison->GetName()) : std::string(), pitch,
                 aimAt ? std::format(", at {}", aimAt->GetName()) : std::string());
    const ArrowLine line{origin, dir, pitch, heading, handle};
    MagicArrow(player, rt, &line);
}

// A at a stand on horseback with the bow out: the bow goes away (as A does on foot) instead of getting off mid-draw
// (2026-11-29 test: an A while aiming at a stand dismounted and the arrow flew off the horse)
bool PutMountedBowAway(RE::PlayerCharacter* player) {
    if (!g_mountedBow || !g_bowOut) return false;
    PutBowAway(player, "A on horseback");
    return true;
}

int MountedBowStage(float& since) {
    static long long drawFrom = 0;
    since = 0.0f;
    const bool drawn = g_bowOut && (g_rtDownAt.time_since_epoch().count() != 0 || g_fireAt.time_since_epoch().count() != 0);
    g_mountedAiming = g_mountedBow && g_bowOut;
    if (!g_mountedBow || !g_bowOut) {
        drawFrom = 0;
        return 0;
    }
    const long long now = NowNs();
    if (drawn) {
        if (!drawFrom) drawFrom = now;
        since = (now - drawFrom) / 1e9f;
        return 2;
    }
    drawFrom = 0;
    const float s = std::chrono::duration<float>(Clock::now() - g_bowLastUse).count();
    if (s < 1.0f) {
        since = s;
        return 3;
    }
    return 1;
}

// The arrow Link holds on the string while OoT Link aims (RT held, or let go and not yet out) - user, 2026-11-26:
// "when using the bow the arrow doesnt show in links hand". The model of the arrows the next shot will use.
const char* NockedArrowModel(RE::PlayerCharacter* player) {
    const bool aiming = g_bowOut && (g_rtDownAt.time_since_epoch().count() != 0 || g_fireAt.time_since_epoch().count() != 0);
    if (!aiming || !player) return nullptr;
    auto* inHand = AsBow(player->GetEquippedObject(false));
    auto* bow = inHand ? inHand : g_showBow;
    if (!bow) return nullptr;
    static RE::TESAmmo* cached = nullptr;
    static Clock::time_point pickedAt{};
    if (!cached || Clock::now() - pickedAt > std::chrono::seconds(1)) {  // the inventory walk once a second
        bool on = false;
        cached = PickAmmo(player, bow, on);
        pickedAt = Clock::now();
    }
    return cached ? cached->GetModel() : nullptr;
}

// Our arrows in flight, for item_models.inl: a copy of the ammo's model is drawn on each (2026-11-27: "arrows still
// invisible" while Skyrim's projectile 3D was loaded and moving - the log said so - so ours is drawn as well).
struct ArrowShow {
    RE::NiPoint3 pos, dir;
    std::string model;
};
std::vector<ArrowShow> ArrowsInFlight() {
    std::vector<ArrowShow> out;
    for (const auto& a : g_arrows) {
        auto proj = a.handle.get();
        if (!proj || a.model.empty()) continue;
        RE::NiPoint3 d = a.vel;
        if (d.Unitize() < 1.0f) continue;
        out.push_back({proj->GetPosition(), d, a.model});
        if (!a.fxModel.empty()) out.push_back({proj->GetPosition(), d, a.fxModel});
    }
    return out;
}

// Our arrows fly straight (OoT): the velocity is put back every frame until they hit or time out.
void ArrowFrame() {
    const auto now = Clock::now();
    for (std::size_t i = 0; i < g_arrows.size();) {
        auto proj = g_arrows[i].handle.get();
        bool keep = proj && now < g_arrows[i].until && !proj->IsDisabled() && !proj->IsMarkedForDeletion();
        if (auto& a = g_arrows[i]; !a.traced && (now - a.at > std::chrono::milliseconds(150) || !keep)) {
            a.traced = true;
            auto* node = proj ? proj->Get3D() : nullptr;
            const RE::NiPoint3 at = proj ? proj->GetPosition() : a.from;
            spdlog::info("bow: arrow after {} ms: {:.0f} units out, 3D {}{}{}, {} impacts{}",
                         std::chrono::duration_cast<std::chrono::milliseconds>(now - a.at).count(), (at - a.from).Length(),
                         node ? "loaded" : "NONE", node && node->GetAppCulled() ? " (culled)" : "",
                         node ? std::format(" at ({:.0f},{:.0f},{:.0f}) scale {:.2f}", node->world.translate.x,
                                            node->world.translate.y, node->world.translate.z, node->world.scale) : std::string(),
                         proj && !proj->GetProjectileRuntimeData().impacts.empty() ? "some" : "no", keep ? "" : ", gone");
        }
        if (keep) {
            auto& pd = proj->GetProjectileRuntimeData();
            if (!pd.impacts.empty()) {
                keep = false;  // it hit something: Skyrim's own physics from here (stuck, dropped)
                if (auto* spell = g_arrows[i].element) {
                    RE::NiPoint3 d = g_arrows[i].vel;
                    if (d.Unitize() > 1.0f) {
                        auto* player = RE::PlayerCharacter::GetSingleton();
                        const RE::NiPoint3 from = proj->GetPosition() - d * 40.0f;
                        const float heading = std::atan2(d.x, d.y), pitch = -std::atan2(d.z, std::hypot(d.x, d.y));
                        RE::ProjectileHandle h;
                        if (player) RE::Projectile::LaunchSpell(&h, player, spell, from, RE::Projectile::ProjectileRot{pitch, heading});
                        spdlog::info("tools: {} lands where the arrow hit", spell->GetName());
                    }
                }
            } else if (auto arrow = g_arrows[i].follow.get(); arrow && !arrow->IsDisabled() && !arrow->IsMarkedForDeletion() &&
                                                              arrow->GetProjectileRuntimeData().impacts.empty()) {
                // a magic arrow's spell: on its arrow, at its speed
                proj->SetPosition(arrow->GetPosition());
                pd.linearVelocity = arrow->GetProjectileRuntimeData().linearVelocity;
                pd.velocity = pd.linearVelocity;
            } else {
                pd.linearVelocity = g_arrows[i].vel;
                pd.velocity = g_arrows[i].vel;
            }
        }
        if (keep) {
            ++i;
        } else {
            g_arrows.erase(g_arrows.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}


// ---- child Link's tools (user, 2026-11-27: "can you also get child links gear functioning in game too") ----------
// Slingshot: like the bow (OoT shoots in OoT and spends its seeds; Skyrim gets a Deku Seed that flies straight from
// Link's bow hand, aimed through the aim camera when it is up, and hits the first actor on its way: half a weapon hit
// and a stagger). Boomerang: thrown on the RT press, flies out (homing on the Z-target) to kBoomerangRange and back to
// Link; an actor it reaches is stunned like by the hookshot (not bosses or giants) and takes a little damage, a loose
// item it touches comes back with it. Deku Stick: taken out on RT and held like the hammer (OoT's swings are the
// stick's); each lands on OoT's hitbox with Skyrim's own hit plus as much again (a heavy stick blow), and the stick
// breaks on its first hit - one Deku Stick is spent in OoT (the reader writes the count).
// 2026-11-28 ("shoots a invisible bullet"): at 3200 u/s the 8-unit seed was a speck for a frame or two; slower, and
// drawn larger (item_models.inl UpdateChildFlight)
constexpr float kSeedSpeed = 3000.0f, kSeedRange = 2600.0f;  // 2026-11-29: 1800 "travel too slow"
constexpr float kBoomerangSpeed = 1300.0f, kBoomerangRange = 1000.0f;

// Where the shot goes: from `origin` toward the aim camera's reticle while it is up, else along Link's facing and
// OoT's aim pitch (or at the Z-target). Returns a unit direction.
// Biggoron Sword animations with a Skyrim two-hander (user, 2026-11-28: "Link should use biggoron sword animations when 2
// handed weapons are equipped"): OoT picks its sword animations from PlayerStatus.EquipWeapon, so while adult Link
// follows with a two-handed weapon in Skyrim's right hand, OoT's Biggoron Sword is equipped (the reader writes it if he
// owns it, tag checked, read back); with a one-handed melee weapon, the Master Sword. One request per change; a refusal
// (not owned) isn't repeated until the weapon changes.
void BiggoronTick(RE::PlayerCharacter* player) {
    static std::string sent, refused;
    static bool waiting = false;
    if (waiting) {
        int dummy = 0;
        const int r = itemmenu::AddCountAck(dummy);
        if (r == 2) return;
        waiting = false;
        if (r != 1 && r != 3) refused = sent;
        // 3: OoT equipped it itself (the bridge's HSML equip mod): OoT plays that sword's moves, so the Biggoron look
        // below stays off while OoT really holds the Biggoron Sword (2026-11-29)
        if (r == 1 || r == 3) g_ootRealBiggoron = r == 3 && sent == "Weapon_Sword_Biggoron";
        spdlog::info("tools: OoT's sword -> {}: {}", sent,
                     r == 3 ? "equipped by OoT itself" : r == 1 ? "equipped" : r == 0 ? "refused (not owned?)" : "no answer");
        return;
    }
    if (!player || !g_engaged || !g_guestAlive || g_linkChild) return;
    auto* w = player->GetEquippedObject(false);
    auto* weap = w ? w->As<RE::TESObjectWEAP>() : nullptr;
    std::string want;
    if (weap && (weap->IsTwoHandedSword() || weap->IsTwoHandedAxe())) want = "Weapon_Sword_Biggoron";
    else if (weap && weap->IsMelee()) want = "Weapon_Sword_Master";
    if (want.empty() || want == sent || want == refused) return;
    if (ootshop::WantsPad()) return;  // the shop waits on its own requests
    if (itemmenu::RequestEquip(want.c_str())) {
        sent = want;
        refused.clear();
        waiting = true;
    }
}

// What young Link can't do (user, 2026-11-29: "add in some function the stops child link from equipping 2h weapons or
// riding horses in skyrim"; OoT's child can't hold the Biggoron Sword or the Megaton Hammer, nor ride Epona): while he
// is the child, a two-handed weapon in Skyrim's hands (greatsword, battleaxe, warhammer, crossbow) is unequipped at
// once, and if he is on a horse anyway (mounted another way than the A button, which refuses horses for him) he is
// taken off it with the engine's dismount. A message says why (once per second at most).
void ChildLimitsTick(RE::PlayerCharacter* player) {
    if (!player || !g_linkChild || !g_engaged || player->IsDead()) return;
    static Clock::time_point lastNote{}, lastDismount{};
    const auto now = Clock::now();
    auto note = [&](const char* text) {
        if (now - lastNote < std::chrono::seconds(1)) return;
        lastNote = now;
        RE::SendHUDMessage::ShowHUDMessage(text, nullptr, false);
    };
    for (const bool left : {false, true}) {
        auto* weap = player->GetEquippedObject(left) ? player->GetEquippedObject(left)->As<RE::TESObjectWEAP>() : nullptr;
        if (!weap || !(weap->IsTwoHandedSword() || weap->IsTwoHandedAxe() || weap->IsCrossbow())) continue;
        if (auto* eq = RE::ActorEquipManager::GetSingleton()) {
            eq->UnequipObject(player, weap);
            spdlog::info("child limits: young Link can't use {} (two-handed): unequipped", weap->GetName());
            note("Young Link is too small for two-handed weapons.");
        }
    }
    if (player->IsOnMount() && now - lastDismount > std::chrono::seconds(1)) {
        lastDismount = now;
        if (auto fn = EngineDismount()) {
            fn(player);
            spdlog::info("child limits: young Link on a horse: dismounted");
        }
        note("Young Link is too small to ride a horse.");
    }
}

// OoT's shield (R) is Skyrim's block (user, 2026-11-28: "child link still cannot block he does a crouch like animation
// instead"): nothing turned OoT's R into a Skyrim block - Link only looked guarded (OoT's own pose; child Link's crouch
// behind the Deku Shield is OoT's). While the reader's R bit has been up 0.1 s (it blips during tool use) and a Skyrim
// shield is equipped, the player blocks (blockStart; the weapon drawn first, as Skyrim blocks only with it out), and
// stops when R is let go. Both ages; not while a tool owns the hands.
// The shield stops what comes at it from the front (user, 2026-11-29: "when link holds up his shield it doesnt block
// certain damage types, seeming only blocks weapon melee attacks"): Skyrim's block only takes melee hits, so while the
// shield is up a physical projectile - arrows, bolts, and thrown missiles / grenades that carry no spell - inside 220
// units, in front of Link (within 75 degrees of his facing), coming toward him and not his own, is stopped there
// (Projectile::Kill). Spells, flames, frost and dragon breath (cones, beams, spell missiles) pass: "that should be
// exclusive to the mirror shield when we add that in" (user, 2026-11-29). Each stop costs stamina ("when it blocks
// stuff like arrows it should drain stamina also"): 10 + the shot's damage x 0.5, as a Skyrim block costs; without
// that much stamina the arrow gets through.
void ShieldStopProjectiles(RE::PlayerCharacter* player) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !player) return;
    const RE::NiPoint3 me = player->GetPosition();
    const float yaw = player->GetAngleZ();
    const RE::NiPoint3 fwd{std::sin(yaw), std::cos(yaw), 0.0f};
    static int logged = 0;
    static std::vector<std::pair<RE::FormID, Clock::time_point>> stopped;  // a killed one can linger a frame: charged once
    const auto now = Clock::now();
    std::erase_if(stopped, [&](const auto& e) { return now - e.second > std::chrono::seconds(2); });
    tes->ForEachReferenceInRange(player, 260.0f, [&](RE::TESObjectREFR* r) {
        if (!r) return RE::BSContainer::ForEachResult::kContinue;
        switch (r->GetFormType()) {
            case RE::FormType::ProjectileArrow: case RE::FormType::ProjectileMissile: case RE::FormType::ProjectileGrenade:
                break;  // (flames, cones, beams: always spells or breath - the Mirror Shield's, later)
            default:
                return RE::BSContainer::ForEachResult::kContinue;
        }
        auto* proj = static_cast<RE::Projectile*>(r);
        auto& rt = proj->GetProjectileRuntimeData();
        if (auto shooter = rt.shooter.get(); shooter && shooter.get() == player) return RE::BSContainer::ForEachResult::kContinue;
        if (rt.spell) {  // a spell: only the Mirror Shield takes those (src/mirror_shield.inl: bounced or absorbed)
            if (mirrorshield::CatchProjectile(player, proj)) stopped.emplace_back(proj->GetFormID(), now);
            return RE::BSContainer::ForEachResult::kContinue;
        }
        if (std::any_of(stopped.begin(), stopped.end(), [&](const auto& e) { return e.first == proj->GetFormID(); }))
            return RE::BSContainer::ForEachResult::kContinue;
        const RE::NiPoint3 p = proj->GetPosition();
        RE::NiPoint3 d{p.x - me.x, p.y - me.y, 0.0f};
        const float dist = d.Length();
        if (dist > 220.0f || p.z < me.z - 30.0f || p.z > me.z + 160.0f) return RE::BSContainer::ForEachResult::kContinue;
        if (dist > 1.0f && (d.x * fwd.x + d.y * fwd.y) / dist < 0.26f) return RE::BSContainer::ForEachResult::kContinue;
        const RE::NiPoint3 v = rt.linearVelocity;
        if (v.x * -d.x + v.y * -d.y + v.z * (me.z + 80.0f - p.z) <= 0.0f && v.Length() > 1.0f)
            return RE::BSContainer::ForEachResult::kContinue;  // going away
        if (deflect::TryReflect(player, proj)) {  // a timed block: back at the shooter, no stamina (shield_deflect.inl)
            stopped.emplace_back(proj->GetFormID(), now);
            return RE::BSContainer::ForEachResult::kContinue;
        }
        auto* av = player->AsActorValueOwner();
        const float cost = 10.0f + 0.5f * std::max(0.0f, rt.weaponDamage);
        const float stamina = av ? av->GetActorValue(RE::ActorValue::kStamina) : 0.0f;
        if (stamina < cost) {
            if (logged++ < 20) spdlog::info("guard: {} gets past the shield (stamina {:.0f} < {:.0f})", proj->GetDisplayFullName(), stamina, cost);
            return RE::BSContainer::ForEachResult::kContinue;
        }
        av->DamageActorValue(RE::ActorValue::kStamina, cost);
        proj->Kill();
        stopped.emplace_back(proj->GetFormID(), now);
        if (logged++ < 20)
            spdlog::info("guard: the shield stops {} ({:.0f} u ahead), -{:.0f} stamina", proj->GetDisplayFullName(), dist, cost);
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

// LT is the shield only (user, 2026-11-30: "make it so lt doesnt draw the sword and shield in skyrim, just the shield.
// for 2h weapons since there is no shield it would just activate z targeting"). OoT's guard (the remake's ZL holds the
// shield up as it Z-targets) drew Skyrim's whole weapon, and Link's model showed the sword in hand with the shield.
// Skyrim only blocks with the weapon out, so it is still drawn underneath, but while the guard is up and the sword
// wasn't out before it (and no swing since), Link keeps the sword on his back and only the shield comes to his arm
// (UpdateLinkGear), the OoT sword sync leaves it alone (the shield hand's grip can read as "sword out"), and on letting
// go the weapon Skyrim drew for the block goes back. A two-hander (no shield): no block, no draw - only the Z-target.
bool g_guardNoSword = false;   // OoT's guard is up (any weapon) and the sword stays away: no sword draw from it
bool g_shieldOnly = false;     // ...and a Skyrim shield is equipped: the shield on Link's arm, the sword on his back
Clock::time_point g_guardEndAt{};
bool GuardNoSword() {          // incl. 0.5 s after the guard, while OoT lowers the shield (its grip still reads "out")
    if (!g_engaged || !g_guestAlive) return false;  // (GuardTick runs only while following)
    return g_guardNoSword || (g_guardEndAt.time_since_epoch().count() != 0 && Clock::now() - g_guardEndAt < std::chrono::milliseconds(500));
}
bool ShieldOnly() { return g_shieldOnly && g_engaged && g_guestAlive; }

void GuardTick(RE::PlayerCharacter* player, float dt) {
    static bool blocking = false;
    static bool drewForGuard = false;   // this guard drew Skyrim's weapon (it goes back when the guard ends)
    static bool wasUp = false;
    static bool swordBefore = false;    // the sword was out when the guard went up
    static float held = 0.0f;
    static Clock::time_point lastSend{}, upAt{};
    namespace af = ootbridge::guest_action_flags;
    const bool r = player && g_engaged && g_guestAlive && !player->IsDead() &&
                   (g_guest.status & ootbridge::guest_status::kAction) && (g_guest.actionFlags & af::kGuard);
    held = r ? held + dt : 0.0f;
    auto* left = player ? player->GetEquippedObject(true) : nullptr;
    const bool shield = left && left->IsArmor();
    // a talk focus (plugin.cpp Settings::talkFocus) never blocks: OoT's ZL is held back by the reader, and the guard
    // flag of the press before the hold starts is ignored
    const bool up = r && !OwnsSwing() && !ChildToolInHand() && !(g_lock.active && g_lock.talk);
    const auto now = Clock::now();
    if (up && !wasUp) {
        upAt = now;
        // the sword's state before the guard: OoT's own when known, else Skyrim's (young Link's isn't always known)
        const bool known = (g_guest.status & ootbridge::guest_status::kAction) && (g_guest.actionFlags & af::kSwordKnown);
        swordBefore = known ? (g_guest.actionFlags & af::kSwordOut) != 0
                            : (player->AsActorState()->IsWeaponDrawn() && !drewForGuard);
    }
    wasUp = up;
    // a swing while the shield is up (B with the guard held) brings the sword out for real
    const bool swungSince = up && g_lastSwing.time_since_epoch().count() != 0 && g_lastSwing >= upAt;
    const bool noSword = up && !swordBefore && !swungSince && !g_attackPending;
    if (g_guardNoSword && !noSword) g_guardEndAt = swungSince ? Clock::time_point{} : now;
    if (!g_guardNoSword && noSword) {
        g_guardEndAt = {};
        spdlog::info("guard: shield up, sword stays away ({})", shield ? "shield only" : "no shield: Z-target only");
    }
    g_guardNoSword = noSword;
    g_shieldOnly = noSword && shield;
    const bool raised = up && shield;
    deflect::NoteGuard(raised);  // the raise's moment, undebounced: a timed block (src/shield_deflect.inl)
    const bool want = held >= 0.1f && raised;
    if (!up && drewForGuard && !blocking) {
        // the guard is over: the weapon drawn only to block goes back, unless Link swung or OoT has its sword out now
        drewForGuard = false;
        const bool known = g_guestAlive && (g_guest.status & ootbridge::guest_status::kAction) && (g_guest.actionFlags & af::kSwordKnown);
        const bool ootOut = known && (g_guest.actionFlags & af::kSwordOut) && !GuardNoSword();
        const bool swung = g_lastSwing.time_since_epoch().count() != 0 && g_lastSwing >= upAt;
        if (player && !swung && !ootOut && !g_attackPending && player->AsActorState()->IsWeaponDrawn()) {
            player->DrawWeaponMagicHands(false);
            spdlog::info("guard: shield down -> the weapon drawn for the block goes back");
        }
    }
    if (want) {
        if (!player->AsActorState()->IsWeaponDrawn()) {
            if (now - lastSend > std::chrono::milliseconds(400)) {
                player->DrawWeaponMagicHands(true);
                lastSend = now;
                if (!swordBefore) drewForGuard = true;
                spdlog::info("guard: OoT's shield up -> drawing Skyrim's weapon to block{}",
                             g_shieldOnly ? " (Link's sword stays on his back)" : "");
            }
            return;
        }
        if (!blocking || (!player->IsBlocking() && now - lastSend > std::chrono::milliseconds(300))) {
            player->NotifyAnimationGraph("blockStart");
            lastSend = now;
            if (!blocking) spdlog::info("guard: OoT's shield up -> Skyrim block");
            blocking = true;
        }
        ShieldStopProjectiles(player);
    } else if (blocking) {
        if (player) player->NotifyAnimationGraph("blockStop");
        blocking = false;
        spdlog::info("guard: shield down -> block ends");
    }
}

// The aim view's last ray (2026-11-28: "boomerang still doesnt have proper aiming"): the aim camera closes the
// moment RT is let go, before the tools run that frame, so a release throw or shot found no aim and went along
// Link's heading. Kept every frame while aiming; good for 0.3 s after the view closes.
RE::NiPoint3 g_aimRayO{}, g_aimRayD{};
Clock::time_point g_aimRayAt{};
void NoteAimRay() {
    RE::NiPoint3 o, d;
    if (aimcam::Aiming() && aimcam::CameraRay(o, d)) {
        g_aimRayO = o;
        g_aimRayD = d;
        g_aimRayAt = Clock::now();
    }
}
bool AimRay(RE::NiPoint3& o, RE::NiPoint3& d) {
    if (aimcam::Aiming() && aimcam::CameraRay(o, d)) return true;
    if (Clock::now() - g_aimRayAt > std::chrono::milliseconds(300)) return false;
    o = g_aimRayO;
    d = g_aimRayD;
    return true;
}

RE::NiPoint3 AimDirection(RE::PlayerCharacter* player, const RE::NiPoint3& origin) {
    if (auto* t = LockedOn()) {  // the Z-target first (LockedOn)
        RE::NiPoint3 d = LockPoint(t) - origin;
        if (d.Unitize() > 1.0f) return d;
    }
    RE::NiPoint3 camO, camD;
    if (AimRay(camO, camD)) {
        float hit = 3000.0f;
        const float f = RayHit(player, camO, camO + camD * 3000.0f);
        if (f <= 1.0f) hit = std::max(60.0f, f * 3000.0f);
        RE::NiPoint3 d = camO + camD * hit - origin;
        if (d.Unitize() > 1.0f) return d;
    }
    const float heading = player->GetAngleZ();
    float pitch = 0.0f;
    if (aimcam::Aiming() && g_guestAlive && (g_guest.status & ootbridge::guest_status::kCameraPitch)) pitch = std::clamp(-g_guest.cameraPitch, -1.2f, 1.2f);
    return {std::sin(heading) * std::cos(pitch), std::cos(heading) * std::cos(pitch), -std::sin(pitch)};
}

RE::NiPoint3 HandPos(RE::PlayerCharacter* player, const char* joint) {
    if (auto* j = LinkJoint(joint)) return j->world.translate;
    return player->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 70.0f} + Forward(player) * 25.0f;
}

// The nearest actor (not Link, not dead) within `radius` of p.
RE::Actor* ActorNear(RE::PlayerCharacter* player, const RE::NiPoint3& p, float radius) {
    auto* lists = RE::ProcessLists::GetSingleton();
    RE::Actor* best = nullptr;
    float bestD = radius;
    if (!lists) return nullptr;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* a = ptr.get();
        if (!a || a == player || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded() || a->IsPlayerTeammate()) continue;
        auto ap = a->GetPosition();
        const float h = std::clamp(ActorHeight(a), 20.0f, 300.0f);
        ap.z = std::clamp(p.z, ap.z, ap.z + h);  // nearest point on its height
        const float d = (ap - p).Length();
        if (d < bestD) {
            bestD = d;
            best = a;
        }
    }
    return best;
}

// -- slingshot
bool g_slingOut = false;
long long g_slingSinceNs = 0;
Clock::time_point g_slingLastUse{}, g_slingFireAt{}, g_slingDownAt{};
Clock::time_point g_slingShotAt{};  // the last seed's moment (item_models: the shoot and reload clips)
struct Seed {
    RE::NiPoint3 pos, dir;
    float travelled = 0.0f;
};
std::vector<Seed> g_seeds;

void PutSlingAway(const char* why) {
    if (!g_slingOut) return;
    g_slingOut = false;
    g_slingFireAt = {};
    spdlog::info("tools: slingshot put away ({})", why);
}

void FireSeed(RE::PlayerCharacter* player) {
    const RE::NiPoint3 o = HandPos(player, "Weapon_R");
    const RE::NiPoint3 d = AimDirection(player, o);
    g_seeds.push_back({o, d, 0.0f});
    g_slingLastUse = Clock::now();
    g_slingShotAt = g_slingLastUse;
    ToolSound("SE_Weapon_Range_SlingShot_Release_00");
    spdlog::info("tools: slingshot fires a Deku Seed (dir {:.2f} {:.2f} {:.2f})", d.x, d.y, d.z);
}

void SeedsFrame(RE::PlayerCharacter* player, float dt) {
    for (std::size_t i = 0; i < g_seeds.size();) {
        auto& s = g_seeds[i];
        const float step = kSeedSpeed * dt;
        const RE::NiPoint3 next = s.pos + s.dir * step;
        bool done = false;
        if (auto* a = ActorNear(player, next, 45.0f)) {
            const bool hostile = a->IsHostileToActor(player);
            if (auto hitFn = EngineMeleeHit(); hitFn && !hostile) {
                hitFn(player, a, nullptr, false);  // a neutral one: a real (crime) hit
            } else if (hostile) {
                a->DoDamage(0.5f * MeleeDamage(player), player, false);
            }
            // the seed's own hit (user, 2026-11-27: "deku seeds should have there own custom effect that staggers
            // enemies"): a burst with an impact crack where it strikes, and a stagger thrown away from the shot
            SpawnExplosion(player, kExplDustMedSound, next);
            const float hitFrom = std::atan2(-s.dir.x, -s.dir.y) - a->GetAngleZ();  // where the shot came from
            float rel = std::fmod(hitFrom, 6.2831853f);
            if (rel < 0.0f) rel += 6.2831853f;
            const bool big = IsBoss(a) || ActorHeight(a) > 250.0f;  // bosses and giants barely flinch
            a->SetGraphVariableFloat("staggerDirection", rel / 6.2831853f);
            a->SetGraphVariableFloat("staggerMagnitude", big ? 0.15f : 0.6f);
            a->NotifyAnimationGraph("staggerStart");
            spdlog::info("tools: Deku Seed hits {} (stagger {:.2f}{})", a->GetName(), big ? 0.15f : 0.6f, big ? ", big" : "");
            done = true;
        } else if (RayHit(player, s.pos, next) <= 1.0f) {
            SpawnExplosion(player, kExplDustMedSound, next);  // the seed shatters with a crack
            done = true;
        }
        s.pos = next;
        s.travelled += step;
        if (done || s.travelled > kSeedRange) {
            g_seeds.erase(g_seeds.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

// -- boomerang
struct Boomerang {
    int phase = 0;  // 0 in hand / away, 1 out, 2 coming back
    RE::NiPoint3 pos{}, dir{};
    float out = 0.0f, spin = 0.0f;
    RE::ActorHandle target, hit;
    RE::ObjectRefHandle item;
    // the curved flight (user, 2026-11-29: "the boomerang shouldnt ever launch straight at an enemy, it should take a
    // curved path to it like it does in oot or like an actual boomerang"): a quadratic curve from the hand to the target
    // (or the aim point), bowed out to Link's right; back to the hand on a curve bowed the same way (an oval loop)
    RE::NiPoint3 from{}, end{}, side{};
    float t = 0.0f;
    RE::NiPoint3 lastCut{};   // where it last cut grass / broke things (every kBoomCutStep units of its flight)
    bool cutStarted = false;
} g_boom;
// The boomerang cuts grass and breaks breakables along its flight, as OoT's does (user, 2026-12-01: "also apply the grass
// fix to the boomerang" - "well apply both fixes to the boomerang"): a sweep all round it every kBoomCutStep units.
constexpr float kBoomCutStep = 45.0f, kBoomCutRadius = 70.0f;

// The boomerang's curve: from -> to, bowed out by `side` x 35% of the distance; the point at t (0..1) and its length.
RE::NiPoint3 BoomCurve(const RE::NiPoint3& from, const RE::NiPoint3& to, const RE::NiPoint3& side, float t, float& len) {
    const float dist = (to - from).Length();
    const RE::NiPoint3 ctrl = (from + to) * 0.5f + side * (0.35f * dist);
    len = std::max(1.0f, (ctrl - from).Length() + (to - ctrl).Length());
    const float u = 1.0f - t;
    return from * (u * u) + ctrl * (2.0f * u * t) + to * (t * t);
}
Clock::time_point g_boomShowUntil{};
bool g_boomAiming = false;  // RT held with the boomerang and the aim view up (item_models: the charge pose)
bool BoomerangAiming() { return g_boomAiming; }

void ThrowBoomerang(RE::PlayerCharacter* player) {
    if (g_boom.phase != 0) return;
    g_boom = {};
    g_boom.phase = 1;
    g_boom.pos = HandPos(player, "Weapon_L");
    g_boom.dir = AimDirection(player, g_boom.pos);
    if (auto* t = LockedOn()) g_boom.target = t->GetHandle();
    g_boom.from = g_boom.pos;
    {  // where it curves to: the aim point (first surface on the aim line, within range)
        const float range = kBoomerangRange * 0.9f;
        const float f = RayHit(player, g_boom.pos, g_boom.pos + g_boom.dir * range);
        g_boom.end = g_boom.pos + g_boom.dir * (f <= 1.0f ? std::max(120.0f, f * range) : range);
    }
    RE::NiPoint3 side = g_boom.dir.Cross(RE::NiPoint3{0.0f, 0.0f, 1.0f});  // Link's right of the throw
    if (side.Unitize() < 1e-3f) side = RE::NiPoint3{1.0f, 0.0f, 0.0f};
    g_boom.side = side;
    g_boom.t = 0.0f;
    g_boom.cutStarted = false;
    PlayLinkVoice("nut_throw");
    spdlog::info("tools: boomerang thrown{}", g_boom.target.get() ? " at the Z-target" : "");
    PlayChildShot("Child_Boomerang_Throw");
}

void BoomerangFrame(RE::PlayerCharacter* player, float dt) {
    auto& b = g_boom;
    if (b.phase == 0) return;
    // OoT's pickups it passes ride along (it keeps flying, so one throw can bring back several)
    if (const int n = ootdrops::GrabNear(b.pos, 60.0f, kCarrierBoom); n > 0)
        spdlog::info("tools: boomerang grabs {} OoT pickup(s)", n);
    ootdrops::CarryTo(kCarrierBoom, b.pos);
    if (!b.cutStarted || (b.pos - b.lastCut).Length() >= kBoomCutStep) {
        b.cutStarted = true;
        b.lastCut = b.pos;
        ootgrass::QueueBlast(b.pos, kBoomCutRadius, 6);
        ootsmash::QueueBlast(b.pos, kBoomCutRadius, 6);
    }
    b.spin += dt * 25.0f;
    g_boomShowUntil = Clock::now() + std::chrono::milliseconds(400);
    const float step = kBoomerangSpeed * dt;
    if (b.phase == 1) {
        if (auto t = b.target.get(); t && !t->IsDead()) b.end = LockPoint(t.get());  // the curve ends on the Z-target
        float len = 1.0f;
        (void)BoomCurve(b.from, b.end, b.side, b.t, len);
        b.t = std::min(1.0f, b.t + step / len);
        const RE::NiPoint3 next = BoomCurve(b.from, b.end, b.side, b.t, len);
        if (RE::NiPoint3 d = next - b.pos; d.Unitize() > 1e-3f) b.dir = d;
        bool turn = b.t >= 1.0f || b.out + step > kBoomerangRange || RayHit(player, b.pos, next) <= 1.0f;
        if (!turn) {
            if (auto* a = ActorNear(player, next, 55.0f)) {
                const bool hostile = a->IsHostileToActor(player);
                // OoT's boomerang stuns some enemies and only hurts the rest (user, 2026-11-29: "i would actually prefer
                // it does damage to actors and paralyzes creatures"): creatures - animals, monsters, undead, Dwemer - are
                // stunned with a light hit; people (ActorTypeNPC), bosses and giant-sized ones (giants, mammoths,
                // dragons) take a harder hit and a flinch, no stun
                const bool stuns = !a->HasKeywordString("ActorTypeNPC") && !IsBoss(a) && ActorHeight(a) <= kBigHeight;
                if (hostile) a->DoDamage((stuns ? 0.25f : 0.6f) * MeleeDamage(player), player, false);
                if (stuns) {
                    StunActor(a);
                } else {
                    a->SetGraphVariableFloat("staggerMagnitude", 0.3f);
                    a->NotifyAnimationGraph("staggerStart");
                }
                spdlog::info("tools: boomerang hits {} ({})", a->GetName(), stuns ? "stunned" : "damage only");
                turn = true;
            }
        }
        if (!turn && !b.item.get()) {  // a loose item it passes comes back with it
            if (auto* tes = RE::TES::GetSingleton()) {
                RE::TESObjectREFR* found = nullptr;
                tes->ForEachReferenceInRange(player, b.out + 200.0f, [&](RE::TESObjectREFR* r) {
                    if (!found && r && Grabbable(r) && (r->GetPosition() - next).Length() < 50.0f) found = r;
                    return RE::BSContainer::ForEachResult::kContinue;
                });
                if (found) {
                    b.item = found->GetHandle();
                    spdlog::info("tools: boomerang grabs {}", found->GetName());
                    turn = true;
                }
            }
        }
        b.pos = next;
        b.out += step;
        if (turn) {
            b.phase = 2;
            b.from = b.pos;  // the way back starts here, curving the same way round
            b.t = 0.0f;
        }
    } else {
        const RE::NiPoint3 hand = HandPos(player, "Weapon_L");
        float len = 1.0f;
        // back bowed the other way round, so out and back make a loop
        (void)BoomCurve(b.from, hand, b.side * -1.0f, b.t, len);
        b.t = std::min(1.0f, b.t + step / len);
        const RE::NiPoint3 next = BoomCurve(b.from, hand, b.side * -1.0f, b.t, len);
        const float dist = (hand - next).Length();
        b.pos = next;
        if (auto it = b.item.get()) it->SetPosition(b.pos);
        if (dist <= step + 20.0f) {
            if (const int n = ootdrops::Deliver(kCarrierBoom); n > 0)
                spdlog::info("tools: boomerang brings back {} OoT pickup(s)", n);
            if (auto it = b.item.get(); it && Grabbable(it.get())) {
                const int count = std::max(1, static_cast<int>(it->extraList.GetCount()));
                spdlog::info("tools: boomerang brings back {} x{}", it->GetName(), count);
                player->PickUpObject(it.get(), count, false, true);
            }
            b.phase = 0;
            g_boomShowUntil = Clock::now() + std::chrono::milliseconds(600);
            g_boomHoldUntil = Clock::now() + std::chrono::milliseconds(3500);
            spdlog::info("tools: boomerang caught");
            PlayChildShot("Child_Boomerang_Catch");
        }
    }
}

// -- Deku Stick
bool g_stickHeld = false;
Clock::time_point g_stickLastUse{};

void PutStickAway(const char* why) {
    if (!g_stickHeld) return;
    g_stickHeld = false;
    spdlog::info("tools: Deku Stick put away ({})", why);
}

Clock::time_point g_childBusyAt{};  // a child tool last in hand / in flight (ChildToolBusy, below)
// An OoT sword swing puts child Link's slingshot / stick away (the "sword out" flag that used to do it is masked
// while a child tool is busy, 2026-11-29).
void PutChildToolsAway(const char* why) {
    PutSlingAway(why);
    PutStickAway(why);
    // the caught boomerang's hold ends too, and the sword shows at once (2026-11-30)
    g_boomHoldUntil = {};
    if (g_boom.phase == 0) g_boomShowUntil = {};
    g_childBusyAt = {};
}

void StickImpact(RE::PlayerCharacter* player) {
    g_stickLastUse = Clock::now();
    const SwingScan scan = ScanSwing(player, ootbridge::guest_action::kSlash);
    auto targets = scan.hostile;
    targets.insert(targets.end(), scan.neutrals.begin(), scan.neutrals.end());
    if (targets.empty()) return;
    const float extra = MeleeDamage(player);
    auto hitFn = EngineMeleeHit();
    for (auto [a, dist] : targets) {
        if (hitFn) {
            hitFn(player, a, nullptr, false);
        } else if (a->IsHostileToActor(player)) {
            a->DoDamage(extra, player, false);
        }
        if (!a->IsDead()) a->DoDamage(extra, player, false);
        a->SetGraphVariableFloat("staggerMagnitude", 0.5f);
        a->NotifyAnimationGraph("staggerStart");
    }
    spdlog::info("tools: Deku Stick hits {} - and breaks", targets.size());
    SpawnExplosion(player, kExplDust, targets.front().first->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 60.0f});
    g_stickHeld = false;
    if (!itemmenu::RequestAddCount("DekuStick", -1)) spdlog::info("tools: Deku Stick count not changed (reader busy)");
}

bool SlingShown() { return g_slingOut; }
// The slingshot's clips on child Link (item_models.inl SlingOverlay; 2026-11-28 "child links slingshot has no
// animations"): 1 raised and aimed (t = seconds since RT went down; held after RT is let go until the seed leaves),
// 2 the shot and reload (t = seconds since the seed left), 0 none.
int SlingAnim(float& t) {
    if (!g_slingOut || !g_linkChild) return 0;
    const auto now = Clock::now();
    if (g_slingShotAt.time_since_epoch().count() != 0 && now - g_slingShotAt < std::chrono::milliseconds(1500)) {
        t = std::chrono::duration<float>(now - g_slingShotAt).count();
        return 2;
    }
    if (g_slingDownAt.time_since_epoch().count() != 0) {
        t = std::chrono::duration<float>(now - g_slingDownAt).count();
        return 1;
    }
    if (g_slingFireAt.time_since_epoch().count() != 0) {  // let go, the seed about to leave: still drawn back
        t = 0.6f;
        return 1;
    }
    return 0;
}
bool BoomerangInHand() { return g_boom.phase == 0 && (g_boomOut || Clock::now() < g_boomShowUntil); }
// Child Link readying the boomerang or the slingshot (RT held, through the shot): OoT plays the remake's charge clips
// there, which crouch him (Boomerang_Charge / Sling_Attack_Charge: hips 7 cm under Wait's, knees bent ~56 deg against
// ~18) - 2026-11-29: "young link is doing a crouch before he throws his boomerang or shoots his slingshot". item_models.inl
// stands his legs up (ChildAimStandOverlay) while this holds.
bool ChildAimStand() {
    if (!g_linkChild) return false;
    if (g_boomOut || g_boomAiming) return true;
    float t = 0.0f;
    const int sling = SlingAnim(t);
    return sling == 1 || (sling == 2 && t < 0.6f);
}
const Boomerang& BoomerangState() { return g_boom; }
const std::vector<Seed>& Seeds() { return g_seeds; }
bool StickHeld() { return g_stickHeld; }
// The sword button with the Deku Stick out (user, 2026-11-29: "deku sticks not functioning properly they do basically
// nothing in game"): OoT's stick swing never lit the reader's sword hitbox, so nothing ever landed. The press swings:
// the whoosh now, the hit 250 ms on (StickImpact; one per 400 ms).
// Since 2026-11-29 RT too (OoT swings the stick on its item button; the log of the 02:04 run had no swing at all), and
// each swing is the remake's overhead slam (DekuStick_Attack_Vertical1) over his upper body, the hit 400 ms in where
// the stick comes down; one swing per 550 ms.
Clock::time_point g_stickSwingAt{}, g_stickLastSwing{};
void OnStickSwing(const char* how) {
    const auto now = Clock::now();
    if (!g_stickHeld || now - g_stickLastSwing < std::chrono::milliseconds(550)) return;
    g_stickLastSwing = now;
    g_stickLastUse = now;
    g_stickSwingAt = now + std::chrono::milliseconds(400);
    static int alt = 0;
    ToolSound(alt++ % 2 ? "SE_DekuStick_AttackWoosh_01" : "SE_DekuStick_AttackWoosh_00");
    PlayChildShot("Child_DekuStick_Attack_Vertical1_AdvanceZero");
    spdlog::info("tools: Deku Stick slam ({})", how);
}
void OnStickButton() { OnStickSwing("sword button"); }
bool ChildToolInHand() { return g_stickHeld || g_slingOut; }
// While this holds, OoT's "sword out" is ignored for child Link (plugin.cpp: the reader's grip check reads a tool in
// his hand as the sword). 2026-11-30 ("child link not drawing weapon on skyrim side"): only a tool really in his hand or
// in flight counts now, with a 0.4 s tail - the caught boomerang's 3.5 s hold and the 1 s tail hid the sword through
// the slashes after each catch (02:18 log: "put away his sword" three times after each catch, the sword never in hand).
const char* ChildToolWhy() {
    if (g_stickHeld) return "Deku Stick out";
    if (g_slingOut) return "slingshot out";
    if (g_boomOut || g_boomAiming) return "boomerang readied";
    if (g_boom.phase != 0) return "boomerang flying";
    for (const auto& b : g_bombs)
        if (!b.thrown) return b.chu ? "bombchu in hand" : "bomb in hand";
    return nullptr;
}
bool ChildToolBusy() {
    const auto now = Clock::now();
    if (ChildToolWhy()) g_childBusyAt = now;
    return g_childBusyAt.time_since_epoch().count() != 0 && now - g_childBusyAt < std::chrono::milliseconds(400);
}

// The Skyrim-side Business Scrub shop (scrub_shop.inl assigns it): opened by RT while the seed is on RT.
std::function<void()> g_openScrubShop;
// The Skyrim-side ocarina (ocarina.inl assigns it): opened by RT while the Ocarina is on RT.
std::function<void()> g_openOcarina;
// Any other Skyrim-side RT item (assigned by whoever adds one, e.g. the lock-on session's Health / Magicka potions,
// 2026-11-27): onRt() = one is on RT now; use() on the RT press (the bow / hammer are put away first); clear() when
// OoT's own RT moves to a real item (OoT's menu). Unassigned = none.
struct SkyrimRtItem {
    std::function<bool()> onRt;
    std::function<void(RE::PlayerCharacter*)> use;
    std::function<void()> clear;
};
SkyrimRtItem g_skyrimRt;

// Called once per frame after itemmenu::Tick. inEvent: OoT is in a cutscene/event.
// Skyrim's own crosshair hidden while following (user, 2026-11-27: "skyrim crosshair overlapping with bow UI"). Its clips in the HUD movie (vanilla and SkyUI names) go to alpha 0; re-sent every 0.25 s while hidden, as
// Skyrim's HUD sets it again on its own state changes; back to 100 once.
void HideSkyrimCrosshair(bool hide) {
    static int shown = -1;  // -1 unknown, 0 hidden, 1 shown
    static Clock::time_point last{};
    const auto now = Clock::now();
    if (hide ? (shown == 0 && now - last < std::chrono::milliseconds(250)) : shown == 1) return;
    shown = hide ? 0 : 1;
    last = now;
    if (auto* tasks = SKSE::GetTaskInterface()) {
        tasks->AddUITask([hide]() {
            auto* ui = RE::UI::GetSingleton();
            auto hud = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
            if (!hud || !hud->uiMovie) return;
            const RE::GFxValue alpha(hide ? 0.0 : 100.0);
            static bool reported = false;
            std::string found;
            for (const char* clip : {"_root.HUDMovieBaseInstance.Crosshair", "_root.HUDMovieBaseInstance.CrosshairInstance",
                                     "_root.HUDMovieBaseInstance.CrosshairAlert"}) {
                RE::GFxValue v;
                if (hud->uiMovie->GetVariable(&v, clip) && !v.IsUndefined()) found += std::string(" ") + clip;
                hud->uiMovie->SetVariable((std::string(clip) + "._alpha").c_str(), alpha);
            }
            if (!reported && hide) {
                reported = true;
                spdlog::info("crosshair: Skyrim's crosshair hidden; clips found:{}", found.empty() ? " none" : found);
            }
        });
    }
}

void Tick(RE::PlayerCharacter* player, bool loaded, bool inEvent) {
    const auto now = Clock::now();
    // Whenever following (2026-11-28: tied to aimcam::Aiming() it never hid - OoT's aim camera didn't engage while the bow
    // was drawn, so Skyrim's crosshair sat over OoT's bow UI). Activation prompts are separate HUD clips and stay.
    HideSkyrimCrosshair(g_engaged);
    int presses = rtPresses.exchange(0);
    if (presses > 0) g_lastRtPress = Clock::now();
    if (ootlift::TakeRT(presses)) presses = 0;  // carrying a pot / barrel: RT throws it (lift_throw.inl)
    static bool settingsRead = false;
    if (!settingsRead) {
        settingsRead = true;
        LoadToolSettings();
    }
    static Clock::time_point lastTick = now;
    const float dt = std::clamp(std::chrono::duration<float>(now - lastTick).count(), 0.0f, 0.1f);
    lastTick = now;
    if (!player || !loaded) return;

    // Remember the player's own bow (for the next time we have to pick one)
    if (!g_bowOurs) {
        if (auto* own = AsBow(player->GetEquippedObject(false))) g_preferredBow = own->GetFormID();
    }

    // On horseback with Epona's steering (epona_ride.inl): OoT's mounted combat - the bow only (2026-11-29, user: "a
    // mounted combat system like the one in oot"). The other RT tools stay off, A stays the spur, arrows fly where the
    // horse camera looks (the right stick) and OoT's reticle shows (oot_hud.inl, MountedAiming).
    const bool mountedBow = player->IsOnMount() && epona::Riding();
    g_mountedBow = mountedBow;
    if (!mountedBow) g_mountedAiming = false;
    const bool following = g_engaged && g_ootHasPad && !player->IsDead() && (!IsSkyrimSeated(player) || mountedBow);
    if (!following) {
        if (g_phase != Phase::kIdle) {
            spdlog::info("bow: follow mode stopped while {}", PhaseName(g_phase));
            g_phase = Phase::kIdle;
            g_wantShot = false;
        }
        Restore(player, "follow mode off");
        g_bowOut = false;
        g_showUntil = {};
        g_pull.active = false;
        g_pullTail.clip = 0;
        g_hook.phase = 0;
        g_boom.phase = 0;
        g_seeds.clear();
        PutStickAway("follow mode off");
        PutSlingAway("follow mode off");
        ReleaseStuns("follow mode off");
        PutHammerAway("follow mode off");
        g_lastPlayerPosValid = false;
        if (g_boots) spdlog::info("tools: follow off: boots state forgotten ({})", BootsName(g_boots));
        g_boots = 0;
        g_lastGroundValid = false;
        return;
    }

    if (inEvent) {
        PutHammerAway("OoT event or cutscene");
        PutStickAway("OoT event or cutscene");
        PutSlingAway("OoT event or cutscene");
    }
    g_stickHeldFwd = g_stickHeld;
    if (PollPadA()) OnPadA();
    const int aPresses = mountedBow ? (g_aPresses.exchange(0), 0) : g_aPresses.exchange(0);  // on horseback A spurs
    // A with a bomb or bombchu in hand (user, 2026-11-26: "the place on ground function doesnt work in skyrim for
    // them"): standing still Link sets it down at his feet, moving he throws it (OoT)
    if (aPresses > 0 && !g_bombs.empty()) {
        spdlog::info("tools: A with {} bomb(s) out", g_bombs.size());
    }
    if (aPresses > 0) {
        for (auto& b : g_bombs) {
            if (b.thrown || b.releaseAt.time_since_epoch().count() != 0) continue;
            b.place = true;  // A sets it down (2026-11-27: "placing bomb on ground still not working"); RT throws
            b.releaseAt = now + std::chrono::milliseconds(b.place ? 300 : static_cast<int>(g_tools.bombThrowDelayMs));
            g_toolBusyUntil = now + std::chrono::milliseconds(1200);
            spdlog::info("tools: A: {} the {}", b.place ? "setting down" : "throwing", b.chu ? "bombchu" : "bomb");
            PlayChildShot(b.chu ? "Child_Lift_Put_BombChu" : "Child_Lift_Put_Bomb");
            if (!b.place) PlayLinkVoice("bomb_throw");
        }
    }
    if (aPresses > 0 && (g_hammerHeld || g_bowOut)) {
        // OoT puts a held item away with A (user, 2026-11-26: "bow is lingering in hand after pressing A": a press
        // while Link still moved was ignored)
        PutHammerAway("A pressed");
        g_fireAt = {};
        PutBowAway(player, "A pressed");
    }
    if (aPresses > 0) {
        PutStickAway("A pressed");
        PutSlingAway("A pressed");
    }
    if (g_ootSword == 1) {
        PutStickAway("OoT Link has his sword out");
        PutSlingAway("OoT Link has his sword out");
    }
    if (g_stickHeld && now - g_stickLastUse > std::chrono::duration<float>(g_tools.hammerHoldSeconds)) PutStickAway("not used for a while");
    if (g_slingOut && !rtHeld.load() && now - g_slingLastUse > std::chrono::duration<float>(g_settings.bowRestoreSeconds)) PutSlingAway("not used for a while");
    if (g_ootSword == 1 && g_bowOut && g_phase == Phase::kIdle) PutBowAway(player, "OoT Link has his sword out");

    // OoT's RT item: only the bow (and the magic arrows, which are the bow) fires the Skyrim bow
    ootbridge::ItemsBlock snap{};
    const bool haveSnap = itemmenu::g_items && itemmenu::Snapshot(snap);
    std::string_view rt = haveSnap ? std::string_view(snap.rtValue) : std::string_view();
    if (const auto put = itemmenu::RtJustPut(); !put.empty()) rt = put;
    const bool bowOnRt =
        g_settings.ootBow && !g_linkChild &&  // OoT's child can't use the bow (left on RT from adult Link)
        (rt == "Bow" || rt == "FireArrow" || rt == "IceArrow" || rt == "LightArrow");
    const bool canShoot = bowOnRt && !inEvent && !itemmenu::WantsPad() && !SkyrimMenuWantsPad();

    // Link holds the bow from the RT press until 0.6 s after the shot / RT let go (OoT keeps aiming that long)
    if (canShoot && presses > 0) {
        auto* inHand = AsBow(player->GetEquippedObject(false));
        g_showBow = inHand ? inHand : PickBow(player);
        PutHammerAway("the bow came out");
        if (!g_bowOut) g_bowSinceNs = NowNs();
        g_bowOut = true;
        g_bowLastUse = now;
    }
    if ((canShoot && (presses > 0 || rtHeld.load())) || g_phase != Phase::kIdle) {
        g_showUntil = now + std::chrono::milliseconds(600);
    }

    {
        static bool rtWas = false;
        const bool rtNow = rtHeld.load();
        if (canShoot && presses > 0) {
            g_rtDownAt = now;
            // the string pulled back (2026-11-29: "firing arrows has sounds but pulling back the bow does not" - the
            // draw sound sat on the old Skyrim-attack path, kDrawing, which this RT path never enters)
            ToolSound("SE_Weapon_Range_Bow_Draw00");
        }
        if (canShoot && rtWas && !rtNow && g_rtDownAt.time_since_epoch().count() != 0) {
            g_fireAt = std::max(now + std::chrono::milliseconds(70), g_rtDownAt + std::chrono::milliseconds(630));
            g_fireRt = std::string(rt);
            g_rtDownAt = {};
        }
        rtWas = rtNow;
        if (g_fireAt.time_since_epoch().count() != 0 && now >= g_fireAt) {
            g_fireAt = {};
            if (canShoot) FireArrow(player, g_fireRt);
        }
        ArrowFrame();
    }

    // the other tools: OoT's RT item, pressed (hookshot: fired when RT is let go, like OoT's bow)
    {
        static bool hookArmed = false;
        // the boomerang as in OoT (2026-11-28: "boomerang doesnt have an aim function"): RT held = Link holds it ready and
        // the aim view comes up (aim_camera.inl, after 0.12 s); let go = thrown at the reticle (a tap: at the Z-target or
        // straight ahead, as before)
        static bool boomArmed = false;
        const bool toolsOk = g_tools.on && haveSnap && !inEvent && !itemmenu::WantsPad() && !SkyrimMenuWantsPad() &&
                             !mountedBow;  // on Epona only the bow (OoT)
        // OoT's RT moved to a real item meanwhile (OoT's own menu): the seed / Ocarina / Thu'um / potion is off
        // Skyrim's RT too. Only on a CHANGE to a real item (2026-11-27, user: the scrub shop "doesn't open"): right
        // after one is chosen, the reader's snapshot still shows the old RT item for up to ~0.25 s, and testing "RT
        // holds a real item" cleared the choice on the very next frame.
        static std::string lastRt;
        // a Skyrim-side RT pick holds for 3 s whatever OoT's RT does meanwhile (2026-11-30: "cannot select business scrub
        // in the menu it instantly deselects" - 0.26 s after the pick OoT's RT read FireArrow for a moment: OoT's own
        // quick select, opened by the same RB press, closing on its cursor's item before the reader emptied RT)
        static bool skyrimPickWas = false;
        static Clock::time_point skyrimPickAt{};
        const bool skyrimPick = itemmenu::g_rtScrubSeed || itemmenu::g_rtOcarina || thuum::OnRt();
        if (skyrimPick && !skyrimPickWas) skyrimPickAt = Clock::now();
        skyrimPickWas = skyrimPick;
        const bool rtBecameItem = haveSnap && !rt.empty() && rt != lastRt && rt != "Empty" &&
                                  !(skyrimPick && Clock::now() - skyrimPickAt < std::chrono::seconds(3));
        if (haveSnap && !rt.empty()) lastRt = std::string(rt);
        if (rtBecameItem && (itemmenu::g_rtScrubSeed || itemmenu::g_rtOcarina)) {
            spdlog::info("tools: OoT's RT changed to {}: the {} is off Skyrim's RT", rt,
                         itemmenu::g_rtScrubSeed ? "Business Scrub seed" : "Ocarina");
        }
        if (rtBecameItem) {
            itemmenu::g_rtScrubSeed = false;
            itemmenu::g_rtOcarina = false;
            if (thuum::OnRt()) thuum::ClearRt("OoT's RT changed");
        }
        const bool skyrimRtOn = g_skyrimRt.onRt && g_skyrimRt.onRt();
        // OoT's own boots (D-pad down, RT, its menu)
        if (haveSnap && snap.bootsValid && snap.boots <= 2 && snap.boots != g_boots) {
            spdlog::info("tools: OoT Link puts on {} (was {})", BootsName(snap.boots), BootsName(g_boots));
            g_boots = snap.boots;
            g_hoverStart = {};
            if (g_boots) BootsOnEffect(player, g_boots);
        }
        if (skyrimRtOn && rtBecameItem && g_skyrimRt.clear) g_skyrimRt.clear();
        static bool rtWasThuum = false;
        const bool rtNowThuum = rtHeld.load();
        if (thuum::OnRt()) {
            // a shout or power on RT: RT down shouts (held longer = more words), up releases - Skyrim's voice action
            if (presses > 0 && toolsOk) {
                PutBowAway(player, "the Thu'um");
                PutHammerAway("the Thu'um");
                thuum::RtDown(player);
            }
            if (rtWasThuum && !rtNowThuum) thuum::RtUp(player);
        }
        rtWasThuum = rtNowThuum;
        if (thuum::OnRt()) {
        } else if (g_skyrimRt.onRt && g_skyrimRt.onRt()) {
            if (presses > 0 && toolsOk) {
                PutBowAway(player, "a Skyrim RT item");
                PutHammerAway("a Skyrim RT item");
                if (g_skyrimRt.use) g_skyrimRt.use(player);
            }
        } else if (itemmenu::g_rtOcarina) {
            if (presses > 0 && toolsOk) {
                PutBowAway(player, "the Ocarina");
                PutHammerAway("the Ocarina");
                if (g_openOcarina) {
                    spdlog::info("tools: RT with the Ocarina -> the ocarina");
                    g_openOcarina();
                } else {
                    spdlog::info("tools: RT with the Ocarina, but there is no ocarina in this build");
                }
            }
        } else if (presses > 0 && toolsOk && itemmenu::g_rtScrubSeed) {
            const int seeds = SlotCount(snap, "ScrubBusinessSeed");
            if (seeds == 0) {
                Notice("Link has no Business Scrub seeds");
            } else if (g_openScrubShop) {
                spdlog::info("tools: RT with the Business Scrub seed ({} seeds) -> the scrub shop", seeds);
                PutBowAway(player, "the scrub shop");
                PutHammerAway("the scrub shop");
                g_openScrubShop();
            } else {
                spdlog::info("tools: RT with the Business Scrub seed, but there is no scrub shop in this build");
            }
        } else if (rt == "SlingShot" && toolsOk) {
            // child Link's slingshot: out on the press, a seed 70 ms after RT is let go (>= 0.63 s after the press)
            static bool slingRtWas = false;
            const bool slingRtNow = rtHeld.load();
            if (presses > 0) {
                PutStickAway("the slingshot");
                if (!g_slingOut) spdlog::info("tools: slingshot out");
                ToolSound("SE_Weapon_Range_SlingShot_Charge_00");
                g_slingOut = true;
                g_slingDownAt = now;
                g_slingLastUse = now;
            }
            if (slingRtWas && !slingRtNow && g_slingDownAt.time_since_epoch().count() != 0) {
                g_slingFireAt = std::max(now + std::chrono::milliseconds(70), g_slingDownAt + std::chrono::milliseconds(630));
                g_slingDownAt = {};
            }
            slingRtWas = slingRtNow;
            if (g_slingFireAt.time_since_epoch().count() != 0 && now >= g_slingFireAt) {
                g_slingFireAt = {};
                if (SlotCount(snap, "SlingShot") != 0) {
                    FireSeed(player);
                } else {
                    Notice("Link has no Deku Seeds");
                }
            }
        } else if (presses > 0 && toolsOk && !bowOnRt) {
            if (rt != "HeavyBoot" && rt != "HoverBoot") PutBowAway(player, "another RT item");
            if (rt != "DekuStick") PutStickAway("another RT item");
            PutSlingAway("another RT item");
            if (rt == "DekuStick") {
                if (SlotCount(snap, "DekuStick") == 0) {
                    Notice("Link has no Deku Sticks");
                } else {
                    // out already: RT swings it, as OoT's stick swings on its item button (2026-11-29: "deku sticks
                    // arent doing anything still you should be doing a slam type attack with the stick")
                    if (g_stickHeld) OnStickSwing("RT");
                    if (!g_stickHeld) spdlog::info("tools: Deku Stick out");
                    g_stickHeld = true;
                    g_stickLastUse = now;
                }
            } else if (rt == "Boomerang") {
                if (g_boom.phase == 0) boomArmed = true;
            } else {
                if (rt != "Hammer" && rt != "HeavyBoot" && rt != "HoverBoot") PutHammerAway("another RT item");
                if (rt == "Hookshot" || rt == "Longshot") {
                    hookArmed = true;
                    g_hookKind = rt == "Longshot" ? 2 : 1;
                } else if ((rt == "HeavyBoot" || rt == "HoverBoot") && snap.bootsValid) {
                    // OoT puts them on itself (the reader follows it)
                } else if (rt == "HeavyBoot" || rt == "HoverBoot") {
                    const int want = rt == "HeavyBoot" ? 1 : 2;
                    g_boots = g_boots == want ? 0 : want;
                    g_hoverStart = {};
                    spdlog::info("tools: RT -> Link wears {}", BootsName(g_boots));
                } else {
                    UseTool(player, rt, snap);
                }
            }
        }
        NoteAimRay();  // before the releases below: their aim is this view's last ray
        if (g_stickSwingAt.time_since_epoch().count() != 0 && Clock::now() >= g_stickSwingAt) {
            g_stickSwingAt = {};
            if (g_stickHeld) StickImpact(player);
        }
        GuardTick(player, dt);
        BiggoronTick(player);
        ChildLimitsTick(player);
        if (hookArmed) g_hookShowUntil = Clock::now() + std::chrono::milliseconds(300);  // held up while aiming
        if (hookArmed && !rtHeld.load()) {
            hookArmed = false;
            if (toolsOk && (rt == "Hookshot" || rt == "Longshot")) FireHookshot(player, rt == "Longshot");
            g_hookShowUntil = Clock::now() + std::chrono::milliseconds(600);  // HookFrame keeps it up while the chain is out
        }
        if (boomArmed && !rtHeld.load()) {
            boomArmed = false;
            if (toolsOk && rt == "Boomerang") ThrowBoomerang(player);
        }
        g_boomAiming = boomArmed && (aimcam::Aiming() || LockedOn());  // locked: no aim view, still held ready
        g_boomOut = boomArmed;  // in Link's hand while RT holds it (2026-11-28: "the boomerang also doesnt show in links
                                // hand when being held" - g_boomOut was never set, only the throw's moment showed it)
        ToolsFrame(player, dt);
        SeedsFrame(player, dt);
        BoomerangFrame(player, dt);
        // Iron Boots: too heavy to be staggered (a stagger that starts is ended at once)
        if (g_boots == 1 && NowNs() - g_playerStaggerNs.load() < 150000000LL) {
            player->NotifyAnimationGraph("staggerStop");
            g_playerStaggerNs = 0;
            spdlog::info("tools: Iron Boots: stagger shrugged off");
        }
    }

    auto* state = player->AsActorState();
    const auto ws = state ? state->GetWeaponState() : RE::WEAPON_STATE::kSheathed;
    auto* bowInHand = AsBow(player->GetEquippedObject(false));

    switch (g_phase) {
        case Phase::kArming: {
            if (!canShoot) {
                spdlog::info("bow: shot dropped (RT item changed, menu or event)");
                g_phase = Phase::kIdle;
                break;
            }
            if (ws == RE::WEAPON_STATE::kSheathed || ws == RE::WEAPON_STATE::kWantToSheathe ||
                ws == RE::WEAPON_STATE::kSheathing) {
                if (now - g_phaseAt > std::chrono::milliseconds(50)) player->DrawWeaponMagicHands(true);
            }
            if (bowInHand && ws == RE::WEAPON_STATE::kDrawn) {
                if (g_tryFrom.time_since_epoch().count() == 0) g_tryFrom = now;
                if (now - g_tryFrom >= std::chrono::milliseconds(80)) {  // let the graph settle on the bow
                    if (g_settings.bowDrawSpeed > 1.0f) player->SetGraphVariableFloat("weaponSpeedMult", g_settings.bowDrawSpeed);
                    if (PerformAction(player, kActionRightAttack)) {
                        g_phase = Phase::kDrawing;
                        ToolSound("SE_Weapon_Range_Bow_Draw00");
                        g_phaseAt = now;
                        g_drawStartNs = NowNs();
                        spdlog::info("bow: drawing {} ({} ms after RT)", bowInHand->GetName(),
                                     std::chrono::duration_cast<std::chrono::milliseconds>(now - g_tryFrom).count() + 80);
                    }
                }
            }
            if (g_phase == Phase::kArming && now - g_phaseAt > std::chrono::milliseconds(2500)) {
                spdlog::info("bow: the bow never came up (weapon state {}, bow in hand {}); shot dropped",
                             static_cast<int>(ws), bowInHand != nullptr);
                g_phase = Phase::kIdle;
            }
            break;
        }
        case Phase::kDrawing: {
            if (g_settings.bowDrawSpeed > 1.0f) player->SetGraphVariableFloat("weaponSpeedMult", g_settings.bowDrawSpeed);
            const bool drawn = g_bowDrawnNs.load() > g_drawStartNs;
            if (drawn && !g_drawnSeen) {
                g_drawnSeen = true;
                spdlog::info("bow: fully drawn after {:.0f} ms", (NowNs() - g_drawStartNs) / 1e6);
            }
            const auto held = now - g_phaseAt;
            // like OoT: fire when RT is let go, once the bow is drawn (or after 1.2 s if Skyrim never says so)
            if (!rtHeld.load() && (drawn || held > std::chrono::milliseconds(1200)) &&
                held > std::chrono::milliseconds(150)) {
                // Skyrim refused ActionRightRelease every time in the 2026-11-26 test (fully drawn or not): then the
                // graph event a released attack button sends
                const bool byAction = PerformAction(player, kActionRightRelease);
                const bool released = byAction || player->NotifyAnimationGraph("attackRelease");
                if (released) {
                    if (!byAction) spdlog::info("bow: release action refused; sent attackRelease to the graph instead");
                    g_bowLastUse = now;
                    g_phase = Phase::kReleasing;
                    g_phaseAt = now;
                    g_lastShot = now;
                    g_wantShot = false;
                    spdlog::info("bow: released after {:.0f} ms{}", std::chrono::duration<float, std::milli>(held).count(),
                                 drawn ? "" : " (no BowDrawn event seen)");
                    MagicArrow(player, rt);
                } else if (g_tryFrom = g_tryFrom.time_since_epoch().count() ? g_tryFrom : now;
                           now - g_tryFrom > std::chrono::milliseconds(400)) {
                    spdlog::info("bow: Skyrim refused the release; shot dropped");
                    g_phase = Phase::kIdle;
                }
            } else {
                g_tryFrom = {};
            }
            if (!bowInHand || ws != RE::WEAPON_STATE::kDrawn) {
                spdlog::info("bow: bow lost while drawing (state {})", static_cast<int>(ws));
                g_phase = Phase::kIdle;
            }
            break;
        }
        case Phase::kReleasing: {
            const bool out = g_arrowReleaseNs.load() > g_drawStartNs;
            if ((out && now - g_phaseAt > std::chrono::milliseconds(120)) || now - g_phaseAt > std::chrono::milliseconds(450)) {
                g_phase = Phase::kIdle;
                if (g_wantShot && canShoot) {  // RT pressed again during the shot
                    g_phase = Phase::kArming;
                    g_phaseAt = now;
                    g_tryFrom = {};
                    g_drawnSeen = false;
                }
            }
            break;
        }
        case Phase::kIdle:
            break;
    }

    if (g_phase == Phase::kIdle && (g_bowOurs || g_bowOut)) {
        const long long sword = g_attackPressNs.load();  // same clock as Clock (NowNs)
        if (sword > g_bowSinceNs) {
            PutBowAway(player, "OoT's sword button");
        } else if (!rtHeld.load() && now - g_bowLastUse > std::chrono::duration<float>(g_settings.bowRestoreSeconds)) {
            PutBowAway(player, "no shot for a while");
        }
    }
}

}  // namespace itemtools
