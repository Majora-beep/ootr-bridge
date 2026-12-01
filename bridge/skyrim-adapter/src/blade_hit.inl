// Sword hits from Link's actual blade, built the way Precision builds a weapon's attack collision (user, 2026-11-30:
// "the hitbox should be links actual weapon not a radius, thats what the mod precision is for", then "see how precision
// and the other mods i have do weapon and attack hitboxes? it should be exactly like that").
//
// Before: when OoT's sword hitbox went live, every actor within SwordReach inside a SwordArc cone in front of Link
// (SpinReach all around for a spin) took the hit at once, wherever the blade actually was.
//
// Of the user's mods only Precision makes attack hitboxes (Dynamic Combat Collision and Variadic Collision Dynamics size
// and push the bodies' character hulls; they make no attack collision). What Precision 2.0.4 does (ersh1/Precision
// src: AttackCollision.cpp, PrecisionHandler.cpp GetWeaponMeshLength / GetWeaponAttackLength / GetWeaponAttackRadius,
// Havok/ContactListener.cpp), and what this file does the same way for the sword in Link's hand (g_riderRight, the copy
// UpdateLinkGear draws on Weapon_L - Precision puts its capsule on the WEAPON node, which holds the weapon the same way):
//  - The capsule runs from the grip (the weapon model's origin) along the model's +Y. Its length is the weapon mesh's:
//    the combined model bound of its meshes, radius + |centre.y|, times the weapon's scale on the hand, times
//    fWeaponLengthMult (x fPlayerAttackLengthMult for the player, x fMountedAttackLengthMult mounted), never under
//    fMinWeaponLength x those. Its radius is fWeaponCapsuleRadius x the actor's scale x fPlayerAttackRadiusMult
//    (x fMountedAttackRadiusMult), never under fMinWeaponRadius.
//  - It lives fDefaultCollisionLifetime from the swing (x fDefaultCollisionLifetimePowerAttackMult for a power attack,
//    / weaponSpeedMult). Here the swing is OoT's hitbox going live, OoT's jump attack is the power attack (as plugin.cpp
//    maps it), and the capsule also lasts as long as OoT keeps its hitbox live (a spin's ~1 s: user, 2026-11-30, "the
//    spin and great spin should track the sword").
//  - It hits the bodies it touches: each actor's ragdoll / biped collision capsules (the skeleton's own Havok bodies,
//    the shapes Precision's contact listener reports), in the Havok world's place when that is current, else posed on
//    their bones. An actor with no such bodies is hit on its character capsule (an upright capsule its size), as
//    Precision does for "hittable" character controllers. Moving capsule: swept frame to frame in small steps.
//  - Each actor once per attack. Not hit: ghosts (i-frames); a humanoid jumping or in the air except on NPC Spine2 and
//    below it (bEnableJumpIframes); while Link is in combat (or fCombatStateLingerTime after), his teammates and summons
//    unless they are fighting him (bNoPlayerTeammateAttackCollision) and actors who are in combat but not hostile to him
//    (bNoNonHostileAttackCollision); actors in a killmove take no damage. uSweepAttackMode 1 caps the actors hit
//    (uMaxTargetsNoSweepAttack, uMaxTargetsSweepAttack for a sweep attack: here a spin); 0 (the default) has no cap.
//  - The numbers are read from the user's Precision MCM settings (MCM\Settings\Precision.ini, else its defaults in
//    MCM\Config\Precision\settings.ini, else Precision's built-in values), so the sword matches whatever Precision is set
//    to. Works the same without Precision installed (its default values).
//
// The Great Spin (user, 2026-11-30: "the damage area should be wherever the sword is at the time"): its extra reach is
// the capsule drawn out along the blade until its end is GreatSpinReach from Link, GreatSpinBand thick, swept with it. A
// body the real blade touches takes Skyrim's hit plus the Great Spin's magic; a body only the drawn-out part sweeps over
// takes the magic only (its extra damage is magic, user 2026-11-29).
// Not changed: grass and pots (grass_cut.inl, smash.inl: the reach cone); fists, the Deku Stick and the hammer (no blade
// model: the reach cone / their own code). No sword drawn as a model (ShowGear=0, a missing mesh): the reach cone too.
// INI [Combat]: BladeHitbox=1 (0 = the reach cone), BladeDebug=1 (a log line per frame of the sweep).
namespace bladehit {

using Clock = std::chrono::steady_clock;

// ---- Precision's settings (names as in its MCM settings.ini; defaults from Precision 2.0.4's settings.ini) ----
struct PrecisionCfg {
    float weaponLengthMult = 1.2f, weaponCapsuleRadius = 12.0f, minWeaponLength = 40.0f, minWeaponRadius = 1.0f;
    float lifetime = 0.3f, lifetimePowerMult = 1.8f;
    float playerLengthMult = 1.0f, playerRadiusMult = 1.5f, mountedLengthMult = 1.5f, mountedRadiusMult = 1.5f;
    std::uint32_t sweepMode = 0, maxTargetsNoSweep = 1, maxTargetsSweep = 0;
    bool noTeammate = true, noNonHostile = true, jumpIframes = true;
    float combatLinger = 3.0f;
    std::string source = "Precision's built-in defaults";
} g_pcfg;
bool g_pcfgLoaded = false;

void LoadPrecisionCfg() {
    g_pcfgLoaded = true;
    // MO2's virtual Data folder: the user's saved MCM values first, then the mod's own defaults
    for (const char* path : {"Data/MCM/Settings/Precision.ini", "Data/MCM/Config/Precision/settings.ini"}) {
        std::ifstream f(path);
        if (!f) continue;
        std::string line;
        int read = 0;
        while (std::getline(f, line)) {
            const auto eq = line.find('=');
            if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) continue;
            auto trim = [](std::string v) {
                const auto a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
                return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
            };
            const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
            try {
                auto num = [&](const char* k, float& out) {
                    if (key == k) out = std::stof(value), ++read;
                };
                auto u32 = [&](const char* k, std::uint32_t& out) {
                    if (key == k) out = static_cast<std::uint32_t>(std::stoul(value)), ++read;
                };
                auto flag = [&](const char* k, bool& out) {
                    if (key == k) out = std::stoi(value) != 0, ++read;
                };
                num("fWeaponLengthMult", g_pcfg.weaponLengthMult);
                num("fWeaponCapsuleRadius", g_pcfg.weaponCapsuleRadius);
                num("fMinWeaponLength", g_pcfg.minWeaponLength);
                num("fMinWeaponRadius", g_pcfg.minWeaponRadius);
                num("fDefaultCollisionLifetime", g_pcfg.lifetime);
                num("fDefaultCollisionLifetimePowerAttackMult", g_pcfg.lifetimePowerMult);
                num("fPlayerAttackLengthMult", g_pcfg.playerLengthMult);
                num("fPlayerAttackRadiusMult", g_pcfg.playerRadiusMult);
                num("fMountedAttackLengthMult", g_pcfg.mountedLengthMult);
                num("fMountedAttackRadiusMult", g_pcfg.mountedRadiusMult);
                u32("uSweepAttackMode", g_pcfg.sweepMode);
                u32("uMaxTargetsNoSweepAttack", g_pcfg.maxTargetsNoSweep);
                u32("uMaxTargetsSweepAttack", g_pcfg.maxTargetsSweep);
                flag("bNoPlayerTeammateAttackCollision", g_pcfg.noTeammate);
                flag("bNoNonHostileAttackCollision", g_pcfg.noNonHostile);
                flag("bEnableJumpIframes", g_pcfg.jumpIframes);
                num("fCombatStateLingerTime", g_pcfg.combatLinger);
            } catch (...) {
            }
        }
        g_pcfg.source = std::format("{} ({} values)", path, read);
        break;
    }
    spdlog::info("blade hitbox: Precision's settings from {}: length x{:.2f} (player x{:.2f}), min {:.0f}, radius {:.0f} "
                 "(player x{:.2f}), lifetime {:.2f} s (power x{:.2f}), sweep mode {} (max {} / {} sweep), no teammate {}, "
                 "no non-hostile {}, jump iframes {}, combat linger {:.1f} s",
                 g_pcfg.source, g_pcfg.weaponLengthMult, g_pcfg.playerLengthMult, g_pcfg.minWeaponLength,
                 g_pcfg.weaponCapsuleRadius, g_pcfg.playerRadiusMult, g_pcfg.lifetime, g_pcfg.lifetimePowerMult,
                 g_pcfg.sweepMode, g_pcfg.maxTargetsNoSweep, g_pcfg.maxTargetsSweep, g_pcfg.noTeammate,
                 g_pcfg.noNonHostile, g_pcfg.jumpIframes, g_pcfg.combatLinger);
}

// ---- the weapon capsule ----
struct Seg {
    RE::NiPoint3 a, b;
};

RE::NiNode* g_measured = nullptr;
float g_meshLength = 0.0f;  // Precision's GetWeaponMeshLength, model units

bool g_havePrev = false;
Seg g_prev{};  // last frame's capsule axis, world

bool g_active = false;
std::uint8_t g_kind = 0;
float g_lifetime = 0.3f;  // seconds
float g_radius = 18.0f;   // this attack's capsule radius, world units
Clock::time_point g_begin{}, g_lastLive{}, g_lastInCombat{};
std::vector<RE::FormID> g_struck;    // hit by the blade already this attack
std::vector<RE::FormID> g_magicked;  // the Great Spin's magic landed already this attack
int g_magicOnly = 0;
int g_frames = 0;
bool g_wallDone = false;  // this attack's blade struck a wall already (hit_fx.inl's sparks, once per attack)
float g_bestGap = 1e9f;  // closest the capsule came to a body it missed (log)
std::string g_bestName;

RE::NiNode* HeldBlade() {
    if (!g_settings.bladeHitbox || !g_riderRight.node || g_riderRight.kind != 1) return nullptr;
    auto* hand = LinkJoint(kSwordJoint);
    if (!hand || g_riderRight.host.get() != hand) return nullptr;
    return g_riderRight.node.get();
}

// NiBound_Combine: the smallest sphere round both.
void Combine(RE::NiPoint3& c, float& r, const RE::NiPoint3& c2, float r2) {
    const RE::NiPoint3 d = c2 - c;
    const float dist = d.Length();
    if (dist + r2 <= r) return;
    if (dist + r <= r2) {
        c = c2;
        r = r2;
        return;
    }
    const float nr = 0.5f * (dist + r + r2);
    if (dist > 1e-6f) c = c + d * ((nr - r) / dist);
    r = nr;
}

// Precision's GetWeaponMeshLength: the weapon's meshes' combined model bound, radius + |centre.y|, in model space.
void Measure(RE::NiNode* model) {
    g_measured = model;
    RE::NiUpdateData u{};
    model->Update(u);
    const auto& mw = model->world;
    const float inv = mw.scale > 1e-6f ? 1.0f / mw.scale : 1.0f;
    const RE::NiMatrix3 toModel = mw.rotate.Transpose();
    bool first = true;
    RE::NiPoint3 c{};
    float r = 0.0f;
    int meshes = 0;
    std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
        if (!o || o->GetAppCulled()) return;  // the hand copy's scabbard pieces are culled
        if (o->AsGeometry() && o->worldBound.radius > 0.0f) {
            const RE::NiPoint3 pc = toModel * (o->worldBound.center - mw.translate) * inv;
            const float pr = o->worldBound.radius * inv;
            if (first) {
                c = pc;
                r = pr;
                first = false;
            } else {
                Combine(c, r, pc, pr);
            }
            ++meshes;
        }
        if (auto* n = o->AsNode()) {
            for (auto& ch : n->GetChildren()) walk(ch.get());
        }
    };
    walk(model);
    g_meshLength = r + std::abs(c.y);
    spdlog::info("blade hitbox: weapon mesh {} meshes, bound centre ({:.1f}, {:.1f}, {:.1f}) radius {:.1f} -> mesh length "
                 "{:.1f} model units = {:.0f} Skyrim units on Link's hand",
                 meshes, c.x, c.y, c.z, r, g_meshLength, g_meshLength * mw.scale);
    g_havePrev = false;
}

float LengthMult(RE::PlayerCharacter* p) {
    return g_pcfg.weaponLengthMult * g_pcfg.playerLengthMult * (p && p->IsOnMount() ? g_pcfg.mountedLengthMult : 1.0f);
}
float AttackRadius(RE::PlayerCharacter* p) {
    const float mult = g_pcfg.playerRadiusMult * (p && p->IsOnMount() ? g_pcfg.mountedRadiusMult : 1.0f);
    return std::max(g_pcfg.weaponCapsuleRadius * (p ? p->GetScale() : 1.0f) * mult, g_pcfg.minWeaponRadius);
}

// The capsule's axis this frame: grip -> along the model's +Y, Precision's length.
bool CapsuleNow(RE::PlayerCharacter* p, Seg& out) {
    auto* model = HeldBlade();
    if (!model) {
        g_measured = nullptr;
        return false;
    }
    if (model != g_measured) Measure(model);
    const auto& mw = model->world;
    const float mult = LengthMult(p);
    const float length = g_meshLength > 0.0f ? std::max(g_meshLength * mw.scale * mult, g_pcfg.minWeaponLength * mult)
                                             : g_pcfg.minWeaponLength * mult;
    RE::NiPoint3 y = mw.rotate * RE::NiPoint3{0.0f, 1.0f, 0.0f};
    y.Unitize();
    out.a = mw.translate;
    out.b = mw.translate + y * length;
    return true;
}

// Squared distance between segments p1-q1 and p2-q2 (Ericson, Real-Time Collision Detection 5.1.9).
// c1 / c2: the closest points on each (hit_fx.inl's spark goes where the blade meets the body).
float SegSegDist2(const RE::NiPoint3& p1, const RE::NiPoint3& q1, const RE::NiPoint3& p2, const RE::NiPoint3& q2,
                  RE::NiPoint3* c1 = nullptr, RE::NiPoint3* c2 = nullptr) {
    const RE::NiPoint3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const float a = d1.Dot(d1), e = d2.Dot(d2), f = d2.Dot(r);
    float s = 0.0f, t = 0.0f;
    constexpr float kEps = 1e-6f;
    if (a <= kEps && e <= kEps) {
        if (c1) *c1 = p1;
        if (c2) *c2 = p2;
        return r.Dot(r);
    }
    if (a <= kEps) {
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = d1.Dot(r);
        if (e <= kEps) {
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = d1.Dot(d2), denom = a * e - b * b;
            s = denom > kEps ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    if (c1) *c1 = p1 + d1 * s;
    if (c2) *c2 = p2 + d2 * t;
    const RE::NiPoint3 diff = (p1 + d1 * s) - (p2 + d2 * t);
    return diff.Dot(diff);
}

// ---- the bodies it hits ----
struct Collider {
    RE::NiPoint3 a, b;  // world
    float r;
    const char* name;
    bool upperBody;  // NPC Spine2 or under it (Precision's jump i-frame node)
};

RE::NiPoint3 Hk(const RE::hkVector4& v) { return {v.quad.m128_f32[0], v.quad.m128_f32[1], v.quad.m128_f32[2]}; }

RE::NiMatrix3 HkRot(const RE::hkMatrix3& m) {  // Precision's HkMatrixToNiMatrix (Havok's columns)
    RE::NiMatrix3 n;
    const RE::hkVector4* col[3] = {&m.col0, &m.col1, &m.col2};
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) n.entry[r][c] = col[c]->quad.m128_f32[r];
    return n;
}

RE::NiMatrix3 QuatRot(const RE::hkQuaternion& q) {
    const float x = q.vec.quad.m128_f32[0], y = q.vec.quad.m128_f32[1], z = q.vec.quad.m128_f32[2],
                w = q.vec.quad.m128_f32[3];
    RE::NiMatrix3 m;
    m.entry[0][0] = 1 - 2 * (y * y + z * z); m.entry[0][1] = 2 * (x * y - z * w);     m.entry[0][2] = 2 * (x * z + y * w);
    m.entry[1][0] = 2 * (x * y + z * w);     m.entry[1][1] = 1 - 2 * (x * x + z * z); m.entry[1][2] = 2 * (y * z - x * w);
    m.entry[2][0] = 2 * (x * z - y * w);     m.entry[2][1] = 2 * (y * z + x * w);     m.entry[2][2] = 1 - 2 * (x * x + y * y);
    return m;
}

bool BipedLayer(RE::COL_LAYER l) {
    return l == RE::COL_LAYER::kBiped || l == RE::COL_LAYER::kBipedNoCC;
}

// One node's collision body as a capsule in world units (false: none, or not a body part).
bool NodeCollider(RE::NiAVObject* node, Collider& out) {
    auto* co = node->collisionObject.get();
    auto* bco = co ? skyrim_cast<RE::bhkCollisionObject*>(co) : nullptr;
    auto* rb = bco ? bco->GetRigidBody() : nullptr;
    auto* hrb = rb && rb->referencedObject ? static_cast<RE::hkpRigidBody*>(rb->referencedObject.get()) : nullptr;
    const RE::hkpShape* shape = hrb ? hrb->collidable.shape : nullptr;
    if (!shape || !BipedLayer(hrb->collidable.GetCollisionLayer())) return false;
    const float inv = RE::bhkWorld::GetWorldScaleInverse();
    // the body's place: posed on the node (with a bhkRigidBodyT's own offset); Havok's own when it agrees
    RE::NiMatrix3 rot = node->world.rotate;
    RE::NiPoint3 pos = node->world.translate;
    if (const auto* rtti = rb->GetRTTI(); rtti && rtti->GetName() && std::string_view(rtti->GetName()) == "bhkRigidBodyT") {
        const auto* t = reinterpret_cast<const RE::bhkRigidBodyT*>(rb);
        pos = pos + rot * (Hk(t->translation) * inv);
        rot = rot * QuatRot(t->rotation);
    }
    const auto& ht = hrb->motion.motionState.transform;
    const RE::NiPoint3 hpos = Hk(ht.translation) * inv;
    if ((hpos - pos).Length() < 40.0f) {
        pos = hpos;
        rot = HkRot(ht.rotation);
    }
    const auto type = shape->type;
    if (type == RE::hkpShapeType::kCapsule) {
        const auto* cap = static_cast<const RE::hkpCapsuleShape*>(shape);
        out.a = pos + rot * (Hk(cap->vertexA) * inv);
        out.b = pos + rot * (Hk(cap->vertexB) * inv);
        out.r = cap->radius * inv;
        return true;
    }
    if (type == RE::hkpShapeType::kSphere) {
        out.a = out.b = pos;
        out.r = static_cast<const RE::hkpConvexShape*>(shape)->radius * inv;
        return true;
    }
    // other shapes (boxes, convex hulls): their bounding box as a capsule along its longest side
    RE::hkTransform id{};
    id.rotation.col0.quad.m128_f32[0] = id.rotation.col1.quad.m128_f32[1] = id.rotation.col2.quad.m128_f32[2] = 1.0f;
    RE::hkAabb box{};
    shape->GetAabbImpl(id, 0.0f, box);
    const RE::NiPoint3 lo = Hk(box.min) * inv, hi = Hk(box.max) * inv, ext = (hi - lo) * 0.5f, mid = (lo + hi) * 0.5f;
    if (ext.x <= 0.0f && ext.y <= 0.0f && ext.z <= 0.0f) return false;
    int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : ext.y >= ext.z ? 1 : 2;
    float e[3] = {ext.x, ext.y, ext.z};
    float sides[2];
    for (int i = 0, k = 0; i < 3; ++i)
        if (i != axis) sides[k++] = e[i];
    const float r = std::max(sides[0], sides[1]);
    RE::NiPoint3 half{};
    (&half.x)[axis] = std::max(0.0f, e[axis] - r);
    out.a = pos + rot * (mid - half);
    out.b = pos + rot * (mid + half);
    out.r = r;
    return true;
}

// The actor's hit shapes: its ragdoll / biped bodies, or its character capsule when it has none.
void CollidersOf(RE::Actor* actor, std::vector<Collider>& out) {
    out.clear();
    auto* root = actor->Get3D(false);
    if (root) {
        std::function<void(RE::NiAVObject*, bool)> walk = [&](RE::NiAVObject* o, bool upper) {
            if (!o) return;
            if (!upper && o->name == "NPC Spine2 [Spn2]") upper = true;
            Collider c{};
            if (o->collisionObject && NodeCollider(o, c)) {
                c.name = o->name.c_str();
                c.upperBody = upper;
                out.push_back(c);
            }
            if (auto* n = o->AsNode()) {
                for (auto& ch : n->GetChildren()) walk(ch.get(), upper);
            }
        };
        walk(root, false);
    }
    if (out.empty()) {  // Precision's "hittable character controller": an upright capsule the actor's size
        const auto bmin = actor->GetBoundMin(), bmax = actor->GetBoundMax();
        const float sc = actor->GetScale();
        const float height = std::max(20.0f, (bmax.z - bmin.z) * sc);
        const float r = std::clamp(0.5f * std::min(bmax.x - bmin.x, bmax.y - bmin.y) * sc, 10.0f, 150.0f);
        const RE::NiPoint3 p = actor->GetPosition();
        out.push_back({p + RE::NiPoint3{0, 0, r}, p + RE::NiPoint3{0, 0, std::max(r, height - r)}, r, "character capsule",
                       true});
    }
}

// ---- Precision's target rules ----
bool TeammateOrSummon(RE::Actor* a, RE::PlayerCharacter* p) {
    if (a->IsPlayerTeammate()) return true;
    if (auto cmd = a->GetCommandingActor(); cmd && !a->IsHostileToActor(p)) {
        return cmd.get() == p || cmd->IsPlayerTeammate();
    }
    return false;
}

bool JumpIframes(RE::Actor* a) {
    if (!g_pcfg.jumpIframes || a->IsInRagdollState()) return false;
    auto* race = a->GetRace();
    if (!race || !race->bodyPartData || race->bodyPartData->GetFormID() != 0x1D) return false;  // humanoids only
    auto* cc = a->GetCharController();
    return cc && (cc->context.currentState == RE::hkpCharacterStateType::kJumping ||
                  cc->context.currentState == RE::hkpCharacterStateType::kInAir);
}

// Why Precision would not let this actor be hit by Link's attack now (nullptr: it can be).
const char* Excluded(RE::Actor* a, RE::PlayerCharacter* p, bool playerInCombat) {
    if (a->IsGhost()) {
        ootbehave::OnGhostSwing(a);  // a guard / an armoured back / a statue turns it (oot_behave.inl)
        return "a ghost (i-frames)";
    }
    if (playerInCombat && g_pcfg.noTeammate && TeammateOrSummon(a, p) &&
        a->GetActorRuntimeData().currentCombatTarget.get().get() != p) {
        return "a teammate";
    }
    if (g_pcfg.noNonHostile && a->IsInCombat() && !a->IsHostileToActor(p)) return "in combat, not hostile to Link";
    return nullptr;
}

// ---- the attack ----
static constexpr const char* kKinds[] = {"attack", "slash", "stab", "spin attack", "jump attack"};

// Every OoT sword hitbox going live (plugin.cpp OoTSwordHit): Precision's attack collision on the sword from now on.
bool Begin(RE::PlayerCharacter* player, std::uint8_t kind) {
    if (!g_pcfgLoaded) LoadPrecisionCfg();
    Seg s{};
    if (!player || !CapsuleNow(player, s)) return false;
    g_active = true;
    g_kind = kind;
    g_begin = g_lastLive = Clock::now();
    g_struck.clear();
    g_magicked.clear();
    g_magicOnly = 0;
    g_frames = 0;
    g_wallDone = false;
    g_bestGap = 1e9f;
    g_bestName.clear();
    g_radius = AttackRadius(player);
    // Precision's lifetime: the default, x the power attack mult (OoT's jump attack), / the weapon speed
    float speed = 1.0f;
    player->GetGraphVariableFloat("weaponSpeedMult", speed);
    if (speed <= 0.0f) speed = 1.0f;
    g_lifetime = g_pcfg.lifetime * (kind == ootbridge::guest_action::kJump ? g_pcfg.lifetimePowerMult : 1.0f) / speed;
    if (!g_havePrev) {
        g_prev = s;
        g_havePrev = true;
    }
    const bool great = kind == ootbridge::guest_action::kSpin && greatspin::Active();
    spdlog::info("blade hitbox: OoT {} hitbox live - attack capsule {:.0f} u long, {:.0f} u radius, {:.2f} s (and while "
                 "OoT's hitbox is live){}",
                 great ? "GREAT SPIN" : kKinds[kind < 5 ? kind : 0], (s.b - s.a).Length(), g_radius, g_lifetime,
                 great ? std::format("; its magic drawn out to {:.0f} u from Link, {:.0f} u radius", greatspin::SpinReach(),
                                     greatspin::Band())
                       : std::string());
    return true;
}

// magicOnly: only the Great Spin's drawn-out reach touched it (the real blade did not). contact / swing: where the blade
// met the body and which way it was moving (the hit effect, hit_fx.inl).
void Strike(RE::PlayerCharacter* player, RE::Actor* actor, const Collider& c, bool magicOnly,
            const RE::NiPoint3& contact = {}, const RE::NiPoint3& swing = {}) {
    const bool great = g_kind == ootbridge::guest_action::kSpin && greatspin::Active();
    const bool magicDone = std::find(g_magicked.begin(), g_magicked.end(), actor->GetFormID()) != g_magicked.end();
    if (magicOnly) {
        g_magicked.push_back(actor->GetFormID());
        ++g_magicOnly;
    } else {
        g_struck.push_back(actor->GetFormID());
        if (great) g_magicked.push_back(actor->GetFormID());
    }
    if (actor->IsInKillMove()) {
        spdlog::info("blade hitbox: {} is in a killmove (no damage, as Precision)", actor->GetName());
        return;
    }
    SwingScan scan;
    const float dist = (actor->GetPosition() - player->GetPosition()).Length();
    scan.nearest = std::format("{} ({}, {:.0f} u from Link)", actor->GetName(), c.name, dist);
    if (actor->IsHostileToActor(player)) {
        scan.hostile.emplace_back(actor, dist);
    } else {
        ++scan.neutral;
        scan.neutrals.emplace_back(actor, dist);
    }
    // the blade in a Great Spin: Skyrim's hit and the magic (kAll, nobody "outer"), unless its magic already landed
    const SwordHitPart part = magicOnly ? SwordHitPart::kMagic
                              : great && !magicDone ? SwordHitPart::kAll
                                                    : SwordHitPart::kBlade;
    if (!magicOnly) hitfx::ExpectHit(actor, contact);  // Skyrim's impact sounds muted here (ReplaceImpactSounds)
    OoTSwordHitScan(player, g_kind, scan, part,
                    std::format("{} on {} (frame {})", magicOnly ? "Great Spin's reach" : "blade", c.name, g_frames).c_str());
    if (!magicOnly) hitfx::OnBladeHit(actor, contact, swing, EngineMeleeHit() != nullptr);
}

void End(const char* why) {
    if (!g_active) return;
    g_active = false;
    const float ms = std::chrono::duration<float, std::milli>(Clock::now() - g_begin).count();
    if (g_struck.empty() && !g_magicOnly) {
        spdlog::info("blade hitbox: attack over ({}, {:.0f} ms, {} frames): the capsule touched nobody{}", why, ms,
                     g_frames,
                     g_bestName.empty() ? "" : std::format(" - closest {} ({:.0f} u short)", g_bestName, g_bestGap));
    } else {
        spdlog::info("blade hitbox: attack over ({}, {:.0f} ms, {} frames): {} hit by the blade{}", why, ms, g_frames,
                     g_struck.size(),
                     g_magicOnly ? std::format(", {} by the Great Spin's reach only", g_magicOnly) : std::string());
    }
}

// Every frame (MainThreadTick, after Link's gear moved).
void Tick(RE::PlayerCharacter* player, bool loaded, std::uint8_t actionFlags) {
    Seg cur{};
    if (!loaded || !player || !CapsuleNow(player, cur)) {
        g_havePrev = false;
        End("no blade");
        return;
    }
    if (!g_havePrev) {
        g_prev = cur;
        g_havePrev = true;
    }
    const auto now = Clock::now();
    if (player->IsInCombat()) g_lastInCombat = now;
    if (g_active) {
        if (actionFlags & ootbridge::guest_action_flags::kSwordLive) g_lastLive = now;
        const float since = std::chrono::duration<float>(now - g_begin).count();
        const float sinceLive = std::chrono::duration<float>(now - g_lastLive).count();
        const bool playerInCombat = std::chrono::duration<float>(now - g_lastInCombat).count() <= g_pcfg.combatLinger;
        ++g_frames;
        // sub-steps so a fast capsule can't jump over a body between two frames
        const float travel = std::max((cur.b - g_prev.b).Length(), (cur.a - g_prev.a).Length());
        const int steps = std::clamp(static_cast<int>(std::ceil(travel / 6.0f)), 1, 32);
        auto* lists = RE::ProcessLists::GetSingleton();
        if (!lists) {
            g_prev = cur;
            return;
        }
        const float length = (cur.b - cur.a).Length();
        // the Great Spin: the capsule drawn out along the blade until its end is GreatSpinReach from Link
        const bool great = g_kind == ootbridge::guest_action::kSpin && greatspin::Active();
        const RE::NiPoint3 centre = player->GetPosition();
        auto drawnOut = [&](const Seg& s) {
            RE::NiPoint3 dir = s.b - s.a;
            const float len = dir.Length();
            if (len < 1e-3f) return s.b;
            dir = dir / len;
            RE::NiPoint3 flat = s.a - centre;
            flat.z = 0.0f;
            return s.b + dir * std::max(0.0f, greatspin::SpinReach() - flat.Length() - len);
        };
        const RE::NiPoint3 prevFar = great ? drawnOut(g_prev) : g_prev.b, curFar = great ? drawnOut(cur) : cur.b;
        const float farLen = great ? (curFar - cur.a).Length() : 0.0f;
        // uSweepAttackMode 1: at most this many actors (a spin is the sweep attack); 0 = no cap
        const std::uint32_t cap = g_pcfg.sweepMode == 1
                                      ? (g_kind == ootbridge::guest_action::kSpin ? g_pcfg.maxTargetsSweep
                                                                                   : g_pcfg.maxTargetsNoSweep)
                                      : 0;
        std::vector<Collider> body;
        int touched = 0;
        for (auto& handle : lists->highActorHandles) {
            if (cap > 0 && g_struck.size() >= cap) break;
            auto ptr = handle.get();
            auto* actor = ptr.get();
            if (!actor || actor == player || actor->IsDead() || actor->IsDisabled() || !actor->Is3DLoaded()) continue;
            if (std::find(g_struck.begin(), g_struck.end(), actor->GetFormID()) != g_struck.end()) continue;
            const bool magicDone =
                std::find(g_magicked.begin(), g_magicked.end(), actor->GetFormID()) != g_magicked.end();
            const bool tryFar = great && !magicDone;
            const auto bmin = actor->GetBoundMin(), bmax = actor->GetBoundMax();
            const float size = std::max({bmax.x - bmin.x, bmax.y - bmin.y, bmax.z - bmin.z}) * actor->GetScale();
            if ((actor->GetPosition() - cur.a).Length() > (tryFar ? farLen : length) + travel + size + g_radius + 50.0f) {
                continue;
            }
            if (Excluded(actor, player, playerInCombat)) continue;
            CollidersOf(actor, body);
            const bool iframes = JumpIframes(actor);
            bool hit = false;
            const float farTravel = tryFar ? (curFar - prevFar).Length() : 0.0f;
            const int n = tryFar ? std::clamp(static_cast<int>(std::ceil(farTravel / 12.0f)), steps, 64) : steps;
            for (int i = 0; i <= n && !hit; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(n);
                const RE::NiPoint3 a = g_prev.a + (cur.a - g_prev.a) * t, b = g_prev.b + (cur.b - g_prev.b) * t;
                for (const auto& c : body) {
                    if (iframes && !c.upperBody) continue;  // jumping humanoids: only NPC Spine2 and up
                    const float reach = g_radius + c.r;
                    RE::NiPoint3 onBlade, onBody;
                    const float d2 = SegSegDist2(a, b, c.a, c.b, &onBlade, &onBody);
                    if (d2 <= reach * reach) {
                        // the spark on the body's surface, towards the blade
                        const RE::NiPoint3 out = onBlade - onBody;
                        const float ol = out.Length();
                        const RE::NiPoint3 contact = ol > 1e-3f ? onBody + out * (std::min(c.r, ol) / ol) : onBody;
                        Strike(player, actor, c, false, contact, (cur.b - g_prev.b) + (cur.a - g_prev.a) * 0.25f);
                        hit = true;
                        ++touched;
                        break;
                    }
                    if (tryFar) {  // past the tip: the Great Spin's drawn-out reach, its magic only
                        const RE::NiPoint3 f = prevFar + (curFar - prevFar) * t;
                        const float fr = greatspin::Band() + c.r;
                        if (SegSegDist2(b, f, c.a, c.b) <= fr * fr) {
                            Strike(player, actor, c, true);
                            hit = true;
                            ++touched;
                            break;
                        }
                    }
                    const float gap = std::sqrt(d2) - reach;
                    if (gap < g_bestGap) {
                        g_bestGap = gap;
                        g_bestName = std::format("{}'s {}", actor->GetName(), c.name);
                    }
                }
            }
        }
        // the blade striking a wall (the remake's RctHit_Ineffective_Ground_00, hit_fx.inl): the tip's path this frame
        // or the blade itself running into solid world collision; floors don't count (a slash grazing the ground in OoT
        // makes no sparks). Once per attack, and not after the blade found a body.
        if (!g_wallDone && touched == 0 && g_struck.empty() && g_settings.hitEffects && g_settings.wallSparks) {
            auto* cell = player->GetParentCell();
            if (auto* world = cell ? cell->GetbhkWorld() : nullptr) {
                RE::CFilter filter;
                player->GetCollisionFilterInfo(filter);
                const std::pair<RE::NiPoint3, RE::NiPoint3> rays[] = {{g_prev.b, cur.b}, {cur.a, cur.b}};
                for (const auto& [from, to] : rays) {
                    if ((to - from).Length() < 2.0f) continue;
                    RE::NiPoint3 normal{};
                    const float f = CastIgnoringActors(world, filter, from, to, nullptr, &normal);
                    if (f > 1.0f || std::abs(normal.z) > 0.7f) continue;
                    g_wallDone = true;
                    hitfx::OnWallHit(from + (to - from) * f + normal * 2.0f, normal);
                    break;
                }
            }
        }
        if (g_settings.bladeDebug) {
            spdlog::info("blade hitbox: frame {} at {:.0f} ms: grip ({:.0f}, {:.0f}, {:.0f}) end ({:.0f}, {:.0f}, {:.0f}), "
                         "moved {:.0f} u in {} steps, {} touched, OoT hitbox live {}",
                         g_frames, since * 1000.0f, cur.a.x, cur.a.y, cur.a.z, cur.b.x, cur.b.y, cur.b.z, travel, steps,
                         touched, (actionFlags & ootbridge::guest_action_flags::kSwordLive) != 0);
        }
        // over once Precision's lifetime has run out and OoT's hitbox is off (a little grace: the pose can trail the
        // flag); never longer than 2 s (a spin's hitbox is ~1 s)
        if ((since >= g_lifetime && sinceLive > 0.06f) || since > 2.0f) {
            End(since > 2.0f ? "2 s cap" : "lifetime over, OoT's hitbox off");
        }
    }
    g_prev = cur;
}

}  // namespace bladehit
