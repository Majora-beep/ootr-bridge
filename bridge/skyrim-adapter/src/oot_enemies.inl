// ---- The remake's enemies in place of Relics of Hyrule's (user, 2026-11-29: "can you replace the custom enemies in
// relics of hyrule with their oot counterpart from the remake? feel free to use the oot animations if you can") ------
// Included by plugin.cpp inside its anonymous namespace after epona_horse.inl (same route as Epona: LoadModelCopy,
// kModelUnits, OrthonormalizeColumns, Ease).
//
// Relics of Hyrule's enemies are Skyrim creatures (Keese on the Chaurus Flyer, Lizalfos on the lesser Daedroth, Wolfos
// on the werewolf, Stalfos on the skeleton ...). Their records, AI, stats, sounds and hit boxes stay Relics of Hyrule's;
// only the look changes: every loaded actor that a rule of SKSE\Plugins\OoTBridgeEnemies.json matches (by race editor
// ID, skin mesh path or display name) gets the remake's model of its OoT counterpart (meshes\oot\enemies\<key>.nif,
// tools/export_enemy_nifs.py) hung on its 3D, the actor's own geometry hidden every frame (never its nodes: Skyrim's
// skeleton, collision and AI keep running underneath), and the model's bones posed from the enemy's own OoT clips
// (SKSE\Plugins\OoTBridgeEnemy_<key>.bin, tools/bake_enemy_anims.py) picked from what the actor does:
//   dead -> die (held; the 1-frame ragdoll deaths of the Lizalfos / Dinolfos tip over, Bubbles / Tektites / Poes /
//   Keese vanish like OoT's), health dropped -> hit (block while blocking), attack started -> attack (at the clip's own
//   speed x rate), combat started -> alert, else idle / combat_idle / walk / run by how fast it really moves, timed to
//   the clip's ground speed so the feet don't slide. Flyers and floaters (Keese, Bubble) follow a body bone of the
//   Skyrim skeleton (anchor), the rest stand on the actor's feet.
// Size: the remake's own (metres x 70) x the rule's / enemy's scale x the reference's scale.
// Out in Skyrim (user, 2026-11-29: "it would be a waste to keep these contained to relics of hyrule areas ... placed
// appropriately based on location ... stalchilds can spawn at night and tunnel out of the ground like in oot"):
//   - at data load Relics of Hyrule's enemies (its NPCs and its own leveled lists) are added to the vanilla encounter
//     lists that fit them ("spawns" in the JSON: Keese with the cave vermin, Lizalfos in the marshes, ReDeads in
//     Nordic tombs, Armos with the Dwemer constructs ...), so Skyrim's own encounter zones place and level them; no
//     plugin record is overridden, so this merges with whatever else edits those lists;
//   - Wolfos may come where a troll would: next to every troll in every leveled list, and a fixed share of the
//     trolls placed straight in the world are swapped for one when their cell loads ("troll_swap");
//   - Stalchildren at night ("night"): outdoors, away from towns and houses, they tunnel up out of the ground round
//     Link with the remake's Appear clip and burrow back at dawn (Disappear), as in Hyrule Field; Poes now and then.
// INI [Enemies]: OoTEnemies=1, OoTEnemyRange=8000, OoTEnemyMax=32, OoTEnemySpawns=1, OoTEnemyTrollSwap=1,
// OoTEnemyNight=1. The log says which rule each actor took
// ("oot enemies:" lines). Unverified in game when written.

namespace ootenemies {

struct Cfg {
    bool loaded = false;
    bool on = true;        // OoTEnemies
    float range = 8000.0f;  // OoTEnemyRange: units from the player
    int maxActive = 32;    // OoTEnemyMax
    bool undead = true;    // OoTEnemyUndead: ActorTypeUndead on the enemies "undead": true names
    bool crawl = true;     // OoTEnemyFollowTilt: the model follows Creature Motion's wall / ceiling tilt
    bool spawns = true;    // OoTEnemySpawns: Relics of Hyrule's enemies in the vanilla encounter lists
    bool trollSwap = true; // OoTEnemyTrollSwap: Wolfos where trolls would be
    bool night = true;     // OoTEnemyNight: Stalchildren (and Poes) out at night
    bool puff = true;      // OoTEnemyPuff: defeated enemies vanish in a cloud of smoke, their loot on the ground
    bool eyeLight = true;  // OoTEnemyEyeLight: glowing eyes light their surroundings
    bool fireLight = true; // OoTEnemyFireLight: Fire Keese and Bubbles' flames light their surroundings
} g_cfg;

const Cfg& C() {
    if (g_cfg.loaded) return g_cfg;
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
            if (key == "OoTEnemies") g_cfg.on = std::stoi(value) != 0;
            if (key == "OoTEnemyRange") g_cfg.range = std::clamp(std::stof(value), 500.0f, 40000.0f);
            if (key == "OoTEnemyMax") g_cfg.maxActive = std::clamp(std::stoi(value), 1, 128);
            if (key == "OoTEnemyUndead") g_cfg.undead = std::stoi(value) != 0;
            if (key == "OoTEnemyFollowTilt") g_cfg.crawl = std::stoi(value) != 0;
            if (key == "OoTEnemySpawns") g_cfg.spawns = std::stoi(value) != 0;
            if (key == "OoTEnemyTrollSwap") g_cfg.trollSwap = std::stoi(value) != 0;
            if (key == "OoTEnemyNight") g_cfg.night = std::stoi(value) != 0;
            if (key == "OoTEnemyPuff") g_cfg.puff = std::stoi(value) != 0;
            if (key == "OoTEnemyEyeLight") g_cfg.eyeLight = std::stoi(value) != 0;
            if (key == "OoTEnemyFireLight") g_cfg.fireLight = std::stoi(value) != 0;
        } catch (...) {
            spdlog::warn("oot enemies: bad INI value {}={}", key, value);
        }
    }
    return g_cfg;
}

std::string Lower(std::string v) {
    for (auto& ch : v) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return v;
}

// ---- clips ------------------------------------------------------------------------------------------------------
struct Clip {
    std::string name;
    std::uint32_t frames = 0;
    float fps = 30.0f, speed = 0.0f;  // speed: ground m/s of a walk / run loop (0: not measured)
    std::vector<float> data;          // frames x bones x 12
    float Duration() const { return frames > 1 ? (frames - 1) / fps : 0.0f; }
};

using Seq = std::vector<int>;  // clip indices played one after another
struct Role {
    std::vector<Seq> alts;
    bool Empty() const { return alts.empty(); }
};

struct Enemy {
    std::string key;
    nlohmann::json roleSpec;
    std::string anchor;
    float anchorDown = 0.0f, lift = 0.0f, scale = 1.0f, rate = 1.0f, vanish = -1.0f;
    float hover = 0.0f, bob = 0.0f;  // metres the model floats while alive, and its slow bob
    bool topple = false, undead = false, pile = false;
    std::unordered_map<std::string, std::array<float, 7>> pileAxes;  // joint -> long axis, centre, half length (m)
    bool pileAxesTried = false;
    struct LightSpec {
        std::string bone;          // the joint it hangs on (export_enemy_nifs.py eye_light / lantern_light)
        float off[3]{}, col[3]{};  // offset in that joint's frame (m), the glow's colour
        float radius = -1.0f, strength = -1.0f;  // metres / fade; < 0: the JSON's "eye_light" values
        bool eye = true;
    };
    std::vector<LightSpec> lights;           // its eyes' light, then the others (the Poe's lantern)
    bool eyeTried = false;
    std::vector<std::string> hang;           // joints kept hanging straight down (the Poe's lantern)
    float flareCol[3]{1.0f, 0.42f, 0.3f}, flareRadius = 4.5f, flareStrength = 2.2f;  // the scream's eye flare light
    std::vector<std::string> bones;
    std::vector<Clip> clips;
    Role idle, walk, run, combatIdle, alert, attack, hit, block, die, appear, disappear, shout;
    std::unordered_map<std::string, Role> moves;  // "m_<name>" roles: the OoT behaviours' own moves (oot_behave.inl)
    bool loaded = false, failed = false;
    int Find(std::string_view n) const {
        for (std::size_t i = 0; i < clips.size(); ++i)
            if (clips[i].name == n) return static_cast<int>(i);
        return -1;
    }
};

struct Rule {
    std::string race, skin, name, enemy, variant, fx;  // fx: an element of the JSON's "fx" table
    float scale = 1.0f;
};

std::unordered_map<std::string, Enemy> g_enemies;
std::vector<Rule> g_rules;
bool g_cfgTried = false, g_cfgOk = false;
nlohmann::json g_raw;  // the whole file: spawns, troll_swap, night

bool LoadConfig() {
    if (g_cfgTried) return g_cfgOk;
    g_cfgTried = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeEnemies.json");
    if (!f) {
        spdlog::info("oot enemies: SKSE\\Plugins\\OoTBridgeEnemies.json not found; Skyrim's own enemy looks");
        return false;
    }
    try {
        nlohmann::json j;
        f >> j;
        g_raw = j;
        for (auto& [k, v] : j["enemies"].items()) {
            Enemy e;
            e.key = k;
            e.roleSpec = v.value("roles", nlohmann::json::object());
            e.anchor = v.value("anchor", std::string());
            e.anchorDown = v.value("anchor_down", 0.0f);
            e.undead = v.value("undead", false);
            e.lift = v.value("lift", 0.0f);
            e.hover = v.value("hover", 0.0f);
            if (v.contains("flare")) {  // the scream's eye flare: its light (the NIF's OoTFlare draws it)
                const auto& f = v["flare"];
                if (f.contains("colour"))
                    for (int q = 0; q < 3; ++q) e.flareCol[q] = f["colour"][q].get<float>();
                e.flareRadius = f.value("radius", e.flareRadius);
                e.flareStrength = f.value("strength", e.flareStrength);
            }
            if (v.contains("hang"))
                for (const auto& h : v["hang"]) e.hang.push_back(h.get<std::string>());  // the Poes: Creature Motion cannot fly their human skeleton
            e.bob = v.value("bob", 0.0f);  // metres up (the Skulltula hangs below its origin, from its thread)
            e.scale = v.value("scale", 1.0f);
            e.rate = v.value("rate", 1.0f);
            if (v.contains("die_opts")) {
                e.topple = v["die_opts"].value("topple", false);
                e.vanish = v["die_opts"].value("vanish", -1.0f);
                e.pile = v["die_opts"].value("pile", false);
            }
            g_enemies.emplace(k, std::move(e));
        }
        for (const auto& r : j["rules"]) {
            Rule rule;
            rule.race = Lower(r.value("race", std::string()));
            rule.skin = Lower(r.value("skin", std::string()));
            rule.name = Lower(r.value("name", std::string()));
            rule.enemy = r.value("enemy", std::string());
            rule.variant = r.value("variant", std::string());
            rule.fx = r.value("fx", std::string());
            rule.scale = r.value("scale", 1.0f);
            if (!g_enemies.contains(rule.enemy)) {
                spdlog::warn("oot enemies: a rule names unknown enemy '{}'", rule.enemy);
                continue;
            }
            g_rules.push_back(std::move(rule));
        }
    } catch (const std::exception& e) {
        spdlog::warn("oot enemies: OoTBridgeEnemies.json unreadable ({})", e.what());
        return false;
    }
    g_cfgOk = !g_rules.empty();
    spdlog::info("oot enemies: {} enemies, {} rules", g_enemies.size(), g_rules.size());
    return g_cfgOk;
}

void ParseRole(Enemy& e, const char* name, Role& role) {
    if (!e.roleSpec.contains(name)) return;
    const auto& v = e.roleSpec[name];
    std::vector<std::string> alts;
    if (v.is_array())
        for (const auto& a : v) alts.push_back(a.get<std::string>());
    else
        alts.push_back(v.get<std::string>());
    for (const auto& a : alts) {
        Seq s;
        std::size_t start = 0;
        while (start <= a.size()) {
            const auto plus = a.find('+', start);
            const std::string c = a.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
            const int i = e.Find(c);
            if (i >= 0)
                s.push_back(i);
            else if (!c.empty())
                spdlog::warn("oot enemies: {} has no clip '{}' ({})", e.key, c, name);
            if (plus == std::string::npos) break;
            start = plus + 1;
        }
        if (!s.empty()) role.alts.push_back(std::move(s));
    }
}

bool LoadClips(Enemy& e) {
    if (e.loaded) return true;
    if (e.failed) return false;
    auto fail = [&](const char* why) {
        e.failed = true;
        spdlog::warn("oot enemies: {} - {}; it keeps Relics of Hyrule's look", e.key, why);
        return false;
    };
    std::ifstream f(std::format("Data\\SKSE\\Plugins\\OoTBridgeEnemy_{}.bin", e.key), std::ios::binary);
    if (!f) return fail("no OoTBridgeEnemy bin");
    char magic[4]{};
    std::uint32_t hdr[3]{};
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (!f || std::memcmp(magic, "OENM", 4) != 0 || hdr[0] != 1 || hdr[1] == 0 || hdr[1] > 512 || hdr[2] == 0 ||
        hdr[2] > 256)
        return fail("unknown bin layout");
    const std::uint32_t nb = hdr[1];
    for (std::uint32_t i = 0; i < nb; ++i) {
        char name[33]{};
        f.read(name, 32);
        e.bones.emplace_back(name);
    }
    for (std::uint32_t i = 0; i < hdr[2]; ++i) {
        Clip c;
        char name[33]{};
        f.read(name, 32);
        f.read(reinterpret_cast<char*>(&c.frames), 4);
        f.read(reinterpret_cast<char*>(&c.fps), 4);
        f.read(reinterpret_cast<char*>(&c.speed), 4);
        if (!f || c.frames == 0 || c.frames > 20000 || !(c.fps > 0.0f)) return fail("bin cut short");
        c.name = name;
        c.data.resize(static_cast<std::size_t>(c.frames) * nb * 12);
        f.read(reinterpret_cast<char*>(c.data.data()), static_cast<std::streamsize>(c.data.size() * sizeof(float)));
        if (!f) return fail("bin cut short");
        e.clips.push_back(std::move(c));
    }
    ParseRole(e, "idle", e.idle);
    ParseRole(e, "walk", e.walk);
    ParseRole(e, "run", e.run);
    ParseRole(e, "combat_idle", e.combatIdle);
    ParseRole(e, "alert", e.alert);
    ParseRole(e, "attack", e.attack);
    ParseRole(e, "hit", e.hit);
    ParseRole(e, "block", e.block);
    ParseRole(e, "die", e.die);
    ParseRole(e, "appear", e.appear);        // tunnelling out (the night Stalchildren)
    ParseRole(e, "disappear", e.disappear);  // burrowing back at dawn
    ParseRole(e, "shout", e.shout);          // its Skyrim shout going off (the ReDead's paralysing scream)
    for (const auto& [k, v] : e.roleSpec.items())
        if (k.starts_with("m_")) ParseRole(e, k.c_str(), e.moves[k.substr(2)]);
    if (e.idle.Empty()) return fail("no idle clip");
    e.loaded = true;
    spdlog::info("oot enemies: {} - {} clips, {} bones", e.key, e.clips.size(), nb);
    return true;
}

// ---- which enemy an actor is ----------------------------------------------------------------------------------
// whole-word part of the display name ("poe" must not match "poet")
bool NameHas(const std::string& name, const std::string& part) {
    for (std::size_t at = name.find(part); at != std::string::npos; at = name.find(part, at + 1)) {
        const bool l = at == 0 || !std::isalpha(static_cast<unsigned char>(name[at - 1]));
        const std::size_t end = at + part.size();
        const bool r = end >= name.size() || !std::isalpha(static_cast<unsigned char>(name[end]));
        if (l && r) return true;
    }
    return false;
}

void SkinModels(RE::TESObjectARMO* skin, std::vector<std::string>& out) {
    if (!skin) return;
    for (auto* aa : skin->armorAddons) {
        if (!aa) continue;
        for (auto& bm : aa->bipedModels) {
            const char* m = bm.GetModel();
            if (m && *m) out.push_back(Lower(m));
        }
    }
}

const Rule* Classify(RE::Actor* a) {
    auto* npc = a->GetActorBase();
    auto* race = a->GetRace();
    const std::string raceId = race && race->GetFormEditorID() ? Lower(race->GetFormEditorID()) : std::string();
    const char* dn = a->GetDisplayFullName();
    const std::string name = Lower(dn ? dn : "");
    std::vector<std::string> skins;
    bool skinsRead = false;
    for (const auto& r : g_rules) {
        if (!r.race.empty() && r.race != raceId) continue;
        if (!r.name.empty() && !NameHas(name, r.name)) continue;
        if (!r.skin.empty()) {
            if (!skinsRead) {
                skinsRead = true;
                if (npc && npc->skin) SkinModels(npc->skin, skins);
                if (skins.empty() && race) SkinModels(race->skin, skins);
            }
            bool hit = false;
            for (const auto& s : skins) hit = hit || s.find(r.skin) != std::string::npos;
            if (!hit) continue;
        }
        return &r;
    }
    return nullptr;
}

struct ClassCache {
    const RE::TESNPC* base = nullptr;
    const Rule* rule = nullptr;
};
std::unordered_map<RE::FormID, ClassCache> g_class;

// ---- the undead flag (user, 2026-11-29: "also make sure the correct enemy types have the undead flag") ----------
// Relics of Hyrule gives ActorTypeUndead to its Stalfos / Stalchild / ReDead / Gibdo races and some Poes, but not to
// its Bubbles (BubbleRace) or most Poes (a vanilla race, InvisibleRaceGhostlyRoH, one Master Poe). At data load every
// NPC record a rule of an "undead": true enemy matches (race, skin and its own name: leveled actors copy these) gets
// Skyrim.esm's ActorTypeUndead (00013796), so Turn Undead, the Sun's Song, the Master Sword's bonus and Skyrim's undead
// perks see them. Records that already have it (or whose race has it) are left alone; nothing is taken away.
// Independent of OoTEnemies (the look); INI OoTEnemyUndead=0 turns it off.
void ApplyUndead() {
    if (!C().undead || !LoadConfig()) return;
    auto* kw = RE::TESForm::LookupByID<RE::BGSKeyword>(0x00013796);
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!kw || !dh) return;
    int added = 0;
    for (auto* npc : dh->GetFormArray<RE::TESNPC>()) {
        if (!npc || npc->HasKeyword(kw)) continue;
        auto* race = npc->GetRace();
        if (race && race->HasKeyword(kw)) continue;
        const std::string raceId = race && race->GetFormEditorID() ? Lower(race->GetFormEditorID()) : std::string();
        const char* fn = npc->GetFullName();
        const std::string name = Lower(fn ? fn : "");
        std::vector<std::string> skins;
        SkinModels(npc->skin, skins);
        if (skins.empty() && race) SkinModels(race->skin, skins);
        for (const auto& r : g_rules) {
            if (!r.race.empty() && r.race != raceId) continue;
            if (!r.name.empty() && !NameHas(name, r.name)) continue;
            if (!r.skin.empty()) {
                bool hit = false;
                for (const auto& sk : skins) hit = hit || sk.find(r.skin) != std::string::npos;
                if (!hit) continue;
            }
            if (g_enemies[r.enemy].undead && npc->AddKeyword(kw)) {
                ++added;
                spdlog::info("oot enemies: {:08X} '{}' marked undead ({})", npc->GetFormID(), fn ? fn : "", r.enemy);
            }
            break;
        }
    }
    spdlog::info("oot enemies: undead flag added to {} NPC records", added);
}

// ---- one enemy on one actor -------------------------------------------------------------------------------------
struct Src {
    int clip = -1;
    float t = 0.0f, rate = 1.0f;
    bool loop = true;
    bool Valid() const { return clip >= 0; }
};

struct Inst {
    RE::FormID formId = 0;
    Enemy* e = nullptr;
    const Rule* rule = nullptr;
    RE::NiPointer<RE::NiNode> root, host;
    RE::NiNode* model = nullptr;
    RE::NiAVObject* anchor = nullptr;
    RE::NiAVObject* npcRoot = nullptr;  // the skeleton root Creature Motion tilts onto walls and ceilings
    RE::NiPointer<RE::BSTempEffect> fxArt, fxShader;  // its element's effects (fire / ice / thunder / toxic)
    bool fxOn = false;
    float pile = 0.0f;                      // 0..1: collapsing into a heap of bones
    bool metDead = false, puffed = false;   // met already dead (set dressing: no puff) / gone in smoke
    float bobT = 0.0f, hoverNow = -1.0f;
    struct Light {
        RE::NiPointer<RE::NiPointLight> light;  // under its joint
        RE::ShadowSceneNode* scene = nullptr;    // the scene it is registered with (null = not)
        float check = 0.0f;                      // re-check of the registration
    };
    std::vector<Light> lights;                   // one per Enemy::lights
    float eyeOn = 0.0f;                          // 0..1 brightness, eased
    bool eyeLogged = false, lightsFailed = false;
    std::vector<std::pair<RE::NiAVObject*, RE::NiMatrix3>> hangs;  // hanging joints and their rest turn
    RE::NiNode* flare = nullptr;                 // the scream's eye flare (OoTFlare), hidden until it screams
    RE::NiNode* flame = nullptr;                 // a Bubble's flames (OoTFlame), turned to the camera, flickering
    bool flameOut = false;                       // put out (oot_behave.inl: Link's shield, a tool)
    float flareT = -1.0f, flareLen = 2.9f;       // seconds into it (-1 = off), how long it lasts
    Light flareLight;
    Light fireLight;  // a burning enemy's own light (Fire Keese, Bubbles' flames): FireLightFrame
    float fireOn = 0.0f, fireT = 0.0f;
    RE::NiNode* haze = nullptr;  // a ghost's haze (OoTHaze in the NIF), turned to the camera
    std::vector<RE::NiPointer<RE::BSTempEffect>> carried;  // the actor's own effect shaders, again over the model
    std::unordered_set<const RE::TESEffectShader*> carriedFrom;
    std::vector<RE::NiAVObject*> pileOrder;  // its joints, parents first
    std::vector<RE::NiTransform> pileTarget; // where each lies in the heap (model space)
    std::vector<RE::NiNode*> nodes;
    std::vector<RE::NiTransform> bind;
    std::vector<RE::NiPointer<RE::NiAVObject>> hidden;
    Src cur, prev;
    float fade = 1.0f, fadeTime = 0.25f;
    enum class Mode { kLoco, kAction, kDie, kDead, kIntro, kOutro } mode = Mode::kLoco;
    Seq seq;
    std::size_t seqI = 0;
    float actionRate = 1.0f;
    float speed = 0.0f, health = -1.0f, deadFor = 0.0f, topple = 0.0f;
    RE::NiPoint3 lastPos;
    bool posValid = false, attacking = false, combat = false, failed = false, vanished = false, shouting = false;
    float voiceRecovery = 0.0f;
    bool lock = false;  // an OoT behaviour plays its own moves (oot_behave.inl): Skyrim's attacks / walk wait
    RE::NiPoint3 extra{};  // a model offset an OoT behaviour adds (units, the actor's frame: the Keese's flutter)
    std::uint32_t seenTick = 0;
};
RE::TESForm* FormOf(const std::string& spec, std::uint16_t* level, int* copies);
std::unordered_map<RE::FormID, Inst> g_inst;
std::unordered_set<RE::FormID> g_wantIntro, g_wantOutro;  // the night spawner's: tunnel out / burrow back
constexpr float kTunnelRate = 1.25f;                        // Appear / Disappear a little faster than OoT's
std::uint32_t g_tick = 0;
std::mt19937 g_rng{0x0E7E};

void Unhide(Inst& in) {
    for (auto& o : in.hidden)
        if (o) o->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
    in.hidden.clear();
}

void StopFx(Inst& in) {
    for (auto* e : {in.fxArt.get(), in.fxShader.get()})
        if (auto* r = e ? skyrim_cast<RE::ReferenceEffect*>(e) : nullptr) r->finished = true;
    in.fxArt.reset();
    in.fxShader.reset();
    for (auto& e : in.carried)
        if (auto* r = e ? skyrim_cast<RE::ReferenceEffect*>(e.get()) : nullptr) r->finished = true;
    in.carried.clear();
    in.carriedFrom.clear();
}

// the rule's element on the model: the art on its body joint (OoT model space), the shader over the actor's 3D
// (which holds the model). Applied once per attach while alive.
// What ApplyEffectShader / ApplyArtObject hand back is not always an effect (2026-11-30 crash, the boomerang hitting an
// enemy: "access violation writing 0x9" storing CarryFx's result - the engine returned 0x1 and NiPointer's ref count
// sits at +8). Anything that isn't a plausible pointer counts as none.
template <class T>
T* RealFx(T* p) {
    return reinterpret_cast<std::uintptr_t>(p) >= 0x10000 ? p : nullptr;
}

void StartFx(Inst& in, RE::Actor* a) {
    in.fxOn = true;
    if (in.rule->fx.empty() || !g_raw.contains("fx") || !g_raw["fx"].contains(in.rule->fx)) return;
    const auto& f = g_raw["fx"][in.rule->fx];
    RE::NiAVObject* node = in.model ? in.model->GetObjectByName(f.value("node", std::string("Skl_Root"))) : nullptr;
    if (!node) node = in.model;
    if (f.contains("art"))
        if (auto* art = FormOf(f["art"].get<std::string>(), nullptr, nullptr); art && art->As<RE::BGSArtObject>())
            in.fxArt.reset(RealFx(a->ApplyArtObject(art->As<RE::BGSArtObject>(), -1.0f, nullptr, false, false, node)));
    if (f.contains("shader"))
        if (auto* sh = FormOf(f["shader"].get<std::string>(), nullptr, nullptr); sh && sh->As<RE::TESEffectShader>())
            in.fxShader.reset(RealFx(a->ApplyEffectShader(sh->As<RE::TESEffectShader>(), -1.0f)));
    spdlog::info("oot enemies: {:08X} {} effects ({}{})", a->GetFormID(), in.rule->fx, in.fxArt ? "art" : "no art",
                 in.fxShader ? ", shader" : "");
}

// Glowing eyes as real lights (user, 2026-11-30: "stalchild eyes arent like a glowing light source like they should be,
// all glowing eyes should be a light source"). The glow map only makes the eyes bright; this hangs a small point light
// between them (SKSE\Plugins\OoTBridgeEnemyEyes_<key>.json: joint, offset, the glow's colour - export_enemy_nifs.py
// eye_light), registered with the world's ShadowSceneNode as a dynamic shadowless light, as Navi's is. The JSON's
// "eye_light" sets radius (units at size 1, grows with the enemy), strength, how many at once (the nearest first come)
// and how far out. The eyes go out as it dies, at once when it goes up in smoke.
struct EyeCfg {
    bool read = false;
    float radius = 110.0f, strength = 1.4f, range = 4500.0f;
    int max = 12;
};
EyeCfg g_eyeCfg;

const EyeCfg& EyeC() {
    if (!g_eyeCfg.read && g_cfgOk) {
        g_eyeCfg.read = true;
        if (g_raw.contains("eye_light")) {
            const auto& j = g_raw["eye_light"];
            g_eyeCfg.radius = j.value("radius", g_eyeCfg.radius);
            g_eyeCfg.strength = j.value("strength", g_eyeCfg.strength);
            g_eyeCfg.range = j.value("range", g_eyeCfg.range);
            g_eyeCfg.max = j.value("max", g_eyeCfg.max);
        }
    }
    return g_eyeCfg;
}

RE::ShadowSceneNode* EyeScene() { return RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]; }

void EyeOff(Inst& in) {
    for (auto& l : in.lights) {
        if (l.light && l.scene) l.scene->RemoveLight(l.light.get());
        l.scene = nullptr;
    }
}

bool EyeRegistered(RE::ShadowSceneNode* ssn, RE::NiLight* light) {
    auto& rd = ssn->GetRuntimeData();
    RE::BSSpinLockGuard lock(rd.lightQueueLock);
    for (auto& l : rd.activeLights)
        if (l && l->light.get() == light) return true;
    for (auto& l : rd.lightQueueAdd)
        if (l && l->light.get() == light) return true;
    return false;
}

// SKSE\Plugins\OoTBridgeEnemyEyes_<key>.json: the eyes' light (bone / offset / colour; no bone = no glowing eyes) and
// "extra" lights (bone, offset, colour, radius in metres, strength): the Poe's lantern
bool LoadEyes(Enemy& e) {
    if (e.eyeTried) return !e.lights.empty();
    e.eyeTried = true;
    std::ifstream f(std::format("Data\\SKSE\\Plugins\\OoTBridgeEnemyEyes_{}.json", e.key));
    auto read = [](const nlohmann::json& j, Enemy::LightSpec& l) {
        l.bone = j.at("bone").get<std::string>();
        for (int q = 0; q < 3; ++q) {
            l.off[q] = j.at("offset")[q].get<float>();
            l.col[q] = j.at("colour")[q].get<float>();
        }
        l.radius = j.value("radius", -1.0f);
        l.strength = j.value("strength", -1.0f);
    };
    try {
        if (f) {
            nlohmann::json j;
            f >> j;
            Enemy::LightSpec eye;
            read(j, eye);
            if (!eye.bone.empty()) e.lights.push_back(eye);
            if (j.contains("extra"))
                for (const auto& x : j["extra"]) {
                    Enemy::LightSpec l;
                    read(x, l);
                    l.eye = false;
                    if (!l.bone.empty()) e.lights.push_back(l);
                }
        }
    } catch (...) {
        e.lights.clear();
    }
    for (const auto& l : e.lights)
        spdlog::info("oot enemies: {} {} light on {} ({:.2f}, {:.2f}, {:.2f})", e.key, l.eye ? "eye" : "lantern", l.bone,
                     l.col[0], l.col[1], l.col[2]);
    return !e.lights.empty();
}

// want: this frame's brightness (0 = out)
void EyeFrame(Inst& in, float dt, float want, float size) {
    in.eyeOn += (want - in.eyeOn) * Ease(dt, want > in.eyeOn ? 0.3f : 0.15f);
    if (want <= 0.0f && in.eyeOn < 0.03f) {
        in.eyeOn = 0.0f;
        EyeOff(in);
        return;
    }
    if (!in.model || in.lightsFailed || !LoadEyes(*in.e)) return;
    auto* ssn = EyeScene();
    if (!ssn) return;
    const auto& specs = in.e->lights;
    if (in.lights.size() != specs.size()) {
        EyeOff(in);
        in.lights.assign(specs.size(), Inst::Light{});
    }
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const auto& sp = specs[i];
        auto& L = in.lights[i];
        if (!L.light) {
            auto* bone = in.model->GetObjectByName(sp.bone);
            auto* node = bone ? bone->AsNode() : nullptr;
            if (!node) {
                in.lightsFailed = true;
                spdlog::warn("oot enemies: {} has no joint {} for its light", in.e->key, sp.bone);
                return;
            }
            auto* l = RE::NiPointLight::Create();
            if (!l) return;
            l->name = sp.eye ? "OoTBridgeEnemyEyes" : "OoTBridgeEnemyLamp";
            l->local.translate = {sp.off[0] * kModelUnits, sp.off[1] * kModelUnits, sp.off[2] * kModelUnits};
            node->AttachChild(l, true);
            L.light.reset(l);
        }
        auto& light = *L.light;
        // the joint is scaled with the model: the light at world scale 1, so its radius is in Skyrim units
        const float ws = light.parent && light.parent->world.scale > 1e-4f ? light.parent->world.scale : 1.0f;
        light.local.scale = 1.0f / ws;
        auto& ld = light.GetLightRuntimeData();
        ld.ambient = {0.0f, 0.0f, 0.0f};
        ld.diffuse = {sp.col[0], sp.col[1], sp.col[2]};
        const float r = (sp.radius > 0.0f ? sp.radius * kModelUnits : EyeC().radius) * std::clamp(size, 0.3f, 3.0f);
        ld.radius = {r, r, r};
        light.SetLightAttenuation(r);
        ld.fade = (sp.strength > 0.0f ? sp.strength : EyeC().strength) * in.eyeOn;
        bridgelight::Finish(L.light.get());
        L.check -= dt;
        if (L.scene != ssn || (L.check <= 0.0f && !EyeRegistered(ssn, L.light.get()))) {
            if (L.scene && L.scene != ssn) L.scene->RemoveLight(L.light.get());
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
            auto* bs = ssn->AddLight(L.light.get(), p);
            L.scene = ssn;
            if (!in.eyeLogged) {
                spdlog::info("oot enemies: {:08X} {} {} lit (radius {:.0f}){}", in.formId, in.e->key,
                             sp.eye ? "eyes" : "lantern", r, bs ? "" : " - the scene returned no light");
                if (i + 1 == specs.size()) in.eyeLogged = true;
            }
        }
        if (L.check <= 0.0f) L.check = 1.0f;
    }
}

// The scream's eye flare (user, 2026-11-30: "make sure to add lighting effects to the attack so it looks close to oot";
// the remake lights a ReDead's eyes for its scream - Enm_ReDead_Attack_EyeLights with a point light and
// Enm_ReDead_Attack_EyeLensFlare, a streak from each eye): OoTFlare shown for the Shout clip, turned to the camera,
// flashing up in 0.12 s, flickering, fading over the clip's last 0.7 s; a point light there in the flare's colour
// (JSON "flare": colour, radius in metres, strength) lights the one it screams at and the room.
void FaceCamera(RE::NiNode* node) {
    auto* cam = RE::PlayerCamera::GetSingleton();
    if (!node || !node->parent || !cam || !cam->cameraRoot) return;
    RE::NiPoint3 z = cam->cameraRoot->world.translate - node->world.translate;
    if (z.Length() < 1.0f) return;
    z.Unitize();
    RE::NiPoint3 x = RE::NiPoint3{0.0f, 0.0f, 1.0f}.Cross(z);
    if (x.Length() < 1e-3f) x = {1.0f, 0.0f, 0.0f};
    x.Unitize();
    const RE::NiPoint3 y = z.Cross(x);
    RE::NiMatrix3 bw;
    for (int q = 0; q < 3; ++q) {
        bw.entry[q][0] = (&x.x)[q];
        bw.entry[q][1] = (&y.x)[q];
        bw.entry[q][2] = (&z.x)[q];
    }
    node->local.rotate = node->parent->world.rotate.Transpose() * bw;
}

// A Bubble's fire aura (user, 2026-11-30: "make sure the bubbles have their fire effect too", then "the flames should
// completely cover the bubble" with the remake's Red Bubble as reference): OoTFlame turned to the camera (kept
// upright); each sprite Puff0..5 plays the remake's looping flame (Fire_DekuStick_Loop_01_Fia, 12 frames, its child
// quads Puff<i>_<f>) at 20 frames/s from its own phase, one frame shown at a time, breathing a little; all gone while
// put out or dead.
void FlameFrame(Inst& in, RE::Actor* a, float dt) {
    if (!in.flame) return;
    const bool out = in.flameOut || a->IsDead() || in.puffed || in.vanished;
    if (out) {
        in.flame->GetFlags().set(RE::NiAVObject::Flag::kHidden);
        return;
    }
    in.flame->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
    static float t = 0.0f;
    t += dt;
    const float ph = static_cast<float>(in.formId & 0xFF) * 0.37f;
    constexpr float kFps = 20.0f;
    int i = 0;
    for (auto& ch : in.flame->GetChildren()) {
        auto* n = ch ? ch->AsNode() : nullptr;
        if (!n || std::string_view(n->name.c_str()).rfind("Puff", 0) != 0) continue;
        auto& frames = n->GetChildren();
        const int count = static_cast<int>(frames.size());
        if (count > 0) {
            const int cur = static_cast<int>(std::floor(t * kFps + ph * 7.0f + static_cast<float>(i) * 2.1f)) % count;
            for (int f = 0; f < count; ++f)
                if (auto& fr = frames[f]) {
                    if (f == cur) fr->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
                    else fr->GetFlags().set(RE::NiAVObject::Flag::kHidden);
                }
        }
        n->local.scale = 1.0f + 0.06f * std::sin(t * (3.0f + 0.7f * static_cast<float>(i)) + ph + static_cast<float>(i));
        ++i;
    }
    FaceCamera(in.flame);
}

void FlareFrame(Inst& in, RE::Actor* a, float dt, float size) {
    if (!in.flare) return;
    auto off = [&]() {
        in.flareT = -1.0f;
        in.flare->GetFlags().set(RE::NiAVObject::Flag::kHidden);
        if (in.flareLight.light && in.flareLight.scene) in.flareLight.scene->RemoveLight(in.flareLight.light.get());
        in.flareLight.scene = nullptr;
    };
    if (in.flareT < 0.0f) return;
    if (a->IsDead() || in.puffed) {
        off();
        return;
    }
    in.flareT += dt;
    const float t = in.flareT, len = in.flareLen;
    if (t >= len) {
        off();
        return;
    }
    float env = t < 0.12f ? t / 0.12f : (t > len - 0.7f ? (len - t) / 0.7f : 1.0f);
    env = std::clamp(env, 0.0f, 1.0f);
    const float flicker = 0.88f + 0.12f * std::sin(t * 37.0f) * std::sin(t * 23.0f + 1.3f);
    in.flare->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
    in.flare->local.scale = (0.35f + 0.65f * env) * flicker;
    FaceCamera(in.flare);
    // its light, at the flare
    auto* ssn = EyeScene();
    if (!ssn) return;
    auto& L = in.flareLight;
    if (!L.light) {
        auto* l = RE::NiPointLight::Create();
        if (!l) return;
        l->name = "OoTBridgeEnemyFlare";
        in.flare->AttachChild(l, true);
        L.light.reset(l);
    }
    auto& light = *L.light;
    const float ws = light.parent && light.parent->world.scale > 1e-4f ? light.parent->world.scale : 1.0f;
    light.local.scale = 1.0f / ws;
    auto& ld = light.GetLightRuntimeData();
    ld.ambient = {0.0f, 0.0f, 0.0f};
    ld.diffuse = {in.e->flareCol[0], in.e->flareCol[1], in.e->flareCol[2]};
    const float r = in.e->flareRadius * kModelUnits * std::clamp(size, 0.5f, 2.0f) * (0.6f + 0.4f * env);
    ld.radius = {r, r, r};
    light.SetLightAttenuation(r);
    ld.fade = in.e->flareStrength * env * flicker;
    bridgelight::Finish(L.light.get());
    if (L.scene != ssn) {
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
        ssn->AddLight(L.light.get(), p);
        L.scene = ssn;
    }
}

// A burning enemy lights what is round it (user, 2026-12-01, with True Light's darker interiors: "do both" - Poe
// lanterns already shine, EnemyEyes extra lights): a Fire Keese (rule fx "fire") and a Bubble with its flames
// (OoTFlame) carry a flickering point light in the fire's colour - orange, or the blue / green Bubble's own - eased
// in and out, out when it dies, is put out (flameOut) or goes up in smoke. Radius 2.5 m at its normal size, the same
// dynamic shadowless light as the eyes; INI [Enemies] OoTEnemyFireLight.
void FireLightOff(Inst& in) {
    if (in.fireLight.light && in.fireLight.scene) in.fireLight.scene->RemoveLight(in.fireLight.light.get());
    in.fireLight.scene = nullptr;
}

void FireLightFrame(Inst& in, RE::Actor* a, float dt, float size, bool inRange) {
    const bool keeseFire = in.rule && in.rule->fx == "fire";
    const bool flames = in.flame && !in.flameOut;
    const bool want = C().fireLight && inRange && (keeseFire || flames) && !a->IsDead() && !in.puffed && !in.vanished;
    in.fireOn += ((want ? 1.0f : 0.0f) - in.fireOn) * Ease(dt, want ? 0.25f : 0.12f);
    if (!want && in.fireOn < 0.03f) {
        in.fireOn = 0.0f;
        FireLightOff(in);
        return;
    }
    auto* host = in.flame ? in.flame : in.model;
    auto* ssn = EyeScene();
    if (!host || !ssn) return;
    auto& L = in.fireLight;
    if (!L.light) {
        auto* l = RE::NiPointLight::Create();
        if (!l) return;
        l->name = "OoTBridgeEnemyFire";
        host->AttachChild(l, true);
        L.light.reset(l);
        spdlog::info("oot enemies: {:08X} {}{} gives off firelight", in.formId, in.e->key,
                     in.rule && !in.rule->variant.empty() ? " " + in.rule->variant : std::string());
    }
    in.fireT += dt;
    const float t = in.fireT + static_cast<float>(in.formId & 0xFF) * 0.13f;
    const float flicker = 0.82f + 0.1f * std::sin(t * 17.0f) + 0.08f * std::sin(t * 41.0f + 0.7f);
    RE::NiColor col{1.0f, 0.5f, 0.18f};  // fire orange (Fire Keese, red Bubble)
    if (!keeseFire && in.rule) {
        if (in.rule->variant == "blue") col = {0.35f, 0.55f, 1.0f};
        else if (in.rule->variant == "green") col = {0.45f, 1.0f, 0.35f};
    }
    auto& light = *L.light;
    const float ws = light.parent && light.parent->world.scale > 1e-4f ? light.parent->world.scale : 1.0f;
    light.local.scale = 1.0f / ws;
    auto& ld = light.GetLightRuntimeData();
    ld.ambient = {0.0f, 0.0f, 0.0f};
    ld.diffuse = col;
    const float r = 2.5f * kModelUnits * std::clamp(size, 0.5f, 2.0f) * (0.9f + 0.1f * flicker);
    ld.radius = {r, r, r};
    light.SetLightAttenuation(r);
    ld.fade = 1.3f * in.fireOn * flicker;
    bridgelight::Finish(L.light.get());
    if (L.scene != ssn) {
        if (L.scene) L.scene->RemoveLight(L.light.get());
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
        ssn->AddLight(L.light.get(), p);
        L.scene = ssn;
    }
}

void Detach(Inst& in) {
    EyeOff(in);
    FireLightOff(in);
    in.fireOn = 0.0f;
    if (in.flareLight.light && in.flareLight.scene) in.flareLight.scene->RemoveLight(in.flareLight.light.get());
    in.flareLight.scene = nullptr;
    StopFx(in);
    in.fxOn = false;
    Unhide(in);
    if (in.root && in.host) in.host->DetachChild(in.root.get());
    in.host.reset();
    in.anchor = nullptr;
    in.posValid = false;
}

// The actor's own visual effects on the OoT model (user, 2026-11-30: "the enemies dont have their visual effects
// applied, like the poe should have a purple glow and be somewhat transparent"). Effect shaders (invisibility shimmer,
// ghost / wisp glows, elemental glows, Relics of Hyrule's FX abilities) are drawn over the geometry they found when they
// started - the Skyrim body we hide - so each one running on the actor is applied once more after the model is attached,
// for what is left of its time; they end with the actor's. Effect art (particle auras, cloaks) is left visible; art
// skinned to the hidden body (Skyrim's invisibility body shimmer: a human silhouette next to an OoT Poe) stays hidden.
struct ActorFx {
    std::vector<RE::ShaderReferenceEffect*> shaders;
    std::vector<RE::NiAVObject*> art;
};
std::unordered_map<RE::FormID, ActorFx> g_actorFx;

void GatherFx() {
    g_actorFx.clear();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return;
    lists->ForEachMagicTempEffect([](RE::BSTempEffect* e) {
        auto* ref = e ? skyrim_cast<RE::ReferenceEffect*>(e) : nullptr;
        if (!ref || ref->finished) return RE::BSContainer::ForEachResult::kContinue;
        auto t = ref->target.get();
        if (!t) return RE::BSContainer::ForEachResult::kContinue;
        auto& fx = g_actorFx[t->GetFormID()];
        if (auto* sh = skyrim_cast<RE::ShaderReferenceEffect*>(ref))
            fx.shaders.push_back(sh);
        else if (auto* mo = skyrim_cast<RE::ModelReferenceEffect*>(ref); mo && mo->artObject3D)
            fx.art.push_back(mo->artObject3D.get());
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

void CarryFx(Inst& in, RE::Actor* a) {
    const auto it = g_actorFx.find(a->GetFormID());
    if (it == g_actorFx.end() || a->IsDead()) return;
    auto* ours = in.fxShader ? skyrim_cast<RE::ShaderReferenceEffect*>(in.fxShader.get()) : nullptr;
    if (ours && ours->effectData) in.carriedFrom.insert(ours->effectData);
    for (auto* sh : it->second.shaders) {
        if (!sh->effectData || in.carriedFrom.contains(sh->effectData)) continue;
        in.carriedFrom.insert(sh->effectData);
        const float left = sh->lifetime > 0.0f ? std::max(0.5f, sh->lifetime - sh->age) : -1.0f;
        if (auto* e = RealFx(a->ApplyEffectShader(sh->effectData, left))) in.carried.emplace_back(e);
        spdlog::info("oot enemies: {:08X} effect shader {:08X} carried onto the model ({})", a->GetFormID(),
                     sh->effectData->GetFormID(), left < 0.0f ? "lasting" : std::format("{:.1f} s", left));
    }
}

bool IsSkinned(RE::NiAVObject* o) {
    auto* g = o ? o->AsGeometry() : nullptr;
    return g && g->GetGeometryRuntimeData().skinInstance;
}

void HideActor(Inst& in, RE::NiAVObject* o, int depth, bool inArt = false) {
    if (!o || depth > 64 || o == in.root.get()) return;
    if (!inArt) {  // effect art on the actor: its own particles / meshes stay, only body-skinned art is hidden
        const auto it = g_actorFx.find(in.formId);
        if (it != g_actorFx.end() && std::find(it->second.art.begin(), it->second.art.end(), o) != it->second.art.end())
            inArt = true;
    }
    if (o->AsGeometry()) {
        if (inArt && !IsSkinned(o)) return;
        if (!o->GetFlags().any(RE::NiAVObject::Flag::kHidden)) {
            o->GetFlags().set(RE::NiAVObject::Flag::kHidden);
            in.hidden.emplace_back(o);
        }
        return;
    }
    if (auto* n = o->AsNode())
        for (auto& ch : n->GetChildren()) HideActor(in, ch.get(), depth + 1, inArt);
}

bool Build(Inst& in) {
    const std::string nif = in.rule->variant.empty() ? std::format("oot\\enemies\\{}.nif", in.e->key)
                                                     : std::format("oot\\enemies\\{}_{}.nif", in.e->key, in.rule->variant);
    auto* model = LoadModelCopy(nif.c_str());
    if (!model) {
        in.failed = true;
        spdlog::warn("oot enemies: meshes\\{} not found", nif);
        return false;
    }
    auto* root = RE::NiNode::Create(1);
    root->name = "OoTBridgeEnemy";
    root->AttachChild(model, true);
    in.root.reset(root);
    in.model = model;
    if (auto* h = model->GetObjectByName("OoTHaze")) in.haze = h->AsNode();
    if (auto* f = model->GetObjectByName("OoTFlame")) in.flame = f->AsNode();
    if (auto* f = model->GetObjectByName("OoTFlare")) {
        in.flare = f->AsNode();
        if (in.flare) in.flare->GetFlags().set(RE::NiAVObject::Flag::kHidden);
    }
    for (const auto& name : in.e->hang)
        if (auto* h = model->GetObjectByName(name)) in.hangs.emplace_back(h, h->local.rotate);
    const auto& bones = in.e->bones;
    in.nodes.assign(bones.size(), nullptr);
    in.bind.assign(bones.size(), RE::NiTransform{});
    for (std::size_t i = 0; i < bones.size(); ++i) {
        auto* o = model->GetObjectByName(bones[i]);
        in.nodes[i] = o ? o->AsNode() : nullptr;
        if (in.nodes[i]) in.bind[i] = in.nodes[i]->local;
    }
    std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
        if (!o) return;
        o->collisionObject.reset();
        if (auto* n = o->AsNode())
            for (auto& ch : n->GetChildren()) walk(ch.get());
    };
    walk(model);
    return true;
}

void Switch(Inst& in, const Src& s, float fadeTime) {
    in.prev = in.cur;
    in.cur = s;
    in.fade = in.prev.Valid() ? 0.0f : 1.0f;
    in.fadeTime = std::max(fadeTime, 0.01f);
}

void PlayLoop(Inst& in, const Role& r, float rate) {
    if (r.Empty()) return;
    const int c = r.alts.front().front();
    if (in.cur.clip == c && in.cur.loop) {
        in.cur.rate = rate;
        return;
    }
    Src s;
    s.clip = c;
    s.rate = rate;
    s.loop = true;
    Switch(in, s, 0.25f);
}

bool StartAction(Inst& in, const Role& r, Inst::Mode mode, float rate, float fadeTime = 0.12f) {
    if (r.Empty()) return false;
    in.seq = r.alts[std::uniform_int_distribution<std::size_t>(0, r.alts.size() - 1)(g_rng)];
    in.seqI = 0;
    in.mode = mode;
    in.actionRate = rate;
    Src s;
    s.clip = in.seq.front();
    s.rate = rate;
    s.loop = false;
    Switch(in, s, fadeTime);
    return true;
}

// a dead actor met already dead: straight to the end of its death
void SkipToDead(Inst& in) {
    in.metDead = true;
    in.mode = Inst::Mode::kDead;
    in.pile = in.e->pile ? 1.0f : 0.0f;
    in.topple = in.e->topple ? 1.0f : 0.0f;
    in.deadFor = 100.0f;
    if (in.e->die.Empty()) return;
    in.seq = in.e->die.alts.front();
    in.seqI = in.seq.size() - 1;
    Src s;
    s.clip = in.seq.back();
    s.loop = false;
    s.t = in.e->clips[s.clip].Duration();
    in.cur = s;
    in.prev = Src{};
    in.fade = 1.0f;
}

void Advance(const Enemy& e, Src& s, float dt) {
    if (!s.Valid()) return;
    s.t += dt * s.rate;
    const float d = e.clips[s.clip].Duration();
    if (s.loop && d > 0.0f) s.t = std::fmod(s.t, d);
}

bool SrcDone(const Enemy& e, const Src& s) { return !s.Valid() || (!s.loop && s.t >= e.clips[s.clip].Duration()); }

void Sample(const Enemy& e, const Src& s, std::size_t bone, float out[12]) {
    const auto& c = e.clips[s.clip];
    const std::size_t nb = e.bones.size();
    const float last = static_cast<float>(c.frames - 1);
    float ft = std::max(0.0f, s.t * c.fps);
    ft = s.loop && last > 0.0f ? std::fmod(ft, last) : std::min(ft, last);
    const auto i0 = static_cast<std::uint32_t>(ft);
    const auto i1 = std::min(i0 + 1, c.frames - 1);
    const float a = ft - static_cast<float>(i0);
    const float* p0 = &c.data[(static_cast<std::size_t>(i0) * nb + bone) * 12];
    const float* p1 = &c.data[(static_cast<std::size_t>(i1) * nb + bone) * 12];
    for (int k = 0; k < 12; ++k) out[k] = p0[k] + (p1[k] - p0[k]) * a;
}

void Pose(Inst& in) {
    const Enemy& e = *in.e;
    if (!in.cur.Valid()) return;
    const float w = in.fade < 1.0f ? in.fade * in.fade * (3.0f - 2.0f * in.fade) : 1.0f;
    for (std::size_t b = 0; b < in.nodes.size(); ++b) {
        auto* node = in.nodes[b];
        if (!node) continue;
        float m[12], p[12];
        Sample(e, in.cur, b, m);
        if (w < 1.0f && in.prev.Valid()) {
            Sample(e, in.prev, b, p);
            if (!std::isnan(p[9]) && !std::isnan(m[9]))
                for (int k = 0; k < 12; ++k) m[k] = p[k] + (m[k] - p[k]) * w;
        }
        if (std::isnan(m[9])) {
            node->local = in.bind[b];
            continue;
        }
        OrthonormalizeColumns(m);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) node->local.rotate.entry[r][c] = m[r * 3 + c];
        node->local.translate = {m[9] * kModelUnits, m[10] * kModelUnits, m[11] * kModelUnits};
    }
}


// A Stalchild / Stalfos falls apart into a heap of bones when it dies (user, 2026-11-29: "stalchildren spawn but when
// defeated the model just lays there can you make the dead model for them a pile of bones"). Their meshes are rigid
// bone pieces, each skinned to one joint, so every joint can be moved on its own without stretching anything: after the
// death clip each joint drops from its last pose into a spot of a heap round the feet (a fixed scatter per actor,
// bones lying flat, the skull on top), over 0.45 s.
void PilePose(Inst& in, RE::FormID seed) {
    if (!in.model || in.pile <= 0.0f) return;
    std::unordered_set<RE::NiAVObject*> animated(in.nodes.begin(), in.nodes.end());
    if (in.pileOrder.empty()) {
        std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
            auto* n = o ? o->AsNode() : nullptr;
            if (!n) return;
            if (animated.contains(o)) in.pileOrder.push_back(o);
            for (auto& ch : n->GetChildren()) walk(ch.get());
        };
        walk(in.model);
        auto& e = *in.e;
        if (!e.pileAxesTried) {  // SKSE\Plugins\OoTBridgeEnemyAxes_<key>.json (export_enemy_nifs.py pile_axes)
            e.pileAxesTried = true;
            std::ifstream f(std::format("Data\\SKSE\\Plugins\\OoTBridgeEnemyAxes_{}.json", e.key));
            try {
                if (f) {
                    nlohmann::json j;
                    f >> j;
                    for (auto& [k, v] : j.items()) {
                        std::array<float, 7> a{};
                        for (int q = 0; q < 7; ++q) a[q] = v[q].get<float>();
                        std::string kl = k;
                        for (auto& ch : kl) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        e.pileAxes[kl] = a;
                    }
                }
            } catch (...) {
            }
            spdlog::info("oot enemies: {} bone pile, {} piece axes", e.key, e.pileAxes.size());
        }
        std::mt19937 rng(seed * 2654435761u + 17u);
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        const float R = 0.38f * kModelUnits;  // heap radius (model units)
        using M3 = std::array<std::array<float, 3>, 3>;
        auto mul = [](const M3& A, const M3& B) {
            M3 C{};
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b)
                    for (int k = 0; k < 3; ++k) C[a][b] += A[a][k] * B[k][b];
            return C;
        };
        in.pileTarget.clear();
        for (std::size_t i = 0; i < in.pileOrder.size(); ++i) {
            std::string nm = in.pileOrder[i]->name.c_str();
            for (auto& ch : nm) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const bool skull = nm == "head" || nm.find("skull") != std::string::npos;
            const float ang = u(rng) * 2.0f * ootmap::kPi, r = skull ? 0.05f * R : std::sqrt(u(rng)) * R;
            const float yaw = u(rng) * 2.0f * ootmap::kPi, roll = u(rng) * 2.0f * ootmap::kPi;
            const float cy = std::cos(yaw), sy = std::sin(yaw), cr = std::cos(roll), sr = std::sin(roll);
            const M3 Ry{{{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}}};
            const M3 Rx{{{1, 0, 0}, {0, cr, -sr}, {0, sr, cr}}};
            // the piece's long axis laid flat (onto OoT x, then turned about it and about up); the skull upright
            M3 align{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
            float cx = 0.0f, cyc = 0.0f, cz = 0.0f, half = 0.0f;
            if (const auto it = e.pileAxes.find(nm); it != e.pileAxes.end()) {
                const auto& A = it->second;
                cx = A[3] * kModelUnits;
                cyc = A[4] * kModelUnits;
                cz = A[5] * kModelUnits;
                half = A[6] * kModelUnits;
                // rotation taking the axis a onto x: about a x x by the angle between them (Rodrigues)
                const float ax = A[0], ay = A[1], az = A[2];
                RE::NiPoint3 k{0.0f, az, -ay};  // a x (1, 0, 0)
                const float sn = std::sqrt(k.y * k.y + k.z * k.z), c = std::clamp(ax, -1.0f, 1.0f);
                if (sn > 1e-5f) {
                    k = k / sn;
                    const float c1 = 1.0f - c;
                    align = {{{c + k.x * k.x * c1, k.x * k.y * c1 - k.z * sn, k.x * k.z * c1 + k.y * sn},
                              {k.y * k.x * c1 + k.z * sn, c + k.y * k.y * c1, k.y * k.z * c1 - k.x * sn},
                              {k.z * k.x * c1 - k.y * sn, k.z * k.y * c1 + k.x * sn, c + k.z * k.z * c1}}};
                } else if (c < 0.0f) {
                    align = {{{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}}};
                }
            }
            const M3 Rm = skull ? Ry : mul(Ry, mul(Rx, align));
            // the piece's centre on its spot: low at the rim, a little higher mid-heap, the skull on top
            const float lift = skull ? 0.13f * kModelUnits
                                     : (0.025f + 0.07f * u(rng) * (1.0f - r / R)) * kModelUnits;
            const float dist = std::max(0.0f, r - 0.5f * half);  // long pieces kept inside the heap
            const RE::NiPoint3 spot{std::sin(ang) * dist, lift, std::cos(ang) * dist};
            RE::NiTransform t;
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b) t.rotate.entry[a][b] = Rm[a][b];
            const RE::NiPoint3 rc{Rm[0][0] * cx + Rm[0][1] * cyc + Rm[0][2] * cz, Rm[1][0] * cx + Rm[1][1] * cyc + Rm[1][2] * cz,
                                  Rm[2][0] * cx + Rm[2][1] * cyc + Rm[2][2] * cz};
            t.translate = spot - rc;
            t.scale = 1.0f;
            in.pileTarget.push_back(t);
        }
    }
    // this frame's pose (Pose() has set the locals) in model space, parents first
    std::unordered_map<RE::NiAVObject*, RE::NiTransform> cur, fin;
    auto parentOf = [&](RE::NiAVObject* o, const auto& map) -> RE::NiTransform {
        RE::NiTransform acc;  // identity
        std::vector<RE::NiAVObject*> chain;
        for (auto* p = o->parent; p && p != in.model; p = p->parent) {
            if (const auto it = map.find(p); it != map.end()) {
                acc = it->second;
                break;
            }
            chain.push_back(p);
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) acc = acc * (*it)->local;
        return acc;
    };
    for (auto* o : in.pileOrder) cur[o] = parentOf(o, cur) * o->local;
    const float w = in.pile * in.pile * (3.0f - 2.0f * in.pile);
    for (std::size_t i = 0; i < in.pileOrder.size(); ++i) {
        auto* o = in.pileOrder[i];
        const auto& a = cur[o];
        const auto& b = in.pileTarget[i];
        RE::NiTransform f;
        float m[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m[r * 3 + c] = a.rotate.entry[r][c] + (b.rotate.entry[r][c] - a.rotate.entry[r][c]) * w;
        OrthonormalizeColumns(m);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) f.rotate.entry[r][c] = m[r * 3 + c];
        f.translate = a.translate + (b.translate - a.translate) * w;
        f.scale = 1.0f;
        fin[o] = f;
        o->local = parentOf(o, fin).Invert() * f;
    }
}


void Remove(RE::Actor* a);  // the night spawner's: disable, then delete once the disable has gone through

// Defeated enemies vanish in a cloud of smoke a few seconds after they fall, as in OoT (user, 2026-11-29: "after all
// these new enemies are defeated the should disappear in a cloud of smoke like they do in oot after a few seconds"):
// "puff" in the JSON (after: seconds past the death clip / the bone pile; explosion: Skyrim's FXdustDropMedExplosion, a
// smoke-and-dust burst with no damage). The model goes, the corpse's playable items drop on the ground where it lay
// (nothing is lost with the body), then the actor is disabled - and deleted (Remove: only after the disable has gone
// through) when it was a spawned temporary one, never a placed (possibly quest) reference. Through SKSE's task queue.
// Bodies met already dead (set dressing) stay.
void Puff(Inst& in, RE::Actor* a) {
    in.puffed = true;
    if (in.root) in.root->SetAppCulled(true);
    RE::TESForm* expl = nullptr;
    if (g_raw.contains("puff") && g_raw["puff"].contains("explosion"))
        expl = FormOf(g_raw["puff"]["explosion"].get<std::string>(), nullptr, nullptr);
    const bool temp = (a->GetFormID() >> 24) == 0xFF;
    spdlog::info("oot enemies: {:08X} '{}' gone in a puff of smoke", a->GetFormID(),
                 a->GetDisplayFullName() ? a->GetDisplayFullName() : "");
    auto* tasks = SKSE::GetTaskInterface();
    if (!tasks) return;
    tasks->AddTask([h = a->GetHandle(), boom = expl ? expl->As<RE::TESBoundObject>() : nullptr]() {
        auto p = h.get();
        if (!p || p->IsDeleted() || p->IsDisabled()) return;
        if (boom) p->PlaceObjectAtMe(boom, false);
        const auto at = p->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 20.0f};
        auto inv = p->GetInventory([](RE::TESBoundObject& o) { return o.GetPlayable(); });
        for (auto& [obj, data] : inv)
            if (obj && data.first > 0) p->RemoveItem(obj, data.first, RE::ITEM_REMOVE_REASON::kDropping, nullptr, nullptr, &at);
    });
    if (temp) {
        Remove(a);  // queued after the drop
    } else {
        tasks->AddTask([h = a->GetHandle()]() {
            if (auto p = h.get(); p && !p->IsDeleted() && !p->IsDisabled()) p->Disable();
        });
    }
}

// what the actor does -> which clip
void Decide(Inst& in, RE::Actor* a, float dt, float size) {
    Enemy& e = *in.e;
    // dead: the death clip, held at its end
    if (a->IsDead()) {
        if (in.mode != Inst::Mode::kDie && in.mode != Inst::Mode::kDead) {
            in.deadFor = 0.0f;
            if (!StartAction(in, e.die, Inst::Mode::kDie, 1.0f, 0.1f)) in.mode = Inst::Mode::kDead;
        }
        in.deadFor += dt;
        return;
    }
    if (in.mode == Inst::Mode::kDie || in.mode == Inst::Mode::kDead) {  // brought back (resurrected / reanimated)
        in.mode = Inst::Mode::kLoco;
        in.topple = 0.0f;
        in.vanished = false;
        if (in.root) in.root->SetAppCulled(false);
        in.fxOn = false;  // its element comes back with it
        in.pile = 0.0f;
    }
    if (in.lock || in.mode == Inst::Mode::kIntro || in.mode == Inst::Mode::kOutro) {  // tunnelling / an OoT move
        in.health = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
        in.attacking = a->AsActorState()->GetAttackState() != RE::ATTACK_STATE_ENUM::kNone;
        in.combat = a->IsInCombat();
        return;
    }
    // hurt: hit (or block when blocking)
    const float hp = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    const bool hurt = in.health >= 0.0f && hp < in.health - 0.5f;
    in.health = hp;
    const bool hitPlaying = in.mode == Inst::Mode::kAction && !in.seq.empty() &&
                            (!e.hit.Empty() && std::find_if(e.hit.alts.begin(), e.hit.alts.end(),
                                                            [&](const Seq& s) { return s == in.seq; }) != e.hit.alts.end()) &&
                            in.cur.t < 0.5f * e.clips[in.cur.clip].Duration();
    if (hurt && !hitPlaying) {
        const bool blocking = a->IsBlocking() && !e.block.Empty();
        StartAction(in, blocking ? e.block : e.hit, Inst::Mode::kAction, 1.0f, 0.08f);
    }
    // attack started
    const bool attacking = a->AsActorState()->GetAttackState() != RE::ATTACK_STATE_ENUM::kNone;
    if (attacking && !in.attacking && !hurt) StartAction(in, e.attack, Inst::Mode::kAction, e.rate);
    in.attacking = attacking;
    // its shout going off (user, 2026-11-30: "does stuff like redeads have their custom glare attack?" - Relics of
    // Hyrule's ReDeads scream a paralysing / slowing shout, its Gibdos a disarming one; the remake's Shout clip now goes
    // with it, not with the start of a fight): the behaviour's IsShouting, or the voice recovery just set by a shout
    bool shoutNow = false;
    a->GetGraphVariableBool("IsShouting", shoutNow);
    float rec = 0.0f;
    if (auto* proc = a->GetActorRuntimeData().currentProcess; proc && proc->high) rec = proc->high->voiceRecoveryTime;
    const bool shoutStarted = (shoutNow && !in.shouting) || (rec > in.voiceRecovery + 2.0f && in.voiceRecovery < 1.0f);
    in.shouting = shoutNow;
    in.voiceRecovery = rec;
    const bool shoutPlaying = in.mode == Inst::Mode::kAction && !e.shout.Empty() && !in.seq.empty() &&
                              std::find(e.shout.alts.begin(), e.shout.alts.end(), in.seq) != e.shout.alts.end();
    if (shoutStarted && !hurt && !shoutPlaying && StartAction(in, e.shout, Inst::Mode::kAction, 1.0f, 0.1f)) {
        spdlog::info("oot enemies: {:08X} {} shouts", in.formId, e.key);
        if (in.flare) {  // its eyes blaze for the scream (the remake's Enm_ReDead_Attack_EyeLights / _EyeLensFlare)
            in.flareT = 0.0f;
            float len = 0.0f;
            for (int c : in.seq) len += e.clips[c].Duration();
            in.flareLen = std::clamp(len, 1.2f, 4.0f);
        }
    }
    // combat started
    const bool combat = a->IsInCombat();
    if (combat && !in.combat && in.mode == Inst::Mode::kLoco) StartAction(in, e.alert, Inst::Mode::kAction, 1.0f, 0.2f);
    in.combat = combat;

    if (in.mode != Inst::Mode::kLoco) return;
    // moving: idle / walk / run, timed to the clip's ground speed
    const float v = in.speed;  // units/s
    const Role* r = &e.idle;
    if (v > 20.0f) r = (v > 230.0f && !e.run.Empty()) ? &e.run : (!e.walk.Empty() ? &e.walk : &e.idle);
    else if (combat && !e.combatIdle.Empty()) r = &e.combatIdle;
    float rate = 1.0f;
    if (r != &e.idle && r != &e.combatIdle && !r->Empty()) {
        const auto& c = e.clips[r->alts.front().front()];
        const float clipUnits = c.speed * kModelUnits * size;  // the clip's own ground speed at this model's size
        rate = clipUnits > 1.0f ? std::clamp(v / clipUnits, 0.5f, 2.2f) : std::clamp(v / 150.0f, 0.7f, 1.6f);
    }
    PlayLoop(in, *r, rate);
}

void Step(Inst& in, float dt) {
    const Enemy& e = *in.e;
    Advance(e, in.cur, dt);
    if (in.fade < 1.0f) Advance(e, in.prev, dt);
    in.fade = std::min(1.0f, in.fade + dt / in.fadeTime);
    if ((in.mode == Inst::Mode::kAction || in.mode == Inst::Mode::kDie || in.mode == Inst::Mode::kIntro ||
         in.mode == Inst::Mode::kOutro) &&
        SrcDone(e, in.cur)) {
        if (in.seqI + 1 < in.seq.size()) {
            ++in.seqI;
            Src s;
            s.clip = in.seq[in.seqI];
            s.rate = in.actionRate;
            s.loop = false;
            Switch(in, s, 0.08f);
        } else if (in.mode == Inst::Mode::kDie) {
            in.mode = Inst::Mode::kDead;  // the last clip holds
        } else if (in.mode == Inst::Mode::kOutro) {
            if (!in.vanished && in.root) in.root->SetAppCulled(true);  // under the ground: gone until deleted
            in.vanished = true;
        } else {
            in.mode = Inst::Mode::kLoco;  // Decide picks the loop next frame, fading from the action's held last pose
        }
    }
    if (in.mode == Inst::Mode::kDead && e.topple) in.topple = std::min(1.0f, in.topple + dt / 0.6f);
    if (in.mode == Inst::Mode::kDead && e.pile) in.pile = std::min(1.0f, in.pile + dt / 0.45f);
}

void TrollTick(RE::PlayerCharacter* player);
void NightTick(RE::PlayerCharacter* player, float dt);
void PendingDeletes(float dt);

void Frame(RE::PlayerCharacter* player, float dt) {
    PendingDeletes(std::clamp(dt, 0.0f, 0.1f));
    if (player && LoadConfig()) {
        TrollTick(player);
        NightTick(player, std::clamp(dt, 0.0f, 0.1f));
    }
    if (!player || !C().on || !LoadConfig()) return;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return;
    ++g_tick;
    dt = std::clamp(dt, 0.0f, 0.1f);
    const auto pp = player->GetPosition();
    GatherFx();
    int active = 0, eyesLit = 0;
    // the high-process actors, plus every actor already wearing a model wherever the engine keeps it now: a corpse
    // leaves the high list soon after death, and dropping it there took the model off and showed Relics of Hyrule's
    // own skeleton lying there (2026-11-29 test: "when defeated the model just lays there")
    std::vector<RE::NiPointer<RE::Actor>> actors;
    std::unordered_set<RE::FormID> listed;
    for (auto& handle : lists->highActorHandles)
        if (auto ptr = handle.get(); ptr && listed.insert(ptr->GetFormID()).second) actors.push_back(ptr);
    for (const auto& [id, inst] : g_inst)
        if (!listed.contains(id))
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDeleted() && a->GetParentCell()) {
                listed.insert(id);
                actors.emplace_back(a);
            }
    std::sort(actors.begin(), actors.end(), [&](const auto& x, const auto& y) {  // nearest first (models, eye lights)
        return x->GetPosition().GetSquaredDistance(pp) < y->GetPosition().GetSquaredDistance(pp);
    });
    for (auto& ptr : actors) {
        auto* a = ptr.get();
        if (!a || a == player || a->IsDisabled() || !a->Is3DLoaded()) continue;
        if (a->GetPosition().GetDistance(pp) > C().range) continue;
        const auto id = a->GetFormID();
        auto& cc = g_class[id];
        if (cc.base != a->GetActorBase() || !cc.base) {
            cc.base = a->GetActorBase();
            cc.rule = Classify(a);
            if (cc.rule)
                spdlog::info("oot enemies: {:08X} '{}' -> {}{}{}", id, a->GetDisplayFullName() ? a->GetDisplayFullName() : "",
                             cc.rule->enemy, cc.rule->variant.empty() ? "" : " / ", cc.rule->variant);
        }
        if (!cc.rule) continue;
        auto& in = g_inst[id];
        if (in.rule != cc.rule) {  // new (or the base changed): start clean
            Detach(in);
            in = Inst{};
            in.rule = cc.rule;
            in.formId = id;
            in.e = &g_enemies[cc.rule->enemy];
        }
        in.seenTick = g_tick;
        if (in.failed || !LoadClips(*in.e) || active >= C().maxActive) continue;
        if (!in.root && !Build(in)) continue;
        ++active;
        auto* obj = a->Get3D(false);
        auto* host = obj ? obj->AsNode() : nullptr;
        if (!host) continue;
        if (in.host.get() != host) {
            Detach(in);
            host->AttachChild(in.root.get(), true);
            in.host.reset(host);
            in.anchor = in.e->anchor.empty() ? nullptr : host->GetObjectByName(in.e->anchor);
            in.npcRoot = host->GetObjectByName("NPC Root [Root]");
            if (a->IsDead()) SkipToDead(in);
        }
        HideActor(in, host, 0);
        if (const auto w = g_wantIntro.find(id); w != g_wantIntro.end()) {
            g_wantIntro.erase(w);
            if (!a->IsDead() && StartAction(in, in.e->appear, Inst::Mode::kIntro, kTunnelRate, 0.01f))
                spdlog::info("oot enemies: {:08X} tunnels out of the ground", id);
        }
        if (!a->IsDead() && !in.fxOn) StartFx(in, a);
        CarryFx(in, a);
        if (a->IsDead() && (in.fxArt || in.fxShader)) StopFx(in);  // the flames go out with it
        if (const auto w = g_wantOutro.find(id); w != g_wantOutro.end()) {
            g_wantOutro.erase(w);
            if (!a->IsDead()) StartAction(in, in.e->disappear, Inst::Mode::kOutro, kTunnelRate, 0.15f);
        }

        // how it really moves
        const auto pos = a->GetPosition();
        if (in.posValid && dt > 1e-4f) {
            float v = std::hypot(pos.x - in.lastPos.x, pos.y - in.lastPos.y) / dt;
            if (v > 3000.0f) v = 0.0f;
            in.speed += (v - in.speed) * Ease(dt, 0.15f);
        }
        in.lastPos = pos;
        in.posValid = true;

        const float hs = host->world.scale > 1e-4f ? host->world.scale : 1.0f;
        const float refScale = a->GetReferenceRuntimeData().refScale / 100.0f;
        const float size = in.e->scale * in.rule->scale * (refScale > 0.01f ? refScale : 1.0f);
        Decide(in, a, dt, size);
        Step(in, dt);
        Pose(in);
        PilePose(in, id);

        // OoT axes (x left, y up, z forward) -> the actor's frame (x right, y forward, z up), tipped over backwards
        // about OoT's x when a ragdoll death topples
        auto& r = *in.root;
        const float ang = 1.5708f * in.topple * in.topple * (3.0f - 2.0f * in.topple);  // smoothstep to a quarter turn
        const float ca = std::cos(ang), sa = std::sin(ang);
        // base * Rx(-ang): OoT +z (forward) turns up, +y (up) turns backward
        const float base[3][3] = {{-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}};
        const float rx[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, ca, sa}, {0.0f, -sa, ca}};
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k) {
                float s = 0.0f;
                for (int j = 0; j < 3; ++j) s += base[i][j] * rx[j][k];
                r.local.rotate.entry[i][k] = s;
            }
        RE::NiPoint3 t{0.0f, 0.0f, 0.0f};
        if (in.anchor && !a->IsDead()) {
            // the anchor bone's place in the actor's frame (the model follows a flyer's body, not its feet)
            const auto d = in.anchor->world.translate - host->world.translate;
            const auto& R = host->world.rotate;
            t = {(R.entry[0][0] * d.x + R.entry[1][0] * d.y + R.entry[2][0] * d.z) / hs,
                 (R.entry[0][1] * d.x + R.entry[1][1] * d.y + R.entry[2][1] * d.z) / hs,
                 (R.entry[0][2] * d.x + R.entry[1][2] * d.y + R.entry[2][2] * d.z) / hs};
            t.x = 0.0f;  // keep it on the actor's centre line (the bone sways sideways in Skyrim's flight)
            t.y = 0.0f;
            t.z -= in.e->anchorDown * kModelUnits * size;
        }
        t.z += in.e->lift * kModelUnits * size;
        if (in.e->hover > 0.0f) {  // floating: up while alive, settling to the ground when it dies
            in.bobT += dt;
            const float want = a->IsDead() ? 0.0f : in.e->hover + in.e->bob * std::sin(in.bobT * 2.6f + (id & 0xFF) * 0.1f);
            in.hoverNow = in.hoverNow < 0.0f ? want : in.hoverNow + (want - in.hoverNow) * Ease(dt, a->IsDead() ? 0.25f : 0.4f);
            t.z += in.hoverNow * kModelUnits * size;
        }
        // Creature Motion (user, 2026-11-29: "keep the creature motion mod i have installed for creatures that may need
        // it") walks crawlers up walls and over ceilings by tilting the skeleton's root: the model takes the same tilt
        // (the swing of NPC Root's up axis in the actor's frame, past ~12 degrees) and its offset, so a Skulltula climbs
        // and hangs where the Frostbite Spider under it does. Its flight and leaps move the actor itself: followed anyway.
        if (C().crawl && in.npcRoot && !a->IsDead()) {
            const auto& Rh = host->world.rotate;
            const auto& Rn = in.npcRoot->world.rotate;
            RE::NiPoint3 u{0.0f, 0.0f, 0.0f};
            for (int k = 0; k < 3; ++k) {
                u.x += Rh.entry[k][0] * Rn.entry[k][2];
                u.y += Rh.entry[k][1] * Rn.entry[k][2];
                u.z += Rh.entry[k][2] * Rn.entry[k][2];
            }
            const float len = std::sqrt(u.x * u.x + u.y * u.y + u.z * u.z);
            if (len > 1e-4f && u.z / len < 0.978f) {  // tilted more than ~12 degrees
                u = u / len;
                RE::NiPoint3 axis{-u.y, u.x, 0.0f};  // z x u
                const float sn = std::sqrt(axis.x * axis.x + axis.y * axis.y), cs = std::clamp(u.z, -1.0f, 1.0f);
                if (sn > 1e-5f)
                    axis = axis / sn;
                else
                    axis = {1.0f, 0.0f, 0.0f};  // straight upside down: about the actor's side axis
                const float sinA = sn > 1e-5f ? sn : 0.0f, c1 = 1.0f - cs;
                const float S[3][3] = {
                    {cs + axis.x * axis.x * c1, axis.x * axis.y * c1 - axis.z * sinA, axis.x * axis.z * c1 + axis.y * sinA},
                    {axis.y * axis.x * c1 + axis.z * sinA, cs + axis.y * axis.y * c1, axis.y * axis.z * c1 - axis.x * sinA},
                    {axis.z * axis.x * c1 - axis.y * sinA, axis.z * axis.y * c1 + axis.x * sinA, cs + axis.z * axis.z * c1}};
                float M[3][3];
                for (int i = 0; i < 3; ++i)
                    for (int k = 0; k < 3; ++k) {
                        M[i][k] = 0.0f;
                        for (int j = 0; j < 3; ++j) M[i][k] += S[i][j] * r.local.rotate.entry[j][k];
                    }
                for (int i = 0; i < 3; ++i)
                    for (int k = 0; k < 3; ++k) r.local.rotate.entry[i][k] = M[i][k];
                const RE::NiPoint3 t0 = t;
                t = {S[0][0] * t0.x + S[0][1] * t0.y + S[0][2] * t0.z, S[1][0] * t0.x + S[1][1] * t0.y + S[1][2] * t0.z,
                     S[2][0] * t0.x + S[2][1] * t0.y + S[2][2] * t0.z};
                if (!in.anchor) {  // the tilted root's own offset from the actor's origin
                    const auto d = in.npcRoot->world.translate - host->world.translate;
                    t.x += (Rh.entry[0][0] * d.x + Rh.entry[1][0] * d.y + Rh.entry[2][0] * d.z) / hs;
                    t.y += (Rh.entry[0][1] * d.x + Rh.entry[1][1] * d.y + Rh.entry[2][1] * d.z) / hs;
                    t.z += (Rh.entry[0][2] * d.x + Rh.entry[1][2] * d.y + Rh.entry[2][2] * d.z) / hs;
                }
            }
        }
        r.local.translate = t + in.extra / hs;
        r.local.scale = size / hs;
        if (in.mode == Inst::Mode::kDead && !in.puffed) {
            float dieLen = 0.0f;
            for (int c : in.seq) dieLen += in.e->clips[c].Duration();
            const float after = g_raw.contains("puff") ? g_raw["puff"].value("after", 2.5f) : 2.5f;
            if (C().puff && !in.metDead && !a->IsCommandedActor() && in.deadFor > dieLen + (in.e->pile ? 0.45f : 0.0f) + after) {
                Puff(in, a);
            } else if (in.e->vanish >= 0.0f && !in.vanished && in.deadFor > dieLen + in.e->vanish) {
                in.vanished = true;
                r.SetAppCulled(true);
            }
        }
        // the glowing eyes' light: the nearest ones first, out as it dies, at once when it goes up in smoke
        if (in.puffed) {
            in.eyeOn = 0.0f;
            EyeOff(in);
        } else {
            const bool lit = C().eyeLight && !a->IsDead() && !in.vanished && eyesLit < EyeC().max &&
                             a->GetPosition().GetDistance(pp) < EyeC().range;
            if (lit) ++eyesLit;
            EyeFrame(in, dt, lit ? 1.0f : 0.0f, size);
        }
        // the Poe's lantern (user, 2026-11-30: "it should have a lantern in its hand"): its chain hangs straight down from
        // the hand, whatever the hand does (the remake's lantern swings on physics); its rest turn kept
        for (auto& [node, rest] : in.hangs)
            if (node->parent && in.model) node->local.rotate = node->parent->world.rotate.Transpose() * in.model->world.rotate * rest;
        FlareFrame(in, a, dt, size);  // the scream's eye flare
        FlameFrame(in, a, dt);        // a Bubble's flames
        FireLightFrame(in, a, dt, size, a->GetPosition().GetDistance(pp) < EyeC().range);  // ...and its / a Fire Keese's light
        // a ghost's haze (the Poes; the remake screenshot, 2026-11-30): its planes face the camera; gone when it dies
        if (in.haze) {
            if (a->IsDead() || in.puffed) {
                in.haze->GetFlags().set(RE::NiAVObject::Flag::kHidden);
            } else {
                in.haze->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
                auto* cam = RE::PlayerCamera::GetSingleton();
                if (cam && cam->cameraRoot && in.haze->parent) {
                    RE::NiPoint3 z = cam->cameraRoot->world.translate - in.haze->world.translate;
                    if (z.Length() > 1.0f) {
                        z.Unitize();
                        RE::NiPoint3 x = RE::NiPoint3{0.0f, 0.0f, 1.0f}.Cross(z);
                        if (x.Length() < 1e-3f) x = {1.0f, 0.0f, 0.0f};
                        x.Unitize();
                        const RE::NiPoint3 y = z.Cross(x);
                        RE::NiMatrix3 bw;
                        for (int q = 0; q < 3; ++q) {
                            bw.entry[q][0] = (&x.x)[q];
                            bw.entry[q][1] = (&y.x)[q];
                            bw.entry[q][2] = (&z.x)[q];
                        }
                        in.haze->local.rotate = in.haze->parent->world.rotate.Transpose() * bw;
                    }
                }
            }
        }
        // tunnelling out / burrowing back the actor's AI is off, and with it the engine's update of its 3D: the model
        // is brought up to date here, or the Appear clip never shows (2026-11-30 test: "the stalchild coming up from
        // the ground animation doesnt play")
        if (in.mode == Inst::Mode::kIntro || in.mode == Inst::Mode::kOutro || !a->IsAIEnabled()) {
            RE::NiUpdateData u{};
            r.Update(u);
        }
    }
    // actors gone (unloaded, out of range, deleted): their model comes off
    for (auto it = g_inst.begin(); it != g_inst.end();) {
        if (it->second.seenTick != g_tick) {
            Detach(it->second);
            it = g_inst.erase(it);
        } else {
            ++it;
        }
    }
    if (g_class.size() > 4096) g_class.clear();
}


// ---- out in Skyrim ----------------------------------------------------------------------------------------------
// "Plugin.esp:HEXID[@level][xcopies]" -> the form (local ID in that plugin, ESL or not)
RE::TESForm* FormOf(const std::string& spec, std::uint16_t* level, int* copies) {
    const auto colon = spec.rfind(':');
    if (colon == std::string::npos) return nullptr;
    const std::string plugin = spec.substr(0, colon);
    std::string rest = spec.substr(colon + 1);
    int lv = 1, n = 1;
    if (const auto x = rest.find('x'); x != std::string::npos) {
        n = std::max(1, std::atoi(rest.c_str() + x + 1));
        rest = rest.substr(0, x);
    }
    if (const auto at = rest.find('@'); at != std::string::npos) {
        lv = std::max(1, std::atoi(rest.c_str() + at + 1));
        rest = rest.substr(0, at);
    }
    if (level) *level = static_cast<std::uint16_t>(lv);
    if (copies) *copies = n;
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return nullptr;
    try {
        return dh->LookupForm(static_cast<RE::FormID>(std::stoul(rest, nullptr, 16)), plugin);
    } catch (...) {
        return nullptr;
    }
}

// one entry more in a leveled list, kept sorted by level (the engine's lists are; at most 255 entries)
bool AddEntry(RE::TESLevCharacter* lvl, RE::TESForm* form, std::uint16_t level, int copies) {
    auto& L = *static_cast<RE::TESLeveledList*>(lvl);
    std::vector<RE::LEVELED_OBJECT> v(L.entries.begin(), L.entries.end());
    for (const auto& o : v)
        if (o.form == form && o.level == level) return false;  // already there (Relics of Hyrule's own, or a rerun)
    if (v.size() + copies > 255) return false;
    for (int i = 0; i < copies; ++i) {
        RE::LEVELED_OBJECT o{};
        o.form = form;
        o.count = 1;
        o.level = level;
        o.itemExtra = nullptr;
        v.push_back(o);
    }
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.level < b.level; });
    L.entries.resize(v.size());
    std::copy(v.begin(), v.end(), L.entries.begin());
    L.numEntries = static_cast<std::uint8_t>(v.size());
    return true;
}

// at data load: Relics of Hyrule's enemies into the vanilla encounter lists (OoTBridgeEnemies.json "spawns")
void InjectLists() {
    if (!C().spawns || !LoadConfig() || !g_raw.contains("spawns")) return;
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    int added = 0, missing = 0;
    for (const auto& sp : g_raw["spawns"]) {
        if (sp.contains("beside")) {  // next to every entry of that form, in every leveled list
            auto* next = FormOf(sp["beside"].get<std::string>(), nullptr, nullptr);
            auto* add = FormOf(sp["add"].get<std::string>(), nullptr, nullptr);
            if (!next || !add) {
                ++missing;
                continue;
            }
            for (auto* lvl : dh->GetFormArray<RE::TESLevCharacter>()) {
                if (!lvl) continue;
                std::vector<std::uint16_t> levels;
                for (const auto& o : static_cast<RE::TESLeveledList*>(lvl)->entries)
                    if (o.form == next) levels.push_back(o.level);
                for (auto lv : levels) added += AddEntry(lvl, add, lv, 1);
            }
            continue;
        }
        for (const auto& into : sp["into"]) {
            auto* lvl = FormOf(into.get<std::string>(), nullptr, nullptr);
            auto* list = lvl ? lvl->As<RE::TESLevCharacter>() : nullptr;
            if (!list) {
                ++missing;
                continue;
            }
            for (const auto& a : sp["add"]) {
                std::uint16_t lv = 1;
                int n = 1;
                auto* form = FormOf(a.get<std::string>(), &lv, &n);
                if (!form || (!form->As<RE::TESNPC>() && !form->As<RE::TESLevCharacter>())) {
                    ++missing;
                    continue;
                }
                added += AddEntry(list, form, lv, n);
            }
        }
    }
    spdlog::info("oot enemies: {} entries added to Skyrim's encounter lists ({} not found)", added, missing);
}

std::uint32_t Mix(std::uint32_t x) {  // a fixed roll per reference
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    return x ^ (x >> 16);
}

// trolls placed straight in the world: a fixed share swapped for a Wolfos when their cell loads ("troll_swap")
struct TrollPair {
    RE::TESForm* troll = nullptr;
    RE::TESBoundObject* wolfos = nullptr;
};
std::vector<TrollPair> g_trollPairs;
float g_trollChance = 0.0f;
bool g_trollReady = false;
std::unordered_set<RE::FormID> g_trollSeen;

void TrollTick(RE::PlayerCharacter* player) {
    if (!C().trollSwap) return;
    if (!g_trollReady) {
        g_trollReady = true;
        if (g_raw.contains("troll_swap")) {
            const auto& t = g_raw["troll_swap"];
            g_trollChance = std::clamp(t.value("chance", 0.35f), 0.0f, 1.0f);
            for (const auto& pr : t["pairs"]) {
                auto* tr = FormOf(pr[0].get<std::string>(), nullptr, nullptr);
                auto* wf = FormOf(pr[1].get<std::string>(), nullptr, nullptr);
                if (tr && wf && wf->As<RE::TESBoundObject>()) g_trollPairs.push_back({tr, wf->As<RE::TESBoundObject>()});
            }
            spdlog::info("oot enemies: troll swap {:.0f}%, {} troll kinds", g_trollChance * 100.0f, g_trollPairs.size());
        }
    }
    if (g_trollPairs.empty() || g_trollChance <= 0.0f) return;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return;
    std::vector<std::pair<RE::Actor*, RE::TESBoundObject*>> swap;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* a = ptr.get();
        if (!a || a == player || a->IsDisabled() || a->IsDead() || a->IsInCombat()) continue;
        const auto id = a->GetFormID();
        if ((id >> 24) == 0xFF) continue;  // spawned from a leveled list: the list already rolled (InjectLists)
        auto* base = a->GetBaseObject();
        const auto pr = std::find_if(g_trollPairs.begin(), g_trollPairs.end(), [&](const auto& p) { return p.troll == base; });
        if (pr == g_trollPairs.end() || !g_trollSeen.insert(id).second) continue;
        if (Mix(id) % 10000u < static_cast<std::uint32_t>(g_trollChance * 10000.0f)) swap.emplace_back(a, pr->wolfos);
    }
    for (auto& [a, wolfos] : swap) {
        auto ref = a->PlaceObjectAtMe(wolfos, false);
        if (!ref) continue;
        if (auto* w = ref->As<RE::Actor>()) w->SetHeading(a->GetAngleZ());
        a->Disable();
        spdlog::info("oot enemies: troll {:08X} -> Wolfos {:08X}", a->GetFormID(), ref->GetFormID());
    }
}

// Stalchildren at night ("night")
struct NightCfg {
    bool ready = false, ok = false;
    float start = 19.0f, end = 6.0f, every0 = 5.0f, every1 = 12.0f, r0 = 650.0f, r1 = 1300.0f;
    float bigScale = 1.6f, poeChance = 0.08f;
    int max = 4, bigEvery = 10;
    std::vector<RE::TESBoundObject*> stal, poe;
    std::vector<RE::BGSKeyword*> noKw;
} g_night;

struct Spawned {
    RE::FormID id = 0;
    float age = 0.0f, deadFor = 0.0f, outroFor = -1.0f, introLen = 3.3f, outroLen = 4.0f;
    bool introDone = false;
};
std::vector<Spawned> g_spawned;
float g_spawnWait = 4.0f, g_adoptWait = 0.0f;
int g_spawnCount = 0;

bool LoadNight() {
    auto& n = g_night;
    if (n.ready) return n.ok;
    n.ready = true;
    if (!g_raw.contains("night")) return false;
    const auto& j = g_raw["night"];
    n.start = j.value("start", 19.0f);
    n.end = j.value("end", 6.0f);
    if (j.contains("every")) {
        n.every0 = j["every"][0].get<float>();
        n.every1 = std::max(n.every0, j["every"][1].get<float>());
    }
    if (j.contains("radius")) {
        n.r0 = j["radius"][0].get<float>();
        n.r1 = std::max(n.r0, j["radius"][1].get<float>());
    }
    n.max = std::clamp(j.value("max", 4), 0, 12);
    n.bigEvery = j.value("big_every", 10);
    n.bigScale = j.value("big_scale", 1.6f);
    n.poeChance = j.value("poe_chance", 0.08f);
    auto forms = [](const nlohmann::json& arr, auto& out) {
        for (const auto& f : arr)
            if (auto* form = FormOf(f.get<std::string>(), nullptr, nullptr); form && form->As<RE::TESBoundObject>())
                out.push_back(form->As<RE::TESBoundObject>());
    };
    if (j.contains("stalchild")) forms(j["stalchild"], n.stal);
    if (j.contains("poe")) forms(j["poe"], n.poe);
    if (j.contains("no_spawn_keywords"))
        for (const auto& f : j["no_spawn_keywords"])
            if (auto* form = FormOf(f.get<std::string>(), nullptr, nullptr); form && form->As<RE::BGSKeyword>())
                n.noKw.push_back(form->As<RE::BGSKeyword>());
    n.ok = !n.stal.empty();
    spdlog::info("oot enemies: night {:.0f}-{:.0f} h, {} Stalchild / {} Poe kinds, {} no-spawn location types, max {}", n.start,
                 n.end, n.stal.size(), n.poe.size(), n.noKw.size(), n.max);
    return n.ok;
}

bool IsNightHour(float h) {
    const auto& n = g_night;
    return n.start > n.end ? (h >= n.start || h < n.end) : (h >= n.start && h < n.end);
}

// outdoors and not in a town, settlement, house, camp ... (the location and its parents)
bool OpenGround(RE::PlayerCharacter* player) {
    auto* cell = player->GetParentCell();
    if (!cell || cell->IsInteriorCell()) return false;
    int depth = 0;
    for (auto* loc = player->GetCurrentLocation(); loc && depth < 8; loc = loc->parentLoc, ++depth)
        for (auto* kw : g_night.noKw)
            if (loc->HasKeyword(kw)) return false;
    return true;
}

// Removing a spawned actor crashed the game twice on 2026-11-29 (access violation reading 0x1F8 at SkyrimSE.exe+0x7964F2,
// once from the player's update, once from SKSE's task queue). An Actor's Disable() only queues a game task; we used to
// SetDelete(true) right after it, so the delete went first. The queued disable (id 19801) then rebuilt the actor's
// movement controller, whose constructor calls LookupByID (id 14617) on the actor's form ID. That returned null for the
// deleted actor, and the controller dereferenced null+0x1F8 (id 41702). The delete now waits until the actor reads as
// disabled. A removed actor is never adopted again or touched after.
std::unordered_set<RE::FormID> g_removed;
struct PendingDelete {
    RE::ObjectRefHandle h;
    float wait = 0.0f;
};
std::vector<PendingDelete> g_pendingDelete;

void Remove(RE::Actor* a) {
    g_removed.insert(a->GetFormID());
    spdlog::info("oot enemies: removing {:08X} (dead {}, disable now, delete once disabled)", a->GetFormID(), a->IsDead());
    const auto h = a->GetHandle();
    if (auto* tasks = SKSE::GetTaskInterface())
        tasks->AddTask([h]() {
            if (auto p = h.get(); p && !p->IsDeleted() && !p->IsDisabled()) p->Disable();
        });
    g_pendingDelete.push_back({h, 0.0f});
}

// Every frame: the deletes whose disable has gone through (or that gave up waiting after 10 s: disable only).
void PendingDeletes(float dt) {
    for (auto it = g_pendingDelete.begin(); it != g_pendingDelete.end();) {
        it->wait += dt;
        auto p = it->h.get();
        if (!p || p->IsDeleted()) {
            it = g_pendingDelete.erase(it);
            continue;
        }
        if (p->IsDisabled() && it->wait > 1.0f) {
            if (auto* tasks = SKSE::GetTaskInterface())
                tasks->AddTask([h = it->h]() {
                    if (auto q = h.get(); q && q->IsDisabled() && !q->IsDeleted()) q->SetDelete(true);
                });
            it = g_pendingDelete.erase(it);
            continue;
        }
        if (it->wait > 10.0f) {
            spdlog::warn("oot enemies: {:08X} never read as disabled; left undeleted", p->GetFormID());
            it = g_pendingDelete.erase(it);
            continue;
        }
        ++it;
    }
}

void NightTick(RE::PlayerCharacter* player, float dt) {
    if (!C().night || !LoadNight()) return;
    auto& n = g_night;
    auto* cal = RE::Calendar::GetSingleton();
    const bool night = cal && IsNightHour(cal->GetHour());
    const bool open = OpenGround(player);
    const auto pp = player->GetPosition();
    auto* ws = player->GetWorldspace();
    // ours left over from before a load: adopted (they burrow away at dawn like the rest)
    g_adoptWait -= dt;
    if (g_adoptWait <= 0.0f) {
        g_adoptWait = 2.0f;
        if (auto* lists = RE::ProcessLists::GetSingleton())
            for (auto& handle : lists->highActorHandles) {
                auto ptr = handle.get();
                auto* a = ptr.get();
                if (!a || (a->GetFormID() >> 24) != 0xFF || a->IsCommandedActor() || a->IsDisabled() || a->IsDeleted() ||
                    g_removed.contains(a->GetFormID()))
                    continue;
                auto* base = a->GetBaseObject();
                const bool ours = std::find(n.stal.begin(), n.stal.end(), base) != n.stal.end() ||
                                  std::find(n.poe.begin(), n.poe.end(), base) != n.poe.end();
                if (!ours || std::any_of(g_spawned.begin(), g_spawned.end(), [&](const auto& s) { return s.id == a->GetFormID(); }))
                    continue;
                Spawned s;
                s.id = a->GetFormID();
                s.introDone = true;
                g_spawned.push_back(s);
            }
    }
    int alive = 0;
    for (auto it = g_spawned.begin(); it != g_spawned.end();) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(it->id);
        if (!a || a->IsDeleted() || a->IsDisabled() || !a->GetParentCell() || g_removed.contains(it->id)) {
            it = g_spawned.erase(it);
            continue;
        }
        it->age += dt;
        if (!it->introDone && it->age > it->introLen) {
            it->introDone = true;
            a->EnableAI(true);
        }
        auto* pcell = player->GetParentCell();
        const bool tooFar = (pcell && pcell->IsInteriorCell()) || a->GetWorldspace() != ws ||
                            a->GetPosition().GetDistance(pp) > 6000.0f;
        if (a->IsDead()) {
            it->deadFor += dt;
            if (it->deadFor > 90.0f || tooFar) {  // the bone pile stays a while
                Remove(a);
                it = g_spawned.erase(it);
            } else {
                ++it;
            }
            continue;
        }
        if (tooFar) {
            Remove(a);
            it = g_spawned.erase(it);
            continue;
        }
        if (it->outroFor >= 0.0f) {
            it->outroFor += dt;
            if (it->outroFor > it->outroLen + 0.3f) {
                Remove(a);
                it = g_spawned.erase(it);
            } else {
                ++it;
            }
            continue;
        }
        if ((!night || !open) && it->introDone && !a->IsInCombat()) {  // dawn (or Link went into town): back down
            it->outroFor = 0.0f;
            a->EnableAI(false);
            g_wantOutro.insert(it->id);
            ++it;
            continue;
        }
        ++alive;
        ++it;
    }
    if (!night || !open || player->IsDead() || player->AsActorState()->IsSwimming() || alive >= n.max) return;
    g_spawnWait -= dt;
    if (g_spawnWait > 0.0f) return;
    g_spawnWait = std::uniform_real_distribution<float>(n.every0, n.every1)(g_rng);
    const bool poe = !n.poe.empty() && std::uniform_real_distribution<float>(0.0f, 1.0f)(g_rng) < n.poeChance;
    const auto& pool = poe ? n.poe : n.stal;
    auto* base = pool[std::uniform_int_distribution<std::size_t>(0, pool.size() - 1)(g_rng)];
    // a spot on the ground round Link, about level with him
    for (int tries = 0; tries < 6; ++tries) {
        const float ang = std::uniform_real_distribution<float>(0.0f, 2.0f * ootmap::kPi)(g_rng);
        const float d = std::uniform_real_distribution<float>(n.r0, n.r1)(g_rng);
        RE::NiPoint3 at{pp.x + std::sin(ang) * d, pp.y + std::cos(ang) * d, pp.z + 400.0f};
        float gz = 0.0f;
        if (!GroundBelow(player, at, 900.0f, gz) || std::abs(gz - pp.z) > 350.0f) continue;
        at.z = gz;
        auto ref = player->PlaceObjectAtMe(base, false);
        auto* a = ref ? ref->As<RE::Actor>() : nullptr;
        if (!a) return;
        a->SetPosition(at, true);
        a->SetHeading(HeadingTo(at, pp));
        ++g_spawnCount;
        const bool big = !poe && n.bigEvery > 0 && g_spawnCount % n.bigEvery == 0;
        if (big) a->SetScale(n.bigScale);
        a->EnableAI(false);  // held while it climbs out
        g_wantIntro.insert(a->GetFormID());
        Spawned s;
        s.id = a->GetFormID();
        s.introLen = poe ? 1.7f : 3.3f;    // Appear 2.0 / 4.0 s at kTunnelRate
        s.outroLen = poe ? 2.7f : 3.8f;    // Vanish_St+Vanish 3.3 / Disappear 4.7 s at kTunnelRate
        g_spawned.push_back(s);
        spdlog::info("oot enemies: night {} {:08X}{} {:.0f} from Link", poe ? "Poe" : "Stalchild", s.id, big ? " (big)" : "", d);
        return;
    }
}

}  // namespace ootenemies
