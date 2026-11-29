// ---- Epona herself: the remake's Epona, called by Epona's Song (user, 2026-11-29: "port epona from the oot remake
// into skyrim, and make epona summonable when playing eponas song in skyrim with the ocarina"; then "change it from
// last ridden horse to epona exclusively") ------------------------------------------------------------------------
// Included by plugin.cpp inside its anonymous namespace, before ocarina.inl (whose Epona's Song calls Summon) and after
// LoadModelCopy / kModelUnits / OrthonormalizeColumns / Ease / HeadingTo and link_voices.inl.
//
// Epona is one Skyrim horse of her own: the first Epona's Song places her (a saddled vanilla horse, INI EponaBaseHorse,
// Skyrim.esm EncHorseSaddledBrown by default) persistently, named "Epona"; her reference is kept in the SKSE co-save
// (record 'EPNA'), so every later song calls that same horse to Link. Only Epona answers the song now: the last
// ridden Skyrim horse no longer comes. If she is gone (deleted, or dead with EponaEssential=0) the song brings a new
// Epona. Skyrim rides her like any horse (and epona_ride.inl's Epona steering applies while following).
//
// Her look is the remake's: meshes\oot\epona\epona.nif (tools/export_epona_nif.py: her model on her own skeleton) hangs
// on the horse's 3D, whose own geometry is hidden every frame, and her bones are posed from
// SKSE\Plugins\OoTBridgeEpona.bin (tools/bake_epona_anims.py: her OoT clips with their own speeds). The gait follows
// how fast the horse really moves: Wait, Move_Gear_1 (walk), _2 (trot), _3 (canter), _Top (gallop), timed to the
// clip's own speed so the hooves don't slide; Move_Back backing up, Wait_Curve_* turning on the spot, Jump_Gear_Top /
// Free_Fall in the air, Move_Swim in water; Appear when the song calls her.
// Her mane, forelock, tail and saddle flaps run the remake's own Havok cloth setup (romfs Phive/Cloth/
// Animal_Horse_Epona_Adult.bphcl -> SKSE\Plugins\OoTBridgeCloth_Epona.json by tools/export_oot_cloth.py --epona),
// through the same solver as Link's clothes (oot_cloth.inl, ootcloth::Run) after her clip pose; the plugin's
// ClothExtraDamping applies too. Offline (tools/cloth_sim_oot.py Epona) the tail settles hanging and sways at a gallop.
//
// Unverified in game when written: PlaceObjectAtMe of a horse NPC from SKSE (oot_magic.inl uses it for statics),
// the co-save round trip, culling the horse's geometry while its skeleton keeps animating (the rider sits on it), and
// the "SaddleBone" node name used for the automatic size fit. The log says which ("epona horse:" lines).

namespace eponahorse {

struct Cfg {
    bool loaded = false;
    bool summon = true;                   // EponaSummon: Epona's Song calls Epona (0: the song does nothing for horses)
    bool model = true;                    // EponaModel: the remake's model on her (0: she looks like the base horse)
    std::uint32_t baseHorse = 0x00023AB2;  // EponaBaseHorse: Skyrim.esm EncHorseSaddledBrown
    std::string name = "Epona";           // EponaName
    float scale = 0.0f;                   // EponaScale: x her real size (0 = fit her saddle to the Skyrim horse's)
    float height = 0.0f;                  // EponaHeight: model raised/lowered, Skyrim units
    float callDistance = 350.0f;          // EponaCallDistance: where she appears from Link, Skyrim units
    bool essential = true;                // EponaEssential: she falls down instead of dying
    bool cloth = true;                    // EponaCloth: OoT's cloth physics on her mane, tail and saddle flaps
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
            if (key == "EponaSummon") g_cfg.summon = std::stoi(value) != 0;
            if (key == "EponaModel") g_cfg.model = std::stoi(value) != 0;
            if (key == "EponaEssential") g_cfg.essential = std::stoi(value) != 0;
            if (key == "EponaCloth") g_cfg.cloth = std::stoi(value) != 0;
            if (key == "EponaBaseHorse") g_cfg.baseHorse = static_cast<std::uint32_t>(std::stoul(value, nullptr, 16));
            if (key == "EponaName" && !value.empty()) g_cfg.name = value;
            if (key == "EponaScale") g_cfg.scale = std::clamp(std::stof(value), 0.0f, 3.0f);
            if (key == "EponaHeight") g_cfg.height = std::clamp(std::stof(value), -200.0f, 200.0f);
            if (key == "EponaCallDistance") g_cfg.callDistance = std::clamp(std::stof(value), 100.0f, 3000.0f);
        } catch (...) {
            spdlog::warn("epona horse: bad INI value {}={}", key, value);
        }
    }
}

const Cfg& C() {
    if (!g_cfg.loaded) LoadSettings();
    return g_cfg;
}

// ---- her clips (OoTBridgeEpona.bin) ----------------------------------------------------------------------------
struct Clip {
    std::string name;
    std::uint32_t frames = 0;
    float fps = 30.0f, speed = 0.0f, turn = 0.0f;  // speed m/s forward, turn rad/s (OoT: + = left)
    std::vector<float> data;                       // frames x bones x 12
    float Duration() const { return frames > 1 ? (frames - 1) / fps : 0.0f; }
};

struct Data {
    std::vector<std::string> bones;
    std::vector<Clip> clips;
    bool loaded = false, failed = false;
    int Find(std::string_view n) const {
        for (std::size_t i = 0; i < clips.size(); ++i)
            if (clips[i].name == n) return static_cast<int>(i);
        return -1;
    }
} g_data;

bool LoadClips() {
    if (g_data.loaded) return true;
    if (g_data.failed) return false;
    auto fail = [](const char* why) {
        g_data.failed = true;
        spdlog::warn("epona horse: {}; she keeps the Skyrim horse's look", why);
        return false;
    };
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeEpona.bin", std::ios::binary);
    if (!f) return fail("SKSE\\Plugins\\OoTBridgeEpona.bin not found");
    char magic[4]{};
    std::uint32_t hdr[3]{};
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (!f || std::memcmp(magic, "EPNA", 4) != 0 || hdr[0] != 1 || hdr[1] == 0 || hdr[1] > 256 || hdr[2] == 0 ||
        hdr[2] > 128)
        return fail("OoTBridgeEpona.bin has an unknown layout");
    const std::uint32_t bones = hdr[1];
    for (std::uint32_t i = 0; i < bones; ++i) {
        char name[33]{};
        f.read(name, 32);
        g_data.bones.emplace_back(name);
    }
    for (std::uint32_t i = 0; i < hdr[2]; ++i) {
        Clip c;
        char name[33]{};
        f.read(name, 32);
        f.read(reinterpret_cast<char*>(&c.frames), 4);
        f.read(reinterpret_cast<char*>(&c.fps), 4);
        f.read(reinterpret_cast<char*>(&c.speed), 4);
        f.read(reinterpret_cast<char*>(&c.turn), 4);
        if (!f || c.frames == 0 || c.frames > 20000 || !(c.fps > 0.0f)) return fail("OoTBridgeEpona.bin is cut short");
        c.name = name;
        c.data.resize(static_cast<std::size_t>(c.frames) * bones * 12);
        f.read(reinterpret_cast<char*>(c.data.data()), static_cast<std::streamsize>(c.data.size() * sizeof(float)));
        if (!f) return fail("OoTBridgeEpona.bin is cut short");
        g_data.clips.push_back(std::move(c));
    }
    g_data.loaded = true;
    spdlog::info("epona horse: {} clips, {} bones loaded", g_data.clips.size(), bones);
    return true;
}

void Sample(const Clip& c, std::size_t bone, float t, bool loop, float out[12]) {
    const std::size_t nb = g_data.bones.size();
    const float last = static_cast<float>(c.frames - 1);
    float ft = std::max(0.0f, t * c.fps);
    ft = loop && last > 0.0f ? std::fmod(ft, last) : std::min(ft, last);
    const auto i0 = static_cast<std::uint32_t>(ft);
    const auto i1 = std::min(i0 + 1, c.frames - 1);
    const float a = ft - static_cast<float>(i0);
    const float* p0 = &c.data[(static_cast<std::size_t>(i0) * nb + bone) * 12];
    const float* p1 = &c.data[(static_cast<std::size_t>(i1) * nb + bone) * 12];
    for (int k = 0; k < 12; ++k) out[k] = p0[k] + (p1[k] - p0[k]) * a;
}

// ---- state ------------------------------------------------------------------------------------------------------
constexpr const char* kNodeName = "OoTBridgeEpona";
constexpr std::uint32_t kRecord = 'EPNA';

struct State {
    RE::FormID formId = 0;               // her reference (co-save)
    RE::NiPointer<RE::NiNode> root;      // our node under the horse's 3D; the model copy hangs under it
    RE::NiPointer<RE::NiNode> host;      // the horse's 3D it is attached to
    RE::NiNode* model = nullptr;         // the NIF copy under root (its joints' model space; owned by root)
    ootcloth::State cloth;               // her mane, tail and saddle flaps (OoT's cloth setup)
    std::vector<RE::NiNode*> nodes;      // per animated bone (g_data.bones order); owned by the model copy
    std::vector<RE::NiTransform> bind;   // their bind locals (a clip that leaves a bone alone)
    std::vector<RE::NiPointer<RE::NiAVObject>> hidden;  // the horse's geometry we culled
    float fitScale = 1.0f;
    bool fitted = false, failed = false;
    int clip = -1, prevClip = -1;
    float t = 0.0f, prevT = 0.0f, blend = 1.0f, rate = 1.0f, prevRate = 1.0f;
    bool loop = true, prevLoop = true;
    bool appearing = false;
    float idleFor = 0.0f, airFor = 0.0f;
    RE::NiPoint3 lastPos;
    float lastYaw = 0.0f, speed = 0.0f, turn = 0.0f;
    bool posValid = false;
} g;

RE::Actor* Get() {
    if (!g.formId) return nullptr;
    auto* a = RE::TESForm::LookupByID<RE::Actor>(g.formId);
    if (!a || a->IsDeleted()) return nullptr;
    return a;
}

bool IsEpona(const RE::Actor* a) { return a && g.formId && a->GetFormID() == g.formId; }

// ---- co-save ----------------------------------------------------------------------------------------------------
void OnSave(SKSE::SerializationInterface* s) {
    if (!g.formId) return;
    if (s->OpenRecord(kRecord, 1)) s->WriteRecordData(&g.formId, sizeof(g.formId));
}

void OnLoad(SKSE::SerializationInterface* s) {
    std::uint32_t type = 0, version = 0, length = 0;
    while (s->GetNextRecordInfo(type, version, length)) {
        if (type != kRecord || version != 1 || length != sizeof(RE::FormID)) continue;
        RE::FormID old = 0, now = 0;
        if (s->ReadRecordData(&old, sizeof(old)) && s->ResolveFormID(old, now)) {
            g.formId = now;
            spdlog::info("epona horse: Epona is {:08X} in this save", now);
        }
    }
}

void OnRevert(SKSE::SerializationInterface*) {
    g.formId = 0;
    g.host.reset();  // the 3D she hung on belongs to the old game
    g.hidden.clear();
    g.posValid = false;
}

void RegisterSerialization() {
    auto* s = SKSE::GetSerializationInterface();
    if (!s) return;
    s->SetUniqueID('OOTB');
    s->SetSaveCallback(OnSave);
    s->SetLoadCallback(OnLoad);
    s->SetRevertCallback(OnRevert);
}

// ---- her model on the horse -------------------------------------------------------------------------------------
void Unhide() {
    for (auto& o : g.hidden)
        if (o) o->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
    g.hidden.clear();
}

void Detach() {
    Unhide();
    if (g.root && g.host) {
        g.host->DetachChild(g.root.get());
        spdlog::info("epona horse: model taken off");
    }
    g.host.reset();
    g.posValid = false;
}

bool Build() {
    auto* model = LoadModelCopy("oot\\epona\\epona.nif");
    if (!model) {
        g.failed = true;
        spdlog::warn("epona horse: meshes\\oot\\epona\\epona.nif not found; she keeps the Skyrim horse's look");
        return false;
    }
    auto* root = RE::NiNode::Create(1);
    root->name = kNodeName;
    root->AttachChild(model, true);
    g.root.reset(root);
    g.nodes.assign(g_data.bones.size(), nullptr);
    g.bind.assign(g_data.bones.size(), RE::NiTransform{});
    int found = 0;
    for (std::size_t i = 0; i < g_data.bones.size(); ++i) {
        auto* o = model->GetObjectByName(g_data.bones[i]);
        g.nodes[i] = o ? o->AsNode() : nullptr;
        if (g.nodes[i]) {
            g.bind[i] = g.nodes[i]->local;
            ++found;
        }
    }
    std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
        if (!o) return;
        o->collisionObject.reset();
        if (auto* n = o->AsNode())
            for (auto& ch : n->GetChildren()) walk(ch.get());
    };
    walk(model);
    g.model = model;
    spdlog::info("epona horse: model built, {}/{} animated bones found", found, g_data.bones.size());
    // her cloth: every joint of the NIF, parents first (depth-first), looked up by name
    std::vector<RE::NiAVObject*> joints;
    std::unordered_map<std::string, int> byName;
    std::function<void(RE::NiNode*)> collect = [&](RE::NiNode* n) {
        for (auto& ch : n->GetChildren()) {
            auto* cn = ch ? ch->AsNode() : nullptr;
            if (!cn) continue;
            byName.emplace(cn->name.c_str(), static_cast<int>(joints.size()));
            joints.push_back(cn);
            collect(cn);
        }
    };
    collect(model);
    if (C().cloth) {
        ootcloth::LoadInto(g.cloth, "Data\\SKSE\\Plugins\\OoTBridgeCloth_Epona.json", "Epona", joints, model,
                           [&byName](const std::string& n) {
                               const auto it = byName.find(n);
                               return it == byName.end() ? -1 : it->second;
                           });
    }
    return true;
}

// The horse's own geometry is culled (never its nodes: Skyrim keeps animating the skeleton the rider sits on). Skyrim
// can re-add parts after a reload, so this runs every frame.
void HideHorse(RE::NiAVObject* o, int depth) {
    if (!o || depth > 64 || o == g.root.get()) return;
    if (o->AsGeometry()) {
        if (!o->GetFlags().any(RE::NiAVObject::Flag::kHidden)) {
            o->GetFlags().set(RE::NiAVObject::Flag::kHidden);
            g.hidden.emplace_back(o);
        }
        return;
    }
    if (auto* n = o->AsNode())
        for (auto& ch : n->GetChildren()) HideHorse(ch.get(), depth + 1);
}

// Her size: her saddle (Saddle_Root, 1.816 m in her bind pose) at the height of the Skyrim horse's SaddleBone, so
// Skyrim's rider sits on her saddle. Measured once per attach; EponaScale > 0 overrides it.
void Fit(RE::NiNode* host) {
    g.fitted = true;
    g.fitScale = 1.0f;
    auto* saddle = host->GetObjectByName("SaddleBone");
    const float hs = host->world.scale > 1e-4f ? host->world.scale : 1.0f;
    if (!saddle) {
        spdlog::info("epona horse: no SaddleBone on the horse; her real size");
        return;
    }
    const float up = (saddle->world.translate.z - host->world.translate.z) / hs;
    const float mine = 1.816f * kModelUnits;
    if (up > 40.0f) g.fitScale = std::clamp(up / mine, 0.6f, 1.5f);
    spdlog::info("epona horse: Skyrim saddle {:.0f} up, hers {:.0f} -> size x{:.2f}", up, mine, g.fitScale);
}

void Play(const char* name, bool loop, float rate = 1.0f, bool keepPhase = false) {
    const int c = g_data.Find(name);
    if (c < 0) return;
    if (c == g.clip && loop == g.loop) {
        g.rate = rate;
        return;
    }
    float phase = 0.0f;
    if (keepPhase && g.clip >= 0) {
        const float d = g_data.clips[g.clip].Duration();
        if (d > 0.0f) phase = std::fmod(g.t, d) / d;
    }
    g.prevClip = g.clip;
    g.prevT = g.t;
    g.prevLoop = g.loop;
    g.prevRate = g.rate;
    g.clip = c;
    g.loop = loop;
    g.rate = rate;
    g.t = phase * g_data.clips[c].Duration();
    g.blend = g.prevClip >= 0 ? 0.0f : 1.0f;
}

bool ClipDone() { return g.clip < 0 || (!g.loop && g.t >= g_data.clips[g.clip].Duration()); }

void ChooseClip(RE::Actor* horse, float dt) {
    const float size = g.fitScale;
    auto natural = [&](const char* n) {
        const int c = g_data.Find(n);
        return c >= 0 ? std::abs(g_data.clips[c].speed) * kModelUnits * size : 1.0f;
    };
    const bool midair = horse->IsInMidair();
    g.airFor = midair ? g.airFor + dt : 0.0f;
    const auto* st = horse->AsActorState();
    const bool swimming = st && st->IsSwimming();

    if (g.appearing) {
        if (!ClipDone() && std::abs(g.speed) < 60.0f) return;
        g.appearing = false;
    }
    if (g.airFor > 0.2f) {
        if (g.speed > 250.0f)
            Play("Jump_Gear_Top", false);
        else
            Play("Free_Fall", true);
        return;
    }
    if (swimming) {
        Play("Move_Swim", true, std::clamp(std::abs(g.speed) / 150.0f, 0.6f, 1.5f));
        return;
    }
    if (g.speed < -10.0f) {
        Play("Move_Back", true, std::clamp(-g.speed / natural("Move_Back"), 0.5f, 2.0f));
        g.idleFor = 0.0f;
        return;
    }
    if (g.speed < 15.0f) {
        if (std::abs(g.turn) > 0.6f) {
            // Skyrim headings grow turning right; her Wait_Curve_L turns left
            Play(g.turn < 0.0f ? "Wait_Curve_L_Loop" : "Wait_Curve_R_Loop", true, std::clamp(std::abs(g.turn) / 0.98f, 0.6f, 2.0f));
            g.idleFor = 0.0f;
            return;
        }
        g.idleFor += dt;
        const char* cur = g.clip >= 0 ? g_data.clips[g.clip].name.c_str() : "";
        if (std::string_view(cur) == "Wait_Shake" && !ClipDone()) return;
        if (g.idleFor > 14.0f) {  // now and then she shakes herself, as she does standing in OoT
            g.idleFor = 0.0f;
            Play("Wait_Shake", false);
            return;
        }
        Play("Wait", true);
        return;
    }
    g.idleFor = 0.0f;
    // the gait whose own speed is nearest (in ratio) to hers, timed so her hooves keep up with the ground
    static const char* kGears[] = {"Move_Gear_1", "Move_Gear_2", "Move_Gear_3", "Move_Gear_Top"};
    const char* best = kGears[0];
    float bestErr = 1e9f;
    for (const char* n : kGears) {
        const float err = std::abs(std::log(std::max(g.speed, 1.0f) / natural(n)));
        if (err < bestErr) {
            bestErr = err;
            best = n;
        }
    }
    Play(best, true, std::clamp(g.speed / natural(best), 0.5f, 1.8f), true);
}

void Pose() {
    if (g.clip < 0) return;
    const auto& cur = g_data.clips[g.clip];
    for (std::size_t b = 0; b < g.nodes.size(); ++b) {
        auto* node = g.nodes[b];
        if (!node) continue;
        float m[12], p[12];
        Sample(cur, b, g.t, g.loop, m);
        if (g.blend < 1.0f && g.prevClip >= 0) {
            Sample(g_data.clips[g.prevClip], b, g.prevT, g.prevLoop, p);
            if (!std::isnan(p[9]) && !std::isnan(m[9]))
                for (int k = 0; k < 12; ++k) m[k] = p[k] + (m[k] - p[k]) * g.blend;
        }
        if (std::isnan(m[9])) {
            node->local = g.bind[b];
            continue;
        }
        OrthonormalizeColumns(m);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) node->local.rotate.entry[r][c] = m[r * 3 + c];
        node->local.translate = {m[9] * kModelUnits, m[10] * kModelUnits, m[11] * kModelUnits};
    }
}

void Frame(RE::PlayerCharacter* player, float dt) {
    auto* horse = Get();
    if (!horse || !player) {
        if (g.host) Detach();
        return;
    }
    if (C().essential) horse->GetActorRuntimeData().boolFlags.set(RE::Actor::BOOL_FLAGS::kEssential);
    auto* obj = horse->Get3D(false);
    auto* host = obj ? obj->AsNode() : nullptr;
    if (!C().model || !host || g.failed || !LoadClips() || (!g.root && !Build())) {
        if (g.host) Detach();
        return;
    }
    if (g.host.get() != host) {
        Detach();
        host->AttachChild(g.root.get(), true);
        g.host.reset(host);
        g.fitted = false;
        spdlog::info("epona horse: the remake's Epona on {:08X}", horse->GetFormID());
    }
    if (!g.fitted) Fit(host);
    HideHorse(host, 0);
    dt = std::clamp(dt, 0.0f, 0.1f);

    // how she really moves (from her reference: whoever drives her, Skyrim's AI, the rider or epona_ride.inl)
    const auto pos = horse->GetPosition();
    const float yaw = horse->GetAngleZ();
    if (g.posValid && dt > 1e-4f) {
        const float dx = pos.x - g.lastPos.x, dy = pos.y - g.lastPos.y;
        float v = std::sqrt(dx * dx + dy * dy) / dt;
        if (v > 3000.0f) v = 0.0f;  // a teleport (the song, a load door)
        if (dx * std::sin(yaw) + dy * std::cos(yaw) < 0.0f) v = -v;
        const float w = ootmap::WrapAngle(yaw - g.lastYaw) / dt;
        g.speed += (v - g.speed) * Ease(dt, 0.12f);
        g.turn += (std::clamp(w, -6.0f, 6.0f) - g.turn) * Ease(dt, 0.15f);
    }
    g.lastPos = pos;
    g.lastYaw = yaw;
    g.posValid = true;

    ChooseClip(horse, dt);
    g.t += dt * g.rate;
    g.prevT += dt * g.prevRate;
    g.blend = std::min(1.0f, g.blend + dt / 0.25f);
    Pose();

    // OoT axes (x left, y up, z forward) -> the horse's frame (x right, y forward, z up), at her size
    const float hs = host->world.scale > 1e-4f ? host->world.scale : 1.0f;
    const float size = C().scale > 0.0f ? C().scale : g.fitScale;
    auto& r = *g.root;
    const float base[3][3] = {{-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) r.local.rotate.entry[i][k] = base[i][k];
    r.local.translate = {0.0f, 0.0f, C().height / hs};
    r.local.scale = size / hs;
    // her hair and saddle flaps after the pose, in world space (so they feel her real movement through Skyrim)
    if (C().cloth && g.cloth.ok && g.model) {
        RE::NiUpdateData update{};
        r.Update(update);  // this frame's placement and pose before the cloth reads them
        ootcloth::Run(g.cloth, g.model, dt);
    }
}

// ---- Epona's Song -----------------------------------------------------------------------------------------------
RE::Actor* Spawn(RE::PlayerCharacter* player) {
    auto* base = RE::TESForm::LookupByID<RE::TESNPC>(C().baseHorse);
    if (!base) {
        spdlog::warn("epona horse: EponaBaseHorse {:08X} is not an NPC record", C().baseHorse);
        return nullptr;
    }
    auto ref = player->PlaceObjectAtMe(base, true);
    auto* a = ref ? ref->As<RE::Actor>() : nullptr;
    if (!a) {
        spdlog::warn("epona horse: placing {:08X} failed", C().baseHorse);
        return nullptr;
    }
    a->SetDisplayName(C().name.c_str(), true);
    g.formId = a->GetFormID();
    spdlog::info("epona horse: Epona placed ({:08X}, from {:08X})", g.formId, C().baseHorse);
    return a;
}

// Epona's Song (adult): Epona comes to Link. Returns false when no Epona can be had (EponaSummon=0, bad base form).
bool Summon(RE::PlayerCharacter* player) {
    if (!C().summon || !player) return false;
    RE::NiPointer<RE::Actor> mount;
    if (player->GetMount(mount) && IsEpona(mount.get())) {
        spdlog::info("epona horse: Epona's Song while riding her");
        PlayLinkVoice("horse_neigh");
        return true;
    }
    auto* ep = Get();
    if (ep && ep->IsDead() && !C().essential) ep = nullptr;  // she died: the song brings a new Epona
    if (ep && ep->IsDead()) ep->Resurrect(false, true);
    if (!ep) ep = Spawn(player);
    if (!ep) return false;
    // beside Link, a little behind, facing him (OoT: she trots up to him)
    const float h = player->GetAngleZ() + 2.2f;
    const auto p = player->GetPosition();
    const float d = C().callDistance;
    if (ep->GetParentCell() != player->GetParentCell() || ep->GetPosition().GetDistance(p) > d * 1.5f) {
        ep->MoveTo(player);
        ep->SetPosition({p.x + std::sin(h) * d, p.y + std::cos(h) * d, p.z + 20.0f}, true);
    }
    ep->SetHeading(HeadingTo(ep->GetPosition(), p));
    g.appearing = true;
    g.posValid = false;
    g.speed = 0.0f;
    Play("Appear", false);
    PlayLinkVoice("horse_neigh");
    spdlog::info("epona horse: Epona's Song: Epona ({:08X}) came to Link", ep->GetFormID());
    return true;
}

}  // namespace eponahorse
