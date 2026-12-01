// ---- Compatibility with the 2026-11-29 18:43 batch of Skyrim mods (user: "ive added even more new skyrim mods, can you
// do the same thing the other chats are doing for mod comptability and potential bridge improvements") -------------
// Included by plugin.cpp inside its anonymous namespace, right after g_settings (SkyrimMenuWantsPad and LoadSettings
// use it). Read from each mod's DLL exports / strings, INIs and docs (no game run yet):
//
//  - SKSE Menu Framework 3.23 (ImGui menus; Stealth Fixes, Dynamic Combat Collision, Detailed MiniMap and Variadic
//    Collision Dynamics put their settings there). Opens with F1 or a double press of LB and freezes the game, but
//    while following OoT owns the pad: its window could not be driven and Link kept moving under it. It exports
//    IsAnyBlockingWindowOpened (no arguments, returns bool: checked in its code), so SkyrimMenuWantsPad treats its
//    window like Skyrim's own menus: Skyrim takes the controller, OoT's input is held, B closes it. SmfMenuTakesPad=0
//    turns that off.
//  - Detailed MiniMap 2.8: its gamepad binds are D-pad DOWN held + Y (minimap) / X (beam) / A (local map) / RT, LT
//    (zoom). Skyrim swallows them, but OoT reads the pad itself: D-pad down is OoT's boots (oot_hud.inl), Y / X / A /
//    RT / LT are Link's items, sword and action. So each use put the boots on or off and swung or used an item.
//    With MiniMapPadCombos=0 (default) the bridge sets every ...KeyPad whose modifier is still D-pad down (267) to 0
//    in DetailedMiniMap_User.ini (the file its own menu saves to); the keyboard keys (N, B, L, Shift+wheel) stay.
//    It sat in the top right (Anchor=1), over the remake's item / action buttons. The first fix (move it unless
//    _User.ini already had an Anchor) never fired: Detailed MiniMap's menu writes every key into _User.ini, Anchor=1
//    included. Since 2026-11-29 (user: "the minimap mod i have is in the wrong location, can you place it where it
//    would be on the screen in oot, could you also work on making the minimap more oot like") MiniMapOoTLook=1 writes
//    the remake's minimap into _User.ini ONCE (DetailedMiniMap_OoTBridge.txt next to it records that, so later menu
//    changes stay): the spot and size from the remake's MapMenu_00 layout (P_MiniMapFrame_00 at +1536, -690 on the
//    3840x2160 canvas, 552 square around the 530 map: at 1080p a 265 px map 60 px from the right, 62 from the bottom;
//    the user then chose the lower left, and after seeing it in game a smaller one in the very corner: a 184 px map
//    whose border sits ~8 px from the left and bottom edges, the bridge's rupee counter beside it),
//    square, flat (tilt 90), north up, no compass letters or zone name, a fixed range like OoT's, the colours of the
//    remake's world map, and tools/make_oot_minimap.py's frame and icons (FrameStyle / IconStyle OoT, only when they
//    are installed). Delete DetailedMiniMap_OoTBridge.txt to apply it again; MiniMapOoTLook=0 leaves it alone.
//    Detailed MiniMap reads its INIs when it loads (before this DLL), so a change made at a start shows from the next.
//  - Variadic Collision Dynamics 1.4.5 and Dynamic Combat Collision: both reshape the player's character-controller
//    hull (VCD: a preset per state - neutral / indoor / outdoor / combat / swimming, shrunk while sneaking, sitting,
//    sliding; DCC: wider in fights by weapon type, and it re-applies after "hull rebuilt (VCD or controller)").
//    Neither changes refScale: VCD links the SetScale wrapper but nothing calls it (no reference in the DLL), DCC has
//    none. The bridge's hitbox (player_hitbox.inl) is the refScale, which the engine applies to the controller under
//    their shape edits, so they stack: Link's height from the bridge, their width / per-state shapes on top. Logged
//    only; the hitbox's own "hitbox: ... a second later" line shows the capsule each mod left.
//  - Accurate Projectile Collision: projectiles hit the real limb shapes. The shield (item_tools.inl
//    ShieldStopProjectiles) scans projectiles near Link each frame, outside the collision code: unaffected.
//  - Accuracy + Core Impact Framework: localized damage / hit effects from the engine's HitData. Link's sword hits
//    already go through the engine's melee hit (EngineMeleeHit, ID 38627 -> ProcessHit), so they get both.
//  - Stealth Fixes, Dynamic Armor Physics, BGS Water Collision Crash Fix, powerofthree's Tweaks: nothing the bridge
//    drives. Scrambled Updates only patches Scrambled Bugs / Script Effect Archetype Crash Fix / Vendor Respawn Fix,
//    none of which is installed: inactive.

namespace modcompat {

struct Config {
    bool smfMenuTakesPad = true;  // SmfMenuTakesPad: an SKSE Menu Framework window takes the controller from OoT
    bool miniMapPadCombos = false; // MiniMapPadCombos: 0 = Detailed MiniMap's D-pad-down pad combos switched off
    bool miniMapOoTLook = true;    // MiniMapOoTLook: Detailed MiniMap placed and styled like the remake's minimap, once
    // MiniMapIcons: the icon kinds Detailed MiniMap draws, every other kind switched off. Written into its [Icons]
    // only when this list changes (the marker keeps the last one applied), so its own menu's switches stay otherwise.
    // "-" = leave its icons alone. User, 2026-12-01: "the minimap feels a bit cluttered with icons, maybe make some of
    // them toggleable". Default: what OoT's minimaps show (entrances, chests, targets) plus who fights you and your
    // followers; no townsfolk, guards, clutter, plants, food, weapons, armour or loose loot.
    std::string miniMapIcons = "enemy,follower,door,destination,quest,chest";
} g_cfg;

bool ParseKey(const std::string& key, const std::string& value) {
    if (key == "SmfMenuTakesPad") {
        g_cfg.smfMenuTakesPad = std::stoi(value) != 0;
    } else if (key == "MiniMapPadCombos") {
        g_cfg.miniMapPadCombos = std::stoi(value) != 0;
    } else if (key == "MiniMapOoTLook") {
        g_cfg.miniMapOoTLook = std::stoi(value) != 0;
    } else if (key == "MiniMapIcons") {
        g_cfg.miniMapIcons = value;
    } else if (key == "MiniMapCorner") {  // the older key: -1 left the minimap alone
        if (std::stoi(value) < 0) g_cfg.miniMapOoTLook = false;
    } else {
        return false;
    }
    return true;
}

// ---- SKSE Menu Framework ----
using SmfBlockingFn = bool (*)();
SmfBlockingFn g_smfBlocking = nullptr;

void ResolveSmf() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    if (HMODULE smf = ::GetModuleHandleW(L"SKSEMenuFramework.dll")) {
        g_smfBlocking = reinterpret_cast<SmfBlockingFn>(::GetProcAddress(smf, "IsAnyBlockingWindowOpened"));
        spdlog::info("menu framework: SKSE Menu Framework loaded, IsAnyBlockingWindowOpened {}{}",
                     g_smfBlocking ? "found" : "NOT exported (its windows won't take the pad)",
                     g_cfg.smfMenuTakesPad ? "" : " - SmfMenuTakesPad=0: OoT keeps the pad under its windows");
    }
}

// An SKSE Menu Framework window that blocks the game is open (its menu, or a mod's window in it).
bool SmfWindowOpen() {
    if (!g_cfg.smfMenuTakesPad || !g_smfBlocking) return false;
    return g_smfBlocking();
}

// ---- Detailed MiniMap ----
void ApplyMiniMap() {
    if (!::GetModuleHandleW(L"DetailedMiniMap.dll")) return;
    std::error_code ec;
    const auto base = std::filesystem::absolute("Data\\SKSE\\Plugins\\DetailedMiniMap.ini", ec).string();
    const auto user = std::filesystem::absolute("Data\\SKSE\\Plugins\\DetailedMiniMap_User.ini", ec).string();
    if (ec) return;
    constexpr int kUnset = -99999;
    auto userVal = [&](const char* key) { return static_cast<int>(::GetPrivateProfileIntA("Map", key, kUnset, user.c_str())); };
    auto value = [&](const char* key, int def) {  // the user file wins key by key, as Detailed MiniMap reads them
        const int u = userVal(key);
        return u != kUnset ? u : static_cast<int>(::GetPrivateProfileIntA("Map", key, def, base.c_str()));
    };
    auto write = [&](const char* key, int v) {
        return ::WritePrivateProfileStringA("Map", key, std::to_string(v).c_str(), user.c_str()) != 0;
    };
    std::string changed;
    // the pad: every action whose modifier is still D-pad down (267), which OoT reads as the boots
    struct Bind { const char* key; const char* mod; const char* what; int def; };
    static constexpr Bind kBinds[] = {{"ToggleKeyPad", "ToggleModPad", "minimap", 279},
                                      {"BeamKeyPad", "BeamModPad", "beam", 278},
                                      {"LocalMapKeyPad", "LocalMapModPad", "local map", 276},
                                      {"ZoomInKeyPad", "ZoomInModPad", "zoom in", 281},
                                      {"ZoomOutKeyPad", "ZoomOutModPad", "zoom out", 280}};
    int clashing = 0;
    for (const auto& b : kBinds) {
        const int key = value(b.key, b.def), mod = value(b.mod, 267);
        if (key == 0 || mod != 267) continue;  // off already, or the user moved it off D-pad down
        ++clashing;
        if (g_cfg.miniMapPadCombos) continue;
        if (write(b.key, 0)) changed += fmt::format("{}{} pad bind off", changed.empty() ? "" : ", ", b.what);
    }
    if (clashing && g_cfg.miniMapPadCombos) {
        spdlog::info("minimap: Detailed MiniMap's {} D-pad-down pad combos kept (MiniMapPadCombos=1) - while following, "
                     "each one also presses OoT's boots (D-pad down) and Y / X / A / RT / LT", clashing);
    }
    // the remake's minimap: placed and styled once (the marker file keeps later menu changes)
    if (g_cfg.miniMapOoTLook) {
        constexpr int kLookVersion = 4;  // 2: lower left (user's choice); 3: smaller, lower, further left; 4: in the
                                         // corner, where the user marked it on a screenshot
        const auto marker = std::filesystem::absolute("Data\\SKSE\\Plugins\\DetailedMiniMap_OoTBridge.txt", ec).string();
        const int done = ec ? kLookVersion : static_cast<int>(::GetPrivateProfileIntA("OoTBridge", "Look", 0, marker.c_str()));
        if (done >= kLookVersion) {
            spdlog::info("minimap: Detailed MiniMap's OoT look was applied before ({}); later changes are the user's. "
                         "Delete that file to apply it again", marker);
        } else {
            struct Key { const char* section; const char* key; const char* value; };
            static constexpr Key kLook[] = {
                // the spot: the lower-left corner, where the user marked it (the remake's own is lower right,
                // P_MiniMapFrame_00): the white border ~190 px, ~8 px from the left and bottom edges at 1080p. The
                // offsets are measured to the frame texture's edge, drawn 1.25x the map, so the border is 0.084 of
                // it further in: hence negative offsets. The rupee counter sits to its right (make_oot_menu.py)
                {"Map", "Anchor", "2"}, {"Map", "OffsetX", "-11"}, {"Map", "OffsetY", "-11"}, {"Map", "MinimapSize", "184"},
                // the shape: square with the frame's slightly rounded corners, flat, north up like OoT's minimaps
                {"Map", "MinimapRound", "0"}, {"Map", "MinimapCorner", "6"}, {"Map", "MinimapFrame", "1"},
                {"Map", "MinimapTilt", "90"}, {"Map", "NorthUp", "1"}, {"Map", "Compass", "0"}, {"Map", "ZoneName", "0"},
                {"Map", "DynamicZoom", "0"}, {"Map", "PointerCamera", "0"},
                // the remake's world-map colours: olive fields, tan roads, parchment buildings, dark teal water
                {"MapLook", "Style", "0"}, {"MapLook", "Grid", "0"}, {"MapLook", "Contours", "0"},
                {"MapLook", "GroundR", "0.52"}, {"MapLook", "GroundG", "0.56"}, {"MapLook", "GroundB", "0.27"},
                {"MapLook", "GeometryR", "0.80"}, {"MapLook", "GeometryG", "0.70"}, {"MapLook", "GeometryB", "0.48"},
                {"MapLook", "RoadR", "0.83"}, {"MapLook", "RoadG", "0.72"}, {"MapLook", "RoadB", "0.45"},
                {"MapLook", "WaterR", "0.24"}, {"MapLook", "WaterG", "0.38"}, {"MapLook", "WaterB", "0.36"},
                {"MapLook", "FogR", "0.086"}, {"MapLook", "FogG", "0.086"}, {"MapLook", "FogB", "0.086"},
                {"MapLook", "FrameR", "1"}, {"MapLook", "FrameG", "1"}, {"MapLook", "FrameB", "1"}};
            int n = 0;
            for (const auto& k : kLook) n += ::WritePrivateProfileStringA(k.section, k.key, k.value, user.c_str()) != 0;
            // the remake's frame and icons, when tools/make_oot_minimap.py's textures are installed
            std::string art;
            const bool frame = std::filesystem::exists("Data\\Textures\\DetailedMiniMap\\frames\\OoT\\square.dds", ec);
            const bool icons = std::filesystem::exists("Data\\Textures\\DetailedMiniMap\\icons\\OoT\\pointer.dds", ec);
            if (frame && ::WritePrivateProfileStringA("MapLook", "FrameStyle", "OoT", user.c_str())) art += ", the remake's frame";
            if (icons && ::WritePrivateProfileStringA("MapLook", "IconStyle", "OoT", user.c_str())) art += ", its map icons";
            if (!frame || !icons) art += " (no OoT frame / icons installed: run tools/make_oot_minimap.py)";
            ::WritePrivateProfileStringA("OoTBridge", "Look", std::to_string(kLookVersion).c_str(), marker.c_str());
            changed += fmt::format("{}OoT look ({} keys: lower left, square, flat, north up{})",
                                   changed.empty() ? "" : ", ", n, art);
        }
    }
    // which icon kinds are drawn: MiniMapIcons, written only when the list differs from the one applied last
    if (g_cfg.miniMapIcons != "-") {
        static constexpr const char* kKinds[] = {
            "enemy", "guard", "npc", "follower", "creature", "door", "food", "potion", "container", "weapon", "armor",
            "loot", "quest", "body", "flora", "ore", "chest", "clutter", "nirnroot", "crimsonnirnroot", "destination",
            "animalpart", "fish", "critter"};
        std::string want;  // normalised: lower case, no spaces
        for (char c : g_cfg.miniMapIcons) {
            if (c != ' ' && c != '\t') want += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        const auto shown = [&](std::string_view kind) {
            size_t p = 0;
            while (p <= want.size()) {
                const size_t e = std::min(want.find(',', p), want.size());
                if (std::string_view(want).substr(p, e - p) == kind) return true;
                p = e + 1;
            }
            return false;
        };
        const auto marker = std::filesystem::absolute("Data\\SKSE\\Plugins\\DetailedMiniMap_OoTBridge.txt", ec).string();
        char last[512] = {};
        if (!ec) ::GetPrivateProfileStringA("OoTBridge", "Icons", "", last, sizeof(last), marker.c_str());
        if (!ec && want != last) {
            int on = 0;
            for (const char* k : kKinds) {
                const bool s = shown(k);
                on += s;
                ::WritePrivateProfileStringA("Icons", fmt::format("Show_{}", k).c_str(), s ? "1" : "0", user.c_str());
            }
            ::WritePrivateProfileStringA("OoTBridge", "Icons", want.c_str(), marker.c_str());
            changed += fmt::format("{}icons: {} of {} kinds shown ({})", changed.empty() ? "" : ", ", on,
                                   std::size(kKinds), want);
        }
    }
    if (!changed.empty()) {
        spdlog::info("minimap: Detailed MiniMap: {} (in {}; the keyboard keys stay). It read its INIs before this DLL "
                     "loaded, so if this is new it shows from the next start. MiniMapPadCombos=1 / MiniMapOoTLook=0 in "
                     "OoTBridgeSkyrim.ini leave it alone",
                     changed, user);
    } else {
        spdlog::info("minimap: Detailed MiniMap loaded; its pad binds and look need no change");
    }
}

// ---- the rest: logged so a play log shows what was loaded next to the bridge ----
void LogOthers() {
    struct Mod { const wchar_t* dll; const char* name; const char* note; };
    static constexpr Mod kMods[] = {
        {L"VariadicCollisionDynamics.dll", "Variadic Collision Dynamics",
         "reshapes the player's hull by state; the bridge's hitbox is the refScale under it (see the hitbox lines)"},
        {L"DynamicCombatCollision.dll", "Dynamic Combat Collision",
         "widens the player's hull in fights; stacks on the bridge's Link-height refScale"},
        {L"AccurateProjectileCollision.dll", "Accurate Projectile Collision",
         "limb-accurate projectile hits; the shield's projectile stop is a proximity scan, unaffected"},
        {L"Accuracy.dll", "Accuracy", "localized damage; Link's sword hits come through the engine's melee hit, so they count"},
        {L"CoreImpactFramework.dll", "Core Impact Framework", "hit effects from HitData; Link's sword hits included"},
        {L"StealthFixes.dll", "Stealth Fixes", "detection fixes; nothing the bridge drives"},
        {L"DynamicArmorPhysics.dll", "Dynamic Armor Physics", "ragdoll mass / material by armor; nothing the bridge drives"},
        {L"BGSWaterCollisionCrashFix.dll", "BGS Water Collision Crash Fix", "water collision crash fix"},
        {L"ScrambledUpdates.dll", "Scrambled Updates", "patches only Scrambled Bugs-era plugins; inactive without them"},
        // 2026-11-29 ~21:20 batch (animated_interactions.inl has Animated Interactions and Better Third Person Selection)
        {L"SkeletonAutoPatch.dll", "Skeleton Auto Patch", "patches behaviour character data at Havok init; Link's OoT skeleton NIF isn't one"},
        {L"APoseFix.dll", "A-Pose Fix", "only steps in when a behaviour graph fails to load"},
        {L"LootSpillage.dll", "Loot Spillage", "drops a corpse's items as world objects; follow's A picks them up like any item"},
        {L"WaterCollisionCrashFix.dll", "Water Collision Crash Fix", "guards other points than BGS Water Collision Crash Fix (both fine)"},
    };
    for (const auto& m : kMods) {
        if (::GetModuleHandleW(m.dll)) spdlog::info("mods: {} loaded - {}", m.name, m.note);
    }
}

void OnDataLoaded() {
    ResolveSmf();
    ApplyMiniMap();
    LogOthers();
}

}  // namespace modcompat
