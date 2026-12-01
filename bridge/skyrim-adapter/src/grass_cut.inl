// Cutting grass with the sword, OoT style (user, 2026-11-29: "can you work on making a system in skyrim that lets me cut
// grass with melee attacks and it would have the chance to uncover pickups like hearts"). Included by plugin.cpp inside
// its anonymous namespace after oot_drops.inl (needs ootdrops::, itemmodels::, g_link, g_settings, g_engaged).
//
// When: OoT's attack hitbox goes live (GuestState::hitSeq, the same moment OoTSwordHit lands its damage) - sword
// slashes, stabs, jump and spin attacks, and the tools' swings (Deku Stick, Megaton Hammer). Follow mode only: the
// pickups are ootdrops' (they hang under Link's root).
// Where: the blade's reach, as OoTSwordHit has it: SwordReach in front within SwordArc, SpinReach all around.
//
// Two kinds of grass:
//  1. Placed plants: Skyrim references (statics, trees, flora, movable statics) whose model path names a plant -
//     grass, shrub, bush, fern, weed, reed, thicket, flora, berry, flower, crops..., or any model under a "plants"
//     folder (GrassWords adds
//     more, GrassSkipWords takes some out; rocks, mushrooms, stumps and logs never), no bigger than GrassMaxSize. Cut
//     for real: the reference's 3D is hidden (SetAppCulled - never saved), tiny copies of Skyrim's grass fly up, and the drop table "grass" is rolled. A plant that can be harvested drops its crop
//     as a pickup with the crop's own model (ootdrops::SpawnItem), and is marked harvested while cut. Owned crops
//     (farms, gardens): cutting one is a minor crime against its owner (Actor::StealAlarm for the crop's worth:
//     witnessed -> a small theft bounty) and its crop is picked up as stolen.
//     2026-11-29 in game (user): the leaves were "too big and thick" (now ~1/3 the size, about half as many); the ring
//     of leaves left standing (drop_grass_stub.nif) is gone ("some odd flower thing appears ... i dont want that");
//     the snowberry bush (Plants\FloraSnowberry01Snow.nif), Landscape\Plants\Thicket01.nif and a farm's garden weren't
//     cut ("i should be able too"): everything under Skyrim's plant folders (Plants\, Landscape\Plants\) now counts,
//     and owned crops are cut (not harvested, a minor crime). It grows back as OoT's grass does when Link
//     leaves the room: when its cell reloads, or GrassRegrowSeconds later once Link is GrassRegrowDistance away.
//  2. Landscape grass (the ground's own, from its land texture): Skyrim draws it as instanced geometry built per cell,
//     with no per-blade object to hide, so the blades stay. A swing through it still throws leaves and, rarely (table
//     "land grass"), uncovers a pickup; each 2 m patch once until it regrows (as above). LandGrass=0 turns it off.
//
// The drop tables are in oot_drops.inl (Table: grass, land grass); "flexible" there is OoT's rule (a heart at 5 hearts
// or fewer, magic when low, ammo when short, else a rupee or nothing), so hurt Link finds hearts more often.

namespace ootgrass {

struct Config {
    bool on = true;
    bool landGrass = true;
    bool harvest = true;
    bool clippings = true;  // GrassClippings=0: no flying pieces (a way out if their models ever crash the renderer)
    float regrowSeconds = 300.0f;
    float regrowDistance = 1500.0f;
    float maxSize = 450.0f;  // a plant's widest bound (scaled), units: bigger is a tree or a hedge wall, not grass
    std::vector<std::string> words{"grass", "shrub", "bush", "fern", "weed", "reed", "cattail", "thistle", "groundcover",
                                   "undergrowth", "underbrush", "bramble", "nettle", "heather", "clover", "sedge",
                                   "tallgrass", "brush", "thicket", "flora", "berry", "flower", "lavender",
                                   "crop", "cabbage", "potato", "leek", "wheat", "gourd"};
    std::vector<std::string> skip{"rock", "boulder", "mushroom", "fungus", "nirnroot", "stump", "trunk", "log",
                                  "branch", "root", "ivy", "vine", "hanging", "dead tree"};
} g_cfg;

std::vector<std::string> SplitWords(const std::string& v) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : v + ",") {
        if (c == ',') {
            const auto a = cur.find_first_not_of(" \t"), b = cur.find_last_not_of(" \t");
            if (a != std::string::npos) {
                std::string w = cur.substr(a, b - a + 1);
                std::transform(w.begin(), w.end(), w.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                out.push_back(w);
            }
            cur.clear();
        } else {
            cur += c;
        }
    }
    return out;
}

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
            if (key == "GrassCutting") g_cfg.on = std::stoi(value) != 0;
            if (key == "LandGrass") g_cfg.landGrass = std::stoi(value) != 0;
            if (key == "GrassHarvest") g_cfg.harvest = std::stoi(value) != 0;
            if (key == "GrassClippings") g_cfg.clippings = std::stoi(value) != 0;
            num("GrassRegrowSeconds", g_cfg.regrowSeconds, 0.0f, 86400.0f);
            num("GrassRegrowDistance", g_cfg.regrowDistance, 0.0f, 20000.0f);
            num("GrassMaxSize", g_cfg.maxSize, 50.0f, 3000.0f);
            if (key == "GrassWords") for (auto& w : SplitWords(value)) g_cfg.words.push_back(w);
            if (key == "GrassSkipWords") for (auto& w : SplitWords(value)) g_cfg.skip.push_back(w);
        } catch (...) {
        }
    }
    spdlog::info("grass: GrassCutting={} LandGrass={} harvest {} regrow {:.0f} s / {:.0f} u, max size {:.0f}, "
                 "{} plant words, {} skip words",
                 g_cfg.on, g_cfg.landGrass, g_cfg.harvest, g_cfg.regrowSeconds, g_cfg.regrowDistance,
                 g_cfg.maxSize, g_cfg.words.size(), g_cfg.skip.size());
}

// ---- which base objects are grass (by model path; cached per base form) ----
bool IsPlantModel(std::string model) {
    std::transform(model.begin(), model.end(), model.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (auto& w : g_cfg.skip) {
        if (model.find(w) != std::string::npos) return false;
    }
    // Skyrim's plant folders (Plants\Flora*, Landscape\Plants\*): all plants; the skip words above still apply
    if (model.rfind("plants\\", 0) == 0 || model.find("\\plants\\") != std::string::npos) return true;
    for (auto& w : g_cfg.words) {
        if (model.find(w) != std::string::npos) return true;
    }
    return false;
}

std::unordered_map<RE::FormID, bool> g_plantBase;
bool IsPlant(RE::TESBoundObject* base) {
    if (!base) return false;
    if (auto it = g_plantBase.find(base->GetFormID()); it != g_plantBase.end()) return it->second;
    bool plant = false;
    std::string model;
    const auto type = base->GetFormType();
    if (type == RE::FormType::Static || type == RE::FormType::Tree || type == RE::FormType::Flora ||
        type == RE::FormType::MovableStatic) {
        if (auto* m = base->As<RE::TESModel>(); m && m->GetModel()) model = m->GetModel();
        plant = !model.empty() && IsPlantModel(model);
    }
    g_plantBase[base->GetFormID()] = plant;
    static int logged = 0;
    if (plant && logged < 60) {
        ++logged;
        spdlog::info("grass: cuttable {:08X} {}", base->GetFormID(), model);
    }
    return plant;
}

// ---- the clippings: Skyrim's own plants (user, 2026-11-29: "the blades of grass that fly up should not be from oot, it
// should be from skyrim"). Each piece is a tiny copy of the cut plant's own model; for the ground's grass, of Skyrim's
// spiky grass flora (kLandClipping, Skyrim.esm). Was: the remake's bush fracture (drop_grass_bits.nif, removed).
// NOT the landscape grass models (TESGrass, the land texture's grass list): those are made for Skyrim's grass system,
// and the first build that drew loose copies of them crashed the renderer (2026-11-29 16:40, access violation in
// BSBatchRenderer one frame after a spin attack cut a Red Mountain Flower on grassy ground; reported by the
// passthrough session). Every copy is also checked before it is drawn (DrawSafe): no grass shader, no instanced or
// skinned geometry. ----
constexpr const char* kLandClipping = "Plants\\FloraSpikyGrass01.nif";
constexpr float kBitsLife = 1.6f;      // seconds
constexpr float kBitsGravity = 650.0f;
constexpr float kBitsFall = 110.0f;    // leaves flutter: no faster down than this, units/s

struct Bit {
    RE::NiAVObject* obj = nullptr;  // a copy of a Skyrim grass / plant model under the burst's node (kept alive by it)
    RE::NiPoint3 pos{}, vel{}, axis{0, 0, 1};
    float spin = 0.0f, angle = 0.0f, sway = 0.0f;
    float scale = 1.0f;  // world size vs the model (Skyrim models are in world units)
};
struct Burst {
    RE::NiPointer<RE::NiNode> node;
    RE::NiPoint3 at{};
    std::vector<Bit> bits;
    Clock::time_point start{};
};
std::vector<Burst> g_bursts;

struct CutPlant {
    RE::ObjectRefHandle ref;
    RE::FormID id = 0;
    bool markedHarvested = false;  // we set kHarvested (the hidden plant can't be harvested by hand): cleared on regrow
    RE::NiPointer<RE::NiAVObject> obj;  // the 3D we hid (a reloaded cell builds a new one: the plant is back)
    RE::NiPoint3 pos{};
    Clock::time_point when{};
};
std::vector<CutPlant> g_cut;
std::unordered_map<std::int64_t, std::pair<Clock::time_point, RE::NiPoint3>> g_landCut;  // 2 m patches, when cut
RE::NiPointer<RE::NiNode> g_host;  // Link's root everything hangs under
std::atomic<int> g_pending{-1};    // a swing's kind waiting for Tick (hitbox live)

float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(ootdrops::Rng()); }

void Detach(RE::NiPointer<RE::NiNode>& n) {
    if (n && g_host) g_host->DetachChild(n.get());
    n.reset();
}

void RegrowAll(const char* why) {
    int n = 0;
    for (auto& c : g_cut) {
        if (auto r = c.ref.get(); r && c.obj && r->Get3D() == c.obj.get()) {
            c.obj->SetAppCulled(false);
            if (c.markedHarvested) r->formFlags &= ~RE::TESObjectREFR::RecordFlags::kHarvested;
            ++n;
        }
    }
    for (auto& b : g_bursts) Detach(b.node);
    if (!g_cut.empty() || !g_bursts.empty()) spdlog::info("grass: {} cut plant(s) back ({})", n, why);
    g_cut.clear();
    g_bursts.clear();
    g_landCut.clear();
}

RE::NiMatrix3 AxisAngle(const RE::NiPoint3& a, float t) {
    const float c = std::cos(t), s = std::sin(t), k = 1.0f - c;
    RE::NiMatrix3 m;
    m.entry[0][0] = c + a.x * a.x * k;       m.entry[0][1] = a.x * a.y * k - a.z * s; m.entry[0][2] = a.x * a.z * k + a.y * s;
    m.entry[1][0] = a.y * a.x * k + a.z * s; m.entry[1][1] = c + a.y * a.y * k;       m.entry[1][2] = a.y * a.z * k - a.x * s;
    m.entry[2][0] = a.z * a.x * k - a.y * s; m.entry[2][1] = a.z * a.y * k + a.x * s; m.entry[2][2] = c + a.z * a.z * k;
    return m;
}

void PlaceBurst(Burst& b, float t);  // below


// size: the pieces' radius in world units (tiny: user 2026-11-29, the first clippings were "too big and thick").
void SpawnBurst(const RE::NiPoint3& at, float size, int maxBits, const std::vector<std::string>& models) {
    if (!g_cfg.clippings || !g_host || g_bursts.size() >= 12 || models.empty()) return;
    auto* root = RE::NiNode::Create(static_cast<std::uint16_t>(maxBits));
    if (!root) return;
    g_host->AttachChild(root, true);
    Burst b;
    b.node.reset(root);
    b.at = at;
    b.start = Clock::now();
    for (int i = 0; i < maxBits; ++i) {
        const std::string& path = models[std::uniform_int_distribution<std::size_t>(0, models.size() - 1)(ootdrops::Rng())];
        auto* m = itemmodels::LoadSkyrimModelCopy(path.c_str());  // fade root -> plain node (else invisible on Link)
        if (!m) {
            static int warned = 0;
            if (warned++ < 5) spdlog::warn("grass: clipping model {} not loaded", path);
            continue;
        }
        if (std::string why; !ootdrops::DrawSafe(m, why)) {
            static int refused = 0;
            if (refused++ < 10) spdlog::warn("grass: clipping model {} not drawn ({})", path, why);
            RE::NiPointer<RE::NiNode> drop(m);  // freed here, never attached
            continue;
        }
        ootdrops::StripCollision(m);
        RE::NiUpdateData u{};
        m->Update(u);
        const float r = m->worldBound.radius > 0.1f ? m->worldBound.radius : 30.0f;
        root->AttachChild(m, true);
        Bit bit;
        bit.obj = m;
        bit.scale = std::clamp(size / r * Rand(0.8f, 1.25f), 0.01f, 1.0f);
        const float a = Rand(0.0f, 6.2832f), rr = Rand(0.0f, 20.0f);
        bit.pos = {at.x + std::cos(a) * rr, at.y + std::sin(a) * rr, at.z + Rand(5.0f, 25.0f)};
        const float out = Rand(50.0f, 150.0f);
        bit.vel = {std::cos(a) * out, std::sin(a) * out, Rand(180.0f, 360.0f)};
        RE::NiPoint3 ax{Rand(-1.0f, 1.0f), Rand(-1.0f, 1.0f), Rand(-1.0f, 1.0f)};
        const float len = ax.Length();
        bit.axis = len > 1e-3f ? ax / len : RE::NiPoint3{0, 0, 1};
        bit.spin = Rand(4.0f, 11.0f) * (Rand(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f);
        bit.angle = Rand(0.0f, 6.2832f);
        bit.sway = Rand(0.0f, 6.2832f);
        b.bits.push_back(bit);
    }
    PlaceBurst(b, 0.0f);  // not at the root's origin until LinkModelFrame places it
    g_bursts.push_back(std::move(b));
}

// Each frame (Tick): fly, flutter down. false = done. Shown where they are by PlaceBursts.
bool UpdateBurst(Burst& b, float dt, float t) {
    if (t >= kBitsLife || !b.node) return false;
    for (auto& bit : b.bits) {
        bit.vel.z = std::max(bit.vel.z - kBitsGravity * dt, -kBitsFall);
        const float drag = std::exp(-1.8f * dt);
        bit.vel.x *= drag;
        bit.vel.y *= drag;
        bit.sway += dt * 5.0f;
        bit.pos += bit.vel * dt;
        if (bit.vel.z < 0.0f) {  // falling leaves rock side to side
            bit.pos.x += std::cos(bit.sway) * 25.0f * dt;
            bit.pos.y += std::sin(bit.sway * 0.7f) * 25.0f * dt;
        }
        bit.angle += bit.spin * dt * (bit.vel.z < 0.0f ? 0.5f : 1.0f);
    }
    return true;
}

// Placement runs in LinkModelFrame (right after the player updates, with Link's root already where it is drawn this
// frame), not in Tick: from Tick the root's transform was last frame's, so every pickup was carried along by Link's
// own step and turn that frame (user, 2026-11-29: "when link moves around the pickups seem to follow the same angle as
// link is facing").
void PlaceBurst(Burst& b, float t) {
    const auto& rw = g_link.root->world;
    const float s = rw.scale > 1e-4f ? rw.scale : 1.0f;
    auto* n = b.node.get();
    n->local.translate = itemmodels::WorldToRoot(b.at);
    n->local.rotate = rw.rotate.Transpose();  // world-aligned: the clumps' offsets are world directions
    n->local.scale = 1.0f;
    const float shrink = t > kBitsLife - 0.4f ? std::max(0.0f, (kBitsLife - t) / 0.4f) : 1.0f;  // shrink away at the end
    for (auto& bit : b.bits) {
        // the clump's parent may be the model's root node (identity) or a node under it; offsets are in its frame
        bit.obj->local.translate = (bit.pos - b.at) / s;
        bit.obj->local.rotate = AxisAngle(bit.axis, bit.angle);
        bit.obj->local.scale = bit.scale * shrink / s;  // a Skyrim model: world units, the root's scale taken out
    }
    RE::NiUpdateData u{};
    n->Update(u);
}
void PlaceAll() {
    if (!g_link.root || g_host.get() != g_link.root.get()) return;
    const auto now = Clock::now();
    for (auto& b : g_bursts) {
        if (b.node) PlaceBurst(b, std::chrono::duration<float>(now - b.start).count());
    }
}

void CutSound() {
    static int alt = 0;
    const std::string s = std::format("SE_Obj_PlandGrass_Vanish0{}", alt++ % 3);
    ootdrops::Sound(s.c_str());
}

std::int64_t PatchKey(float x, float y) {
    constexpr float kPatch = 140.0f;  // 2 m
    const auto ix = static_cast<std::int64_t>(std::floor(x / kPatch)), iy = static_cast<std::int64_t>(std::floor(y / kPatch));
    return (ix << 32) ^ (iy & 0xFFFFFFFF);
}

bool LandHasGrass(const RE::NiPoint3& at) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return false;
    auto* tex = tes->GetLandTexture(at);
    return tex && !tex->textureGrassList.empty();
}

// A plant's produce as a Skyrim item: leveled lists rolled as the harvest does (chance none, entries up to Link's
// level), counts multiplied. nullptr = nothing this time.
RE::TESBoundObject* ResolveProduce(RE::TESForm* f, int& count, int depth = 0) {
    if (!f || depth > 4) return nullptr;
    if (auto* lev = f->As<RE::TESLevItem>()) {
        if (lev->chanceNone > 0 && Rand(0.0f, 100.0f) < static_cast<float>(lev->chanceNone)) return nullptr;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const std::uint16_t level = player ? player->GetLevel() : 1;
        std::vector<const RE::LEVELED_OBJECT*> ok;
        for (auto& e : lev->entries) {
            if (e.form && e.level <= level) ok.push_back(&e);
        }
        if (ok.empty()) return nullptr;
        const auto* e = ok[std::uniform_int_distribution<std::size_t>(0, ok.size() - 1)(ootdrops::Rng())];
        count *= std::max<int>(1, e->count);
        return ResolveProduce(e->form, count, depth + 1);
    }
    return f->As<RE::TESBoundObject>();
}

// ---- one swing (main thread) ----
// A cut around `centre`: within `reachIn`, in front of Link (SwordArc) or, `around`, all round. kind: OoT's attack kind
// (0-4) or kBlastKind, a bomb's blast (2026-12-01, user: "bomb explosions should cut any grass and destroy any objects
// that are breakable within its explosion radius" - item_tools.inl Explode queues it, Tick runs it).
constexpr int kBlastKind = 5, kBoomerangKind = 6;   // the boomerang: its flight (2026-12-01, "apply both fixes to the boomerang")
void Sweep(RE::PlayerCharacter* player, int kind, const RE::NiPoint3& centre, float reachIn, bool around);

void Swing(RE::PlayerCharacter* player, int kind) {
    const bool spin = kind == ootbridge::guest_action::kSpin;
    // the Great Spin cuts farther
    Sweep(player, kind, player->GetPosition(), spin ? greatspin::SpinReach() : g_settings.swordReach, spin);
}

struct QueuedSweep {
    RE::NiPoint3 at;
    float radius;
    int kind;
};
std::vector<QueuedSweep> g_blastQueue;  // blasts (and the boomerang's path) to cut round on the next Tick (main thread)
void QueueBlast(const RE::NiPoint3& at, float radius, int kind) {
    if (g_blastQueue.size() < 16) g_blastQueue.push_back({at, radius, kind});
}

void Sweep(RE::PlayerCharacter* player, int kind, const RE::NiPoint3& centre, float reachIn, bool around) {
    static constexpr const char* kKinds[] = {"attack", "slash", "stab", "spin attack", "jump attack", "bomb blast", "boomerang"};
    const bool spin = around;
    const float reach = reachIn;
    const float cosFront = std::cos(0.5f * g_settings.swordArcDeg * ootmap::kPi / 180.0f);
    const auto pp = centre;
    const float fromLink = std::hypot(pp.x - player->GetPosition().x, pp.y - player->GetPosition().y);
    const float heading = player->GetAngleZ();
    const float fx = std::sin(heading), fy = std::cos(heading);
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;

    struct Hit {
        RE::TESObjectREFR* ref;
        float radius, height, dist;
    };
    std::vector<Hit> hits;
    std::string missed;  // nearby objects that were not grass (to tune GrassWords), a few
    int seen = 0;
    const std::size_t maxHits = kind == kBlastKind ? 40 : 16;
    tes->ForEachReferenceInRange(player, fromLink + reach + g_cfg.maxSize * 0.5f + 50.0f, [&](RE::TESObjectREFR* ref) {
        if (!ref || ref == player || ref->IsDisabled() || ref->IsDeleted() || !ref->Is3DLoaded() || hits.size() >= maxHits)
            return RE::BSContainer::ForEachResult::kContinue;
        auto* base = ref->GetBaseObject();
        if (!base || base->Is(RE::FormType::NPC))
            return RE::BSContainer::ForEachResult::kContinue;
        const auto ap = ref->GetPosition();
        const float dx = ap.x - pp.x, dy = ap.y - pp.y, dist = std::hypot(dx, dy);
        const float dz = ap.z - pp.z;
        if (dz < -150.0f || dz > 120.0f) return RE::BSContainer::ForEachResult::kContinue;
        const bool plant = IsPlant(base);
        const auto bmin = ref->GetBoundMin(), bmax = ref->GetBoundMax();
        const float sc = ref->GetScale();
        const float width = std::max(bmax.x - bmin.x, bmax.y - bmin.y) * sc, height = (bmax.z - bmin.z) * sc;
        const float radius = std::clamp(0.5f * width, 10.0f, 150.0f);
        if (dist - radius * 0.6f > reach) return RE::BSContainer::ForEachResult::kContinue;
        const float facing = dist > 1.0f ? (dx * fx + dy * fy) / dist : 1.0f;
        if (!spin && dist > radius && facing < cosFront) return RE::BSContainer::ForEachResult::kContinue;
        if (!plant) {
            if (auto* m = base->As<RE::TESModel>(); m && m->GetModel() && seen < 6 &&
                missed.find(m->GetModel()) == std::string::npos) {
                ++seen;
                missed += std::format("{}{} ({})", missed.empty() ? "" : ", ", m->GetModel(),
                                      RE::FormTypeToString(base->GetFormType()));
            }
            return RE::BSContainer::ForEachResult::kContinue;
        }
        if (width > g_cfg.maxSize) return RE::BSContainer::ForEachResult::kContinue;
        for (auto& c : g_cut) {
            if (c.id == ref->GetFormID()) return RE::BSContainer::ForEachResult::kContinue;
        }
        hits.push_back({ref, radius, height, dist});
        return RE::BSContainer::ForEachResult::kContinue;
    });

    int cut = 0, harvested = 0, ownedSkipped = 0;
    std::string drops;
    for (auto& h : hits) {
        auto* ref = h.ref;
        auto* base = ref->GetBaseObject();
        auto* prod = base ? base->As<RE::TESProduceForm>() : nullptr;
        const bool harvestable = prod && prod->produceItem &&
                                 (ref->GetFormFlags() & RE::TESObjectREFR::RecordFlags::kHarvested) == 0;
        // someone's crop (harvested or not): cut, not taken, and a minor crime against its owner (user, 2026-11-29:
        // "make cutting own plants count as a minor crime to the owner") - the engine's own theft alarm for the crop's
        // worth: only if someone sees it, a small bounty, the owner and their faction take it as theft
        const bool owned = prod && prod->produceItem && ref->IsCrimeToActivate();
        auto* obj = ref->Get3D();
        if (!obj) continue;
        if (owned) {
            ++ownedSkipped;
            const std::int32_t worth = std::max(1, prod->produceItem->GetGoldValue());
            player->StealAlarm(ref, prod->produceItem, 1, worth, ref->GetOwner(), false);
        }
        // the crop as a pickup (user, 2026-11-29: "make it so you get the crop pickup, but make a model for it like the
        // rupees..."): ootdrops::SpawnItem with the item's own model, stolen if owned; the plant is marked harvested
        // while it is cut (no picking the hidden plant by hand), as Skyrim's harvest would
        bool markedHarvested = false;
        if (harvestable && g_cfg.harvest) {
            int count = 1;
            if (auto* crop = ResolveProduce(prod->produceItem, count)) {
                const RE::NiPoint3 at{ref->GetPosition().x + Rand(-20.0f, 20.0f), ref->GetPosition().y + Rand(-20.0f, 20.0f),
                                      ref->GetPosition().z};
                RE::TESForm* owner = owned ? ref->GetOwner() : nullptr;
                if (!ootdrops::SpawnItem(crop, count, owner, at)) ootdrops::GiveItem(player, crop, count, owner);
                drops += std::format("{}{} x{}", drops.empty() ? "" : ", ", crop->GetName(), count);
                ++harvested;
            }
            ref->formFlags |= RE::TESObjectREFR::RecordFlags::kHarvested;
            markedHarvested = true;
        }
        obj->SetAppCulled(true);
        CutPlant c;
        c.ref = ref->CreateRefHandle();
        c.id = ref->GetFormID();
        c.markedHarvested = markedHarvested;
        c.obj.reset(obj);
        c.pos = ref->GetPosition();
        c.when = Clock::now();
        // Skyrim clippings: the plant's own model (never landscape grass, see above); small, fewer for small plants
        {
            std::vector<std::string> models;
            if (auto* pm = base ? base->As<RE::TESModel>() : nullptr; pm && pm->GetModel() && *pm->GetModel())
                models.emplace_back(pm->GetModel());
            SpawnBurst({c.pos.x, c.pos.y, c.pos.z + std::clamp(h.height * 0.3f, 5.0f, 60.0f)}, 6.0f,
                       h.radius > 60.0f ? 8 : 6, models);
        }
        const int k = ootdrops::Choose(player, ootdrops::kGrass);
        if (k >= 0) {
            ootdrops::Spawn(k, c.pos);
            drops += std::format("{}{}", drops.empty() ? "" : ", ", ootdrops::kInfo[k].name);
        }
        g_cut.push_back(std::move(c));
        ++cut;
    }

    // landscape grass: patches in the blade's sweep
    int patches = 0;
    auto* cell = player->GetParentCell();
    if (g_cfg.landGrass && cell && cell->IsExteriorCell()) {
        std::vector<float> angles;
        if (spin) for (int i = 0; i < 8; ++i) angles.push_back(i * 0.7854f);   // (a blast: round its centre)
        else {
            const float half = 0.5f * g_settings.swordArcDeg * ootmap::kPi / 180.0f;
            angles = {-half * 0.6f, 0.0f, half * 0.6f};
        }
        const auto now = Clock::now();
        int bursts = 0;
        for (float a : angles) {
            const float h = heading + a;
            RE::NiPoint3 at{pp.x + std::sin(h) * reach * 0.7f, pp.y + std::cos(h) * reach * 0.7f, pp.z};
            const auto key = PatchKey(at.x, at.y);
            if (g_landCut.contains(key) || !LandHasGrass(at)) continue;
            float ground = pp.z;
            if (tes->GetLandHeight(at, ground) && std::abs(ground - pp.z) < 120.0f) at.z = ground;
            g_landCut[key] = {now, at};
            ++patches;
            if (bursts++ < 2) SpawnBurst({at.x, at.y, at.z + 8.0f}, 5.0f, 4, {kLandClipping});
        }
        // the boomerang sweeps every 45 units of its flight: its ground grass rolls the table every 4th sweep that cut
        // some (a sword swing or a blast: every time), so one throw finds about what a swing or two would
        static int boomRolls = 0;
        const bool roll = kind != kBoomerangKind || (patches > 0 && (boomRolls++ % 4) == 0);
        if (patches > 0 && roll) {
            const int k = ootdrops::Choose(player, ootdrops::kLandGrass);
            if (k >= 0) {
                RE::NiPoint3 at{pp.x + fx * reach * 0.7f, pp.y + fy * reach * 0.7f, pp.z};
                float ground = pp.z;
                if (tes->GetLandHeight(at, ground) && std::abs(ground - pp.z) < 120.0f) at.z = ground;
                ootdrops::Spawn(k, at);
                drops += std::format("{}{} (land grass)", drops.empty() ? "" : ", ", ootdrops::kInfo[k].name);
            }
        }
    }

    if (cut > 0 || patches > 0) CutSound();
    static int logged = 0;
    if (cut > 0 || patches > 0 || (!missed.empty() && logged < 400) || logged < 20) {
        ++logged;
        spdlog::info("grass: {} cut {} plant(s){}{}, {} land grass patch(es){}{}{}", kKinds[kind >= 0 && kind < 7 ? kind : 0],
                     cut, harvested ? std::format(" ({} harvested)", harvested) : std::string(),
                     ownedSkipped ? std::format(", {} owned (crime reported, crop stolen)", ownedSkipped) : std::string(), patches,
                     drops.empty() ? "" : " -> " + drops, cut == 0 && !missed.empty() ? "; not grass near: " + missed : "",
                     cut == 0 && patches == 0 && g_cfg.landGrass && cell && cell->IsExteriorCell() ? " (no grass texture here)" : "");
    }
}

// OoT's attack hitbox went live (plugin.cpp, hitSeq): cut on the next Tick.
void OnHitbox(std::uint8_t kind) {
    if (g_cfg.on) g_pending = kind;
}

// Main thread, every frame (after ootdrops::Tick).
void Tick(RE::PlayerCharacter* player, bool loaded) {
    static bool settings = false;
    if (!settings) {
        settings = true;
        LoadSettings();
    }
    const int pending = g_pending.exchange(-1);
    const bool on = g_cfg.on && player && loaded && g_engaged && g_link.root && !player->IsDead();
    if (!on) {
        RegrowAll(!g_engaged ? "follow off" : "no Link model");
        g_host.reset();
        return;
    }
    if (g_host.get() != g_link.root.get()) {
        for (auto& b : g_bursts) Detach(b.node);
        g_bursts.clear();
        g_host = g_link.root;
    }
    static auto last = Clock::now();
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;

    if (pending >= 0) Swing(player, pending);
    for (auto& q : g_blastQueue) Sweep(player, q.kind, q.at, q.radius, true);
    g_blastQueue.clear();

    const auto pp = player->GetPosition();
    const auto regrow = std::chrono::duration<float>(g_cfg.regrowSeconds);
    for (auto it = g_cut.begin(); it != g_cut.end();) {
        auto r = it->ref.get();
        if (!r || !it->obj || r->Get3D() != it->obj.get()) {  // cell reloaded: a fresh plant stands there
            it = g_cut.erase(it);
            continue;
        }
        const float away = std::hypot(it->pos.x - pp.x, it->pos.y - pp.y);
        if (now - it->when > regrow && away > g_cfg.regrowDistance) {
            it->obj->SetAppCulled(false);
            if (it->markedHarvested) r->formFlags &= ~RE::TESObjectREFR::RecordFlags::kHarvested;
            it = g_cut.erase(it);
            continue;
        }
        it->obj->SetAppCulled(true);
        ++it;
    }
    if (g_cut.size() > 300) {  // keep it bounded: the oldest grows back
        auto& c = g_cut.front();
        if (auto r = c.ref.get(); r && c.obj && r->Get3D() == c.obj.get()) {
            c.obj->SetAppCulled(false);
            if (c.markedHarvested) r->formFlags &= ~RE::TESObjectREFR::RecordFlags::kHarvested;
        }
        g_cut.erase(g_cut.begin());
    }
    for (auto it = g_landCut.begin(); it != g_landCut.end();) {
        const auto& [when, at] = it->second;
        const float away = std::hypot(at.x - pp.x, at.y - pp.y);
        if ((now - when > regrow && away > g_cfg.regrowDistance) || away > 8000.0f) it = g_landCut.erase(it);
        else ++it;
    }
    for (auto it = g_bursts.begin(); it != g_bursts.end();) {
        const float t = std::chrono::duration<float>(now - it->start).count();
        if (!UpdateBurst(*it, dt, t)) {
            Detach(it->node);
            it = g_bursts.erase(it);
        } else {
            ++it;
        }
    }
}

}  // namespace ootgrass
