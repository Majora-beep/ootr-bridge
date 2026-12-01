// ---- Skyrim horses ridden like Epona (user, 2026-11-29: "making horses work like how epona does in the oot remake when
// follow mode is on in skyrim") ---------------------------------------------------------------------------------------
// Included by plugin.cpp inside its anonymous namespace, in the riding block (after PerformAction, CastIgnoringActors
// and SkyrimMenuWantsPad; before FollowTick). The carrots are drawn by oot_hud.inl (DrawCarrots).
//
// Mounting stays Skyrim's (A on a horse: "Ride"). Mounted while following, the horse rides the way Epona does:
//   - the left stick, read straight from XInput (OoT has the pad), steers her: sideways turns (she circles while held,
//     on the spot from a stand), forward is her pace (walk -> trot -> canter), pulled back she reins in, and held back
//     from a stand she backs up slowly. Her pace builds and falls off gradually (Epona's momentum), not at once.
//   - A while moving spends a carrot: a spur ("Hyah!", sometimes her neigh), a gallop burst of SpurSeconds; spurring
//     again during it carries the gallop on. Six carrots (EponaCarrots), shown at the top of the screen with the
//     remake's own carrot gauge art (textures\oot\hud\carrots.dds, tools/make_horse_hud.py); spent ones grow back
//     one at a time (EponaCarrotRefill seconds each) once she is no longer being spurred. With none left A does
//     nothing, as in OoT. The horse's own stamina is held up during a spur: the carrots are what limits a gallop.
//   - A from a stand gets off (the engine's dismount, as before).
//   - galloping at a low obstacle (a fence, a rail, a log: 40-140 units high with ground behind it), she jumps it by
//     herself (Skyrim's jump action, AACT ActionJump looked up by its editor ID).
//   - the right stick turns Skyrim's own horse camera (its look handler gets the pad's look input while riding).
//   - Link's model plays the remake's rider clips on the saddle (src/rider_pose.inl), in step with Epona's model.
//   - turning goes through Skyrim's own rider input (moveInputVec.x) unless that doesn't turn her, then horse and rider
//     are turned directly (2026-11-29 test: turning the horse's heading alone didn't steer).
// Without an XInput pad (or EponaRide=0) the old steering stays: OoT Link's facing and pace in OoT steer the horse.
//
// Unverified in game when written: that writing PlayerControls' moveInputVec and the mount's heading drive a ridden
// horse (the old steering relied on the same), ActionJump on a ridden horse, and freeRotation on HorseCameraState.
// The log says which ("epona:" lines).

namespace itemmenu { bool WantsPad(); }
namespace ootocarina { bool WantsPad(); }
namespace ootmagic { bool WantsPad(); }
void PlayLinkVoice(const char* event);  // src/link_voices.inl

namespace itemtools {
bool PutMountedBowAway(RE::PlayerCharacter* player);  // item_tools.inl
}

namespace eponahorse {
float GaitSpeed(const RE::Actor* horse, int gear);  // plugin.cpp: Epona's gait's own speed on this horse, u/s (0: not her)
}

namespace epona {

struct Cfg {
    bool loaded = false;
    bool on = true;              // EponaRide
    int carrots = 6;             // EponaCarrots (0 = no spurring)
    float spurSeconds = 1.6f;    // EponaSpurSeconds: one carrot's gallop
    // Epona herself (her model on): her speeds come from her own gallop (Move_Gear_Top's root motion at her size), so
    // her legs match the ground (2026-11-30, user: "the horse movement and speed dont line up yet")
    float canterRate = 1.0f;     // EponaCanterRate: at full stick, x her gallop's own speed (her clip at 1x)
    float gallopRate = 1.4f;     // EponaGallopRate: while a spur lasts (her gallop played 1.4x; epona_horse.inl plays <= 1.45x)
    // any other horse (no Epona model): Skyrim units a second (Link runs ~380)
    float canterSpeed = 600.0f;  // EponaCanterSpeed
    float gallopSpeed = 950.0f;  // EponaGallopSpeed
    float refillSeconds = 2.5f;  // EponaCarrotRefill: one carrot growing back
    float refillDelay = 1.0f;    // EponaRefillDelay: after the last spur, before they grow back
    float turnDeg = 140.0f;      // EponaTurnDeg: full-stick turn, degrees a second (less at a gallop)
    float accel = 0.8f;          // EponaAccel: pace gained a second (0..1 = stand..canter)
    float decel = 1.4f;          // EponaDecel: pace lost a second with the stick let go (twice that reining in)
    float backPace = 0.3f;       // EponaBackPace: how fast she backs up
    bool autoJump = true;        // EponaAutoJump
    bool camera = true;          // EponaCamera
    float camTurnDeg = 150.0f;   // EponaCameraTurnDeg: right stick at full tilt, degrees a second
    bool camInvertY = false;     // EponaCameraInvertY
    float camRecenter = 1.5f;    // EponaCameraRecenter: seconds after the right stick lets go before it swings behind
    bool voices = true;          // EponaVoices
    bool riderClips = true;      // EponaRiderClips: Link's model plays the remake's rider clips on the saddle
    bool swordOnHorse = false;   // EponaSwordOnHorse: Skyrim's mounted sword swings (OoT has none on Epona)
    float riderHeight = 0.0f;    // EponaRiderHeight: Link raised / lowered on the saddle, Skyrim units
    float riderForward = 0.0f;   // EponaRiderForward: ... moved forward / back
    float carrotSize = 0.05f;    // EponaCarrotSize: share of the screen height
    float carrotsY = 0.94f;      // EponaCarrotsY: centre line, share of the screen height (user 2026-11-29: bottom)
} g_cfg;

void LoadSettings() {
    g_cfg.loaded = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) continue;
        auto trim = [](std::string v) {
            const auto a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
        };
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        try {
            auto num = [&](const char* k, float& out, float lo, float hi) {
                if (key == k) out = std::clamp(std::stof(value), lo, hi);
            };
            auto flag = [&](const char* k, bool& out) {
                if (key == k) out = std::stoi(value) != 0;
            };
            flag("EponaRide", g_cfg.on);
            if (key == "EponaCarrots") g_cfg.carrots = std::clamp(std::stoi(value), 0, 12);
            num("EponaSpurSeconds", g_cfg.spurSeconds, 0.2f, 10.0f);
            num("EponaCanterRate", g_cfg.canterRate, 0.2f, 1.45f);
            num("EponaGallopRate", g_cfg.gallopRate, 0.2f, 1.45f);
            num("EponaCanterSpeed", g_cfg.canterSpeed, 0.0f, 3000.0f);
            num("EponaGallopSpeed", g_cfg.gallopSpeed, 0.0f, 4000.0f);
            num("EponaCarrotRefill", g_cfg.refillSeconds, 0.1f, 60.0f);
            num("EponaRefillDelay", g_cfg.refillDelay, 0.0f, 30.0f);
            num("EponaTurnDeg", g_cfg.turnDeg, 10.0f, 720.0f);
            num("EponaAccel", g_cfg.accel, 0.05f, 20.0f);
            num("EponaDecel", g_cfg.decel, 0.05f, 20.0f);
            num("EponaBackPace", g_cfg.backPace, 0.0f, 1.0f);
            flag("EponaAutoJump", g_cfg.autoJump);
            flag("EponaCamera", g_cfg.camera);
            num("EponaCameraTurnDeg", g_cfg.camTurnDeg, 10.0f, 720.0f);
            flag("EponaCameraInvertY", g_cfg.camInvertY);
            num("EponaCameraRecenter", g_cfg.camRecenter, 0.0f, 60.0f);
            flag("EponaVoices", g_cfg.voices);
            flag("EponaRiderClips", g_cfg.riderClips);
            flag("EponaSwordOnHorse", g_cfg.swordOnHorse);
            num("EponaRiderHeight", g_cfg.riderHeight, -100.0f, 100.0f);
            num("EponaRiderForward", g_cfg.riderForward, -100.0f, 100.0f);
            num("EponaCarrotSize", g_cfg.carrotSize, 0.005f, 0.3f);
            num("EponaCarrotsY", g_cfg.carrotsY, 0.0f, 1.0f);
        } catch (...) {
            spdlog::warn("epona: bad value for {}: {}", key, value);
        }
    }
    spdlog::info("epona: EponaRide={} carrots {} spur {:.1f} s, refill {:.1f} s (after {:.1f} s), turn {:.0f} deg/s, "
                 "accel {:.2f} decel {:.2f} back {:.2f}, auto jump {}, camera {}, voices {}",
                 g_cfg.on, g_cfg.carrots, g_cfg.spurSeconds, g_cfg.refillSeconds, g_cfg.refillDelay, g_cfg.turnDeg,
                 g_cfg.accel, g_cfg.decel, g_cfg.backPace, g_cfg.autoJump, g_cfg.camera, g_cfg.voices);
}
const Cfg& C() {
    if (!g_cfg.loaded) LoadSettings();
    return g_cfg;
}

// ---- the left stick, straight from XInput (any pad) ----
struct Stick {
    bool valid = false;  // a pad is connected
    float x = 0.0f, y = 0.0f;    // left stick, -1..1 past the dead zone, rescaled; +y forward, +x right
    float rx = 0.0f, ry = 0.0f;  // right stick, the same way (+ry up)
};
void DeadZone(float& x, float& y, float dead) {
    const float m = std::hypot(x, y);
    if (m <= dead) {
        x = y = 0.0f;
        return;
    }
    const float k = std::min(1.0f, (m - dead) / (1.0f - dead)) / m;
    x *= k;
    y *= k;
}
Stick ReadStick() {
    struct Pad {
        std::uint32_t packet;
        std::uint16_t buttons;
        std::uint8_t lt, rt;
        std::int16_t lx, ly, rx, ry;
    };
    using GetState = std::uint32_t(__stdcall*)(std::uint32_t, Pad*);
    static GetState get = [] {
        HMODULE m = LoadLibraryW(L"xinput1_4.dll");
        if (!m) m = LoadLibraryW(L"xinput9_1_0.dll");
        return m ? reinterpret_cast<GetState>(GetProcAddress(m, "XInputGetState")) : nullptr;
    }();
    Stick out;
    if (!get) return out;
    float best = -1.0f;
    for (std::uint32_t i = 0; i < 4; ++i) {
        Pad pad{};
        if (get(i, &pad) != 0) continue;
        out.valid = true;
        float x = pad.lx / 32767.0f, y = pad.ly / 32767.0f, rx = pad.rx / 32767.0f, ry = pad.ry / 32767.0f;
        const float m = std::hypot(x, y) + std::hypot(rx, ry);
        if (m <= best) continue;  // several pads: the one pushed furthest
        best = m;
        DeadZone(x, y, 7849.0f / 32767.0f);    // XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE
        DeadZone(rx, ry, 8689.0f / 32767.0f);  // XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE
        out.x = x;
        out.y = y;
        out.rx = rx;
        out.ry = ry;
    }
    return out;
}

// ---- state (main thread) ----
struct State {
    bool riding = false;   // Epona's steering has the horse
    bool galloping = false;
    bool backing = false;
    int carrots = -1;      // -1 = not started (filled on first ride)
    float refill = 0.0f;
    float pace = 0.0f;     // -backPace..1, what goes to the horse
    Clock::time_point spurUntil{}, lastSpur{}, nextJump{}, neighAt{}, lastTick{};
    bool camLogged = false;
    // turning: Skyrim's own (moveInputVec.x, as a pad's stick would) unless that turns out not to turn a ridden horse;
    // then horse and rider are turned directly. -1 unknown (probing), 1 Skyrim's, 0 direct.
    int nativeTurn = -1;
    float probeTime = 0.0f, probeTurn = 0.0f, lastHeading = 0.0f;
    bool spurTried = false;
    Clock::time_point camTouched{}, nextGallopTry{}, nextDiag{}, spurLogAt{};
    // the spur's speed boost (2026-11-29 test: "the faster function isnt working" - Skyrim's sprint action alone):
    // SpeedMult raised on the horse while a spur lasts, taken back off the same horse after
    RE::FormID boostOn = 0;
    float boostAdded = 0.0f, carryNet = 0.0f, target = 0.0f;
    Clock::time_point nextBoost{};
    // the speed hold's model of the horse: u/s per SpeedMult point, walking/running and sprinting apart (learned when
    // she is steady), so SpeedMult goes straight to the value for the target instead of hunting for it
    float perMult[3] = {0.0f, 4.3f, 4.3f};  // walking, running, sprinting (2026-12-01 log: running ~4.2..4.6)
    Clock::time_point multSetAt{}, groundSince{};
    float inputY = 0.0f;  // what Skyrim's rider input got forward (logged)
    float lastMult = -1.0f;
    RE::NiPoint3 lastPos{};
    float speed = 0.0f;
    bool posValid = false;
    RE::FormID jumpAction = 0;
    bool jumpLooked = false;
    int spurs = 0, jumps = 0;
} g_st;

// the HUD's copy (render thread reads)
std::atomic<bool> g_hudShow{false};
std::atomic<int> g_hudCarrots{0}, g_hudMax{0};
std::atomic<long long> g_hudSpentNs{0}, g_hudGrewNs{0};  // when the last carrot was spent / grew back (a pulse)

long long NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

bool Riding() { return g_st.riding; }
bool Moving() { return g_st.pace > 0.15f; }

// What A does now, for the HUD's A button.
std::wstring ActionWord() {
    if (!g_st.riding) return {};
    if (!Moving()) return L"Get off";
    return g_st.carrots > 0 ? L"Faster" : L"";
}

RE::BGSAction* JumpAction() {
    if (!g_st.jumpLooked) {
        g_st.jumpLooked = true;
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            for (auto* a : dh->GetFormArray<RE::BGSAction>()) {
                if (a && a->GetFormEditorID() && std::string_view(a->GetFormEditorID()) == "ActionJump") {
                    g_st.jumpAction = a->GetFormID();
                    break;
                }
            }
        }
        spdlog::info("epona: ActionJump {}", g_st.jumpAction ? std::format("{:08X}", g_st.jumpAction) : "not found (no auto jump)");
    }
    return g_st.jumpAction ? RE::TESForm::LookupByID<RE::BGSAction>(g_st.jumpAction) : nullptr;
}

void HoldStamina(RE::Actor* mount) {
    if (auto* av = mount ? mount->AsActorValueOwner() : nullptr) {
        const float max = mount->GetActorValueMax(RE::ActorValue::kStamina);
        const float now = av->GetActorValue(RE::ActorValue::kStamina);
        if (max > 0.0f && now < max) av->RestoreActorValue(RE::ActorValue::kStamina, max - now);
    }
}

// Her speed held at Epona's (2026-11-29, user: "base non galloping movement feels slow, even galloping feels slower than
// it should be" - at full stick Skyrim gave 205..445 u/s depending on the moment, under Link's own run, and 669
// spurred). The horse's SpeedMult is steered with a temporary modifier, 4 times a second, so her real speed meets the
// target: EponaCanterSpeed x pace, EponaGallopSpeed while a spur lasts. Skyrim only re-reads SpeedMult for movement when
// the carry weight changes, so each change nudges it (+0.1 / -0.1 by turns). All of it comes back off the same horse
// when the target goes (stopped, backing up) or the ride ends. target <= 0 or on = false: take it all off.
void Boost(RE::Actor* mount, bool on, float target = 0.0f) {
    auto takeOff = [] {
        if (!g_st.boostOn) return;
        if (auto* m = RE::TESForm::LookupByID<RE::Actor>(g_st.boostOn)) {
            if (auto* av = m->AsActorValueOwner()) {
                av->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kSpeedMult, -g_st.boostAdded);
                av->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kCarryWeight,
                                  g_st.carryNet != 0.0f ? -g_st.carryNet : 0.1f);
                if (g_st.carryNet == 0.0f)
                    av->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kCarryWeight, -0.1f);
            }
        }
        g_st.boostOn = 0;
        g_st.boostAdded = g_st.carryNet = 0.0f;
    };
    g_st.target = on ? target : 0.0f;
    if (!on || !mount || target <= 0.0f) {
        takeOff();
        return;
    }
    if (g_st.boostOn && g_st.boostOn != mount->GetFormID()) takeOff();
    const auto now = Clock::now();
    // in the air and just after: her speed there says nothing about SpeedMult (2026-11-30 log: a jump read 400 u/s, the
    // hold pushed SpeedMult to 246 and she landed into 1043 u/s against a 555 target)
    if (mount->IsInMidair()) g_st.groundSince = now;
    const bool settled = now - g_st.groundSince > std::chrono::milliseconds(600);
    auto* av = mount->AsActorValueOwner();
    if (!av) return;
    const float cur = av->GetActorValue(RE::ActorValue::kSpeedMult);
    if (cur != g_st.lastMult) {
        g_st.lastMult = cur;
        g_st.multSetAt = now;
    }
    const auto* hs = mount->AsActorState();
    const int gear = hs && hs->IsSprinting() ? 2 : hs && hs->IsWalking() ? 0 : 1;
    // learn: SpeedMult unchanged for 0.6 s, on the ground, really moving
    if (settled && cur > 1.0f && g_st.speed > 120.0f && now - g_st.multSetAt > std::chrono::milliseconds(600)) {
        const float k = g_st.speed / cur;
        float& m = g_st.perMult[gear];
        m = m > 0.0f ? m + (k - m) * 0.3f : k;
    }
    if (now < g_st.nextBoost || g_st.speed < 40.0f || !settled) return;  // from a stand: Skyrim's own start first
    g_st.nextBoost = now + std::chrono::milliseconds(250);
    float want;
    if (g_st.perMult[gear] > 0.0f) {
        want = target / g_st.perMult[gear];
        want = std::clamp(want, cur * 0.75f, cur * 1.33f);  // a step at most a third: a wrong model doesn't throw her
    } else {
        want = cur * std::sqrt(std::clamp(target / g_st.speed, 0.5f, 2.0f));  // no model yet: half the gap a step
    }
    want = std::clamp(want, 40.0f, 400.0f);
    const float delta = want - cur;
    if (std::abs(delta) < 2.0f) return;
    av->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kSpeedMult, delta);
    const float nudge = g_st.carryNet > 0.0f ? -0.1f : 0.1f;
    av->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kCarryWeight, nudge);
    g_st.carryNet += nudge;
    if (!g_st.boostOn) spdlog::info("epona: holding her speed at {:.0f} u/s (SpeedMult {:.0f} -> {:.0f})", target, cur, want);
    g_st.boostOn = mount->GetFormID();
    g_st.boostAdded += delta;
}

// On Epona: a speed moved into the nearest band where one of her gaits plays at 0.85..1.25x (walk ~54..79, trot
// ~175..258, canter ~354..520, gallop ~525..773 u/s at her usual size). Between the bands (a trot too slow for its legs,
// too fast for the walk's) no gait lines up without crawling or sliding, so the stick skips them. Others: unchanged.
float GaitBand(const RE::Actor* mount, float v) {
    if (v <= 0.0f || eponahorse::GaitSpeed(mount, 0) <= 0.0f) return v;
    float best = v, gap = 1e9f;
    for (int gear = 0; gear < 4; ++gear) {
        const float n = eponahorse::GaitSpeed(mount, gear);
        if (n <= 0.0f) continue;
        const float lo = n * 0.85f, hi = n * (gear == 3 ? 1.45f : 1.25f);  // the gallop goes on to the spur's 1.4x
        if (v >= lo && v <= hi) return v;
        const float e = v < lo ? lo : hi;
        if (std::abs(e - v) < gap) {
            gap = std::abs(e - v);
            best = e;
        }
    }
    return best;
}

// Her speed at full stick and while spurred: Epona's own gallop on her (legs and ground in step), the INI's on others.
float CanterTarget(const RE::Actor* mount) {
    const float top = eponahorse::GaitSpeed(mount, 3);
    return top > 0.0f ? top * C().canterRate : C().canterSpeed;
}
float GallopTarget(const RE::Actor* mount) {
    const float top = eponahorse::GaitSpeed(mount, 3);
    return top > 0.0f ? top * C().gallopRate : C().gallopSpeed;
}

void StartRide(RE::Actor* mount) {
    g_st.riding = true;
    g_st.galloping = g_st.backing = false;
    g_st.pace = 0.0f;
    g_st.spurUntil = {};
    g_st.camLogged = false;
    g_st.probeTime = g_st.probeTurn = 0.0f;
    g_st.lastHeading = mount ? mount->GetAngleZ() : 0.0f;
    if (g_st.carrots < 0 || g_st.carrots > C().carrots) g_st.carrots = C().carrots;
    g_st.lastTick = Clock::now();
    if (C().voices) PlayLinkVoice("horse_ride");
    spdlog::info("epona: Link rides {} - the stick steers, A spurs ({} carrots), A at a stand gets off",
                 mount ? mount->GetName() : "?", g_st.carrots);
}

void Stop(RE::PlayerCharacter* player, const char* why) {
    if (!g_st.riding) return;
    g_st.riding = false;
    g_padLookWhileRiding = false;
    Boost(nullptr, false);
    if (g_st.galloping && player) PerformAction(player, kActionSprintStop);
    g_st.galloping = g_st.backing = false;
    g_st.pace = 0.0f;
    SetMoveInput(0.0f);
    g_hudShow = false;
    spdlog::info("epona: off the horse ({}); {} spurs, {} jumps this ride", why, g_st.spurs, g_st.jumps);
    g_st.spurs = g_st.jumps = 0;
}

// A pressed while following on horseback. Returns true when A was Epona's (spur or get off).
bool OnA(RE::PlayerCharacter* player) {
    if (!g_st.riding) return false;
    if (!Moving()) {
        if (itemtools::PutMountedBowAway(player)) return true;  // the bow first; the next A gets off
        bool ok = false;
        if (auto fn = EngineDismount()) ok = fn(player);
        if (C().voices) PlayLinkVoice("horse_getoff");
        Stop(player, "A at a stand");
        spdlog::info("epona: dismount {}", ok ? "started" : "asked of the engine; not confirmed");
        return true;
    }
    if (g_st.carrots <= 0 || C().carrots <= 0) {
        spdlog::info("epona: A - no carrots left");
        return true;
    }
    const auto now = Clock::now();
    --g_st.carrots;
    ++g_st.spurs;
    g_st.refill = 0.0f;
    g_st.lastSpur = now;
    const auto len = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(C().spurSeconds));
    g_st.spurUntil = (g_st.spurUntil > now ? g_st.spurUntil : now) + len;
    if (g_st.spurUntil - now > len * 2) g_st.spurUntil = now + len * 2;  // spurring on carries it, but not forever
    g_st.spurTried = false;
    g_st.spurLogAt = now + std::chrono::milliseconds(700);
    g_hudSpentNs = NowNs();
    if (C().voices) {
        PlayLinkVoice("horse_spur");
        if (g_st.spurs % 3 == 1) g_st.neighAt = now + std::chrono::milliseconds(550);  // her neigh after his "Hyah!"
    }
    spdlog::info("epona: spur ({} carrots left)", g_st.carrots);
    return true;
}

// A fence, rail or log ahead that she can jump: something 40..140 units high in front, with ground behind it no
// higher than its top less 30 (a hillside keeps rising; a wall has no top in reach).
bool ObstacleAhead(RE::Actor* mount, float reach) {
    auto* cell = mount->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    mount->GetCollisionFilterInfo(filter);
    const auto p = mount->GetPosition();
    const float h = mount->GetAngleZ(), fx = std::sin(h), fy = std::cos(h);
    const float lo = CastIgnoringActors(world, filter, {p.x, p.y, p.z + 45.0f}, {p.x + fx * reach, p.y + fy * reach, p.z + 45.0f});
    if (lo > 1.0f) return false;
    const float face = lo * reach;
    if (face < 40.0f) return false;  // already against it: too late to take off
    // clear over it
    if (CastIgnoringActors(world, filter, {p.x, p.y, p.z + 165.0f},
                           {p.x + fx * (face + 140.0f), p.y + fy * (face + 140.0f), p.z + 165.0f}) <= 1.0f) {
        return false;
    }
    // its top, just past the face
    const RE::NiPoint3 top{p.x + fx * (face + 15.0f), p.y + fy * (face + 15.0f), 0.0f};
    const float ft = CastIgnoringActors(world, filter, {top.x, top.y, p.z + 160.0f}, {top.x, top.y, p.z + 20.0f});
    if (ft > 1.0f) return false;
    const float topH = 160.0f - ft * 140.0f;  // above the hooves
    if (topH < 40.0f || topH > 140.0f) return false;
    // ground behind it, lower than its top
    const RE::NiPoint3 land{p.x + fx * (face + 110.0f), p.y + fy * (face + 110.0f), 0.0f};
    const float fl = CastIgnoringActors(world, filter, {land.x, land.y, p.z + 160.0f}, {land.x, land.y, p.z - 200.0f});
    if (fl > 1.0f) return false;
    const float landH = 160.0f - fl * 360.0f;
    return landH < topH - 30.0f;
}

// Skyrim's horse camera turns with the right stick itself: while riding, plugin.cpp's LookHandler hook lets the pad's
// look input through (g_padLookWhileRiding). 2026-11-29 test: writing freeRotation did nothing to the horse camera.
void UpdateCamera() {
    g_padLookWhileRiding = C().camera;
    if (g_st.camLogged) return;
    auto* cam = RE::PlayerCamera::GetSingleton();
    if (!cam || !cam->currentState) return;
    g_st.camLogged = true;
    spdlog::info("epona: camera state {} - the right stick goes to Skyrim's look handler{}",
                 static_cast<int>(cam->currentState->id), C().camera ? "" : " (EponaCamera=0: not)");
}

// Every frame while following on horseback with OoT driving. Returns false when Epona's steering doesn't apply (no
// pad, EponaRide=0): the caller then uses the old steering from OoT Link's own steps.
bool Tick(RE::PlayerCharacter* player, RE::Actor* mount) {
    if (!C().on) return false;
    const Stick stick = ReadStick();
    if (!stick.valid) {
        if (g_st.riding) Stop(player, "no pad: OoT Link's steps steer");
        return false;
    }
    if (!g_st.riding) StartRide(mount);
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - g_st.lastTick).count(), 0.0f, 0.1f);
    g_st.lastTick = now;

    // how fast she really goes (for the log)
    {
        const auto p = mount->GetPosition();
        if (g_st.posValid && dt > 1e-4f) {
            float v = std::hypot(p.x - g_st.lastPos.x, p.y - g_st.lastPos.y) / dt;
            if (v < 3000.0f) g_st.speed += (v - g_st.speed) * Ease(dt, 0.15f);
        }
        g_st.lastPos = p;
        g_st.posValid = true;
    }

    // the pad belongs to a window (item menu, ocarina, magic, a Skyrim menu): the reins go slack
    const bool padElsewhere = SkyrimMenuWantsPad() || itemmenu::WantsPad() || ootocarina::WantsPad() || ootmagic::WantsPad();
    const float sx = padElsewhere ? 0.0f : stick.x, sy = padElsewhere ? 0.0f : stick.y;
    const bool spurring = now < g_st.spurUntil;

    // pace: forward is her pace; sideways alone walks her round in a circle; back reins in, then backs up
    float target = 0.0f, rate = C().decel;
    if (spurring) {
        target = 1.0f;
        rate = C().accel * 3.0f;
    } else if (sy >= -0.3f) {
        target = std::max(sy, std::abs(sx) * 0.45f);
        if (target > g_st.pace) rate = C().accel;
    } else if (g_st.pace > 0.05f) {
        target = 0.0f;
        rate = C().decel * 2.0f;  // reining in
    } else if (sy < -0.5f) {
        target = -C().backPace * std::min(1.0f, -sy);
        rate = C().accel;
    }
    const float step = rate * dt;
    g_st.pace = g_st.pace < target ? std::min(target, g_st.pace + step) : std::max(target, g_st.pace - step);
    if (std::abs(g_st.pace) < 0.02f && target == 0.0f) g_st.pace = 0.0f;
    const bool backing = g_st.pace < -0.02f;
    if (backing != g_st.backing) {
        g_st.backing = backing;
        spdlog::info("epona: {}", backing ? "backing up" : "stopped backing");
    }
    // turning: sideways on the stick, slower at a gallop. First through Skyrim's own input (moveInputVec.x, what a
    // pad's stick gives a rider); if a full turn held for 0.6 s doesn't turn her, horse and rider are turned directly.
    // (2026-11-29 test: turning only the horse's heading did not steer her.)
    float heading = mount->GetAngleZ();
    float moved = heading - g_st.lastHeading;
    if (moved > ootmap::kPi) moved -= 2.0f * ootmap::kPi;
    if (moved < -ootmap::kPi) moved += 2.0f * ootmap::kPi;
    g_st.lastHeading = heading;
    if (g_st.nativeTurn == -1 && std::abs(sx) > 0.6f) {
        g_st.probeTime += dt;
        g_st.probeTurn += moved * (sx > 0.0f ? 1.0f : -1.0f);
        if (g_st.probeTime > 0.6f) {
            g_st.nativeTurn = std::abs(g_st.probeTurn) > 0.15f ? 1 : 0;
            spdlog::info("epona: Skyrim's own stick turn {} ({:.2f} rad in {:.2f} s){}", g_st.nativeTurn ? "turns her" : "doesn't",
                         g_st.probeTurn, g_st.probeTime, g_st.nativeTurn ? "" : " - turning horse and rider directly");
        }
    } else if (g_st.nativeTurn == -1) {
        g_st.probeTime = g_st.probeTurn = 0.0f;
    }
    float inX = 0.0f;
    if (std::abs(sx) > 0.05f) {
        const float speedK = g_st.galloping ? 0.6f : (g_st.pace > 0.6f ? 0.8f : 1.0f);
        if (g_st.nativeTurn != 0) {
            inX = sx * speedK;
        } else {
            heading = ootmap::WrapAngle(heading + C().turnDeg * ootmap::kPi / 180.0f * sx * speedK * dt);
            mount->SetHeading(heading);
            player->SetHeading(heading);
            g_st.lastHeading = heading;
        }
    }
    // Forward to Skyrim: on Epona at a trot or faster, a full stick - Skyrim's horse stays in its run and SpeedMult alone
    // sets her speed. Part stick swapped Skyrim's horse between its walk and run (very different speeds), the hold chased
    // it (SpeedMult up to 340) and she surged 91 -> 939 u/s in seconds (2026-12-01 log, "still kinda looks like shes
    // gliding"). Her walk (and other horses) keep the stick's pace.
    float inY = g_st.pace;
    if (g_st.pace > 0.12f && !backing && eponahorse::GaitSpeed(mount, 1) > 0.0f &&
        (spurring || GaitBand(mount, CanterTarget(mount) * std::min(g_st.pace, 1.0f)) >= 0.8f * eponahorse::GaitSpeed(mount, 1)))
        inY = 1.0f;
    g_st.inputY = inY;
    if (auto* pc = RE::PlayerControls::GetSingleton()) pc->data.moveInputVec = RE::NiPoint2{inX, inY};
    if (now >= g_st.nextDiag && (std::abs(sx) > 0.05f || std::abs(sy) > 0.05f || stick.rx != 0.0f)) {
        g_st.nextDiag = now + std::chrono::milliseconds(1000);
        spdlog::info("epona: stick ({:.2f}, {:.2f}) right ({:.2f}, {:.2f}) pace {:.2f}; {:.0f} u/s (target {:.0f}, SpeedMult "
                     "{:.0f}, u/s per point {:.2f} walking / {:.2f} running / {:.2f} sprinting, input {:.2f}); horse heading "
                     "{:.2f}, rider {:.2f}, turn {}", sx, sy,
                     stick.rx, stick.ry, g_st.pace, g_st.speed, g_st.target,
                     mount->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSpeedMult), g_st.perMult[0], g_st.perMult[1],
                     g_st.perMult[2], g_st.inputY,
                     mount->GetAngleZ(),
                     player->GetAngleZ(), g_st.nativeTurn == 1 ? "Skyrim's" : g_st.nativeTurn == 0 ? "direct" : "probing");
    }

    // the gallop: while a spur lasts (the horse's stamina held up meanwhile)
    Boost(mount, true, spurring ? GallopTarget(mount)
                                : g_st.pace > 0.12f ? GaitBand(mount, CanterTarget(mount) * std::min(g_st.pace, 1.0f)) : 0.0f);
    if (g_st.spurLogAt.time_since_epoch().count() != 0 && now >= g_st.spurLogAt) {
        g_st.spurLogAt = {};
        const auto* hs0 = mount->AsActorState();
        spdlog::info("epona: spurred: {:.0f} u/s, horse sprinting {}, SpeedMult {:.0f}", g_st.speed,
                     hs0 && hs0->IsSprinting(), mount->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSpeedMult));
    }
    if (spurring) {
        HoldStamina(mount);
        const auto* hs = mount->AsActorState();
        if (!g_st.galloping && hs && hs->IsSprinting()) {
            g_st.galloping = true;  // still galloping from the last spur
        } else if (!g_st.galloping && g_st.pace > 0.5f && now >= g_st.nextGallopTry) {
            // 2026-11-29 test: refused every frame after the first spur - now 0.3 s apart, logged once a spur
            g_st.nextGallopTry = now + std::chrono::milliseconds(300);
            g_st.galloping = PerformAction(player, kActionSprintStart) || PerformAction(mount, kActionSprintStart);
            if (g_st.galloping || !g_st.spurTried) spdlog::info("epona: gallop {}", g_st.galloping ? "on" : "refused (retrying)");
            g_st.spurTried = true;
        }
    } else if (g_st.galloping) {
        PerformAction(player, kActionSprintStop);
        g_st.galloping = false;
        spdlog::info("epona: gallop off");
    }

    // carrots grow back once she is no longer spurred
    if (g_st.carrots < C().carrots && !spurring &&
        now - g_st.lastSpur > std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(C().refillDelay))) {
        g_st.refill += dt;
        if (g_st.refill >= C().refillSeconds) {
            g_st.refill = 0.0f;
            ++g_st.carrots;
            g_hudGrewNs = NowNs();
        }
    }

    if (g_st.neighAt.time_since_epoch().count() != 0 && now >= g_st.neighAt) {
        g_st.neighAt = {};
        PlayLinkVoice("horse_neigh");
    }

    // a fence ahead at speed: she takes it
    if (C().autoJump && g_st.pace > 0.7f && now >= g_st.nextJump) {
        const float reach = 120.0f + 160.0f * g_st.pace;
        if (ObstacleAhead(mount, reach)) {
            g_st.nextJump = now + std::chrono::milliseconds(1500);
            if (auto* jump = JumpAction()) {
                static RE::TESActionData* data = RE::TESActionData::Create();
                bool ok = false;
                const char* who = "horse";
                for (RE::Actor* a : {mount, static_cast<RE::Actor*>(player)}) {
                    if (!data) break;
                    data->source = RE::NiPointer<RE::TESObjectREFR>(a);
                    data->target.reset();
                    data->action = jump;
                    if ((ok = data->Process())) break;
                    who = "rider";
                }
                if (ok) {
                    ++g_st.jumps;
                    if (C().voices && g_st.jumps % 2 == 1) PlayLinkVoice("horse_excite");
                }
                spdlog::info("epona: obstacle ahead, jump {}", ok ? std::format("through the {}", who) : "refused");
            }
        }
    }

    UpdateCamera();

    g_hudMax = C().carrots;
    g_hudCarrots = g_st.carrots;
    g_hudShow = C().carrots > 0;
    return true;
}

// Every frame from MainThreadTick: lets go of the horse when riding ends some other way (follow off, OoT busy, got
// off through Skyrim...): Tick didn't run this frame or the last.
void Frame(RE::PlayerCharacter* player) {
    if (g_st.riding && Clock::now() - g_st.lastTick > std::chrono::milliseconds(250)) {
        Stop(player, player && player->IsOnMount() ? "follow paused" : "dismounted");
    }
}

// ---- render thread (oot_hud.inl calls this inside its SpriteBatch pass) ----
Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> g_carrotTex;
bool g_carrotTried = false;

void DrawCarrots(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    if (!g_hudShow.load()) return;
    if (!g_carrotTried) {
        g_carrotTried = true;
        if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\hud\\carrots.dds", nullptr, &g_carrotTex))) {
            spdlog::warn("epona: textures\\oot\\hud\\carrots.dds not loaded; no carrot gauge");
        }
    }
    if (!g_carrotTex) return;
    const int n = g_hudMax.load(), have = g_hudCarrots.load();
    const float size = C().carrotSize * H, gap = size * 0.78f;
    const float x0 = W * 0.5f - gap * (n - 1) * 0.5f, y = C().carrotsY * H;
    const long long now = NowNs();
    const float sinceSpent = (now - g_hudSpentNs.load()) * 1e-9f, sinceGrew = (now - g_hudGrewNs.load()) * 1e-9f;
    for (int i = 0; i < n; ++i) {
        const bool ready = i < have;
        float s = size;
        if (ready && i == have - 1 && sinceGrew < 0.25f) s *= 1.0f + 0.35f * (1.0f - sinceGrew / 0.25f);  // just grew
        if (!ready && i == have && sinceSpent < 0.2f) s *= 1.0f + 0.25f * (1.0f - sinceSpent / 0.2f);   // just spent
        const RECT src{ready ? 0 : 128, 0, ready ? 128 : 256, 128};
        const float cx = x0 + gap * i;
        const RECT d{static_cast<LONG>(cx - s * 0.5f), static_cast<LONG>(y - s * 0.5f), static_cast<LONG>(cx + s * 0.5f),
                     static_cast<LONG>(y + s * 0.5f)};
        b.Draw(g_carrotTex.Get(), d, &src, DirectX::Colors::White);
    }
}

}  // namespace epona
