// The remake's hit effects on Link's sword hits (user, 2026-12-01: "can your work on porting the hit effects from links
// attacks to skyrim"). Included by plugin.cpp after bomb_fx.inl (its lights, materials, Eye, EaseOut, RollZ) and before
// blade_hit.inl (which reports the hits), inside the anonymous namespace.
//
// The remake's Vfx3 emitter sets (romfs/Effect/static.vsetb; emitters and textures read from its PtclBin, see
// tools/export_hit_fx.py) and what plays here, at the point where the blade met the body:
//   RctHit_Damage_00             kDamage: spark streaks flying out (spark_after / _stop_unite / _stop_outer) and glowing
//                                chips (spark_chip), plus a small flash and light (OoT's hit mark has one)
//   RctHit_Damage_Lethal_00      kLethal (the hit killed it): more and bigger sparks, the star flares (flare_burst_add,
//                                flare_burst_center), the flare along the swing (flare_line_dir_bill) and a light
//   RctHit_Ineffective_Enemy_00  kGuard (Skyrim's hit was blocked): flash circle, four-point flare, lens ring, ripple
//   RctHit_Ineffective_Ground_00 kWall (the blade struck a wall): impact flare, glow, thin smoke, light
// Sounds: the remake's SE_ReactionHit_HitSword00 / _HitSwordCritical / _Mukou_Metal00 / _HitObj_Stone0x
// (tools/make_drop_sounds.py TOOLS "ReactionHit", played by itemtools::ToolSound). Skyrim's own impact (blood) still
// plays from its melee hit; its impact SOUNDS are muted round the blade's hits with ReplaceImpactSounds (user,
// 2026-12-01: "can you add an option to replace skyrim impact sounds with oot ones?"): every Skyrim impact sound goes
// through BGSImpactManager::PlayImpactDataSounds (ID 35317 / 36212; flesh hits, shield and weapon blocks, all from the
// impact data sets); hooked at its entry, a sound within 200 u of a blade hit's contact point (or of the target) in the
// 0.4 s after it is not played. Other impacts (arrows, footsteps, other fighters away from Link's target) are untouched.
// Model: meshes\oot\fx\sword_hit.nif (one node per sprite; the plugin moves, turns, scales, tints and fades them).
// Colours: the Vfx3 colours are not decoded; OoT's hit-mark colours as I remember them (white-yellow core, orange
// sparks; white-blue for a hit that does nothing).
//
// Which one: a blade hit is held for a frame (up to 0.12 s) until Skyrim's TESHitEvent for it arrives - blocked
// (kHitBlocked) = kGuard; then the target dead = kLethal, else kDamage. A swing with no Skyrim hit event (no engine
// melee hit: DoDamage only) resolves on the next frame. Hits by the Great Spin's drawn-out reach alone (its magic) and
// fists show nothing here.
// INI [Combat]: HitEffects=1 (0 = off), HitSounds=1 (the remake's hit sounds), ReplaceImpactSounds=1 (Skyrim's impact
// sounds muted on the blade's hits), WallSparks=1 (the blade striking a wall: sparks and the stone clink). All four are
// on the item menu's Settings tab too.
namespace hitfx {
using Clock = std::chrono::steady_clock;

constexpr const char* kNif = "oot\\fx\\sword_hit.nif";
enum class Kind : std::uint8_t { kDamage, kLethal, kGuard, kWall };
constexpr const char* kKindNames[] = {"hit", "killing blow", "no effect (blocked)", "wall"};

std::minstd_rand& Rng() {
    static std::minstd_rand rng{0x5A4D};
    return rng;
}
float Rnd(float a, float b) { return a + (b - a) * std::uniform_real_distribution<float>(0.0f, 1.0f)(Rng()); }
RE::NiPoint3 RndUnit() {
    for (;;) {
        RE::NiPoint3 v{Rnd(-1.0f, 1.0f), Rnd(-1.0f, 1.0f), Rnd(-1.0f, 1.0f)};
        const float l = v.Length();
        if (l > 0.05f && l <= 1.0f) return v / l;
    }
}
RE::NiPoint3 Unit(const RE::NiPoint3& v, const RE::NiPoint3& fallback = {0.0f, 0.0f, 1.0f}) {
    const float l = v.Length();
    return l > 1e-4f ? v / l : fallback;
}

// A quad's +Y along `axis`, its face turned to the eye as far as that allows (a streak seen from the side).
RE::NiMatrix3 AxialFace(const RE::NiPoint3& at, const RE::NiPoint3& axis, const RE::NiPoint3& eye) {
    const RE::NiPoint3 y = Unit(axis);
    RE::NiPoint3 z = eye - at;
    z = z - y * z.Dot(y);
    if (z.Length() < 1e-3f) {
        z = std::abs(y.z) < 0.9f ? RE::NiPoint3{0.0f, 0.0f, 1.0f} : RE::NiPoint3{1.0f, 0.0f, 0.0f};
        z = z - y * z.Dot(y);
    }
    z.Unitize();
    const RE::NiPoint3 x = y.Cross(z);
    RE::NiMatrix3 m;
    for (int r = 0; r < 3; ++r) {
        m.entry[r][0] = (&x.x)[r];
        m.entry[r][1] = (&y.x)[r];
        m.entry[r][2] = (&z.x)[r];
    }
    return m;
}

// One sprite of an effect: a node of the NIF copy, moving from the hit point in world units (the effect's node sits in
// world axes at world scale), alive `life` seconds after `delay`.
struct Sprite {
    RE::NiAVObject* node = nullptr;
    RE::BSEffectShaderMaterial* mat = nullptr;
    bool axial = false;          // a streak: +Y along its flight (or along `axis` if it doesn't move)
    RE::NiPoint3 pos{}, vel{}, axis{0.0f, 0.0f, 1.0f};
    float drag = 0.0f, grav = 0.0f;  // per second; units / s^2
    float delay = 0.0f, life = 0.2f;
    float size0 = 1.0f, size1 = 1.0f;  // metres across (the quads are 1 m long)
    bool ease = true;            // size eased out (else linear: flipbook frames that continue each other)
    float roll = 0.0f, spin = 0.0f;
    float a0 = 1.0f, a1 = 0.0f, fadePow = 1.5f, bright = 1.5f;
    float c0[3]{1.0f, 1.0f, 1.0f}, c1[3]{1.0f, 1.0f, 1.0f};
};

struct Fx {
    RE::NiPointer<RE::NiNode> node;
    RE::NiPoint3 at{};
    Clock::time_point t0{};
    float duration = 0.0f;
    std::vector<Sprite> sprites;
    RE::NiPointer<RE::NiPointLight> light;
    RE::ShadowSceneNode* scene = nullptr;
    float light0[3]{1.0f, 1.0f, 1.0f}, lightRadius = 0.0f, lightStrength = 0.0f, lightLife = 0.0f;
};
std::vector<Fx> g_fx;
RE::NiPointer<RE::NiNode> g_host;  // Link's root the effects hang on (as bomb_fx.inl's)
constexpr std::size_t kMaxFx = 12;

void Drop(Fx& f) {
    if (f.light && f.scene) f.scene->RemoveLight(f.light.get());
    f.scene = nullptr;
    if (f.node && g_host) g_host->DetachChild(f.node.get());
    f.node.reset();
}

void ClearAll() {
    for (auto& f : g_fx) Drop(f);
    g_fx.clear();
}

void Colour(Sprite& s, float r0, float g0, float b0, float r1, float g1, float b1) {
    s.c0[0] = r0, s.c0[1] = g0, s.c0[2] = b0;
    s.c1[0] = r1, s.c1[1] = g1, s.c1[2] = b1;
}

// ---- the effects, built from the remake's emitter sets

struct Builder {
    RE::NiNode* root;
    Fx& fx;
    Sprite* Add(const char* nodeName) {
        auto* n = root->GetObjectByName(nodeName);
        if (!n) return nullptr;
        Sprite s;
        s.node = n;
        s.mat = bombfx::EffectMaterial(root->GetObjectByName((std::string(nodeName) + "Quad").c_str()));
        fx.sprites.push_back(s);
        return &fx.sprites.back();
    }
};

// spark_after / spark_stop_*: streaks shooting out of the hit and stopping short; spark_chip: glowing chips falling
void Sparks(Builder& b, const RE::NiPoint3& swing, const RE::NiPoint3& toEye, int lines, int chips, float scale) {
    char nm[16];
    for (int k = 0; k < lines; ++k) {
        std::snprintf(nm, sizeof(nm), "Line_%02d", k);
        auto* s = b.Add(nm);
        if (!s) break;
        const bool after = k >= lines * 2 / 3;  // spark_after: a few slower ones a moment later
        const RE::NiPoint3 dir = Unit(swing * 0.55f + toEye * 0.35f + RndUnit());
        s->axial = true;
        s->vel = dir * (after ? Rnd(160.0f, 320.0f) : Rnd(380.0f, 760.0f)) * scale;
        s->axis = dir;
        s->drag = after ? 5.0f : 10.0f;
        s->delay = after ? Rnd(0.03f, 0.07f) : Rnd(0.0f, 0.015f);
        s->life = after ? Rnd(0.24f, 0.38f) : Rnd(0.15f, 0.28f);
        s->size0 = Rnd(0.45f, 0.75f) * scale;
        s->size1 = 0.15f * scale;
        s->fadePow = 1.2f;
        s->bright = 2.4f;
        Colour(*s, 1.0f, 0.97f, 0.85f, 1.0f, 0.55f, 0.15f);
    }
    for (int k = 0; k < chips; ++k) {
        std::snprintf(nm, sizeof(nm), "Chip_%02d", k);
        auto* s = b.Add(nm);
        if (!s) break;
        RE::NiPoint3 dir = Unit(swing * 0.4f + RndUnit());
        dir.z = std::abs(dir.z) * 0.8f + 0.2f;
        s->vel = Unit(dir) * Rnd(180.0f, 420.0f) * scale;
        s->drag = 2.5f;
        s->grav = 700.0f;
        s->delay = Rnd(0.0f, 0.03f);
        s->life = Rnd(0.30f, 0.55f);
        s->size0 = Rnd(0.07f, 0.13f) * scale;
        s->size1 = 0.03f * scale;
        s->roll = Rnd(0.0f, 6.2832f);
        s->spin = Rnd(-8.0f, 8.0f);
        s->fadePow = 1.0f;
        s->bright = 2.6f;
        Colour(*s, 1.0f, 0.88f, 0.45f, 1.0f, 0.45f, 0.10f);
    }
}

Sprite* Flare(Builder& b, const char* name, float life, float s0, float s1, float bright, float r, float g, float bl,
              float spin = 0.0f, float delay = 0.0f) {
    auto* s = b.Add(name);
    if (!s) return nullptr;
    s->life = life;
    s->delay = delay;
    s->size0 = s0;
    s->size1 = s1;
    s->bright = bright;
    s->roll = Rnd(0.0f, 6.2832f);
    s->spin = spin;
    Colour(*s, r, g, bl, r, g, bl);
    return s;
}

void Light(Fx& fx, float r, float g, float b, float radius, float strength, float life) {
    if (auto* l = bombfx::MakeLight(fx.node.get(), "OoTBridgeHitLight")) {
        fx.light.reset(l);
        fx.scene = bombfx::AddLight(l);
        fx.light0[0] = r, fx.light0[1] = g, fx.light0[2] = b;
        fx.lightRadius = radius;
        fx.lightStrength = strength;
        fx.lightLife = life;
    }
}

bool Spawn(Kind kind, const RE::NiPoint3& at, const RE::NiPoint3& swingDir) {
    if (!g_link.root) return false;
    if (g_host.get() != g_link.root.get()) {
        ClearAll();
        g_host = g_link.root;
    }
    auto* root = LoadModelCopy(kNif);
    if (!root) {
        static bool warned = false;
        if (!warned) spdlog::warn("hit fx: could not load meshes\\{} - no hit effects", kNif);
        warned = true;
        return false;
    }
    while (g_fx.size() >= kMaxFx) {  // a flurry of hits: the oldest go first
        Drop(g_fx.front());
        g_fx.erase(g_fx.begin());
    }
    // everything hidden; the effect shows the sprites it uses
    for (auto& child : root->GetChildren())
        if (child) child->SetAppCulled(true);
    Fx fx;
    fx.node.reset(root);
    fx.at = at;
    fx.t0 = Clock::now();
    g_host->AttachChild(root, true);
    fx.sprites.reserve(32);
    Builder b{root, fx};
    const RE::NiPoint3 swing = Unit(swingDir, {0.0f, 1.0f, 0.0f});
    const RE::NiPoint3 toEye = Unit(bombfx::Eye() - at);
    switch (kind) {
        case Kind::kDamage:  // RctHit_Damage_00
            Sparks(b, swing, toEye, 8, 6, 1.0f);
            Flare(b, "Add", 0.10f, 0.4f, 0.8f, 1.5f, 1.0f, 0.95f, 0.8f);
            Light(fx, 1.0f, 0.8f, 0.5f, 300.0f, 2.5f, 0.15f);
            break;
        case Kind::kLethal:  // RctHit_Damage_Lethal_00
            Sparks(b, swing, toEye, 12, 8, 1.3f);
            Flare(b, "Burst", 0.24f, 0.6f, 1.5f, 1.4f, 1.0f, 0.95f, 0.8f, 1.5f);
            Flare(b, "Add", 0.16f, 0.6f, 1.1f, 1.5f, 1.0f, 0.98f, 0.9f);
            if (auto* s = Flare(b, "Dir", 0.22f, 0.8f, 1.6f, 1.6f, 1.0f, 0.85f, 0.5f)) {
                s->axial = true;
                s->axis = swing;
            }
            Light(fx, 1.0f, 0.85f, 0.6f, 650.0f, 5.0f, 0.3f);
            break;
        case Kind::kGuard:  // RctHit_Ineffective_Enemy_00
            Flare(b, "Circle", 0.14f, 0.4f, 1.0f, 2.0f, 0.8f, 0.9f, 1.0f);
            Flare(b, "Star4", 0.20f, 0.8f, 1.6f, 2.2f, 0.9f, 0.95f, 1.0f, 3.0f);
            if (auto* s = Flare(b, "Lens", 0.26f, 0.3f, 1.5f, 1.6f, 0.7f, 0.85f, 1.0f)) s->fadePow = 1.0f;
            Flare(b, "Ripple", 0.32f, 0.4f, 1.4f, 1.2f, 0.85f, 0.92f, 1.0f, 0.0f, 0.03f);
            Light(fx, 0.7f, 0.8f, 1.0f, 300.0f, 3.0f, 0.15f);
            break;
        case Kind::kWall: {  // RctHit_Ineffective_Ground_00 (swingDir = the wall's normal here)
            Flare(b, "Impact", 0.18f, 0.5f, 1.3f, 2.0f, 1.0f, 0.92f, 0.75f);
            Flare(b, "Glow", 0.30f, 0.6f, 1.0f, 1.4f, 1.0f, 0.6f, 0.25f);
            // Smoke / Smoke_jet: Smoke_Thin's 8 frames at 16 fps, drifting off the wall and up
            constexpr float fd = 1.0f / 16.0f;
            const RE::NiPoint3 drift = swing * 30.0f + RE::NiPoint3{0.0f, 0.0f, 35.0f};
            const float roll = Rnd(0.0f, 6.2832f);
            char nm[16];
            for (int k = 0; k < 8; ++k) {
                std::snprintf(nm, sizeof(nm), "Smoke_%02d", k);
                auto* s = b.Add(nm);
                if (!s) break;
                s->delay = k * fd;
                s->life = fd;
                s->pos = swing * 6.0f + drift * (k * fd);
                s->vel = drift;
                s->size0 = 0.5f + 0.6f * (k / 8.0f);
                s->size1 = 0.5f + 0.6f * ((k + 1) / 8.0f);
                s->ease = false;
                s->roll = roll;
                s->a0 = 0.7f * (1.0f - k / 8.0f);
                s->a1 = 0.7f * (1.0f - (k + 1) / 8.0f);
                s->fadePow = 1.0f;
                s->bright = 1.0f;
            }
            Light(fx, 1.0f, 0.75f, 0.45f, 350.0f, 3.0f, 0.18f);
            break;
        }
    }
    for (const auto& s : fx.sprites) fx.duration = std::max(fx.duration, s.delay + s.life);
    fx.duration = std::max(fx.duration, fx.lightLife);
    g_fx.push_back(std::move(fx));
    return true;
}

// Every frame (bombfx::Frame's caller, after Link's model moved).
void Frame() {
    if (!g_link.root) {
        if (!g_fx.empty()) ClearAll();
        g_host.reset();
        return;
    }
    if (g_host && g_host.get() != g_link.root.get()) {
        ClearAll();
        g_host.reset();
    }
    if (g_fx.empty()) return;
    const auto now = Clock::now();
    const RE::NiPoint3 eye = bombfx::Eye();
    const auto& rw = g_link.root->world;
    const float rs = rw.scale > 1e-4f ? rw.scale : 1.0f;
    for (std::size_t i = 0; i < g_fx.size();) {
        auto& f = g_fx[i];
        const float t = std::chrono::duration<float>(now - f.t0).count();
        if (t >= f.duration) {
            Drop(f);
            g_fx.erase(g_fx.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        f.node->local.translate = itemmodels::WorldToRoot(f.at);
        f.node->local.rotate = rw.rotate.Transpose();
        f.node->local.scale = 1.0f / rs;
        for (auto& s : f.sprites) {
            const float tau = t - s.delay;
            const bool on = tau >= 0.0f && tau < s.life;
            s.node->SetAppCulled(!on);
            if (!on) continue;
            const float p = tau / s.life;
            // flight: drag slows it (v e^-kt), gravity pulls it down
            const float k = s.drag;
            const float travel = k > 1e-3f ? (1.0f - std::exp(-k * tau)) / k : tau;
            RE::NiPoint3 pos = s.pos + s.vel * travel;
            pos.z -= 0.5f * s.grav * tau * tau;
            const RE::NiPoint3 w = f.at + pos;
            if (s.axial) {
                RE::NiPoint3 v = s.vel * std::exp(-k * tau);
                v.z -= s.grav * tau;
                s.node->local.rotate = AxialFace(w, v.Length() > 1.0f ? v : s.axis, eye);
            } else {
                s.node->local.rotate = NaviFaceCamera(w, eye) * bombfx::RollZ(s.roll + s.spin * tau);
            }
            s.node->local.translate = pos;
            s.node->local.scale = s.size0 + (s.size1 - s.size0) * (s.ease ? bombfx::EaseOut(p) : p);
            if (s.mat) {
                const float a = std::pow(std::max(0.0f, s.a0 + (s.a1 - s.a0) * p), s.fadePow);
                s.mat->baseColor = {s.c0[0] + (s.c1[0] - s.c0[0]) * p, s.c0[1] + (s.c1[1] - s.c0[1]) * p,
                                    s.c0[2] + (s.c1[2] - s.c0[2]) * p, a};
                s.mat->baseColorScale = s.bright;
            }
        }
        if (f.light) {
            const float p = f.lightLife > 0.0f ? std::clamp(t / f.lightLife, 0.0f, 1.0f) : 1.0f;
            const float rise = std::clamp(t / 0.02f, 0.0f, 1.0f);
            bombfx::SetLight(f.light.get(), f.light0[0], f.light0[1], f.light0[2], f.lightRadius,
                             f.lightStrength * rise * (1.0f - p) * (1.0f - p));
        }
        RE::NiUpdateData u{};
        f.node->Update(u);
        ++i;
    }
}

// ---- which effect: Skyrim's verdict on the hit (TESHitEvent), then whether it killed

struct HitEv {
    RE::FormID target = 0;
    bool blocked = false;
    Clock::time_point at{};
};
std::mutex g_evMutex;
std::vector<HitEv> g_events;

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    static HitSink* Get() {
        static HitSink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->cause || !e->cause->IsPlayerRef()) return RE::BSEventNotifyControl::kContinue;
        // actors only: oif_hits.inl sends hits on objects (a burst of them must not push a blade's hit out of the list)
        if (!e->target->As<RE::Actor>()) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(g_evMutex);
        if (g_events.size() > 64) g_events.erase(g_events.begin());
        g_events.push_back({e->target->GetFormID(), e->flags.any(RE::TESHitEvent::Flag::kHitBlocked), Clock::now()});
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct Pending {
    RE::ActorHandle actor;
    RE::FormID id = 0;
    RE::NiPoint3 at{}, dir{};
    Clock::time_point t0{};
    int frames = 0;
    bool expectEvent = true;
    int mutedBefore = 0;  // g_muted when the hit landed (the log's count)
};
std::vector<Pending> g_pending;

// ---- Skyrim's impact sounds muted round the blade's hits (ReplaceImpactSounds) ----

using PlaySoundsFn = bool (*)(RE::BGSImpactManager*, RE::BGSImpactManager::ImpactSoundData&);
PlaySoundsFn g_playSoundsOrig = nullptr;
struct MuteZone {
    RE::NiPoint3 at, target;
    long long untilNs = 0;
};
std::mutex g_muteMutex;
std::vector<MuteZone> g_mute;
std::atomic<long long> g_muteUntilNs{0};
std::atomic<int> g_muted{0};
int g_muteBase = 0;  // g_muted at the last ExpectHit (main thread)
constexpr float kMuteRadius = 200.0f;
constexpr long long kMuteNs = 400'000'000;

// Any thread (impact sounds may be played off the main thread).
bool PlaySoundsHook(RE::BGSImpactManager* mgr, RE::BGSImpactManager::ImpactSoundData& d) {
    const long long now = NowNs();
    if (now < g_muteUntilNs.load(std::memory_order_relaxed)) {
        RE::NiPoint3 p{};
        bool have = false;
        if (d.position) {
            p = *d.position;
            have = true;
        } else if (d.objectToFollow) {
            p = d.objectToFollow->world.translate;
            have = true;
        }
        if (have) {
            std::lock_guard lock(g_muteMutex);
            for (const auto& z : g_mute) {
                if (now < z.untilNs && ((p - z.at).Length() < kMuteRadius || (p - z.target).Length() < kMuteRadius)) {
                    ++g_muted;
                    return false;
                }
            }
        }
    }
    return g_playSoundsOrig(mgr, d);
}

// blade_hit.inl, right before Skyrim's hit is applied: mute its impact sounds round this spot for a moment.
void ExpectHit(RE::Actor* actor, const RE::NiPoint3& at) {
    g_muteBase = g_muted.load();
    if (!g_settings.replaceImpactSounds || !g_settings.hitSounds || !g_playSoundsOrig || !actor) return;
    const long long now = NowNs();
    RE::NiPoint3 target = actor->GetPosition();
    target.z += 0.5f * (actor->GetBoundMax().z - actor->GetBoundMin().z) * actor->GetScale();
    std::lock_guard lock(g_muteMutex);
    std::erase_if(g_mute, [now](const MuteZone& z) { return now >= z.untilNs; });
    g_mute.push_back({at, target, now + kMuteNs});
    g_muteUntilNs.store(now + kMuteNs);
}

// SKSEPluginLoad (the trampoline exists). Always installed (the Settings tab can switch the option in game).
void InstallImpactSoundHook() {
    const std::uintptr_t fn = REL::RelocationID(35317, 36212).address();  // BGSImpactManager::PlayImpactDataSounds
    static constexpr std::uint8_t kPrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x08};  // mov [rsp+8], rbx (1.7.104)
    if (std::memcmp(reinterpret_cast<const void*>(fn), kPrologue, sizeof(kPrologue)) != 0) {
        spdlog::warn("hit fx: PlayImpactDataSounds doesn't start as expected (another mod hooks it?) - Skyrim's impact "
                     "sounds stay on Link's hits (ReplaceImpactSounds has no effect)");
        return;
    }
    auto& tr = SKSE::GetTrampoline();
    auto* stub = static_cast<std::uint8_t*>(tr.allocate(sizeof(kPrologue) + 14));
    std::memcpy(stub, kPrologue, sizeof(kPrologue));
    stub[5] = 0xFF;  // jmp [rip+0]
    stub[6] = 0x25;
    const std::uint32_t zero = 0;
    const std::uint64_t back = fn + sizeof(kPrologue);
    std::memcpy(stub + 7, &zero, 4);
    std::memcpy(stub + 11, &back, 8);
    g_playSoundsOrig = reinterpret_cast<PlaySoundsFn>(stub);
    tr.write_branch<5>(fn, PlaySoundsHook);
    spdlog::info("hit fx: Skyrim's impact sounds can be muted on Link's hits (PlayImpactDataSounds at SkyrimSE+{:X})",
                 fn - REL::Module::get().base());
}

void PlaySound(Kind kind) {
    if (!g_settings.hitSounds) return;
    static int stone = 0;
    static const char* const kStone[] = {"SE_ReactionHit_HitObj_Stone00", "SE_ReactionHit_HitObj_Stone01",
                                         "SE_ReactionHit_HitObj_Stone02"};
    switch (kind) {
        case Kind::kDamage: itemtools::ToolSound("SE_ReactionHit_HitSword00"); break;
        case Kind::kLethal: itemtools::ToolSound("SE_ReactionHit_HitSwordCritical"); break;
        case Kind::kGuard: itemtools::ToolSound("SE_ReactionHit_Mukou_Metal00"); break;
        case Kind::kWall: itemtools::ToolSound(kStone[stone++ % 3]); break;
    }
}

// blade_hit.inl: the blade touched `actor` at `at` while moving along `swingDir` (Skyrim's hit is being applied now).
void OnBladeHit(RE::Actor* actor, const RE::NiPoint3& at, const RE::NiPoint3& swingDir, bool engineHit) {
    if (!(g_settings.hitEffects || g_settings.hitSounds) || !actor) return;
    static bool sinkAdded = false;
    if (!sinkAdded) {
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESHitEvent>(HitSink::Get());
            sinkAdded = true;
        }
    }
    Pending p;
    p.actor = actor->GetHandle();
    p.id = actor->GetFormID();
    p.at = at;
    p.dir = swingDir;
    p.t0 = Clock::now() - std::chrono::milliseconds(5);  // an event sent during the hit call counts
    p.expectEvent = engineHit && sinkAdded;
    p.mutedBefore = g_muteBase;
    g_pending.push_back(p);
}

// blade_hit.inl: the blade struck a wall at `at` (normal: the wall's face).
void OnWallHit(const RE::NiPoint3& at, const RE::NiPoint3& normal) {
    if (!g_settings.wallSparks || !(g_settings.hitEffects || g_settings.hitSounds)) return;
    if (g_settings.hitEffects) Spawn(Kind::kWall, at, normal);
    PlaySound(Kind::kWall);
    spdlog::info("hit fx: the blade struck a wall at ({:.0f}, {:.0f}, {:.0f})", at.x, at.y, at.z);
}

// Every frame, before Frame(): settle the held hits.
void Resolve() {
    if (g_pending.empty()) return;
    const auto now = Clock::now();
    std::vector<HitEv> events;
    {
        std::lock_guard lock(g_evMutex);
        events = g_events;
    }
    for (std::size_t i = 0; i < g_pending.size();) {
        auto& p = g_pending[i];
        ++p.frames;
        const HitEv* ev = nullptr;
        for (const auto& e : events)
            if (e.target == p.id && e.at >= p.t0) ev = &e;
        const float waited = std::chrono::duration<float>(now - p.t0).count();
        if (!ev && (p.expectEvent ? waited < 0.12f : p.frames < 2)) {
            ++i;
            continue;
        }
        auto ptr = p.actor.get();
        auto* actor = ptr.get();
        Kind kind = Kind::kDamage;
        if (ev && ev->blocked) {
            kind = Kind::kGuard;
        } else if (actor && (actor->IsDead() || actor->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth) <= 0.0f)) {
            kind = Kind::kLethal;
        }
        if (g_settings.hitEffects) Spawn(kind, p.at, p.dir);
        PlaySound(kind);
        const int muted = g_muted.load() - p.mutedBefore;
        spdlog::info("hit fx: {} on {} at ({:.0f}, {:.0f}, {:.0f}){}{}", kKindNames[static_cast<int>(kind)],
                     actor ? actor->GetName() : "?", p.at.x, p.at.y, p.at.z,
                     ev ? "" : p.expectEvent ? " (no Skyrim hit event in 0.12 s)" : "",
                     g_settings.replaceImpactSounds ? std::format("; {} Skyrim impact sound(s) muted", muted) : std::string());
        g_pending.erase(g_pending.begin() + static_cast<std::ptrdiff_t>(i));
    }
    std::lock_guard lock(g_evMutex);
    std::erase_if(g_events, [&](const HitEv& e) { return std::chrono::duration<float>(now - e.at).count() > 1.0f; });
}

}  // namespace hitfx
