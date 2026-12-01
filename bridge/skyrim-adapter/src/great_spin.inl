// The Great Spin perk (user, 2026-11-29: "can you add a perk to the skyrim skill tree that will enable the great spin
// function in skyrim from OOT", then "make sure great spin has the same or very similar visual effect as it does in
// oot"). Included by plugin.cpp inside its anonymous namespace after oot_magic.inl (needs ootmagic::, g_link,
// LinkJoint, LoadModelCopy, g_linkChild, g_engaged, kModelUnits).
//
// The perk: PERK OoTBridge_GreatSpin in OoTBridgeGreatSpin.esp (tools/make_great_spin_esp.py; a light plugin with no
// masters, needs One-Handed 30). At data load it is hung in the One-Handed constellation as a child of Fighting Stance
// (Skyrim.esm 0x52D50, else the perk named "Fighting Stance", else the tree's root), on the nearest free grid cell
// above it, by adding a BGSSkillPerkTreeNode at run time - no skill tree record is overridden, so perk overhauls keep
// theirs. Buying it is Skyrim's: a perk point in the skills menu.
//
// What it does (OoT's own rule, z_player.c: holding B past the normal spin charge, with magic, makes the big spin):
// a spin attack that starts after the sword button was held at least GreatSpinCharge seconds (the reader's
// guest_action_flags charge, ootbridge_reader.py AttackWatch) becomes the Great Spin when the player has the perk and
// GreatSpinMagic OoT magic units (x 100/48 magicka, the one meter oot_magic.inl keeps): the magic is spent, the spin
// reaches GreatSpinReach all around instead of SpinReach and hits GreatSpinDamage x a slash (the plain spin: 1.5 x) with
// a GreatSpinStagger stagger. Magic damage (user, 2026-11-29: "can you make the extra damage and radius from great
// spin do magic damage in skyrim"): within SpinReach the blade still lands a plain spin (Skyrim's melee hit + 0.5 x);
// what the Great Spin adds (GreatSpinDamage - 1.5 x a slash) is magic damage, and actors in the wider ring
// (SpinReach .. GreatSpinReach) take only that. It is SPEL OoTBridge_GreatSpinMagic (the esp's 0x802: Value Modifier
// on Health, resisted by Magic Resistance, no skill) cast with CastSpellImmediate from the player, the damage as the
// magnitude override - so Magic Resistance, Spell Absorption, aggression and assault work as for any hostile spell. Without the perk, or short of magic, a charged spin is a plain spin attack (as in OoT
// without magic). Every spin logs its charge time, so GreatSpinCharge can be matched to OoT's.
//
// The look (OoT's En_M_Thunder big spin; the remake's Ply_Attack_Rotation_Light / Ply_ChargeLv3 effects in
// romfs/Effect/static.vsetb, built by tools/export_great_spin_nif.py from the remake's own textures):
//  - charging: once the charge is long enough for a Great Spin (perk owned, magic enough), the blade glows gold and
//    flickers (meshes\oot\fx\great_spin_glow.nif on the sword joint, Weapon_L - OoT Link is left-handed);
//  - the spin: a band of light streaks whirls round Link at sword height (meshes\oot\fx\great_spin.nif: GreatSpin_Core
//    streaks, GreatSpin_Haze wisps). It flashes out from 55% to the full GreatSpinReach in 0.12 s, whirls (core and
//    haze at different speeds, the streaks sliding round), holds, then fades by 0.8 s; pale gold core over an orange
//    haze, OoT's prim/env colours for the big spin (255,255,170 / 255,100,0).

namespace greatspin {

struct Cfg {
    bool on = true;
    float charge = 1.0f;     // seconds the sword button must be held (0.25 steps, max 1.75: the reader's resolution)
    float reach = 300.0f;    // Skyrim units, all around
    float damage = 3.0f;     // x a slash's damage (the plain spin is 1.5 x)
    float magic = 12.0f;     // OoT magic units (48 = the normal meter = 100 magicka)
    float stagger = 1.0f;    // staggerMagnitude (the plain spin 0.5)
    // (2026-11-30, "the damage area should be wherever the sword is at the time") the extra reach is the blade drawn
    // out to GreatSpinReach and swept with it (blade_hit.inl); this is that extension's half thickness, units
    float band = 40.0f;
    bool look = true;
} g_cfg;

constexpr const char* kPlugin = "OoTBridgeGreatSpin.esp";
constexpr RE::FormID kPerkLocal = 0x800;
constexpr RE::FormID kSpellLocal = 0x802;  // OoTBridge_GreatSpinMagic (its effect: 0x801)
constexpr RE::FormID kFightingStance = 0x52D50;  // Skyrim.esm
constexpr float kSwirlSeconds = 0.8f;

RE::BGSPerk* g_perk = nullptr;
RE::SpellItem* g_spell = nullptr;
bool g_active = false;   // the current spin is a Great Spin (until the next swing starts)
Clock::time_point g_start{};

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
            if (key == "GreatSpin") g_cfg.on = std::stoi(value) != 0;
            if (key == "GreatSpinLook") g_cfg.look = std::stoi(value) != 0;
            num("GreatSpinCharge", g_cfg.charge, 0.0f, 7 * ootbridge::guest_action_flags::kChargeUnit);
            num("GreatSpinReach", g_cfg.reach, 10.0f, 2000.0f);
            num("GreatSpinDamage", g_cfg.damage, 0.0f, 20.0f);
            num("GreatSpinMagic", g_cfg.magic, 0.0f, 96.0f);
            num("GreatSpinStagger", g_cfg.stagger, 0.0f, 2.0f);
            num("GreatSpinBand", g_cfg.band, 0.0f, 300.0f);
        } catch (...) {
        }
    }
    spdlog::info("great spin: GreatSpin={} charge {:.2f} s, reach {:.0f}, damage x{:.1f}, magic {:.0f} units, stagger "
                 "{:.2f}, look {}", g_cfg.on, g_cfg.charge, g_cfg.reach, g_cfg.damage, g_cfg.magic, g_cfg.stagger,
                 g_cfg.look);
}

// ---- the perk in the One-Handed tree (kDataLoaded) ----
void InstallPerk() {
    LoadSettings();
    auto* dh = RE::TESDataHandler::GetSingleton();
    g_perk = dh ? dh->LookupForm<RE::BGSPerk>(kPerkLocal, kPlugin) : nullptr;
    if (!g_perk) {
        spdlog::warn("great spin: {} is not in the load order: no Great Spin perk (tick it in the mod manager)", kPlugin);
        return;
    }
    g_spell = dh->LookupForm<RE::SpellItem>(kSpellLocal, kPlugin);
    spdlog::info("great spin: magic damage spell {}", g_spell ? std::format("{:08X}", g_spell->GetFormID())
                                                               : std::string("NOT found (rebuild the esp): plain damage"));
    auto* av = RE::ActorValueList::GetActorValueInfo(RE::ActorValue::kOneHanded);
    if (!av || !av->perkTree) {
        spdlog::warn("great spin: no One-Handed perk tree; the perk can't be placed");
        return;
    }
    std::vector<RE::BGSSkillPerkTreeNode*> nodes;
    std::vector<RE::BGSSkillPerkTreeNode*> todo{av->perkTree};
    while (!todo.empty()) {
        auto* n = todo.back();
        todo.pop_back();
        if (!n || std::find(nodes.begin(), nodes.end(), n) != nodes.end()) continue;
        nodes.push_back(n);
        for (auto* c : n->children) todo.push_back(c);
    }
    std::uint32_t maxIndex = 0;
    RE::BGSSkillPerkTreeNode *byId = nullptr, *byName = nullptr;
    std::vector<std::pair<std::int64_t, std::int64_t>> used;
    for (auto* n : nodes) {
        maxIndex = std::max(maxIndex, n->index);
        used.emplace_back(n->perkGridX, n->perkGridY);
        if (n->perk == g_perk) {
            spdlog::info("great spin: the perk is already in the One-Handed tree (node {})", n->index);
            return;
        }
        if (n->perk && n->perk->GetFormID() == kFightingStance) byId = n;
        if (n->perk && n->perk->GetName() && std::string_view(n->perk->GetName()) == "Fighting Stance") byName = n;
        spdlog::info("great spin: One-Handed node {} {} grid ({}, {}) pos ({:.2f}, {:.2f}), {} children", n->index,
                     n->perk ? n->perk->GetName() : "(root)", n->perkGridX, n->perkGridY, n->horizontalPosition,
                     n->verticalPosition, n->children.size());
    }
    auto* parent = byId ? byId : byName ? byName : av->perkTree;
    // the nearest free grid cell, above the parent first (the constellation grows upward)
    static constexpr int kTry[][2] = {{0, 1}, {1, 1}, {-1, 1}, {1, 0}, {-1, 0}, {0, 2}, {1, 2}, {-1, 2}, {2, 1},
                                      {-2, 1}, {2, 2}, {-2, 2}, {2, 0}, {-2, 0}, {0, 3}, {1, 3}, {-1, 3}};
    std::int64_t gx = parent->perkGridX, gy = static_cast<std::int64_t>(parent->perkGridY) + 1;
    for (auto& t : kTry) {
        const std::int64_t x = static_cast<std::int64_t>(parent->perkGridX) + t[0];
        const std::int64_t y = static_cast<std::int64_t>(parent->perkGridY) + t[1];
        if (x >= 0 && y >= 0 && std::find(used.begin(), used.end(), std::pair<std::int64_t, std::int64_t>{x, y}) == used.end()) {
            gx = x;
            gy = y;
            break;
        }
    }
    auto* node = new RE::BGSSkillPerkTreeNode(static_cast<std::int32_t>(maxIndex + 1), av);
    node->perk = g_perk;
    node->unk48 = parent->unk48;
    node->perkGridX = static_cast<std::uint32_t>(gx);
    node->perkGridY = static_cast<std::uint32_t>(gy);
    node->horizontalPosition = 0.0f;
    node->verticalPosition = 0.0f;
    node->associatedSkill = av;
    parent->children.push_back(node);
    node->parents.push_back(parent);
    spdlog::info("great spin: perk {:08X} placed in the One-Handed tree as node {} under {} at grid ({}, {})",
                 g_perk->GetFormID(), node->index, parent->perk ? parent->perk->GetName() : "the root", gx, gy);
}

bool Owned(RE::PlayerCharacter* p) { return g_perk && p && p->HasPerk(g_perk); }

float Cost() { return g_cfg.magic * ootmagic::kMagickaPerUnit; }

bool CanPay(RE::PlayerCharacter* p) {
    return p && p->AsActorValueOwner()->GetActorValue(RE::ActorValue::kMagicka) + 0.01f >= Cost();
}

float ChargeOf(std::uint8_t flags) {
    namespace af = ootbridge::guest_action_flags;
    return static_cast<float>((flags & af::kChargeMask) >> af::kChargeShift) * af::kChargeUnit;
}

// ---- the look ----
RE::NiPointer<RE::NiNode> g_swirl, g_glow;  // our nodes (the models under them)
RE::NiAVObject *g_core = nullptr, *g_haze = nullptr;
RE::BSEffectShaderMaterial *g_coreMat = nullptr, *g_hazeMat = nullptr, *g_glowMat = nullptr;
bool g_loadTried = false;

RE::BSEffectShaderMaterial* MaterialOf(RE::NiAVObject* obj) {
    auto* geo = obj ? obj->AsGeometry() : nullptr;
    if (!geo) return nullptr;
    auto* fx = netimmerse_cast<RE::BSEffectShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get());
    return fx ? static_cast<RE::BSEffectShaderMaterial*>(fx->GetBaseMaterial()) : nullptr;
}

void Detach(RE::NiPointer<RE::NiNode>& n) {
    if (n && n->parent) n->parent->DetachChild(n.get());
}

bool EnsureModels() {
    if (g_swirl && g_glow) return true;
    if (g_loadTried) return false;
    g_loadTried = true;
    auto* swirl = LoadModelCopy("oot\\fx\\great_spin.nif");
    auto* glow = LoadModelCopy("oot\\fx\\great_spin_glow.nif");
    if (!swirl || !glow) {
        spdlog::warn("great spin: meshes\\oot\\fx\\great_spin{}.nif not loaded; the Great Spin has no look",
                     swirl ? "_glow" : "");
        return false;
    }
    auto* a = RE::NiNode::Create(1);
    a->name = "OoTGreatSpin";
    a->AttachChild(swirl, true);
    g_swirl.reset(a);
    auto* b = RE::NiNode::Create(1);
    b->name = "OoTGreatSpinGlow";
    b->AttachChild(glow, true);
    g_glow.reset(b);
    g_core = swirl->GetObjectByName("GreatSpin_Core");
    g_haze = swirl->GetObjectByName("GreatSpin_Haze");
    g_coreMat = MaterialOf(g_core);
    g_hazeMat = MaterialOf(g_haze);
    g_glowMat = MaterialOf(glow->GetObjectByName("GreatSpin_Glow"));
    spdlog::info("great spin: look loaded (core {}, haze {}, glow {})", g_coreMat ? "ok" : "MISSING",
                 g_hazeMat ? "ok" : "MISSING", g_glowMat ? "ok" : "MISSING");
    return true;
}

void SetRotY(RE::NiMatrix3& m, float a) {
    const float c = std::cos(a), s = std::sin(a);
    m.entry[0][0] = c;    m.entry[0][1] = 0.0f; m.entry[0][2] = s;
    m.entry[1][0] = 0.0f; m.entry[1][1] = 1.0f; m.entry[1][2] = 0.0f;
    m.entry[2][0] = -s;   m.entry[2][1] = 0.0f; m.entry[2][2] = c;
}

void Tint(RE::BSEffectShaderMaterial* m, float r, float g, float b, float a, float scale) {
    if (!m) return;
    m->baseColor.red = r;
    m->baseColor.green = g;
    m->baseColor.blue = b;
    m->baseColor.alpha = a;
    m->baseColorScale = scale;
}

// The whirl, t seconds into the Great Spin. false: done.
bool PlaceSwirl(float t) {
    auto* root = g_link.root.get();
    if (!root || !g_swirl || t >= kSwirlSeconds) {
        Detach(g_swirl);
        return false;
    }
    if (g_swirl->parent != root) {
        Detach(g_swirl);
        root->AttachChild(g_swirl.get(), true);
    }
    const float k = g_linkChild ? 0.72f : 1.0f;
    const float grow = std::clamp(t / 0.12f, 0.0f, 1.0f), ease = 1.0f - (1.0f - grow) * (1.0f - grow);
    // the band is 1 m (kModelUnits) round in model units; its world radius = local scale x the root's world scale
    const float rootScale = root->world.scale > 0.01f ? root->world.scale : 1.0f;
    const float radius = g_cfg.reach * (0.55f + 0.45f * ease);
    auto& l = g_swirl->local;
    SetRotY(l.rotate, 0.0f);
    l.translate = {0.0f, 0.85f * k * kModelUnits, 0.0f};  // sword height (model Y is up)
    l.scale = radius / (kModelUnits * rootScale);
    if (g_core) SetRotY(g_core->local.rotate, -t * 21.0f);  // the whirl: core fast, haze slower
    if (g_haze) SetRotY(g_haze->local.rotate, -t * 12.0f + 0.7f);
    const float fade = t < 0.42f ? 1.0f : std::max(0.0f, 1.0f - (t - 0.42f) / (kSwirlSeconds - 0.42f));
    const float flash = 1.0f + 1.2f * std::max(0.0f, 1.0f - t / 0.15f);  // bright as it bursts out
    Tint(g_coreMat, 1.0f, 1.0f, 170.0f / 255.0f, fade, 1.6f * flash);
    Tint(g_hazeMat, 1.0f, 100.0f / 255.0f, 0.0f, 0.85f * fade, 1.3f * flash);
    if (g_coreMat) g_coreMat->texCoordOffset[0].x = std::fmod(t * 1.7f, 1.0f);  // streaks sliding round
    if (g_hazeMat) g_hazeMat->texCoordOffset[0].x = std::fmod(t * 0.6f, 1.0f);
    RE::NiUpdateData update{};
    g_swirl->Update(update);
    return true;
}

// The charged blade (t: seconds since the glow came on).
void PlaceGlow(bool on, float t) {
    auto* sword = on ? LinkJoint("Weapon_L") : nullptr;
    if (!sword || !g_glow) {
        Detach(g_glow);
        return;
    }
    if (g_glow->parent != sword) {
        Detach(g_glow);
        sword->AttachChild(g_glow.get(), true);
    }
    auto& l = g_glow->local;
    {  // the crossed quads turn about the blade (the joint's +Z)
        const float c = std::cos(t * 9.0f), s = std::sin(t * 9.0f);
        l.rotate.entry[0][0] = c;    l.rotate.entry[0][1] = -s;   l.rotate.entry[0][2] = 0.0f;
        l.rotate.entry[1][0] = s;    l.rotate.entry[1][1] = c;    l.rotate.entry[1][2] = 0.0f;
        l.rotate.entry[2][0] = 0.0f; l.rotate.entry[2][1] = 0.0f; l.rotate.entry[2][2] = 1.0f;
    }
    l.translate = {0.0f, 0.0f, 0.0f};
    l.scale = g_linkChild ? 0.72f : 1.0f;
    // OoT's charge flicker: a quick shimmer over a slower swell, brighter as it first comes on
    const float in = std::clamp(t / 0.15f, 0.0f, 1.0f);
    const float pulse = 0.65f + 0.2f * std::sin(t * 6.2831853f * 2.0f) + 0.15f * std::sin(t * 6.2831853f * 11.0f);
    Tint(g_glowMat, 1.0f, 0.82f, 0.35f, in * pulse, 1.4f + 0.8f * std::max(0.0f, 1.0f - t / 0.2f));
    RE::NiUpdateData update{};
    g_glow->Update(update);
}

// ---- the swing ----
// Every OoT swing as it starts (plugin.cpp UpdateSwingAttacks; kind 0 = not a sword swing).
void OnSwingStart(RE::PlayerCharacter* p, std::uint8_t kind, std::uint8_t flags) {
    g_active = false;
    if (kind != ootbridge::guest_action::kSpin || !g_cfg.on || !p) return;
    const float charge = ChargeOf(flags);
    if (charge + 0.01f < g_cfg.charge) {
        spdlog::info("great spin: spin attack charged {:.2f} s (a Great Spin needs {:.2f} s)", charge, g_cfg.charge);
        return;
    }
    if (!Owned(p)) {
        spdlog::info("great spin: charged spin ({:.2f} s) without the Great Spin perk: a plain spin attack", charge);
        return;
    }
    auto* av = p->AsActorValueOwner();
    const float have = av->GetActorValue(RE::ActorValue::kMagicka), cost = Cost();
    if (have + 0.01f < cost) {
        spdlog::info("great spin: charged spin ({:.2f} s), {:.0f} magicka of {:.0f}: a plain spin attack", charge, have, cost);
        return;
    }
    if (cost > 0.0f) {
        av->DamageActorValue(RE::ActorValue::kMagicka, cost);
        ootmagic::g_lastMagicka = av->GetActorValue(RE::ActorValue::kMagicka);  // the no-regen block's reference
    }
    g_active = true;
    g_start = Clock::now();
    if (g_cfg.look && EnsureModels()) PlaceSwirl(0.0f);
    spdlog::info("great spin: GREAT SPIN (charged {:.2f} s): {:.0f} magicka ({:.0f} left), reach {:.0f}, x{:.1f}", charge,
                 cost, av->GetActorValue(RE::ActorValue::kMagicka), g_cfg.reach, g_cfg.damage);
}

bool Active() { return g_active; }
float SpinReach() { return g_active ? g_cfg.reach : g_settings.spinReach; }
float MagicMult() { return g_active ? std::max(0.0f, g_cfg.damage - 1.5f) : 0.0f; }

// The Great Spin's magic damage on one actor (plugin.cpp OoTSwordHit).
void MagicHit(RE::PlayerCharacter* p, RE::Actor* target, float amount) {
    if (!p || !target || amount <= 0.0f) return;
    auto* av = target->AsActorValueOwner();
    const float before = av->GetActorValue(RE::ActorValue::kHealth);
    auto* caster = g_spell ? p->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
    if (caster) {
        caster->CastSpellImmediate(g_spell, false, target, 1.0f, false, amount, p);
    } else {  // no spell: Magic Resistance by hand (Skyrim's 85% cap)
        const float resist = std::clamp(av->GetActorValue(RE::ActorValue::kResistMagic), 0.0f, 85.0f);
        target->DoDamage(amount * (1.0f - resist / 100.0f), p, false);
    }
    spdlog::info("great spin: {:.1f} magic damage on {} ({}; magic resist {:.0f}%): health {:.1f} -> {:.1f}", amount,
                 target->GetName(), caster ? "spell" : "no spell, DoDamage", av->GetActorValue(RE::ActorValue::kResistMagic),
                 before, av->GetActorValue(RE::ActorValue::kHealth));
}
float Stagger(float plain) { return g_active ? g_cfg.stagger : plain; }
float Band() { return g_cfg.band; }

// Main thread, every frame. flags: GuestState::actionFlags (0 when OoT's attacks aren't watched).
void Tick(RE::PlayerCharacter* p, bool loaded, std::uint8_t flags, bool inEvent) {
    const auto now = Clock::now();
    const bool on = g_cfg.on && g_cfg.look && p && loaded && g_engaged && g_link.root && !p->IsDead();
    if (!on) {
        Detach(g_swirl);
        Detach(g_glow);
        return;
    }
    const float t = std::chrono::duration<float>(now - g_start).count();
    const bool swirl = g_active && t < kSwirlSeconds && EnsureModels() && PlaceSwirl(t);
    // the blade glows once a release would be a Great Spin
    namespace af = ootbridge::guest_action_flags;
    static Clock::time_point glowSince{};
    static bool glowing = false;
    const bool swordOut = (flags & af::kSwordOut) || !(flags & af::kSwordKnown);
    const bool ready = !swirl && !inEvent && (flags & af::kCharging) && swordOut &&
                       ChargeOf(flags) + 0.01f >= g_cfg.charge && Owned(p) && CanPay(p);
    if (ready && !glowing) {
        glowSince = now;
        spdlog::info("great spin: charged - the blade glows");
    }
    glowing = ready;
    if (ready && EnsureModels()) {
        PlaceGlow(true, std::chrono::duration<float>(now - glowSince).count());
    } else {
        PlaceGlow(false, 0.0f);
    }
}

}  // namespace greatspin
