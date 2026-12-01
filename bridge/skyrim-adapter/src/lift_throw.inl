// OoT's lift and throw in Skyrim (user, 2026-12-01: "look at the grab and throw mod i added, can you add in the feature to
// pickup and throw objects from oot when holding the interact button, it should function exactly like oot where link holds
// it over his head and then he can throw it, even at locked on targets and will do damage. grab and throw also lets you
// use thrown weapons as a distraction so use that functionality to make thrown objects work as distractions here, also i
// should be able to pick and throw objects like barrels and pots", then "once i grab an item it would be RT to throw it
// just like in oot"). Included by plugin.cpp inside its anonymous namespace after oif_hits.inl (needs itemtools::, ootsmash::, oifhits::,
// ootdrops::StripCollision, swim::Overlay, hitreact::, freeclimb::, ActivateInFront, MakeGearCopy, LinkJoint).
//
// Controls while following (OoT has the pad):
//   - A held (LiftHoldMs, 0.3 s) with a pot, urn, barrel, crate, sack, basket... in front: Link reaches down
//     (Lift_Ready_*) and lifts it over his head (Lift_Up_*), then carries it (Pose_* standing, Pose_*_Run running; upper
//     body only, so OoT's legs keep walking). A tapped does what it did before (open the barrel, take the pot...).
//   - RT while carrying: the throw (Lift_Throw_*, released at its frame 9 where the hands come forward). RT does nothing
//     else meanwhile (item_tools.inl asks TakeRT first).
// The throw is OoT's own (user: "the throw arc and max distance should be the same as in oot as well"), from the decomp
// (zeldaret/oot z_player.c Player_Action_80846578 -> func_8084409C, z_obj_tsubo.c / z_obj_kibako.c): the held actor gets
// Link's facing, speed = Link's speed + 8 units/frame, velocity.y = 12; then every 20 fps frame velocity.y += gravity
// (-1.2), capped at minVelocityY (-20 pots and rocks, -13 boxes), and pos += velocity, until it touches ground, a wall or
// an actor. Simulated here the same way, frame by frame at 20 fps (drawn in between), in OoT units turned into Skyrim's:
// 1 OoT unit = LiftOoTUnit metres (0.031: adult Link's eye line, 44.8 units in sAgeProperties, is the remake's 1.41 m
// head) x the follow Scale (70 units / metre). Standing, from over his head, that lands about 6 m out, as in OoT.
// Locked on, OoT keeps the same arc: Link faces the target (Z-targeting turns him) and throws along that line - so here
// the throw's yaw is the line to the Z-target and nothing else changes (out of OoT's range it falls short, as in OoT).
//   - A while carrying: standing still Link sets it down in front (Lift_Put_Box), moving he throws it - OoT's rule.
//   - Hit while carrying (a hit reaction starts): he drops it, as in OoT (it falls in front of him and breaks).
// Which clips: the remake's pot set (Pod) for pots / urns / jugs / vases / buckets / baskets, its box set for barrels,
// crates, sacks, kegs, boxes, its rock set for rocks / stones / skulls; child Link has his own copies ("Child_").
//
// The object: while lifted and in flight the real reference waits 3000 units under its spot (havok things keyframed so
// they don't fall) and a copy of its model (MakeGearCopy, hung from Link's Head joint as item_get.inl does) is drawn in
// his hands / along the arc. Where it lands the real reference is put back (upright, Link's yaw) and then:
//   - destructible (DEST data: Destructible Skyrim's barrels, pots, urns...) -> broken there with ootsmash's one-hit
//     DamageObject (its debris, its container spill, ootdrops' OoT drops), owned ones raising ootsmash::CrimeAlarm;
//   - otherwise it lies where it landed (havok clutter dynamic again).
// An actor in its path is hit: hostile ones take LiftThrowDamage x Link's melee damage and stagger (bosses barely
// flinch); a neutral one gets the engine's own melee hit (a crime, as for the slingshot). Skyrim's TESHitEvent is sent
// (Grab And Throw's bHitEventTarget: mods and scripts see the hit).
// Distraction (Grab And Throw's bDetectionEvent): every landing makes a detection event at the impact point -
// AIProcess::SetActorsDetectionEvent, the noise NPCs turn to and search ("What was that?") - loud for a break, normal
// otherwise. Grab And Throw's own [Events] bDetectionEvent / bHitEventTarget switches are read from its INI when it is
// installed (Data\SKSE\Plugins\po3_GrabAndThrow.ini), so turning them off there turns them off here too.
//
// Object Impact Framework (oif_hits.inl, included before this file): where a thrown thing lands, the object it struck and
// the ones right round it (oifhits::Gather, its radius + 30) get Skyrim's hit event from it (oifhits::SendHit, source =
// the thrown thing's base), and so does the thrown thing itself when it doesn't break - OIF's Hit rules see Link's throws.
// OoT's RT held (user: "can you disable RT on the oot side when and item is held"): Longshot's control pipe has no single
// button block (press injects, an exclusive stick covers the stick), so OoT's RT item is emptied while Link holds the thing
// - the item menu's own "Empty" request (the reader writes OoT's RT record and pulses OoT's pause, ~0.3 s, which lands
// in the lift, when OoT stops Link anyway) - and put back when it has left his hands (after the throw / set-down / drop),
// unless the RT item was changed meanwhile. A Skyrim-side RT item (potion, scrub seed, shout) has OoT's RT empty already.
// Saving while one is lifted or flying puts the real reference back first (never saved 3000 units under the floor).
// INI (any section; keys read by name): LiftThrow=1, LiftHoldMs=300, LiftReach=120, LiftMaxSize=110, LiftMaxHeight=130,
// LiftModelsPot / LiftModelsBox / LiftModelsRock (model path words), LiftOoTUnit=0.031, LiftThrowDamage=1.0,
// LiftDistract=1, LiftHitEvents=1.

namespace ootlift {

using Clock = std::chrono::steady_clock;

struct Config {
    bool loaded = false;
    bool on = true;
    float holdMs = 300.0f;
    float reach = 120.0f;
    float maxSize = 110.0f, maxHeight = 130.0f, minSize = 10.0f;
    float ootUnit = 0.031f;  // metres per OoT unit
    float damageMult = 1.0f;
    bool distract = true, hitEvents = true;
    std::vector<std::string> pod{"pot", "urn", "jug", "vase", "bucket", "basket", "pitcher", "jar", "bowl", "tankard"};
    std::vector<std::string> box{"barrel", "crate", "sack", "keg", "cask", "box", "chest_small", "bag"};
    std::vector<std::string> rock{"rock", "stone", "skull", "ore", "boulder_small"};
} g_cfg;

std::vector<std::string> SplitWords(const std::string& v) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : v + ",") {
        if (c == ',' || c == ';' || c == ' ') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return out;
}

void ReadIni(const char* path, const std::function<void(const std::string&, const std::string&)>& fn) {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[' || eq == std::string::npos) continue;
        auto trim = [](std::string v) {
            const auto a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
        };
        fn(trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
    }
}

void LoadSettings() {
    g_cfg.loaded = true;
    ReadIni("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini", [](const std::string& key, const std::string& value) {
        try {
            if (key == "LiftThrow") g_cfg.on = std::stoi(value) != 0;
            else if (key == "LiftHoldMs") g_cfg.holdMs = std::clamp(std::stof(value), 50.0f, 2000.0f);
            else if (key == "LiftReach") g_cfg.reach = std::clamp(std::stof(value), 40.0f, 300.0f);
            else if (key == "LiftMaxSize") g_cfg.maxSize = std::clamp(std::stof(value), 20.0f, 400.0f);
            else if (key == "LiftMaxHeight") g_cfg.maxHeight = std::clamp(std::stof(value), 20.0f, 400.0f);
            else if (key == "LiftOoTUnit") g_cfg.ootUnit = std::clamp(std::stof(value), 0.005f, 0.2f);
            else if (key == "LiftThrowDamage") g_cfg.damageMult = std::clamp(std::stof(value), 0.0f, 20.0f);
            else if (key == "LiftDistract") g_cfg.distract = std::stoi(value) != 0;
            else if (key == "LiftHitEvents") g_cfg.hitEvents = std::stoi(value) != 0;
            else if (key == "LiftModelsPot") g_cfg.pod = SplitWords(value);
            else if (key == "LiftModelsBox") g_cfg.box = SplitWords(value);
            else if (key == "LiftModelsRock") g_cfg.rock = SplitWords(value);
        } catch (...) {
        }
    });
    // Grab And Throw (po3, Nexus 120460) when it is installed: its own event switches for thrown objects
    bool gatFound = false;
    ReadIni("Data\\SKSE\\Plugins\\po3_GrabAndThrow.ini", [&](const std::string& key, const std::string& value) {
        gatFound = true;
        const std::string v = LowerStr(value);
        const bool on = v == "true" || v == "1";
        if (key == "bDetectionEvent") g_cfg.distract = g_cfg.distract && on;
        else if (key == "bHitEventTarget") g_cfg.hitEvents = g_cfg.hitEvents && on;
    });
    spdlog::info("lift: LiftThrow={} hold {:.0f} ms, reach {:.0f}, max size {:.0f} x {:.0f}, OoT unit {:.3f} m, "
                 "damage x{:.2f}, distraction {}, hit events {}{}",
                 g_cfg.on, g_cfg.holdMs, g_cfg.reach, g_cfg.maxSize, g_cfg.maxHeight, g_cfg.ootUnit,
                 g_cfg.damageMult, g_cfg.distract, g_cfg.hitEvents,
                 gatFound ? " (Grab And Throw's INI read)" : " (Grab And Throw's INI not found)");
}

// ---- what can be lifted
enum class Kind { Pod, Box, Rock };
const char* KindName(Kind k) { return k == Kind::Pod ? "Pod" : k == Kind::Box ? "Box" : "Rock"; }

const char* ModelOf(RE::TESBoundObject* base) {
    auto* m = base ? base->As<RE::TESModel>() : nullptr;
    return m && m->GetModel() && *m->GetModel() ? m->GetModel() : nullptr;
}

// The word list it matches (by its model's file name, then its whole path), or none.
std::optional<Kind> KindOf(const std::string& modelLower) {
    const auto slash = modelLower.find_last_of("\\/");
    const std::string file = slash == std::string::npos ? modelLower : modelLower.substr(slash + 1);
    for (const auto* text : {&file, &modelLower}) {
        // "potion" is no pot, "storage" no rock... the longer lists first: a "barrel" beats "bag"
        if (text->find("potion") != std::string::npos) continue;
        for (const auto& w : g_cfg.box) if (text->find(w) != std::string::npos) return Kind::Box;
        for (const auto& w : g_cfg.pod) if (text->find(w) != std::string::npos) return Kind::Pod;
        for (const auto& w : g_cfg.rock) if (text->find(w) != std::string::npos) return Kind::Rock;
    }
    return std::nullopt;
}

struct Candidate {
    RE::TESObjectREFR* ref = nullptr;
    Kind kind = Kind::Pod;
    float dist = 0.0f;
};

bool Liftable(RE::PlayerCharacter* player, RE::TESObjectREFR* ref, Kind& kind, std::string* why = nullptr) {
    auto no = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    if (!ref || ref == player || ref->IsDisabled() || ref->IsDeleted() || ref->IsMarkedForDeletion() || !ref->Is3DLoaded())
        return no("not loaded");
    if (ref->As<RE::Actor>()) return no("an actor");
    auto* base = ref->GetBaseObject();
    if (!base) return no("no base");
    switch (base->GetFormType()) {
        case RE::FormType::Misc:
        case RE::FormType::Container:
        case RE::FormType::Activator:
        case RE::FormType::MovableStatic:
            break;
        default:
            return no("not a lift type");
    }
    if (ref->GetFormFlags() & RE::TESObjectREFR::RecordFlags::kPersistent) return no("persistent (quest)");
    if (ref->extraList.HasType(RE::ExtraDataType::kAliasInstanceArray)) return no("a quest alias");
    if (ref->IsLocked()) return no("locked");
    const char* model = ModelOf(base);
    if (!model) return no("no model");
    const auto k = KindOf(LowerStr(model));
    if (!k) return no("not a pot / barrel / rock");
    const float s = ref->GetScale();
    const auto bmin = ref->GetBoundMin(), bmax = ref->GetBoundMax();
    const float w = std::max(bmax.x - bmin.x, bmax.y - bmin.y) * s, h = (bmax.z - bmin.z) * s;
    if (w > g_cfg.maxSize || h > g_cfg.maxHeight) return no("too big");
    if (std::max(w, h) < g_cfg.minSize) return no("too small");
    kind = *k;
    return true;
}

// The nearest liftable thing in front of Link within reach (a 50-degree cone, or anything right at his feet).
Candidate FindLiftable(RE::PlayerCharacter* player) {
    Candidate best;
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return best;
    const auto origin = player->GetPosition();
    const float h = player->GetAngleZ();
    const float fx = std::sin(h), fy = std::cos(h);
    float bestScore = 1e9f;
    tes->ForEachReferenceInRange(player, g_cfg.reach + 80.0f, [&](RE::TESObjectREFR* ref) {
        Kind kind;
        if (!Liftable(player, ref, kind)) return RE::BSContainer::ForEachResult::kContinue;
        const auto p = ref->GetPosition();
        const auto bmin = ref->GetBoundMin(), bmax = ref->GetBoundMax();
        const float radius = 0.5f * std::max(bmax.x - bmin.x, bmax.y - bmin.y) * ref->GetScale();
        const float dx = p.x - origin.x, dy = p.y - origin.y;
        const float d = std::hypot(dx, dy);
        const float edge = std::max(0.0f, d - radius);
        const float cosA = d > 1.0f ? (dx * fx + dy * fy) / d : 1.0f;
        if (edge > g_cfg.reach || p.z + bmin.z * ref->GetScale() > origin.z + 80.0f || p.z + bmax.z * ref->GetScale() < origin.z - 60.0f)
            return RE::BSContainer::ForEachResult::kContinue;
        if (cosA < 0.64f && edge > 25.0f) return RE::BSContainer::ForEachResult::kContinue;
        const float score = edge * (2.0f - cosA);
        if (score < bestScore) {
            bestScore = score;
            best = {ref, kind, edge};
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

// ---- the pad's A, held (XInput, as itemtools::PollPadA reads it)
bool PadAHeld() {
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
    if (!get) return false;
    for (std::uint32_t i = 0; i < 4; ++i) {
        Pad pad{};
        if (get(i, &pad) == 0 && (pad.buttons & 0x1000)) return true;  // XINPUT_GAMEPAD_A
    }
    return false;
}

// ---- state
enum class Phase { None, Pending, Ready, Up, Carry, Throw, Put };
const char* PhaseName(Phase p) {
    switch (p) {
        case Phase::Pending: return "waiting for the hold";
        case Phase::Ready: return "reaching down";
        case Phase::Up: return "lifting";
        case Phase::Carry: return "carrying";
        case Phase::Throw: return "throwing";
        case Phase::Put: return "setting down";
        default: return "idle";
    }
}

constexpr float kFps = 30.0f;
constexpr float kReadyLen = 6.0f / kFps, kUpLen = 12.0f / kFps;   // Lift_Ready_* / Lift_Up_* (measured: 6 / 12 frames)
constexpr float kThrowRelease = 9.0f / kFps;                       // Lift_Throw_*: the hands swing forward at frames 8-10
constexpr float kThrowOutFrom = 0.55f, kThrowOutLen = 0.2f;         // then he is upright again: out by 0.75 s
constexpr float kPutLen = 10.0f / kFps;                            // Lift_Put_Box
constexpr float kGrip = 0.3f;                                      // the hands hold it this far up its height
constexpr float kStoreDepth = 3000.0f;                             // the real reference waits this far under its spot

// One lifted thing: the real reference, its copy in Link's hands / in the air, the numbers to place them.
struct Held {
    RE::ObjectRefHandle ref;
    RE::FormID id = 0;
    Kind kind = Kind::Pod;
    bool havok = false;           // inventory clutter (MISC): keyframed while stored, dynamic again where it lands
    RE::NiPoint3 home{};          // where it stood (put back there if anything goes wrong)
    RE::NiPoint3 homeAngle{};
    RE::NiPoint3 bmin{}, bmax{};  // its bounds, model units
    float scale = 1.0f;
    float yawOff = 0.0f;          // its yaw minus Link's at the lift (kept while carried)
    float yaw = 0.0f;             // its yaw now
    RE::NiPoint3 center{};        // its bounds' centre in the world now (copy placed around it)
    RE::NiPointer<RE::NiNode> copy;
    RE::NiPointer<RE::NiNode> host;
    std::string model;
    // in flight: OoT's frame-by-frame motion (Skyrim units per 20 fps frame); drawn between prev and center
    RE::NiPoint3 vel{};
    RE::NiPoint3 prev{}, drawn{};
    float acc = 0.0f;             // time into the current OoT frame
    float flown = 0.0f;
    bool dropped = false;         // let go of (hit), not thrown: no actor hits
};

struct State {
    Phase phase = Phase::None;
    Clock::time_point phaseAt{};
    Candidate pending;
    RE::ObjectRefHandle pendingRef;
    std::optional<Held> held;
    std::vector<Held> flying;
    float lastClipT = 0.0f;
    RE::NiPoint3 lastPlayerPos{};
    bool lastPosValid = false;
    RE::NiPoint3 linkVel{};
    float poseW = 0.0f, runW = 0.0f, oneShotW = 0.0f;
    std::uint32_t lifts = 0, throws = 0, breaks = 0, hits = 0;
    std::string rtSaved;          // OoT's RT item emptied for the carry (put back after); "" = nothing to put back
    Clock::time_point eventSince{};
} g;

float Since(Clock::time_point t) { return std::chrono::duration<float>(Clock::now() - t).count(); }
void SetPhase(Phase p) {
    g.phase = p;
    g.phaseAt = Clock::now();
}

bool Carrying() { return g.held.has_value() && (g.phase == Phase::Carry || g.phase == Phase::Ready || g.phase == Phase::Up); }
bool Busy() { return g.phase != Phase::None && g.phase != Phase::Pending; }

RE::NiMatrix3 YawMatrix(float h) {
    RE::NiMatrix3 r;
    const float c = std::cos(h), s = std::sin(h);
    r.entry[0][0] = c;  r.entry[0][1] = s;  r.entry[0][2] = 0.0f;
    r.entry[1][0] = -s; r.entry[1][1] = c;  r.entry[1][2] = 0.0f;
    r.entry[2][0] = 0;  r.entry[2][1] = 0;  r.entry[2][2] = 1.0f;
    return r;
}
// its bounds' centre / bottom centre, as offsets from its origin in the world (yaw only)
RE::NiPoint3 CenterOffset(const Held& h, float yaw) {
    const RE::NiPoint3 c{0.5f * (h.bmin.x + h.bmax.x), 0.5f * (h.bmin.y + h.bmax.y), 0.5f * (h.bmin.z + h.bmax.z)};
    return YawMatrix(yaw) * (c * h.scale);
}
float HalfHeight(const Held& h) { return 0.5f * (h.bmax.z - h.bmin.z) * h.scale; }
float Radius(const Held& h) { return 0.5f * std::max(h.bmax.x - h.bmin.x, h.bmax.y - h.bmin.y) * h.scale; }

void DropCopy(Held& h) {
    if (h.copy && h.host) h.host->DetachChild(h.copy.get());
    h.copy.reset();
    h.host.reset();
}

// The real reference to `origin` (yaw only, upright), shown and solid there.
void PutRealAt(Held& h, const RE::NiPoint3& origin, float yaw) {
    auto ptr = h.ref.get();
    auto* r = ptr.get();
    if (!r) return;
    r->SetAngle({0.0f, 0.0f, yaw});
    r->SetPosition(origin);
    r->Update3DPosition(true);
    if (h.havok) r->SetMotionType(RE::hkpMotion::MotionType::kDynamic, true);
}

// Back where it was (anything went wrong, follow stopped, saving).
void RestoreHome(Held& h, const char* why) {
    DropCopy(h);
    auto ptr = h.ref.get();
    if (auto* r = ptr.get()) {
        r->SetAngle(h.homeAngle);
        r->SetPosition(h.home);
        r->Update3DPosition(true);
        if (h.havok) r->SetMotionType(RE::hkpMotion::MotionType::kDynamic, true);
    }
    spdlog::info("lift: {:08X} put back where it stood ({})", h.id, why);
}

// The ground under (x, y) from z down, or `none`.
float GroundAt(RE::PlayerCharacter* player, const RE::NiPoint3& p, float none) {
    return itemtools::GroundZOr(player, p.x, p.y, p.z, none);
}

// ---- OoT's RT emptied while Link holds something
void RequestRt(const char* value, const char* why) {
    auto* b = itemmenu::g_items;
    if (!b) return;
    std::memset(b->requestValue, 0, sizeof(b->requestValue));
    std::memcpy(b->requestValue, value, std::min(sizeof(b->requestValue) - 1, std::strlen(value)));
    const auto seq = b->requestSeq.load() + 1;
    b->requestSeq.store(seq, std::memory_order_release);
    spdlog::info("lift: OoT's RT -> {} ({}; request {})", value, why, seq);
}
void HoldOoTRt() {
    if (!g.rtSaved.empty() || !itemmenu::g_items) return;
    if (itemmenu::g_rtScrubSeed || itemmenu::g_rtPotion.load() || thuum::OnRt()) return;  // OoT's RT is empty already
    ootbridge::ItemsBlock snap{};
    if (!itemmenu::Snapshot(snap)) return;
    const std::string rt(snap.rtValue, strnlen(snap.rtValue, sizeof(snap.rtValue)));
    if (rt.empty() || rt == "Empty") return;
    g.rtSaved = rt;
    RequestRt("Empty", std::format("Link lifts something; {} put back after", rt).c_str());
}
void GiveBackOoTRt() {
    if (g.rtSaved.empty()) return;
    const std::string saved = std::move(g.rtSaved);
    g.rtSaved.clear();
    ootbridge::ItemsBlock snap{};
    if (!itemmenu::g_items || !itemmenu::Snapshot(snap)) return;
    const std::string rt(snap.rtValue, strnlen(snap.rtValue, sizeof(snap.rtValue)));
    // something else chosen meanwhile (the item menu, a Skyrim-side item): that stays
    if ((!rt.empty() && rt != "Empty" && rt != saved) || itemmenu::g_rtScrubSeed || itemmenu::g_rtPotion.load() || thuum::OnRt()) {
        spdlog::info("lift: OoT's RT not given back ({} chosen meanwhile)", rt.empty() ? "a Skyrim item" : rt);
        return;
    }
    if (rt == saved) return;
    RequestRt(saved.c_str(), "nothing in Link's hands any more");
}

// ---- lifting
bool StartLift(RE::PlayerCharacter* player, RE::TESObjectREFR* ref, Kind kind) {
    auto* base = ref->GetBaseObject();
    const char* model = ModelOf(base);
    if (!model) return false;
    Held h;
    h.ref = ref->GetHandle();
    h.id = ref->GetFormID();
    h.kind = kind;
    h.havok = base->Is(RE::FormType::Misc);
    h.home = ref->GetPosition();
    h.homeAngle = ref->GetAngle();
    h.bmin = ref->GetBoundMin();
    h.bmax = ref->GetBoundMax();
    h.scale = ref->GetScale();
    h.yaw = ref->GetAngleZ();
    h.yawOff = h.yaw - player->GetAngleZ();
    h.center = h.home + CenterOffset(h, h.yaw);
    h.model = model;
    g.held = std::move(h);
    SetPhase(Phase::Ready);
    HoldOoTRt();  // OoT's RT does nothing while he holds it
    // the extra stuff Link holds goes away (OoT: no lifting with a tool out)
    itemtools::PutHammerAway("lifting");
    itemtools::PutStickAway("lifting");
    itemtools::PutSlingAway("lifting");
    itemtools::PutBowAway(player, "lifting");
    ++g.lifts;
    spdlog::info("lift: Link lifts {:08X} ({} {:08X}, {}, {} set, {:.0f} x {:.0f} u){}", ref->GetFormID(),
                 RE::FormTypeToString(base->GetFormType()), base->GetFormID(), model, KindName(kind),
                 std::max(g.held->bmax.x - g.held->bmin.x, g.held->bmax.y - g.held->bmin.y) * g.held->scale,
                 (g.held->bmax.z - g.held->bmin.z) * g.held->scale,
                 ootsmash::DestData(base) ? ", destructible" : "");
    return true;
}

// The moment it leaves the ground (Lift_Up starts): the real one goes into storage, the copy takes over.
void TakeOffGround(RE::PlayerCharacter*) {
    auto& h = *g.held;
    auto ptr = h.ref.get();
    auto* r = ptr.get();
    if (!r) return;
    if (h.havok) r->SetMotionType(RE::hkpMotion::MotionType::kKeyframed, true);
    r->SetPosition({h.home.x, h.home.y, h.home.z - kStoreDepth});
    r->Update3DPosition(true);
}

// ---- A and RT
// Follow's A with OoT's action button free (plugin.cpp, before ActivateInFront). true: taken here.
bool OnA(RE::PlayerCharacter* player) {
    if (!g_cfg.loaded) LoadSettings();
    if (!g_cfg.on || !player) return false;
    if (g.phase == Phase::Carry && g.held) {
        // OoT (Player_CanThrowCarriedActor): below 1.1 units/frame he sets it down, faster he throws it
        const float speed = std::hypot(g.linkVel.x, g.linkVel.y);
        if (speed > 1.1f * g_cfg.ootUnit * std::max(1.0f, g_settings.scale) * 20.0f) {
            SetPhase(Phase::Throw);
            PlayLinkVoice("bomb_throw");
            spdlog::info("lift: A while moving ({:.0f} u/s): throw", speed);
        } else {
            SetPhase(Phase::Put);
            spdlog::info("lift: A standing: setting it down");
        }
        return true;
    }
    if (Busy()) return true;  // mid-lift / mid-throw: A does nothing else
    if (!itemtools::g_bombs.empty()) return false;  // a bomb in hand: A is the bomb's (item_tools.inl)
    const auto c = FindLiftable(player);
    if (!c.ref) return false;
    g.pending = c;
    g.pendingRef = c.ref->GetHandle();
    SetPhase(Phase::Pending);
    return true;
}

// item_tools.inl's RT presses: true when they throw what Link carries (the RT item is not used).
bool TakeRT(int presses) {
    if (presses <= 0 || !g.held) return false;
    if (g.phase == Phase::Carry) {
        SetPhase(Phase::Throw);
        PlayLinkVoice("bomb_throw");
        spdlog::info("lift: RT: throw");
    }
    return Busy();  // anything in his hands: RT is the throw's
}

// ---- in the air
// Skyrim units per OoT unit (follow's Scale = Skyrim units per metre)
float K() { return g_cfg.ootUnit * std::max(1.0f, g_settings.scale); }
constexpr float kOoTFrame = 1.0f / 20.0f;   // OoT's game logic runs at 20 fps
float MinVelZ(const Held& h) { return (h.kind == Kind::Box ? -13.0f : -20.0f) * K(); }  // minVelocityY

void Launch(RE::PlayerCharacter* player, bool dropped) {
    auto h = std::move(*g.held);
    g.held.reset();
    h.dropped = dropped;
    h.flown = 0.0f;
    h.prev = h.drawn = h.center;
    h.acc = 0.0f;
    if (dropped) {
        h.vel = {0.0f, 0.0f, 0.0f};
    } else {
        // OoT: world.rot.y = Link's facing; speed = Link's speed + 8; velocity.y = 12 (units per frame)
        RE::NiPoint3 dir = itemtools::Forward(player);
        if (RE::Actor* target = itemtools::LockedOn()) {
            const auto tp = target->GetPosition();
            const float dx = tp.x - h.center.x, dy = tp.y - h.center.y, d = std::hypot(dx, dy);
            if (d > 1.0f) {
                dir = {dx / d, dy / d, 0.0f};
                spdlog::info("lift: thrown along the line to the Z-target {} ({:.0f} u away)", target->GetName(), d);
            }
        }
        const float linkSpeed = std::hypot(g.linkVel.x, g.linkVel.y) * kOoTFrame;  // Skyrim units per OoT frame
        const float speed = linkSpeed + 8.0f * K();
        h.vel = {dir.x * speed, dir.y * speed, 12.0f * K()};
        spdlog::info("lift: thrown {:08X}: {:.1f} + 8 OoT units/frame ahead, 12 up (Skyrim {:.0f} u/s, {:.0f} u/s up)", h.id,
                     linkSpeed / K(), speed / kOoTFrame, h.vel.z / kOoTFrame);
        ++g.throws;
    }
    g.flying.push_back(std::move(h));
}

// A real hit on the actor from the thrown thing.
void HitActor(RE::PlayerCharacter* player, RE::Actor* a, Held& h, const RE::NiPoint3& at) {
    const bool hostile = a->IsHostileToActor(player);
    const float dmg = g_cfg.damageMult * itemtools::MeleeDamage(player);
    if (auto hitFn = EngineMeleeHit(); hitFn && !hostile) {
        hitFn(player, a, nullptr, false);  // a neutral one: the engine's own hit (a crime, as Skyrim's)
    } else if (hostile && dmg > 0.0f) {
        a->DoDamage(dmg, player, false);
    }
    const RE::NiPoint3 dir = h.vel.Length() > 1.0f ? h.vel / h.vel.Length() : itemtools::Forward(player);
    const float hitFrom = std::atan2(-dir.x, -dir.y) - a->GetAngleZ();
    float rel = std::fmod(hitFrom, 6.2831853f);
    if (rel < 0.0f) rel += 6.2831853f;
    const bool big = itemtools::IsBoss(a) || itemtools::ActorHeight(a) > 250.0f;
    a->SetGraphVariableFloat("staggerDirection", rel / 6.2831853f);
    a->SetGraphVariableFloat("staggerMagnitude", big ? 0.15f : 0.6f);
    a->NotifyAnimationGraph("staggerStart");
    if (g_cfg.hitEvents) {
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            auto ptr = h.ref.get();
            auto* base = ptr ? ptr->GetBaseObject() : nullptr;
            RE::TESHitEvent e(a, player, base ? base->GetFormID() : 0, 0, RE::TESHitEvent::Flag::kNone);
            events->SendEvent<RE::TESHitEvent>(&e);
        }
    }
    ++g.hits;
    spdlog::info("lift: {:08X} hits {} ({}, {:.1f} damage, stagger {:.2f}) at ({:.0f}, {:.0f}, {:.0f})", h.id, a->GetName(),
                 hostile ? "hostile" : "neutral: engine hit", hostile ? dmg : 0.0f, big ? 0.15f : 0.6f, at.x, at.y, at.z);
}

// The noise NPCs turn to (Grab And Throw's detection event on impact).
void Distract(RE::PlayerCharacter* player, const RE::NiPoint3& at, bool loud, RE::TESObjectREFR* ref) {
    if (!g_cfg.distract) return;
    auto* proc = player->GetActorRuntimeData().currentProcess;
    if (!proc) return;
    const auto level = RE::AIFormulas::GetSoundLevelValue(loud ? RE::SOUND_LEVEL::kLoud : RE::SOUND_LEVEL::kNormal);
    proc->SetActorsDetectionEvent(player, at, level, ref);
    spdlog::info("lift: noise at ({:.0f}, {:.0f}, {:.0f}), sound level {} ({}): a distraction", at.x, at.y, at.z, level,
                 loud ? "loud" : "normal");
}

// It came down at `at` (its centre): the real one is put there, then broken if it can be.
void Land(RE::PlayerCharacter* player, Held& h, const RE::NiPoint3& at, const char* how, RE::TESObjectREFR* onto = nullptr) {
    auto ptr = h.ref.get();
    auto* r = ptr.get();
    DropCopy(h);
    if (!r) {
        spdlog::info("lift: {:08X} gone before it landed", h.id);
        return;
    }
    // on the ground under the impact (its bottom on it), within 300 below; else where it hit
    const float half = HalfHeight(h);
    const float ground = GroundAt(player, {at.x, at.y, at.z + 20.0f}, at.z - half - 300.0f);
    const float bottom = ground < at.z - half - 299.0f ? at.z - half : ground;
    RE::NiPoint3 origin = RE::NiPoint3{at.x, at.y, bottom + half} - CenterOffset(h, h.yaw);
    PutRealAt(h, origin, h.yaw);
    auto* base = r->GetBaseObject();
    const auto* dest = ootsmash::DestData(base);
    const bool breaks = dest && dest->health > 0;
    if (breaks) {
        ootsmash::CrimeAlarm(player, r);
        r->DamageObject(static_cast<float>(dest->health) + 1.0f, true);
        ++g.breaks;
    } else {
        itemtools::SpawnExplosion(player, itemtools::kExplDustMedSound, {at.x, at.y, bottom + 4.0f});
    }
    Distract(player, at, breaks, r);
    // Object Impact Framework: what it struck and what is right round it take the hit (and the thing itself, unbroken)
    if (oifhits::g_cfg.on && base) {
        std::vector<RE::TESObjectREFR*> targets;
        if (onto && onto != r && oifhits::Hittable(player, onto)) targets.push_back(onto);
        for (auto* t : oifhits::Gather(player, at, Radius(h) + 30.0f, true, 4, 80.0f, 80.0f))
            if (t != r && std::find(targets.begin(), targets.end(), t) == targets.end()) targets.push_back(t);
        if (!breaks && oifhits::Hittable(player, r)) targets.push_back(r);
        for (auto* t : targets) oifhits::SendHit(player, t, base->GetFormID());
        if (!targets.empty()) spdlog::info("lift: {} OIF hit(s) where {:08X} came down", targets.size(), h.id);
    }
    spdlog::info("lift: {:08X} {} at ({:.0f}, {:.0f}, {:.0f}) after {:.0f} u -> {}", h.id, how, at.x, at.y, at.z, h.flown,
                 breaks ? "broken (Destructible)" : "lies there");
}

// One OoT frame of the thing in the air (ObjTsubo_Thrown: velocity.y += gravity, capped; pos += velocity). true: it landed.
bool FlightFrame(RE::PlayerCharacter* player, Held& h) {
    h.vel.z = std::max(h.vel.z - 1.2f * K(), MinVelZ(h));
    const RE::NiPoint3 next = h.center + h.vel;
    if (!h.dropped) {
        // its collider against actors along the frame's move (points up to ~10 units apart)
        const int n = std::clamp(static_cast<int>(h.vel.Length() / 10.0f) + 1, 1, 12);
        for (int i = 1; i <= n; ++i) {
            const RE::NiPoint3 p = h.center + h.vel * (static_cast<float>(i) / static_cast<float>(n));
            if (auto* a = itemtools::ActorNear(player, p, Radius(h) + 20.0f)) {
                HitActor(player, a, h, p);
                Land(player, h, p, "hit");
                return true;
            }
        }
    }
    // ground or wall: its bottom on the way down, its centre otherwise
    const RE::NiPoint3 down{0.0f, 0.0f, h.vel.z < 0.0f ? HalfHeight(h) : 0.0f};
    RE::TESObjectREFR* struck = nullptr;
    float f = 2.0f;
    if (auto* cell = player->GetParentCell(); cell && cell->GetbhkWorld()) {
        RE::CFilter filter;
        player->GetCollisionFilterInfo(filter);
        f = CastIgnoringActors(cell->GetbhkWorld(), filter, h.center, next - down, &struck);
    }
    if (f <= 1.0f) {
        const RE::NiPoint3 at = h.center + (next - h.center) * std::max(0.0f, f - 0.02f);
        Land(player, h, at, h.dropped ? "dropped" : "landed", struck);
        return true;
    }
    h.flown += (next - h.center).Length();
    h.prev = h.center;
    h.center = next;
    if (h.flown > 6000.0f || h.center.z < h.home.z - 4000.0f) {
        Land(player, h, h.center, "lost in flight");
        return true;
    }
    return false;
}

void FlightTick(RE::PlayerCharacter* player, float dt) {
    for (std::size_t i = 0; i < g.flying.size();) {
        auto& h = g.flying[i];
        bool done = false;
        h.acc += dt;
        while (!done && h.acc >= kOoTFrame) {
            h.acc -= kOoTFrame;
            done = FlightFrame(player, h);
        }
        if (done) {
            g.flying.erase(g.flying.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            // drawn between OoT's frames
            h.drawn = h.prev + (h.center - h.prev) * std::clamp(h.acc / kOoTFrame, 0.0f, 1.0f);
            ++i;
        }
    }
}

// ---- everything back (follow off, saving, loading)
void ResetAll(const char* why, bool restore) {
    if (g.held) {
        if (restore) RestoreHome(*g.held, why);
        else DropCopy(*g.held);
        g.held.reset();
    }
    for (auto& h : g.flying) {
        if (restore) RestoreHome(h, why);
        else DropCopy(h);
    }
    g.flying.clear();
    if (g.phase != Phase::None) spdlog::info("lift: {} while {}", why, PhaseName(g.phase));
    SetPhase(Phase::None);
    if (std::string_view(why) != "loading") GiveBackOoTRt();
    g.rtSaved.clear();
}
void OnSaveOrLoad(const char* why) { ResetAll(why, std::string_view(why) == "saving"); }

// ---- main thread, every frame
void Tick(RE::PlayerCharacter* player, bool loaded, bool inEvent) {
    if (!g_cfg.loaded) LoadSettings();
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    if (!player || !loaded) return;
    // Link's own speed (Skyrim units / s), for A's throw-or-put and the throw's carry
    const auto pp = player->GetPosition();
    if (g.lastPosValid && dt > 0.0f) {
        const RE::NiPoint3 v = (pp - g.lastPlayerPos) / dt;
        g.linkVel = g.linkVel * 0.7f + v * 0.3f;
    }
    g.lastPlayerPos = pp;
    g.lastPosValid = true;

    const bool following = g_cfg.on && g_engaged && g_ootHasPad && !player->IsDead() && !player->IsOnMount() &&
                           !IsSkyrimSeated(player);
    if (!following) {
        if (g.held || !g.flying.empty() || g.phase != Phase::None) {
            // what is in the air lands now; what is in his hands goes back where it was
            for (auto& h : g.flying) Land(player, h, h.center, "landed (follow off)");
            g.flying.clear();
            ResetAll("follow mode off", true);
        }
        return;
    }
    FlightTick(player, dt);

    if (!inEvent) g.eventSince = {};
    else if (g.eventSince.time_since_epoch().count() == 0) g.eventSince = now;
    const bool longEvent = inEvent && Since(g.eventSince) > 0.6f;  // not the RT change's 0.3 s pause pulse
    const float t = Since(g.phaseAt);
    switch (g.phase) {
        case Phase::Pending: {
            auto ptr = g.pendingRef.get();
            auto* ref = ptr.get();
            if (!ref) {
                SetPhase(Phase::None);
                break;
            }
            if (!PadAHeld()) {
                // a tap: A does what it always did
                SetPhase(Phase::None);
                ActivateInFront(player);
                break;
            }
            if (t * 1000.0f >= g_cfg.holdMs) {
                Kind kind;
                std::string why;
                if (longEvent || !Liftable(player, ref, kind, &why)) {
                    spdlog::info("lift: hold on {:08X} refused ({})", ref->GetFormID(), inEvent ? "OoT event" : why);
                    SetPhase(Phase::None);
                } else if (!StartLift(player, ref, kind)) {
                    SetPhase(Phase::None);
                }
            }
            break;
        }
        case Phase::Ready:
            if (t >= kReadyLen) {
                TakeOffGround(player);
                SetPhase(Phase::Up);
            }
            break;
        case Phase::Up:
            if (t >= kUpLen) SetPhase(Phase::Carry);
            break;
        case Phase::Throw:
            if (g.held && t >= kThrowRelease) Launch(player, false);
            if (t >= kThrowOutFrom + kThrowOutLen) {
                SetPhase(Phase::None);
                GiveBackOoTRt();
            }
            break;
        case Phase::Put:
            if (g.held && t >= kPutLen) {
                auto h = std::move(*g.held);
                g.held.reset();
                // on the ground under where his hands put it
                const float half = HalfHeight(h);
                const float ground = GroundAt(player, {h.center.x, h.center.y, h.center.z + 40.0f}, pp.z);
                const RE::NiPoint3 origin = RE::NiPoint3{h.center.x, h.center.y, ground + half} - CenterOffset(h, h.yaw);
                DropCopy(h);
                PutRealAt(h, origin, h.yaw);
                spdlog::info("lift: {:08X} set down at ({:.0f}, {:.0f}, {:.0f})", h.id, origin.x, origin.y, origin.z);
            }
            if (t >= kPutLen + 0.15f) {
                SetPhase(Phase::None);
                GiveBackOoTRt();
            }
            break;
        default:
            break;
    }
    // things that end a carry: OoT's cutscene puts it back; a hit, water, a climb make him drop it
    if (g.held && (g.phase == Phase::Ready || g.phase == Phase::Up || g.phase == Phase::Carry)) {
        if (longEvent) {
            ResetAll("OoT event or cutscene", true);
        } else if (g.phase == Phase::Ready) {
            if (hitreact::Active() || swim::Active()) ResetAll("hit or in water before the lift", true);
        } else if (hitreact::Active() || swim::Active() || freeclimb::Holding() || g_mantle.active) {
            spdlog::info("lift: dropped ({})", hitreact::Active() ? "Link was hit" : swim::Active() ? "in water" : "climbing");
            Launch(player, true);
            SetPhase(Phase::None);
            GiveBackOoTRt();
        }
    }
}

// ---- Link's pose (after the live pose, with the other overlays)
int Clip(const std::string& name) {
    static std::unordered_map<std::string, int> cache;
    auto it = cache.find(name);
    if (it == cache.end()) {
        it = cache.emplace(name, g_mantleAnims.Find(name)).first;
        if (it->second < 0) spdlog::warn("lift: {} missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)", name);
        else spdlog::info("lift: clip {} ready", name);
    }
    return it->second;
}
std::string ClipName(const char* what, Kind k) {
    return std::format("{}{}_{}", g_linkChild ? "Child_" : "", what, KindName(k));
}
std::string ClipName(const char* what) { return std::format("{}{}", g_linkChild ? "Child_" : "", what); }

void OneShot(int clip, float t, float w, bool upper) {
    if (clip < 0 || w <= 0.0f) return;
    const float len = g_mantleAnims.clips[static_cast<std::size_t>(clip)].Duration();
    swim::Overlay(clip, std::clamp(t, 0.0f, std::max(0.0f, len - 0.001f)), Smooth01(w), true, upper);
}

void PoseOverlay() {
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    const bool carrying = g.held && g.phase == Phase::Carry;
    const bool throwing = g.phase == Phase::Throw;
    g.poseW = std::clamp(g.poseW + (carrying ? dt : -dt) / 0.12f, 0.0f, 1.0f);
    const float speed = std::hypot(g.linkVel.x, g.linkVel.y);
    g.runW = std::clamp(g.runW + ((speed > 250.0f) ? dt : -dt) / 0.2f, 0.0f, 1.0f);
    if (g.phase == Phase::None && g.poseW <= 0.0f) return;
    if (!LoadMantleAnims()) return;
    static Kind lastKind = Kind::Pod;
    if (g.held) lastKind = g.held->kind;
    const Kind kind = lastKind;
    const float t = Since(g.phaseAt);
    // carrying: the hold over his head, standing / running (upper body: OoT's legs walk)
    if (g.poseW > 0.0f) {
        static float poseT = 0.0f;
        poseT += dt;
        const int pose = Clip(ClipName("Pose", kind));
        if (pose >= 0) swim::Overlay(pose, poseT, Smooth01(g.poseW), true, true);
        const int run = Clip(ClipName("Pose", kind) + "_Run");
        if (run >= 0 && g.runW > 0.0f) swim::Overlay(run, poseT, Smooth01(g.poseW) * Smooth01(g.runW), true, true);
    }
    switch (g.phase) {
        case Phase::Ready:  // reaching down: the whole body (OoT stops him to lift)
            OneShot(Clip(ClipName("Lift_Ready", kind)), t, t / 0.08f, false);
            break;
        case Phase::Up:
            OneShot(Clip(ClipName("Lift_Up", kind)), t, 1.0f, false);
            break;
        case Phase::Throw:  // the throw over the upper body: he can throw walking
            OneShot(Clip(ClipName("Lift_Throw", kind)), t, std::min(t / 0.05f, (kThrowOutFrom + kThrowOutLen - t) / kThrowOutLen), true);
            break;
        case Phase::Put:
            OneShot(Clip(ClipName("Lift_Put_Box")), t, std::min(t / 0.06f, (kPutLen + 0.15f - t) / 0.15f), false);
            break;
        default:
            break;
    }
}

// The copy of `h` with its bounds' centre at `center`, upright at yaw `h.yaw` (hung from Link's Head joint).
bool PlaceCopy(Held& h, const RE::NiPoint3& center) {
    auto* headJoint = LinkJoint("Head");
    if (!headJoint) {
        DropCopy(h);
        return false;
    }
    if (h.host.get() != headJoint) DropCopy(h);
    if (!h.copy) {
        auto* m = MakeGearCopy(h.model.c_str(), 4);
        if (!m) {
            static std::set<std::string> warned;
            if (warned.insert(h.model).second) spdlog::warn("lift: {} not loaded for Link's hands", h.model);
            return false;
        }
        ootdrops::StripCollision(m, 0);
        m->SetAppCulled(false);
        headJoint->AttachChild(m, true);
        h.copy.reset(m);
        h.host.reset(headJoint);
    }
    const RE::NiPoint3 origin = center - CenterOffset(h, h.yaw);
    const auto& hw = h.host->world;
    const float hs = hw.scale > 1e-4f ? hw.scale : 1.0f;
    h.copy->local.translate = (hw.rotate.Transpose() * (origin - hw.translate)) / hs;
    h.copy->local.rotate = hw.rotate.Transpose() * YawMatrix(h.yaw);
    h.copy->local.scale = h.scale / hs;
    RE::NiUpdateData u{};
    h.copy->Update(u);
    return true;
}

// After Link's model has its world transforms for the frame: what he holds between his hands, what flies.
void PlaceHeld() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (g.held && player) {
        auto& h = *g.held;
        h.yaw = player->GetAngleZ() + h.yawOff;
        const bool inHands = g.phase == Phase::Up || g.phase == Phase::Carry || g.phase == Phase::Throw || g.phase == Phase::Put;
        if (inHands) {
            auto* l = LinkJoint("Weapon_L");
            auto* r = LinkJoint("Weapon_R");
            if (l && r) {
                const RE::NiPoint3 mid = (l->world.translate + r->world.translate) * 0.5f;
                // its bottom kGrip of its height under the hands; eased off the ground over the lift's first 0.15 s
                const RE::NiPoint3 want{mid.x, mid.y, mid.z - (2.0f * kGrip - 1.0f) * HalfHeight(h)};
                const float a = g.phase == Phase::Up ? Smooth01(Since(g.phaseAt) / 0.15f) : 1.0f;
                const RE::NiPoint3 rest = h.home + CenterOffset(h, h.yaw);
                h.center = rest + (want - rest) * a;
            }
        }
        // on the ground still (reaching down): the real one is drawn
        if (g.phase == Phase::Ready) {
            DropCopy(h);
        } else if (!PlaceCopy(h, h.center) && g.phase == Phase::Up) {
            // no copy to draw: give up on it, it stays where it was
            RestoreHome(h, "its model would not load for Link's hands");
            g.held.reset();
            SetPhase(Phase::None);
        }
    }
    for (auto& h : g.flying) PlaceCopy(h, h.drawn);
}

}  // namespace ootlift
