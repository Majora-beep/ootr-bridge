// ---- Follow's glide on Link's model: the hang pose and the Paraglider's own glider (parkour_compat.inl) -------------
// Included by plugin.cpp after swim_pose.inl (needs swim::Overlay, g_link, LinkJoint).
// OoT has no glider, so Link hangs in the remake's Cliff_Hold_Jump at its last frame (both hands up on a ledge's lip,
// the body hanging below - the grip of a glider's bar), its Root height dropped so his feet stay at the player's. The
// glider drawn over his hands is Skyrim's Paraglider's own mesh (meshes\NickNak\ParaGlider.nif, GliderModel), not
// shipped by the bridge: none if that mod is absent. GliderPos / GliderRot / GliderScale place it.

RE::NiNode* MakeGearCopy(const char* path, int kind);  // plugin.cpp, with the gear riders
RE::NiNode* LinkJoint(const char* name);               // plugin.cpp, with Link's model

namespace paraglide {

RE::NiPointer<RE::NiNode> g_glider;
RE::NiPointer<RE::NiNode> g_gliderHost;  // kept alive: the old root may go when the model is rebuilt (age switch)

void HideGlider() {
    if (g_glider && g_gliderHost) g_gliderHost->DetachChild(g_glider.get());
    g_glider.reset();
    g_gliderHost.reset();
}

// After the live pose (with the other overlays): the hang, eased in and out over 0.2 s.
void PoseOverlay() {
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    if (g.active && !g_engaged) Close("follow stopped");
    g.blend = std::clamp(g.blend + (g.active ? dt : -dt) / 0.2f, 0.0f, 1.0f);
    if (g.blend <= 0.0f || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Cliff_Hold_Jump");
        if (clip < 0) spdlog::warn("paraglider: Cliff_Hold_Jump missing from OoTBridgeLinkAnims.bin - no glide pose");
    }
    if (clip < 0) return;
    const auto& c = g_mantleAnims.clips[clip];
    // its last frame (Overlay wraps the time: just short of the end)
    swim::Overlay(clip, std::max(0.0f, c.Duration() - 0.001f), Smooth01(g.blend), false);
}

// After Link's model has its world transforms for the frame: the glider over his hands, turned with the player.
void PlaceGlider() {
    const bool want = g.blend > 0.05f && !g_settings.gliderModel.empty() && g_link.root;
    if (!want || (g_glider && g_gliderHost.get() != g_link.root.get())) HideGlider();
    if (!want) return;
    auto* l = LinkJoint("Weapon_L");
    auto* r = LinkJoint("Weapon_R");
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!l || !r || !player) return;
    if (!g_glider) {
        static bool failed = false;
        if (failed) return;
        auto* m = MakeGearCopy(g_settings.gliderModel.c_str(), 4);
        if (!m) {
            failed = true;
            spdlog::warn("paraglider: could not load meshes\\{} - gliding without a glider model", g_settings.gliderModel);
            return;
        }
        g_link.root->AttachChild(m, true);
        g_glider.reset(m);
        g_gliderHost.reset(g_link.root.get());
        spdlog::info("paraglider: glider model meshes\\{} over Link's hands", g_settings.gliderModel);
    }
    // the player's frame: x right, y forward (heading), z up; the glider's own turn (GliderRot) on top
    const float yaw = player->GetAngleZ(), cy = std::cos(yaw), sy = std::sin(yaw);
    RE::NiMatrix3 frame;
    frame.entry[0][0] = cy;  frame.entry[0][1] = sy; frame.entry[0][2] = 0.0f;
    frame.entry[1][0] = -sy; frame.entry[1][1] = cy; frame.entry[1][2] = 0.0f;
    frame.entry[2][0] = 0.0f; frame.entry[2][1] = 0.0f; frame.entry[2][2] = 1.0f;
    RE::NiMatrix3 turn;
    constexpr float d2r = 3.14159265f / 180.0f;
    turn.SetEulerAnglesXYZ(g_settings.gliderRot.x * d2r, g_settings.gliderRot.y * d2r, g_settings.gliderRot.z * d2r);
    const RE::NiMatrix3 world = frame * turn;
    const RE::NiPoint3 hands = (l->world.translate + r->world.translate) * 0.5f;
    const RE::NiPoint3 at = hands + frame * g_settings.gliderPos;
    const auto& rw = g_link.root->world;
    const float rs = rw.scale > 1e-4f ? rw.scale : 1.0f;
    const RE::NiMatrix3 inv = rw.rotate.Transpose();
    g_glider->local.translate = (inv * (at - rw.translate)) * (1.0f / rs);
    g_glider->local.rotate = inv * world;
    g_glider->local.scale = g_settings.gliderScale * Smooth01(g.blend) / rs;  // unfolds as the hang blends in
    RE::NiUpdateData u{};
    g_glider->Update(u);
}

}  // namespace paraglide
