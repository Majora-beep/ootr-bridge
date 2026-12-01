// The bomb's red fuse glow and its OoT-style explosion (user, 2026-11-30: "for stuff like the bomb flashing, it should be
// a proper red glow, light source style, it should also have a custom explosion, similar to the one in oot if not a
// direct port"; "explosions should also be a light source"). Included by plugin.cpp after item_models.inl, inside the
// anonymous namespace.
//
// Models: tools/export_bomb_fx.py (the remake's own explosion flipbooks, Wpn_Explosion_Base_00's textures):
//   meshes\oot\fx\bomb_explosion.nif  nodes Flash, Fire (Fire_00..11), Smoke (Smoke_00..14), Ring; 1 m quads facing +Z
//   meshes\oot\fx\bomb_glow.nif       Glow: the red halo round a flashing bomb
//   meshes\oot\fx\dekunut_flash.nif   Core, Star, Rays: the Deku Nut's burst (user, 2026-11-30: "port over the deku nut
//                                      effect and add it to the deku nut"), the remake's nut star and ray streaks
// Lights: NiPointLights registered with the world's ShadowSceneNode as dynamic shadowless lights (as Navi's light).
// The blast and the glow hang under Link's model root (g_link.root, where the bombs are drawn), placed in world space.
namespace bombfx {
using FxClock = std::chrono::steady_clock;

constexpr float kBlastSeconds = 1.40f;
constexpr const char* kBlastNif = "oot\\fx\\bomb_explosion.nif";
constexpr const char* kGlowNif = "oot\\fx\\bomb_glow.nif";

RE::BSEffectShaderMaterial* EffectMaterial(RE::NiAVObject* obj) {
    auto* geo = obj ? obj->AsGeometry() : nullptr;
    if (!geo) return nullptr;
    auto* fx = netimmerse_cast<RE::BSEffectShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get());
    return fx ? static_cast<RE::BSEffectShaderMaterial*>(fx->GetBaseMaterial()) : nullptr;
}

RE::NiPointLight* MakeLight(RE::NiNode* parent, const char* name) {
    auto* l = RE::NiPointLight::Create();
    if (!l) return nullptr;
    l->name = name;
    parent->AttachChild(l, true);
    auto& ld = l->GetLightRuntimeData();
    ld.ambient = {0.0f, 0.0f, 0.0f};
    ld.diffuse = {0.0f, 0.0f, 0.0f};
    ld.fade = 0.0f;
    return l;
}

RE::ShadowSceneNode* AddLight(RE::NiPointLight* l) {
    auto* ssn = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
    if (!ssn || !l) return nullptr;
    RE::ShadowSceneNode::LIGHT_CREATE_PARAMS p{};
    p.dynamic = true;
    p.shadowLight = false;
    p.portalStrict = false;
    p.affectLand = true;
    p.affectWater = true;
    p.neverFades = true;
    p.fov = 1.0472f;
    p.falloff = 1.0f;
    p.nearDistance = 5.0f;
    p.depthBias = 1.0f;
    p.sceneGraphIndex = 0;
    p.restrictedNode = nullptr;
    p.lensFlareData = nullptr;
    ssn->AddLight(l, p);
    return ssn;
}

void SetLight(RE::NiPointLight* l, float r, float g, float b, float radius, float strength) {
    if (!l) return;
    // keep the radius in world units whatever the parents' scale (Link's root may be scaled)
    const float ps = l->parent && l->parent->world.scale > 1e-4f ? l->parent->world.scale : 1.0f;
    l->local.scale = 1.0f / ps;
    auto& ld = l->GetLightRuntimeData();
    ld.diffuse = {r, g, b};
    ld.radius = {radius, radius, radius};
    l->SetLightAttenuation(radius);
    ld.fade = strength;
    bridgelight::Finish(l);  // True Light's inverse-square falloff (bridge_light.inl)
}

RE::NiPoint3 Eye() {
    auto* cam = RE::PlayerCamera::GetSingleton();
    if (cam && cam->cameraRoot) return cam->cameraRoot->world.translate;
    auto* p = RE::PlayerCharacter::GetSingleton();
    return p ? p->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 120.0f} : RE::NiPoint3{};
}

// ---- the fuse glow: a red light and halo on a flashing bomb, swelling in with each flash and dying away between

struct Glow {
    int id = 0;
    RE::NiPointer<RE::NiNode> host;  // the bomb's container node (item_models.inl)
    RE::NiPointer<RE::NiNode> halo;
    RE::BSEffectShaderMaterial* haloMat = nullptr;
    RE::NiPointer<RE::NiPointLight> light;
    RE::ShadowSceneNode* scene = nullptr;
    float level = 0.0f;
    FxClock::time_point last{};
};
std::vector<Glow> g_glows;

void DropGlow(int id) {
    for (auto it = g_glows.begin(); it != g_glows.end(); ++it) {
        if (it->id != id) continue;
        if (it->light && it->scene) it->scene->RemoveLight(it->light.get());
        if (it->host) {
            if (it->halo) it->host->DetachChild(it->halo.get());
            if (it->light) it->host->DetachChild(it->light.get());
        }
        g_glows.erase(it);
        return;
    }
}

// Every frame for each bomb drawn (node = its container, in Link's root frame; the NIF's up is +Y, the ball's centre
// `centreUp` units above the node's origin).
void BombGlow(int id, RE::NiNode* node, float level, float centreUp) {
    if (!node) return;
    auto it = std::find_if(g_glows.begin(), g_glows.end(), [id](const Glow& g) { return g.id == id; });
    if (it != g_glows.end() && it->host.get() != node) {
        DropGlow(id);
        it = g_glows.end();
    }
    if (it == g_glows.end()) {
        Glow g;
        g.id = id;
        g.host.reset(node);
        if (auto* halo = LoadModelCopy(kGlowNif)) {
            node->AttachChild(halo, true);
            g.halo.reset(halo);
            g.haloMat = EffectMaterial(halo->GetObjectByName("Glow"));
            halo->SetAppCulled(true);
        }
        if (auto* l = MakeLight(node, "OoTBridgeBombGlow")) {
            g.light.reset(l);
            l->local.translate = {0.0f, centreUp, 0.0f};
            g.scene = AddLight(l);
        }
        g.last = FxClock::now();
        g_glows.push_back(g);
        it = std::prev(g_glows.end());
    }
    it->last = FxClock::now();
    // the level is the ball's own red (item_models.inl UpdateBombs: a smooth pulse that grows with the fuse)
    it->level = std::clamp(level, 0.0f, 1.0f);
    const float k = it->level;
    SetLight(it->light.get(), 1.0f, 0.12f, 0.05f, 240.0f, 3.5f * k);   // 2026-12-01: "turn down the glow radius" (was 450)
    if (it->halo) {
        it->halo->SetAppCulled(k < 0.02f);
        if (k >= 0.02f) {
            it->halo->local.translate = {0.0f, centreUp, 0.0f};
            const RE::NiPoint3 at = node->world * it->halo->local.translate;
            it->halo->local.rotate = node->world.rotate.Transpose() * NaviFaceCamera(at, Eye());
            it->halo->local.scale = 0.7f + 0.25f * k;  // the quad is 1 m: hugging the ball (was 1.1 + 0.5 k, 2026-12-01)
            if (it->haloMat) {
                it->haloMat->baseColor = {1.0f, 0.12f, 0.06f, 0.9f * k};
                it->haloMat->baseColorScale = 1.6f;
            }
        }
    }
}

// ---- the blast: flash, fireball, rolling smoke, ground ring, and an orange light that flares and dies

struct Blast {
    RE::NiPointer<RE::NiNode> node;  // the NIF copy, placed in the world (rotation = world axes)
    RE::NiAVObject *flash = nullptr, *fire = nullptr, *smoke = nullptr, *ring = nullptr;
    std::vector<RE::NiAVObject*> fireFrames, smokeFrames;
    std::vector<RE::BSEffectShaderMaterial*> fireMats;   // driven brighter than 1 while the fire is hot (2026-12-01)
    RE::BSEffectShaderMaterial *flashMat = nullptr, *ringMat = nullptr;
    RE::NiPointer<RE::NiPointLight> light;
    RE::ShadowSceneNode* scene = nullptr;
    RE::NiPoint3 at{};
    FxClock::time_point t0{};
};
std::vector<Blast> g_blasts;
RE::NiPointer<RE::NiNode> g_host;  // Link's root the blasts hang on (kept alive across a model rebuild)

void DropBlast(Blast& b) {
    if (b.light && b.scene) b.scene->RemoveLight(b.light.get());
    b.scene = nullptr;
    if (b.node && g_host) g_host->DetachChild(b.node.get());
    b.node.reset();
}

// ---- the Deku Nut's burst: a white-yellow core, the remake's star glint, rays bursting out, a bright white light

struct NutFlash {
    RE::NiPointer<RE::NiNode> node;
    RE::NiAVObject *core = nullptr, *star = nullptr, *rays = nullptr;
    RE::BSEffectShaderMaterial *coreMat = nullptr, *starMat = nullptr, *raysMat = nullptr;
    RE::NiPointer<RE::NiPointLight> light;
    RE::ShadowSceneNode* scene = nullptr;
    RE::NiPoint3 at{};
    FxClock::time_point t0{};
    float roll = 0.0f;  // the star's and rays' turn on the screen, random per burst
};
std::vector<NutFlash> g_nuts;
constexpr float kNutSeconds = 0.55f;
constexpr const char* kNutNif = "oot\\fx\\dekunut_flash.nif";

void DropNut(NutFlash& n) {
    if (n.light && n.scene) n.scene->RemoveLight(n.light.get());
    n.scene = nullptr;
    if (n.node && g_host) g_host->DetachChild(n.node.get());
    n.node.reset();
}

void ClearAll() {
    for (auto& n : g_nuts) DropNut(n);
    g_nuts.clear();
    for (auto& b : g_blasts) DropBlast(b);
    g_blasts.clear();
    std::vector<int> ids;
    for (auto& g : g_glows) ids.push_back(g.id);
    for (int id : ids) DropGlow(id);
}

// A blast at a world point (the bomb's position). False when the model is missing (item_tools.inl then uses Skyrim's).
bool SpawnBlast(const RE::NiPoint3& at) {
    if (!g_link.root) return false;
    if (g_host.get() != g_link.root.get()) {
        ClearAll();
        g_host = g_link.root;
    }
    auto* root = LoadModelCopy(kBlastNif);
    if (!root) {
        static bool warned = false;
        if (!warned) spdlog::warn("bomb fx: could not load meshes\\{} - Skyrim's explosion instead", kBlastNif);
        warned = true;
        return false;
    }
    Blast b;
    b.node.reset(root);
    b.at = at;
    b.t0 = FxClock::now();
    b.flash = root->GetObjectByName("Flash");
    b.fire = root->GetObjectByName("Fire");
    b.smoke = root->GetObjectByName("Smoke");
    b.ring = root->GetObjectByName("Ring");
    b.flashMat = EffectMaterial(root->GetObjectByName("FlashQuad"));
    b.ringMat = EffectMaterial(root->GetObjectByName("RingQuad"));
    char nm[16];
    for (int k = 0; k < 12; ++k) {
        std::snprintf(nm, sizeof(nm), "Fire_%02d", k);
        b.fireFrames.push_back(root->GetObjectByName(nm));
    }
    for (int k = 0; k < 15; ++k) {
        std::snprintf(nm, sizeof(nm), "Smoke_%02d", k);
        b.smokeFrames.push_back(root->GetObjectByName(nm));
    }
    for (auto* f : b.fireFrames) {
        if (f) f->SetAppCulled(true);
        if (auto* fm = EffectMaterial(f)) b.fireMats.push_back(fm);
    }
    for (auto* f : b.smokeFrames)
        if (f) f->SetAppCulled(true);
    g_host->AttachChild(root, true);
    if (auto* l = MakeLight(root, "OoTBridgeBlastLight")) {
        b.light.reset(l);
        l->local.translate = {0.0f, 0.0f, 60.0f};
        b.scene = AddLight(l);
    }
    g_blasts.push_back(b);
    spdlog::info("bomb fx: blast at ({:.0f}, {:.0f}, {:.0f})", at.x, at.y, at.z);
    return true;
}

// A Deku Nut burst at a world point. False when the model is missing (item_tools.inl then uses Skyrim's flash).
bool SpawnNutFlash(const RE::NiPoint3& at) {
    if (!g_link.root) return false;
    if (g_host.get() != g_link.root.get()) {
        ClearAll();
        g_host = g_link.root;
    }
    auto* root = LoadModelCopy(kNutNif);
    if (!root) {
        static bool warned = false;
        if (!warned) spdlog::warn("bomb fx: could not load meshes\\{} - Skyrim's flash instead", kNutNif);
        warned = true;
        return false;
    }
    NutFlash n;
    n.node.reset(root);
    n.at = at;
    n.t0 = FxClock::now();
    n.core = root->GetObjectByName("Core");
    n.star = root->GetObjectByName("Star");
    n.rays = root->GetObjectByName("Rays");
    n.coreMat = EffectMaterial(root->GetObjectByName("CoreQuad"));
    n.starMat = EffectMaterial(root->GetObjectByName("StarQuad"));
    n.raysMat = EffectMaterial(root->GetObjectByName("RaysQuad"));
    static std::minstd_rand rng{0xDE7A};
    n.roll = std::uniform_real_distribution<float>(0.0f, 6.2832f)(rng);
    g_host->AttachChild(root, true);
    if (auto* l = MakeLight(root, "OoTBridgeNutLight")) {
        n.light.reset(l);
        n.scene = AddLight(l);
    }
    g_nuts.push_back(n);
    spdlog::info("bomb fx: deku nut burst at ({:.0f}, {:.0f}, {:.0f})", at.x, at.y, at.z);
    return true;
}

float EaseOut(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return 1.0f - (1.0f - x) * (1.0f - x);
}

// One sprite node: at a world point (relative to the blast's origin), turned to the camera, `size` metres across.
void Sprite(RE::NiAVObject* n, const RE::NiPoint3& rel, float sizeM, const RE::NiPoint3& blastWorld, const RE::NiPoint3& eye) {
    if (!n) return;
    n->local.translate = rel;
    n->local.rotate = NaviFaceCamera(blastWorld + rel, eye);  // the blast node's rotation is the world's
    n->local.scale = sizeM;
}

RE::NiMatrix3 RollZ(float a) {
    RE::NiMatrix3 m;
    const float c = std::cos(a), s = std::sin(a);
    m.entry[0][0] = c;    m.entry[0][1] = -s;   m.entry[0][2] = 0.0f;
    m.entry[1][0] = s;    m.entry[1][1] = c;    m.entry[1][2] = 0.0f;
    m.entry[2][0] = 0.0f; m.entry[2][1] = 0.0f; m.entry[2][2] = 1.0f;
    return m;
}

void NutFrame(const FxClock::time_point now, const RE::NiPoint3& eye, const RE::NiTransform& rw, float rs) {
    for (std::size_t i = 0; i < g_nuts.size();) {
        auto& n = g_nuts[i];
        const float t = std::chrono::duration<float>(now - n.t0).count();
        if (t >= kNutSeconds) {
            DropNut(n);
            g_nuts.erase(g_nuts.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        n.node->local.translate = itemmodels::WorldToRoot(n.at);
        n.node->local.rotate = rw.rotate.Transpose();
        n.node->local.scale = 1.0f / rs;
        const RE::NiMatrix3 face = NaviFaceCamera(n.at, eye);
        auto part = [&](RE::NiAVObject* o, RE::BSEffectShaderMaterial* m, float life, float size0, float size1,
                        float fadePow, float bright, float roll, float r, float g, float b) {
            if (!o) return;
            const float p = t / life;
            o->SetAppCulled(p >= 1.0f);
            if (p >= 1.0f) return;
            o->local.translate = {0.0f, 0.0f, 0.0f};
            o->local.rotate = face * RollZ(roll);
            o->local.scale = size0 + (size1 - size0) * EaseOut(p);
            if (m) {
                m->baseColor = {r, g, b, std::pow(1.0f - p, fadePow)};
                m->baseColorScale = bright;
            }
        };
        // OoT's nut: a white pop gone in a blink; the remake adds the star glint and the burst of rays
        part(n.rays, n.raysMat, 0.50f, 1.0f, 7.5f, 1.5f, 1.6f, n.roll + 0.35f * t, 1.0f, 0.97f, 0.8f);
        part(n.core, n.coreMat, 0.35f, 0.6f, 4.5f, 1.3f, 2.2f, 0.0f, 1.0f, 0.98f, 0.85f);
        part(n.star, n.starMat, 0.45f, 3.0f, 8.0f, 1.2f, 2.5f, n.roll + 0.6f * t, 1.0f, 1.0f, 0.92f);
        if (n.light) {
            const float p = std::clamp(t / 0.45f, 0.0f, 1.0f);
            const float rise = std::clamp(t / 0.03f, 0.0f, 1.0f);
            SetLight(n.light.get(), 1.0f, 0.96f, 0.82f, 1200.0f, 7.0f * rise * (1.0f - p) * (1.0f - p));
        }
        RE::NiUpdateData u{};
        n.node->Update(u);
        ++i;
    }
}

// Every frame (item_models.inl UpdateBombs): animate the blasts and nut bursts, drop finished ones.
void Frame() {
    if (!g_link.root) {
        if (!g_blasts.empty() || !g_glows.empty() || !g_nuts.empty()) ClearAll();
        g_host.reset();
        return;
    }
    if (g_host && g_host.get() != g_link.root.get()) {
        ClearAll();
        g_host.reset();
    }
    if (g_blasts.empty() && g_nuts.empty()) return;
    const auto now = FxClock::now();
    const RE::NiPoint3 eye = Eye();
    const auto& rw = g_link.root->world;
    const float rs = rw.scale > 1e-4f ? rw.scale : 1.0f;
    NutFrame(now, eye, rw, rs);
    for (std::size_t i = 0; i < g_blasts.size();) {
        auto& b = g_blasts[i];
        const float t = std::chrono::duration<float>(now - b.t0).count();
        if (t >= kBlastSeconds) {
            DropBlast(b);
            g_blasts.erase(g_blasts.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        // the blast node sits at the bomb in world axes and world scale (Link's root turn and scale undone)
        b.node->local.translate = itemmodels::WorldToRoot(b.at);
        b.node->local.rotate = rw.rotate.Transpose();
        b.node->local.scale = 1.0f / rs;
        constexpr float M = kModelUnits;  // units per metre in the NIF (and ~Skyrim's)
        // the flash: a white-yellow burst, out to ~9.5 m in a third of a second (2026-12-01: "looks kinda weak still" -
        // was 6.5 m at x2 for 0.28 s)
        if (b.flash) {
            const float p = t / 0.34f;
            b.flash->SetAppCulled(p >= 1.0f);
            if (p < 1.0f) {
                Sprite(b.flash, {0.0f, 0.0f, 0.7f * M}, 2.0f + 7.5f * EaseOut(p), b.at, eye);
                if (b.flashMat) {
                    b.flashMat->baseColor = {1.0f, 0.95f, 0.75f, std::pow(1.0f - p, 1.3f)};
                    b.flashMat->baseColorScale = 4.0f;
                }
            }
        }
        // the fireball: 12 frames at 20 fps, growing (the flipbook's fire fills about half its frame: ~2.5-3.5 m)
        {
            const int f = static_cast<int>(t * 20.0f);
            for (int k = 0; k < 12; ++k)
                if (b.fireFrames[k]) b.fireFrames[k]->SetAppCulled(k != f);
            if (f < 12) Sprite(b.fire, {0.0f, 0.0f, 1.1f * M}, 5.5f + 3.0f * (t / 0.6f), b.at, eye);
            const float hot = 2.2f - 1.2f * std::clamp(t / 0.6f, 0.0f, 1.0f);   // the fire glows (HDR) and cools
            for (auto* fm : b.fireMats) fm->baseColorScale = hot;
        }
        // the cloud after it: 15 frames at 12.5 fps from 0.08 s, growing and rising
        {
            const float ts = t - 0.08f;
            const int f = ts < 0.0f ? -1 : static_cast<int>(ts * 12.5f);
            for (int k = 0; k < 15; ++k)
                if (b.smokeFrames[k]) b.smokeFrames[k]->SetAppCulled(k != f);
            if (f >= 0 && f < 15) {
                const float p = ts / 1.2f;
                Sprite(b.smoke, {0.0f, 0.0f, (1.4f + 1.4f * p) * M}, 6.0f + 3.0f * p, b.at, eye);
            }
        }
        // the ring on the ground: out to 8 m across in under half a second
        if (b.ring) {
            const float p = t / 0.45f;
            b.ring->SetAppCulled(p >= 1.0f);
            if (p < 1.0f) {
                b.ring->local.translate = {0.0f, 0.0f, 4.0f};
                RE::NiMatrix3 flat;  // identity: the quad's XY is the world's ground plane
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c) flat.entry[r][c] = r == c ? 1.0f : 0.0f;
                b.ring->local.rotate = flat;
                b.ring->local.scale = 1.0f + 7.0f * EaseOut(p);
                if (b.ringMat) {
                    b.ringMat->baseColor = {1.0f, 0.8f, 0.45f, std::pow(1.0f - p, 1.2f)};
                    b.ringMat->baseColorScale = 1.8f;
                }
            }
        }
        // the light: a hard white-orange flare lighting the whole area, dying with the fire (2026-12-01: "needs to have a
        // bit of a stronger light source" - was radius 1100, strength 8 over 0.75 s)
        if (b.light) {
            const float p = std::clamp(t / 1.1f, 0.0f, 1.0f);
            const float rise = std::clamp(t / 0.03f, 0.0f, 1.0f);
            SetLight(b.light.get(), 1.0f, 0.78f - 0.38f * p, 0.48f - 0.36f * p, 1900.0f * (0.8f + 0.2f * p),
                     24.0f * rise * std::pow(1.0f - p, 2.2f));
        }
        RE::NiUpdateData u{};
        b.node->Update(u);
        ++i;
    }
}
}  // namespace bombfx
