// ---- Fluid Motion compatibility, and Skyrim's navmesh as a second ground source (user, 2026-11-29: "ive added to mod
// Fluid Motion - Pathfinding and Animation Overhaul, i want you to make sure my mod is compatible with this, also look
// into this mod and see if there is any way you can improve links pathing and how he detects ground levels") ---------
// Included by plugin.cpp inside its anonymous namespace, after g_settings and before GroundBelow / CheckStep.
//
// What Fluid Motion 1.2 is (read from its DLLs, INIs and PDB strings; it ships no source or public header):
//  - FluidMotion.dll (Pathfinding): NPC/creature path steering, corner speeds, jump shortcuts, NPC ledge climbing,
//    spider IK. Everything it drives is an NPC: the player is never routed. Exports FluidMotion_GetAPI, but FMApi is
//    the private link between its own two DLLs (climb plans, job handlers, a player sink), no ground or navmesh query.
//  - FluidMotionAnimation.dll: an animation layer on nearby actors AND on the player. For the player its [Anim]
//    bPlayerMotion turns the body toward the move direction (PLAYERHEAD: it sets the heading the engine had), smooths
//    speed, springs the third-person camera (its own TESCameraState update hooks), manages freeRotation, and grabs
//    ledges after a jump; bPlayer also edits the third-person skeleton's bones (redirecting its graph bone entries).
//    While following, the bridge owns all of that: follow sets position + heading every frame, FollowCamera writes
//    freeRotation and the look angle, mantle_core.inl climbs, and Link's model copies the Skyrim skeleton when Skyrim
//    drives the body (seated, riding). Fluid's writes come later in the frame (pre-render, camera update), so Link's
//    facing and the camera would fight. Both plugins hook PlayerCharacter::Update (vtable 0xAD); SKSE loads DLLs in
//    name order, so the bridge's hook wraps Fluid's and the chain is intact.
//  - CreatureMotion.dll: creature flight / burrow / crawl / leap. NPC-only; nothing shared with the bridge.
// So with FluidMotionPlayer=0 (default) the bridge sets Fluid's [Anim] bPlayer and bPlayerMotion to false in
// FluidMotionAnimation.ini at data load. Fluid re-reads that INI on every save load, so it applies from the first load.
// NPCs keep everything Fluid does. FluidMotionPlayer=1 leaves Fluid's INI alone.

namespace fluidmotion {

void ApplyCompat() {
    const bool anim = ::GetModuleHandleW(L"FluidMotionAnimation.dll") != nullptr;
    const bool pathing = ::GetModuleHandleW(L"FluidMotion.dll") != nullptr;
    const bool creature = ::GetModuleHandleW(L"CreatureMotion.dll") != nullptr;
    if (!anim && !pathing && !creature) return;
    spdlog::info("fluid motion: Pathfinding {}, Animations {}, Creature Motion {} (NPC-side; the player stays the bridge's)",
                 pathing ? "loaded" : "absent", anim ? "loaded" : "absent", creature ? "loaded" : "absent");
    if (!anim) return;
    std::error_code ec;
    const auto ini = std::filesystem::absolute("Data\\SKSE\\Plugins\\FluidMotionAnimation.ini", ec).string();
    if (ec || !std::filesystem::exists(ini, ec)) {
        spdlog::warn("fluid motion: FluidMotionAnimation.ini not found - set [Anim] bPlayerMotion = false in its menu, or "
                     "Link's facing and the camera fight follow mode");
        return;
    }
    auto read = [&](const char* key) {
        char buf[32]{};
        ::GetPrivateProfileStringA("Anim", key, "true", buf, sizeof(buf), ini.c_str());
        std::string v(buf);
        for (auto& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return !(v == "false" || v == "0" || v == "off");
    };
    const bool player = read("bPlayer"), motion = read("bPlayerMotion");
    if (g_settings.fluidMotionPlayer != 0) {
        spdlog::info("fluid motion: FluidMotionPlayer=1 - its player layer left as set (bPlayer {}, bPlayerMotion {}); "
                     "while following, expect its heading and camera to fight Link's",
                     player, motion);
        return;
    }
    if (!player && !motion) {
        spdlog::info("fluid motion: its player layer is already off (bPlayer, bPlayerMotion false)");
        return;
    }
    bool ok = true;
    if (player) ok &= ::WritePrivateProfileStringA("Anim", "bPlayer", " false", ini.c_str()) != 0;
    if (motion) ok &= ::WritePrivateProfileStringA("Anim", "bPlayerMotion", " false", ini.c_str()) != 0;
    const bool after = read("bPlayer") || read("bPlayerMotion");
    spdlog::info("fluid motion: player layer {} in {} (was bPlayer {}, bPlayerMotion {}); NPCs keep it. "
                 "FluidMotionPlayer=1 in OoTBridgeSkyrim.ini leaves it alone",
                 ok && !after ? "switched off" : "could NOT be switched off", ini, player, motion);
}

}  // namespace fluidmotion

// ---- Skyrim's navmesh under a point ----------------------------------------------------------------------------
// Follow finds ground with rays through Havok collision (CastIgnoringActors). They miss where collision meshes meet
// with a gap (seams between statics, stair pieces, bridge planks), or when a ray starts inside geometry: CheckStep then
// read "no ground" and Link slid along a floor that was there, and a fall over such a seam landed in mid-air. The
// navmesh is the engine's own map of where actors walk (Fluid Motion routes and draws it): a triangle under the point
// means a floor is there. Used only when the rays found nothing, so it never overrides real collision; at a real
// ledge the navmesh ends with the floor and the fall logic is unchanged. NavmeshGround=0 turns it off.
// Vertices are world space (NVNM); if that were wrong no triangle would match and nothing would change - the first
// rescue is logged with the point so a play log shows it.

namespace navground {

std::uint64_t g_rescuedSteps = 0, g_rescuedBelow = 0;

// The highest navmesh surface at (x, y) between zBottom and zTop, in the loaded cell there (and the player's own).
bool SurfaceAt(RE::PlayerCharacter* player, float x, float y, float zTop, float zBottom, float& outZ) {
    if (!g_settings.navmeshGround || !player) return false;
    RE::TESObjectCELL* cells[2]{player->GetParentCell(), nullptr};
    if (cells[0] && !cells[0]->IsInteriorCell()) {
        if (auto* tes = RE::TES::GetSingleton()) cells[1] = tes->GetCell({x, y, zTop});
        if (cells[1] == cells[0]) cells[1] = nullptr;
    }
    bool found = false;
    float best = zBottom;
    for (auto* cell : cells) {
        if (!cell || !cell->IsAttached()) continue;
        auto* arr = cell->GetRuntimeData().navMeshes;
        if (!arr) continue;
        for (const auto& nmPtr : arr->navMeshes) {
            // a raw read: follow runs on the main thread, which is where cells attach and detach (their navmeshes with them)
            const RE::NavMesh* nm = nmPtr.get();
            if (!nm) continue;
            const auto& g = nm->meshGrid;
            if (x < g.gridBoundsMin.x - 1.0f || x > g.gridBoundsMax.x + 1.0f || y < g.gridBoundsMin.y - 1.0f ||
                y > g.gridBoundsMax.y + 1.0f || zBottom > g.gridBoundsMax.z + 1.0f || zTop < g.gridBoundsMin.z - 1.0f)
                continue;
            const auto& v = nm->vertices;
            const std::uint32_t nv = v.size();
            for (const auto& t : nm->triangles) {
                if (t.triangleFlags.any(RE::BSNavmeshTriangle::TriangleFlag::kDeleted)) continue;
                if (t.vertices[0] >= nv || t.vertices[1] >= nv || t.vertices[2] >= nv) continue;
                const auto& a = v[t.vertices[0]].location;
                const auto& b = v[t.vertices[1]].location;
                const auto& c = v[t.vertices[2]].location;
                // the point inside the triangle (2D, either winding), its height from the barycentric weights
                const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
                if (std::abs(d) < 1e-4f) continue;
                const float wa = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / d;
                const float wb = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / d;
                const float wc = 1.0f - wa - wb;
                constexpr float e = -1e-3f;
                if (wa < e || wb < e || wc < e) continue;
                const float z = wa * a.z + wb * b.z + wc * c.z;
                if (z > zTop || z < zBottom) continue;
                if (!found || z > best) {
                    best = z;
                    found = true;
                }
            }
        }
    }
    if (found) outZ = best;
    return found;
}

void LogRescue(const char* what, float x, float y, float z, std::uint64_t count) {
    if (count <= 3 || count % 200 == 0)
        spdlog::info("navmesh ground: {} at ({:.0f}, {:.0f}) - no collision hit, navmesh floor at {:.1f} ({} so far)", what, x,
                     y, z, count);
}

}  // namespace navground
