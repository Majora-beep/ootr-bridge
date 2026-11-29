// Player hitbox the size of OoT's Link (user, 2026-11-29: "make skyrim player hitbox match child/adult link when follow
// mode is on"). While following, the player's Skyrim scale (refScale, the engine's own SetScale - what Papyrus
// SetScale uses) is set so the player is as tall as Link: adult 1.68 m, child 1.08 m (LinkHeightAdult/Child) times
// Scale. That one scale sizes the character controller capsule, the skeleton's hit shapes (arrows, spells), melee
// reach and the height enemies aim at. Link's model stays his own size (LinkModelFrame divides his root by the player's
// scale). Skyrim's own size comes back when follow stops, while seated / riding (furniture and saddle animations are
// made for it), and around every save, so a save never keeps the small player.
// Included in plugin.cpp after IsSkyrimSeated and g_linkChild.
namespace hitbox {

struct State {
    bool applied = false;     // the player's scale is ours now
    float baseRef = 1.0f;     // refScale (as a factor) from before: restored as it was
    float baseHeight = 0.0f;  // the player's height at refScale 1 (race / NPC height x bounds), Skyrim units
    float want = 1.0f;        // the refScale factor last set
    int checkIn = 0;          // frames until the capsule is logged again (it may follow the scale a frame late)
} g_state;

float RefFactor(RE::PlayerCharacter* p) {
    return static_cast<float>(p->GetReferenceRuntimeData().refScale) / 100.0f;
}

void LogController(RE::PlayerCharacter* p, const char* what) {
    auto* cc = p->GetCharController();
    spdlog::info("hitbox: {} - refScale {:.3f}, height {:.1f} u, capsule scale {:.3f}, capsule height {:.3f}", what,
                 RefFactor(p), p->RE::TESObjectREFR::GetHeight(), cc ? cc->scale : -1.0f, cc ? cc->actorHeight : -1.0f);
}

void SetPlayerScale(RE::PlayerCharacter* p, float s) {
    p->SetScale(s);
    if (auto* proc = p->GetActorRuntimeData().currentProcess) {
        proc->SetCachedHeight(0.0f);  // AI aims at the cached height: let it be measured again at the new size
    }
}

void Restore(RE::PlayerCharacter* p, const char* why) {
    if (!g_state.applied) return;
    g_state.applied = false;
    if (!p) return;
    SetPlayerScale(p, g_state.baseRef);
    g_state.checkIn = 60;
    LogController(p, fmt::format("Skyrim's size back ({})", why).c_str());
}

void Tick(RE::PlayerCharacter* p) {
    if (!p || !p->Get3D(false) || p->IsDead()) return;  // a dead body keeps whatever size it fell at
    if (g_state.checkIn > 0 && --g_state.checkIn == 0) LogController(p, "a second later");
    const bool on = g_settings.hitboxMatchLink && g_engaged && !IsSkyrimSeated(p);
    if (!on) {
        Restore(p, !g_engaged ? "follow off" : IsSkyrimSeated(p) ? "seated / riding" : "HitboxMatchLink=0");
        return;
    }
    if (!g_state.applied) {
        g_state.baseRef = RefFactor(p);
        if (g_state.baseRef < 0.01f) g_state.baseRef = 1.0f;
        g_state.baseHeight = p->RE::TESObjectREFR::GetHeight() / g_state.baseRef;
        if (!std::isfinite(g_state.baseHeight) || g_state.baseHeight < 20.0f || g_state.baseHeight > 2000.0f) {
            spdlog::warn("hitbox: odd player height {:.1f} u at refScale 1; taking 128", g_state.baseHeight);
            g_state.baseHeight = 128.0f;
        }
    }
    const float linkHeight = (g_linkChild ? g_settings.linkHeightChild : g_settings.linkHeightAdult) * g_settings.scale;
    const float want = std::clamp(linkHeight / g_state.baseHeight, 0.1f, 10.0f);
    if (g_state.applied && std::abs(want - g_state.want) < 0.002f) return;
    const bool first = !g_state.applied;
    g_state.applied = true;
    g_state.want = want;
    SetPlayerScale(p, want);
    g_state.checkIn = 60;
    LogController(p, fmt::format("{} Link, {:.1f} u tall (Skyrim's {:.1f} u at refScale 1{})", g_linkChild ? "child" : "adult",
                                 linkHeight, g_state.baseHeight, first ? fmt::format(", was {:.3f}", g_state.baseRef) : "")
                         .c_str());
}

}  // namespace hitbox
