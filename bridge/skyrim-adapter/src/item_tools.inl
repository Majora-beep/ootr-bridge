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

void PutBowAway(RE::PlayerCharacter* player, const char* why) {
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
    float hookshotRange = 700.0f, longshotRange = 1400.0f, chainSpeed = 2400.0f, pullSpeed = 1200.0f;
    float dinDelayMs = 900.0f, dinRadius = 600.0f, dinDamage = 50.0f;
    float nayruDelayMs = 1200.0f;
    float nutDelayMs = 400.0f, nutRadius = 500.0f;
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
            num("DinsFireDelayMs", g_tools.dinDelayMs, 0, 3000);
            num("DinsFireRadius", g_tools.dinRadius, 100, 2000);
            num("DinsFireDamage", g_tools.dinDamage, 0, 1000);
            num("NayrusLoveDelayMs", g_tools.nayruDelayMs, 0, 3000);
            num("DekuNutDelayMs", g_tools.nutDelayMs, 0, 2000);
            num("DekuNutRadius", g_tools.nutRadius, 50, 2000);
        } catch (...) {
        }
    }
    spdlog::info("tools: OoTTools={} hammer {:.0f} ms r {:.0f} x{:.1f}, bomb fuse {:.0f} ms throw {:.0f} r {:.0f} dmg {:.0f}, "
                 "chu {:.0f} u/s {:.0f} ms, hookshot {:.0f} / longshot {:.0f} pull {:.0f} u/s, din {:.0f} ms r {:.0f} dmg {:.0f}, "
                 "nayru {:.0f} ms, nut {:.0f} ms r {:.0f}, magic arrows {}",
                 g_tools.on, g_tools.hammerDelayMs, g_tools.hammerRadius, g_tools.hammerMult, g_tools.bombFuseMs,
                 g_tools.bombThrow, g_tools.bombRadius, g_tools.bombDamage, g_tools.chuSpeed, g_tools.chuFuseMs,
                 g_tools.hookshotRange, g_tools.longshotRange, g_tools.pullSpeed, g_tools.dinDelayMs, g_tools.dinRadius,
                 g_tools.dinDamage, g_tools.nayruDelayMs, g_tools.nutDelayMs, g_tools.nutRadius, g_tools.magicArrows);
}

// Skyrim.esm / Dawnguard.esm forms (EDIDs from the plugins, 2026-11-26)
constexpr RE::FormID kExplFireball = 0x12EB5;   // Fireball01ImpactExplosion: the fireball's boom, 2 damage
// User, 2026-11-26: "the debris from the hammer strike is way to big and way too much" (FXDragonDustExplosion 0xD5100,
// r 500, force 25). FXdustDropSmExplosion: Effects\FXdustBurstSm.nif, no damage, no force.
constexpr RE::FormID kExplDust = 0x1A13C;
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
    bool flash = false;  // the red flash is on (item_models.inl draws the red copy)
};
std::vector<BombState> g_bombs;
int g_nextBombId = 1;
Clock::time_point g_toolBusyUntil{};  // OoT's attack watch reads tool animations (lifting, throwing) as sword swings
RE::NiPoint3 g_lastPlayerPos{}, g_playerVel{};
bool g_lastPlayerPosValid = false;
struct Scheduled {
    Clock::time_point at{};
    int kind = 0;  // 1 hammer, 2 din's fire, 3 nayru's love, 4 deku nut
};
std::vector<Scheduled> g_scheduled;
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
    int stage = 0;  // 0 pulled to the claw, 1 climbing onto the ledge above it, 2 dropping to the ground
    RE::NiPoint3 from{}, to{}, hook{}, dir{};
    Clock::time_point start{};
    float delay = 0.0f, dur = 0.0f, heading = 0.0f;
    bool high = false;  // hooked above Link's reach from the ground: hanging below the claw when he gets there
} g_pull;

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
    a->EnableAI(false);
    if (auto* fx = RE::TESForm::LookupByID<RE::TESEffectShader>(kParalyzeShader)) a->ApplyEffectShader(fx, kStunSeconds);
    g_stuns.push_back({a->GetHandle(), until});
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
int HookShown() { return Clock::now() < g_hookShowUntil ? g_hookKind : 0; }
bool ToolInHand() { return HammerActive() || HookShown() != 0; }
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
// Pose_Hook on the model while Link is pulled (weight 0..1).
float PullPoseWeight() {
    if (!g_pull.active || g_pull.stage != 0) return 0.0f;
    const float t = std::chrono::duration<float>(Clock::now() - g_pull.start).count() - g_pull.delay;
    return std::clamp(t / 0.12f + 1.0f, 0.0f, 1.0f);  // already up as the claw bites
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

// FollowTick, like a mantle: while the hookshot pulls, this places the player (OoT's steps are not followed).
bool PullTick(RE::PlayerCharacter* player, RE::NiPoint3& outPos, float& outHeading) {
    if (!g_pull.active || !player) return false;
    const auto now = Clock::now();
    const float t = std::chrono::duration<float>(now - g_pull.start).count() - g_pull.delay;
    if (t < 0.0f) return false;  // the chain is still flying out
    outHeading = g_pull.heading;
    if (g_pull.stage == 0) {
        const float k = g_pull.dur > 0.0f ? std::min(1.0f, t / g_pull.dur) : 1.0f;
        outPos = g_pull.from + (g_pull.to - g_pull.from) * k;
        if (k < 1.0f) return true;
        if (!g_pull.high) {
            g_pull.active = false;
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
            g_pull.dur = 0.45f;
            spdlog::info("tools: hookshot: climbing onto the top at {:.0f}", topZ);
        } else {
            g_pull.stage = 2;
            g_pull.to = outPos;
            g_pull.to.z = FarGroundZ(player, outPos);
            spdlog::info("tools: hookshot: nothing to climb onto; dropping {:.0f} u", outPos.z - g_pull.to.z);
        }
        return true;
    }
    if (g_pull.stage == 1) {  // up over the edge, then forward onto it
        const float k = std::min(1.0f, t / g_pull.dur);
        const float up = std::min(1.0f, k / 0.6f), fwd = std::clamp((k - 0.4f) / 0.6f, 0.0f, 1.0f);
        outPos = {g_pull.from.x + (g_pull.to.x - g_pull.from.x) * fwd, g_pull.from.y + (g_pull.to.y - g_pull.from.y) * fwd,
                  g_pull.from.z + (g_pull.to.z - g_pull.from.z) * up};
    } else {  // a fall under gravity
        const float drop = 0.5f * 1100.0f * t * t;
        outPos = g_pull.from;
        outPos.z = std::max(g_pull.to.z, g_pull.from.z - drop);
        if (outPos.z <= g_pull.to.z) {
            g_pull.active = false;
            spdlog::info("tools: hookshot: landed at ({:.0f}, {:.0f}, {:.0f})", outPos.x, outPos.y, outPos.z);
            return true;
        }
        return true;
    }
    if (t >= g_pull.dur) {
        g_pull.active = false;
        spdlog::info("tools: hookshot: on top at ({:.0f}, {:.0f}, {:.0f})", outPos.x, outPos.y, outPos.z);
    }
    return true;
}

void HammerImpact(RE::PlayerCharacter* player, const char* why) {
    const auto now = Clock::now();
    g_hammerFallbackAt = {};
    if (now - g_lastHammerImpact < std::chrono::milliseconds(350)) return;  // one strike, one impact
    g_lastHammerImpact = now;
    g_hammerLastUse = now;
    const auto pp = player->GetPosition();
    RE::NiPoint3 c = pp + Forward(player) * 100.0f;
    c.z = GroundZ(player, c.x, c.y, pp.z + 50.0f);
    SpawnExplosion(player, kExplDust, c);
    RE::ShakeCamera(0.35f, c, 0.3f);
    spdlog::info("tools: hammer strike ({})", why);
    AreaHit(player, c, g_tools.hammerRadius, g_tools.hammerMult * MeleeDamage(player), 0.8f, "hammer");
}

void PutHammerAway(const char* why) {
    if (!g_hammerHeld) return;
    g_hammerHeld = false;
    g_hammerFallbackAt = {};
    spdlog::info("tools: hammer put away ({})", why);
}

// OoT's swing belongs to a tool: no sword attack or slash shout for it (plugin.cpp UpdateSwingAttacks).
bool OwnsSwing() {
    if (g_hammerHeld) return true;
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
    }
    g_lastHammer = now;
}

// OoT's attack hitbox went live while a tool owns the swing: with the hammer out, that is the hammer landing.
void OnOoTHitbox() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (g_hammerHeld && player) HammerImpact(player, "OoT's hitbox");
}

// OoT Link's sword (1 out, 0 away, -1 unknown; the reader's grip check). Holding the hammer reads as "away"; the
// sword coming out means the hammer went away.
void NoteOoTSword(int ootSword) {
    if (ootSword == 1 && g_ootSword != 1) PutHammerAway("OoT Link has his sword out");
    g_ootSword = ootSword;
}

void Explode(RE::PlayerCharacter* player, const BombState& b) {
    SpawnExplosion(player, kExplBombBlast, b.pos);
    SpawnExplosion(player, kExplDustMed, b.pos);
    RE::ShakeCamera(0.9f, b.pos, 0.6f);
    AreaHit(player, b.pos, g_tools.bombRadius, g_tools.bombDamage, 0.6f, b.chu ? "bombchu" : "bomb");
}

void FireHookshot(RE::PlayerCharacter* player, bool longshot) {
    const float range = longshot ? g_tools.longshotRange : g_tools.hookshotRange;
    const auto pp = player->GetPosition();
    const RE::NiPoint3 eye{pp.x, pp.y, pp.z + 100.0f};
    RE::NiPoint3 dir = Forward(player);
    RE::Actor* target = nullptr;
    if (g_lock.active) {
        if (auto t = g_lock.target.get(); t && (t->GetPosition() - pp).Length() < range) {
            target = t.get();
            auto tp = t->GetPosition();
            tp.z += 80.0f;
            dir = tp - eye;
            dir.Unitize();
        }
    }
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
    g_hook = {};
    g_hook.phase = 1;
    g_hook.longshot = longshot;
    g_hook.dir = dir;
    if (item) {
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
            g_pull.start = Clock::now();
            g_pull.dur = (to - pp).Length() / g_tools.pullSpeed;
            g_pull.heading = std::atan2(h.dir.x, h.dir.y);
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
        if (!g_pull.active || g_pull.stage != 0) h.phase = 0;  // reeled in as Link arrives
    } else if (h.phase == 3) {
        h.dist -= g_tools.chainSpeed * 1.25f * dt;
        auto it = h.carrying ? h.item.get() : RE::NiPointer<RE::TESObjectREFR>{};
        if (it) {  // the item rides on the claw
            const auto pp = player->GetPosition();
            it->SetPosition(pp + RE::NiPoint3{0.0f, 0.0f, 100.0f} + h.dir * std::max(0.0f, h.dist));
        }
        if (h.dist <= 0.0f) {
            h.phase = 0;
            if (it && Grabbable(it.get())) {
                const int count = std::max(1, static_cast<int>(it->extraList.GetCount()));
                spdlog::info("tools: hookshot brings back {} x{}", it->GetName(), count);
                player->PickUpObject(it.get(), count, false, true);
            }
            h.carrying = false;
        }
    }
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
        g_toolBusyUntil = now + std::chrono::milliseconds(static_cast<int>(g_tools.dinDelayMs) + 800);
        PlayLinkVoice("dins_fire");
        g_scheduled.push_back({now + std::chrono::milliseconds(static_cast<int>(g_tools.dinDelayMs)), 2});
    } else if (rt == "NayruLove") {
        g_toolBusyUntil = now + std::chrono::milliseconds(static_cast<int>(g_tools.nayruDelayMs) + 800);
        PlayLinkVoice("nayrus_love");
        g_scheduled.push_back({now + std::chrono::milliseconds(static_cast<int>(g_tools.nayruDelayMs)), 3});
    } else if (rt == "DekuNut") {
        if (SlotCount(snap, rt) == 0) return;
        g_toolBusyUntil = now + std::chrono::milliseconds(1000);
        PlayLinkVoice("nut_throw");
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
            AreaHit(player, pp, g_tools.dinRadius, g_tools.dinDamage, 0.7f, "Din's Fire");
        } else if (kind == 3) {
            CastOnSelf(player, RE::TESForm::LookupByID<RE::SpellItem>(kSpellDragonhide), player, "Nayru's Love");
        } else if (kind == 4) {
            RE::NiPoint3 c = pp + Forward(player) * 200.0f;
            c.z += 60.0f;
            SpawnExplosion(player, kExplFlash, c);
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
                const float gz = GroundZ(player, next.x, next.y, std::max(b.pos.z, next.z));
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

// ---- the special boots (user, 2026-11-26: "do include the special boots though"). The remake puts them on item
// buttons; RT with a boot on it toggles it (OoT 3D style). Which boots are on is followed from those presses (the
// save's own boot flag isn't found yet), and reset when follow mode starts.
int g_boots = 0;  // 0 Link's own, 1 Iron Boots, 2 Hover Boots
Clock::time_point g_hoverStart{};
RE::NiPoint3 g_lastGround{};
bool g_lastGroundValid = false;
const char* BootsName(int b) { return b == 1 ? "Iron Boots" : b == 2 ? "Hover Boots" : "his own boots"; }
int Boots() { return g_boots; }

// Follow mode: a step was taken on ground.
void HoverGrounded(const RE::NiPoint3& at) {
    g_hoverStart = {};
    g_lastGround = at;
    g_lastGroundValid = true;
}
// Follow mode: a step has no ground under it. Hover Boots carry Link level over it for HoverSeconds (OoT: about a
// second), then he is put back on the last ground (OoT has him fall; follow mode never drops Link off a ledge).
bool HoverAllow(const RE::NiPoint3& from, RE::NiPoint3& target) {
    if (g_boots != 2) return false;
    const auto now = Clock::now();
    if (g_hoverStart.time_since_epoch().count() == 0) {
        g_hoverStart = now;
        spdlog::info("tools: Hover Boots: over a gap at ({:.0f}, {:.0f}, {:.0f})", from.x, from.y, from.z);
    }
    if (now - g_hoverStart < std::chrono::milliseconds(1000)) {
        target.z = from.z;
        return true;
    }
    if (g_lastGroundValid) {
        target = g_lastGround;
        g_hoverStart = {};
        spdlog::info("tools: Hover Boots ran out over the gap: back on the ledge");
        return true;
    }
    return false;
}

void MagicArrow(RE::PlayerCharacter* player, std::string_view rt) {
    if (!g_tools.magicArrows) return;
    RE::SpellItem* spell = nullptr;
    if (rt == "FireArrow") spell = RE::TESForm::LookupByID<RE::SpellItem>(kSpellFirebolt);
    if (rt == "IceArrow") spell = RE::TESForm::LookupByID<RE::SpellItem>(kSpellIceSpike);
    if (rt == "LightArrow") {
        if (auto* dh = RE::TESDataHandler::GetSingleton()) spell = dh->LookupForm<RE::SpellItem>(kSunFireLocal, "Dawnguard.esm");
        if (!spell) spell = RE::TESForm::LookupByID<RE::SpellItem>(kSpellLightning);
    }
    if (!spell) return;
    RE::TESObjectREFR* target = nullptr;
    if (g_lock.active) {
        if (auto t = g_lock.target.get()) target = t.get();
    }
    CastOnSelf(player, spell, target, rt == "FireArrow" ? "fire arrow" : rt == "IceArrow" ? "ice arrow" : "light arrow");
}

// Called once per frame after itemmenu::Tick. inEvent: OoT is in a cutscene/event.
void Tick(RE::PlayerCharacter* player, bool loaded, bool inEvent) {
    const auto now = Clock::now();
    const int presses = rtPresses.exchange(0);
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

    const bool following = g_engaged && g_ootHasPad && !player->IsDead() && !IsSkyrimSeated(player);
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
        g_hook.phase = 0;
        ReleaseStuns("follow mode off");
        PutHammerAway("follow mode off");
        g_lastPlayerPosValid = false;
        if (g_boots) spdlog::info("tools: follow off: boots state forgotten ({})", BootsName(g_boots));
        g_boots = 0;
        g_lastGroundValid = false;
        return;
    }

    if (inEvent) PutHammerAway("OoT event or cutscene");
    if (PollPadA()) OnPadA();
    if (g_aPresses.exchange(0) > 0 && (g_hammerHeld || g_bowOut)) {
        // OoT: A standing still is "put away" (moving it rolls, and the item stays out)
        if (std::hypot(g_playerVel.x, g_playerVel.y) < 60.0f) {
            PutHammerAway("A pressed");
            if (g_phase == Phase::kIdle) PutBowAway(player, "A pressed");
        }
    }
    if (g_ootSword == 1 && g_bowOut && g_phase == Phase::kIdle) PutBowAway(player, "OoT Link has his sword out");

    // OoT's RT item: only the bow (and the magic arrows, which are the bow) fires the Skyrim bow
    ootbridge::ItemsBlock snap{};
    const bool haveSnap = itemmenu::g_items && itemmenu::Snapshot(snap);
    const std::string_view rt = haveSnap ? std::string_view(snap.rtValue) : std::string_view();
    const bool bowOnRt =
        g_settings.ootBow && (rt == "Bow" || rt == "FireArrow" || rt == "IceArrow" || rt == "LightArrow");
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

    if (presses > 0 && canShoot && g_phase == Phase::kIdle) {
        if (Arm(player)) {
            g_phase = Phase::kArming;
            g_phaseAt = now;
            g_tryFrom = {};
            g_wantShot = true;
            g_drawnSeen = false;
        }
    } else if (presses > 0 && canShoot && g_phase == Phase::kReleasing) {
        g_wantShot = true;  // the next shot as soon as this one is out
    }

    // the other tools: OoT's RT item, pressed (hookshot: fired when RT is let go, like OoT's bow)
    {
        static bool hookArmed = false;
        const bool toolsOk = g_tools.on && haveSnap && !inEvent && !itemmenu::WantsPad() && !SkyrimMenuWantsPad();
        if (presses > 0 && toolsOk && !bowOnRt) {
            if (rt != "HeavyBoot" && rt != "HoverBoot") PutBowAway(player, "another RT item");
            if (rt != "Hammer" && rt != "HeavyBoot" && rt != "HoverBoot") PutHammerAway("another RT item");
            if (rt == "Hookshot" || rt == "Longshot") {
                hookArmed = true;
                g_hookKind = rt == "Longshot" ? 2 : 1;
            } else if (rt == "HeavyBoot" || rt == "HoverBoot") {
                const int want = rt == "HeavyBoot" ? 1 : 2;
                g_boots = g_boots == want ? 0 : want;
                g_hoverStart = {};
                spdlog::info("tools: RT -> Link wears {}", BootsName(g_boots));
            } else {
                UseTool(player, rt, snap);
            }
        }
        if (hookArmed) g_hookShowUntil = Clock::now() + std::chrono::milliseconds(300);  // held up while aiming
        if (hookArmed && !rtHeld.load()) {
            hookArmed = false;
            if (toolsOk && (rt == "Hookshot" || rt == "Longshot")) FireHookshot(player, rt == "Longshot");
            g_hookShowUntil = Clock::now() + std::chrono::milliseconds(600);  // HookFrame keeps it up while the chain is out
        }
        ToolsFrame(player, dt);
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
