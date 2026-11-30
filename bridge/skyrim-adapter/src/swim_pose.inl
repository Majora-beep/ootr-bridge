// ---- Swimming: the remake's swim clips on Link's model (see swim_core.inl) ---------------------------------------
// Included by plugin.cpp after mantle_pose.inl (uses its quaternion helpers and g_mantleAnims, the clips' file).

namespace swim {

std::vector<int> g_jointOf;  // clip bone -> model joint (-1 none)
std::size_t g_mapFor = 0;

// One clip at time t (looped) over the current pose, weight w. Root keeps its height (the surface offset) unless
// keepRootHeight is false, and always loses its travel (the player carries that). upperOnly: only the spine above the
// waist, arms, hands and what they hold (a pose for the arms over another clip's body).
bool UpperBodyBone(std::string_view n) {
    for (const char* k : {"Spine_2", "Clavicle", "Arm", "Elbow", "Wrist", "Hand", "Finger", "Thumb", "Weapon"}) {
        if (n.find(k) != std::string_view::npos) return true;
    }
    return false;
}

bool FaceBone(const std::string& n) {
    static constexpr const char* kFace[] = {"Face_Root", "Eyeball", "Eyebrow", "Eyelid", "Mouth_Root", "Cheek", "Lip",
                                            "Nose", "Teeth", "Tongue", "Ph_Eyebrow", "Ph_Eyelid"};
    for (const char* p : kFace) {
        if (n.rfind(p, 0) == 0) return true;
    }
    return false;
}

// lowerOnly (2026-11-29): only the hips' height, the waist and legs (a stance for the legs under another clip's arms).
// Not Spine_1 (2026-11-30, "the young link aiming stuff from last time is still not fixed"): Skl_Root's two branches
// are Spine_1 (the torso) and Waist (the legs); the aim clips turn Spine_1 26-53 deg to point the arms, and the Wait
// stance's Spine_1 had them aiming off to the side.
bool LowerBodyBone(std::string_view n) {
    for (const char* k : {"Skl_Root", "Waist", "Leg_", "Ankle_", "Toe_", "Ph_Knee", "Ph_Leg_Support", "Ph_Ankle_Assist",
                          "Ph_Pred_Ankle"}) {
        if (n.rfind(k, 0) == 0) return true;
    }
    return false;
}

void Overlay(int ci, float t, float w, bool keepRootHeight = true, bool upperOnly = false, bool eyelidsOnly = false,
             bool lowerOnly = false) {
    const auto& a = g_mantleAnims;
    if (ci < 0 || w <= 0.0f) return;
    const auto nb = a.bones.size();
    if (g_mapFor != g_link.joints.size() || g_jointOf.size() != nb) {
        g_mapFor = g_link.joints.size();
        g_jointOf.assign(nb, -1);
        for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
            const std::string_view jn(JointName(static_cast<std::uint32_t>(i)),
                                      strnlen(JointName(static_cast<std::uint32_t>(i)), ootbridge::kJointNameLen));
            for (std::size_t b = 0; b < nb; ++b) {
                if (g_jointOf[b] < 0 && a.bones[b] == jn) {
                    g_jointOf[b] = static_cast<int>(i);
                    break;
                }
            }
        }
    }
    const auto& c = a.clips[ci];
    const bool childClip = c.name.rfind("Child_", 0) == 0;  // child Link's own clip: its offsets as they are
    const float dur = c.Duration();
    const float tt = dur > 0.0f ? std::fmod(t, dur) : 0.0f;
    const float ff = std::clamp(tt * c.fps, 0.0f, static_cast<float>(c.frames - 1));
    const auto f0 = static_cast<std::size_t>(ff);
    const auto f1 = std::min<std::size_t>(f0 + 1, c.frames - 1);
    const float u = ff - static_cast<float>(f0);
    for (std::size_t b = 0; b < nb; ++b) {
        const int ji = g_jointOf[b];
        auto* node = ji >= 0 ? g_link.joints[ji] : nullptr;
        if (!node) continue;
        if (upperOnly && !UpperBodyBone(a.bones[b])) continue;
        if (lowerOnly && !LowerBodyBone(a.bones[b])) continue;
        if (eyelidsOnly && a.bones[b].rfind("Eyelid_", 0) != 0) continue;
        // adult clips on child Link leave his face alone (2026-11-28: "weird eye thing happens when young link starts
        // swimming": the adult swim clips' eye/lid/brow/mouth turns on child Link's differently built face)
        if (g_linkChild && !childClip && !eyelidsOnly && FaceBone(a.bones[b])) continue;
        const float* p0 = &c.data[(f0 * nb + b) * 8];
        const float* p1 = &c.data[(f1 * nb + b) * 8];
        if (p0[7] < 0.0f) continue;  // no track for this bone in this clip (tools/bake_link_anims.py)
        const MQuat qc = Nlerp({p0[3], p0[4], p0[5], p0[6]}, {p1[3], p1[4], p1[5], p1[6]}, u);
        RE::NiPoint3 pc{(p0[0] + (p1[0] - p0[0]) * u) * kModelUnits, (p0[1] + (p1[1] - p0[1]) * u) * kModelUnits,
                        (p0[2] + (p1[2] - p0[2]) * u) * kModelUnits};
        if (static_cast<int>(b) == a.rootBone) {
            pc.x = 0.0f;  // OoT axes: y up (kept: the body hangs below the surface), x/z the stroke's travel (dropped)
            pc.z = 0.0f;
            if (!keepRootHeight) pc.y = 0.0f;
            // young Link (2026-11-28, user: "child link cant swim"): the adult clip hangs the root 1.38 m under the
            // surface - his head would be under water; his own size
            if (g_linkChild && !childClip) pc.y *= kChildClipScale;
        }
        // child Link (2026-11-28: "body stretches when playing mantle animations"): the clips are adult Link's, so
        // their bone offsets would stretch him - only their rotations, his own bone lengths, the hips scaled
        if (g_linkChild && !childClip && static_cast<int>(b) != a.rootBone) {
            pc = a.bones[b] == "Skl_Root" ? pc * kChildClipScale : node->local.translate;
        }
        auto& lt = node->local;
        // lowerOnly: Skl_Root keeps OoT's turn, only its height is the clip's (2026-11-30 screenshot: young Link aiming the
        // slingshot well to the right of the reticle - OoT turns Skl_Root toward the aim, and the stance had undone it)
        if (lowerOnly && a.bones[b] == "Skl_Root") {
            lt.translate.y += (pc.y - lt.translate.y) * w;
            continue;
        }
        lt.rotate = QuatToMat(Nlerp(MatToQuat(lt.rotate), qc, w));
        lt.translate = lt.translate + (pc - lt.translate) * w;
    }
}

// After the live pose (and the mantle): treading water and swimming, mixed by Link's pace.
void PoseOverlay() {
    if (g_blend <= 0.0f || !LoadMantleAnims()) return;
    static int wait = -2, move = -2;
    if (wait == -2) {
        wait = g_mantleAnims.Find("Swim_Wait");
        move = g_mantleAnims.Find("Swim_Move");
        if (wait < 0 || move < 0) spdlog::warn("swim: Swim_Wait/Swim_Move missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
    }
    if (wait < 0 || move < 0) return;
    const float w = Smooth01(g_blend);
    Overlay(wait, g_tWait, w);
    Overlay(move, g_tMove, w * g_moveMix);
}

}  // namespace swim
