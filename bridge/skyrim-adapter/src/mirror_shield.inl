// The Mirror Shield's magic, as in OoT's fight with the twin witches (user, 2026-11-29: "for something like the mirror
// shield would it be possible to have the magic beam redirection thing when spray type magic attacks hit the shield,
// im talking about the exact mechanic from oot thats present in the fight with the two witches"; then "ive installed
// relics of hyrule, do the mirror shield stuff").
//
// OoT (z_boss_tw): first the sisters' fire and ice beams bounce off the raised Mirror Shield, along Link's aim, and hurt
// whoever they reach; then the shield ABSORBS the merged witch's blasts, one count per element; three of one element
// charge it (it glows), and lowering the shield fires the stored beam. A blast of the other element in between throws
// the charge away.
// Here, with a shield whose name holds "Mirror Shield" (Relics of Hyrule's Mirror Shield of the Desert, of the Well, of
// the Great Sea, of the Tower; INI MirrorShieldNames) raised - OoT's R while following (deflect::g_up), or Skyrim's own
// block - a hostile spell from someone within MirrorShieldAngle of Link's front is caught instead of applied:
//  - how it reaches Link doesn't matter: the player's MagicTarget::CheckAbsorb (vfunc 0x0B of PlayerCharacter's
//    MagicTarget vtable) answers "absorbed" for it, which keeps every effect of it off him - sprays (Flames, Frostbite),
//    beams (Sparks, Lightning Bolt), missiles and their explosions alike. Skyrim's own absorption (Atronach stone,
//    perks) still runs for everything else, and for the caught spells nothing of Skyrim's absorb (no magicka back).
//  - spell missiles in front (Fireball, Ice Spike) are also caught in flight (ShieldStopProjectiles calls
//    CatchProjectile): a reflect sends the projectile itself back, an absorb removes it; flame streams are cut at the
//    shield (their projectiles removed in front), so the spray visibly stops there.
//  - MirrorShield=1 every catch reflects (the first phase): back along Link's aim - the Z-target, else the nearest foe
//    in front, else the caster. Missiles go back themselves; a spray or beam goes on from the shield for as long as it
//    touches it (user, 2026-12-01: the deflect for spray attacks should be OoT's witch beam bounce, not a timed bolt):
//    Link casts the caster's own spell (Flames, Frostbite, Sparks...) at the aim every MirrorStreamEvery seconds until
//    MirrorStreamGap seconds pass without contact or the shield goes down (EmitStreams). The beam hurts everyone along
//    it (HurtAlongBeam, MirrorBeam*), and Link stands in his guard while it bounces (SetHold). MirrorStream=0 answers with
//    the element's bolt instead (MirrorReflectFire / Frost / Shock: Firebolt, Ice Spike, Lightning Bolt) every
//    MirrorReflectEvery seconds of contact.
//    MirrorShield=2 every catch is absorbed (the second phase): a count per blast (a spray: one per
//    MirrorShieldSpraySeconds of contact), MirrorShieldBlasts of one element charge the shield, the other element
//    resets it; lowering the shield fires the element's big spell (MirrorReleaseFire / Frost / Shock: Fireball, Ice
//    Storm, Chain Lightning) at MirrorShieldPower effectiveness along Link's aim. A charge not used goes after
//    MirrorShieldHold seconds of the shield down.
//    MirrorShield=3 (default) both: sprays and beams bounce the whole time the shield is up (MirrorSprayHeld=1, OoT's
//    first phase); other blasts bounce inside the timed-block window of a raise (deflect.inl DeflectWindow) and are
//    absorbed on a held shield (the second phase). MirrorSprayHeld=0: sprays follow the timed rule too.
//  - each caught blast costs MirrorShieldStamina stamina (sprays per second); with too little the spell gets through.
//  - the remake's own sounds: its guard sound per element on a catch, the shield's charge levels (fire / ice), the
//    failure when the charge breaks, the bounce and the released beam (tools/make_drop_sounds.py). The equipped Mirror
//    Shield (Relics of Hyrule's own mesh, original OoT logo) glows in the charge's colour, brighter per level, pulsing
//    when full.
// Dragon breath (shouts) only with MirrorShieldBreath=1: OoT's Mirror Shield didn't stop Volvagia either.
// Included in plugin.cpp after shield_deflect.inl (deflect::g_up / Timed) and the gear riders (g_riderLeft).

namespace mirrorshield {

struct Cfg {
    int mode = 3;                 // 0 off, 1 reflect, 2 absorb, 3 timed raise reflects / held shield absorbs
    std::vector<std::string> names{"mirror shield"};
    std::vector<std::string> exclude{"damaged", "broken"};
    float angle = 75.0f;          // degrees either side of Link's facing
    int blasts = 3;               // OoT: three of one element
    float spraySecs = 1.0f;       // seconds of spray contact = one blast
    float reflectEvery = 0.5f;    // a reflected spray answers this often
    float power = 2.5f;           // the released beam's effectiveness
    float stamina = 3.0f;         // per caught blast
    float holdSecs = 10.0f;       // a charge lasts this long with the shield down
    bool breath = false;
    bool sprayHeld = true;        // mode 3: sprays and beams bounce the whole time the shield is up (OoT's first phase)
    int stream = 1;               // 1: a bounced spray goes on as the caster's own spell from Link; 0: element bolts
    float streamEvery = 0.1f;     // seconds between the stream's casts
    float streamGap = 0.3f;       // the stream stops this long after the spray last touched the shield
    bool beamDamage = true;       // the bounced beam hurts everyone along it (the casts only draw it)
    float beamRadius = 60.0f;     // units either side of the beam's line
    float beamRange = 2000.0f;    // the longest beam (the spell's own projectile range when shorter)
    float beamPower = 1.0f;       // x the spell's own damage per second
    bool hold = true;             // Link stands in his guard while a beam bounces (OoT's stick held neutral)
    std::string reflectSpell[3] = {"Firebolt", "Ice Spike", "Lightning Bolt"};
    std::string releaseSpell[3] = {"Fireball", "Ice Storm", "Chain Lightning"};
} g_cfg;

enum Element { kFire = 0, kFrost = 1, kShock = 2, kMagic = 3 };
const char* kElementName[] = {"fire", "frost", "shock", "magic"};

std::vector<std::string> SplitList(const std::string& v) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : v + ",") {
        if (c == ',' || c == ';') {
            const auto a = cur.find_first_not_of(" \t"), b = cur.find_last_not_of(" \t");
            if (a != std::string::npos) out.push_back(LowerStr(cur.substr(a, b - a + 1)));
            cur.clear();
        } else {
            cur += c;
        }
    }
    return out;
}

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
            auto num = [&](const char* k, float& out, float lo, float hi) {
                if (key == k) out = std::clamp(std::stof(value), lo, hi);
            };
            if (key == "MirrorShield") g_cfg.mode = std::clamp(std::stoi(value), 0, 3);
            if (key == "MirrorShieldNames" && !value.empty()) g_cfg.names = SplitList(value);
            if (key == "MirrorShieldExclude") g_cfg.exclude = SplitList(value);
            if (key == "MirrorShieldBlasts") g_cfg.blasts = std::clamp(std::stoi(value), 1, 10);
            if (key == "MirrorShieldBreath") g_cfg.breath = std::stoi(value) != 0;
            if (key == "MirrorSprayHeld") g_cfg.sprayHeld = std::stoi(value) != 0;
            if (key == "MirrorStream") g_cfg.stream = std::clamp(std::stoi(value), 0, 1);
            num("MirrorStreamEvery", g_cfg.streamEvery, 0.02f, 1.0f);
            num("MirrorStreamGap", g_cfg.streamGap, 0.1f, 2.0f);
            if (key == "MirrorBeamDamage") g_cfg.beamDamage = std::stoi(value) != 0;
            if (key == "MirrorBeamHold") g_cfg.hold = std::stoi(value) != 0;
            num("MirrorBeamRadius", g_cfg.beamRadius, 10.0f, 300.0f);
            num("MirrorBeamRange", g_cfg.beamRange, 200.0f, 8000.0f);
            num("MirrorBeamPower", g_cfg.beamPower, 0.0f, 10.0f);
            num("MirrorShieldAngle", g_cfg.angle, 10.0f, 180.0f);
            num("MirrorShieldSpraySeconds", g_cfg.spraySecs, 0.1f, 10.0f);
            num("MirrorReflectEvery", g_cfg.reflectEvery, 0.1f, 5.0f);
            num("MirrorShieldPower", g_cfg.power, 0.1f, 10.0f);
            num("MirrorShieldStamina", g_cfg.stamina, 0.0f, 100.0f);
            num("MirrorShieldHold", g_cfg.holdSecs, 0.0f, 120.0f);
            const char* el[] = {"Fire", "Frost", "Shock"};
            for (int i = 0; i < 3; ++i) {
                if (key == std::string("MirrorReflect") + el[i] && !value.empty()) g_cfg.reflectSpell[i] = value;
                if (key == std::string("MirrorRelease") + el[i] && !value.empty()) g_cfg.releaseSpell[i] = value;
            }
        } catch (...) {
        }
    }
    spdlog::info("mirror shield: MirrorShield={} angle {:.0f}, {} blasts (spray {:.1f} s each), power {:.1f}, stamina "
                 "{:.0f}, hold {:.0f} s, breath {}; sprays bounce while held {}, stream {} every {:.2f} s (gap {:.2f} s)",
                 g_cfg.mode, g_cfg.angle, g_cfg.blasts, g_cfg.spraySecs, g_cfg.power, g_cfg.stamina, g_cfg.holdSecs,
                 g_cfg.breath, g_cfg.sprayHeld, g_cfg.stream, g_cfg.streamEvery, g_cfg.streamGap);
    spdlog::info("mirror shield: bounced beam damage {} (radius {:.0f}, up to {:.0f} units, x{:.1f}), Link held in his "
                 "guard {}", g_cfg.beamDamage, g_cfg.beamRadius, g_cfg.beamRange, g_cfg.beamPower, g_cfg.hold);
}

// ---- state shared with the engine's magic thread (CheckAbsorb) ----
std::atomic<bool> g_active{false};     // a Mirror Shield up this frame
std::atomic<bool> g_holding{false};    // a beam bouncing off it: Link held in his guard (host flag kStickHold)
bool Holding() { return g_holding.load(); }
std::atomic<float> g_px{0.0f}, g_py{0.0f}, g_yaw{0.0f};  // the player's position and facing this frame
struct Catch {
    RE::ActorHandle caster;
    RE::MagicItem* item = nullptr;
    int element = kMagic;
    bool spray = false;      // concentration (sprays, beams held on Link)
    bool timed = false;      // inside the raise's timed window
    RE::ProjectileHandle missile;  // a missile caught in flight (its own reflect)
};
std::mutex g_mutex;
std::vector<Catch> g_queue;

int ElementOf(const RE::EffectSetting* e) {
    if (!e) return kMagic;
    switch (e->data.resistVariable) {
        case RE::ActorValue::kResistFire: return kFire;
        case RE::ActorValue::kResistFrost: return kFrost;
        case RE::ActorValue::kResistShock: return kShock;
        default: return kMagic;
    }
}

int ElementOfItem(const RE::MagicItem* item) {
    if (!item) return kMagic;
    int best = kMagic;
    float most = -1.0f;
    for (auto* eff : item->effects) {
        if (!eff || !eff->baseEffect || !eff->baseEffect->IsHostile()) continue;
        const int el = ElementOf(eff->baseEffect);
        if (el != kMagic && eff->GetMagnitude() > most) {
            most = eff->GetMagnitude();
            best = el;
        }
    }
    return best;
}

bool FrontOf(const RE::NiPoint3& at) {
    const float dx = at.x - g_px.load(), dy = at.y - g_py.load();
    if (dx * dx + dy * dy < 1.0f) return true;
    float diff = std::fmod(std::abs(std::atan2(dx, dy) - g_yaw.load()), 2.0f * ootmap::kPi);
    if (diff > ootmap::kPi) diff = 2.0f * ootmap::kPi - diff;
    return diff <= g_cfg.angle * ootmap::kPi / 180.0f;
}

bool Catchable(RE::Actor* caster, const RE::MagicItem* item) {
    if (!g_active.load() || !caster || caster->IsPlayerRef() || !item) return false;
    if (!g_cfg.breath && item->GetSpellType() == RE::MagicSystem::SpellType::kVoicePower) return false;
    return FrontOf(caster->GetPosition());
}

// ---- the hook: PlayerCharacter's MagicTarget::CheckAbsorb ----
using CheckAbsorbFn = bool (*)(RE::MagicTarget*, RE::Actor*, RE::MagicItem*, const RE::Effect*);
CheckAbsorbFn g_checkAbsorb = nullptr;

bool CheckAbsorbHook(RE::MagicTarget* self, RE::Actor* caster, RE::MagicItem* item, const RE::Effect* effect) {
    if (effect && effect->baseEffect && effect->baseEffect->IsHostile() && Catchable(caster, item)) {
        float since = -1.0f;
        Catch c;
        c.caster = caster->GetHandle();
        c.item = item;
        c.element = ElementOf(effect->baseEffect);
        if (c.element == kMagic) c.element = ElementOfItem(item);
        c.spray = item->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
        c.timed = deflect::Timed(since);
        std::lock_guard lock(g_mutex);
        if (g_queue.size() < 256) g_queue.push_back(c);
        return true;  // kept off Link: the shield took it
    }
    return g_checkAbsorb(self, caster, item, effect);
}

void Install() {
    LoadSettings();
    if (g_cfg.mode == 0) {
        spdlog::info("mirror shield: off (MirrorShield=0)");
        return;
    }
    REL::Relocation<std::uintptr_t> vtbl{RE::VTABLE_PlayerCharacter[4]};  // the MagicTarget part ([3]: the graph holder)
    g_checkAbsorb = reinterpret_cast<CheckAbsorbFn>(vtbl.write_vfunc(0x0B, CheckAbsorbHook));
    spdlog::info("mirror shield: hostile spells on the player pass through the Mirror Shield check (CheckAbsorb)");
}

// ---- the frame ----
bool IsMirror(const RE::TESForm* f) {
    if (!f || !f->IsArmor()) return false;
    const char* n = f->GetName();
    if (!n || !*n) return false;
    const std::string low = LowerStr(n);
    for (const auto& x : g_cfg.exclude) {
        if (!x.empty() && low.find(x) != std::string::npos) return false;
    }
    for (const auto& w : g_cfg.names) {
        if (!w.empty() && low.find(w) != std::string::npos) return true;
    }
    return false;
}

RE::SpellItem* SpellByName(const std::string& name) {
    static std::map<std::string, RE::SpellItem*> cache;
    if (auto it = cache.find(name); it != cache.end()) return it->second;
    RE::SpellItem* found = nullptr;
    if (auto* dh = RE::TESDataHandler::GetSingleton()) {
        for (auto* sp : dh->GetFormArray<RE::SpellItem>()) {
            if (sp && sp->GetSpellType() == RE::MagicSystem::SpellType::kSpell && sp->GetFullName() &&
                name == sp->GetFullName()) {
                found = sp;
                break;
            }
        }
    }
    if (!found) spdlog::warn("mirror shield: no spell named \"{}\"", name);
    cache[name] = found;
    return found;
}

// Along Link's aim: the Z-target, else the nearest hostile in front (30 degrees, 3000 units), else the fallback.
RE::Actor* AimTarget(RE::PlayerCharacter* player, RE::Actor* fallback) {
    if (auto* t = itemtools::LockedOn(); t && !t->IsDead()) return t;
    const auto pp = player->GetPosition();
    const float yaw = player->GetAngleZ();
    RE::Actor* best = nullptr;
    float bestD = 3000.0f;
    if (auto* pl = RE::ProcessLists::GetSingleton()) {
        for (auto& h : pl->highActorHandles) {
            auto a = h.get();
            if (!a || a->IsDead() || !a->IsHostileToActor(player)) continue;
            const auto ap = a->GetPosition();
            const float dx = ap.x - pp.x, dy = ap.y - pp.y, d = std::sqrt(dx * dx + dy * dy);
            if (d >= bestD || d < 1.0f) continue;
            float diff = std::fmod(std::abs(std::atan2(dx, dy) - yaw), 2.0f * ootmap::kPi);
            if (diff > ootmap::kPi) diff = 2.0f * ootmap::kPi - diff;
            if (diff > 0.52f) continue;
            best = a.get();
            bestD = d;
        }
    }
    return best ? best : fallback;
}

void Cast(RE::PlayerCharacter* player, RE::MagicItem* sp, RE::Actor* target, float effectiveness,
          bool hostileOnly = false) {
    if (!sp) return;
    if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
        caster->CastSpellImmediate(sp, false, target, effectiveness, hostileOnly, 0.0f, player);
    }
}

const char* GuardSound(int el) {
    switch (el) {
        case kFire: return "SE_ReactionHit_Guard_ShieldHylian_Fire00";
        case kFrost: return "SE_ReactionHit_Guard_ShieldHylian_Ice00";
        case kShock: return "SE_ReactionHit_Guard_ShieldHylian_Thunder00";
        default: return "SE_ReactionHit_Guard_ShieldHylian_Beam00";
    }
}

// A spray or beam bouncing off the shield: while it touches the shield, Link casts the same spell along his aim.
struct Stream {
    RE::ActorHandle caster;
    RE::MagicItem* item = nullptr;
    int element = kMagic;
    long long started = 0, lastContact = 0, lastEmit = 0, lastSound = 0;
    int casts = 0;
    std::set<std::uint32_t> hitLogged;  // actors the beam has hurt (logged once each)
};

struct State {
    std::map<std::uint32_t, Stream> streams;  // caster handle -> the spray bouncing off the shield
    int element = -1;          // the charge's element, -1 none
    float blasts = 0.0f;       // caught so far (sprays add fractions)
    int level = 0;             // whole blasts announced (charge sounds)
    long long downNs = 0;      // when the shield went down with a charge
    bool wasUp = false;
    long long lastGuardSound = 0;
    std::map<std::uint32_t, long long> lastCatch;   // caster handle -> last catch (spray contact time)
    std::map<std::uint32_t, long long> lastReflect; // caster handle -> last reflected answer to a spray
    std::map<std::uint64_t, long long> seen;        // caster+item -> last counted (one blast per cast)
    float glow = 0.0f;
} s;

// The equipped Mirror Shield glows in the charge's colour (Relics of Hyrule's OotMShield.nif, with the original OoT
// logo, or any other): its shapes are switched to self-lit while charged, and their own emissive put back after.
struct GlowSaved {
    RE::NiColor colour;
    float mult = 0.0f;
    bool ownEmit = false;
};
std::map<RE::BSLightingShaderProperty*, GlowSaved> g_glowSaved;

void SetGlow(RE::PlayerCharacter* player, int element, float mult) {
    static const float kColour[4][3] = {{1.0f, 0.45f, 0.1f}, {0.35f, 0.7f, 1.0f}, {0.7f, 0.5f, 1.0f}, {0.9f, 0.9f, 1.0f}};
    const float* c = kColour[std::clamp(element, 0, 3)];
    using F = RE::BSShaderProperty::EShaderPropertyFlag8;
    std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
        if (!o) return;
        if (auto* geo = o->AsGeometry()) {
            auto* lsp = netimmerse_cast<RE::BSLightingShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get());
            if (lsp && lsp->emissiveColor) {
                auto it = g_glowSaved.find(lsp);
                if (mult > 0.0f) {
                    if (it == g_glowSaved.end()) {
                        g_glowSaved[lsp] = {*lsp->emissiveColor, lsp->emissiveMult,
                                            lsp->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kOwnEmit)};
                        lsp->SetFlags(F::kOwnEmit, true);
                    }
                    lsp->emissiveColor->red = c[0];
                    lsp->emissiveColor->green = c[1];
                    lsp->emissiveColor->blue = c[2];
                    lsp->emissiveMult = mult;
                } else if (it != g_glowSaved.end()) {
                    *lsp->emissiveColor = it->second.colour;
                    lsp->emissiveMult = it->second.mult;
                    if (!it->second.ownEmit) lsp->SetFlags(F::kOwnEmit, false);
                    g_glowSaved.erase(it);
                }
            }
        }
        if (auto* nn = o->AsNode()) {
            for (auto& ch : nn->GetChildren()) walk(ch.get());
        }
    };
    walk(g_riderLeft.node.get());  // the shield's copy on Link while following
    for (const bool first : {false, true}) {  // the player's own shield (Skyrim's SHIELD node) otherwise
        if (auto* root = player->Get3D(first)) walk(root->GetObjectByName("SHIELD"));
    }
    if (mult <= 0.0f) g_glowSaved.clear();  // shapes gone since (a re-equip) are forgotten
}

void Reset(RE::PlayerCharacter* player, const char* why, bool failSound) {
    if (s.element >= 0 || s.blasts > 0.0f) {
        spdlog::info("mirror shield: charge lost ({}; {} {:.1f}/{})", why, s.element >= 0 ? kElementName[s.element] : "-",
                     s.blasts, g_cfg.blasts);
        if (failSound) itemtools::ToolSound("SE_Weapon_Shield_Mirror_ChargeFailure_00");
    }
    s.element = -1;
    s.blasts = 0.0f;
    s.level = 0;
    s.downNs = 0;
    if (s.glow > 0.0f) {
        SetGlow(player, kMagic, 0.0f);
        s.glow = 0.0f;
    }
}

bool PayStamina(RE::PlayerCharacter* player, float blasts) {
    if (g_cfg.stamina <= 0.0f) return true;
    auto* av = player->AsActorValueOwner();
    const float cost = g_cfg.stamina * blasts;
    if (!av || av->GetActorValue(RE::ActorValue::kStamina) < cost) return false;
    av->DamageActorValue(RE::ActorValue::kStamina, cost);
    return true;
}

void Absorb(RE::PlayerCharacter* player, int el, float amount) {
    if (s.element >= 0 && el != s.element) {  // the other element: OoT throws the charge away
        Reset(player, std::format("{} on a {} charge", kElementName[el], kElementName[s.element]).c_str(), true);
    }
    s.element = el;
    s.blasts = std::min(s.blasts + amount, static_cast<float>(g_cfg.blasts));
    const int lv = std::min(static_cast<int>(s.blasts + 1e-3f), g_cfg.blasts);
    if (lv > s.level) {
        s.level = lv;
        // the remake's charge levels 1-3 (the last one for the full charge whatever MirrorShieldBlasts is)
        const int shown = lv >= g_cfg.blasts ? 3 : std::clamp(lv * 3 / std::max(g_cfg.blasts, 1), 1, 2);
        itemtools::ToolSound(std::format("SE_Weapon_Shield_Mirror_Charge{}_Level{}_Start00", el == kFire ? "Fire" : "Ice",
                                         shown).c_str());
        spdlog::info("mirror shield: {} charge {}/{}{}", kElementName[el], lv, g_cfg.blasts,
                     lv >= g_cfg.blasts ? ": full - lower the shield to fire it" : "");
    }
    s.glow = 0.4f + 1.6f * s.blasts / static_cast<float>(g_cfg.blasts);
    SetGlow(player, el, s.glow);
}

void Release(RE::PlayerCharacter* player) {
    const int el = s.element;
    RE::Actor* target = AimTarget(player, nullptr);
    RE::SpellItem* sp = el >= 0 && el < 3 ? SpellByName(g_cfg.releaseSpell[el]) : nullptr;
    if (!sp && el == kMagic) sp = SpellByName(g_cfg.releaseSpell[kShock]);
    itemtools::ToolSound("SE_MirrorShield_Bullet_FireChargeBeam_BeamTop00");
    Cast(player, sp, target, g_cfg.power);
    spdlog::info("mirror shield: the stored {} fires: {} at {} (effectiveness {:.1f})", kElementName[el],
                 sp ? sp->GetName() : "(no spell)", target ? target->GetName() : "Link's aim", g_cfg.power);
    s.element = -1;
    s.blasts = 0.0f;
    s.level = 0;
    SetGlow(player, kMagic, 0.0f);
    s.glow = 0.0f;
}

void Reflect(RE::PlayerCharacter* player, const Catch& c, RE::Actor* caster) {
    const long long now = NowNs();
    const std::uint32_t key = c.caster.native_handle();
    if (c.spray && g_cfg.stream == 1 && c.item) {  // a spray / held beam: goes on from the shield (EmitStreams)
        auto& st = s.streams[key];
        if (!st.started || st.item != c.item) {
            st = Stream{};
            st.started = now;
            st.caster = c.caster;
            st.item = c.item;
            st.element = c.element;
            spdlog::info("mirror shield: {}'s {} bounces off the shield - Link sends it on along his aim",
                         caster ? caster->GetName() : "?", c.item->GetName());
        }
        st.lastContact = now;
        return;
    }
    if (c.spray) {  // MirrorStream=0: answered with the element's bolt now and then while it touches the shield
        if (now - s.lastReflect[key] < static_cast<long long>(g_cfg.reflectEvery * 1e9)) return;
        s.lastReflect[key] = now;
        RE::SpellItem* sp = c.element < 3 ? SpellByName(g_cfg.reflectSpell[c.element]) : nullptr;
        RE::Actor* target = AimTarget(player, caster);
        Cast(player, sp ? static_cast<RE::MagicItem*>(sp) : nullptr, target, 1.0f);
        itemtools::ToolSound("SE_Weapon_Shield_Mirror_BeamReflected00");
        static int logged = 0;
        if (logged++ < 60)
            spdlog::info("mirror shield: {}'s {} bounces off as {} at {}", caster ? caster->GetName() : "?",
                         c.item ? c.item->GetName() : "spell", sp ? sp->GetName() : "-", target ? target->GetName() : "-");
        return;
    }
    RE::Actor* target = AimTarget(player, caster);
    Cast(player, c.item, target, 1.0f);  // the spell itself, back along the aim
    itemtools::ToolSound("SE_Weapon_Shield_Mirror_BeamReflected00");
    spdlog::info("mirror shield: {}'s {} bounces back at {}", caster ? caster->GetName() : "?",
                 c.item ? c.item->GetName() : "spell", target ? target->GetName() : "-");
}

// The bounced sprays, every frame: each one still touching the shield is cast again by Link (the caster's own spell,
// a concentration spell, so a quick run of casts reads as a stream) at whoever he aims at, as OoT's witch beam leaves
// the Mirror Shield along Link's aim for as long as it hits it. The shield down or the spray gone ends it.
// The bounced beam hurts whatever it touches (user, 2026-12-01: "that beam he redirects should damage anything it
// touches"): every actor but Link (and his mount) within MirrorBeamRadius of the line from his shield to the aim, up to
// the spell's own projectile range (MirrorBeamRange at most), in his line of sight, takes the spell's hostile value
// damage (health / stamina / magicka; Flames' 8 per second...) x MirrorBeamPower for the time since the last cast,
// after its resistance to the element and to magic (each capped at Skyrim's 85 %). The casts themselves carry no
// damage then (hostile effectiveness 0): they draw the beam and make the one it reaches turn on Link.
float BeamRange(const RE::MagicItem* item) {
    float range = g_cfg.beamRange;
    for (auto* eff : item->effects) {
        if (!eff || !eff->baseEffect || !eff->baseEffect->data.projectileBase) continue;
        const float r = eff->baseEffect->data.projectileBase->data.range;
        if (r > 50.0f) range = std::min(range, r);
        break;
    }
    return range;
}

float Hurt(RE::MagicItem* item, RE::Actor* a, float dt) {
    auto* av = a->AsActorValueOwner();
    if (!av) return 0.0f;
    auto dealt = 0.0f;
    auto isPool = [](RE::ActorValue v) {
        return v == RE::ActorValue::kHealth || v == RE::ActorValue::kStamina || v == RE::ActorValue::kMagicka;
    };
    using A = RE::EffectArchetypes::ArchetypeID;
    for (auto* eff : item->effects) {
        auto* base = eff ? eff->baseEffect : nullptr;
        if (!base || !base->IsHostile()) continue;
        const auto arch = base->GetArchetype();
        if (arch != A::kValueModifier && arch != A::kDualValueModifier && arch != A::kPeakValueModifier) continue;
        float amount = eff->GetMagnitude() * dt * g_cfg.beamPower;
        if (base->data.resistVariable != RE::ActorValue::kNone)
            amount *= 1.0f - std::clamp(av->GetActorValue(base->data.resistVariable), 0.0f, 85.0f) / 100.0f;
        amount *= 1.0f - std::clamp(av->GetActorValue(RE::ActorValue::kResistMagic), 0.0f, 85.0f) / 100.0f;
        if (amount <= 0.0f) continue;
        if (isPool(base->data.primaryAV)) {
            av->DamageActorValue(base->data.primaryAV, amount);
            if (base->data.primaryAV == RE::ActorValue::kHealth) dealt += amount;
        }
        if (arch == A::kDualValueModifier && isPool(base->data.secondaryAV) && base->data.secondAVWeight > 0.0f)
            av->DamageActorValue(base->data.secondaryAV, amount * base->data.secondAVWeight);
    }
    return dealt;
}

void HurtAlongBeam(RE::PlayerCharacter* player, Stream& st, RE::Actor* target, float dt) {
    if (!st.item) return;
    RE::NiPoint3 from = player->GetPosition();
    from.z += player->GetHeight() * 0.6f;
    RE::NiPoint3 dir;
    if (target) {
        RE::NiPoint3 to = target->GetPosition();
        to.z += target->GetHeight() * 0.6f;
        dir = to - from;
    } else {
        const float yaw = player->GetAngleZ();
        dir = {std::sin(yaw), std::cos(yaw), 0.0f};
    }
    if (dir.Unitize() < 0.001f) return;
    const float range = BeamRange(st.item);
    RE::NiPointer<RE::Actor> mount;
    if (!player->GetMount(mount)) mount.reset();
    auto* pl = RE::ProcessLists::GetSingleton();
    if (!pl) return;
    for (auto& h : pl->highActorHandles) {
        auto a = h.get();
        if (!a || a.get() == player || a.get() == mount.get() || a->IsDead()) continue;
        RE::NiPoint3 p = a->GetPosition();
        const float height = a->GetHeight();
        // the actor as a vertical segment (feet to head): its nearest point to the beam's line, by sampling
        float best = 1e9f;
        float along = 0.0f;
        for (int i = 0; i <= 4; ++i) {
            RE::NiPoint3 q = p;
            q.z += height * static_cast<float>(i) / 4.0f;
            const RE::NiPoint3 d = q - from;
            const float t = d.Dot(dir);
            if (t < 0.0f || t > range) continue;
            const RE::NiPoint3 off = d - dir * t;
            const float dist = off.Length();
            if (dist < best) {
                best = dist;
                along = t;
            }
        }
        const float reach = g_cfg.beamRadius + std::min(a->GetBoundMax().x, 60.0f);  // a big body is easier to hit
        if (best > reach) continue;
        bool unused = false;
        if (!player->HasLineOfSight(a.get(), unused)) continue;
        const float dealt = Hurt(st.item, a.get(), dt);
        const std::uint32_t key = a->GetHandle().native_handle();
        if (st.hitLogged.insert(key).second)
            spdlog::info("mirror shield: the bounced {} hits {} ({:.0f} units out; {:.1f} health this cast)",
                         st.item->GetName(), a->GetName(), along, dealt);
    }
}

void EmitStreams(RE::PlayerCharacter* player, bool up, long long now) {
    for (auto it = s.streams.begin(); it != s.streams.end();) {
        auto& st = it->second;
        auto casterPtr = st.caster.get();
        RE::Actor* caster = casterPtr.get();
        const bool gone = !up || !caster || caster->IsDead() ||
                          now - st.lastContact > static_cast<long long>(g_cfg.streamGap * 1e9);
        if (gone) {
            spdlog::info("mirror shield: the bounced {} ends ({}) after {:.1f} s, {} casts",
                         st.item ? st.item->GetName() : "spray", !up ? "shield down" : "spray stopped",
                         static_cast<double>(now - st.started) / 1e9, st.casts);
            it = s.streams.erase(it);
            continue;
        }
        if (now - st.lastEmit >= static_cast<long long>(g_cfg.streamEvery * 1e9)) {
            const float dt = st.lastEmit ? std::clamp(static_cast<float>(static_cast<double>(now - st.lastEmit) / 1e9),
                                                      0.0f, 0.3f)
                                         : g_cfg.streamEvery;
            st.lastEmit = now;
            RE::Actor* target = AimTarget(player, caster);
            if (g_cfg.beamDamage) {
                Cast(player, st.item, target, 0.0f, true);  // draws the beam; the damage is HurtAlongBeam's
                HurtAlongBeam(player, st, target, dt);
            } else {
                Cast(player, st.item, target, 1.0f);
            }
            if (st.casts++ == 0 || now - st.lastSound > 1000000000LL) {
                itemtools::ToolSound("SE_Weapon_Shield_Mirror_BeamReflected00");
                st.lastSound = now;
            }
            if (st.casts == 1)
                spdlog::info("mirror shield: the bounced {} goes at {}", st.item ? st.item->GetName() : "spray",
                             target ? target->GetName() : "-");
        }
        ++it;
    }
}

// A spell missile in front of the raised Mirror Shield (item_tools.inl ShieldStopProjectiles). True: dealt with.
bool CatchProjectile(RE::PlayerCharacter* player, RE::Projectile* proj) {
    if (!g_active.load() || !proj) return false;
    auto& rt = proj->GetProjectileRuntimeData();
    auto* item = rt.spell;
    auto shooterPtr = rt.shooter.get();
    auto* caster = shooterPtr ? shooterPtr->As<RE::Actor>() : nullptr;
    if (!item || !item->IsHostile() || !Catchable(caster, item)) return false;
    float since = -1.0f;
    const bool timed = deflect::Timed(since);
    const bool reflect = g_cfg.mode == 1 || (g_cfg.mode == 3 && timed);
    if (!PayStamina(player, 1.0f)) return false;
    const int el = ElementOfItem(item);
    if (reflect) {  // the projectile itself turns round (deflect.inl's arrow bounce: shooter = Link)
        RE::Actor* target = AimTarget(player, caster);
        RE::NiPoint3 aim = target ? target->GetPosition() : proj->GetPosition() - rt.linearVelocity;
        if (target) aim.z += target->GetHeight() * 0.6f;
        RE::NiPoint3 dir = aim - proj->GetPosition();
        float speed = std::max(rt.linearVelocity.Length(), 600.0f);
        if (dir.Unitize() < 0.001f) return false;
        rt.linearVelocity = dir * speed;
        proj->data.angle.z = std::atan2(dir.x, dir.y);
        proj->data.angle.x = std::atan2(-dir.z, std::sqrt(dir.x * dir.x + dir.y * dir.y));
        rt.desiredTarget = target ? target->GetHandle() : RE::ObjectRefHandle{};
        rt.shooter = player->GetHandle();
        proj->SetActorCause(player->GetActorCause());
        itemtools::ToolSound("SE_Weapon_Shield_Mirror_BeamReflected00");
        spdlog::info("mirror shield: {} bounces back at {}", item->GetName(), target ? target->GetName() : "nobody");
        return true;
    }
    proj->Kill();
    itemtools::ToolSound(GuardSound(el));
    Absorb(player, el, 1.0f);
    s.seen[(static_cast<std::uint64_t>(rt.shooter.native_handle()) << 32) ^ item->GetFormID()] = NowNs();
    return true;
}

// Flame streams cut at the shield: their projectiles in front are removed (each counts as spray contact).
void CutStreams(RE::PlayerCharacter* player) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    const auto me = player->GetPosition();
    const float yaw = player->GetAngleZ();
    const RE::NiPoint3 fwd{std::sin(yaw), std::cos(yaw), 0.0f};
    std::vector<Catch> found;
    tes->ForEachReferenceInRange(player, 200.0f, [&](RE::TESObjectREFR* r) {
        if (!r) return RE::BSContainer::ForEachResult::kContinue;
        const auto t = r->GetFormType();
        if (t != RE::FormType::ProjectileFlame && t != RE::FormType::ProjectileCone)
            return RE::BSContainer::ForEachResult::kContinue;
        auto* proj = static_cast<RE::Projectile*>(r);
        auto& rt = proj->GetProjectileRuntimeData();
        auto shooterPtr = rt.shooter.get();
        auto* caster = shooterPtr ? shooterPtr->As<RE::Actor>() : nullptr;
        if (!rt.spell || !Catchable(caster, rt.spell)) return RE::BSContainer::ForEachResult::kContinue;
        const RE::NiPoint3 p = proj->GetPosition();
        RE::NiPoint3 d{p.x - me.x, p.y - me.y, 0.0f};
        const float dist = d.Length();
        if (dist > 1.0f && (d.x * fwd.x + d.y * fwd.y) / dist < 0.2f) return RE::BSContainer::ForEachResult::kContinue;
        Catch c;
        c.caster = caster->GetHandle();
        c.item = rt.spell;
        c.element = ElementOfItem(rt.spell);
        c.spray = true;
        float since = -1.0f;
        c.timed = deflect::Timed(since);
        found.push_back(c);
        proj->Kill();
        return RE::BSContainer::ForEachResult::kContinue;
    });
    if (!found.empty()) {
        std::lock_guard lock(g_mutex);
        for (auto& c : found) g_queue.push_back(c);
    }
}

void SetHold(RE::PlayerCharacter* player, bool hold) {
    const bool following = g_followWanted && g_ootHasPad;
    const bool pin = hold && !following;
    if (hold != g_holding.exchange(hold))
        spdlog::info("mirror shield: Link {} ({})", hold ? "holds the beam in his guard" : "lets the beam go",
                     following ? "OoT's stick held neutral" : "Skyrim's movement refused");
    g_holdMovement = pin;
    if (pin && player) {
        if (auto* pc = RE::PlayerControls::GetSingleton()) pc->data.moveInputVec = RE::NiPoint2{0.0f, 0.0f};
    }
}

void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (g_cfg.mode == 0) return;
    auto* left = (player && loaded) ? player->GetEquippedObject(true) : nullptr;
    const bool mirror = IsMirror(left);
    const bool up = mirror && !player->IsDead() && (deflect::g_up.load() || player->IsBlocking());
    if (player && loaded) {
        const auto p = player->GetPosition();
        g_px = p.x;
        g_py = p.y;
        g_yaw = player->GetAngleZ();
    }
    g_active = up;
    std::vector<Catch> q;
    {
        std::lock_guard lock(g_mutex);
        q.swap(g_queue);
    }
    if (!player || !loaded) {
        SetHold(player, false);
        return;
    }
    if (!mirror) {
        if (s.element >= 0) Reset(player, "the Mirror Shield taken off", false);
        s.streams.clear();
        SetHold(player, false);
        s.wasUp = false;
        return;
    }
    if (up) CutStreams(player);
    const long long now = NowNs();
    for (const auto& c : q) {
        auto casterPtr = c.caster.get();
        RE::Actor* caster = casterPtr.get();
        const std::uint32_t key = c.caster.native_handle();
        float amount = 1.0f;
        if (c.spray) {  // contact time since the last catch from this caster (a gap over 0.3 s starts afresh)
            const long long last = s.lastCatch[key];
            const float dt = last ? static_cast<float>(static_cast<double>(now - last) / 1e9) : 0.1f;
            s.lastCatch[key] = now;
            amount = std::clamp(dt, 0.0f, 0.3f) / g_cfg.spraySecs;
            if (dt > 0.3f) amount = 0.1f / g_cfg.spraySecs;
        } else {  // one blast per cast, whatever number of effects it has
            const std::uint64_t k = (static_cast<std::uint64_t>(key) << 32) ^ (c.item ? c.item->GetFormID() : 0u);
            if (now - s.seen[k] < 400000000LL) continue;
            s.seen[k] = now;
        }
        if (!PayStamina(player, amount)) continue;  // (the effect is already kept off this once)
        if (now - s.lastGuardSound > 300000000LL) {
            itemtools::ToolSound(GuardSound(c.element));
            s.lastGuardSound = now;
        }
        // OoT's first phase: a beam bounces for as long as the shield is in it (sprays on a held shield too, unless
        // MirrorSprayHeld=0); other blasts only inside the raise's timed window, absorbed after it
        const bool reflect = g_cfg.mode == 1 || (g_cfg.mode == 3 && (c.timed || (c.spray && g_cfg.sprayHeld)));
        if (reflect) {
            Reflect(player, c, caster);
        } else {
            Absorb(player, c.element, amount);
        }
    }
    EmitStreams(player, up, now);
    // OoT: Link holding the beam on his shield stands in his guard and can't step away (user, 2026-12-01: "link should
    // do the correct animation and should be stuck in place"). Following: host flag kStickHold - the reader feeds OoT a
    // neutral stick and passes its buttons, so R keeps OoT's own guard (Guard_Crouch; Z + R its standing shield guard)
    // and he stays put. Follow off: Skyrim's block pose, its movement input refused (g_holdMovement in plugin.cpp).
    SetHold(player, g_cfg.hold && up && !s.streams.empty());
    // OoT: lowering the charged shield fires the stored beam
    if (s.wasUp && !up && s.element >= 0) {
        if (s.blasts + 1e-3f >= static_cast<float>(g_cfg.blasts)) {
            Release(player);
        } else {
            s.downNs = now;
        }
    }
    if (!up && s.element >= 0 && s.downNs && now - s.downNs > static_cast<long long>(g_cfg.holdSecs * 1e9)) {
        Reset(player, "held too long with the shield down", true);
    }
    if (up) s.downNs = 0;
    // a full charge pulses
    if (s.element >= 0 && s.blasts + 1e-3f >= static_cast<float>(g_cfg.blasts)) {
        SetGlow(player, s.element, 1.6f + 0.6f * std::sin(static_cast<float>(now % 2000000000LL) / 1e9f * 6.2831853f));
    }
    s.wasUp = up;
    if (s.seen.size() > 512) s.seen.clear();
}

}  // namespace mirrorshield
