// ---- Ledge mantle: the climb clip on Link's model (see mantle_core.inl) ------------------------------------------
// Included by plugin.cpp after g_link / JointName and before ApplyLinkPose.

struct MQuat {
    float x, y, z, w;
};

// Column-vector rotation (NiMatrix3 entry[row][col], the pose stream's convention) -> quaternion, w >= 0.
MQuat MatToQuat(const RE::NiMatrix3& m) {
    const auto& R = m.entry;
    MQuat q{};
    const float t = R[0][0] + R[1][1] + R[2][2];
    if (t > 0.0f) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q = {(R[2][1] - R[1][2]) / s, (R[0][2] - R[2][0]) / s, (R[1][0] - R[0][1]) / s, 0.25f * s};
    } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
        const float s = std::sqrt(1.0f + R[0][0] - R[1][1] - R[2][2]) * 2.0f;
        q = {0.25f * s, (R[0][1] + R[1][0]) / s, (R[0][2] + R[2][0]) / s, (R[2][1] - R[1][2]) / s};
    } else if (R[1][1] > R[2][2]) {
        const float s = std::sqrt(1.0f + R[1][1] - R[0][0] - R[2][2]) * 2.0f;
        q = {(R[0][1] + R[1][0]) / s, 0.25f * s, (R[1][2] + R[2][1]) / s, (R[0][2] - R[2][0]) / s};
    } else {
        const float s = std::sqrt(1.0f + R[2][2] - R[0][0] - R[1][1]) * 2.0f;
        q = {(R[0][2] + R[2][0]) / s, (R[1][2] + R[2][1]) / s, 0.25f * s, (R[1][0] - R[0][1]) / s};
    }
    return q;
}

RE::NiMatrix3 QuatToMat(const MQuat& q) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    RE::NiMatrix3 m;
    m.entry[0][0] = 1 - 2 * (y * y + z * z); m.entry[0][1] = 2 * (x * y - z * w);     m.entry[0][2] = 2 * (x * z + y * w);
    m.entry[1][0] = 2 * (x * y + z * w);     m.entry[1][1] = 1 - 2 * (x * x + z * z); m.entry[1][2] = 2 * (y * z - x * w);
    m.entry[2][0] = 2 * (x * z - y * w);     m.entry[2][1] = 2 * (y * z + x * w);     m.entry[2][2] = 1 - 2 * (x * x + y * y);
    return m;
}

// Normalised lerp from a to b by u, the short way round.
MQuat Nlerp(const MQuat& a, MQuat b, float u) {
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f) b = {-b.x, -b.y, -b.z, -b.w};
    MQuat q{a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u, a.w + (b.w - a.w) * u};
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n < 1e-6f) return a;
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}

std::vector<int> g_mantleJointOf;  // clip bone -> model joint index (-1 = the model has no such joint)
std::size_t g_mantleMapFor = 0;    // joint count the map was built for

// After the live pose is set: blend the running climb clip over it (weight g_mantle.blend). The Root bone's
// translation stays zero: the player itself carries the root motion (MantleTick).
void MantleOverlay() {
    auto& m = g_mantle;
    const int ci = m.active ? (m.phase == 0 ? m.clipJump : m.clipClimb) : m.outClip;
    if (ci < 0 || m.blend <= 0.0f || !g_mantleAnims.ok) return;
    const auto& a = g_mantleAnims;
    const auto nb = a.bones.size();
    if (g_mantleMapFor != g_link.joints.size() || g_mantleJointOf.size() != nb) {
        g_mantleMapFor = g_link.joints.size();
        g_mantleJointOf.assign(nb, -1);
        int found = 0;
        for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
            const std::string_view jn(JointName(static_cast<std::uint32_t>(i)),
                                      strnlen(JointName(static_cast<std::uint32_t>(i)), ootbridge::kJointNameLen));
            for (std::size_t b = 0; b < nb; ++b) {
                if (g_mantleJointOf[b] < 0 && a.bones[b] == jn) {
                    g_mantleJointOf[b] = static_cast<int>(i);
                    ++found;
                    break;
                }
            }
        }
        spdlog::info("mantle: {} of {} clip bones found on Link's model", found, nb);
    }
    const auto& c = a.clips[ci];
    const float t = m.active ? m.t : c.Duration();
    const float ff = std::clamp(t * c.fps, 0.0f, static_cast<float>(c.frames - 1));
    const auto f0 = static_cast<std::size_t>(ff);
    const auto f1 = std::min<std::size_t>(f0 + 1, c.frames - 1);
    const float u = ff - static_cast<float>(f0), w = Smooth01(m.blend);
    for (std::size_t b = 0; b < nb; ++b) {
        const int ji = g_mantleJointOf[b];
        auto* node = ji >= 0 ? g_link.joints[ji] : nullptr;
        if (!node) continue;
        const float* p0 = &c.data[(f0 * nb + b) * 8];
        const float* p1 = &c.data[(f1 * nb + b) * 8];
        if (p0[7] < 0.0f) continue;  // no track for this bone in this clip (tools/bake_link_anims.py)
        const MQuat qc = Nlerp({p0[3], p0[4], p0[5], p0[6]}, {p1[3], p1[4], p1[5], p1[6]}, u);
        RE::NiPoint3 pc{(p0[0] + (p1[0] - p0[0]) * u) * kModelUnits, (p0[1] + (p1[1] - p0[1]) * u) * kModelUnits,
                        (p0[2] + (p1[2] - p0[2]) * u) * kModelUnits};
        if (static_cast<int>(b) == a.rootBone) pc = {0.0f, 0.0f, 0.0f};
        // child Link (2026-11-28: "body stretches when playing mantle animations"): the clips are adult Link's, so
        // their bone offsets would stretch him - only their rotations, his own bone lengths, the hips scaled
        if (g_linkChild && static_cast<int>(b) != a.rootBone) {
            pc = a.bones[b] == "Skl_Root" ? pc * kChildClipScale : node->local.translate;
        }
        auto& lt = node->local;
        lt.rotate = QuatToMat(Nlerp(MatToQuat(lt.rotate), qc, w));
        lt.translate = lt.translate + (pc - lt.translate) * w;
    }
}
