// ---- OoT's red damage flash on Link --------------------------------------------------------------------------------
// User, 2026-12-01: "can you add an optional feature where link flashes red like in oot when he gets hit, it should be
// toggleable from the custom menu". Included by plugin.cpp before hit_react.inl (which triggers it), inside the
// anonymous namespace (needs g_link, g_engaged).
//
// OoT: Link's model turns red the moment he is hurt and the red is gone again almost at once.
// Here: every lit shape of Link's model (body, tunic, the gear on him) is switched to self-lit red, full
// DamageFlashStrength at the hit, fading to nothing over DamageFlashTime s (0.3 s by default) - one flash, no pulsing
// (user, 2026-12-01: "the red glow should last much shorter than that like it does in oot", "no clue why you made
// pulsing effect"; the first version pulsed for 1 s).
// Shapes that already light themselves (the Master Sword's glow shells, a charged Mirror Shield) are left alone. Each
// shape's own emissive colour / multiplier and its Own_Emit flag go back when the flash ends.
// Started by any hit reaction (hitreact::Start: Skyrim's hits, OoT enemies' attacks, falls, knockdowns) and by any hit
// that took health even when no reaction plays (a blocked hit flashes nothing).
// INI [HitReacts]: DamageFlash=1 (also on the item menu's Settings tab), DamageFlashTime, DamageFlashStrength.

namespace damageflash {

struct Cfg {
    bool on = true;
    float secs = 0.3f;     // s: the flash fades out over this
    float bright = 0.85f;  // the emissive multiplier at the hit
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
            if (key == "DamageFlash") g_cfg.on = std::stoi(value) != 0;
            if (key == "DamageFlashTime") g_cfg.secs = std::clamp(std::stof(value), 0.05f, 5.0f);
            if (key == "DamageFlashStrength") g_cfg.bright = std::clamp(std::stof(value), 0.0f, 3.0f);
        } catch (...) {
        }
    }
    spdlog::info("damage flash: DamageFlash={} ({:.1f} s, strength {:.2f})", g_cfg.on, g_cfg.secs, g_cfg.bright);
}

struct Saved {
    RE::NiPointer<RE::BSLightingShaderProperty> lsp;  // held: a model swapped mid-flash can't free it under us
    RE::NiColor colour;
    float mult = 0.0f;
};
std::vector<Saved> g_saved;
std::unordered_set<RE::BSLightingShaderProperty*> g_seen;    // looked at this flash (tinted or left alone)
std::unordered_set<RE::BSLightingShaderProperty*> g_tinted;  // ...and of those, tinted
float g_left = 0.0f;   // s of flash left
float g_total = 0.0f;  // ...of this long

void Trigger() {
    if (!g_cfg.on || !g_engaged) return;
    g_left = g_total = g_cfg.secs;
}

void Restore() {
    using F = RE::BSShaderProperty::EShaderPropertyFlag8;
    for (auto& s : g_saved) {
        if (!s.lsp || !s.lsp->emissiveColor) continue;
        *s.lsp->emissiveColor = s.colour;
        s.lsp->emissiveMult = s.mult;
        s.lsp->SetFlags(F::kOwnEmit, false);  // only shapes without it were tinted
    }
    g_saved.clear();
    g_seen.clear();
    g_tinted.clear();
}

void Tint(RE::NiAVObject* o, float mult) {
    if (!o) return;
    if (auto* geo = o->AsGeometry()) {
        auto* lsp = netimmerse_cast<RE::BSLightingShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get());
        if (lsp && lsp->emissiveColor) {
            if (g_seen.insert(lsp).second) {
                if (lsp->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kOwnEmit)) return;  // its own glow
                g_saved.push_back({RE::NiPointer<RE::BSLightingShaderProperty>(lsp), *lsp->emissiveColor, lsp->emissiveMult});
                lsp->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kOwnEmit, true);
                g_tinted.insert(lsp);
            } else if (!g_tinted.contains(lsp)) {
                return;  // left alone when first seen
            }
            lsp->emissiveColor->red = 1.0f;
            lsp->emissiveColor->green = 0.0f;
            lsp->emissiveColor->blue = 0.0f;
            lsp->emissiveMult = mult;
        }
    }
    if (auto* nn = o->AsNode()) {
        for (auto& ch : nn->GetChildren()) Tint(ch.get(), mult);
    }
}

// Every frame from PlayerUpdateHook (game time: stops under menus).
void Frame(float dt) {
    if (g_left <= 0.0f && g_saved.empty()) return;
    dt = std::clamp(dt, 0.0f, 0.1f);
    if (!g_cfg.on || !g_engaged || !g_link.root || g_left <= 0.0f) {
        g_left = 0.0f;
        Restore();
        return;
    }
    // full red at the hit, easing out to nothing (quick at first, so it reads as a flash)
    const float u = g_total > 0.0f ? std::clamp(g_left / g_total, 0.0f, 1.0f) : 0.0f;
    Tint(g_link.root.get(), g_cfg.bright * u * u);
    g_left -= dt;
    if (g_left <= 0.0f) {
        g_left = 0.0f;
        Restore();
    }
}

}  // namespace damageflash
