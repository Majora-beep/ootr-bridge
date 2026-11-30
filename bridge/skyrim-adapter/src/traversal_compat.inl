// ---- EVG Animated Traversal, Animation Motion Revolution, StepUpOnto, NPC Pathing NG, Community Shaders with follow ---
// User, 2026-11-29: "more mods added do the same thing" (make them compatible with follow mode, take what helps).
// Included by plugin.cpp before FindInFront (needs only CommonLib).
//
// What they are (read from their DLL strings, INIs, OAR configs, ESL records and scripts):
//  - EVG Animated Traversal (EVGAnimatedTraversal.esl): ~400 placed markers. A scripted selector activator (ACTI with
//    no model, names "Up", "Over", "Through", "Down", "Ladder", "Under", "Catch"; EVGActivateAnim) puts the player in
//    a furniture marker (FURN "Ledge", "Vault", "Squeeze", "Climb Up"...) whose lever-pull idle OAR replaces with a
//    traversal clip carrying its own root motion (Animation Motion Revolution's animmotion annotations); the player
//    leaves the furniture at the far side. While following:
//      * follow's A (ActivateInFront) skipped it: model-less activators count as "nothing drawn" (the 2026-11-27 fix
//        for invisible helpers) and the line-of-sight ray to its middle hits the ledge it sits on. EVG's selectors are
//        exempt from both, so A offers "Up" / "Over" / ... as Skyrim's own crosshair would.
//      * in furniture, follow pauses (seated) and Link's model copies Skyrim's skeleton - the traversal plays on him.
//        But Link moving in OoT then asked Skyrim's character to get up after 0.35 m (the seated walk-off), which
//        would cut a traversal off half way; not in EVG furniture (it ends by itself). The pelvis is lowered for
//        Link's legs as when standing (EVG's clips stand, climb and hang; "seated" kept it at Skyrim's height).
//      * follow resumes where the traversal left the player (the stand-up re-anchor, unchanged).
//  - AnimationMotionRevolution.dll: drives the character's motion from clips' animmotion / animrotation annotations
//    (hkbClipGenerator hook). While following the player's position is follow's (set every frame), so it only moves
//    the player in furniture (EVG) or off follow. Nothing to change.
//  - StepUpOntoSKSE.dll (also shipped, a different build, inside NPC Pathing NG - MO2 uses the higher one): pushes the
//    character controller up small risers (fMaxStepHeight 45, fMaxSlopeAngle 60). While following, follow's own step
//    check does that (MaxStepUp 45; its knee/chest rays 30 units ahead already refuse ground rising over ~60 degrees),
//    and SetPosition each frame overrides any push. Nothing to change.
//  - NPCPathingNG.dll: NPC-only (stuck NPCs, leaps, SkyParkour / EVG routes, followers replaying the player's EVG
//    moves). Nothing shared with the player.
//  - Community Shaders: the bridge's HUD, hearts, dialogue and menus draw in its own Present hook onto the back buffer.
//    Its HDR output (an R10G10B10A2 or float back buffer) would show them off-colour: warned once in the log with the
//    format (hearts_hud.inl). Frame generation (Upscaling) may ghost them. Nothing else touches the bridge.

namespace evgtraversal {

constexpr std::string_view kPlugin = "EVGAnimatedTraversal.esl";
bool g_loaded = false;

inline bool FromEvg(const RE::TESForm* f) {
    if (!g_loaded || !f) return false;
    const auto* file = f->GetFile(0);
    return file && file->GetFilename() == kPlugin;
}

// One of EVG's selectors (the activator that starts a traversal).
inline bool IsSelector(const RE::TESObjectREFR* ref) {
    const auto* base = ref ? ref->GetBaseObject() : nullptr;
    return base && base->GetFormType() == RE::FormType::Activator && FromEvg(base);
}

// The player is in one of EVG's traversal furniture markers.
inline bool InTraversal(RE::PlayerCharacter* player) {
    if (!g_loaded || !player) return false;
    const auto ref = player->GetOccupiedFurniture().get();
    return ref && FromEvg(ref->GetBaseObject());
}

}  // namespace evgtraversal

namespace traversalcompat {

void OnDataLoaded() {
    auto* data = RE::TESDataHandler::GetSingleton();
    evgtraversal::g_loaded = data && data->LookupModByName(evgtraversal::kPlugin);
    if (evgtraversal::g_loaded) {
        spdlog::info("evg traversal: loaded - A uses its markers while following; the traversal plays on Link and "
                     "follow resumes where it ends (Link walking in OoT doesn't cut it off)");
    }
    auto has = [](const wchar_t* dll) { return ::GetModuleHandleW(dll) != nullptr; };
    if (has(L"AnimationMotionRevolution.dll"))
        spdlog::info("animation motion revolution: loaded (clip root motion; follow sets the player's position itself)");
    if (has(L"StepUpOntoSKSE.dll"))
        spdlog::info("stepuponto: loaded (controller step-ups; while following, follow's own step check, MaxStepUp {:.0f})",
                     g_settings.maxStepUp);
    if (has(L"NPCPathingNG.dll")) spdlog::info("npc pathing ng: loaded (NPC-only)");
    if (has(L"CommunityShaders.dll"))
        spdlog::info("community shaders: loaded - the OoT HUD draws over its output; HDR output may tint it (see the "
                     "hearts back buffer format line)");
}

}  // namespace traversalcompat
