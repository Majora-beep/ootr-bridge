// ---- OoT behaviours for the remake's enemies ----------------------------------------------------------------------
// User, 2026-11-30: "make lizalfos/dinoflos, wolfos, skulltula, bubble, poe, armos and redead/gibdo work like how they
// do in oot", "as well as iron knuckle", "also like likes should work like they do in oot", and "you can use the skyrim
// mods ive installed to enable stuff like hopping off walls for the lizfalos". Included by plugin.cpp right after
// oot_enemies.inl (it works on its instances); ootbehave::Frame runs every frame after ootenemies::Frame.
//
// Relics of Hyrule's Skyrim AI still paths, picks targets and swings; this layer adds what makes each one fight as in
// OoT, with the remake's own clips (OoTBridgeEnemies.json "m_<move>" roles):
//  - Lizalfos / Dinolfos: hop back or sideways out of Link's swings (untouchable while in the air); a hop that would
//    meet a wall kicks off it and vaults over Link instead (Creature Motion only moves spider / chaurus / hopper
//    skeletons, Relics' Lizalfos are gargoyle-skeleton, so the leaps are this file's); leaping jump attacks from range;
//    side steps while they circle.
//  - Wolfos: its guard turns Link's sword from the front (clang, Guard_Shock) except right after its own attack; it
//    backflips away after a guard or two; hits on its back hurt it half as much again.
//  - Skulltula: its armoured back turns blows (clang, Damage_Sway): only its front can be hurt; it drops down on its
//    thread when it first spots Link.
//  - Bubble: while aflame (its OoTFlame flames, Red / Blue / Green NIF) it can't be hurt; Link's raised shield or a
//    tool's hit puts the flames out for a while (then it's open to the sword); its touch while aflame burns (Red) or
//    stings (Blue, Green). No sword curse (user, 2026-11-30: "bubbles dont need to disable links sword"). They fly
//    with Creature Motion (Relics' BubbleRace is the Ice Wraith skeleton: its flight profile); doused, one falls to the
//    ground and lies stunned (Stun clips; the sword can reach it there) until its flames relight and it takes off
//    (user, 2026-11-30: "bubbles should also be able to fly with Creature Motion but should fall to the ground").
//  - Tektite: hops about in bursts, closing in on Link from odd angles, and pounces onto him from a hop
//    (user, 2026-11-30: "apply the oot behavior to tektites"); the Blue Tektite lands on water and sits on it (OoT's
//    skaters), the Red one never hops into water.
//  - Keese (user, 2026-12-01: "could have some type of hybrid behaviour between how they're set up now and in oot"):
//    Creature Motion still flies them and Relics' AI still paths them; out of a fight one perches on a wall near it
//    (Land, Wait) until Link comes near or strikes it (Takeoff_Wall); flying, it flutters about its course; in a fight
//    it dives at Link (Attack_St / _Lp, Attack_Ed on him, Attack_Miss off his shield) and flies off (Escape); its touch
//    burns (Fire: then its flames are gone, as in OoT), freezes (Ice), shocks (Thunder) or stings; a blow it lives
//    through can knock it out of the air for a moment (Stun, then up again).
//  - Poe: every so often - and after it's hurt - it vanishes (untouchable, unseen), drifts elsewhere round Link,
//    reappears and comes at him spinning its lantern.
//  - Armos: a statue (stone, untouchable) until Link comes close or strikes it; then it wakes, eyes lit, and hops after
//    him; when it falls it explodes.
//  - ReDead / Gibdo: after its scream (oot_enemies.inl, link_freeze.inl) one that reaches Link jumps on him and bites
//    until he breaks free (tap X).
//  - Iron Knuckle: slow and heavy in its armour, each axe blow shakes the ground; at half health the armour breaks off
//    and it gets fast.
//  - Like Like: swallows Link when it reaches him (tap X to get out); held too long, it eats his shield (back from its
//    remains) and spits him out.
// INI [Enemies] OoTEnemyBehaviours=0 turns it all off (looks and clips only, as before). Log "oot behave".
namespace ootbehave {

using ootenemies::Inst;
using ootenemies::Enemy;
using ootenemies::Role;

constexpr float kPi = 3.14159265f;

struct Leap {
    bool on = false;
    RE::NiPoint3 from{}, to{};
    float height = 0.0f, t = 0.0f, dur = 1.0f;
    bool face = true;     // keep facing Link meanwhile
    bool keepZ = false;   // end where aimed (water, the air, a wall) - no ground snap
    bool aiAfter = true;  // AI back on at the end
};

struct State {
    bool init = false;
    float cool = 0.0f, atkCool = 0.0f, sideCool = 0.0f;  // next move / jump attack / side step
    Leap leap;
    float ghostFor = 0.0f;          // untouchable for this long (a dodge)
    bool ghost = false;             // what was last set
    int guards = 0;                 // Wolfos: guards in a row
    float openFor = 0.0f;           // Wolfos: open after its own attack
    std::uint8_t swingSeen = 0;     // Link's attack number last reacted to
    float lastSwingAt = -100.0f;    // OnGhostSwing debounce
    // Bubble
    bool flames = true;
    float flameBack = 0.0f;
    // Poe
    int poe = 0;                    // 0 seen, 1 vanishing, 2 hidden, 3 appearing
    float poeT = 0.0f, poeNext = 0.0f;
    // Armos
    bool dormant = false;
    bool exploded = false;
    // Iron Knuckle
    bool armourOff = false;
    bool slowed = false;
    std::size_t smashSeq = 99;
    // grabs (ReDead / Gibdo, Like Like)
    bool grabbing = false;
    float grabT = 0.0f, biteT = 0.0f;
    bool ateShield = false;
    // Skulltula
    bool dropped = false;
    // Bubble: knocked out of the air while doused
    bool downed = false;
    // Tektite: sitting on water
    bool onWater = false;
    // Keese
    int keese = 0;                  // 0 flying, 1 perched, 2 diving, 3 flying off, 4 stunned on the ground
    float keeseT = 0.0f;
    bool burnt = false;             // a Fire Keese's flames spent on Link
    float health = -1.0f;           // last frame's
    bool attacking = false;
    float t = 0.0f;                 // its own clock
    int state = 0;                  // 1 jump attack in the air, 2 lantern spin, (Skulltula) 1 dropping
    bool awake = true;              // Armos: woken
};

std::unordered_map<RE::FormID, State> g_s;
std::mt19937 g_rng{0xB3A7};
float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(g_rng); }

bool g_on = true, g_cfgRead = false;
float g_now = 0.0f;  // seconds since the first frame
std::uint8_t g_swingSeq = 0;
bool g_swingNew = false;  // Link started an attack this frame

void ReadCfg() {
    if (g_cfgRead) return;
    g_cfgRead = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("OoTEnemyBehaviours", 0) == 0) {
            const auto eq = line.find('=');
            if (eq != std::string::npos) g_on = std::atoi(line.c_str() + eq + 1) != 0;
        }
    }
    spdlog::info("oot behave: OoT behaviours {}", g_on ? "on" : "off (OoTEnemyBehaviours=0)");
}

// ---- small helpers ----
void SetGhost(RE::Actor* a, State& s, bool on) {
    if (s.ghost == on) return;
    s.ghost = on;
    auto* x = a->extraList.GetByType<RE::ExtraGhost>();
    if (!x) {
        if (!on) return;
        x = RE::BSExtraData::Create<RE::ExtraGhost>();
        if (!x) return;
        x->ghost = true;
        a->extraList.Add(x);
        return;
    }
    x->ghost = on;
}

float Wrap(float a) {
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

// heading from p toward q (Skyrim: 0 = +Y, clockwise toward +X)
float HeadingTo(const RE::NiPoint3& p, const RE::NiPoint3& q) { return std::atan2(q.x - p.x, q.y - p.y); }

// angle between where `a` faces and the direction to `at`
float OffFacing(RE::Actor* a, const RE::NiPoint3& at) { return std::abs(Wrap(HeadingTo(a->GetPosition(), at) - a->GetAngleZ())); }

float Flat(const RE::NiPoint3& a, const RE::NiPoint3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

bool LinkGuarding() {
    namespace af = ootbridge::guest_action_flags;
    return (g_guest.status & ootbridge::guest_status::kAction) && (g_guest.actionFlags & af::kGuard);
}

bool Play(Inst& in, const char* move, float rate = 1.0f, float fade = 0.1f) {
    const auto it = in.e->moves.find(move);
    if (it == in.e->moves.end() || it->second.Empty()) return false;
    return ootenemies::StartAction(in, it->second, Inst::Mode::kAction, rate, fade);
}

bool Playing(Inst& in, const char* move) {
    const auto it = in.e->moves.find(move);
    if (it == in.e->moves.end() || in.mode != Inst::Mode::kAction || in.seq.empty()) return false;
    for (const auto& s : it->second.alts)
        if (s == in.seq) return true;
    return false;
}

float MoveLen(Inst& in, const char* move) {
    const auto it = in.e->moves.find(move);
    if (it == in.e->moves.end() || it->second.Empty()) return 0.0f;
    float len = 0.0f;
    for (int c : it->second.alts.front()) len += in.e->clips[c].Duration();
    return len;
}

float LevelDamage(RE::Actor* a, float base) {
    const float lvl = static_cast<float>(a->GetLevel());
    return base * (1.0f + 0.06f * std::clamp(lvl, 1.0f, 60.0f));
}

void HurtLink(RE::Actor* by, float dmg, hitreact::Kind kind, const char* why) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || player->IsDead()) return;
    player->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kHealth, dmg);
    const auto from = by->GetPosition();
    hitreact::Start(player, kind, &from, why);
    spdlog::info("oot behave: {:08X} {} Link ({:.0f} damage)", by->GetFormID(), why, dmg);
}

void Clang(bool soft = false) {
    itemtools::ToolSound(soft ? "SE_ReactionHit_Guard_ShieldHylian_BodySoft00" : "SE_ReactionHit_Guard_ShieldHylian_EnemySword00");
}

// a wall within `dist` units from p toward dir (knee height)
bool WallAhead(RE::PlayerCharacter* player, RE::NiPoint3 p, const RE::NiPoint3& dir, float dist) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    p.z += 45.0f;
    return CastIgnoringActors(world, filter, p, p + dir * dist) <= 1.0f;
}

// where a ray from `from` to `to` first meets the world (actors ignored)
bool RayHit(RE::PlayerCharacter* player, const RE::NiPoint3& from, const RE::NiPoint3& to, RE::NiPoint3& hit,
            RE::NiPoint3* normal = nullptr) {
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return false;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float f = CastIgnoringActors(world, filter, from, to, nullptr, normal);
    if (f > 1.0f) return false;
    hit = from + (to - from) * f;
    return true;
}

// the water surface at `at`, when it's above the ground there
bool WaterAt(RE::PlayerCharacter* player, const RE::NiPoint3& at, float& surface) {
    auto* cell = player->GetParentCell();
    float h = 0.0f, gz = 0.0f;
    if (!cell || !cell->GetWaterHeight(at, h) || h < -1.0e6f) return false;
    if (GroundBelow(player, {at.x, at.y, at.z + 200.0f}, 3000.0f, gz) && gz >= h - 5.0f) return false;
    surface = h;
    return true;
}

void StartLeap(RE::Actor* a, State& s, const RE::NiPoint3& to, float height, float dur, bool face = true) {
    s.leap = Leap{};
    s.leap.on = true;
    s.leap.from = a->GetPosition();
    s.leap.to = to;
    s.leap.height = height;
    s.leap.dur = std::max(0.2f, dur);
    s.leap.face = face;
    a->EnableAI(false);
}

// the leap's step: true while it runs
bool StepLeap(RE::PlayerCharacter* player, RE::Actor* a, State& s, float dt) {
    auto& L = s.leap;
    if (!L.on) return false;
    L.t += dt;
    const float u = std::clamp(L.t / L.dur, 0.0f, 1.0f);
    RE::NiPoint3 p = L.from + (L.to - L.from) * u;
    p.z += 4.0f * L.height * u * (1.0f - u);
    if (u >= 1.0f) {
        float gz = 0.0f;
        if (!L.keepZ && GroundBelow(player, {p.x, p.y, p.z + 60.0f}, 400.0f, gz)) p.z = gz;
        L.on = false;
    }
    a->SetPosition(p, true);
    if (L.face) a->SetHeading(HeadingTo(p, player->GetPosition()));
    if (!L.on && L.aiAfter) a->EnableAI(true);
    return L.on;
}

void EndMoves(RE::Actor* a, Inst& in, State& s) {
    if (s.leap.on) {
        s.leap.on = false;
        a->EnableAI(true);
    }
    in.lock = false;
}

// ---- Link's swing at a guarding / armoured one (blade_hit.inl: ghosts aren't hit; it tells us here) ----
void React(RE::Actor* a, Inst& in, State& s);
void OnGhostSwing(RE::Actor* a) {
    if (!a || !g_on) return;
    const auto it = ootenemies::g_inst.find(a->GetFormID());
    const auto st = g_s.find(a->GetFormID());
    if (it == ootenemies::g_inst.end() || st == g_s.end() || !it->second.e) return;
    auto& s = st->second;
    if (g_now - s.lastSwingAt < 0.4f) return;
    s.lastSwingAt = g_now;
    React(a, it->second, s);
}

// the reaction to a swing it turns (or sidesteps)
void React(RE::Actor* a, Inst& in, State& s) {
    const std::string& k = in.e->key;
    if (k == "wolfos") {
        Clang();
        Play(in, "guard");
        if (++s.guards >= 2 || Rand(0.0f, 1.0f) < 0.3f) s.cool = 0.0f;  // backflip next
    } else if (k == "skulltula" || k == "skulltula_gold") {
        Clang();
        Play(in, "sway");
    } else if (k == "armos") {
        Clang(true);
        s.dormant = false;  // struck: it wakes (Frame does the rest)
    } else if (k == "bubble") {
        Clang(true);
    }
}

// ---- per creature ----
void Lizalfos(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist) {
    const auto pp = player->GetPosition(), ap = a->GetPosition();
    RE::NiPoint3 away = ap - pp;
    away.z = 0.0f;
    const float len = std::max(1.0f, away.Length());
    away = away / len;
    const bool dino = in.e->key == "dinolfos";
    // dodge Link's swing: a hop back (or off a wall, over him), untouchable in the air
    if (g_swingNew && dist < 280.0f && s.cool <= 0.0f && OffFacing(a, pp) < 1.1f && Rand(0.0f, 1.0f) < (dino ? 0.5f : 0.65f)) {
        if (WallAhead(player, ap, away, 230.0f)) {  // its back to a wall: off the wall, over Link
            const RE::NiPoint3 to = pp - away * 170.0f;
            Play(in, "walljump");
            StartLeap(a, s, to, 150.0f, std::max(0.6f, MoveLen(in, "walljump") * 0.8f));
            spdlog::info("oot behave: {:08X} {} kicks off the wall over Link", a->GetFormID(), in.e->key);
        } else if (Rand(0.0f, 1.0f) < 0.6f) {
            Play(in, "backjump");
            StartLeap(a, s, ap + away * 200.0f, 60.0f, std::max(0.45f, MoveLen(in, "backjump") * 0.7f));
        } else {
            const RE::NiPoint3 side{away.y * (Rand(0.0f, 1.0f) < 0.5f ? 1.0f : -1.0f), -away.x, 0.0f};
            const RE::NiPoint3 dir = (side * 0.8f + away * 0.6f);
            Play(in, "sidestep");
            StartLeap(a, s, ap + dir * 150.0f, 40.0f, std::max(0.35f, MoveLen(in, "sidestep") * 0.8f));
        }
        s.ghostFor = s.leap.dur;
        s.cool = Rand(0.8f, 1.6f);
        in.lock = true;
        return;
    }
    // a leaping jump attack from range
    if (s.atkCool <= 0.0f && dist > 280.0f && dist < 650.0f && a->IsInCombat() && OffFacing(a, pp) < 0.6f) {
        s.atkCool = Rand(5.0f, 9.0f);
        if (Rand(0.0f, 1.0f) < 0.6f) {
            Play(in, "jumpatk");
            StartLeap(a, s, pp + away * 75.0f, 110.0f, std::max(0.6f, MoveLen(in, "jumpatk") * 0.55f));
            s.state = 1;  // land: strike
            in.lock = true;
            spdlog::info("oot behave: {:08X} {} jump attack ({:.0f} away)", a->GetFormID(), in.e->key, dist);
            return;
        }
    }
    // side steps while it circles
    if (s.sideCool <= 0.0f && dist < 450.0f && a->IsInCombat() && !s.attacking) {
        s.sideCool = Rand(2.5f, 5.0f);
        if (Rand(0.0f, 1.0f) < 0.45f) {
            const RE::NiPoint3 side{away.y * (Rand(0.0f, 1.0f) < 0.5f ? 1.0f : -1.0f), -away.x, 0.0f};
            if (!WallAhead(player, ap, side, 160.0f)) {
                Play(in, "sidestep");
                StartLeap(a, s, ap + side * 130.0f, 30.0f, std::max(0.35f, MoveLen(in, "sidestep") * 0.8f));
                in.lock = true;
            }
        }
    }
}

void Wolfos(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist) {
    const auto pp = player->GetPosition(), ap = a->GetPosition();
    if (s.attacking) s.openFor = 1.3f;  // its own attack leaves it open
    // its guard: Link in front, near, and not right after its own attack
    const bool front = OffFacing(a, pp) < 1.2f;
    SetGhost(a, s, front && dist < 500.0f && s.openFor <= 0.0f && !s.leap.on && a->IsInCombat());
    if (!front && s.health >= 0.0f) {  // its back: half as much again
        const float hp = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
        if (hp < s.health - 0.5f && !a->IsDead()) {
            a->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kHealth, 0.5f * (s.health - hp));
            Play(in, "hurtback");
        }
    }
    // a backflip away after a guard or two
    if (s.guards >= 2 || (s.cool <= 0.0f && s.guards >= 1 && dist < 220.0f)) {
        RE::NiPoint3 away = ap - pp;
        away.z = 0.0f;
        away = away / std::max(1.0f, away.Length());
        if (!WallAhead(player, ap, away, 260.0f)) {
            Play(in, "backflip");
            StartLeap(a, s, ap + away * 240.0f, 90.0f, std::max(0.6f, MoveLen(in, "backflip") * 0.8f));
            s.ghostFor = s.leap.dur;
            in.lock = true;
        }
        s.guards = 0;
        s.cool = Rand(3.0f, 5.0f);
    }
}

void Skulltula(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist) {
    const auto pp = player->GetPosition();
    // armoured back: only its front can be hurt
    SetGhost(a, s, OffFacing(a, pp) > 0.9f && dist < 600.0f && !a->IsDead());
    // drops down on its thread when it first spots Link
    if (!s.dropped && a->IsInCombat()) {
        s.dropped = true;
        if (Play(in, "fall")) {
            s.state = 1;
            s.t = 0.0f;
        }
    }
}

void Bubble(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist) {
    const auto pp = player->GetPosition();
    const bool element = !in.rule->variant.empty();  // Red / Blue / Green; the White Bubble has no flames
    if (!element) {
        SetGhost(a, s, false);
        return;
    }
    if (!s.flames) {
        if (s.downed && a->IsAIEnabled()) a->EnableAI(false);  // lying stunned on the ground
        if (s.flameBack <= 0.0f) {  // its flames come back: up and off again
            s.flames = true;
            in.flameOut = false;  // its flames light again (oot_enemies.inl FlameFrame)
            if (s.downed) {
                s.downed = false;
                a->EnableAI(true);
                in.lock = false;
                Play(in, "recover");
            }
            spdlog::info("oot behave: {:08X} Bubble's flames are back", a->GetFormID());
        }
    }
    SetGhost(a, s, s.flames);
    const float hp = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    auto douse = [&](const char* how) {
        s.flames = false;
        s.flameBack = Rand(5.0f, 7.0f);
        in.flameOut = true;  // its flames go out (oot_enemies.inl FlameFrame)
        Play(in, "doused");
        SetGhost(a, s, false);
        // out of the air: down to the ground below, stunned there until its flames relight
        const auto ap = a->GetPosition();
        float gz = 0.0f;
        if (GroundBelow(player, {ap.x, ap.y, ap.z + 20.0f}, 2000.0f, gz)) {
            s.downed = true;
            in.lock = true;
            if (ap.z - gz > 25.0f) StartLeap(a, s, {ap.x, ap.y, gz}, 0.0f, std::clamp((ap.z - gz) / 600.0f, 0.25f, 0.9f), false);
            else a->EnableAI(false);
        }
        spdlog::info("oot behave: {:08X} Bubble's flames put out ({})", a->GetFormID(), how);
    };
    if (s.flames) {
        if (s.health >= 0.0f && hp < s.health - 0.5f && !a->IsDead()) {  // a tool's hit: no harm, but the flames go
            a->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kHealth, s.health - hp);
            douse("a tool's hit");
        } else if (LinkGuarding() && dist < 110.0f && OffFacing(player, a->GetPosition()) < 0.9f) {
            Clang(true);
            douse("Link's shield");
        } else if (dist < 70.0f && s.cool <= 0.0f) {  // its touch while aflame
            s.cool = 2.0f;
            if (in.rule->variant == "red") {
                HurtLink(a, LevelDamage(a, 4.0f), hitreact::Kind::Burn, "burns");
            } else {
                HurtLink(a, LevelDamage(a, 3.0f), hitreact::Kind::Small, "stings");
            }
        }
    }
}

void Poe(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist, float dt) {
    const auto pp = player->GetPosition();
    const float hp = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    const bool hurt = s.health >= 0.0f && hp < s.health - 0.5f;
    s.poeT += dt;
    switch (s.poe) {
        case 0:  // seen
            if (s.poeNext <= 0.0f) s.poeNext = Rand(7.0f, 12.0f);
            if (a->IsInCombat() && !s.leap.on && (s.poeT > s.poeNext || (hurt && Rand(0.0f, 1.0f) < 0.6f))) {
                Play(in, "vanish");
                in.lock = true;
                s.poe = 1;
                s.poeT = 0.0f;
            } else if (a->IsInCombat() && s.atkCool <= 0.0f && dist < 450.0f && dist > 120.0f) {  // its lantern spin
                s.atkCool = Rand(5.0f, 8.0f);
                RE::NiPoint3 toward = pp - a->GetPosition();
                toward.z = 0.0f;
                toward = toward / std::max(1.0f, toward.Length());
                Play(in, "spin");
                StartLeap(a, s, pp - toward * 60.0f, 30.0f, std::max(0.8f, MoveLen(in, "spin") * 0.6f));
                s.state = 2;  // reach: hit
                in.lock = true;
            }
            break;
        case 1:  // vanishing
            SetGhost(a, s, true);
            if (s.poeT > std::max(0.6f, MoveLen(in, "vanish"))) {
                in.vanished = true;
                if (in.root) in.root->SetAppCulled(true);
                s.poe = 2;
                s.poeT = 0.0f;
                s.poeNext = Rand(2.0f, 4.0f);
            }
            break;
        case 2:  // hidden: drifts elsewhere round Link
            SetGhost(a, s, true);
            if (hurt) a->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kHealth, s.health - hp);
            if (s.poeT > s.poeNext) {
                const float ang = Rand(0.0f, 2.0f * kPi), r = Rand(260.0f, 420.0f);
                RE::NiPoint3 to{pp.x + std::sin(ang) * r, pp.y + std::cos(ang) * r, pp.z + 200.0f};
                float gz = 0.0f;
                if (GroundBelow(player, to, 600.0f, gz) && std::abs(gz - pp.z) < 250.0f) {
                    to.z = gz;
                    a->SetPosition(to, true);
                }
                a->SetHeading(HeadingTo(a->GetPosition(), pp));
                in.vanished = false;
                if (in.root) in.root->SetAppCulled(false);
                Play(in, "appear");
                s.poe = 3;
                s.poeT = 0.0f;
            }
            break;
        case 3:  // appearing
            if (s.poeT > std::max(0.5f, MoveLen(in, "appear"))) {
                SetGhost(a, s, false);
                in.lock = false;
                s.poe = 0;
                s.poeT = 0.0f;
                s.poeNext = Rand(7.0f, 12.0f);
                s.atkCool = 0.0f;  // and straight at him
            }
            break;
    }
}

void ShowShape(Inst& in, const char* name, bool show) {
    if (!in.model) return;
    if (auto* o = in.model->GetObjectByName(name)) {
        if (show) o->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
        else o->GetFlags().set(RE::NiAVObject::Flag::kHidden);
    }
}

void Armos(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist) {
    if (a->IsDead()) {
        if (!s.exploded && in.deadFor > 0.8f) {  // it blows up
            s.exploded = true;
            const auto at = a->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 60.0f};
            bombfx::SpawnBlast(at);
            itemtools::ToolSound("SE_Item_Bomb_Explosion00");
            if (Flat(at, player->GetPosition()) < 220.0f) HurtLink(a, LevelDamage(a, 8.0f), hitreact::Kind::Knockdown, "explodes on");
            spdlog::info("oot behave: {:08X} Armos explodes", a->GetFormID());
        }
        return;
    }
    if (s.dormant) {
        SetGhost(a, s, true);
        ShowShape(in, "armos_Disguised_Base_Model", true);
        ShowShape(in, "armos_Active_Body_low", false);
        ShowShape(in, "armos_Active_Eye_low", false);
        if (dist < 170.0f) s.dormant = false;  // Link came close (or struck it: React)
    }
    if (!s.dormant && !s.awake) {
        s.awake = true;
        {
            spdlog::info("oot behave: {:08X} Armos wakes", a->GetFormID());
            SetGhost(a, s, false);
            ShowShape(in, "armos_Disguised_Base_Model", false);
            ShowShape(in, "armos_Active_Body_low", true);
            ShowShape(in, "armos_Active_Eye_low", true);
            a->EnableAI(true);
            in.lock = false;
            Play(in, "wake");
        }
    }
}

void IronKnuckle(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist) {
    auto* av = a->AsActorValueOwner();
    const float hp = av->GetActorValue(RE::ActorValue::kHealth);
    const float maxHp = std::max(1.0f, av->GetPermanentActorValue(RE::ActorValue::kHealth));
    if (!s.slowed) {  // slow and heavy in its armour (set, not added: a reload sets it again, never stacks)
        s.slowed = true;
        av->SetActorValue(RE::ActorValue::kSpeedMult, s.armourOff ? 130.0f : 60.0f);
    }
    if (!s.armourOff && hp < 0.5f * maxHp && !a->IsDead()) {  // its armour breaks off: fast now
        s.armourOff = true;
        for (const char* n : {"ironknuckle_Armor_Body_Back", "ironknuckle_Armor_Body_Button", "ironknuckle_Armor_Body_Snap",
                              "ironknuckle_Armor_Body_Front", "ironknuckle_Armor_Body_Belt_A", "ironknuckle_Armor_Body_Belt_B",
                              "ironknuckle_Armor_Body_Screw", "ironknuckle_Armor_Body_Screw_1", "ironknuckle_Armor_Body_Side",
                              "ironknuckle_Armor_Body_Sphere", "ironknuckle_Armor_Body_Strap", "ironknuckle_Armor_Shoulder_Belt_A",
                              "ironknuckle_Armor_Neck_Back", "ironknuckle_Armor_Arm_Belt_AShape"})
            ShowShape(in, n, false);
        av->SetActorValue(RE::ActorValue::kSpeedMult, 130.0f);
        bombfx::SpawnBlast(a->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 110.0f});
        Clang();
        spdlog::info("oot behave: {:08X} Iron Knuckle's armour breaks off", a->GetFormID());
    }
    // each axe blow shakes the ground: when its attack moves from the wind-up to the strike
    if (in.mode == Inst::Mode::kAction && in.seq.size() >= 2 && !in.e->attack.Empty()) {
        bool attackSeq = false;
        for (const auto& alt : in.e->attack.alts)
            if (alt == in.seq) attackSeq = true;
        if (attackSeq && in.seqI == 1 && s.smashSeq != 1) {
            RE::NiPoint3 fwd{std::sin(a->GetAngleZ()), std::cos(a->GetAngleZ()), 0.0f};
            const auto at = a->GetPosition() + fwd * 130.0f;
            itemtools::SpawnExplosion(player, itemtools::kExplDust, at);
            itemtools::ToolSound("SE_Player_Adult_Hammer_GroundHit_Stone00");
            RE::ShakeCamera(0.6f, at, 0.45f);
        }
        s.smashSeq = attackSeq ? in.seqI : 99;
    } else {
        s.smashSeq = 99;
    }
}

void Grabber(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist, float dt) {
    const bool likelike = in.e->key == "likelike";
    const auto pp = player->GetPosition();
    if (!s.grabbing) {
        // ReDead / Gibdo: reaching Link (its scream has usually frozen him); Like Like: touching him
        const bool reach = dist < (likelike ? 85.0f : 95.0f) && s.cool <= 0.0f && a->IsInCombat() && !player->IsDead();
        if (reach && (likelike || s.attacking || linkfreeze::WantsPad())) {
            s.grabbing = true;
            s.grabT = s.biteT = 0.0f;
            in.lock = true;
            a->EnableAI(false);
            linkfreeze::Hold(likelike ? 4.0f : 5.0f);
            Play(in, likelike ? "eat" : "grab");
            spdlog::info("oot behave: {:08X} {} {} Link - tap X", a->GetFormID(), in.e->key, likelike ? "swallows" : "jumps on");
        }
        return;
    }
    // holding him: glued to Link, facing him
    s.grabT += dt;
    s.biteT += dt;
    const float face = player->GetAngleZ();
    const RE::NiPoint3 fwd{std::sin(face), std::cos(face), 0.0f};
    a->SetPosition(pp + fwd * (likelike ? 10.0f : 38.0f), true);
    a->SetHeading(Wrap(face + kPi));
    if (!in.seq.empty() && in.mode != Inst::Mode::kAction) Play(in, likelike ? "eatloop" : "bite");  // loop it
    if (!likelike && s.biteT > std::max(0.6f, MoveLen(in, "bite"))) {
        s.biteT = 0.0f;
        HurtLink(a, LevelDamage(a, 3.0f), hitreact::Kind::Jolt, "bites");
    }
    const bool free = !linkfreeze::Held() || player->IsDead() || a->IsDead();
    if (likelike && !free && s.grabT > 3.5f && !s.ateShield) {  // held too long: it eats his shield and spits him out
        s.ateShield = true;
        if (auto* sh = player->GetEquippedObject(true); sh && sh->IsArmor()) {
            if (auto* obj = sh->As<RE::TESBoundObject>()) {
                player->RemoveItem(obj, 1, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, a);
                RE::SendHUDMessage::ShowHUDMessage("The Like Like ate your shield!", nullptr, false);
                spdlog::info("oot behave: {:08X} Like Like eats Link's shield ({})", a->GetFormID(), obj->GetName());
            }
        }
        linkfreeze::Release();
        Play(in, "spit");
        HurtLink(a, LevelDamage(a, 2.0f), hitreact::Kind::Knockdown, "spits out");
    }
    if (free || s.ateShield) {
        if (!s.ateShield) Play(in, likelike ? "fail" : "release");
        linkfreeze::Release();
        s.grabbing = false;
        s.ateShield = false;
        s.cool = likelike ? 6.0f : 8.0f;
        a->EnableAI(true);
        in.lock = false;
        RE::NiPoint3 back = a->GetPosition() - pp;
        back.z = 0.0f;
        back = back / std::max(1.0f, back.Length());
        if (!a->IsDead()) a->SetPosition(a->GetPosition() + back * 60.0f, true);
        spdlog::info("oot behave: {:08X} {} lets go of Link ({:.1f} s)", a->GetFormID(), in.e->key, s.grabT);
    }
}

void Tektite(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist) {
    if (s.onWater && in.mode != Inst::Mode::kAction) Play(in, "waterwait");  // bobbing on the water
    if (s.onWater && !a->IsInCombat()) {  // out of the fight: its AI back
        s.onWater = false;
        a->EnableAI(true);
    }
    if (!a->IsInCombat() || s.cool > 0.0f) return;
    s.onWater = false;  // this hop leaves the water (its landing decides again)
    const auto pp = player->GetPosition(), ap = a->GetPosition();
    RE::NiPoint3 toward = pp - ap;
    toward.z = 0.0f;
    toward = toward / std::max(1.0f, toward.Length());
    if (dist < 240.0f && s.atkCool <= 0.0f) {  // the pounce
        Play(in, "hopatk");
        StartLeap(a, s, pp - toward * 40.0f, 120.0f, 0.55f);
        s.state = 1;
        s.atkCool = Rand(2.5f, 4.5f);
        s.cool = 0.55f + Rand(0.6f, 1.2f);
    } else {  // a hop: toward him, from an odd angle; sometimes away
        const float turn = Rand(-0.9f, 0.9f) + (dist < 160.0f && Rand(0.0f, 1.0f) < 0.4f ? kPi : 0.0f);
        const float c = std::cos(turn), sn = std::sin(turn);
        const RE::NiPoint3 dir{toward.x * c - toward.y * sn, toward.x * sn + toward.y * c, 0.0f};
        const float len = Rand(130.0f, 230.0f);
        if (WallAhead(player, ap, dir, len)) {
            s.cool = 0.3f;
            return;
        }
        RE::NiPoint3 to = ap + dir * len;
        float surface = 0.0f;
        const bool water = WaterAt(player, to, surface);
        if (water && in.e->key != "tektite_blue") {  // only the Blue Tektite goes on water
            s.cool = 0.25f;
            return;
        }
        Play(in, "hop");
        if (water) to.z = surface;
        StartLeap(a, s, to, Rand(70.0f, 120.0f), 0.5f);
        s.leap.keepZ = water;
        s.leap.aiAfter = !water;  // on the water it sits there (its AI would sink it) until its next hop
        s.onWater = water;
        s.cool = 0.5f + (Rand(0.0f, 1.0f) < 0.3f ? Rand(1.0f, 1.8f) : Rand(0.15f, 0.5f));  // bursts, then a pause
    }
    in.lock = true;
}

void Keese(RE::PlayerCharacter* player, RE::Actor* a, Inst& in, State& s, float dist, float dt) {
    const auto pp = player->GetPosition(), ap = a->GetPosition();
    s.keeseT += dt;
    const float hp = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    const bool hurt = s.health >= 0.0f && hp < s.health - 0.5f;
    const std::string fx = in.rule ? in.rule->fx : std::string();
    // flying: it flutters about its course (the model; Creature Motion moves the actor)
    if (s.keese == 0 || s.keese == 3) {
        const float t = s.keeseT + static_cast<float>(a->GetFormID() & 0xFF);
        in.extra = {std::sin(t * 3.1f) * 14.0f + std::sin(t * 7.3f) * 5.0f, std::cos(t * 2.3f) * 10.0f,
                    std::sin(t * 4.7f) * 9.0f + std::sin(t * 11.0f) * 3.0f};
    } else {
        in.extra = {};
    }
    switch (s.keese) {
        case 0: {  // flying
            if (hurt && Rand(0.0f, 1.0f) < 0.5f) {  // knocked out of the air
                float gz = 0.0f;
                if (GroundBelow(player, {ap.x, ap.y, ap.z + 20.0f}, 2000.0f, gz)) {
                    Play(in, "stun");
                    StartLeap(a, s, {ap.x, ap.y, gz}, 0.0f, std::clamp((ap.z - gz) / 700.0f, 0.2f, 0.8f), false);
                    s.leap.aiAfter = false;
                    s.keese = 4;
                    s.keeseT = 0.0f;
                    in.lock = true;
                    return;
                }
            }
            if (!a->IsInCombat()) {  // out of a fight: a wall to perch on, near it
                if (s.cool > 0.0f || dist < 900.0f) return;
                s.cool = Rand(4.0f, 8.0f);
                for (int k = 0; k < 6; ++k) {
                    const float ang = Rand(0.0f, 2.0f * kPi);
                    const RE::NiPoint3 dir{std::sin(ang), std::cos(ang), 0.0f};
                    const RE::NiPoint3 from = ap + RE::NiPoint3{0.0f, 0.0f, 40.0f};
                    RE::NiPoint3 hit{}, nrm{};
                    if (RayHit(player, from, from + dir * 450.0f, hit, &nrm) && std::abs(nrm.z) < 0.4f) {
                        const RE::NiPoint3 spot = hit - dir * 22.0f;  // just off the wall
                        Play(in, "land");
                        StartLeap(a, s, spot, 30.0f, 0.6f, false);
                        s.leap.keepZ = true;
                        s.leap.aiAfter = false;
                        a->SetHeading(std::atan2(-dir.x, -dir.y));  // its back to the wall
                        s.keese = 1;
                        s.keeseT = 0.0f;
                        in.lock = true;
                        spdlog::info("oot behave: {:08X} Keese perches on a wall", a->GetFormID());
                        return;
                    }
                }
                return;
            }
            // a dive at Link
            if (s.atkCool <= 0.0f && dist > 180.0f && dist < 750.0f) {
                s.atkCool = Rand(3.0f, 6.0f);
                Play(in, "swoop");
                StartLeap(a, s, pp + RE::NiPoint3{0.0f, 0.0f, 70.0f}, -40.0f, std::clamp(dist / 900.0f, 0.35f, 0.8f));
                s.leap.keepZ = true;
                s.leap.aiAfter = false;
                s.keese = 2;
                in.lock = true;
            }
            break;
        }
        case 1: {  // perched: until Link comes near or strikes it
            if (in.mode != Inst::Mode::kAction) Play(in, "perch");
            if (dist < 650.0f || hurt || a->IsInCombat()) {
                Play(in, "takeoff");
                a->EnableAI(true);
                s.keese = 0;
                in.lock = false;
                s.cool = Rand(6.0f, 10.0f);
                spdlog::info("oot behave: {:08X} Keese takes off the wall", a->GetFormID());
            }
            break;
        }
        case 2: {  // the dive arrived (its leap ended): on Link, or off his shield
            if (Flat(ap, pp) < 110.0f) {
                if (LinkGuarding() && OffFacing(player, ap) < 0.9f) {
                    Clang(true);
                    Play(in, "miss");
                } else {
                    Play(in, "bite");
                    if (fx == "fire" && !s.burnt) {
                        HurtLink(a, LevelDamage(a, 3.0f), hitreact::Kind::Burn, "sets fire to");
                        s.burnt = true;  // as in OoT, its flames are spent
                        ootenemies::StopFx(in);
                    } else if (fx == "ice") {
                        HurtLink(a, LevelDamage(a, 3.0f), hitreact::Kind::Freeze, "freezes");
                    } else if (fx == "thunder") {
                        HurtLink(a, LevelDamage(a, 3.0f), hitreact::Kind::Shock, "shocks");
                    } else {
                        HurtLink(a, LevelDamage(a, 2.5f), hitreact::Kind::Jolt, "bites");
                    }
                }
            }
            // and off again: back and up
            RE::NiPoint3 away = ap - pp;
            away.z = 0.0f;
            away = away / std::max(1.0f, away.Length());
            Play(in, "escape");
            StartLeap(a, s, ap + away * 260.0f + RE::NiPoint3{0.0f, 0.0f, 160.0f}, 30.0f, 0.7f, false);
            s.leap.keepZ = true;
            s.keese = 3;
            in.lock = true;  // (the landing code let go a moment ago)
            break;
        }
        case 3:  // flown off (its leap ended: AI back on, Creature Motion has it again)
            s.keese = 0;
            in.lock = false;
            break;
        case 4: {  // stunned on the ground, then up
            if (in.mode != Inst::Mode::kAction && s.keeseT < 2.5f) Play(in, "stunloop");
            if (s.keeseT > 2.5f) {
                Play(in, "recover");
                a->EnableAI(true);
                s.keese = 0;
                in.lock = false;
            }
            break;
        }
    }
}

// ---- every frame ----
void Frame(RE::PlayerCharacter* player, float dt) {
    ReadCfg();
    if (!g_on || !player) return;
    dt = std::clamp(dt, 0.0f, 0.1f);
    g_now += dt;
    // Link's new attack
    g_swingNew = false;
    if (g_guest.status & ootbridge::guest_status::kAction) {
        if (g_guest.actionSeq != g_swingSeq) {
            g_swingNew = g_guest.action != 0;
            g_swingSeq = g_guest.actionSeq;
        }
    }
    const auto pp = player->GetPosition();
    for (auto& [id, in] : ootenemies::g_inst) {
        if (!in.e || !in.root) continue;
        auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
        if (!a || a->IsDisabled() || !a->Is3DLoaded()) continue;
        auto& s = g_s[id];
        const std::string& k = in.e->key;
        if (!s.init) {
            s.init = true;
            // a save can carry this file's ghost flag and AI switch (made mid-dodge, mid-grab): start from what it has
            s.ghost = a->IsGhost();
            SetGhost(a, s, false);
            if (k != "armos" && !a->IsAIEnabled() && !a->IsDead()) a->EnableAI(true);
            s.cool = Rand(0.5f, 1.5f);
            s.atkCool = Rand(2.0f, 5.0f);
            s.sideCool = Rand(1.0f, 3.0f);
            if (k == "armos" && !a->IsDead() && !a->IsInCombat()) {  // a statue until Link comes
                s.dormant = true;
                s.awake = false;
                a->EnableAI(false);
                in.lock = true;
                Play(in, "statue");
            }
        }
        const float dist = Flat(a->GetPosition(), pp);
        s.t += dt;
        s.cool -= dt;
        s.atkCool -= dt;
        s.sideCool -= dt;
        s.openFor -= dt;
        s.flameBack -= dt;
        const bool attacking = a->AsActorState()->GetAttackState() != RE::ATTACK_STATE_ENUM::kNone;
        const bool attackStarted = attacking && !s.attacking;
        s.attacking = attacking;
        if (a->IsDead()) {
            if (s.grabbing) linkfreeze::Release();
            s.grabbing = false;
            EndMoves(a, in, s);
            SetGhost(a, s, false);
            if (k == "armos") Armos(player, a, in, s, dist);
            continue;
        }
        // a running leap
        if (StepLeap(player, a, s, dt)) {
            if (s.ghostFor > 0.0f) SetGhost(a, s, true);
        } else if (s.leap.t > 0.0f) {
            s.leap.t = 0.0f;
            // landed: a jump attack strikes, a lantern spin reaches
            if (s.state == 1 || s.state == 2) {
                if (Flat(a->GetPosition(), pp) < 130.0f) {
                    if (LinkGuarding() && OffFacing(player, a->GetPosition()) < 0.9f) {
                        Clang();
                        Play(in, "repelled");
                        spdlog::info("oot behave: {:08X} {} bounces off Link's shield", id, k);
                    } else {
                        HurtLink(a, LevelDamage(a, s.state == 1 ? 5.0f : 4.0f),
                                 s.state == 1 ? hitreact::Kind::Medium : hitreact::Kind::Small,
                                 s.state == 1 ? "jump-attacks" : "swings its lantern at");
                    }
                }
                s.state = 0;
            }
            if (k != "poe" || s.poe == 0) in.lock = false;
            if (s.ghostFor > 0.0f) {
                s.ghostFor = 0.0f;
                SetGhost(a, s, false);
            }
        }
        if (s.leap.on) {
            s.health = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
            continue;
        }
        (void)attackStarted;
        if (k == "lizalfos" || k == "dinolfos") Lizalfos(player, a, in, s, dist);
        else if (k == "wolfos") Wolfos(player, a, in, s, dist);
        else if (k == "skulltula" || k == "skulltula_gold") Skulltula(player, a, in, s, dist);
        else if (k == "bubble") Bubble(player, a, in, s, dist);
        else if (k == "poe" || k == "poe_big") Poe(player, a, in, s, dist, dt);
        else if (k == "armos") Armos(player, a, in, s, dist);
        else if (k == "ironknuckle") IronKnuckle(player, a, in, s, dist);
        else if (k == "redead" || k == "gibdo" || k == "likelike") Grabber(player, a, in, s, dist, dt);
        else if (k == "tektite" || k == "tektite_blue") Tektite(player, a, in, s, dist);
        else if (k == "keese") Keese(player, a, in, s, dist, dt);
        // a Skulltula's drop: the model comes down its thread (0.7 s), the actor stays where it is
        if ((k == "skulltula" || k == "skulltula_gold") && s.state == 1) {
            if (s.t > 0.7f) s.state = 0;
        }
        s.health = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    }
    // forget the gone (unloaded mid-move: AI back on, ghost off, Link let go)
    for (auto it = g_s.begin(); it != g_s.end();) {
        if (ootenemies::g_inst.contains(it->first)) {
            ++it;
            continue;
        }
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(it->first); a && !a->IsDeleted()) {
            if (it->second.leap.on || it->second.grabbing) a->EnableAI(true);
            if (it->second.ghost) SetGhost(a, it->second, false);
        }
        if (it->second.grabbing) linkfreeze::Release();
        it = g_s.erase(it);
    }
}

}  // namespace ootbehave
