// OoT's shield deflect in Skyrim (user, 2026-11-29: "can you get oots deflect mechanics working properly in skyrim,
// when i time a block right the target should stagger itself"). In OoT a blade that meets Link's raised shield
// glances off with a clang and the attacker reels back. Here: OoT's R (the reader's kGuard bit, item_tools.inl
// GuardTick) raised no more than DeflectWindow seconds before a melee hit lands, the attacker within DeflectAngle
// degrees of Link's front, a Skyrim shield equipped (as for the block itself) = a timed block:
//  - the hit glances off: Skyrim's own hit goes on as a fully blocked one with no damage, no stagger on the player,
//    no crit / sneak / limb effects (so its block spark and sound, Precision's blocked impulse, still play);
//  - the attacker staggers away from Link (DeflectStagger; bosses and giants a third of it);
//  - the remake's own shield clang (Hylian adult, Deku child; BodySoft for claws and fists).
// A late raise is an ordinary Skyrim block, as before. A raise counts for the timing only when the shield was down at
// least DeflectRearm seconds first, so tapping R doesn't hold the window open.
// Arrows and thrown missiles (item_tools.inl ShieldStopProjectiles) blocked inside the window go back at whoever shot
// them (DeflectReflect), as OoT's shield sends a Deku Scrub's nut back; a late block still just stops them for stamina.
//
// The hook: Skyrim's melee hit (AE ID 38627, EngineMeleeHit in plugin.cpp) builds the HitData and calls ProcessHit
// (ID 38586) at +0x4A8; that call is wrapped (trampoline) so a hit on the player is looked at before it is applied.
// Only installed when EngineMeleeHit's byte check passed (the plain ProcessHit call is there); another mod already on
// that call, or another game version, leaves it off with a warning.
// Included in plugin.cpp after item_tools.inl (IsBoss, ActorHeight, ToolSound) and EngineMeleeHit.
namespace mastersword {  // src/master_sword.inl (included later): the Master Sword's bane on the player's hits
void OnPlayerHit(RE::Actor* target, RE::HitData& hit);
}  // namespace mastersword

namespace deflect {

struct Cfg {
    bool on = true;
    float window = 0.30f;   // s from the raise
    float rearm = 0.35f;    // s the shield must have been down before a raise counts
    float angle = 75.0f;    // degrees either side of Link's facing
    float stagger = 1.0f;   // the attacker's staggerMagnitude
    bool reflect = true;    // timed blocks send arrows / thrown missiles back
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
            auto num = [&](const char* k, float& out, float lo, float hi) {
                if (key == k) out = std::clamp(std::stof(value), lo, hi);
            };
            if (key == "Deflect") g_cfg.on = std::stoi(value) != 0;
            if (key == "DeflectReflect") g_cfg.reflect = std::stoi(value) != 0;
            num("DeflectWindow", g_cfg.window, 0.0f, 2.0f);
            num("DeflectRearm", g_cfg.rearm, 0.0f, 3.0f);
            num("DeflectAngle", g_cfg.angle, 10.0f, 180.0f);
            num("DeflectStagger", g_cfg.stagger, 0.0f, 2.0f);
        } catch (...) {
        }
    }
    spdlog::info("deflect: Deflect={} window {:.2f} s, rearm {:.2f} s, angle {:.0f}, stagger {:.2f}, reflect {}",
                 g_cfg.on, g_cfg.window, g_cfg.rearm, g_cfg.angle, g_cfg.stagger, g_cfg.reflect);
}

// ---- the guard's timing (fed every tools tick by GuardTick) ----
std::atomic<long long> g_raisedNs{0};   // when the shield last went up (a raise that counts), 0 = none
std::atomic<long long> g_downNs{0};     // when it last went down
std::atomic<long long> g_noteNs{0};     // the last NoteGuard (a stale state counts as down)
std::atomic<bool> g_up{false};

void NoteGuard(bool up) {
    const long long now = NowNs();
    g_noteNs = now;
    const bool was = g_up.exchange(up);
    if (up && !was) {
        const long long down = g_downNs.load();
        const bool rested = down == 0 || now - down >= static_cast<long long>(g_cfg.rearm * 1e9);
        g_raisedNs = rested ? now : 0;
    } else if (!up && was) {
        g_downNs = now;
        g_raisedNs = 0;
    }
}

// Seconds since a raise that counts, while the shield is still up; -1 otherwise.
float SinceRaise() {
    const long long now = NowNs(), raised = g_raisedNs.load();
    if (!g_cfg.on || !g_up.load() || raised == 0 || now - g_noteNs.load() > 250000000LL) return -1.0f;
    return static_cast<float>(static_cast<double>(now - raised) / 1e9);
}

bool Timed(float& since) {
    since = SinceRaise();
    return since >= 0.0f && since <= g_cfg.window;
}

bool InFront(RE::PlayerCharacter* player, const RE::NiPoint3& at) {
    const auto pp = player->GetPosition();
    const float dx = at.x - pp.x, dy = at.y - pp.y;
    if (dx * dx + dy * dy < 1.0f) return true;
    float diff = std::fmod(std::abs(std::atan2(dx, dy) - player->GetAngleZ()), 2.0f * ootmap::kPi);
    if (diff > ootmap::kPi) diff = 2.0f * ootmap::kPi - diff;
    return diff <= g_cfg.angle * ootmap::kPi / 180.0f;
}

void Clang(bool soft, bool bullet) {
    static unsigned n = 0;
    const bool child = g_linkChild;
    const char* kind = bullet ? "BulletWood" : soft ? "BodySoft" : "EnemySword";
    const std::string name = std::format("SE_ReactionHit_Guard_Shield{}_{}0{}", child ? "Deku" : "Hylian", kind,
                                         (bullet || soft) ? 0u : (n++ & 1u));
    itemtools::ToolSound(name.c_str());
}

// The attacker reels back from Link: stagger thrown away from him (the Deku Seed's direction maths, item_tools.inl).
void StaggerAway(RE::Actor* a, const RE::NiPoint3& from, float magnitude) {
    const auto ap = a->GetPosition();
    float rel = std::fmod(std::atan2(from.x - ap.x, from.y - ap.y) - a->GetAngleZ(), 6.2831853f);
    if (rel < 0.0f) rel += 6.2831853f;
    a->SetGraphVariableFloat("staggerDirection", rel / 6.2831853f);
    a->SetGraphVariableFloat("staggerMagnitude", magnitude);
    a->NotifyAnimationGraph("staggerStart");
}

// A melee hit on the player, before Skyrim applies it. True: deflected (hit changed, the attacker's stagger queued).
bool TryDeflect(RE::PlayerCharacter* player, RE::HitData& hit) {
    if (!g_engaged || !g_guestAlive || player->IsDead() || player->IsInKillMove()) return false;
    auto attackerPtr = hit.aggressor.get();
    RE::Actor* attacker = attackerPtr.get();
    if (!attacker || attacker == player || attacker->IsInKillMove()) return false;
    float since = -1.0f;
    if (!Timed(since)) return false;
    auto* left = player->GetEquippedObject(true);
    if (!left || !left->IsArmor()) return false;  // no Skyrim shield: no block either (GuardTick)
    if (!InFront(player, attacker->GetPosition())) return false;
    const float was = hit.totalDamage;
    const bool power = hit.flags.any(RE::HitData::Flag::kPowerAttack), bash = hit.flags.any(RE::HitData::Flag::kBash);
    hit.totalDamage = 0.0f;
    hit.physicalDamage = 0.0f;
    hit.targetedLimbDamage = 0.0f;
    hit.sneakAttackBonus = 0.0f;
    hit.bonusHealthDamageMult = 0.0f;
    hit.reflectedDamage = 0.0f;
    hit.stagger = 0.0f;
    hit.percentBlocked = 1.0f;
    hit.criticalEffect = nullptr;
    hit.flags.set(RE::HitData::Flag::kBlocked);
    hit.flags.reset(RE::HitData::Flag::kBlockWithWeapon, RE::HitData::Flag::kCritical,
                    RE::HitData::Flag::kCriticalOnDeath, RE::HitData::Flag::kFatal, RE::HitData::Flag::kDismemberLimb,
                    RE::HitData::Flag::kExplodeLimb, RE::HitData::Flag::kCrippleLimb, RE::HitData::Flag::kDisarm,
                    RE::HitData::Flag::kDisableWeapon, RE::HitData::Flag::kSneakAttack);
    const bool soft = !hit.weapon || hit.weapon->IsHandToHandMelee();
    const bool big = itemtools::IsBoss(attacker) || itemtools::ActorHeight(attacker) > 250.0f;
    const float mag = g_cfg.stagger * (big ? 0.35f : 1.0f);
    const std::string name = attacker->GetName();
    const std::string weap = hit.weapon ? hit.weapon->GetName() : "";
    // the stagger, sound and log on the main thread's task queue: this runs inside the attacker's hit frame
    if (auto* tasks = SKSE::GetTaskInterface()) {
        tasks->AddTask([h = attacker->GetHandle(), from = player->GetPosition(), mag, soft, big, since, was, power,
                        bash, name, weap]() {
            Clang(soft, false);
            auto a = h.get();
            if (a && !a->IsDead() && mag > 0.0f) StaggerAway(a.get(), from, mag);
            static int logged = 0;
            if (logged++ < 200)
                spdlog::info("deflect: timed block ({:.2f} s after the raise): {}'s {}{} glances off ({:.1f} damage -> 0), "
                             "staggered {:.2f}{}", since, name, weap.empty() ? "attack" : weap,
                             power ? " power attack" : bash ? " bash" : "", was, mag, big ? " (big)" : "");
        });
    }
    return true;
}

// ---- arrows and thrown missiles (ShieldStopProjectiles) ----
// A timed block sends the shot back at its shooter's chest (straight back with no shooter), now Link's: it can hit
// the one who loosed it. Speed kept. True: reflected (no stamina cost).
bool TryReflect(RE::PlayerCharacter* player, RE::Projectile* proj) {
    float since = -1.0f;
    if (!g_cfg.reflect || !Timed(since) || !player || !proj) return false;
    auto& rt = proj->GetProjectileRuntimeData();
    const RE::NiPoint3 p = proj->GetPosition();
    float speed = rt.linearVelocity.Length();
    if (speed < 300.0f) speed = 300.0f;
    RE::NiPoint3 dir = rt.linearVelocity * -1.0f;
    auto shooterPtr = rt.shooter.get();
    RE::TESObjectREFR* shooter = shooterPtr.get();
    std::string who = "nobody";
    if (shooter && shooter->Is3DLoaded()) {
        RE::NiPoint3 aim = shooter->GetPosition();
        aim.z += shooter->GetHeight() * 0.6f;
        dir = aim - p;
        who = shooter->GetDisplayFullName();
    }
    if (dir.Unitize() < 0.001f) return false;
    rt.linearVelocity = dir * speed;
    proj->data.angle.z = std::atan2(dir.x, dir.y);
    proj->data.angle.x = std::atan2(-dir.z, std::sqrt(dir.x * dir.x + dir.y * dir.y));
    rt.desiredTarget = shooter ? shooter->GetHandle() : RE::ObjectRefHandle{};
    rt.shooter = player->GetHandle();
    proj->SetActorCause(player->GetActorCause());
    Clang(false, true);
    static int logged = 0;
    if (logged++ < 100)
        spdlog::info("deflect: timed block ({:.2f} s after the raise) sends {} back at {}", since,
                     proj->GetDisplayFullName(), who);
    return true;
}

// ---- the hook ----
using ProcessHitFn = void (*)(RE::Actor* target, RE::HitData& hit);
ProcessHitFn g_processHit = nullptr;

void ProcessHitHook(RE::Actor* target, RE::HitData& hit) {
    if (target && target->IsPlayerRef()) {
        // OoT's invincibility after a knockdown (hit_react.inl) comes first: the hit does nothing, nothing to deflect
        if (!hitreact::FilterHit(hit)) TryDeflect(static_cast<RE::PlayerCharacter*>(target), hit);
    } else if (auto aggressor = hit.aggressor.get(); target && aggressor && aggressor->IsPlayerRef()) {
        mastersword::OnPlayerHit(target, hit);  // the player's hits: the Master Sword's x1.5 / banish
    }
    g_processHit(target, hit);
}

// SKSEPluginLoad (SKSE::Init made the trampoline). others: another feature wants the player's melee hits too (the
// Master Sword), so the wrapper goes in even with Deflect=0 (TryDeflect then never acts: SinceRaise needs it on).
void Install(bool others = false) {
    LoadSettings();
    if (!g_cfg.on && !others) {
        spdlog::info("deflect: off (Deflect=0); blocks are Skyrim's own");
        return;
    }
    if (!EngineMeleeHit()) {  // its byte check: the plain ProcessHit call at +0x4A8
        spdlog::warn("deflect: Skyrim's melee hit not as expected; timed blocks don't deflect melee (arrows still do)");
        return;
    }
    const std::uintptr_t site = REL::ID(38627).address() + 0x4A8;
    g_processHit = reinterpret_cast<ProcessHitFn>(SKSE::GetTrampoline().write_call<5>(site, ProcessHitHook));
    spdlog::info("deflect: melee hits on the player pass through the timed-block check (ProcessHit call at {:#x})",
                 site - REL::Module::get().base());
}

}  // namespace deflect
