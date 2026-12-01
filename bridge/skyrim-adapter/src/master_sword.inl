// The Master Sword's blade of evil's bane (user, 2026-11-29: "can you add a custom glow effect to the master sword, i
// want it to be similar to the glow effect that the master sword has in botw/totk. however i want want it to glow when
// the enchanment is active. the enchament should be that it does 1.5x damage to undead, daedra and dragons. it should
// also have the banish daedra effect that will banish daedra that are lower level than link, this should scale with
// his level").
// A weapon whose name holds "Master Sword" (Relics of Hyrule's sleeping / awakened / true ones; not its Corrupt or False
// Master Swords: MasterSwordNames / MasterSwordExclude):
//  - its hits on undead, daedra and dragons (ActorTypeUndead / ActorTypeDaedra / ActorTypeDragon, and Vampire: the
//    MasterSwordFoes keywords) do MasterSwordBonus (1.5) times the damage. The player's melee hits pass the ProcessHit
//    wrapper shield_deflect.inl puts on Skyrim's melee hit (EngineMeleeHit, ID 38627), which hands them here.
//  - a hit on a daedra of a lower level than Link's (the player's level, so it grows with him) banishes it: summoned
//    ones through Skyrim's own Banish (an enchantment with the Banish archetype, cast with Link's level as its
//    magnitude: its light and the summon's end), others (Dremora, wild atronachs) with MasterSwordBanishWild=1 are
//    sent back the same way and die. Never essential actors or bosses. MasterSwordBanish=0 turns it off.
//  - the blade glows like BotW's while the enchantment is active: drawn, with a living foe of those kinds within
//    MasterSwordSense units. The remake's Master Sword (tools/export_relics_nifs.py) carries two additive cyan shells
//    round its blade under the hidden node "MasterSwordGlow"; it is shown and faded in (MasterSwordFade seconds), with a
//    slow shimmer, and a bonus hit flares it. On Link's copy (g_riderRight) and on the player's own model.
// Included in plugin.cpp after mirror_shield.inl.

namespace mastersword {

struct Cfg {
    bool on = true;
    std::vector<std::string> names{"master sword"};
    std::vector<std::string> exclude{"corrupt", "false", "broken"};
    std::vector<std::string> foes{"ActorTypeUndead", "ActorTypeDaedra", "ActorTypeDragon", "Vampire"};
    float bonus = 1.5f;
    bool banish = true;
    bool banishWild = true;
    float sense = 3000.0f;
    float fade = 0.6f;
    float bright = 0.9f;   // MasterSwordGlow (user, 2026-11-29: "make the glow a bit less intense", then "glow is still too bright": 2.5 -> 1.5 -> 0.9)
    bool trails = true;           // MasterSwordTrails: cyan afterimages behind a fast swing while the glow is on
    float trailLife = 0.18f;      // s an afterimage lasts (fading)
    float trailSpeed = 450.0f;    // the blade tip's speed (units/s) that leaves a trail
    float trailSpacing = 5.0f;    // tip travel (units) between afterimages: gaps filled between frames
    float trailBright = 0.8f;     // of the blade glow's brightness
    bool light = true;            // MasterSwordLight: the glowing blade lights what is round it (2026-12-01)
    float lightRadius = 220.0f;   // MasterSwordLightRadius (units)
    float lightStrength = 1.6f;   // MasterSwordLightStrength (at full glow, before the pulse)
} g_cfg;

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
            if (key == "MasterSword") g_cfg.on = std::stoi(value) != 0;
            if (key == "MasterSwordNames" && !value.empty()) g_cfg.names = mirrorshield::SplitList(value);
            if (key == "MasterSwordExclude") g_cfg.exclude = mirrorshield::SplitList(value);
            if (key == "MasterSwordFoes" && !value.empty()) {
                g_cfg.foes.clear();
                std::string cur;
                for (char c : value + ",") {  // keywords keep their case
                    if (c == ',' || c == ';') {
                        const auto a = cur.find_first_not_of(" \t"), b = cur.find_last_not_of(" \t");
                        if (a != std::string::npos) g_cfg.foes.push_back(cur.substr(a, b - a + 1));
                        cur.clear();
                    } else {
                        cur += c;
                    }
                }
            }
            if (key == "MasterSwordBanish") g_cfg.banish = std::stoi(value) != 0;
            if (key == "MasterSwordBanishWild") g_cfg.banishWild = std::stoi(value) != 0;
            num("MasterSwordBonus", g_cfg.bonus, 1.0f, 10.0f);
            num("MasterSwordSense", g_cfg.sense, 0.0f, 20000.0f);
            num("MasterSwordFade", g_cfg.fade, 0.05f, 5.0f);
            num("MasterSwordGlow", g_cfg.bright, 0.0f, 10.0f);
            if (key == "MasterSwordTrails") g_cfg.trails = std::stoi(value) != 0;
            num("MasterSwordTrailLife", g_cfg.trailLife, 0.03f, 2.0f);
            num("MasterSwordTrailSpeed", g_cfg.trailSpeed, 0.0f, 10000.0f);
            num("MasterSwordTrailSpacing", g_cfg.trailSpacing, 1.0f, 100.0f);
            num("MasterSwordTrailGlow", g_cfg.trailBright, 0.0f, 5.0f);
            if (key == "MasterSwordLight") g_cfg.light = std::stoi(value) != 0;
            num("MasterSwordLightRadius", g_cfg.lightRadius, 20.0f, 2000.0f);
            num("MasterSwordLightStrength", g_cfg.lightStrength, 0.0f, 20.0f);
        } catch (...) {
        }
    }
    spdlog::info("master sword: MasterSword={} x{:.2f} vs {} foe keywords, banish {} (wild {}), sense {:.0f}, glow {:.1f}",
                 g_cfg.on, g_cfg.bonus, g_cfg.foes.size(), g_cfg.banish, g_cfg.banishWild, g_cfg.sense, g_cfg.bright);
}

bool WantsHitHook() { return g_cfg.on && (g_cfg.bonus > 1.0f || g_cfg.banish); }

bool IsMasterSword(const RE::TESForm* f) {
    if (!f || !f->IsWeapon()) return false;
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

bool IsFoe(RE::Actor* a) {
    if (!a) return false;
    for (const auto& k : g_cfg.foes) {
        if (a->HasKeywordString(k)) return true;
    }
    return false;
}

std::atomic<long long> g_flashNs{0};  // the last bonus hit (the glow flares)

// Skyrim's own Banish: an enchantment whose effect has the Banish archetype (the strongest found)
RE::MagicItem* BanishSpell() {
    static bool looked = false;
    static RE::MagicItem* found = nullptr;
    if (looked) return found;
    looked = true;
    float best = -1.0f;
    if (auto* dh = RE::TESDataHandler::GetSingleton()) {
        for (auto* e : dh->GetFormArray<RE::EnchantmentItem>()) {
            if (!e) continue;
            for (auto* eff : e->effects) {
                if (eff && eff->baseEffect && eff->baseEffect->HasArchetype(RE::EffectSetting::Archetype::kBanish) &&
                    eff->GetMagnitude() > best) {
                    best = eff->GetMagnitude();
                    found = e;
                }
            }
        }
    }
    spdlog::info("master sword: Skyrim's Banish: {}", found ? std::format("{} ({:08X})", found->GetName(), found->GetFormID())
                                                           : std::string("none found - banishing without its light"));
    return found;
}

void Banish(RE::PlayerCharacter* player, RE::Actor* t) {
    if (!t || t->IsDead() || !t->HasKeywordString("ActorTypeDaedra")) return;
    const auto lv = t->GetLevel(), mine = player->GetLevel();
    if (lv >= mine || t->IsEssential() || itemtools::IsBoss(t)) return;
    const bool summoned = t->IsCommandedActor() || t->IsSummoned();
    if (!summoned && !g_cfg.banishWild) return;
    if (auto* sp = BanishSpell()) {
        if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
            caster->CastSpellImmediate(sp, false, t, 1.0f, false, static_cast<float>(mine), player);
        }
    }
    if (!summoned || !BanishSpell()) t->KillImmediate();  // Skyrim's Banish only sends summons back
    spdlog::info("master sword: {} (level {}) banished by Link (level {}){}", t->GetName(), lv, mine,
                 summoned ? " - a summon" : "");
}

// shield_deflect.inl's ProcessHit wrapper: a melee hit by the player, before Skyrim applies it (the attacker's frame).
void OnPlayerHit(RE::Actor* target, RE::HitData& hit) {
    if (!g_cfg.on || !target || target->IsDead() || !IsMasterSword(hit.weapon) || !IsFoe(target)) return;
    if (g_cfg.bonus > 1.0f) {
        hit.totalDamage *= g_cfg.bonus;
        hit.physicalDamage *= g_cfg.bonus;
    }
    g_flashNs = NowNs();
    const bool daedra = g_cfg.banish && target->HasKeywordString("ActorTypeDaedra");
    static int logged = 0;
    if (logged++ < 100)
        spdlog::info("master sword: {} hit x{:.2f} ({:.1f} damage){}", target->GetName(), g_cfg.bonus, hit.totalDamage,
                     daedra ? std::format(", daedra level {} vs Link's {}", target->GetLevel(),
                                          RE::PlayerCharacter::GetSingleton()->GetLevel()) : std::string());
    if (daedra) {
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([h = target->GetHandle()]() {
                auto a = h.get();
                if (auto* p = RE::PlayerCharacter::GetSingleton(); a && p) Banish(p, a.get());
            });
        }
    }
}

// ---- the glow ----
float g_glow = 0.0f;   // 0..1, faded
std::map<RE::BSLightingShaderProperty*, float> g_baseMult;  // each shell's own brightness from the NIF

void ApplyGlow(RE::NiAVObject* root, float amount, float pulse) {
    if (!root) return;
    auto* node = root->GetObjectByName("MasterSwordGlow");
    if (!node) return;
    auto* nn = node->AsNode();
    if (amount <= 0.01f) {  // dark: each shell's own brightness back (a later fade-in reads it), then hidden
        if (nn) {
            for (auto& ch : nn->GetChildren()) {
                auto* geo = ch ? ch->AsGeometry() : nullptr;
                auto* lsp = geo ? netimmerse_cast<RE::BSLightingShaderProperty*>(
                                      geo->GetGeometryRuntimeData().shaderProperty.get())
                                : nullptr;
                if (auto it = lsp ? g_baseMult.find(lsp) : g_baseMult.end(); it != g_baseMult.end()) {
                    lsp->emissiveMult = it->second;
                }
            }
        }
        node->SetAppCulled(true);
        return;
    }
    node->SetAppCulled(false);
    if (nn) {
        for (auto& ch : nn->GetChildren()) {
            auto* geo = ch ? ch->AsGeometry() : nullptr;
            auto* lsp = geo ? netimmerse_cast<RE::BSLightingShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get())
                            : nullptr;
            if (!lsp) continue;
            auto [it, fresh] = g_baseMult.try_emplace(lsp, lsp->emissiveMult);
            lsp->emissiveMult = it->second * g_cfg.bright * amount * pulse;
        }
    }
}

// The glow as a light source (user, 2026-12-01, with True Light's darker interiors: "what about the master sword glow?"):
// a point light in the glow's cyan at the middle of the glowing blade - Link's copy while following, else the drawn
// sword - rising and fading with the glow and its shimmer, flaring with a bonus hit. MasterSwordLight /
// MasterSwordLightRadius / MasterSwordLightStrength; inverse-square like True Light's lights (bridge_light.inl).
struct SwordLight {
    RE::NiPointer<RE::NiPointLight> light;
    RE::NiPointer<RE::NiNode> host;
    RE::ShadowSceneNode* scene = nullptr;
} g_light;

void LightOff() {
    if (g_light.light && g_light.scene) g_light.scene->RemoveLight(g_light.light.get());
    g_light.scene = nullptr;
    if (g_light.light && g_light.host) g_light.host->DetachChild(g_light.light.get());
    g_light.light.reset();
    g_light.host.reset();
}

void LightTick(RE::PlayerCharacter* player, float amount, float pulse) {
    if (!g_cfg.light || amount <= 0.01f) {
        LightOff();
        return;
    }
    RE::NiAVObject* glow = g_riderRight.node ? g_riderRight.node->GetObjectByName("MasterSwordGlow") : nullptr;
    if (!glow)
        if (auto* r = player->Get3D(false)) glow = r->GetObjectByName("MasterSwordGlow");
    auto* host = glow ? glow->AsNode() : nullptr;
    if (!host || host->GetAppCulled()) {
        LightOff();
        return;
    }
    if (g_light.host.get() != host) {
        LightOff();
        auto* l = bombfx::MakeLight(host, "OoTBridgeMasterSwordLight");
        if (!l) return;
        g_light.light.reset(l);
        g_light.host.reset(host);
        spdlog::info("master sword: the glowing blade lights its surroundings (radius {:.0f})", g_cfg.lightRadius);
    }
    // at the middle of the glowing blade (its shells' bound)
    const auto& w = host->world;
    const float s = w.scale > 1e-4f ? w.scale : 1.0f;
    if (host->worldBound.radius > 1.0f)
        g_light.light->local.translate = (w.rotate.Transpose() * (host->worldBound.center - w.translate)) / s;
    bombfx::SetLight(g_light.light.get(), 0.5f, 0.85f, 1.0f, g_cfg.lightRadius, g_cfg.lightStrength * amount * pulse);
    if (!g_light.scene) g_light.scene = bombfx::AddLight(g_light.light.get());
}

bool FoeNear(RE::PlayerCharacter* player) {
    auto* pl = RE::ProcessLists::GetSingleton();
    if (!pl || g_cfg.sense <= 0.0f) return false;
    const auto at = player->GetPosition();
    for (auto& h : pl->highActorHandles) {
        auto a = h.get();
        if (!a || a->IsDead() || a.get() == player || a->IsPlayerTeammate()) continue;
        if (a->GetPosition().GetDistance(at) > g_cfg.sense || !IsFoe(a.get())) continue;
        if (a->IsHostileToActor(player) || a->IsInCombat()) return true;
    }
    return false;
}

// ---- swing trails (user, 2026-11-29: "can you make it have like cyan sword swing trails when you enchanment is
// active") ----
// Skyrim draws no weapon trails, so the glow itself leaves them: while the blade glows and its tip moves faster than
// MasterSwordTrailSpeed, a deep copy of the glow shells ("MasterSwordGlow") is left where the blade was, every
// MasterSwordTrailSpacing units of tip travel (the poses between two frames filled in: positions lerped, rotations
// lerped and re-orthonormalised), each fading out over MasterSwordTrailLife seconds - a cyan smear along the swing.
// They hang on Link's model root while following (the hidden Skyrim body would hide them), else on the player's model.
struct Ghost {
    RE::NiPointer<RE::NiAVObject> node;
    RE::NiPointer<RE::NiNode> parent;
    long long born = 0;
    std::vector<std::pair<RE::BSLightingShaderProperty*, float>> mults;  // each shell and its own brightness
};
std::vector<Ghost> g_ghosts;
RE::NiTransform g_lastBlade;
bool g_haveLast = false;

RE::NiPoint3 TipOf(const RE::NiTransform& w) { return w * RE::NiPoint3{0.0f, 72.0f, 0.0f}; }  // blade +Y, tip ~76 u

RE::NiMatrix3 LerpRot(const RE::NiMatrix3& a, const RE::NiMatrix3& b, float t) {
    RE::NiPoint3 c[3];
    for (int k = 0; k < 3; ++k) {
        c[k] = {a.entry[0][k] + (b.entry[0][k] - a.entry[0][k]) * t, a.entry[1][k] + (b.entry[1][k] - a.entry[1][k]) * t,
                a.entry[2][k] + (b.entry[2][k] - a.entry[2][k]) * t};
    }
    c[0].Unitize();  // Gram-Schmidt on the columns
    c[1] = c[1] - c[0] * c[0].Dot(c[1]);
    c[1].Unitize();
    c[2] = c[0].Cross(c[1]);
    RE::NiMatrix3 m;
    for (int k = 0; k < 3; ++k) {
        m.entry[0][k] = c[k].x;
        m.entry[1][k] = c[k].y;
        m.entry[2][k] = c[k].z;
    }
    return m;
}

void ClearGhosts() {
    for (auto& g : g_ghosts) {
        if (g.parent && g.node) g.parent->DetachChild(g.node.get());
    }
    g_ghosts.clear();
}

void SpawnGhost(RE::NiAVObject* glow, RE::NiNode* parent, const RE::NiTransform& world, long long born) {
    if (g_ghosts.size() >= 64) return;
    RE::NiPointer<RE::NiObject> copy;
    glow->CreateDeepCopy(copy);
    auto* obj = copy ? netimmerse_cast<RE::NiAVObject*>(copy.get()) : nullptr;
    if (!obj) return;
    Ghost g;
    g.node.reset(obj);
    g.parent.reset(parent);
    g.born = born;
    obj->name = "MasterSwordTrail";
    obj->SetAppCulled(false);
    obj->local = parent->world.Invert() * world;
    if (auto* nn = obj->AsNode()) {
        for (auto& ch : nn->GetChildren()) {
            auto* geo = ch ? ch->AsGeometry() : nullptr;
            auto* lsp = geo ? netimmerse_cast<RE::BSLightingShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get())
                            : nullptr;
            if (!lsp) continue;
            ch->SetAppCulled(false);
            // the NIF's shells: "...Glow_core" 1.0, "...Glow_halo" 0.45 (export_relics_nifs.py GLOW_SHELLS)
            const bool halo = std::string_view(ch->name.c_str()).find("halo") != std::string_view::npos;
            g.mults.emplace_back(lsp, halo ? 0.45f : 1.0f);
            lsp->emissiveMult = 0.0f;  // TrailTick lights it this frame
        }
    }
    parent->AttachChild(obj, true);
    RE::NiUpdateData u{};
    obj->Update(u);
    g_ghosts.push_back(std::move(g));
}

void TrailTick(RE::PlayerCharacter* player, long long now, float dt) {
    // the blade now
    RE::NiAVObject* glow = nullptr;
    RE::NiNode* parent = nullptr;
    if (g_riderRight.node && g_link.root) {
        glow = g_riderRight.node->GetObjectByName("MasterSwordGlow");
        parent = g_link.root->AsNode();
    } else if (auto* root = player->Get3D(false)) {
        glow = root->GetObjectByName("MasterSwordGlow");
        parent = root->AsNode();
    }
    if (g_cfg.trails && glow && parent && g_glow >= 0.5f && dt > 0.0f) {
        const RE::NiTransform cur = glow->world;
        if (g_haveLast) {
            const float dist = TipOf(cur).GetDistance(TipOf(g_lastBlade));
            if (dist / dt > g_cfg.trailSpeed && dist < 400.0f) {  // (a jump - a teleport, a new copy - leaves none)
                const int n = std::clamp(static_cast<int>(std::ceil(dist / g_cfg.trailSpacing)), 1, 6);
                for (int k = 0; k < n; ++k) {  // from just after the last frame's pose up to this one's
                    const float t = static_cast<float>(k + 1) / static_cast<float>(n);
                    RE::NiTransform w;
                    w.translate = g_lastBlade.translate + (cur.translate - g_lastBlade.translate) * t;
                    w.rotate = LerpRot(g_lastBlade.rotate, cur.rotate, t);
                    w.scale = cur.scale;
                    SpawnGhost(glow, parent, w, now - static_cast<long long>((1.0f - t) * dt * 1e9f));
                }
            }
        }
        g_lastBlade = cur;
        g_haveLast = true;
    } else {
        g_haveLast = false;
    }
    // fade and retire
    for (std::size_t i = 0; i < g_ghosts.size();) {
        auto& g = g_ghosts[i];
        const float age = static_cast<float>(static_cast<double>(now - g.born) / 1e9);
        const float a = 1.0f - age / g_cfg.trailLife;
        if (a <= 0.0f || !g.parent || g.parent.get() != parent) {  // done, or Link's model / the mode changed
            if (g.parent && g.node) g.parent->DetachChild(g.node.get());
            g_ghosts.erase(g_ghosts.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        for (auto& [lsp, base] : g.mults) lsp->emissiveMult = base * g_cfg.bright * g_cfg.trailBright * a * a;
        ++i;
    }
}

void Tick(RE::PlayerCharacter* player, bool loaded) {
    static long long last = 0;
    const long long tickNs = NowNs();
    const float dt = last ? std::clamp(static_cast<float>(static_cast<double>(tickNs - last) / 1e9), 0.0f, 0.1f) : 0.0f;
    last = tickNs;
    if (!g_cfg.on || !player || !loaded) {
        if (!g_ghosts.empty()) ClearGhosts();
        g_haveLast = false;
        if (g_light.light) LightOff();
        return;
    }
    auto* right = player->GetEquippedObject(false);
    const bool sword = IsMasterSword(right);
    auto* state = player->AsActorState();
    const bool drawn = state && state->IsWeaponDrawn();
    static long long nextSense = 0;
    static bool foeNear = false;
    const long long now = NowNs();
    if (sword && drawn && now >= nextSense) {  // the actor scan four times a second
        nextSense = now + 250000000LL;
        const bool was = foeNear;
        foeNear = FoeNear(player);
        if (foeNear != was) spdlog::info("master sword: evil {} - the blade {}", foeNear ? "near" : "gone",
                                         foeNear ? "glows" : "dims");
    }
    const bool active = sword && drawn && foeNear;
    const float step = dt / g_cfg.fade;
    g_glow = std::clamp(g_glow + (active ? step : -step), 0.0f, 1.0f);
    // BotW's slow shimmer, and a flare on a bonus hit
    const float t = static_cast<float>(now % 4000000000LL) / 1e9f;
    float pulse = 0.85f + 0.15f * std::sin(t * 3.1f) + 0.05f * std::sin(t * 11.0f);
    const float since = static_cast<float>(static_cast<double>(now - g_flashNs.load()) / 1e9);
    if (since >= 0.0f && since < 0.4f) pulse += 1.5f * (1.0f - since / 0.4f);
    TrailTick(player, now, dt);  // before the glow's own early out: the last afterimages still fade
    LightTick(player, g_glow, pulse);  // the glow's light (out with it)
    static bool shown = false;
    if (g_glow <= 0.0f && !shown) return;
    shown = g_glow > 0.0f;
    ApplyGlow(g_riderRight.node.get(), g_glow, pulse);  // Link's copy while following
    ApplyGlow(player->Get3D(false), g_glow, pulse);
    ApplyGlow(player->Get3D(true), g_glow, pulse);
    if (!shown) g_baseMult.clear();  // dark again: copies made later read their own NIF value
}

}  // namespace mastersword
