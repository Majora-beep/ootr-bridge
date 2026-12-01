// ---- OoT's hit reactions on Link, by the kind of damage; OoT's knockdown in place of Skyrim's ragdoll -------------
// User, 2026-11-30: "can you add hit reacts for link like in oot, the reaction should be different based on the type of
// damage link takes like in oot", then "also add in oot style ragdolls when link gets hit with a powerful attack, make
// sure they dont function at all like skyrim ragdolls as they are too punishing". Included by plugin.cpp after
// animated_interactions.inl (needs g_link, g_mantleAnims, swim::Overlay, LinkJoint, kModelUnits, Smooth01).
//
// OoT's Player picks a damage response per hit (z_player.c, func_80837C0C): a small knockback (Link flinches and slides
// back a step), a large one (thrown off his feet, lands flat, gets up), frozen in ice, or an electric shock; fire also
// sets him burning. OoT has no ragdoll: a strong hit is the large knockback, about two seconds from hit to standing,
// with a moment of invincibility after it. The remake plays these from Player_Adult_01/02_Animation (sampled with
// AnimSample -> work/link_damage_anims.json, baked into OoTBridgeLinkAnims.bin by tools/bake_link_anims.py). Read with
// forward kinematics (2026-11-30): a clip's suffix is the side the hit comes from (Damage_S_F = hit from the front,
// head thrown back), and each launch lands in the get-up of the same letter (Damage_L_F_Random_A ends lying on his back
// 0.92 m up = Damage_Down_F_StandUp's first frame on the ground).
//
// Skyrim hit -> reaction (TESHitEvent on the player while following; the share = health lost / max health):
//   fire (MagicDamageFire on the spell, enchantment or weapon's enchantment) -> Damage_Burning, flames on him
//   frost (MagicDamageFrost)  -> frozen: his pose held in an ice shader for HitReactFrozen s, then the ice breaks
//   shock (MagicDamageShock)  -> Damage_Electric_St + Damage_Electric, sparks on him
//   physical, share < 3 %     -> Damage_Though (a jolt of the upper body; his legs keep OoT's step)
//   physical                  -> Damage_S_<side>, a short slide away from the attacker
//   power attack / stagger / share >= HitReactMediumShare -> Damage_M_<side>, a longer slide
//   share >= HitReactKnockdownShare, or Skyrim would knock the player down -> OoT's knockdown (below)
//   swimming: Damage_Swim on the upper body (his swim pose keeps him at the surface); riding: the rider's own clip
//   fall damage (FallDamage in plugin.cpp), in two tiers as in OoT (user, 2026-11-30: "Yes, add tiers"):
//     less than HitReactFallCollapseShare of his health -> the hard landing: Damage_Land's crouch, Damage_Land_Stand
//     more -> he collapses: Damage_Land's first 5 frames (the legs buckle) into Damage_Down_Half_StandUp (down on his
//     knees, slumped forward - knees on the ground, hips 0.39 m at its frame 0 - then up), with the knockdown's melee
//     invincibility. Its get-up plays at HitReactGetUpSpeed / 1.5 (the clip is 2 s, the side get-ups 2.7 s): 1x at
//     the default, moving again ~1.6 s after landing
// While a reaction plays, OoT's input is held (kWantsPad, as the item get does): Link stands where the hit put him, as
// in OoT. A blocked hit plays nothing (the shield's own code answers it).
//
// The knockdown in place of Skyrim's ragdoll: every way Skyrim knocks an actor down goes through
// AIProcess::KnockExplosion (AE ID 39895; 10 callers - ProcessHit's attack-data knockdowns such as giants' clubs,
// Papyrus PushActorAway, shout and spell pushes). Its entry is hooked (5-byte prologue `mov [rsp+18h], rbx`, checked
// before writing): for the player while following it never runs. Link instead flies back HitReactKnockPush units in
// Damage_L_<side> (0.45 s, an arc), lands flat and gets up with Damage_Down_<side>_StandUp at HitReactGetUpSpeed (1.5x:
// moving again ~1.9 s after the hit). No physics, no tumbling down slopes, no lying helpless while enemies queue up: for
// the knockdown and HitReactInvincible s after it melee hits on him do nothing (OoT's invincibility frames; magic is
// left alone). Off with HitReactKnockdown=0 (Skyrim's ragdoll as it is). Follow off: Skyrim's own everything.
//
// Hit in the air (user, 2026-12-01: "did you also add the react for if link gets hit in air while hes jumping"): as
// in OoT, a hit while Link is off the ground (OoT's jump: g_jumpLift; follow's fall off a ledge: g_fall) knocks him out
// of the air - a small or medium knockback becomes the knockdown: thrown back in Damage_L_<side>, held lying flat in
// the air while OoT's jump / follow's fall brings him down (2 s at most), then the get-up once he is on the ground.
// Light jolts and the elemental reactions stay as they are. HitReactAirKnockdown=0: hits in the air react as on the
// ground.
//
// More (user, 2026-12-01: "add the react for when link gets hit underwater, and any other relevant hit reacts that
// arent already added"):
//   under the water (swim::g_bed: the Iron Boots on the bottom, or diving) -> Damage_Underwater (the whole body on the
//     bottom, the upper body while diving); fire there is just a hit; no knockdown under water
//   a hit on his shield (Skyrim's kHitBlocked) -> Guard_Hit, a short shove; a blocked power attack / bash -> Knockback,
//     shoved 120 units back behind the shield. OoT's input is not held for these: his guard (the held button) stays up.
//     No red flash (nothing got through).
//   young Link plays his own damage set ("Child_" clips: his launch lifts Root 0.60 m and he lies with his hips at
//     0.11 m) instead of the adult clips scaled; he has no Knockback, so a blocked power attack is Guard_Hit, shoved.
//
// Deaths (user, 2026-12-01: "add deaths but make sure they work properly in skyrim"). Before: death stopped follow, and
// adult Link's model copied Skyrim's death ragdoll (young Link's kept standing in OoT's live pose; with
// ModelNeedsFollow=1 the model went). Now, when the player dies while following, Link plays the remake's own death
// for how he died and stays down where he fell until the reload:
//   on the ground: Die_L / Die_R (the side of the last hit; staggers, drops to his knees and slumps); running (OoT pace
//     over 3 m/s): Die_Run_FootL / R (stumbles ~1.2 m on and collapses); killed by a fall's landing: Die_Land
//   in the air (OoT's jump, a ledge fall) or on a horse: Die_Air while he drops to the ground below (gravity, from the
//     saddle beside the horse), then lying face down (Damage_Down_B_StandUp's first frame - Die_Air ends tipped
//     forward, as that frame lies)
//   at the surface: Die_Underwater lowered 1 m (adult; young Link 0.65) - upright in the water, then floating on his
//     back; under it: Die_Underwater (diving) / Die_Heavy_Underwater (on the bottom in the Iron Boots; adult only)
// Young Link plays his own ("Child_" clips). The state is the frame before death (follow has stopped by the death frame).
// Working with Skyrim: the model stays while dead whatever ModelNeedsFollow says, is never handed to Skyrim's death
// ragdoll (plugin.cpp's LinkModelFrame asks Dying()), and is pinned in the world where he died (PinDeath: the model's
// root placed against the player's 3D each frame), so the hidden body's ragdoll sliding or being thrown can't drag him
// around. Eyes shut as before (itemmodels::ClosedEyes). It ends when the player is alive again (a load). With no
// live OoT pose the clip plays over the bind pose. HitReactDeaths=0: Skyrim's death as before.
//
// Rolling into a wall (user, 2026-12-01: "the roll into wall isnt working, at least with adult link" - there was no
// bonk for either age: OoT rolls on its open field, and the guest flags carry no roll state). The roll is read from
// Link's own pose (SampleRoll, every frame after it is posed): moving over 2.5 m/s on the ground with his head
// tucked to hip height or below (head-from-hips direction under 0.15 up) - OoT's forward roll; a backflip moves
// backward and is ignored below. Checked on the remake's clips: Rolling_Long goes down to -0.90 for 17 of its 50
// frames; Move_Run / Jump never under +0.88; Sword_Attack_Jump_Land bottoms out at +0.30 (hence 0.15). Within 0.35 s of that, a follow step refused by a wall (plugin.cpp: the direct step
// and both 30-degree slides refused, i.e. near head-on) going forward along his facing (OnRollWall) bonks him: the
// remake's Wall_Hit (onto his backside, dazed, up; 1.8 s; young Link his own), shoved 40 units off the wall, the
// remake's SE_Player_Adult_WallHit / SE_Player_Child_WallHit, OoT's input held until he is nearly up. No red flash.
// HitReactRollBonk=0: none.
//
// INI [HitReacts]: HitReacts, HitReactKnockdown, HitReactMediumShare, HitReactKnockdownShare, HitReactGetUpSpeed,
// HitReactInvincible, HitReactFrozen, HitReactPush, HitReactKnockPush, HitReactFallCollapseShare.

namespace itemtools {
bool IsBoss(RE::Actor* a);  // item_tools.inl (included later)
void ToolSound(const char* name);  // item_tools.inl: the remake's sounds under Sound\oot\items
}

namespace hitreact {

struct Cfg {
    bool on = true;
    bool knockdown = true;        // KnockExplosion on the player -> OoT's knockdown
    float mediumShare = 0.10f;    // health share for Damage_M
    float knockShare = 0.25f;     // health share for the knockdown
    float getUpSpeed = 1.5f;      // Damage_Down_*_StandUp played this much faster
    float invincible = 0.6f;      // s of melee invincibility after a knockdown ends
    float frozen = 1.6f;          // s held in ice
    float push = 1.0f;            // the small / medium slides x this
    float knockPush = 150.0f;     // units the knockdown throws him
    bool airKnock = true;         // a hit in the air knocks him down
    bool deaths = true;           // the remake's death clips on Link, pinned where he fell
    bool bonk = true;             // rolling into a wall bonks him off it
    float fallCollapse = 0.25f;   // fall damage past this share of health: he collapses instead of crouching
} g_cfg;

void LoadSettings() {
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
            if (key == "HitReacts") g_cfg.on = std::stoi(value) != 0;
            if (key == "HitReactKnockdown") g_cfg.knockdown = std::stoi(value) != 0;
            if (key == "HitReactMediumShare") g_cfg.mediumShare = std::clamp(std::stof(value), 0.0f, 1.0f);
            if (key == "HitReactKnockdownShare") g_cfg.knockShare = std::clamp(std::stof(value), 0.0f, 2.0f);
            if (key == "HitReactGetUpSpeed") g_cfg.getUpSpeed = std::clamp(std::stof(value), 0.5f, 4.0f);
            if (key == "HitReactInvincible") g_cfg.invincible = std::clamp(std::stof(value), 0.0f, 5.0f);
            if (key == "HitReactFrozen") g_cfg.frozen = std::clamp(std::stof(value), 0.2f, 10.0f);
            if (key == "HitReactPush") g_cfg.push = std::clamp(std::stof(value), 0.0f, 5.0f);
            if (key == "HitReactKnockPush") g_cfg.knockPush = std::clamp(std::stof(value), 0.0f, 600.0f);
            if (key == "HitReactAirKnockdown") g_cfg.airKnock = std::stoi(value) != 0;
            if (key == "HitReactDeaths") g_cfg.deaths = std::stoi(value) != 0;
            if (key == "HitReactRollBonk") g_cfg.bonk = std::stoi(value) != 0;
            if (key == "HitReactFallCollapseShare") g_cfg.fallCollapse = std::clamp(std::stof(value), 0.0f, 2.0f);
        } catch (...) {
        }
    }
    spdlog::info("hit reacts: HitReacts={} knockdown in place of the ragdoll {}; medium past {:.0f}% of health, knockdown "
                 "past {:.0f}%; get-up x{:.2f}, {:.1f} s invincible after, frozen {:.1f} s, slides x{:.2f}, thrown {:.0f}; falls "
                 "collapse him past {:.0f}% of health",
                 g_cfg.on, g_cfg.knockdown, g_cfg.mediumShare * 100.0f, g_cfg.knockShare * 100.0f, g_cfg.getUpSpeed,
                 g_cfg.invincible, g_cfg.frozen, g_cfg.push, g_cfg.knockPush, g_cfg.fallCollapse * 100.0f);
    spdlog::info("hit reacts: a hit in the air {}", g_cfg.airKnock ? "knocks him down (HitReactAirKnockdown=1)" : "reacts as on the ground");
}

// ---- the reactions ----
enum class Kind { None, Jolt, Small, Medium, Knockdown, Burn, Shock, Freeze, Land, Collapse, Swim, Underwater, Guard, GuardPush, Bonk };
enum Side { kFront, kBack, kLeft, kRight };
constexpr const char* kSideName[4] = {"F", "B", "L", "R"};
constexpr float kFlight = 0.45f;     // s in the air before landing flat (Damage_L_* is 0.5 s)
constexpr float kLaunchRootY = 0.92f;  // m: the launch clips lift Root to the hips (Skl_Root local y 0)
constexpr float kLyingHipsY = 0.18f;   // m: the get-ups start with the hips this high
constexpr float kChildLaunchRootY = 0.60f;  // m: young Link's own launch clips
constexpr float kChildLyingHipsY = 0.11f;   // m: ...and his get-ups
constexpr float kBuckle = 5.0f / 30.0f;  // s: Damage_Land's hips drop (0.74 -> 0.44 m by its frame 5)
constexpr float kBuckleBlendAt = 0.10f;  // s: the big fall's get-up blends in from here over kBuckleBlend
constexpr float kBuckleBlend = 0.12f;

int Severity(Kind k) {
    switch (k) {
        case Kind::None: return 0;
        case Kind::Jolt: case Kind::Guard: return 1;
        case Kind::Swim: case Kind::Underwater: case Kind::Small: case Kind::GuardPush: case Kind::Bonk: return 2;
        case Kind::Medium: case Kind::Land: case Kind::Burn: return 3;
        case Kind::Shock: case Kind::Freeze: return 4;
        case Kind::Knockdown: case Kind::Collapse: return 5;
    }
    return 0;
}
const char* Name(Kind k) {
    switch (k) {
        case Kind::Jolt: return "jolt";
        case Kind::Small: return "small knockback";
        case Kind::Medium: return "medium knockback";
        case Kind::Knockdown: return "knockdown";
        case Kind::Burn: return "burning";
        case Kind::Shock: return "electric shock";
        case Kind::Freeze: return "frozen";
        case Kind::Land: return "hard landing";
        case Kind::Collapse: return "big fall: collapsed";
        case Kind::Swim: return "hit swimming";
        case Kind::Underwater: return "hit under water";
        case Kind::Guard: return "hit on his shield";
        case Kind::GuardPush: return "shoved back behind his shield";
        case Kind::Bonk: return "bonked off a wall";
        default: return "none";
    }
}

struct Clips {
    bool ok = false, child = false;
    int jolt = -1, light[4]{-1, -1, -1, -1}, medium[4]{-1, -1, -1, -1}, launch[4]{-1, -1, -1, -1},
        getUp[4]{-1, -1, -1, -1}, burn = -1, shockSt = -1, shock = -1, land = -1, landStand = -1, swim = -1, halfUp = -1,
        underwater = -1, guard = -1, knockback = -1,  // knockback: adult only
        dieL = -1, dieR = -1, dieAir = -1, dieLand = -1, dieUnder = -1, dieHeavy = -1, dieRunL = -1, dieRunR = -1,  // dieHeavy: adult
        bonk = -1;
};
Clips g_adultClips, g_childClips;  // the remake's adult set; young Link's own ("Child_")
Clips g_clips;                     // the set for the Link shown now (Use())
bool g_clipsLooked = false;

void Fill(Clips& c, const char* prefix) {
    auto f = [prefix](const std::string& n) { return g_mantleAnims.Find(std::string(prefix) + n); };
    static constexpr const char* kLaunch[4] = {"Damage_L_F_Random_A", "Damage_L_B_Random_A", "Damage_L_L", "Damage_L_R"};
    for (int s = 0; s < 4; ++s) {
        c.light[s] = f(std::format("Damage_S_{}", kSideName[s]));
        c.medium[s] = f(std::format("Damage_M_{}", kSideName[s]));
        c.launch[s] = f(kLaunch[s]);
        c.getUp[s] = f(std::format("Damage_Down_{}_StandUp", kSideName[s]));
    }
    c.jolt = f("Damage_Though");
    c.burn = f("Damage_Burning");
    c.shockSt = f("Damage_Electric_St");
    c.shock = f("Damage_Electric");
    c.land = f("Damage_Land");
    c.landStand = f("Damage_Land_Stand");
    c.swim = f("Damage_Swim");
    c.halfUp = f("Damage_Down_Half_StandUp");
    c.underwater = f("Damage_Underwater");
    c.guard = f("Guard_Hit");
    c.knockback = f("Knockback");
    c.dieL = f("Die_L");
    c.dieR = f("Die_R");
    c.dieAir = f("Die_Air");
    c.dieLand = f("Die_Land");
    c.dieUnder = f("Die_Underwater");
    c.dieHeavy = f("Die_Heavy_Underwater");
    c.dieRunL = f("Die_Run_FootL");
    c.dieRunR = f("Die_Run_FootR");
    c.bonk = f("Wall_Hit");
    bool ok = c.jolt >= 0 && c.burn >= 0 && c.shockSt >= 0 && c.shock >= 0 && c.land >= 0 && c.landStand >= 0 &&
              c.swim >= 0 && c.halfUp >= 0 && c.underwater >= 0 && c.guard >= 0;
    for (int s = 0; s < 4; ++s) ok = ok && c.light[s] >= 0 && c.medium[s] >= 0 && c.launch[s] >= 0 && c.getUp[s] >= 0;
    c.ok = ok;
    c.child = *prefix != 0;
}

// The set for the Link shown now: young Link's own when he is young and it is baked, else the adult one.
void Use() { g_clips = g_linkChild && g_childClips.ok ? g_childClips : g_adultClips; }

bool LookClips() {
    if (!g_clipsLooked) {
        if (!LoadMantleAnims()) return false;
        g_clipsLooked = true;
        Fill(g_adultClips, "");
        Fill(g_childClips, "Child_");
        if (!g_adultClips.ok)
            spdlog::warn("hit reacts: the remake's Damage_* clips are missing from OoTBridgeLinkAnims.bin (re-run "
                         "tools/bake_link_anims.py) - no hit reactions");
        else
            spdlog::info("hit reacts: the remake's damage clips found (Knockback {}); young Link's own set {}",
                         g_adultClips.knockback >= 0 ? "too" : "missing",
                         g_childClips.ok ? "too" : "missing (he plays the adult clips)");
    }
    Use();
    return g_clips.ok;
}

// The knockdown's launch heights for the set in use (metres in the model; adult clips on young Link are scaled).
float LaunchRootY() { return g_clips.child ? kChildLaunchRootY : kLaunchRootY * MantleSize(); }
float LyingHipsY() { return g_clips.child ? kChildLyingHipsY : kLyingHipsY * MantleSize(); }

struct React {
    Kind kind = Kind::None;
    Side side = kFront;
    float t = 0.0f;           // s since it started (game time)
    float holdUntil = 0.0f;   // OoT's input held until then
    float outAt = 0.0f;       // blend out from then...
    float outFor = 0.25f;     // ...over this long
    RE::NiPoint3 pushDir{};   // unit, world xy: away from the hit
    float push = 0.0f;        // units over pushFor s (eased out)
    float pushFor = 0.25f;
    float pushed = 0.0f;
    float getUpAt = 0.0f;     // knockdown: the get-up clip from then; land: the stand-up
    bool snapTaken = false;   // frozen: the pose snapshot
    bool iceBroken = false;
    bool noIce = false;       // a paralysis (Paralyze): the pose held without the ice
    bool air = false;         // knockdown: knocked out of the air (lies flat in the air until he is down)
    float airWait = 0.0f;     // s the get-up has waited for the ground
} g_r;
std::vector<RE::NiTransform> g_snap;  // frozen: every joint's local transform when the ice closed
std::atomic<long long> g_invincibleUntilNs{0};  // melee hits do nothing until then (knockdown + HitReactInvincible);
                                               // read on the attacker's thread (ProcessHit)
std::atomic<bool> g_holding{false};   // OoT's input held (read by the host-flag writer)
Side g_lastSide = kFront;             // the last reaction's side (a death falls that way)
long long g_lastFallNs = 0;           // the last landing that hurt (a death right after is Die_Land)
float g_lastHealth = -1.0f;
float g_clock = 0.0f;                 // game seconds (Tick)
float g_quietUntil = 0.0f;            // after a reaction: ...
int g_quietSev = 0;                   // ...one this severe or less doesn't start again until then
constexpr float kQuiet = 0.6f;
constexpr float kQuietElement = 1.5f;  // after burning / a shock / the ice: a Flames, Sparks or Frostbite stream
                                       // doesn't lock him up again and again

void End() {
    if (g_r.kind != Kind::None && g_r.kind != Kind::Jolt) {
        const bool element = g_r.kind == Kind::Burn || g_r.kind == Kind::Shock || g_r.kind == Kind::Freeze;
        g_quietUntil = g_clock + (element ? kQuietElement : kQuiet);
        g_quietSev = Severity(g_r.kind);
    }
    g_r = {};
    g_holding = false;
}

// effect shaders on the player (Skyrim.esm): the remake burns / shocks / freezes Link with its own effects; these
// are Skyrim's nearest
RE::TESEffectShader* Shader(RE::FormID id) { return RE::TESForm::LookupByID<RE::TESEffectShader>(id); }
void Fx(RE::PlayerCharacter* player, RE::FormID id, float secs) {
    if (auto* s = Shader(id); s && player) player->ApplyEffectShader(s, secs);
}
constexpr RE::FormID kFireFx = 0x1B212, kShockFx = 0x57C67, kIceFx = 0xDC20D, kIceBreakFx = 0xEA519;

Side SideOf(RE::PlayerCharacter* player, const RE::NiPoint3& from) {
    const auto p = player->GetPosition();
    const float dx = from.x - p.x, dy = from.y - p.y;
    if (dx * dx + dy * dy < 1.0f) return kFront;
    const float yaw = player->GetAngleZ();  // forward = (sin, cos)
    const float fwd = dx * std::sin(yaw) + dy * std::cos(yaw);
    const float right = dx * std::cos(yaw) - dy * std::sin(yaw);
    if (std::abs(fwd) >= std::abs(right)) return fwd >= 0.0f ? kFront : kBack;
    // OoT's +x is Link's left (z front, y up): Damage_*_L throws him to his right
    return right >= 0.0f ? kRight : kLeft;
}

RE::NiPoint3 AwayFrom(RE::PlayerCharacter* player, const RE::NiPoint3* from) {
    const auto p = player->GetPosition();
    RE::NiPoint3 d{};
    if (from) d = {p.x - from->x, p.y - from->y, 0.0f};
    const float len = std::hypot(d.x, d.y);
    if (len < 1.0f) {  // no source (a trap, a script): straight back
        const float yaw = player->GetAngleZ();
        return {-std::sin(yaw), -std::cos(yaw), 0.0f};
    }
    return {d.x / len, d.y / len, 0.0f};
}

// Start one. `from`: where the hit came from (nullptr = unknown: from the front).
// Off the ground: OoT's jump lifting him (units), or follow's fall off a ledge.
bool Airborne() { return g_jumpLift > 8.0f || g_fall.active; }

void Start(RE::PlayerCharacter* player, Kind kind, const RE::NiPoint3* from, const char* why) {
    if (!LookClips()) return;
    // OoT: a hit in the air knocks Link out of it
    const bool air = g_cfg.airKnock && Airborne() && (kind == Kind::Small || kind == Kind::Medium || kind == Kind::Knockdown);
    std::string airWhy;
    if (air && kind != Kind::Knockdown) {
        kind = Kind::Knockdown;
        airWhy = std::format("{}; hit in the air", why);
        why = airWhy.c_str();
    }
    if (g_r.kind != Kind::None && Severity(kind) < Severity(g_r.kind)) return;  // a lesser hit never cuts a bigger one
    const auto down = [](Kind k) { return k == Kind::Knockdown || k == Kind::Collapse; };
    if (down(g_r.kind) && down(kind)) return;  // down already: no juggling
    React r;
    r.kind = kind;
    r.side = from ? SideOf(player, *from) : kFront;
    r.pushDir = AwayFrom(player, from);
    const auto dur = [](int ci) { return ci >= 0 ? g_mantleAnims.clips[ci].Duration() : 0.0f; };
    switch (kind) {
        case Kind::Jolt:
            r.outAt = dur(g_clips.jolt) - 0.1f;
            r.outFor = 0.15f;
            break;
        case Kind::Small:  // OoT's small knockback: a step's slide, control back quickly
            r.holdUntil = 0.4f;
            r.outAt = 0.5f;
            r.outFor = 0.3f;
            r.push = 30.0f * g_cfg.push;
            r.pushFor = 0.2f;
            break;
        case Kind::Medium:
            r.holdUntil = 0.75f;
            r.outAt = 0.9f;
            r.outFor = 0.35f;
            r.push = 70.0f * g_cfg.push;
            r.pushFor = 0.3f;
            break;
        case Kind::Knockdown: {
            const float up = dur(g_clips.getUp[r.side]) / g_cfg.getUpSpeed;
            r.getUpAt = kFlight;
            r.holdUntil = kFlight + up * 0.82f;  // the hips are up by then: his legs are OoT's again
            r.outAt = kFlight + up * 0.82f;
            r.outFor = up * 0.18f;
            r.push = g_cfg.knockPush;
            r.pushFor = kFlight;
            r.air = air;
            g_invincibleUntilNs = NowNs() + static_cast<long long>((r.outAt + g_cfg.invincible) * 1.0e9f);
            break;
        }
        case Kind::Burn:
            r.holdUntil = 1.4f;
            r.outAt = 1.6f;
            r.outFor = 0.4f;
            r.push = 25.0f * g_cfg.push;
            r.pushFor = 0.2f;
            Fx(player, kFireFx, 2.0f);
            break;
        case Kind::Shock:
            r.holdUntil = 1.2f;
            r.outAt = 1.2f;
            r.outFor = 0.25f;
            Fx(player, kShockFx, 1.2f);
            break;
        case Kind::Freeze:
            r.holdUntil = g_cfg.frozen;
            r.outAt = g_cfg.frozen;
            r.outFor = 0.2f;
            Fx(player, kIceFx, g_cfg.frozen);
            break;
        case Kind::Land:  // the hard landing: crouched in pain (Damage_Land to its 1st second), then up
            r.getUpAt = 1.0f;
            r.holdUntil = 1.0f + dur(g_clips.landStand) * 0.8f;
            r.outAt = 1.0f + dur(g_clips.landStand) - 0.1f;
            r.outFor = 0.2f;
            break;
        case Kind::Collapse: {  // the big fall: the legs buckle, down on his knees slumped forward, then up
            const float rate = g_cfg.getUpSpeed / 1.5f, up = dur(g_clips.halfUp) / rate;
            r.getUpAt = kBuckleBlendAt;
            r.holdUntil = kBuckleBlendAt + up * 0.75f;  // hips at 0.8 m (f45): his legs are OoT's again
            r.outAt = r.holdUntil;
            r.outFor = up * 0.25f;
            g_invincibleUntilNs = NowNs() + static_cast<long long>((r.outAt + g_cfg.invincible) * 1.0e9f);
            break;
        }
        case Kind::Swim:
            r.outAt = dur(g_clips.swim) - 0.15f;
            r.outFor = 0.2f;
            break;
        case Kind::Underwater:
            r.holdUntil = 0.35f;
            r.outAt = dur(g_clips.underwater) - 0.15f;
            r.outFor = 0.2f;
            break;
        case Kind::Guard:  // no input hold: his guard (the held button) stays up in OoT
            r.outAt = 0.7f;
            r.outFor = 0.25f;
            r.push = 20.0f * g_cfg.push;
            r.pushFor = 0.15f;
            break;
        case Kind::Bonk: {  // OoT's bonk: onto his backside, dazed, up (Wall_Hit; hips past 0.8 m at ~85 %)
            if (g_clips.bonk < 0) return;
            const float d = dur(g_clips.bonk);
            r.holdUntil = d * 0.85f;
            r.outAt = d * 0.85f;
            r.outFor = d * 0.15f;
            r.push = 40.0f;
            r.pushFor = 0.2f;
            itemtools::ToolSound(g_linkChild ? "SE_Player_Child_WallHit" : "SE_Player_Adult_WallHit");
            break;
        }
        case Kind::GuardPush:
            if (g_clips.knockback >= 0) {  // the remake's shove back behind the shield (its root slides 2.3 m)
                r.outAt = 1.3f;
                r.outFor = 0.3f;
                r.push = 120.0f * g_cfg.push;
                r.pushFor = 0.85f;
            } else {  // young Link: his Guard_Hit, shoved further
                r.outAt = 0.9f;
                r.outFor = 0.25f;
                r.push = 70.0f * g_cfg.push;
                r.pushFor = 0.3f;
            }
            break;
        default:
            return;
    }
    g_r = r;
    g_holding = r.holdUntil > 0.0f;
    g_lastSide = r.side;  // a death right after falls this way
    if (kind != Kind::Guard && kind != Kind::GuardPush && kind != Kind::Bonk) damageflash::Trigger();  // OoT's red flash (damage_flash.inl)
    static int logged = 0;
    if (logged++ < 200)
        spdlog::info("hit reacts: {} ({}), from the {}{}", Name(kind), why,
                     r.side == kFront ? "front" : r.side == kBack ? "back" : r.side == kLeft ? "left" : "right",
                     r.push > 0.0f ? std::format(", thrown {:.0f} units", r.push) : std::string());
}

// A paralysis or a grab (link_freeze.inl: a ReDead's scream, a ReDead biting, a Like Like swallowing; added
// 2026-12-01 by the enemies session): Link's pose held as the ice holds it (Freeze), without the ice or its break,
// for `secs`; Unparalyze ends it early (he broke free).
void Paralyze(RE::PlayerCharacter* player, float secs) {
    if (!LookClips() || !player) return;
    if (g_r.kind != Kind::None && Severity(Kind::Freeze) < Severity(g_r.kind)) return;
    React r;
    r.kind = Kind::Freeze;
    r.noIce = true;
    r.holdUntil = secs;
    r.outAt = secs;
    r.outFor = 0.2f;
    g_r = r;
    g_holding = true;
    spdlog::info("hit reacts: held still {:.1f} s (paralysis / grab)", secs);
}

void Unparalyze() {
    if (g_r.kind == Kind::Freeze && g_r.noIce && g_r.t < g_r.outAt) {
        g_r.outAt = g_r.t;
        g_r.holdUntil = g_r.t;
    }
}

// ---- what hit him ----
// 0 none, 1 fire, 2 frost, 3 shock
int ElementOfMagic(RE::MagicItem* mi) {
    if (!mi) return 0;
    static auto* kwFire = RE::TESForm::LookupByID<RE::BGSKeyword>(0x1CEAD);
    static auto* kwFrost = RE::TESForm::LookupByID<RE::BGSKeyword>(0x1CEAE);
    static auto* kwShock = RE::TESForm::LookupByID<RE::BGSKeyword>(0x1CEAF);
    for (auto* e : mi->effects) {
        auto* b = e ? e->baseEffect : nullptr;
        if (!b) continue;
        if (kwFire && b->HasKeyword(kwFire)) return 1;
        if (kwFrost && b->HasKeyword(kwFrost)) return 2;
        if (kwShock && b->HasKeyword(kwShock)) return 3;
    }
    return 0;
}
int ElementOf(RE::FormID source) {
    auto* form = source ? RE::TESForm::LookupByID(source) : nullptr;
    if (!form) return 0;
    if (auto* mi = form->As<RE::MagicItem>()) return ElementOfMagic(mi);
    if (auto* w = form->As<RE::TESObjectWEAP>()) return ElementOfMagic(w->formEnchanting);
    return 0;
}

struct Pending {
    bool hit = false;
    RE::ObjectRefHandle cause;
    int element = 0;
    bool power = false, bash = false, blocked = false, projectile = false;
    bool knock = false;  // KnockExplosion on the player (skipped)
    RE::NiPoint3 knockFrom{};
    float knockMag = 0.0f;
};
std::mutex g_mutex;
Pending g_pending;

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    static HitSink* Get() {
        static HitSink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->target->IsPlayerRef() || !g_cfg.on || !g_engaged) return RE::BSEventNotifyControl::kContinue;
        const int element = ElementOf(e->source);
        std::lock_guard lock(g_mutex);
        g_pending.hit = true;
        if (e->cause) g_pending.cause = e->cause->GetHandle();
        g_pending.element = std::max(g_pending.element, element);
        g_pending.power |= e->flags.any(RE::TESHitEvent::Flag::kPowerAttack);
        g_pending.bash |= e->flags.any(RE::TESHitEvent::Flag::kBashAttack);
        g_pending.blocked |= e->flags.any(RE::TESHitEvent::Flag::kHitBlocked);
        g_pending.projectile |= e->projectile != 0;
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- Skyrim's knockdown -> OoT's ----
using KnockFn = void (*)(RE::AIProcess*, RE::Actor*, const RE::NiPoint3&, float);
KnockFn g_knockOrig = nullptr;
std::atomic<int> g_knocksTaken{0};

void KnockHook(RE::AIProcess* proc, RE::Actor* actor, const RE::NiPoint3& from, float mag) {
    if (actor && actor->IsPlayerRef() && g_cfg.on && g_cfg.knockdown && g_engaged && !actor->IsDead()) {
        {
            std::lock_guard lock(g_mutex);
            g_pending.knock = true;
            g_pending.knockFrom = from;
            g_pending.knockMag = std::max(g_pending.knockMag, mag);
        }
        ++g_knocksTaken;
        return;  // no ragdoll: Tick plays OoT's knockdown
    }
    g_knockOrig(proc, actor, from, mag);
}

// SKSEPluginLoad (the trampoline exists).
void InstallKnockHook() {
    if (!g_cfg.on || !g_cfg.knockdown) {
        spdlog::info("hit reacts: Skyrim's knockdowns stay its own (HitReacts / HitReactKnockdown off)");
        return;
    }
    const std::uintptr_t fn = REL::ID(39895).address();  // AIProcess::KnockExplosion (AE)
    static constexpr std::uint8_t kPrologue[5] = {0x48, 0x89, 0x5C, 0x24, 0x18};  // mov [rsp+18h], rbx
    if (std::memcmp(reinterpret_cast<const void*>(fn), kPrologue, sizeof(kPrologue)) != 0) {
        spdlog::warn("hit reacts: AIProcess::KnockExplosion doesn't start as expected (another mod hooks it?) - Skyrim's "
                     "ragdoll stays on the player");
        return;
    }
    auto& tr = SKSE::GetTrampoline();
    // the original's first instruction, then on into it
    auto* stub = static_cast<std::uint8_t*>(tr.allocate(sizeof(kPrologue) + 14));
    std::memcpy(stub, kPrologue, sizeof(kPrologue));
    stub[5] = 0xFF;  // jmp [rip+0]
    stub[6] = 0x25;
    const std::uint32_t zero = 0;
    const std::uint64_t back = fn + sizeof(kPrologue);
    std::memcpy(stub + 7, &zero, 4);
    std::memcpy(stub + 11, &back, 8);
    g_knockOrig = reinterpret_cast<KnockFn>(stub);
    tr.write_branch<5>(fn, KnockHook);
    spdlog::info("hit reacts: Skyrim's knockdowns of the player go through OoT's (KnockExplosion at SkyrimSE+{:X})",
                 fn - REL::Module::get().base());
}

// ProcessHit on the player (shield_deflect.inl's wrapper): OoT's invincibility after a knockdown.
bool FilterHit(RE::HitData& hit) {
    if (!g_cfg.on || NowNs() >= g_invincibleUntilNs.load()) return false;
    hit.totalDamage = 0.0f;
    hit.physicalDamage = 0.0f;
    hit.targetedLimbDamage = 0.0f;
    hit.sneakAttackBonus = 0.0f;
    hit.bonusHealthDamageMult = 0.0f;
    hit.stagger = 0.0f;
    hit.pushBack = 0.0f;
    hit.criticalEffect = nullptr;
    hit.flags.reset(RE::HitData::Flag::kCritical, RE::HitData::Flag::kCriticalOnDeath, RE::HitData::Flag::kFatal,
                    RE::HitData::Flag::kDismemberLimb, RE::HitData::Flag::kExplodeLimb, RE::HitData::Flag::kCrippleLimb,
                    RE::HitData::Flag::kDisarm, RE::HitData::Flag::kSneakAttack);
    static std::atomic<int> logged{0};
    if (logged++ < 50) spdlog::info("hit reacts: a melee hit during the knockdown's invincibility does nothing");
    return true;
}

// FallDamage (plugin.cpp): a landing that hurt.
void OnFallDamage(RE::PlayerCharacter* player, float dmg) {
    g_lastFallNs = NowNs();
    if (!g_cfg.on || !player || !g_engaged || player->IsDead() || swim::Active()) return;
    g_lastHealth = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);  // not a hit's share as well
    const float share = dmg / std::max(1.0f, player->GetActorValueMax(RE::ActorValue::kHealth));
    Start(player, share >= g_cfg.fallCollapse ? Kind::Collapse : Kind::Land, nullptr,
          std::format("{:.0f} fall damage, {:.0f}% of his health", dmg, share * 100.0f).c_str());
}


// ---- deaths ----
enum class Death { Ground, Run, Land, Air, Surface, Under, Heavy };
struct DeathState {
    bool active = false;
    Death kind = Death::Ground;
    int clip = -1, lying = -1;   // lying: Air's pose on the ground (Damage_Down_B_StandUp's first frame)
    bool child = false;          // the clips are young Link's own
    float t = 0.0f;
    RE::NiPoint3 base{};         // the model root's place in the world (ground / water level)
    float h = 0.0f, vz = 0.0f;   // Air: height above base, falling speed (units)
    bool landed = false;
    float landedAt = 0.0f;
    float rootOff = 0.0f;        // m on Root (Surface: down into the water)
    bool pinned = false;
    RE::NiMatrix3 rot;           // the model root's world rotation when he died
} g_death;
struct Prev {  // last frame's state: follow has stopped by the death frame
    bool dead = false, engaged = false, fall = false, surface = false, bed = false, iron = false, mount = false;
    float jumpLift = 0.0f, speed = 0.0f;
} g_prev;

bool Dying() { return g_death.active; }

void StartDeath(RE::PlayerCharacter* player) {
    if (!LookClips()) return;  // (Use(): the set for his age now)
    const auto& c = g_clips;
    DeathState d;
    d.child = c.child;
    const RE::NiPoint3 pos = player->GetPosition();
    d.base = pos;
    const char* why = "";
    static int alternate = 0;
    if (g_prev.surface) {
        d.kind = Death::Surface;
        d.clip = c.dieUnder;
        d.rootOff = c.child ? -0.65f : -1.0f;
        why = "at the water's surface";
    } else if (g_prev.bed) {
        d.kind = g_prev.iron && c.dieHeavy >= 0 ? Death::Heavy : Death::Under;
        d.clip = d.kind == Death::Heavy ? c.dieHeavy : c.dieUnder;
        why = g_prev.iron ? "on the bottom in the Iron Boots" : "under the water";
    } else if (g_prev.fall || g_prev.jumpLift > 8.0f || g_prev.mount) {
        d.kind = Death::Air;
        d.clip = c.dieAir;
        d.lying = c.getUp[kBack];
        RE::NiPoint3 at = pos;
        if (g_prev.mount) {  // off the saddle to his left, clear of the horse
            const float yaw = player->GetAngleZ();
            at.x -= std::cos(yaw) * 70.0f;
            at.y += std::sin(yaw) * 70.0f;
        }
        float ground = pos.z;
        if (!GroundBelow(player, {at.x, at.y, pos.z + 20.0f}, 8000.0f, ground)) ground = pos.z;
        d.base = {at.x, at.y, ground};
        d.h = std::max(0.0f, pos.z + (g_prev.mount ? 0.0f : g_prev.jumpLift) - ground);
        why = g_prev.mount ? "on horseback: falls off" : "in the air";
    } else if (NowNs() - g_lastFallNs < 700000000LL) {
        d.kind = Death::Land;
        d.clip = c.dieLand;
        why = "the fall's landing";
    } else if (g_prev.speed > 3.0f) {
        d.kind = Death::Run;
        d.clip = (alternate++ & 1) ? c.dieRunR : c.dieRunL;
        why = "running";
    } else {
        d.kind = Death::Ground;
        d.clip = g_lastSide == kLeft ? c.dieL : g_lastSide == kRight ? c.dieR : ((alternate++ & 1) ? c.dieR : c.dieL);
        why = "on the ground";
    }
    if (d.clip < 0 || (d.kind == Death::Air && d.lying < 0)) {
        spdlog::warn("hit reacts: death - the remake's Die_* clips aren't in OoTBridgeLinkAnims.bin (re-run "
                     "tools/bake_link_anims.py); Skyrim's death as before");
        return;
    }
    d.active = true;
    d.landed = d.kind != Death::Air || d.h < 1.0f;
    g_death = d;
    g_r = {};
    g_holding = false;
    spdlog::info("hit reacts: death {} - {} ({}), pinned at ({:.0f}, {:.0f}, {:.0f}){}", why,
                 g_mantleAnims.clips[d.clip].name, d.child ? "young Link's own" : "adult", d.base.x, d.base.y, d.base.z,
                 d.kind == Death::Air ? std::format(", dropping {:.0f} units", d.h) : std::string());
}

// Every frame, first thing in Tick: a death while following starts; alive again (a load) ends it.
void DeathTick(RE::PlayerCharacter* player, float dt) {
    const bool dead = player->IsDead();
    if (dead && !g_prev.dead && g_prev.engaged && g_cfg.on && g_cfg.deaths && !g_death.active) StartDeath(player);
    if (!dead && g_death.active) {
        spdlog::info("hit reacts: alive again - the death pose ends");
        g_death = {};
    }
    if (g_death.active) {
        g_death.t += dt;
        if (!g_death.landed) {  // Air: down to the ground
            g_death.vz += kFallGravity * dt;
            g_death.h -= g_death.vz * dt;
            if (g_death.h <= 0.0f) {
                g_death.h = 0.0f;
                g_death.landed = true;
                g_death.landedAt = g_death.t;
            }
        }
    }
    g_prev = {dead, g_engaged, g_fall.active, swim::Active(), swim::g_bed, swim::Iron(), player->IsOnMount(), g_jumpLift,
              g_linkSpeed};
}

// The pose (PoseOverlay, first): the clip, held at its last frame.
void DeathOverlay() {
    auto& d = g_death;
    if (d.clip < 0) return;
    const float w = Smooth01(d.t / 0.15f);
    const float ct = std::clamp(d.t, 0.0f, std::max(0.0f, g_mantleAnims.clips[d.clip].Duration() - 1.0e-3f));
    swim::Overlay(d.clip, ct, w);
    if (d.kind == Death::Air && d.landed && d.lying >= 0)
        swim::Overlay(d.lying, 0.0f, w * Smooth01((d.t - d.landedAt) / 0.15f));  // lying face down on the ground
    if (d.rootOff != 0.0f)
        if (auto* root = LinkJoint("Root")) root->local.translate.y += d.rootOff * kModelUnits * w;
}

// LinkModelFrame, after the pose: the model where he died, whatever the hidden body's ragdoll does.
void PinDeath(RE::NiNode* root) {
    auto& d = g_death;
    if (!d.active || !root || !root->parent) return;
    if (!d.pinned) {
        d.rot = root->world.rotate;  // his facing as he died
        d.pinned = true;
    }
    const auto& pw = root->parent->world;
    const auto rt = pw.rotate.Transpose();
    const float s = pw.scale > 1e-4f ? pw.scale : 1.0f;
    const RE::NiPoint3 at{d.base.x, d.base.y, d.base.z + d.h};
    root->local.rotate = rt * d.rot;
    root->local.translate = rt * (at - pw.translate) / s;
    RE::NiUpdateData u{};
    root->Update(u);
}

// ---- rolling into a wall ----
float g_rollUntil = 0.0f;  // g_clock: a roll was seen until then
bool Busy(RE::PlayerCharacter* player);  // below

// LinkModelFrame, after the pose: is OoT's Link mid-roll? (head tucked to hip height or below, moving fast, on the
// ground, no reaction of ours on the model)
void SampleRoll() {
    if (!g_cfg.on || !g_cfg.bonk || !g_engaged || g_r.kind != Kind::None || g_death.active) return;
    if (g_fall.active || g_jumpLift > 4.0f || swim::Active() || swim::g_bed || g_linkSpeed < 2.5f) return;
    auto* head = LinkJoint("Head");
    auto* hips = LinkJoint("Skl_Root");
    if (!head || !hips) return;
    RE::NiPoint3 v = head->world.translate - hips->world.translate;
    const float len = v.Length();
    if (len < 1.0f) return;
    if (v.z / len < 0.15f) {
        static int logged = 0;
        if (g_clock >= g_rollUntil && logged++ < 20)
            spdlog::info("hit reacts: OoT's Link is rolling (head {:.2f} up from his hips, {:.1f} m/s)", v.z / len, g_linkSpeed);
        g_rollUntil = g_clock + 0.35f;
    }
}

// Follow (plugin.cpp): this frame's step (units, world xy) was refused by a wall nearly head-on.
void OnRollWall(RE::PlayerCharacter* player, float dx, float dy) {
    if (!g_cfg.on || !g_cfg.bonk || !player || !g_engaged || g_clock >= g_rollUntil || g_r.kind != Kind::None) return;
    if (g_fall.active || g_jumpLift > 4.0f || swim::Active() || swim::g_bed || Busy(player)) return;
    const float len = std::hypot(dx, dy);
    if (len < 1.0e-3f) return;
    const float yaw = player->GetAngleZ();
    const float fwd = (dx * std::sin(yaw) + dy * std::cos(yaw)) / len;
    if (fwd < 0.6f) return;  // rolling forward into it (a backflip moves backward)
    const auto pos = player->GetPosition();
    const RE::NiPoint3 wall{pos.x + dx / len * 50.0f, pos.y + dy / len * 50.0f, pos.z};
    g_rollUntil = 0.0f;
    Start(player, Kind::Bonk, &wall, "rolled into a wall");
}

bool Busy(RE::PlayerCharacter* player) {
    // other clips own the model: the climbs, FreeClimb, the item get, riding (rider_pose.inl has Horse_Damage)
    return g_mantle.active || freeclimb::OverlayActive() || itemget::Active() || player->IsOnMount();
}

// Every frame from PlayerUpdateHook (game time).
void Tick(RE::PlayerCharacter* player, float dt) {
    if (!player) return;
    dt = std::clamp(dt, 0.0f, 0.1f);
    g_clock += dt;
    DeathTick(player, dt);
    Pending p;
    {
        std::lock_guard lock(g_mutex);
        p = g_pending;
        g_pending = {};
    }
    const float cur = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    const float max = std::max(1.0f, player->GetActorValueMax(RE::ActorValue::kHealth));
    const float share = g_lastHealth >= 0.0f ? std::max(0.0f, g_lastHealth - cur) / max : 0.0f;
    g_lastHealth = cur;
    const bool live = g_cfg.on && g_engaged && !player->IsDead() && !player->IsInKillMove();
    if (!live) {
        if (g_r.kind != Kind::None) g_r = {};
        g_holding = false;
        return;
    }
    // what came in since the last frame
    if (p.knock || p.hit) {
        auto causeRef = p.cause.get();
        const RE::NiPoint3 causePos = causeRef ? causeRef->GetPosition() : RE::NiPoint3{};
        const RE::NiPoint3* from = causeRef && !causeRef->IsPlayerRef() ? &causePos : nullptr;
        const bool busy = Busy(player);
        // OoT's red flash for any hit that took health, a reaction or not (climbing, riding, a quiet moment)
        if (p.hit && !p.blocked && share > 0.0f) damageflash::Trigger();
        if (p.knock && !busy && !swim::Active() && !swim::g_bed) {
            Start(player, Kind::Knockdown, &p.knockFrom, std::format("Skyrim would ragdoll him, magnitude {:.1f}", p.knockMag).c_str());
        } else if (p.hit && !p.blocked && !busy) {
            const bool staggered = NowNs() - g_playerStaggerNs.load() < 300000000LL;
            auto* attacker = causeRef ? causeRef->As<RE::Actor>() : nullptr;
            const bool big = attacker && (itemtools::IsBoss(attacker) || attacker->GetHeight() > 250.0f);
            const std::string why = std::format("{:.1f}% of his health{}{}{}{}", share * 100.0f, p.power ? ", power attack" : "",
                                                p.bash ? ", bash" : "", staggered ? ", staggered" : "", big ? ", big foe" : "");
            Kind k = Kind::None;
            if (swim::Active()) {
                k = share > 0.0f || p.element ? Kind::Swim : Kind::None;
            } else if (swim::g_bed) {  // under the water: fire is just a hit there; shock and frost still hold him
                k = p.element == 3 && share >= 0.01f   ? Kind::Shock
                    : p.element == 2 && share >= 0.01f ? Kind::Freeze
                    : share > 0.0f || p.element        ? Kind::Underwater
                                                       : Kind::None;
            } else if (p.element == 1 && share >= 0.01f) {
                k = Kind::Burn;
            } else if (p.element == 2 && share >= 0.01f) {
                k = Kind::Freeze;
            } else if (p.element == 3 && share >= 0.01f) {
                k = Kind::Shock;
            } else if (share >= g_cfg.knockShare || (p.power && big && share >= 0.5f * g_cfg.knockShare)) {
                k = g_cfg.knockdown ? Kind::Knockdown : Kind::Medium;
            } else if (share >= g_cfg.mediumShare || p.power || p.bash || staggered) {
                k = Kind::Medium;
            } else if (share >= 0.03f) {
                k = Kind::Small;
            } else if (share > 0.0f) {
                k = Kind::Jolt;
            }
            // OoT's invincibility: right after a reaction ends, the same or a lesser one doesn't start again for a moment
            // (a Flames spell's stream of hits burns him once, not every frame; a Sparks stream doesn't lock him up)
            const bool quiet = g_clock < g_quietUntil && Severity(k) <= g_quietSev && k != Kind::Knockdown;
            if (k != Kind::None && !quiet) Start(player, k, from, why.c_str());
        } else if (p.hit && p.blocked && !busy && !swim::Active() && !swim::g_bed) {
            // on his shield: the recoil; a blocked power attack / bash shoves him back
            const bool hard = p.power || p.bash || share >= g_cfg.mediumShare;
            const Kind k = hard ? Kind::GuardPush : Kind::Guard;
            const bool quiet = g_clock < g_quietUntil && Severity(k) <= g_quietSev;
            if (!quiet)
                Start(player, k, from,
                      std::format("blocked{}{}", p.power ? ", power attack" : "", p.bash ? ", bash" : "").c_str());
        }
    }
    // the running one
    if (g_r.kind == Kind::None) {
        g_holding = false;
        return;
    }
    if (Busy(player) && g_r.kind != Kind::Swim) {  // a climb or the item get took over
        End();
        return;
    }
    g_r.t += dt;
    // knocked out of the air: lying flat in the air until OoT's jump / follow's fall has brought him down
    if (g_r.kind == Kind::Knockdown && g_r.air && g_r.t >= g_r.getUpAt && g_r.airWait < 2.0f &&
        (g_jumpLift > 2.0f || g_fall.active)) {
        g_r.getUpAt += dt;
        g_r.holdUntil += dt;
        g_r.outAt += dt;
        g_r.airWait += dt;
        g_invincibleUntilNs += static_cast<long long>(dt * 1.0e9f);
    }
    if (g_r.kind == Kind::Freeze && !g_r.iceBroken && g_r.t >= g_r.outAt) {
        g_r.iceBroken = true;
        if (!g_r.noIce) Fx(player, kIceBreakFx, 1.0f);
    }
    g_holding = g_r.t < g_r.holdUntil;
    if (g_r.t > g_r.outAt + g_r.outFor) End();
}

// Follow (plugin.cpp), once a frame while not climbing: this frame's slide / throw, in units.
bool PushStep(RE::NiPoint3& step) {
    if (g_r.kind == Kind::None || g_r.push <= 0.0f || g_r.pushed >= g_r.push) return false;
    const float u = std::clamp(g_r.t / std::max(0.01f, g_r.pushFor), 0.0f, 1.0f);
    const float want = g_r.push * (1.0f - (1.0f - u) * (1.0f - u));  // fast, then slowing
    const float d = want - g_r.pushed;
    if (d <= 0.0f) return false;
    g_r.pushed = want;
    step = g_r.pushDir * d;
    return true;
}
// a throw that met a wall stops there
void PushBlocked() { g_r.pushed = g_r.push; }

bool WantsPad() { return g_holding.load(); }
bool Active() { return g_r.kind != Kind::None; }
bool Grounded() { return g_r.kind == Kind::Knockdown || g_r.kind == Kind::Land || g_r.kind == Kind::Collapse; }  // no foot IK: the clip has the feet

// ---- the pose ----
float Weight() {
    const float in = std::clamp(g_r.t / 0.06f, 0.0f, 1.0f);
    const float out = std::clamp(1.0f - (g_r.t - g_r.outAt) / std::max(0.01f, g_r.outFor), 0.0f, 1.0f);
    return Smooth01(std::min(in, out));
}
float Clamp(int ci, float t) {
    const float d = g_mantleAnims.clips[ci].Duration();
    return std::clamp(t, 0.0f, std::max(0.0f, d - 1.0e-3f));  // swim::Overlay wraps past the end: hold the last frame
}

void Freeze(float w) {
    const auto n = g_link.joints.size();
    if (!g_r.snapTaken) {
        g_snap.assign(n, RE::NiTransform{});
        for (std::size_t i = 0; i < n; ++i)
            if (g_link.joints[i]) g_snap[i] = g_link.joints[i]->local;
        g_r.snapTaken = true;
        return;
    }
    if (g_snap.size() != n) return;
    for (std::size_t i = 0; i < n; ++i) {
        auto* node = g_link.joints[i];
        if (!node) continue;
        auto& lt = node->local;
        const auto& s = g_snap[i];
        lt.rotate = QuatToMat(Nlerp(MatToQuat(lt.rotate), MatToQuat(s.rotate), w));
        lt.translate = lt.translate + (s.translate - lt.translate) * w;
    }
}

// ApplyLinkPose's overlay chain, after the others: the reaction over OoT's live pose.
void PoseOverlay() {
    if (g_death.active && g_mantleAnims.ok) {  // dead: the death clip over everything
        DeathOverlay();
        return;
    }
    if (g_r.kind == Kind::None || !g_mantleAnims.ok) return;
    Use();  // young / adult as shown now
    if (!g_clips.ok) return;
    const float w = Weight();
    if (w <= 0.0f && g_r.kind != Kind::Freeze) return;
    const float t = g_r.t;
    switch (g_r.kind) {
        case Kind::Jolt:
            swim::Overlay(g_clips.jolt, Clamp(g_clips.jolt, t), w, true, true);  // upper body: his legs keep OoT's step
            break;
        case Kind::Small:
            swim::Overlay(g_clips.light[g_r.side], Clamp(g_clips.light[g_r.side], t * 1.2f), w);
            break;
        case Kind::Medium:
            swim::Overlay(g_clips.medium[g_r.side], Clamp(g_clips.medium[g_r.side], t), w);
            break;
        case Kind::Burn:
            swim::Overlay(g_clips.burn, Clamp(g_clips.burn, t), w);
            break;
        case Kind::Swim:
            swim::Overlay(g_clips.swim, Clamp(g_clips.swim, t), w, true, true);  // the swim pose keeps him at the surface
            break;
        case Kind::Underwater:  // on the bottom in the Iron Boots: the whole body; diving: the upper body (he floats)
            swim::Overlay(g_clips.underwater, Clamp(g_clips.underwater, t), w, true, !swim::Iron());
            break;
        case Kind::Guard:
            swim::Overlay(g_clips.guard, Clamp(g_clips.guard, t), w);
            break;
        case Kind::Bonk:
            swim::Overlay(g_clips.bonk, Clamp(g_clips.bonk, t), w);
            break;
        case Kind::GuardPush: {
            const int ci = g_clips.knockback >= 0 ? g_clips.knockback : g_clips.guard;
            swim::Overlay(ci, Clamp(ci, t), w);
            break;
        }
        case Kind::Shock: {
            const float st = g_mantleAnims.clips[g_clips.shockSt].Duration();
            if (t < st) swim::Overlay(g_clips.shockSt, Clamp(g_clips.shockSt, t), w);
            else swim::Overlay(g_clips.shock, std::fmod(t - st, g_mantleAnims.clips[g_clips.shock].Duration()), w);  // loops
            break;
        }
        case Kind::Freeze:
            Freeze(w);
            break;
        case Kind::Land: {
            if (t < g_r.getUpAt) {
                swim::Overlay(g_clips.land, Clamp(g_clips.land, t), w);
            } else {
                const float u = t - g_r.getUpAt;
                swim::Overlay(g_clips.land, Clamp(g_clips.land, g_r.getUpAt), w);
                swim::Overlay(g_clips.landStand, Clamp(g_clips.landStand, u), w * Smooth01(u / 0.08f));
            }
            break;
        }
        case Kind::Collapse: {
            if (t < g_r.getUpAt + kBuckleBlend) swim::Overlay(g_clips.land, Clamp(g_clips.land, std::min(t, kBuckle)), w);
            if (t >= g_r.getUpAt) {
                const float u = (t - g_r.getUpAt) * (g_cfg.getUpSpeed / 1.5f);
                swim::Overlay(g_clips.halfUp, Clamp(g_clips.halfUp, u), w * Smooth01((t - g_r.getUpAt) / kBuckleBlend));
            }
            break;
        }
        case Kind::Knockdown: {
            const int launch = g_clips.launch[g_r.side], up = g_clips.getUp[g_r.side];
            if (t < g_r.getUpAt + 0.08f) {
                swim::Overlay(launch, Clamp(launch, t * (0.5f / kFlight)), w);
                // the flight: the launch lifts Root to his hips; an arc on top, down to lying on the ground at landing
                if (t < g_r.getUpAt) {
                    const float u = std::min(t / kFlight, 1.0f);  // past it (still in the air): lying flat
                    const float off = 4.0f * 0.3f * MantleSize() * u * (1.0f - u) - (LaunchRootY() - LyingHipsY()) * u * u;  // m
                    if (auto* root = LinkJoint("Root")) root->local.translate.y += off * kModelUnits * w;
                } else if (auto* root = LinkJoint("Root")) {
                    root->local.translate.y -= (LaunchRootY() - LyingHipsY()) * kModelUnits * w;
                }
            }
            if (t >= g_r.getUpAt) {
                const float u = (t - g_r.getUpAt) * g_cfg.getUpSpeed;
                swim::Overlay(up, Clamp(up, u), w * Smooth01((t - g_r.getUpAt) / 0.08f));
            }
            break;
        }
        default:
            break;
    }
}

// ProcessHit's wrapper is wanted (shield_deflect.inl installs it): the invincibility after a knockdown.
bool WantsHitHook() { return g_cfg.on && g_cfg.knockdown; }

// kDataLoaded (LoadSettings ran at plugin load)
void Install() {
    if (!g_cfg.on) return;
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESHitEvent>(HitSink::Get());
    LookClips();
}

}  // namespace hitreact
