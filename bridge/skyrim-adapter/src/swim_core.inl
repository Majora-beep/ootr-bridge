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
namespace swim {

constexpr float kSwimDepth = 80.0f;   // Skyrim units (about 1.15 m): water this deep under Link makes him swim
constexpr float kSwimLeave = 62.0f;   // ...and shallower than this he stands again (hysteresis)
constexpr float kSwimSpeed = 0.45f;   // share of OoT's walking/running pace while swimming
constexpr float kBlendSeconds = 0.3f;

bool g_active = false;
float g_surface = 0.0f;
float g_blend = 0.0f;   // swim clip weight on the model, 0..1
float g_tWait = 0.0f, g_tMove = 0.0f;
float g_moveMix = 0.0f;  // 0 treading water .. 1 swimming forward
Clock::time_point g_last{};

bool Active() { return g_active; }
void Reset() {  // follow mode stopped
    if (g_active) spdlog::info("swim: follow off; swimming ends");
    g_active = false;
    g_blend = 0.0f;
}

// The water surface at (x, y), if Skyrim has water there (the cell's water or a placed water plane).
bool WaterAt(RE::PlayerCharacter* player, const RE::NiPoint3& at, float& surface) {
    auto* cell = player ? player->GetParentCell() : nullptr;
    if (!cell) return false;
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

float DepthAt(RE::PlayerCharacter* player, const RE::NiPoint3& at, float& surface) {
    if (!WaterAt(player, at, surface)) return 0.0f;
    if (surface < at.z - 400.0f) return 0.0f;  // water far below (a lake under a bridge)
    return std::max(0.0f, surface - BottomZ(player, at.x, at.y, surface, at.z));
}

// A follow step: true (and target.z on the surface) when it is a swimming step that hits no wall at the surface;
// false leaves it to CheckStep (land, a bank, a wall). Leaving the water, the step is checked from the bottom under
// Link, so the bank's rise is measured from there.
bool StepInWater(RE::PlayerCharacter* player, RE::NiPoint3& from, RE::NiPoint3& target) {
    float surface = 0.0f;
    const RE::NiPoint3 probe{target.x, target.y, from.z};  // the target's z is not known yet: Link's own height
    const float depth = DepthAt(player, probe, surface);
    const bool deep = depth > (g_active ? kSwimLeave : kSwimDepth);
    if (!deep) {
        if (g_active) from.z = BottomZ(player, from.x, from.y, g_surface, from.z);  // stepping out: from the bottom
        return false;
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

// Once per follow tick, after the step: swimming or not where the player now is; the clips' timing.
void Tick(RE::PlayerCharacter* player, const RE::NiPoint3& at, float linkSpeed, bool following) {
    const auto now = Clock::now();
    const float dt = g_last.time_since_epoch().count() == 0
                         ? 0.0f
                         : std::clamp(std::chrono::duration<float>(now - g_last).count(), 0.0f, 0.1f);
    g_last = now;
    bool want = false;
    if (following && player) {
        float surface = 0.0f;
        const float depth = DepthAt(player, at, surface);
        want = depth > (g_active ? kSwimLeave : kSwimDepth) && std::abs(at.z - surface) < 60.0f;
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
    g_blend = std::clamp(g_blend + (g_active ? dt : -dt) / kBlendSeconds, 0.0f, 1.0f);
    // OoT's pace (m/s, its own walking field) -> treading water or swimming, and the stroke speed
    const float mixWant = std::clamp((linkSpeed - 0.4f) / 1.2f, 0.0f, 1.0f);
    g_moveMix += (mixWant - g_moveMix) * std::min(1.0f, dt * 6.0f);
    g_tWait += dt;
    g_tMove += dt * std::clamp(0.6f + linkSpeed * kSwimSpeed / 1.8f, 0.6f, 1.6f);  // Swim_Move covers 1.8 m a stroke
}

}  // namespace swim
