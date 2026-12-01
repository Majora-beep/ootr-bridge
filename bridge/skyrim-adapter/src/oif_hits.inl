// Skyrim hits on world objects for OoT Link's swings, Din's Fire and bomb blasts, so Object Impact Framework's rules (and
// any other mod or script that reacts to an object being hit) see them (user, 2026-12-01: "can you use this mods to improve
// oot bridge", then "i would like you to get dins fire and bombs working with it").
// Included by plugin.cpp inside its anonymous namespace after smash.inl / great_spin.inl (needs g_settings, g_engaged,
// greatspin::SpinReach, ootsmash::DestData).
//
// Why nothing reached OIF before: OIF reacts to Skyrim's TESHitEvent (its HitSink), to projectile impacts (its arrow /
// missile / beam / flame hooks), explosions, grab / release, activation and destruction stage changes. While following,
// OoT's swings land through OoTSwordHit (actors only) and smash.inl's DamageObject (destructibles, no hit event), so a
// cheese wheel, a hay pile or a dead campfire never takes a hit. Din's Fire is Fire Storm's explosion plus AreaHit (actors),
// and bombs are the remake's blast plus AreaHit: no fire hit on objects either. Fire / Ice Arrows already work: the arrow
// launches a real Firebolt / Ice Spike where it lands, and OIF's missile hook sees that impact.
//
// What OIF's add-ons look for (their KID files give the keywords by editor ID, "*Fire" etc.):
//   Burn The Hay (firebth), Burn Those Books (firebearing), Flammable Alcohol (firebearingf), Fires Off (firebearingfo to
//   relight, waterbearingfo to put out), Cut Food (weapon types onehandsword... on a cheese wheel / bread loaf).
// So the hit's source is: for a swing, the weapon in Link's Skyrim hand (Iron Sword when he has none); for Din's Fire and
// bombs, Firebolt (every fire keyword above: "Firebolt" matches *Fire and is named in Burn Those Books' list).
// Burn The Hay wants 2-3 hits on a hay pile before it catches: fire hits come as a short burst (FireHitBurst, 0.12 s apart).
//
// Which objects: any loaded reference in reach that is not an actor, a door, a projectile / explosion / hazard, or a
// destructible thing smash.inl breaks (its script's OnHit would raise a second theft alarm and damage it again; OIF still
// sees those through the destruction stage change). A swing: SwordReach in front within SwordArc (SpinReach all round for
// a spin), at most 12. Din's Fire / a bomb: DinsFireRadius / BombRadius all round, at most 40.
// The bridge's own hit sinks only take actor targets (hit_fx.inl filtered for this), so these hits make no sparks or bars.
//
// Light Arrows are not fire (user, 2026-12-01: "light arrow shouldnt count as fire though"): they cast Dawnguard's Sunfire,
// whose name matches the add-ons' "*Fire", so KID gives it all four fire keywords. They are taken off Sunfire once the game
// is loaded (KID has distributed by then). Sunfire cast by hand loses them too - it is sun magic, not flame.
//
// INI [Drops]: OifHits=1 (0 = none of this), OifFireHits=1 (Din's Fire and bombs), FireHitBurst=3, LightArrowNotFire=1.
namespace oifhits {

using Clock = std::chrono::steady_clock;

struct Config {
    bool on = true, fire = true, lightNotFire = true;
    int burst = 3;
    bool loaded = false;
} g_cfg;

constexpr RE::FormID kFirebolt = 0x12FD0;   // Skyrim.esm Firebolt
constexpr RE::FormID kIronSword = 0x12EB7;  // Skyrim.esm IronSword: a swing with no Skyrim weapon in hand
constexpr RE::FormID kSunfireLocal = itemtools::kSunFireLocal;  // Dawnguard.esm DLC1SunFire: the Light Arrow's spell

void LoadSettings() {
    g_cfg.loaded = true;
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
            if (key == "OifHits") g_cfg.on = std::stoi(value) != 0;
            else if (key == "OifFireHits") g_cfg.fire = std::stoi(value) != 0;
            else if (key == "FireHitBurst") g_cfg.burst = std::clamp(std::stoi(value), 1, 5);
            else if (key == "LightArrowNotFire") g_cfg.lightNotFire = std::stoi(value) != 0;
        } catch (...) {
        }
    }
    spdlog::info("oif hits: OifHits={} OifFireHits={} FireHitBurst={} LightArrowNotFire={}; Object Impact Framework {}",
                 g_cfg.on, g_cfg.fire, g_cfg.burst, g_cfg.lightNotFire,
                 GetModuleHandleW(L"ObjectImpactFramework.dll") ? "loaded" : "not loaded");
}

// The OIF add-ons' fire keywords (KID's, by editor ID).
bool IsFireKeyword(const RE::BGSKeyword* k) {
    if (!k) return false;
    const std::string_view id = k->GetFormEditorID();
    return id == "firebth" || id == "firebearing" || id == "firebearingf" || id == "firebearingfo";
}

std::string FireKeywordsOf(const RE::BGSKeywordForm* kf) {
    std::string out;
    if (!kf) return out;
    for (auto* k : kf->GetKeywords()) {
        if (!IsFireKeyword(k)) continue;
        if (!out.empty()) out += ' ';
        out += k->GetFormEditorID();
    }
    return out.empty() ? "none" : out;
}

// Once a game is loaded: Sunfire's fire keywords off (Light Arrows), and what Firebolt carries, for the log.
void FixKeywordsOnce() {
    static bool done = false;
    if (done) return;
    done = true;
    auto* firebolt = RE::TESForm::LookupByID<RE::SpellItem>(kFirebolt);
    spdlog::info("oif hits: Firebolt (fire arrows, Din's Fire, bombs) carries the add-ons' fire keywords: {}",
                 FireKeywordsOf(firebolt));
    if (!g_cfg.lightNotFire) return;
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* sun = dh ? dh->LookupForm<RE::SpellItem>(kSunfireLocal, "Dawnguard.esm") : nullptr;
    if (!sun) {
        spdlog::info("oif hits: no Sunfire (Dawnguard) - nothing to take off");
        return;
    }
    std::vector<RE::BGSKeyword*> drop;
    for (auto* k : sun->GetKeywords())
        if (IsFireKeyword(k)) drop.push_back(k);
    if (!drop.empty()) sun->RemoveKeywords(drop);
    spdlog::info("oif hits: Light Arrows aren't fire: {} fire keyword(s) taken off {} ({:08X})", drop.size(), sun->GetName(),
                 sun->GetFormID());
}

// Skyrim's hit event on `ref` from Link, as the engine sends it for a melee or spell hit: OIF's HitSink, Papyrus OnHit.
void SendHit(RE::PlayerCharacter* player, RE::TESObjectREFR* ref, RE::FormID source) {
    auto* events = RE::ScriptEventSourceHolder::GetSingleton();
    if (!events || !ref) return;
    RE::TESHitEvent e(ref, player, source, 0, RE::TESHitEvent::Flag::kNone);
    events->SendEvent<RE::TESHitEvent>(&e);
}

bool Hittable(RE::PlayerCharacter* player, RE::TESObjectREFR* ref) {
    if (!ref || ref == player || ref->IsDisabled() || ref->IsDeleted() || !ref->Is3DLoaded()) return false;
    if (ref->As<RE::Actor>() || ref->As<RE::Projectile>()) return false;
    auto* base = ref->GetBaseObject();
    if (!base) return false;
    switch (base->GetFormType()) {
    case RE::FormType::NPC:
    case RE::FormType::Door:
    case RE::FormType::Explosion:
    case RE::FormType::Hazard:
    case RE::FormType::Projectile:
    case RE::FormType::Light:
        return false;
    default:
        break;
    }
    const auto* dest = ootsmash::DestData(base);
    return !(dest && dest->health > 0);  // smash.inl breaks those
}

// The references round `centre` within `reach`: all round, or in front of Link within SwordArc.
std::vector<RE::TESObjectREFR*> Gather(RE::PlayerCharacter* player, const RE::NiPoint3& centre, float reach, bool around,
                                       std::size_t cap, float below, float above) {
    std::vector<std::pair<float, RE::TESObjectREFR*>> found;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return {};
    const float cosFront = std::cos(0.5f * g_settings.swordArcDeg * ootmap::kPi / 180.0f);
    const float heading = player->GetAngleZ();
    const float fx = std::sin(heading), fy = std::cos(heading);
    const auto pp = player->GetPosition();
    const float fromLink = std::hypot(centre.x - pp.x, centre.y - pp.y);
    tes->ForEachReferenceInRange(player, fromLink + reach + 200.0f, [&](RE::TESObjectREFR* ref) {
        if (!Hittable(player, ref)) return RE::BSContainer::ForEachResult::kContinue;
        const auto ap = ref->GetPosition();
        const float dx = ap.x - centre.x, dy = ap.y - centre.y, dist = std::hypot(dx, dy), dz = ap.z - centre.z;
        if (dz < -below || dz > above) return RE::BSContainer::ForEachResult::kContinue;
        const auto bmin = ref->GetBoundMin(), bmax = ref->GetBoundMax();
        const float radius = std::clamp(0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y) * ref->GetScale(), 5.0f, 150.0f);
        if (dist - radius > reach) return RE::BSContainer::ForEachResult::kContinue;
        const float facing = dist > 1.0f ? (dx * fx + dy * fy) / dist : 1.0f;
        if (!around && dist > radius && facing < cosFront) return RE::BSContainer::ForEachResult::kContinue;
        found.push_back({dist, ref});
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<RE::TESObjectREFR*> out;
    for (auto& [d, r] : found) {
        if (out.size() >= cap) break;
        out.push_back(r);
    }
    return out;
}

// ---- queued work (main thread, Tick) ----
std::atomic<int> g_swing{-1};  // an OoT swing's kind (hitbox live), from plugin.cpp's hitSeq
struct FireHit {
    RE::NiPoint3 at;
    float radius;
    const char* what;
};
std::vector<FireHit> g_fireQueue;  // Din's Fire / bombs (item_tools.inl, main thread)
struct Pending {
    RE::ObjectRefHandle ref;
    Clock::time_point at;
};
std::vector<Pending> g_burst;  // the rest of a fire burst

void OnHitbox(std::uint8_t kind) { g_swing = kind; }
void QueueFire(const RE::NiPoint3& at, float radius, const char* what) {
    if (g_fireQueue.size() < 16) g_fireQueue.push_back({at, radius, what});
}

RE::FormID SwingSource(RE::PlayerCharacter* player) {
    auto* obj = player->GetEquippedObject(false);
    if (auto* w = obj ? obj->As<RE::TESObjectWEAP>() : nullptr; w && !w->IsBow() && !w->IsCrossbow() && !w->IsStaff())
        return w->GetFormID();
    return kIronSword;
}

void Swing(RE::PlayerCharacter* player, int kind) {
    const bool spin = kind == ootbridge::guest_action::kSpin;
    const auto refs = Gather(player, player->GetPosition(), spin ? greatspin::SpinReach() : g_settings.swordReach, spin, 12,
                             100.0f, 190.0f);
    if (refs.empty()) return;
    const RE::FormID src = SwingSource(player);
    for (auto* r : refs) SendHit(player, r, src);
    spdlog::info("oif hits: OoT swing (kind {}) hit {} object(s) with {:08X}", kind, refs.size(), src);
}

void Fire(RE::PlayerCharacter* player, const FireHit& f) {
    const auto refs = Gather(player, f.at, f.radius, true, 40, f.radius, f.radius);
    const auto now = Clock::now();
    for (auto* r : refs) {
        SendHit(player, r, kFirebolt);
        for (int i = 1; i < g_cfg.burst; ++i)
            if (g_burst.size() < 256) g_burst.push_back({r->CreateRefHandle(), now + std::chrono::milliseconds(120 * i)});
    }
    spdlog::info("oif hits: {} - fire hits on {} object(s) within {:.0f} u (x{})", f.what, refs.size(), f.radius, g_cfg.burst);
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!g_cfg.loaded) LoadSettings();
    const int swing = g_swing.exchange(-1);
    if (!player || !loaded) {
        g_fireQueue.clear();
        g_burst.clear();
        return;
    }
    FixKeywordsOnce();
    if (!g_cfg.on || !g_engaged || player->IsDead()) {
        g_fireQueue.clear();
        g_burst.clear();
        return;
    }
    if (swing >= 0) Swing(player, swing);
    if (g_cfg.fire)
        for (auto& f : g_fireQueue) Fire(player, f);
    g_fireQueue.clear();
    const auto now = Clock::now();
    for (std::size_t i = 0; i < g_burst.size();) {
        if (g_burst[i].at > now) {
            ++i;
            continue;
        }
        if (auto r = g_burst[i].ref.get(); r && Hittable(player, r.get())) SendHit(player, r.get(), kFirebolt);
        g_burst.erase(g_burst.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

}  // namespace oifhits
