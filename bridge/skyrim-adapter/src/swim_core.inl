// ---- Swimming: OoT Link swims in Skyrim's water ------------------------------------------------------------------
// Included by plugin.cpp after mantle_core.inl, before FollowTick.
//
// User, 2026-11-26: "link doesnt detect water in skyrim so he doesnt swim when hes supposed to". OoT Link walks a flat
// field, so OoT itself never swims: when a step takes Link into Skyrim water deeper than kSwimDepth, follow mode keeps
// the player on the water surface (not on the lake bed), moves him at kSwimSpeed of OoT's pace, and plays the remake's
// own Swim_Wait / Swim_Move clips on the model (swim_pose.inl). In those clips the actor's origin is the water surface
// (Root 1.38 m below it, head at the surface), so the player stands at the surface height and the clip's Root height is
// kept. Out of the water (shallower than kSwimLeave) he walks again. Diving and climbing out by the swim clips are not
// done; a bank too high to step onto is climbed by the ledge mantle as on land.
// Iron Boots (user, 2026-11-27: "iron boots should let me walk at the bottom of bodies of water"): no swimming -
// Link sinks at kSinkSpeed to the bottom and walks there (the steps follow the bed; a wall or a rise too steep stops
// him as on land). Off again under water, he floats up at kRiseSpeed and swims at the surface.
namespace itemtools {
int Boots();  // item_tools.inl: 0 his own, 1 Iron Boots, 2 Hover Boots
}

namespace uwcompat {
bool BreathesFreely(RE::PlayerCharacter* player);  // src/underwater_compat.inl: Underwater NG's Deep Lungs grace is on
}

namespace swim {

// adult Link; child Link x0.645 (SwimEnter/SwimLeave). 2026-11-28 (user: "while swimming if link gets too close to the
// ground he walks underwater"): was 80 / 62 for both ages - he stood up 0.89 m deep, child Link entirely under water
constexpr float kSwimDepth = 70.0f;   // Skyrim units (1.0 m): water this deep under Link makes him swim
constexpr float kSwimLeave = 50.0f;   // ...and shallower than this (0.71 m, waist) he stands again (hysteresis)
bool LinkIsChild();  // plugin.cpp (g_linkChild is defined after this file)
inline float SwimEnter() { return kSwimDepth * (LinkIsChild() ? 0.645f : 1.0f); }
inline float SwimLeave() { return kSwimLeave * (LinkIsChild() ? 0.645f : 1.0f); }
constexpr float kSwimSpeed = 0.45f;   // share of OoT's walking/running pace while swimming
constexpr float kBlendSeconds = 0.3f;

bool g_active = false;
bool g_bed = false;      // under the surface: on the bottom in the Iron Boots, or floating up after them
float g_surface = 0.0f;
constexpr float kSinkSpeed = 260.0f, kRiseSpeed = 220.0f;  // Skyrim units/s
// The swim dash (Y; 2026-11-29): a 0.5 s burst forward at kDashSpeed for kDashStamina stamina.
// The dive (A; 2026-11-29, "a dive function like in oot"): down to kDiveDepth under the surface (or the bed) at
// kDiveSpeed, a moment there, then up as after the Iron Boots. Under the surface his stamina drains (kAirDrain a second;
// "link being underwater should also drain stamina"), and with none left his health (kDrownDamage a second).
constexpr float kDashSpeed = 650.0f, kDashStamina = 15.0f, kDiveDepth = 220.0f, kDiveSpeed = 320.0f;
// The Zora Tunic (src/tunics.inl sets these every tick; 1 = no tunic): swimming pace x g_speedMult, dash cost x
// g_dashCostMult
float g_speedMult = 1.0f, g_dashCostMult = 1.0f;
// Underwater NG's Base swim speed (src/underwater_compat.inl reads its INI; 1 = without it): swimming pace x this too
float g_baseSpeedMult = 1.0f;
constexpr float kAirDrain = 10.0f, kDrownDamage = 4.0f, kHeadUnder = 70.0f;
std::atomic<bool> g_dashRequest{false}, g_diveRequest{false};
std::chrono::steady_clock::time_point g_dashUntil{}, g_diveHoldUntil{};
float g_diveZ = 0.0f;
void RequestDash() { g_dashRequest = true; }
void RequestDive() { g_diveRequest = true; }
float DashSpeed() { return std::chrono::steady_clock::now() < g_dashUntil ? kDashSpeed : 0.0f; }
constexpr float kBedRise = 45.0f;  // the most the bottom may rise in one step (more: a bank, CheckStep's)

bool Iron() { return itemtools::Boots() == 1; }  // (child Link: OoT never has them on)
float g_blend = 0.0f;   // swim clip weight on the model, 0..1
float g_tWait = 0.0f, g_tMove = 0.0f;
float g_moveMix = 0.0f;  // 0 treading water .. 1 swimming forward
Clock::time_point g_last{};

bool Active() { return g_active; }
void Reset() {  // follow mode stopped
    if (g_active) spdlog::info("swim: follow off; swimming ends");
    g_active = false;
    g_bed = false;
    g_blend = 0.0f;
}

// The water surface at (x, y), if Skyrim has water there (the cell's water or a placed water plane).
bool WaterAt(RE::PlayerCharacter* player, const RE::NiPoint3& at, float& surface) {
    auto* cell = player ? player->GetParentCell() : nullptr;
    if (!cell) return false;
    if (cell->IsInteriorCell() && !cell->cellFlags.any(RE::TESObjectCELL::Flag::kHasWater)) return false;
    float h = 0.0f;
    if (!cell->GetWaterHeight(at, h)) return false;
    if (!std::isfinite(h) || h < -1.0e6f || h > 1.0e7f) return false;
    surface = h;
    return true;
}

// The ground under (x, y) (actors ignored), cast from above both the surface and refZ (a ray that starts inside the
// ground misses it, so on a bank above the water it would see "deep water"); surface - 5000 when nothing is found.
float BottomZ(RE::PlayerCharacter* player, float x, float y, float surface, float refZ) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return surface - 5000.0f;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float top = std::max(surface, refZ) + 150.0f, bottom = surface - 5000.0f;
    const float f = CastIgnoringActors(world, filter, {x, y, top}, {x, y, bottom});
    return f <= 1.0f ? top + (bottom - top) * f : bottom;
}

// Solid ground near Link at (x, y), the way a follow step looks for it (from just above his level down): the 2026-11-26
// log had Link walking on ground at 10540 over a water level of 10500 while the long cast from higher up missed that
// ground and reported 500 u of water - he "swam" sunk into the bank, then dropped through it stepping out.
bool LandNear(RE::PlayerCharacter* player, const RE::NiPoint3& at, float surface, float depthNeeded) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float top = std::max(at.z, surface) + 65.0f, bottom = surface - depthNeeded;
    return CastIgnoringActors(world, filter, {at.x, at.y, top}, {at.x, at.y, bottom}) <= 1.0f;  // ground above that depth
}

float DepthAt(RE::PlayerCharacter* player, const RE::NiPoint3& at, float& surface) {
    if (!WaterAt(player, at, surface)) return 0.0f;
    if (surface < at.z - 400.0f) return 0.0f;  // water far below (a lake under a bridge)
    if (surface > at.z + 200.0f) return 0.0f;  // water far above (a cave under a lake, a cell's default level)
    if (LandNear(player, at, surface, g_active ? SwimLeave() : SwimEnter())) return 0.0f;  // walkable ground: not deep
    return std::max(0.0f, surface - BottomZ(player, at.x, at.y, surface, at.z));
}

// A follow step: true (and target.z on the surface) when it is a swimming step that hits no wall at the surface;
// false leaves it to CheckStep (land, a bank, a wall). Leaving the water, the step is checked from the bottom under
// Link, so the bank's rise is measured from there.
// Under the surface (g_bed): the water at (x, y) and the bottom there; false = no water here (walked out of it).
bool BedAt(RE::PlayerCharacter* player, const RE::NiPoint3& at, float& surface, float& bottom) {
    if (!WaterAt(player, at, surface) || surface < at.z - 5.0f || surface > at.z + 5000.0f) return false;
    bottom = BottomZ(player, at.x, at.y, surface, at.z);
    return surface - bottom > 30.0f;
}

bool StepUnderWater(RE::PlayerCharacter* player, RE::NiPoint3& from, RE::NiPoint3& target) {
    float surface = 0.0f, bottom = 0.0f;
    const RE::NiPoint3 probe{target.x, target.y, from.z};
    if (!BedAt(player, probe, surface, bottom)) {
        return false;  // out of the water: CheckStep
    }
    if (bottom > from.z + kBedRise) return false;  // a bank or a rock: CheckStep / the mantle
    auto* cell = player->GetParentCell();
    if (auto* world = cell ? cell->GetbhkWorld() : nullptr) {
        RE::CFilter filter;
        player->GetCollisionFilterInfo(filter);
        RE::NiPoint3 dir = target - from;
        dir.z = 0.0f;
        if (const float len = dir.Length(); len > 0.001f) {
            dir = dir * (1.0f / len);
            for (const float h : {50.0f, 100.0f}) {
                const RE::NiPoint3 a{from.x, from.y, from.z + h}, b{target.x + dir.x * 25.0f, target.y + dir.y * 25.0f, from.z + h};
                if (CastIgnoringActors(world, filter, a, b) <= 1.0f) return false;  // a wall under the water
            }
        }
    }
    // on the bed he follows it; still sinking (or floating up) he keeps his height and Tick moves him
    target.z = std::abs(from.z - bottom) < 20.0f || bottom > from.z ? bottom : from.z;
    return true;
}

bool StepInWater(RE::PlayerCharacter* player, RE::NiPoint3& from, RE::NiPoint3& target) {
    if (g_bed) return StepUnderWater(player, from, target);
    float surface = 0.0f;
    const RE::NiPoint3 probe{target.x, target.y, from.z};  // the target's z is not known yet: Link's own height
    const float depth = DepthAt(player, probe, surface);
    // the surface must be near Link (user, 2026-11-26: Link swam "above ground if ground was on top of water"): from
    // land he wades in (surface up to ~1.4 m above his feet), swimming he is on it
    const bool nearLink = surface - from.z > -60.0f && surface - from.z < 140.0f;
    const bool deep = nearLink && depth > (g_active ? SwimLeave() : SwimEnter());
    if (!deep) {
        return false;  // land (or a wade): CheckStep from Link's own height (the surface while swimming) finds the bank
    }
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (world) {
        RE::CFilter filter;
        player->GetCollisionFilterInfo(filter);
        RE::NiPoint3 dir = target - from;
        dir.z = 0.0f;
        const float len = dir.Length();
        if (len > 0.001f) {
            dir = dir * (1.0f / len);
            for (const float h : {10.0f, 60.0f}) {
                const RE::NiPoint3 a{from.x, from.y, surface + h}, b{target.x + dir.x * 25.0f, target.y + dir.y * 25.0f, surface + h};
                if (CastIgnoringActors(world, filter, a, b) <= 1.0f) return false;  // a bank or a wall at the surface
            }
        }
    }
    target.z = surface;
    return true;
}

// Once per follow tick: the Iron Boots sink Link to the bottom, without them he floats up to the surface.
void UnderWaterTick(RE::PlayerCharacter* player, RE::NiPoint3& at, float dt) {
    float surface = 0.0f, bottom = 0.0f;
    const bool iron = Iron();
    if (!g_bed) {
        // in deep water at the surface (swimming, or just wading in) with the Iron Boots on: down he goes
        if (!iron || !(g_active || (WaterAt(player, at, surface) && DepthAt(player, at, surface) > SwimEnter() &&
                                    std::abs(at.z - surface) < 60.0f))) {
            return;
        }
        if (!g_active) WaterAt(player, at, surface);
        g_bed = true;
        g_active = false;
        spdlog::info("swim: Iron Boots - sinking at ({:.0f}, {:.0f}, {:.0f})", at.x, at.y, at.z);
    }
    if (!BedAt(player, at, surface, bottom)) {
        g_bed = false;
        spdlog::info("swim: out of the water from under it at ({:.0f}, {:.0f}, {:.0f})", at.x, at.y, at.z);
        return;
    }
    // his head under: his breath is his stamina - unless he breathes water (the Zora Tunic, src/tunics.inl; an
    // Argonian, a potion or a spell of Waterbreathing; Underwater NG's Deep Lungs grace at a dive's start)
    if (surface - at.z > kHeadUnder &&
        player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kWaterBreathing) <= 0.0f &&
        !uwcompat::BreathesFreely(player)) {
        auto* av = player->AsActorValueOwner();
        if (av->GetActorValue(RE::ActorValue::kStamina) > 0.5f) {
            av->DamageActorValue(RE::ActorValue::kStamina, kAirDrain * dt);
        } else {
            av->DamageActorValue(RE::ActorValue::kHealth, kDrownDamage * dt);
            static std::chrono::steady_clock::time_point warned{};
            if (std::chrono::steady_clock::now() - warned > std::chrono::seconds(3)) {
                warned = std::chrono::steady_clock::now();
                spdlog::info("swim: out of breath under the water: health draining");
            }
        }
    }
    if (iron) {
        if (at.z > bottom + 0.5f) {
            at.z = std::max(bottom, at.z - kSinkSpeed * dt);
            if (at.z <= bottom + 0.5f) spdlog::info("swim: Iron Boots - on the bottom, {:.0f} under the surface", surface - bottom);
        } else {
            at.z = bottom;  // the bed under his feet
        }
    } else if (std::chrono::steady_clock::now() < g_diveHoldUntil) {
        at.z = std::max(g_diveZ, at.z - kDiveSpeed * dt);  // diving
    } else {
        at.z = std::min(surface, at.z + kRiseSpeed * dt);
        if (at.z >= surface - 1.0f) {
            g_bed = false;  // at the surface: Tick decides swimming from here
            spdlog::info("swim: floated up to the surface");
        }
    }
}

// Once per follow tick, after the step: swimming or not where the player now is; the clips' timing.
void Tick(RE::PlayerCharacter* player, RE::NiPoint3& at, float linkSpeed, bool following) {
    const auto now = Clock::now();
    const float dt = g_last.time_since_epoch().count() == 0
                         ? 0.0f
                         : std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.1f);
    g_last = now;
    bool want = false;
    if (g_dashRequest.exchange(false) && following && player && g_active && now >= g_dashUntil) {
        auto* av = player->AsActorValueOwner();
        const float cost = kDashStamina * g_dashCostMult;
        if (av->GetActorValue(RE::ActorValue::kStamina) >= cost) {
            av->DamageActorValue(RE::ActorValue::kStamina, cost);
            g_dashUntil = now + std::chrono::milliseconds(500);
            spdlog::info("swim: dash (-{:.0f} stamina)", cost);
        } else {
            spdlog::info("swim: dash refused (not enough stamina)");
        }
    }
    if (g_diveRequest.exchange(false) && following && player && g_active && !Iron()) {
        float surface = 0.0f, bottom = 0.0f;
        if (BedAt(player, at, surface, bottom)) {
            g_diveZ = std::max(bottom + 10.0f, surface - kDiveDepth);
            g_diveHoldUntil = now + std::chrono::milliseconds(1800);
            g_bed = true;
            g_active = false;
            spdlog::info("swim: dive to {:.0f} under the surface", surface - g_diveZ);
        }
    }
    if (following && player) UnderWaterTick(player, at, dt);
    if (following && player && !g_bed) {
        float surface = 0.0f;
        const float depth = DepthAt(player, at, surface);
        want = depth > (g_active ? SwimLeave() : SwimEnter()) && std::abs(at.z - surface) < 60.0f;
        if (want) g_surface = surface;
    }
    if (want != g_active) {
        g_active = want;
        spdlog::info("swim: {} at ({:.0f}, {:.0f}, {:.0f}){}", want ? "swimming" : "out of the water", at.x, at.y, at.z,
                     want ? std::format(", surface {:.0f}", g_surface) : std::string());
        if (want) {
            g_tWait = g_tMove = 0.0f;
            itemtools::PutHammerAway("swimming");
        }
    }
    // under the surface without the Iron Boots (diving, or floating up) he swims too (2026-11-29: "can you fix link
    // standing when under the surface"); in the Iron Boots he walks on the bottom, as in OoT
    const bool underSwim = g_bed && !Iron();
    g_blend = std::clamp(g_blend + ((g_active || underSwim) ? dt : -dt) / kBlendSeconds, 0.0f, 1.0f);
    // OoT's pace (m/s, its own walking field) -> treading water or swimming, and the stroke speed
    // (diving down: the stroke)
    const float mixWant = now < g_diveHoldUntil && g_bed ? 1.0f : std::clamp((linkSpeed - 0.4f) / 1.2f, 0.0f, 1.0f);
    g_moveMix += (mixWant - g_moveMix) * std::min(1.0f, dt * 6.0f);
    g_tWait += dt;
    g_tMove += dt * std::clamp(0.6f + linkSpeed * kSwimSpeed * g_speedMult / 1.8f, 0.6f, 1.6f) * (now < g_dashUntil ? 2.0f : 1.0f);  // Swim_Move covers 1.8 m a stroke
}

}  // namespace swim
