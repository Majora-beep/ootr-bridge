// OoT Link's swings break Skyrim's destructible things (user, 2026-11-29: "can you make it so object like the barrel can
// be destroyed with destructible skyrim, stuff like barrels and pots should be able to be destroyed also apply our custom
// loot tables to them if they dont have anything inside them to drop already"). Included by plugin.cpp inside its
// anonymous namespace after grass_cut.inl (needs ootdrops::, greatspin::, g_settings, g_engaged).
//
// Why they didn't break: while following, OoT's swings land through OoTSwordHit, which hits actors only (the engine's
// melee hit, actor to actor). Skyrim's own swing - the one whose weapon touches a barrel and makes Destructible Skyrim
// break it - is no longer made, so pots, barrels, urns, chairs... never took a hit.
//
// When: OoT's attack hitbox goes live (GuestState::hitSeq, with grass cutting): sword slashes, stabs, jump and spin
// attacks, and the tools' swings (Deku Stick, Megaton Hammer). Where: the blade's reach as OoTSwordHit has it
// (SwordReach in front within SwordArc, the spin's reach all around).
// What: any reference in reach whose base has destruction data (DEST: Destructible Skyrim's ACTI / CONT / FURN / MSTT,
// vanilla destructibles, any mod's) - never actors or doors (user, 2026-11-29: "i dont want the ability to break doors
// to be included"; Destructible Skyrim makes farmhouse doors breakable). One hit breaks it, as in OoT (and as
// in Destructible Skyrim itself, whose DSObjectMaxHealth is 1: its first hit leaves 1% and any hit then breaks it):
// TESObjectREFR::DamageObject(its DEST health, true), exactly what Papyrus' ObjectReference.DamageObject does on the
// main thread (SkyrimSE 1.7: the native's task calls vtable 0x42 with (damage, true)). The engine then runs the break -
// stage change, Destructible Skyrim's explosion, debris and script (a container's contents spilt on the ground, the
// object reset after a day).
// Then: ootdrops' destruction sink sees the break and rolls its table (pot, barrel, furniture...) - unless the thing was
// a container with something in it: its own contents drop instead (Destructible Skyrim spills them).
// Owned things: Destructible Skyrim's script calls the guards only for a hit it saw (OnHit, which this doesn't send),
// so its theft alarm is raised here instead, the way it does it - a garnet's theft from the owner, only when its
// ObjectDamageWarnGuards global is 1, only if someone sees it.

namespace ootsmash {

struct Config {
    bool on = true;
    bool loaded = false;
} g_cfg;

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
            if (key == "Smash") g_cfg.on = std::stoi(value) != 0;
        } catch (...) {
        }
    }
    spdlog::info("smash: Smash={}", g_cfg.on);
}

std::atomic<int> g_pending{-1};  // a swing's kind waiting for Tick (hitbox live)

// OoT's attack hitbox went live (plugin.cpp, hitSeq): break what it reaches on the next Tick.
void OnHitbox(std::uint8_t kind) { g_pending = kind; }

const RE::DestructibleObjectData* DestData(RE::TESBoundObject* base) {
    auto* d = base ? base->As<RE::BGSDestructibleObjectForm>() : nullptr;
    return d && d->data && d->data->numStages > 0 ? d->data : nullptr;
}

// Destructible Skyrim's crime, as its scripts raise it: the owner (the reference's own, not the cell's) loses a garnet.
void CrimeAlarm(RE::PlayerCharacter* player, RE::TESObjectREFR* ref) {
    auto* xo = ref->extraList.GetByType<RE::ExtraOwnership>();
    RE::TESForm* owner = xo ? xo->owner : nullptr;
    if (!owner || owner == player->GetActorBase()) return;
    if (auto* f = owner->As<RE::TESFaction>(); f && player->IsInFaction(f)) return;
    static auto* warn = RE::TESForm::LookupByEditorID<RE::TESGlobal>("ObjectDamageWarnGuards");
    if (warn && warn->value < 1.0f) return;
    auto* garnet = RE::TESForm::LookupByID<RE::TESBoundObject>(0x63B45);  // GemGarnet (the scripts' StealTrigger)
    if (!garnet) return;
    player->StealAlarm(ref, garnet, 1, std::max(1, garnet->GetGoldValue()), owner, false);
    spdlog::info("smash: {:08X} is owned ({:08X}): theft alarm raised (seen: a bounty)", ref->GetFormID(), owner->GetFormID());
}

// Breaks round `centre`: within `reachIn`, in front of Link (SwordArc) or, `around`, all round. kind: OoT's attack kind
// (0-4) or kBlastKind, a bomb's blast (2026-12-01, user: "bomb explosions should cut any grass and destroy any objects
// that are breakable within its explosion radius" - item_tools.inl Explode queues it, Tick runs it).
constexpr int kBlastKind = 5, kBoomerangKind = 6;   // the boomerang: its flight (2026-12-01, "apply both fixes to the boomerang")
void Sweep(RE::PlayerCharacter* player, int kind, const RE::NiPoint3& centre, float reachIn, bool around);

void Swing(RE::PlayerCharacter* player, int kind) {
    const bool spin = kind == ootbridge::guest_action::kSpin;
    Sweep(player, kind, player->GetPosition(), spin ? greatspin::SpinReach() : g_settings.swordReach, spin);
}

struct QueuedSweep {
    RE::NiPoint3 at;
    float radius;
    int kind;
};
std::vector<QueuedSweep> g_blastQueue;  // blasts (and the boomerang's path) to break round on the next Tick (main thread)
void QueueBlast(const RE::NiPoint3& at, float radius, int kind) {
    if (g_blastQueue.size() < 16) g_blastQueue.push_back({at, radius, kind});
}

void Sweep(RE::PlayerCharacter* player, int kind, const RE::NiPoint3& centre, float reachIn, bool around) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    const bool spin = around;
    const float reach = reachIn;
    const float cosFront = std::cos(0.5f * g_settings.swordArcDeg * ootmap::kPi / 180.0f);
    const auto pp = centre;
    const float fromLink = std::hypot(pp.x - player->GetPosition().x, pp.y - player->GetPosition().y);
    const float heading = player->GetAngleZ();
    const float fx = std::sin(heading), fy = std::cos(heading);
    // broken lately (its debris may linger): once. Hit again later, a broken one is at its last stage already - the
    // engine changes nothing (no event, no drop)
    static std::unordered_map<RE::FormID, Clock::time_point> recent;
    const auto now = Clock::now();
    std::erase_if(recent, [&](const auto& e) { return now - e.second > std::chrono::seconds(10); });

    struct Hit {
        RE::TESObjectREFR* ref;
        const RE::DestructibleObjectData* dest;
        float dist;
    };
    std::vector<Hit> hits;
    const std::size_t maxHits = kind == kBlastKind ? 24 : 8;
    tes->ForEachReferenceInRange(player, fromLink + reach + 200.0f, [&](RE::TESObjectREFR* ref) {
        if (!ref || ref == player || hits.size() >= maxHits || ref->IsDisabled() || ref->IsDeleted() || !ref->Is3DLoaded())
            return RE::BSContainer::ForEachResult::kContinue;
        if (recent.contains(ref->GetFormID())) return RE::BSContainer::ForEachResult::kContinue;
        auto* base = ref->GetBaseObject();
        if (!base || base->Is(RE::FormType::NPC) || ref->As<RE::Actor>()) return RE::BSContainer::ForEachResult::kContinue;
        if (base->Is(RE::FormType::Door)) return RE::BSContainer::ForEachResult::kContinue;  // doors never break
        const auto* dest = DestData(base);
        if (!dest || dest->health == 0) return RE::BSContainer::ForEachResult::kContinue;
        const auto ap = ref->GetPosition();
        const float dx = ap.x - pp.x, dy = ap.y - pp.y, dist = std::hypot(dx, dy);
        const float dz = ap.z - pp.z;
        if (dz < -150.0f || dz > 150.0f) return RE::BSContainer::ForEachResult::kContinue;
        const auto bmin = ref->GetBoundMin(), bmax = ref->GetBoundMax();
        const float radius = std::clamp(0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y) * ref->GetScale(), 10.0f, 120.0f);
        if (dist - radius > reach) return RE::BSContainer::ForEachResult::kContinue;
        const float facing = dist > 1.0f ? (dx * fx + dy * fy) / dist : 1.0f;
        if (!spin && dist > radius && facing < cosFront) return RE::BSContainer::ForEachResult::kContinue;
        hits.push_back({ref, dest, dist});
        return RE::BSContainer::ForEachResult::kContinue;
    });

    static constexpr const char* kKinds[] = {"attack", "slash", "stab", "spin attack", "jump attack", "bomb blast", "boomerang"};
    for (auto& h : hits) {
        auto* ref = h.ref;
        auto* base = ref->GetBaseObject();
        const char* model = "";
        if (auto* m = base ? base->As<RE::TESModel>() : nullptr; m && m->GetModel()) model = m->GetModel();
        recent[ref->GetFormID()] = now;
        CrimeAlarm(player, ref);
        // the whole DEST health (and a little): from any damage it was at, the last stage - broken
        ref->DamageObject(static_cast<float>(h.dest->health) + 1.0f, true);
        spdlog::info("smash: OoT {} breaks {:08X} ({} {:08X}, {}, {:.0f} u)", kKinds[kind >= 0 && kind < 7 ? kind : 0],
                     ref->GetFormID(), RE::FormTypeToString(base->GetFormType()), base->GetFormID(), model, h.dist);
    }
}

// Main thread, every frame (before ootdrops::Tick sees the breaks).
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!g_cfg.loaded) LoadSettings();
    const int pending = g_pending.exchange(-1);
    if (!g_cfg.on || !player || !loaded || !g_engaged || player->IsDead()) {
        g_blastQueue.clear();
        return;
    }
    if (pending >= 0) Swing(player, pending);
    for (auto& q : g_blastQueue) Sweep(player, q.kind, q.at, q.radius, true);
    g_blastQueue.clear();
}

}  // namespace ootsmash
