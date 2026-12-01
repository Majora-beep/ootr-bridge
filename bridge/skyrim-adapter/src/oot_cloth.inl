// OoT's own cloth physics for Link's hat, tunic skirt, sleeves, hair, belt, boots... User, 2026-11-26: "watch how oot
// handles the movement physics on links clothing and hat and copy it correctly into skyrim". Included by plugin.cpp
// inside its anonymous namespace right after SimulateCloth (the old per-bone springs, still the fallback).
//
// OoT simulates these after the pose the bridge streams (its Ph_* bones arrive at rest) and its result was never found
// in memory, so this runs the remake's own Havok Cloth setup (romfs Phive/Cloth/Player_<Age>.bphcl, exported by
// tools/export_oot_cloth.py to SKSE\Plugins\OoTBridgeCloth_<Age>.json; offline twin tools/cloth_sim_oot.py). Per cloth
// piece, per fixed 1/60 s step, as Havok's hclSimulateOperator does:
//   - the reference mesh is skinned from Link's body bones (bone-space influences), fixed particles take it
//   - verlet with the piece's gravity and damping (+ ClothExtraDamping: Havok's 0.001/s leaves the child's hat swinging)
//   - constraints in the piece's own order (constraintExecution, one iteration): local range (a particle stays within
//     a radius of its skinned reference vertex), standard links and bend links (stiffness stored divided by
//     invMassA + invMassB), stretch links, collisions with the capsules/spheres on body bones (per-particle masks,
//     friction); situational shapes (horse saddle, swords, shields) are off
//   - every Ph_* bone rides one sim triangle: frame [A - c, B - c, (A - c) x (B - c), c] (c = centroid) times the bone's
//     local matrix, made orthonormal (polar decomposition); verified offline to give the bind pose exactly
// The simulation runs in Skyrim world space, so the cloth feels Link's real movement through Skyrim; the data is OoT
// model space (metres, Y up) and goes through the model's root node. Pieces run in file order, so the skirt sees the
// belt's result (Ph_WaistBelt_1). INI: ClothOoT (1 = this, 0 = the old springs), ClothExtraDamping, ClothWalkFollow /
// ClothRunFollow (how much of Link's movement the cloth ignores at walk / run speed; sprint gets OoT's full swing).
// The solver works on any model's joints (State: joints, root): Link's is `g`; Epona's mane, tail and saddle flaps
// (OoTBridgeCloth_Epona.json, src/epona_horse.inl, 2026-11-29) run through LoadInto / Run with their own State.

namespace ootcloth {

struct Infl {
    int joint;
    float w;
    RE::NiPoint3 local;  // OoT metres, bone space
};
struct Particle {
    RE::NiPoint3 rest;   // model metres
    float im, r, f;
    int vert;
    bool fixed;
    std::int64_t mask;
};
struct DistLink {
    int a, b;
    float mn, mx, kShort, kLong;  // lengths in metres; stiffness as Havok stores it (divided by invMassA + invMassB)
};
struct Range {
    int p, v;
    float radius, k;
};
struct Shape {
    int joint;
    RE::NiPoint3 a, b;  // bone space, metres
    float r;
};
struct Bone {
    int joint;
    int t[3];
    float L[4][4];  // column vectors: L[row][col]
};
enum Step : std::uint8_t { kRanges, kLinks, kBendLinks, kStretch, kCollide };
struct Cloth {
    std::string name;
    RE::NiPoint3 gravity;  // model, m/s^2
    float damping = 0.0f;
    std::vector<Particle> parts;
    std::vector<std::vector<Infl>> skin;
    std::vector<DistLink> links, bendlinks, stretch;
    std::vector<Range> ranges;
    std::vector<Shape> shapes;
    std::vector<Bone> bones;
    std::vector<Step> order;
    // state, world units
    std::vector<RE::NiPoint3> x, prev, S;
    bool live = false;
};
struct State {
    bool tried = false, ok = false;
    bool child = false;
    std::string label;                    // for the log ("adult", "child", "Epona")
    std::vector<RE::NiAVObject*> joints;  // the model's joint nodes (owned by its tree), parents before children
    std::vector<Cloth> cloths;
    std::size_t jointCount = 0;
    RE::NiNode* boundRoot = nullptr;
    std::vector<RE::NiTransform> model;  // per joint, relative to the model root (NIF units)
    std::vector<int> parent;
    double acc = 0.0;
    std::uint64_t steps = 0;
    int settle = 0;           // frames since loading
    bool firstStepLogged = false;
    std::uint64_t lastLog = 0;
    // inertia follow (User, 2026-12-01: walking indoors blew the hair back and swung the sleeves; that much is for
    // running): the share of the root's frame-to-frame move the free particles take along with it
    RE::NiTransform lastRoot;
    bool haveLastRoot = false;
    float follow = 0.0f;
} g;

int JointIndex(const std::string& name) {
    for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
        if (g_link.joints[i] && name == JointName(static_cast<std::uint32_t>(i))) return static_cast<int>(i);
    }
    return -1;
}

RE::NiPoint3 P3(const nlohmann::json& a) { return {a[0].get<float>(), a[1].get<float>(), a[2].get<float>()}; }

// Load a cloth setup and tie its bones to a model's joints (JointIndex: name -> index into joints, -1 = none). JointIndex
// may append joints it finds late (with their parents first): `joints` is read after parsing.
bool LoadInto(State& g, const char* path, std::string label, const std::vector<RE::NiAVObject*>& joints, RE::NiNode* root,
              const std::function<int(const std::string&)>& JointIndex) {
    g = State{};
    g.tried = true;
    g.label = std::move(label);
    std::ifstream f(path);
    if (!f) {
        spdlog::warn("cloth: {} not found; the old cloth springs stay", path);
        return false;
    }
    nlohmann::json j;
    try {
        f >> j;
    } catch (const std::exception& e) {
        spdlog::warn("cloth: {} unreadable ({}); the old cloth springs stay", path, e.what());
        return false;
    }
    int missing = 0;
    for (const auto& c : j["cloths"]) {
        Cloth cl;
        cl.name = c["name"].get<std::string>();
        cl.gravity = P3(c["gravity"]);
        cl.damping = c["damping"].get<float>();
        for (const auto& p : c["particles"]) {
            Particle q;
            q.rest = P3(p["p"]);
            q.fixed = p["fixed"].get<bool>();
            q.im = q.fixed ? 0.0f : p["im"].get<float>();
            q.r = p["r"].get<float>();
            q.f = p.value("f", 0.0f);
            q.vert = p["v"].get<int>();
            q.mask = p["mask"].get<std::int64_t>();
            cl.parts.push_back(q);
        }
        bool bad = false;
        std::set<std::string> lost;
        auto Index = [&](const std::string& n) {
            const int ji = JointIndex(n);
            if (ji < 0) lost.insert(n);
            return ji;
        };
        for (const auto& v : c["skin"]) {
            std::vector<Infl> inf;
            for (const auto& e : v) {
                const int ji = Index(e[0].get<std::string>());
                if (ji < 0) {
                    bad = true;
                    continue;
                }
                inf.push_back({ji, e[1].get<float>(), P3(e[2])});
            }
            cl.skin.push_back(std::move(inf));
        }
        for (const auto& l : c["links"])
            cl.links.push_back({l[0].get<int>(), l[1].get<int>(), l[2].get<float>(), l[2].get<float>(), l[3].get<float>(), l[3].get<float>()});
        for (const auto& l : c["bendlinks"])
            cl.bendlinks.push_back({l[0].get<int>(), l[1].get<int>(), l[2].get<float>(), l[3].get<float>(), l[4].get<float>(), l[5].get<float>()});
        for (const auto& l : c["stretch"]) {
            const int a = l[0].get<int>(), b = l[1].get<int>();
            const float w = cl.parts[a].im + cl.parts[b].im;
            const float k = w > 0.0f ? l[3].get<float>() / w : 0.0f;  // plain stiffness -> Havok's storage
            cl.stretch.push_back({a, b, -1.0f, l[2].get<float>(), 0.0f, k});
        }
        for (const auto& l : c["ranges"])
            cl.ranges.push_back({l[0].get<int>(), l[1].get<int>(), l[2].get<float>(), l[3].get<float>()});
        for (const auto& s : c["shapes"]) {
            const int ji = Index(s["bone"].get<std::string>());
            if (ji < 0) bad = true;
            // off shapes stay in the list (masks are per position) with r < 0
            cl.shapes.push_back({ji, P3(s["a"]), P3(s["b"]), s["on"].get<bool>() && ji >= 0 ? s["r"].get<float>() : -1.0f});
        }
        for (const auto& b : c["bones"]) {
            Bone bn;
            bn.joint = Index(b["bone"].get<std::string>());
            if (bn.joint < 0) {
                bad = true;
                continue;
            }
            for (int k = 0; k < 3; ++k) bn.t[k] = b["tri"][k].get<int>();
            for (int r = 0; r < 4; ++r)
                for (int col = 0; col < 4; ++col) bn.L[r][col] = b["local"][r][col].get<float>();
            cl.bones.push_back(bn);
        }
        for (const auto& o : c["order"]) {
            const auto s = o.get<std::string>();
            if (s == "ranges") cl.order.push_back(kRanges);
            else if (s == "links") cl.order.push_back(kLinks);
            else if (s == "bendlinks") cl.order.push_back(kBendLinks);
            else if (s == "stretch") cl.order.push_back(kStretch);
            else if (s == "collide") cl.order.push_back(kCollide);
        }
        if (bad) {
            ++missing;
            std::string names;
            for (const auto& n : lost) names += (names.empty() ? "" : ", ") + n;
            spdlog::warn("cloth: {}: bones not in the model ({}); left out", cl.name, names);
            continue;
        }
        g.cloths.push_back(std::move(cl));
    }
    g.joints = joints;
    g.jointCount = g.joints.size();
    g.boundRoot = root;
    g.parent.assign(g.jointCount, -1);
    std::unordered_map<RE::NiAVObject*, int> index;
    for (std::size_t i = 0; i < g.jointCount; ++i)
        if (g.joints[i]) index[g.joints[i]] = static_cast<int>(i);
    for (std::size_t i = 0; i < g.jointCount; ++i) {
        auto* n = g.joints[i];
        if (!n || !n->parent) continue;
        const auto it = index.find(n->parent);
        if (it != index.end()) g.parent[i] = it->second;
    }
    g.model.assign(g.jointCount, RE::NiTransform{});
    g.ok = !g.cloths.empty();
    spdlog::info("cloth: OoT's {} cloth setup loaded: {} pieces{}", g.label, g.cloths.size(),
                 missing ? fmt::format(", {} left out", missing) : std::string());
    return g.ok;
}

// Link's setup for his current age. False: keep the old springs.
bool Load(bool child) {
    const char* path = child ? "Data\\SKSE\\Plugins\\OoTBridgeCloth_Child.json" : "Data\\SKSE\\Plugins\\OoTBridgeCloth_Adult.json";
    const bool ok = LoadInto(g, path, child ? "child" : "adult", g_link.joints, g_link.root.get(), JointIndex);
    g.child = child;
    return ok;
}

// model-space transforms of every joint from the nodes' locals (parents come first in the joint order)
void RebuildModel(State& g) {
    for (std::size_t i = 0; i < g.jointCount; ++i) {
        auto* n = g.joints[i];
        if (!n) continue;
        const int p = g.parent[i];
        g.model[i] = p >= 0 ? g.model[p] * n->local : n->local;
    }
}

// a bone-space point (OoT metres) of joint ji in world units
RE::NiPoint3 ToWorld(const State& g, const RE::NiTransform& rootW, int ji, const RE::NiPoint3& local) {
    return rootW * (g.model[ji] * (local * kModelUnits));
}

void Skin(const State& g, Cloth& c, const RE::NiTransform& rootW) {
    c.S.resize(c.skin.size());
    for (std::size_t v = 0; v < c.skin.size(); ++v) {
        RE::NiPoint3 p{};
        for (const auto& e : c.skin[v]) p += ToWorld(g, rootW, e.joint, e.local) * e.w;
        c.S[v] = p;
    }
}

void Dist(Cloth& c, const DistLink& l, float u) {
    const float wa = c.parts[l.a].im, wb = c.parts[l.b].im;
    if (wa + wb <= 0.0f) return;
    RE::NiPoint3 d = c.x[l.b] - c.x[l.a];
    const float len = d.Length();
    if (len < 1e-6f) return;
    float k, target;
    if (len > l.mx * u) {
        k = l.kLong;
        target = l.mx * u;
    } else if (l.mn >= 0.0f && len < l.mn * u) {
        k = l.kShort;
        target = l.mn * u;
    } else {
        return;
    }
    const RE::NiPoint3 corr = d * ((len - target) / len);
    c.x[l.a] += corr * (k * wa);
    c.x[l.b] -= corr * (k * wb);
}

void StepCloth(const State& g, Cloth& c, const RE::NiTransform& rootW, float dt, float u) {
    Skin(g, c, rootW);
    const std::size_t n = c.parts.size();
    if (!c.live || c.x.size() != n) {
        c.x.resize(n);
        c.prev.resize(n);
        for (std::size_t i = 0; i < n; ++i) c.x[i] = c.prev[i] = c.S[c.parts[i].vert];
        c.live = true;
    }
    // teleport / reload: a fixed particle far from its skin -> start over from the skin
    if (n && !c.parts.empty()) {
        for (std::size_t i = 0; i < n; ++i) {
            if (c.parts[i].fixed && (c.x[i] - c.S[c.parts[i].vert]).Length() > 2.0f * u) {
                for (std::size_t k = 0; k < n; ++k) c.x[k] = c.prev[k] = c.S[c.parts[k].vert];
                break;
            }
        }
    }
    const float keep = std::pow(std::max(0.0f, 1.0f - c.damping), dt) * std::exp(-g_settings.clothExtraDamping * dt);
    const RE::NiPoint3 grav = rootW.rotate * (c.gravity * (kModelUnits * rootW.scale)) * (dt * dt);
    for (std::size_t i = 0; i < n; ++i) {
        if (c.parts[i].im <= 0.0f) {
            c.x[i] = c.prev[i] = c.S[c.parts[i].vert];
            continue;
        }
        const RE::NiPoint3 vel = (c.x[i] - c.prev[i]) * keep;
        c.prev[i] = c.x[i];
        c.x[i] += vel + grav;
    }
    for (const auto s : c.order) {
        switch (s) {
            case kRanges:
                for (const auto& r : c.ranges) {
                    if (c.parts[r.p].im <= 0.0f || r.v >= static_cast<int>(c.S.size())) continue;
                    const RE::NiPoint3 d = c.x[r.p] - c.S[r.v];
                    const float len = d.Length(), rad = r.radius * u;
                    if (len > rad) c.x[r.p] = c.S[r.v] + d * (1.0f - r.k * (1.0f - rad / len));
                }
                break;
            case kLinks:
                for (const auto& l : c.links) Dist(c, l, u);
                break;
            case kBendLinks:
                for (const auto& l : c.bendlinks) Dist(c, l, u);
                break;
            case kStretch:
                for (const auto& l : c.stretch) Dist(c, l, u);
                break;
            case kCollide:
                for (std::size_t si = 0; si < c.shapes.size(); ++si) {
                    const auto& sh = c.shapes[si];
                    if (sh.r < 0.0f) continue;
                    const RE::NiPoint3 A = ToWorld(g, rootW, sh.joint, sh.a), B = ToWorld(g, rootW, sh.joint, sh.b);
                    const RE::NiPoint3 ab = B - A;
                    const float L2 = ab.Dot(ab);
                    for (std::size_t i = 0; i < n; ++i) {
                        const auto& p = c.parts[i];
                        if (p.im <= 0.0f || (p.mask >= 0 && !((p.mask >> si) & 1))) continue;
                        const float t = L2 < 1e-9f ? 0.0f : std::clamp((c.x[i] - A).Dot(ab) / L2, 0.0f, 1.0f);
                        const RE::NiPoint3 q = A + ab * t;
                        const RE::NiPoint3 d = c.x[i] - q;
                        const float len = d.Length(), rr = (sh.r + p.r) * u;
                        if (len > 1e-6f && len < rr) {
                            const RE::NiPoint3 nrm = d / len;
                            c.x[i] = q + nrm * rr;
                            const RE::NiPoint3 v = c.x[i] - c.prev[i];
                            const RE::NiPoint3 vt = v - nrm * v.Dot(nrm);
                            c.prev[i] += vt * p.f;  // friction
                        }
                    }
                }
                break;
        }
    }
}

// nearest rotation to M (polar decomposition by averaging with the inverse transpose)
RE::NiMatrix3 Orthonormal(RE::NiMatrix3 m) {
    for (int it = 0; it < 8; ++it) {
        RE::NiMatrix3 inv;
        const auto& e = m.entry;
        const float det = e[0][0] * (e[1][1] * e[2][2] - e[1][2] * e[2][1]) - e[0][1] * (e[1][0] * e[2][2] - e[1][2] * e[2][0]) +
                          e[0][2] * (e[1][0] * e[2][1] - e[1][1] * e[2][0]);
        if (std::abs(det) < 1e-12f) break;
        // inverse transpose = cofactor matrix / det
        inv.entry[0][0] = (e[1][1] * e[2][2] - e[1][2] * e[2][1]) / det;
        inv.entry[0][1] = -(e[1][0] * e[2][2] - e[1][2] * e[2][0]) / det;
        inv.entry[0][2] = (e[1][0] * e[2][1] - e[1][1] * e[2][0]) / det;
        inv.entry[1][0] = -(e[0][1] * e[2][2] - e[0][2] * e[2][1]) / det;
        inv.entry[1][1] = (e[0][0] * e[2][2] - e[0][2] * e[2][0]) / det;
        inv.entry[1][2] = -(e[0][0] * e[2][1] - e[0][1] * e[2][0]) / det;
        inv.entry[2][0] = (e[0][1] * e[1][2] - e[0][2] * e[1][1]) / det;
        inv.entry[2][1] = -(e[0][0] * e[1][2] - e[0][2] * e[1][0]) / det;
        inv.entry[2][2] = (e[0][0] * e[1][1] - e[0][1] * e[1][0]) / det;
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 3; ++col) m.entry[r][col] = 0.5f * (m.entry[r][col] + inv.entry[r][col]);
    }
    return m;
}

// the piece's Ph_ bones from its triangles -> the nodes' locals
void ApplyBones(State& g, Cloth& c, const RE::NiTransform& rootInv) {
    for (const auto& b : c.bones) {
        RE::NiPoint3 pm[3];
        for (int k = 0; k < 3; ++k) pm[k] = (rootInv * c.x[b.t[k]]) / kModelUnits;  // model metres
        const RE::NiPoint3 cen = (pm[0] + pm[1] + pm[2]) / 3.0f;
        const RE::NiPoint3 e0 = pm[0] - cen, e1 = pm[1] - cen, e2 = e0.Cross(e1);
        const float F[3][4] = {{e0.x, e1.x, e2.x, cen.x}, {e0.y, e1.y, e2.y, cen.y}, {e0.z, e1.z, e2.z, cen.z}};
        float G[3][4];
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 4; ++col)
                G[r][col] = F[r][0] * b.L[0][col] + F[r][1] * b.L[1][col] + F[r][2] * b.L[2][col] + F[r][3] * b.L[3][col];
        RE::NiTransform m;  // bone, model space (NIF units)
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 3; ++col) m.rotate.entry[r][col] = G[r][col];
        m.rotate = Orthonormal(m.rotate);
        m.translate = RE::NiPoint3{G[0][3], G[1][3], G[2][3]} * kModelUnits;
        m.scale = 1.0f;
        // every entry finite and a real rotation (a degenerate triangle gives garbage): else keep the pose, start over
        bool sane = std::isfinite(m.translate.x) && std::isfinite(m.translate.y) && std::isfinite(m.translate.z);
        for (int r = 0; r < 3 && sane; ++r)
            for (int col = 0; col < 3 && sane; ++col) sane = std::isfinite(m.rotate.entry[r][col]);
        if (sane) {
            const auto& e = m.rotate.entry;
            const float det = e[0][0] * (e[1][1] * e[2][2] - e[1][2] * e[2][1]) - e[0][1] * (e[1][0] * e[2][2] - e[1][2] * e[2][0]) +
                              e[0][2] * (e[1][0] * e[2][1] - e[1][1] * e[2][0]);
            sane = det > 0.5f && det < 1.5f;
        }
        if (!sane) {
            c.live = false;  // something blew up: start over next step
            continue;
        }
        const int p = g.parent[b.joint];
        auto* node = g.joints[b.joint];
        node->local = p >= 0 ? g.model[p].Invert() * m : m;
        g.model[b.joint] = m;
    }
}

// One frame of a loaded setup on its model (root: the node its joints hang under), after the pose went onto the
// nodes. Shared by Link (Simulate) and Epona (src/epona_horse.inl).
// follow: 0 = the cloth feels all of the model's movement (OoT's own numbers), 1 = none of it (moves rigidly with
// the root; the pose's own swings and gravity still act). Moves free particles (and their previous positions, so no
// velocity is added) by that share of the root's change since last frame, rotation included.
bool Run(State& g, RE::NiNode* root, float dt, float follow = 0.0f) {
    if (!g.ok || !root) return false;
    // a fresh model (age switch, reload): let its pose settle a few frames before the cloth starts
    if (g.settle < 10) {
        ++g.settle;
        g.haveLastRoot = false;
        return true;
    }
    const RE::NiTransform rootW = root->world;
    const RE::NiTransform rootInv = rootW.Invert();
    const float u = kModelUnits * rootW.scale;  // world units per OoT metre
    if (g.haveLastRoot && follow > 0.0f && (rootW.translate - g.lastRoot.translate).Length() < 2.0f * u) {
        const RE::NiTransform D = rootW * g.lastRoot.Invert();
        const float f = std::min(follow, 1.0f);
        for (auto& c : g.cloths) {
            if (!c.live || c.x.size() != c.parts.size()) continue;
            for (std::size_t i = 0; i < c.parts.size(); ++i) {
                if (c.parts[i].im <= 0.0f) continue;
                c.x[i] += (D * c.x[i] - c.x[i]) * f;
                c.prev[i] += (D * c.prev[i] - c.prev[i]) * f;
            }
        }
    }
    g.lastRoot = rootW;
    g.haveLastRoot = true;
    constexpr float kStep = 1.0f / 60.0f;
    g.acc = std::min(g.acc + std::clamp(dt, 0.0f, 0.25f), 4.0 * kStep);
    RebuildModel(g);
    int steps = 0;
    while (g.acc >= kStep) {
        g.acc -= kStep;
        ++steps;
    }
    for (auto& c : g.cloths) {
        if (!g.firstStepLogged && steps > 0) spdlog::info("cloth: first step: {} {}", g.label, c.name);  // a crash names the piece
        for (int s = 0; s < steps; ++s) StepCloth(g, c, rootW, kStep, u);
        if (c.live) {
            ApplyBones(g, c, rootInv);
            RebuildModel(g);  // later pieces (the skirt after the belt) and their skin see this piece's bones
        }
    }
    if (steps > 0 && !g.firstStepLogged) {
        g.firstStepLogged = true;
        spdlog::info("cloth: first step done ({}, {} pieces)", g.label, g.cloths.size());
    }
    g.steps += static_cast<std::uint64_t>(steps);
    RE::NiUpdateData update{};
    root->Update(update);
    if (g.steps < g.lastLog) g.lastLog = 0;  // reloaded: the count started over
    if (g.steps - g.lastLog >= 3600) {
        g.lastLog = g.steps;
        spdlog::info("cloth: {} steps of OoT's {} cloth ({} pieces)", g.steps, g.label, g.cloths.size());
    }
    return true;
}


// Runs after the pose (and its overlays) went onto the nodes. False: not loaded, the old springs run instead.
bool Simulate(float dt, bool poseValid) {
    (void)poseValid;
    if (!g_settings.clothOoT || !g_link.root) return false;
    if (!g.tried || g.child != g_linkChild || g.boundRoot != g_link.root.get() || g.jointCount != g_link.joints.size()) {
        Load(g_linkChild);
    }
    if (!g.ok) return false;
    // walking (and standing): the cloth mostly rides along with Link; running: less; past running speed (sprint): OoT's
    // full swing. Smoothed so starting / stopping doesn't pop.
    const float run = g_settings.runSpeed;
    const float walkTop = 0.45f * run, sprintFrom = 1.15f * run;
    float want;
    if (g_linkSpeed <= walkTop) {
        want = g_settings.clothWalkFollow;
    } else if (g_linkSpeed <= run) {
        want = std::lerp(g_settings.clothWalkFollow, g_settings.clothRunFollow, (g_linkSpeed - walkTop) / (run - walkTop));
    } else {
        want = std::lerp(g_settings.clothRunFollow, 0.0f, std::clamp((g_linkSpeed - run) / (sprintFrom - run), 0.0f, 1.0f));
    }
    g.follow += (want - g.follow) * std::min(1.0f, std::clamp(dt, 0.0f, 0.25f) * 5.0f);
    return Run(g, g_link.root.get(), dt, g.follow);
}

}  // namespace ootcloth
