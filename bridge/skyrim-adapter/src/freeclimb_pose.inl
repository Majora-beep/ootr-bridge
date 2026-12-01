// ---- FreeClimb on Link's model: the remake's own wall climb (freeclimb_compat.inl) ---------------------------------
// Included by plugin.cpp after glide_pose.inl (needs swim::Overlay, g_mantleAnims, g_link, LinkJoint).
// The remake climbs walls with its Wall_Climb set (sampled into work/link_climb_anims.json with the mantle clips, baked by
// tools/bake_link_anims.py): Wall_Climb_Wait on the wall, Wall_Climb_Move_Slow_* / Move_Fast_* in eight directions
// (U UR R DR D DL L UL), Wall_Climb_Jump_* (hops), Wall_Climb_Ready (the catch) and Wall_Climb_Up_Ed (over the top).
// Their Root carries the climb (Slow_U 0.27 m a cycle, Fast_U 0.67 m, Jump 1.5 m, Up_Ed 2 m up and 0.4 m in); FreeClimb
// moves the player, so Root's translation is dropped and a move clip advances by the distance FreeClimb moved Link along
// the wall over the clip's own stride: hands and feet keep pace with the climb. Which clip: FreeClimb's slot from its
// log when it writes one, else its motion (direction, speed, a pull in over the top).
// Link's origin in these clips is at his feet with the wall just in front; FreeClimb keeps the player its own distance
// off the wall, so the model is moved along its facing until his hands (Weapon_L / Weapon_R) are on it
// (FreeClimbAutoWallGap, plus FreeClimbWallOffset).

namespace freeclimb {

enum Pick { kWait, kReady, kSlow, kFast, kHop, kUpEd, kFall };
constexpr const char* kDirName[8] = {"R", "UR", "U", "UL", "L", "DL", "D", "DR"};

struct PoseState {
    bool looked = false;
    int wait = -1, ready = -1, upEd = -1;
    int slow[8]{}, fast[8]{}, hop[8]{};  // per direction (hop: U/L/R/UL/UR; the down ones fall back to the nearest)
    int hopU2 = -1;                      // Wall_Climb_Jump_U_FootR: hops up alternate feet
    // playing
    int cur = -1, prev = -1;
    float tCur = 0.0f, tPrev = 0.0f, fade = 1.0f;
    Pick pick = kWait;
    int dir = 2;
    Clock::time_point pickedAt{}, lastPose{};
    float blend = 0.0f;
    float gap = 0.0f;  // the model's offset toward the wall (player-local units), eased
    bool hopFoot = false;
    std::uint64_t hopCount = 0;
    // over the top (Wall_Climb_Up_Ed): the clip's own rise and step carried on the model, against where the player is
    RE::NiPoint3 upStart{};       // the player when it began
    float upYaw = 0.0f, upHeight = 0.0f, upFwd = 0.0f;
    RE::NiPoint3 upOff{};         // the model's offset now (player-local units: x right, y forward, z up), eased
} p;

// FreeClimb's contextMantle: 1.87 s (its pack log), travel 63.5 u forward / 133.6 u up (configs\contextMantle.json).
constexpr float kFcMantleSeconds = 1.8666667f, kFcMantleFwd = 63.5f, kFcMantleUp = 133.6f;

// 2026-12-01 ("when getting to the top of an object while climbing, link appears at his original climb point before
// doing the animations that pulls him up and warping to the top"): FreeClimb plays most of its climb over the top on
// Skyrim's skeleton and moves the player up late, while the model played Up_Ed with Root's travel dropped - pulling
// himself up on the spot, then a jump. Now the model follows the clip's own Root rise and step, scaled to this ledge
// (its top found by a ray) and to FreeClimb's forward travel, minus however far FreeClimb has moved the player.
void StartTopOut() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    p.upStart = player->GetPosition();
    p.upYaw = player->GetAngleZ();
    p.upHeight = kFcMantleUp;
    p.upFwd = kFcMantleFwd;
    auto* cell = player->GetParentCell();
    if (auto* world = cell ? cell->GetbhkWorld() : nullptr) {
        RE::CFilter filter;
        player->GetCollisionFilterInfo(filter);
        const RE::NiPoint3 over{p.upStart.x + std::sin(p.upYaw) * 45.0f, p.upStart.y + std::cos(p.upYaw) * 45.0f, 0.0f};
        const float z0 = p.upStart.z + 260.0f, z1 = p.upStart.z + 20.0f;
        const float f = CastIgnoringActors(world, filter, {over.x, over.y, z0}, {over.x, over.y, z1});
        if (f <= 1.0f) p.upHeight = std::clamp(z0 + (z1 - z0) * f - p.upStart.z, 40.0f, 240.0f);
    }
    spdlog::info("freeclimb: over the top - Up_Ed carries Link {:.0f} u up, {:.0f} u in", p.upHeight, p.upFwd);
}

// The model offset for this frame's Up_Ed time (player-local units, before the parent's scale).
RE::NiPoint3 TopOutOffset() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || p.cur < 0 || p.cur != p.upEd) return {};
    const auto& c = g_mantleAnims.clips[p.cur];
    const RE::NiPoint3 r = MantleRootAt(c, p.tCur);  // metres, OoT axes: y up, z forward
    const float fu = c.rootMotion.y > 0.01f ? std::clamp(r.y / c.rootMotion.y, 0.0f, 1.0f) : 0.0f;
    const float ff = c.rootMotion.z > 0.01f ? std::clamp(r.z / c.rootMotion.z, 0.0f, 1.0f) : 0.0f;
    const RE::NiPoint3 target{p.upStart.x + std::sin(p.upYaw) * ff * p.upFwd, p.upStart.y + std::cos(p.upYaw) * ff * p.upFwd,
                              p.upStart.z + fu * p.upHeight};
    const RE::NiPoint3 d = target - player->GetPosition();
    const float yaw = player->GetAngleZ(), sy = std::sin(yaw), cy = std::cos(yaw);
    RE::NiPoint3 local{d.x * cy - d.y * sy, d.x * sy + d.y * cy, d.z};
    if (local.Length() > 300.0f) return {};  // not this climb any more (a teleport)
    return local;
}

void LookClips() {
    if (p.looked) return;
    p.looked = true;
    auto f = [](const std::string& n) { return g_mantleAnims.Find(n); };
    p.wait = f("Wall_Climb_Wait");
    p.ready = f("Wall_Climb_Ready");
    p.upEd = f("Wall_Climb_Up_Ed");
    for (int d = 0; d < 8; ++d) {
        p.slow[d] = f(std::string("Wall_Climb_Move_Slow_") + kDirName[d]);
        p.fast[d] = f(std::string("Wall_Climb_Move_Fast_") + kDirName[d]);
    }
    const int hu = f("Wall_Climb_Jump_U_FootL"), hl = f("Wall_Climb_Jump_L"), hr = f("Wall_Climb_Jump_R"),
              hul = f("Wall_Climb_Jump_UL"), hur = f("Wall_Climb_Jump_UR");
    p.hopU2 = f("Wall_Climb_Jump_U_FootR");
    const int hops[8] = {hr, hur, hu, hul, hl, hl, hu, hr};  // no downward hop clip: sideways / up stand in
    for (int d = 0; d < 8; ++d) p.hop[d] = hops[d];
    int missing = 0;
    for (int d = 0; d < 8; ++d) missing += (p.slow[d] < 0) + (p.fast[d] < 0);
    if (p.wait < 0 || missing) {
        spdlog::warn("freeclimb: the remake's Wall_Climb clips are missing from OoTBridgeLinkAnims.bin ({}{} move clips "
                     "missing) - re-run tools/bake_link_anims.py; FreeClimb's own pose shows instead",
                     p.wait < 0 ? "Wall_Climb_Wait, " : "", missing);
    } else {
        spdlog::info("freeclimb: Link's wall climb ready (Wall_Climb_Wait, 16 move clips, {} hops, Ready {}, Up_Ed {})",
                     (hu >= 0) + (hl >= 0) + (hr >= 0) + (hul >= 0) + (hur >= 0), p.ready >= 0 ? "yes" : "no",
                     p.upEd >= 0 ? "yes" : "no");
    }
}

bool ClipsOk() { return p.wait >= 0 && p.slow[2] >= 0; }

// The model is posed by OoT's stream plus this overlay (not retargeted from Skyrim's skeleton) while FreeClimb climbs.
bool OverlayWanted() { return g_cfg.ootClips && Climbing() && LoadMantleAnims() && (LookClips(), ClipsOk()); }
bool OverlayActive() { return p.blend > 0.0f; }

int Sector(float side, float up) {
    const float a = std::atan2(up, side);  // 0 = right, pi/2 = up
    int s = static_cast<int>(std::lround(a / (ootmap::kPi / 4.0f)));
    return ((s % 8) + 8) % 8;
}

// Its log's slot -> what to show (kWait = "read it from the motion")
// FreeClimb's log gives its motions as pack slot numbers (its "HKX pack slot=N file=..." lines, 2026-11-30)
std::string SlotName(const std::string& s) {
    if (s.empty() || !std::isdigit(static_cast<unsigned char>(s[0]))) return s;
    switch (std::atoi(s.c_str())) {
        case 1: return "hang";        case 2: return "up";           case 3: return "down";
        case 4: return "left";        case 5: return "right";        case 8: return "reach";
        case 9: return "hopLeft";     case 10: return "hopRight";    case 11: return "hopUp";
        case 15: return "drop";       case 16: return "jumpCatch";   case 18: return "dropBack";
        case 19: return "ledgeCatch"; case 20: case 25: case 26: return "runUp";
        case 21: case 34: case 36: return "runLeft";                case 22: case 35: return "runRight";
        case 23: return "runDiagonalLeft";                           case 24: return "runDiagonalRight";
        case 27: return "kickUp";     case 28: return "kickLeft";    case 29: return "kickRight";
        case 37: return "backFlipOut"; case 39: case 40: return "contextHopLeft";
        case 41: return "contextHopRight"; case 42: return "contextMantle";
        default: return "hang";
    }
}

Pick FromSlot(const std::string& raw, int& dir) {
    const std::string s = SlotName(raw);
    auto has = [&](const char* k) { return s.find(k) != std::string::npos; };
    if (has("Mantle") || s == "topOut") return kUpEd;
    if (has("drop") || has("Drop") || has("backFlip")) return kFall;
    if (has("Catch") || s == "reach") return kReady;
    if (has("hop") || has("Hop") || has("kick")) {
        dir = has("Left") ? 4 : has("Right") ? 0 : 2;
        return kHop;
    }
    if (s.rfind("run", 0) == 0) {
        dir = has("DiagonalLeft") ? 3 : has("DiagonalRight") ? 1 : has("Left") ? 4 : has("Right") ? 0 : 2;
        return kFast;
    }
    return kWait;
}

void SwitchTo(int ci, float t0 = 0.0f) {
    if (ci == p.cur) return;
    p.prev = p.cur;
    p.tPrev = p.tCur;
    p.cur = ci;
    p.tCur = t0;
    p.fade = p.prev >= 0 ? 0.0f : 1.0f;
}

bool OnceDone() {
    if (p.cur < 0) return true;
    return p.tCur >= g_mantleAnims.clips[p.cur].Duration() - 0.02f;
}

// FreeClimb's own speed for a move (its [Movement] keys): up / down / sideways, diagonals between them; the wall run's
// diagonals x DiagonalRunMultiplier.
float NominalSpeed(Pick pick, int dir) {
    if (pick == kFast) return g.runSpeed * ((dir % 2) ? g.diagRun : 1.0f);
    switch (dir) {
        case 2: return g.upSpeed;
        case 6: return g.downSpeed;
        case 0: case 4: return g.sideSpeed;
        case 1: case 3: return 0.5f * (g.upSpeed + g.sideSpeed);
        default: return 0.5f * (g.downSpeed + g.sideSpeed);
    }
}

// After the live pose (with the other overlays): the climb, eased in and out over 0.2 s.
void PoseOverlay() {
    const auto now = Clock::now();
    const float dt = p.lastPose.time_since_epoch().count() == 0 ? 0.0f
                                                                : std::clamp(Secs(now - p.lastPose), 0.0f, 0.1f);
    p.lastPose = now;
    const bool want = OverlayWanted();
    // what FreeClimb is doing
    Pick pick = kWait;
    int dir = p.dir;
    const bool slotFresh = !g.slot.empty() && g.logAttached;
    if (slotFresh) pick = FromSlot(g.slot, dir);
    const float speed = std::hypot(g.vSide, g.vUp);
    if (pick == kWait) {  // from its motion
        if (g.vIn > 50.0f && g.vUp > 30.0f) {
            pick = kUpEd;
        } else if (speed < 12.0f) {
            pick = kWait;
        } else {
            dir = Sector(g.vSide, g.vUp);
            pick = speed > g_cfg.hopSpeed ? kHop : speed > g_cfg.fastSpeed ? kFast : kSlow;
        }
    } else if ((pick == kFast) && speed > 12.0f) {
        dir = Sector(g.vSide, g.vUp);  // a wall run goes where it goes
    }
    const bool onceRunning = (p.pick == kReady || p.pick == kUpEd || p.pick == kHop) && !OnceDone();
    // the catch at the start of a climb
    if (want && p.blend <= 0.0f && p.ready >= 0 && pick != kUpEd) {
        pick = kReady;
        p.cur = -1;
    }
    if (want && !onceRunning && (pick != p.pick || dir != p.dir) &&
        (now - p.pickedAt > std::chrono::milliseconds(180) || pick == kHop || pick == kUpEd || pick == kReady || p.cur < 0)) {
        int ci = -1;
        switch (pick) {
            case kReady: ci = p.ready; break;
            case kUpEd: ci = p.upEd >= 0 ? p.upEd : p.wait; break;
            case kSlow: ci = p.slow[dir]; break;
            case kFast: ci = p.fast[dir] >= 0 ? p.fast[dir] : p.slow[dir]; break;
            case kHop:
                ci = p.hop[dir];
                if (dir == 2 && p.hopU2 >= 0 && (p.hopFoot = !p.hopFoot)) ci = p.hopU2;
                if (ci >= 0) ++p.hopCount;
                break;
            case kFall:
            case kWait: ci = p.wait; break;
        }
        if (ci < 0) ci = p.wait;
        // a move clip in the same family carries its phase over (left foot stays left foot)
        const bool keepPhase = (pick == kSlow || pick == kFast) && (p.pick == kSlow || p.pick == kFast) && p.cur >= 0;
        const float t0 = keepPhase ? p.tCur : 0.0f;
        SwitchTo(ci, t0);
        if (ci == p.cur) {
            if (pick == kUpEd && p.pick != kUpEd && ci == p.upEd) StartTopOut();
            p.pick = pick;
            p.dir = dir;
            p.pickedAt = now;
        }
    }
    // advance
    if (p.cur >= 0) {
        if (p.pick == kSlow || p.pick == kFast) {
            // 2026-11-30 ("links climbing animation is alot faster than the games actual climbing speed"): by the clip's
            // own stride (Slow_U 0.27 m a cycle) FreeClimb's 100 u/s cycled it ~5x a second. Now a clip plays at its own
            // rate (x FreeClimbClipRate) when Link climbs at FreeClimb's speed for that direction, slower when slower.
            // 2026-12-01 ("the climb speed is also faster than the animation"): by distance again, so the hands keep
            // exactly to the climb - one cycle per its own Root travel (Slow 0.27 m, Fast 0.67 m) on this model; the pace
            // comes from FreeClimb's speeds (set to 2x the remake's in FreeClimb.ini). FreeClimbClipRate scales it.
            const float moved = std::hypot(g.stepSide, g.stepUp);
            const auto& c = g_mantleAnims.clips[p.cur];
            const float ws = g_link.root && g_link.root->world.scale > 1e-4f ? g_link.root->world.scale : g_settings.scale / kModelUnits;
            const float stride = std::hypot(c.rootMotion.x, c.rootMotion.y) * kModelUnits * ws * MantleSize();
            p.tCur += stride > 1.0f ? moved / stride * c.Duration() * g_cfg.clipRate
                                    : moved / NominalSpeed(p.pick, p.dir) * g_cfg.clipRate;
        } else if (p.pick == kReady || p.pick == kUpEd || p.pick == kHop) {
            // Up_Ed over FreeClimb's own climb-over time, so the two end together
            const float rate = p.pick == kUpEd ? g_mantleAnims.clips[p.cur].Duration() / kFcMantleSeconds : 1.0f;
            p.tCur = std::min(p.tCur + dt * rate, g_mantleAnims.clips[p.cur].Duration() - 0.001f);
        } else {
            p.tCur += dt;
        }
    }
    if (p.prev >= 0) p.tPrev += dt;
    p.fade = std::min(1.0f, p.fade + dt / 0.15f);
    if (p.fade >= 1.0f) p.prev = -1;
    // blend in on the wall, out when FreeClimb lets go or drops
    const bool show = want && p.pick != kFall;
    p.blend = std::clamp(p.blend + (show ? dt : -dt) / 0.2f, 0.0f, 1.0f);
    if (p.blend <= 0.0f) {
        if (!want) {
            p.cur = p.prev = -1;
            p.pick = kWait;
        }
        p.gap = 0.0f;
        return;
    }
    const float w = Smooth01(p.blend);
    if (p.prev >= 0) swim::Overlay(p.prev, p.tPrev, w, false);
    if (p.cur >= 0) swim::Overlay(p.cur, p.tCur, p.prev >= 0 ? w * Smooth01(p.fade) : w, false);
    // the hands onto the wall: their reach forward in the model (OoT +Z), from the joints just posed
    float target = g_cfg.wallOffset;
    if (g_cfg.autoWallGap && g.wallDist > 0.0f && g_link.root) {
        float reach = 0.0f;
        int n = 0;
        for (const char* j : {"Weapon_L", "Weapon_R"}) {
            auto* node = LinkJoint(j);
            if (!node) continue;
            RE::NiTransform t = node->local;
            for (auto* q = node->parent; q && q != g_link.root.get(); q = q->parent) {
                RE::NiTransform c;
                c.rotate = q->local.rotate * t.rotate;
                c.translate = q->local.translate + q->local.rotate * (t.translate * q->local.scale);
                c.scale = q->local.scale * t.scale;
                t = c;
            }
            reach += t.translate.z;
            ++n;
        }
        if (n) {
            const float ws = g_link.root->world.scale > 1e-4f ? g_link.root->world.scale : 1.0f;
            const float ps = g_link.root->parent && g_link.root->parent->world.scale > 1e-4f ? g_link.root->parent->world.scale : 1.0f;
            const float handsWorld = reach / n * ws;  // in front of the model's origin, world units
            target += std::clamp((g.wallDist - handsWorld - 4.0f) / ps, -60.0f, 12.0f);  // toward the wall: a little at most
        }
    }
    if (p.pick == kUpEd) target = 0.0f;  // over the top: no hands-on-the-wall gap
    p.gap += (target - p.gap) * std::min(1.0f, dt * 8.0f);
    static Clock::time_point logged{};
    if (now - logged > std::chrono::seconds(2) && p.cur >= 0) {
        logged = now;
        spdlog::info("freeclimb: pose {} (slot {}, along the wall {:.0f} up / {:.0f} right / {:.0f} in u/s), wall {:.0f} u, "
                     "model {:+.0f} u toward it",
                     g_mantleAnims.clips[p.cur].name, slotFresh ? g.slot : std::string("-"), g.vUp, g.vSide, g.vIn,
                     g.wallDist, p.gap);
    }
}

// Link's model root offset while climbing (player-local units, +y = toward the wall), weighted by the blend.
float ModelForward() { return p.gap * Smooth01(p.blend); }

// The whole model offset (player-local, scaled for the parent): the hands' gap plus, over the top, Up_Ed's own travel.
RE::NiPoint3 ModelOffset() {
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f : std::clamp(Secs(now - last), 0.0f, 0.1f);
    last = now;
    const bool over = p.blend > 0.0f && p.pick == kUpEd;
    const RE::NiPoint3 want = over ? TopOutOffset() : RE::NiPoint3{};
    // in at once (it starts from 0), out quickly when FreeClimb has put the player on top
    p.upOff = over ? want : p.upOff + (want - p.upOff) * std::min(1.0f, dt * 10.0f);
    const float ps = g_link.root && g_link.root->parent && g_link.root->parent->world.scale > 1e-4f ? g_link.root->parent->world.scale : 1.0f;
    return {p.upOff.x / ps, p.upOff.y / ps + ModelForward(), p.upOff.z / ps};
}

}  // namespace freeclimb
