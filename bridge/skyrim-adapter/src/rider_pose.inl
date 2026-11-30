// ---- Riding: the remake's own rider clips on Link's model (user, 2026-11-29: "when riding a horse links riding
// animation doesnt fit the horse looks messed up and moves side to side on the horse") ------------------------------
// Included by plugin.cpp after mantle_pose.inl / swim_pose.inl (uses g_mantleAnims, the quaternion helpers, g_link and
// ApplyBindPose) and before the model update that calls rider::Pose in place of ApplySkyrimPose.
//
// Before, Link's model copied Skyrim's riding animation bone by bone (ApplySkyrimPose): Skyrim's rider is built for
// Skyrim's proportions and its own horse, so the OoT body sat wrong and swayed. Now, once Skyrim has him settled in the
// saddle (sit state kRidingMount; getting on and off stay Skyrim's), the model plays the remake's rider set
// (Player_Adult_02_H_Animation, baked into SKSE\Plugins\OoTBridgeLinkAnims.bin by tools/bake_link_anims.py):
//   Horse_Wait, Horse_Move_Gear_1/2/3/Top, Horse_Move_Back, Horse_Wait_Curve_L/R_Loop, Horse_Jump_Gear_Top,
//   Horse_Free_Fall_Ed. They have the same lengths as Epona's gaits (68/48/34/30 frames...): made to run in step.
// - On Epona with the remake's model (epona_horse.inl, another session's): Link plays the rider clip matching hers at
//   her phase, at her size, so his hips ride her saddle's bob exactly as in OoT.
// - On any other horse: the clip from how fast the horse moves (as epona_horse.inl picks hers), at the clip's speed.
// Placement: the clips put Link's Root ~1.8 m above the horse's ground point. The model is turned to the horse's heading
// and placed so the rest-pose Root sits on the saddle: Epona's (her rest Root at her size) or the Skyrim horse's
// SaddleBone (measured once per horse in the horse's own frame, so Skyrim's gait bob isn't added to the clip's).
// INI [Epona] EponaRiderClips, EponaRiderHeight, EponaRiderForward.

namespace eponahorse {
bool RiderSync(const RE::Actor* horse, const char*& clip, float& phase, bool& loop, float& size);  // plugin.cpp
}
namespace itemtools {
int MountedBowStage(float& since);  // item_tools.inl: 0 no bow, 1 held, 2 drawn, 3 just shot
}

namespace rider {

struct State {
    int clip = -1, prevClip = -1;
    float t = 0.0f, prevT = 0.0f, blend = 1.0f, rate = 1.0f;
    bool loop = true, prevLoop = true;
    RE::FormID horse = 0;
    bool saddleKnown = false;
    RE::NiPoint3 saddle{};  // the Skyrim horse's SaddleBone in its own frame: x right, y forward, z up (units)
    RE::NiPoint3 lastPos{};
    float lastYaw = 0.0f, speed = 0.0f, turn = 0.0f, airFor = 0.0f;
    bool posValid = false, active = false, synced = false;
    std::vector<int> jointOf;  // clip bone -> model joint
    std::size_t mapFor = 0;
    float restRoot[3]{0.0f, 1.8f, 0.12f};  // Horse_Wait frame 0 Root, OoT metres
    bool restKnown = false;
    Clock::time_point nextLog{};
    // a jump: Link's Root kept at most at its running height (Epona's bake cuts her own body's rise the same way: the
    // Skyrim horse does the real jump - 2026-11-29: "when jumping with epona link floats above saddle")
    std::unordered_map<int, float> jumpCap;  // clip -> highest Root y (model units) in its first 0.4 s
    // mounted combat overlay (the bow; the flinch when hit)
    int over = -1, prevOver = -1;
    float overT = 0.0f, prevOverT = 0.0f, overBlend = 1.0f, overW = 0.0f;
    bool overLoop = true, prevOverLoop = true;
    float lastHealth = -1.0f;
    Clock::time_point hurtAt{};
    int spineJoint = -2;
    // the overlay's bones: Spine_1 and everything under it (2026-11-29, user: "link is standing when shooting his bow on
    // horseback" - the remake's horseback bow clips straighten his legs and lift the Waist, up in the stirrups); legs,
    // Waist and Root stay the gait's, seated in step with Epona
    std::vector<char> upper;
    std::size_t upperFor = 0;
    float twist = 0.0f;
    int lastStage = 0;
} s;

float JumpCap(int ci) {
    if (auto it = s.jumpCap.find(ci); it != s.jumpCap.end()) return it->second;
    const auto& a = g_mantleAnims;
    const auto& c = a.clips[ci];
    float cap = 1e9f;
    const std::string_view n(c.name);
    if (a.rootBone >= 0 && (n.starts_with("Horse_Jump") || n.starts_with("Horse_Free_Fall"))) {
        cap = -1e9f;
        const auto nb = a.bones.size();
        const auto upTo = std::min<std::size_t>(c.frames, static_cast<std::size_t>(0.4f * c.fps) + 1);
        for (std::size_t f = 0; f < upTo; ++f) cap = std::max(cap, c.data[(f * nb + a.rootBone) * 8 + 1] * kModelUnits);
        if (n.starts_with("Horse_Free_Fall")) {  // no run-up in it: Horse_Wait's height
            const int w = a.Find("Horse_Wait");
            if (w >= 0) cap = a.clips[w].data[static_cast<std::size_t>(a.rootBone) * 8 + 1] * kModelUnits;
        }
    }
    s.jumpCap[ci] = cap;
    return cap;
}

int Find(const char* name) { return g_mantleAnims.Find(name); }

void Play(int c, bool loop, float rate, bool keepPhase) {
    if (c < 0) return;
    if (c == s.clip && loop == s.loop) {
        s.rate = rate;
        return;
    }
    float phase = 0.0f;
    if (keepPhase && s.clip >= 0) {
        const float d = g_mantleAnims.clips[s.clip].Duration();
        if (d > 0.0f) phase = std::fmod(s.t, d) / d;
    }
    s.prevClip = s.clip;
    s.prevT = s.t;
    s.prevLoop = s.loop;
    s.clip = c;
    s.loop = loop;
    s.rate = rate;
    s.t = phase * g_mantleAnims.clips[c].Duration();
    s.blend = s.prevClip >= 0 ? 0.0f : 1.0f;
}

// Epona's clip name -> Link's rider clip
const char* RiderClipFor(std::string_view epona) {
    if (epona.starts_with("Move_Gear_Top")) return "Horse_Move_Gear_Top";
    if (epona.starts_with("Move_Gear_3")) return "Horse_Move_Gear_3";
    if (epona.starts_with("Move_Gear_2")) return "Horse_Move_Gear_2";
    if (epona.starts_with("Move_Gear_1")) return "Horse_Move_Gear_1";
    if (epona.starts_with("Move_Back")) return "Horse_Move_Back";
    if (epona == "Wait_Curve_L_Loop") return "Horse_Wait_Curve_L_Loop";
    if (epona == "Wait_Curve_R_Loop") return "Horse_Wait_Curve_R_Loop";
    if (epona.starts_with("Jump")) return "Horse_Jump_Gear_Top";
    if (epona.starts_with("Free_Fall")) return "Horse_Free_Fall_Ed";
    return "Horse_Wait";
}

// Any other horse: pick from how it moves (speeds in Skyrim units a second)
void ChooseOwn(RE::Actor* horse, float dt) {
    s.airFor = horse->IsInMidair() ? s.airFor + dt : 0.0f;
    if (s.airFor > 0.2f) {
        Play(Find(s.speed > 250.0f ? "Horse_Jump_Gear_Top" : "Horse_Free_Fall_Ed"), false, 1.0f, false);
        return;
    }
    if (s.speed < -10.0f) {
        Play(Find("Horse_Move_Back"), true, std::clamp(-s.speed / 90.0f, 0.5f, 2.0f), false);
        return;
    }
    if (s.speed < 15.0f) {
        if (std::abs(s.turn) > 0.6f) {
            Play(Find(s.turn < 0.0f ? "Horse_Wait_Curve_L_Loop" : "Horse_Wait_Curve_R_Loop"), true, 1.0f, false);
            return;
        }
        Play(Find("Horse_Wait"), true, 1.0f, false);
        return;
    }
    const char* g = s.speed < 170.0f ? "Horse_Move_Gear_1" : s.speed < 330.0f ? "Horse_Move_Gear_2"
                    : s.speed < 560.0f ? "Horse_Move_Gear_3" : "Horse_Move_Gear_Top";
    Play(Find(g), true, 1.0f, true);
}

void Sample(int ci, float t, bool loop, std::size_t b, MQuat& q, RE::NiPoint3& p, bool& tracked) {
    const auto& c = g_mantleAnims.clips[ci];
    const auto nb = g_mantleAnims.bones.size();
    const float last = static_cast<float>(c.frames - 1);
    float ff = std::max(0.0f, t * c.fps);
    ff = loop && last > 0.0f ? std::fmod(ff, last) : std::min(ff, last);
    const auto f0 = static_cast<std::size_t>(ff);
    const auto f1 = std::min<std::size_t>(f0 + 1, c.frames - 1);
    const float u = ff - static_cast<float>(f0);
    const float* p0 = &c.data[(f0 * nb + b) * 8];
    const float* p1 = &c.data[(f1 * nb + b) * 8];
    tracked = p0[7] >= 0.0f;
    q = Nlerp({p0[3], p0[4], p0[5], p0[6]}, {p1[3], p1[4], p1[5], p1[6]}, u);
    p = {(p0[0] + (p1[0] - p0[0]) * u) * kModelUnits, (p0[1] + (p1[1] - p0[1]) * u) * kModelUnits,
         (p0[2] + (p1[2] - p0[2]) * u) * kModelUnits};
    if (static_cast<int>(b) == g_mantleAnims.rootBone) p.y = std::min(p.y, JumpCap(ci));
}

void Stop(const char* why) {
    if (!s.active) return;
    s.active = false;
    s.clip = s.prevClip = -1;
    spdlog::info("rider: Link's rider clips off ({})", why);
}

// In place of ApplySkyrimPose while Skyrim has Link settled on a horse. False: not riding (or no clips) - the caller
// poses him from Skyrim as before.
bool Pose(RE::PlayerCharacter* player, RE::NiNode* player3D, float dt) {
    RE::NiPointer<RE::Actor> mountPtr;
    const auto* st = player ? player->AsActorState() : nullptr;
    const bool riding = player && player3D && !g_linkChild && epona::C().riderClips && player->IsOnMount() &&
                        st && st->GetSitSleepState() == RE::SIT_SLEEP_STATE::kRidingMount &&
                        player->GetMount(mountPtr) && mountPtr;
    if (!riding || !LoadMantleAnims() || Find("Horse_Wait") < 0) {
        Stop(!riding ? "not riding" : "no rider clips in OoTBridgeLinkAnims.bin (rebuild it: tools/bake_link_anims.py)");
        return false;
    }
    RE::Actor* horse = mountPtr.get();
    const auto& a = g_mantleAnims;
    const auto nb = a.bones.size();
    dt = std::clamp(dt, 0.0f, 0.1f);

    if (!s.restKnown) {  // Horse_Wait's first Root: where the saddle is for the clips
        s.restKnown = true;
        const auto& c = a.clips[Find("Horse_Wait")];
        if (a.rootBone >= 0) {
            const float* r = &c.data[static_cast<std::size_t>(a.rootBone) * 8];
            for (int k = 0; k < 3; ++k) s.restRoot[k] = r[k];
        }
    }
    if (s.jointOf.size() != nb || s.mapFor != g_link.joints.size()) {
        s.mapFor = g_link.joints.size();
        s.jointOf.assign(nb, -1);
        for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
            const std::string_view jn(JointName(static_cast<std::uint32_t>(i)),
                                      strnlen(JointName(static_cast<std::uint32_t>(i)), ootbridge::kJointNameLen));
            for (std::size_t b = 0; b < nb; ++b) {
                if (s.jointOf[b] < 0 && a.bones[b] == jn) {
                    s.jointOf[b] = static_cast<int>(i);
                    break;
                }
            }
        }
    }
    if (s.horse != horse->GetFormID()) {
        s.horse = horse->GetFormID();
        s.saddleKnown = false;
        s.posValid = false;
    }
    if (!s.active) {
        s.active = true;
        s.clip = s.prevClip = -1;
        spdlog::info("rider: Link plays the remake's rider clips on {:08X}", horse->GetFormID());
    }

    // how the horse moves (for a horse without Epona's model)
    const auto hp = horse->GetPosition();
    const float yaw = horse->GetAngleZ();
    if (s.posValid && dt > 1e-4f) {
        const float dx = hp.x - s.lastPos.x, dy = hp.y - s.lastPos.y;
        float v = std::sqrt(dx * dx + dy * dy) / dt;
        if (v > 3000.0f) v = 0.0f;
        if (dx * std::sin(yaw) + dy * std::cos(yaw) < 0.0f) v = -v;
        float w = ootmap::WrapAngle(yaw - s.lastYaw);
        if (w > ootmap::kPi) w -= 2.0f * ootmap::kPi;
        s.speed += (v - s.speed) * Ease(dt, 0.12f);
        s.turn += (std::clamp(w / dt, -6.0f, 6.0f) - s.turn) * Ease(dt, 0.15f);
    }
    s.lastPos = hp;
    s.lastYaw = yaw;
    s.posValid = true;

    // the clip: Epona's, in step; else our own
    const char* eClip = nullptr;
    float ePhase = 0.0f, eSize = 1.0f;
    bool eLoop = true;
    const bool synced = eponahorse::RiderSync(horse, eClip, ePhase, eLoop, eSize);
    if (synced != s.synced) {
        s.synced = synced;
        spdlog::info("rider: {}", synced ? "in step with Epona's model" : "own gait choice (no Epona model on this horse)");
    }
    if (synced) {
        const int c = Find(RiderClipFor(eClip));
        if (c != s.clip) Play(c, eLoop, 1.0f, false);
        const float d = a.clips[s.clip].Duration();
        s.t = ePhase * d;  // her phase, his clip
        s.prevT += dt;
    } else {
        ChooseOwn(horse, dt);
        s.t += dt * s.rate;
        s.prevT += dt;
    }
    s.blend = std::min(1.0f, s.blend + dt / 0.25f);
    if (s.clip < 0) return false;

    // pose: bind, then the clip on every tracked bone (blended from the last clip for a quarter second)
    ApplyBindPose();
    const float w = Smooth01(s.blend);
    for (std::size_t b = 0; b < nb; ++b) {
        const int ji = s.jointOf[b];
        auto* node = ji >= 0 ? g_link.joints[ji] : nullptr;
        if (!node) continue;
        MQuat q;
        RE::NiPoint3 p;
        bool tracked = false;
        Sample(s.clip, s.t, s.loop, b, q, p, tracked);
        if (!tracked) continue;
        if (w < 1.0f && s.prevClip >= 0) {
            MQuat q0;
            RE::NiPoint3 p0;
            bool t0 = false;
            Sample(s.prevClip, s.prevT, s.prevLoop, b, q0, p0, t0);
            if (t0) {
                q = Nlerp(q0, q, w);
                p = p0 + (p - p0) * w;
            }
        }
        node->local.rotate = QuatToMat(q);
        node->local.translate = p;
    }

    // ---- mounted combat: the remake's horseback bow clips over the gait (all but Root, which keeps the gait's bob in
    // step with Epona), and the flinch when hit; the spine turned toward where the camera aims while drawing / shooting
    float since = 0.0f;
    const int stage = itemtools::MountedBowStage(since);
    if (stage != s.lastStage) {
        spdlog::info("rider: bow {}", stage == 0 ? "away" : stage == 1 ? "held" : stage == 2 ? "drawn" : "shot");
        s.lastStage = stage;
    }
    if (auto* av = player->AsActorValueOwner()) {
        const float h = av->GetActorValue(RE::ActorValue::kHealth);
        if (s.lastHealth >= 0.0f && h < s.lastHealth - 0.5f) s.hurtAt = Clock::now();
        s.lastHealth = h;
    }
    int want = -1;
    float wantT = 0.0f;
    bool wantLoop = true;
    const std::string_view gait = a.clips[s.clip].name;
    if (stage == 1) {
        want = Find(gait.find("Gear_Top") != std::string_view::npos ? "Pose_Horse_Bow_Gear_Top"
                    : gait.find("Gear_3") != std::string_view::npos ? "Pose_Horse_Bow_Gear_3" : "Pose_Horse_Bow");
        wantT = s.t;
    } else if (stage == 2) {
        const int st = Find("Horse_Bow_Attack_Charge_St");
        const float d = st >= 0 ? a.clips[st].Duration() : 0.0f;
        if (st >= 0 && since < d) {
            want = st;
            wantT = since;
            wantLoop = false;
        } else {
            want = Find("Horse_Bow_Attack_Charge");
            wantT = since - d;
        }
    } else if (stage == 3) {
        want = Find("Horse_Bow_Attack_Shoot");
        wantT = since;
        wantLoop = false;
    } else if (const int hurt = Find("Horse_Damage");
               hurt >= 0 && std::chrono::duration<float>(Clock::now() - s.hurtAt).count() < a.clips[hurt].Duration()) {
        want = hurt;
        wantT = std::chrono::duration<float>(Clock::now() - s.hurtAt).count();
        wantLoop = false;
    }
    if (want != s.over) {
        s.prevOver = s.over;
        s.prevOverT = s.overT;
        s.prevOverLoop = s.overLoop;
        s.overBlend = s.over >= 0 && want >= 0 ? 0.0f : 1.0f;
        s.over = want;
    }
    if (want >= 0) {
        s.overT = wantT;
        s.overLoop = wantLoop;
    }
    s.prevOverT += dt;
    s.overBlend = std::min(1.0f, s.overBlend + dt / 0.15f);
    s.overW += ((want >= 0 ? 1.0f : 0.0f) - s.overW) * Ease(dt, 0.1f);
    if (s.spineJoint == -2) {
        s.spineJoint = -1;
        for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
            const char* jn = JointName(static_cast<std::uint32_t>(i));
            if (std::string_view(jn, strnlen(jn, ootbridge::kJointNameLen)) == "Spine_1") s.spineJoint = static_cast<int>(i);
        }
    }
    if (s.upper.size() != nb || s.upperFor != s.mapFor) {
        s.upperFor = s.mapFor;
        s.upper.assign(nb, 0);
        const RE::NiAVObject* spine = s.spineJoint >= 0 ? g_link.joints[s.spineJoint] : nullptr;
        int count = 0;
        for (std::size_t b = 0; b < nb && spine; ++b) {
            const int ji = s.jointOf[b];
            for (const RE::NiAVObject* n = ji >= 0 ? g_link.joints[ji] : nullptr; n; n = n->parent) {
                if (n == spine) {
                    s.upper[b] = 1;
                    ++count;
                    break;
                }
            }
        }
        spdlog::info("rider: the bow clips move {} bones (Spine_1 and above){}", count,
                     spine ? "" : " - no Spine_1 joint, so none");
    }
    const int shown = s.over >= 0 ? s.over : s.prevOver;
    if (shown >= 0 && s.overW > 0.01f) {
        const float ow = Smooth01(s.overW), ob = Smooth01(s.overBlend);
        for (std::size_t b = 0; b < nb; ++b) {
            const int ji = s.jointOf[b];
            auto* node = ji >= 0 ? g_link.joints[ji] : nullptr;
            if (!node || !s.upper[b]) continue;
            MQuat q;
            RE::NiPoint3 pp;
            bool tracked = false;
            Sample(shown, s.over >= 0 ? s.overT : s.prevOverT, s.over >= 0 ? s.overLoop : s.prevOverLoop, b, q, pp, tracked);
            if (!tracked) continue;
            if (ob < 1.0f && s.over >= 0 && s.prevOver >= 0) {
                MQuat q0;
                RE::NiPoint3 p0;
                bool t0 = false;
                Sample(s.prevOver, s.prevOverT, s.prevOverLoop, b, q0, p0, t0);
                if (t0) {
                    q = Nlerp(q0, q, ob);
                    pp = p0 + (pp - p0) * ob;
                }
            }
            node->local.rotate = QuatToMat(Nlerp(MatToQuat(node->local.rotate), q, ow));
            node->local.translate = node->local.translate + (pp - node->local.translate) * ow;
        }
    }

    // placement, all in the horse's own 3D frame (2026-11-29 test: "link still moves side to side" - he was placed
    // from the horse's position and the player's heading while the model hangs under the player's 3D, which Skyrim
    // sways with its rider; now the model's local transform is worked out from the horse node's and the player node's
    // world transforms of the same moment, so the rider's sway cancels and he rides the horse frame like Epona does)
    auto* h3d = horse->Get3D(false);
    if (!h3d) return false;
    const RE::NiTransform H = h3d->world;
    const float hs = H.scale > 1e-4f ? H.scale : 1.0f;
    const float size = synced ? eSize : 1.0f;
    if (!synced && !s.saddleKnown) {
        s.saddleKnown = true;
        auto* sb = h3d->GetObjectByName("SaddleBone");
        if (sb) {
            s.saddle = H.Invert() * sb->world.translate;  // horse-local: x right, y forward, z up
            spdlog::info("rider: the horse's SaddleBone {:.0f} right, {:.0f} forward, {:.0f} up (horse frame)", s.saddle.x,
                         s.saddle.y, s.saddle.z);
        } else {
            s.saddle = RE::NiPoint3{-s.restRoot[0], s.restRoot[2], s.restRoot[1]} * (g_settings.scale / hs);
            spdlog::info("rider: no SaddleBone on the horse; Link's own saddle height ({:.0f} up)", s.saddle.z);
        }
    }
    // Epona's model hangs on the horse node turned OoT -> Skyrim, at her size: her rest Root spot in the horse frame
    RE::NiPoint3 sad = synced ? RE::NiPoint3{-s.restRoot[0], s.restRoot[2], s.restRoot[1]} * (kModelUnits * size / hs) : s.saddle;
    sad.y += epona::C().riderForward / hs;
    sad.z += epona::C().riderHeight / hs;
    const RE::NiPoint3 target = H * sad;

    auto* root = g_link.root.get();
    const RE::NiTransform& P = player3D->world;
    const float ps = P.scale > 1e-4f ? P.scale : 1.0f;
    // the model's rotation: the horse frame's, OoT x -> -x, y up -> z, z forward -> y, seen from the player's node
    RE::NiMatrix3 base;
    const float b[3][3] = {{-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}};
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) base.entry[r][k] = b[r][k];
    root->local.rotate = P.rotate.Transpose() * H.rotate * base;
    // where the rest-pose Root lands (the Root joint put at its rest spot for one update, through whatever nodes lie
    // between), then the model shifted so it lands on the saddle
    const int rj = a.rootBone >= 0 ? s.jointOf[a.rootBone] : -1;
    auto* rootJoint = rj >= 0 ? g_link.joints[rj] : nullptr;
    RE::NiUpdateData update{};
    root->local.translate = {0.0f, 0.0f, 0.0f};
    RE::NiPoint3 restAt = P.translate;
    if (rootJoint) {
        const RE::NiPoint3 clipT = rootJoint->local.translate;
        rootJoint->local.translate = {s.restRoot[0] * kModelUnits, s.restRoot[1] * kModelUnits, s.restRoot[2] * kModelUnits};
        root->Update(update);
        restAt = rootJoint->world.translate;
        rootJoint->local.translate = clipT;
    }
    root->local.translate = (P.rotate.Transpose() * (target - restAt)) * (1.0f / ps);
    root->Update(update);

    // drawing / shooting: Spine_1 turned (about the world's up) toward the camera's aim, at most ~80 degrees
    if (s.spineJoint == -2) {
        s.spineJoint = -1;
        for (std::size_t i = 0; i < g_link.joints.size(); ++i) {
            const char* jn = JointName(static_cast<std::uint32_t>(i));
            if (std::string_view(jn, strnlen(jn, ootbridge::kJointNameLen)) == "Spine_1") s.spineJoint = static_cast<int>(i);
        }
    }
    float wantTwist = 0.0f;
    if (stage >= 2) {
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot) {
            const auto& m = cam->cameraRoot->world.rotate;
            const float camYaw = std::atan2(m.entry[0][1], m.entry[1][1]);
            float rel = ootmap::WrapAngle(camYaw - std::atan2(H.rotate.entry[0][1], H.rotate.entry[1][1]));
            if (rel > ootmap::kPi) rel -= 2.0f * ootmap::kPi;
            wantTwist = std::clamp(rel, -1.4f, 1.4f);
        }
    }
    s.twist += (wantTwist - s.twist) * Ease(dt, 0.12f);
    if (s.spineJoint >= 0 && std::abs(s.twist) > 0.01f) {
        auto* sp = g_link.joints[s.spineJoint];
        if (sp && sp->parent) {
            // heading grows clockwise seen from above: a turn by +rel is -rel about +Z
            const float c = std::cos(-s.twist), sn = std::sin(-s.twist);
            RE::NiMatrix3 rz;
            rz.entry[0][0] = c;  rz.entry[0][1] = -sn; rz.entry[0][2] = 0.0f;
            rz.entry[1][0] = sn; rz.entry[1][1] = c;   rz.entry[1][2] = 0.0f;
            rz.entry[2][0] = 0.0f; rz.entry[2][1] = 0.0f; rz.entry[2][2] = 1.0f;
            sp->local.rotate = sp->parent->world.rotate.Transpose() * (rz * sp->world.rotate);
            sp->Update(update);
        }
    }

    const auto now = Clock::now();
    if (now >= s.nextLog) {
        s.nextLog = now + std::chrono::seconds(5);
        spdlog::info("rider: {} t {:.2f}{}, horse {:.0f} u/s, Root at ({:.0f}, {:.0f}, {:.0f})", a.clips[s.clip].name, s.t,
                     synced ? " (Epona's phase)" : "", s.speed, target.x, target.y, target.z);
    }
    return true;
}

}  // namespace rider
