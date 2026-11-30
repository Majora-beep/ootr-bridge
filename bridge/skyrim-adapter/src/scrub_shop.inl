// The wandering Business Scrub's shop, in Skyrim. User, 2026-11-26: "it would be my only way of refilling item counts in
// game, so i would like to implement it, the only thing is i think it would cause issues on the OOT side, as it would
// bring me into the business menu". Included by plugin.cpp inside its anonymous namespace after dialogue_ui.inl (draws
// through the dialogue window) and item_menu.inl (the reader's count writes).
//
// OoT never gets the seed on RT (the item menu writes Empty to OoT's RT and keeps the seed Skyrim-side: other session,
// itemmenu::RtIsScrubSeed), so OoT never starts its scrub event or shop menu. RT with the seed (item_tools) calls
// ootshop::Open(): the scrub's window comes up in the remake's dialogue style with his own lines (SKSE\Plugins\
// OoTBridgeScrubShop.json, tools/export_scrub_shop.py) and the goods as choice buttons. OoT's pad is held meanwhile
// (WantsPad -> hostFlags kWantsPad), like the item menu. D-pad / stick up-down picks, A buys, B leaves.
//   - paid in Skyrim gold (the HUD's rupees)
//   - bundles go to OoT's counts through the reader (itemmenu::RequestAddCount, clamped to Link's bag there); arrows
//     also into Skyrim's arrows (they are the ones used while following)
//   - red / green potion: Skyrim health / magicka full on the spot
//   - leaving after buying something uses up one seed; buying nothing gives it back (as the remake does)

namespace ootshop {

struct Good {
    std::string id, name, line, stock;
    int count = 0, price = 0;
};
struct Data {
    bool tried = false, ok = false;
    std::wstring speaker;
    std::unordered_map<std::string, std::wstring> lines;
    std::vector<Good> goods;
} g_data;

enum class Phase { kClosed, kShopping, kWaiting, kLeaving };
std::atomic<bool> g_open{false};
std::atomic<int> g_nav{0}, g_buys{0}, g_backs{0};
std::atomic<float> g_stickY{0.0f};
std::atomic<bool> g_openRequest{false};
// the seed used up by a visit with a purchase: sent once the reader takes requests again (one request at a time)
int g_seedOwed = 0;
bool g_seedSent = false;

struct State {
    Phase phase = Phase::kClosed;
    int selected = 0;
    std::wstring line;
    std::uint64_t serial = 0;
    std::int64_t lineNs = 0, openNs = 0, leaveAtNs = 0;
    int bought = 0;
    int pendingGood = -1;
    std::int64_t pendingSinceNs = 0;
    bool stickHeld = false;
} s;

constexpr const char* kSeedStock = "ScrubBusinessSeed";  // itemmenu::RequestAddCount name

bool LoadData() {
    g_data.tried = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeScrubShop.json");
    if (!f) {
        spdlog::warn("scrub shop: SKSE\\Plugins\\OoTBridgeScrubShop.json not found; shop off");
        return false;
    }
    try {
        nlohmann::json j;
        f >> j;
        g_data.speaker = ootdialogue::Widen(j.value("speaker", std::string("Business Scrub")).c_str());
        for (auto& [k, v] : j["lines"].items()) g_data.lines[k] = ootdialogue::Widen(v.get<std::string>().c_str());
        for (const auto& gj : j["goods"]) {
            Good gd;
            gd.id = gj.value("id", std::string());
            gd.name = gj.value("name", std::string());
            gd.line = gj.value("line", std::string());
            gd.stock = gj.value("stock", std::string());
            gd.count = gj.value("count", 0);
            gd.price = gj.value("price", 0);
            g_data.goods.push_back(gd);
        }
    } catch (const std::exception& e) {
        spdlog::warn("scrub shop: OoTBridgeScrubShop.json unreadable ({}); shop off", e.what());
        return false;
    }
    g_data.ok = !g_data.goods.empty();
    spdlog::info("scrub shop: {} goods loaded", g_data.goods.size());
    return g_data.ok;
}

std::wstring Line(const char* key) {
    const auto it = g_data.lines.find(key);
    return it != g_data.lines.end() ? it->second : std::wstring();
}

void Say(std::wstring text) {
    if (text == s.line) return;
    s.line = std::move(text);
    ++s.serial;
    s.lineNs = NowNs();
}

std::wstring GoodLine(const Good& gd) {
    std::wstring l = ootdialogue::Widen(gd.line.c_str());
    const std::wstring key = L"{SimpleShop_Price}";
    for (size_t p; (p = l.find(key)) != std::wstring::npos;) l.replace(p, key.size(), std::to_wstring(gd.price));
    return l.empty() ? ootdialogue::Widen(gd.name.c_str()) : l;
}

// item_tools (other session) calls this on RT while the seed is on RT. Main thread or input thread: just a request.
void Open() { g_openRequest = true; }
bool IsOpen() { return g_open.load(); }
bool WantsPad() { return g_open.load(); }

// From InputSink: every pad event while the shop is up is the shop's.
bool OnInput(RE::InputEvent* e) {
    if (!g_open.load() || e->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
    if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {
        auto* t = static_cast<RE::ThumbstickEvent*>(e);
        if (t->IsLeft()) g_stickY = t->yValue;
        return true;
    }
    if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) return true;
    const auto* b = e->AsButtonEvent();
    if (!b || !b->IsDown()) return true;
    switch (b->GetIDCode()) {
        case 0x1: --g_nav; break;       // d-pad up
        case 0x2: ++g_nav; break;       // down
        case 0x1000: ++g_buys; break;   // A
        case 0x2000: ++g_backs; break;  // B
        default: break;
    }
    return true;
}

RE::TESBoundObject* Gold() { return RE::TESForm::LookupByID<RE::TESBoundObject>(0xF); }

// ---- the scrub himself (user, 2026-11-27: "i want the scrub to physically appear") ----
// The remake's model on his own skeleton (meshes\oot\npc\scrub_business.nif, tools/export_scrub_nif.py), posed from his
// own clips (SKSE\Plugins\OoTBridgeScrub.bin, tools/bake_scrub_anims.py). User, 2026-11-29: "he is far too small and
// he does a Tpose when spawned in and stays in that pose": he was a rigid bind-pose model drawn 1 m tall; now he is the
// remake's size (ScrubScale x his model, which the remake draws unscaled) and plays Appear (leaps out of the ground),
// Talk_Wait while you shop, Talk on a new line, Talk_Happy on a sale, Talk_Sad when you're short or full, and
// Disappear (back into the ground) as the shop closes.
// 2026-11-28 ("the scrub merchant model doesnt appear"): alone on the world's scene root he was never drawn (things hung
// under Link's own root - drops, the hookshot's chain, Nayru's crystal - are); now under g_link.root like them, his
// world placement turned into that root's frame every frame. The world root only when Link's model isn't there.
RE::NiPointer<RE::NiNode> g_scrub;
RE::NiPointer<RE::NiNode> g_scrubHost;
RE::NiPoint3 g_scrubAt{};
float g_scrubHeading = 0.0f;
std::int64_t g_scrubSinceNs = 0;
bool g_scrubLeaving = false;

// his clips
struct ScrubClip {
    std::string name;
    std::uint32_t frames = 0;
    float fps = 30.0f;
    std::vector<float> data;  // frames x bones x 12
    float Duration() const { return frames > 1 ? (frames - 1) / fps : 0.0f; }
};
struct ScrubAnims {
    bool tried = false, ok = false;
    std::vector<std::string> bones;
    std::vector<ScrubClip> clips;
    int Find(std::string_view n) const {
        for (std::size_t i = 0; i < clips.size(); ++i)
            if (clips[i].name == n) return static_cast<int>(i);
        return -1;
    }
} g_anims;

bool LoadScrubAnims() {
    if (g_anims.tried) return g_anims.ok;
    g_anims.tried = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeScrub.bin", std::ios::binary);
    if (!f) {
        spdlog::warn("scrub shop: SKSE\\Plugins\\OoTBridgeScrub.bin not found; the scrub stands in his bind pose");
        return false;
    }
    char magic[4]{};
    std::uint32_t hdr[3]{};
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (!f || std::memcmp(magic, "SCRB", 4) != 0 || hdr[0] != 1 || hdr[1] == 0 || hdr[1] > 256 || hdr[2] == 0 ||
        hdr[2] > 64) {
        spdlog::warn("scrub shop: OoTBridgeScrub.bin has an unknown layout");
        return false;
    }
    for (std::uint32_t i = 0; i < hdr[1]; ++i) {
        char name[33]{};
        f.read(name, 32);
        g_anims.bones.emplace_back(name);
    }
    for (std::uint32_t i = 0; i < hdr[2]; ++i) {
        ScrubClip c;
        char name[33]{};
        f.read(name, 32);
        f.read(reinterpret_cast<char*>(&c.frames), 4);
        f.read(reinterpret_cast<char*>(&c.fps), 4);
        if (!f || c.frames == 0 || c.frames > 20000 || !(c.fps > 0.0f)) {
            spdlog::warn("scrub shop: OoTBridgeScrub.bin is cut short");
            g_anims.clips.clear();
            return false;
        }
        c.name = name;
        c.data.resize(static_cast<std::size_t>(c.frames) * hdr[1] * 12);
        f.read(reinterpret_cast<char*>(c.data.data()), static_cast<std::streamsize>(c.data.size() * sizeof(float)));
        if (!f) {
            spdlog::warn("scrub shop: OoTBridgeScrub.bin is cut short");
            g_anims.clips.clear();
            return false;
        }
        g_anims.clips.push_back(std::move(c));
    }
    g_anims.ok = true;
    spdlog::info("scrub shop: {} clips for the scrub, {} bones", g_anims.clips.size(), g_anims.bones.size());
    return true;
}

struct ScrubPlay {
    int clip = -1;
    float t = 0.0f;
    bool loop = false;
    bool Valid() const { return clip >= 0; }
};
struct ScrubPose {
    std::vector<RE::NiNode*> nodes;  // per clip bone (nullptr: not in the model)
    std::vector<RE::NiTransform> bind;
    ScrubPlay cur, prev;
    float fade = 1.0f, fadeTime = 0.0f;
    std::int64_t lastNs = 0;
} g_pose;

void ScrubPlayClip(const char* name, bool loop, float startFrame = 0.0f, float fade = 0.25f) {
    const int i = g_anims.Find(name);
    if (i < 0) return;
    g_pose.prev = g_pose.cur;
    g_pose.cur = {i, startFrame / g_anims.clips[i].fps, loop};
    g_pose.fadeTime = fade;
    g_pose.fade = g_pose.prev.Valid() && fade > 0.0f ? 0.0f : 1.0f;
}

bool ScrubPlaying(const char* name) {
    return g_pose.cur.Valid() && g_anims.clips[g_pose.cur.clip].name == name;
}

// Bone b of a playing clip at its time, interpolated between frames: 12 floats (NaN translation = bind pose).
void ScrubEval(const ScrubPlay& p, std::size_t b, float out[12]) {
    const auto& c = g_anims.clips[p.clip];
    const std::size_t nb = g_anims.bones.size();
    float fr = p.t * c.fps;
    if (p.loop && c.frames > 1) fr = std::fmod(fr, static_cast<float>(c.frames - 1));
    fr = std::clamp(fr, 0.0f, static_cast<float>(c.frames - 1));
    const auto f0 = static_cast<std::size_t>(fr);
    const std::size_t f1 = std::min<std::size_t>(f0 + 1, c.frames - 1);
    const float w = fr - static_cast<float>(f0);
    const float* a = &c.data[(f0 * nb + b) * 12];
    const float* z = &c.data[(f1 * nb + b) * 12];
    for (int k = 0; k < 12; ++k) out[k] = a[k] + (z[k] - a[k]) * w;
}

bool ScrubClipDone(const ScrubPlay& p) {
    return p.Valid() && !p.loop && p.t >= g_anims.clips[p.clip].Duration();
}

void ScrubFindBones() {
    g_pose.nodes.assign(g_anims.bones.size(), nullptr);
    g_pose.bind.assign(g_anims.bones.size(), RE::NiTransform{});
    if (!g_scrub) return;
    int found = 0;
    for (std::size_t i = 0; i < g_anims.bones.size(); ++i) {
        auto* o = g_scrub->GetObjectByName(g_anims.bones[i]);
        g_pose.nodes[i] = o ? o->AsNode() : nullptr;
        if (g_pose.nodes[i]) {
            g_pose.bind[i] = g_pose.nodes[i]->local;
            ++found;
        }
    }
    spdlog::info("scrub shop: {}/{} of the scrub's animated bones found in his model", found, g_anims.bones.size());
}

// The clips advance and pose his bones.
void ScrubAnimate() {
    if (!g_anims.ok || !g_pose.cur.Valid() || g_pose.nodes.empty()) return;
    const auto now = NowNs();
    const float dt = g_pose.lastNs ? std::clamp(static_cast<float>(now - g_pose.lastNs) / 1e9f, 0.0f, 0.1f) : 0.0f;
    g_pose.lastNs = now;
    g_pose.cur.t += dt;
    if (g_pose.prev.Valid()) g_pose.prev.t += dt;
    if (g_pose.fade < 1.0f) g_pose.fade = std::min(1.0f, g_pose.fade + dt / std::max(g_pose.fadeTime, 1e-3f));
    const float w = g_pose.fade < 1.0f ? g_pose.fade * g_pose.fade * (3.0f - 2.0f * g_pose.fade) : 1.0f;
    for (std::size_t b = 0; b < g_pose.nodes.size(); ++b) {
        auto* node = g_pose.nodes[b];
        if (!node) continue;
        float m[12], q[12];
        ScrubEval(g_pose.cur, b, m);
        if (w < 1.0f && g_pose.prev.Valid()) {
            ScrubEval(g_pose.prev, b, q);
            if (!std::isnan(q[9]) && !std::isnan(m[9]))
                for (int k = 0; k < 12; ++k) m[k] = q[k] + (m[k] - q[k]) * w;
        }
        if (std::isnan(m[9])) {
            node->local = g_pose.bind[b];
            continue;
        }
        OrthonormalizeColumns(m);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) node->local.rotate.entry[r][c] = m[r * 3 + c];
        node->local.translate = {m[9] * kModelUnits, m[10] * kModelUnits, m[11] * kModelUnits};
    }
}

// What he does next: Appear hands over to Talk_Wait as he lands from his leap (frame 44 of 70: the clip then settles him
// back into his flower, which Skyrim doesn't have); a one-off talk clip goes back to Talk_Wait when it ends.
void ScrubDirect() {
    if (!g_anims.ok || !g_pose.cur.Valid() || g_scrubLeaving) return;
    if (ScrubPlaying("Appear")) {
        if (g_pose.cur.t >= 44.0f / 30.0f) ScrubPlayClip("Talk_Wait", true, 0.0f, 0.3f);
    } else if (ScrubClipDone(g_pose.cur)) {
        ScrubPlayClip("Talk_Wait", true, 0.0f, 0.3f);
    }
}

// The shop's moments: a new line (Talk), a sale (Talk_Happy), short of gold or a full bag (Talk_Sad).
void ScrubReact(const char* clip) {
    if (!g_scrub || g_scrubLeaving || !g_anims.ok || ScrubPlaying("Appear")) return;
    if (std::string_view(clip) == "Talk" && !ScrubPlaying("Talk_Wait")) return;  // a reaction is still playing
    ScrubPlayClip(clip, false, 0.0f, 0.2f);
}

// drop: metres he is sunk below where he stands (his leaves rise out of the ground before his leap; he sinks away after
// his dive)
void PlaceScrub(float drop) {
    if (!g_scrub) return;
    const float unitsPerMetre = g_settings.scale;  // world units per OoT metre (Link's own scale)
    const float size = g_settings.scrubScale;
    const float scale = size * unitsPerMetre / kModelUnits;
    // model space (OoT: x, y up, z front) -> Skyrim (x -> -x, y -> z, z -> y), then turned to face Link
    const float h = g_scrubHeading, c = std::cos(h), sn = std::sin(h);
    RE::NiMatrix3 conv;
    conv.entry[0][0] = -1.0f; conv.entry[0][1] = 0.0f; conv.entry[0][2] = 0.0f;
    conv.entry[1][0] = 0.0f;  conv.entry[1][1] = 0.0f; conv.entry[1][2] = 1.0f;
    conv.entry[2][0] = 0.0f;  conv.entry[2][1] = 1.0f; conv.entry[2][2] = 0.0f;
    RE::NiMatrix3 yaw;  // +Y (his front after conv) -> heading h
    yaw.entry[0][0] = c;    yaw.entry[0][1] = sn;  yaw.entry[0][2] = 0.0f;
    yaw.entry[1][0] = -sn;  yaw.entry[1][1] = c;   yaw.entry[1][2] = 0.0f;
    yaw.entry[2][0] = 0.0f; yaw.entry[2][1] = 0.0f; yaw.entry[2][2] = 1.0f;
    const RE::NiPoint3 at = g_scrubAt + RE::NiPoint3{0.0f, 0.0f, -drop * size * unitsPerMetre};
    // the world placement (turn, scale, position) in the host's frame
    const RE::NiTransform hw = g_scrubHost ? g_scrubHost->world : RE::NiTransform{};
    const float hs = hw.scale > 1e-6f ? hw.scale : 1.0f;
    const RE::NiMatrix3 hrT = hw.rotate.Transpose();
    g_scrub->local.rotate = hrT * (yaw * conv);
    g_scrub->local.scale = scale / hs;
    g_scrub->local.translate = (hrT * (at - hw.translate)) / hs;
    RE::NiUpdateData update{};
    g_scrub->Update(update);
}

RE::NiNode* ScrubHost() {
    if (g_link.root) return g_link.root.get();
    return RE::Main::WorldRootNode();
}

constexpr float kLeafRise = 1.0f;  // s: his leaves come up out of the ground (Appear holds him under it this long)
constexpr float kSinkAway = 0.4f;  // s: after Disappear, down out of sight
constexpr float kBuried = 1.0f;    // m: how far below (his leaf tips sit ~0.8 m above his feet while he's in the ground)

void ShowScrub(RE::PlayerCharacter* player) {
    auto* world = ScrubHost();
    if (!world || g_scrub) return;
    auto* node = LoadModelCopy("oot\\npc\\scrub_business.nif");  // relative to Data\meshes
    if (!node) {
        spdlog::warn("scrub shop: meshes\\oot\\npc\\scrub_business.nif not loaded; the shop opens without him");
        return;
    }
    g_scrub.reset(node);
    node->name = "OoTBridgeScrub";
    const float h = player->GetAngleZ();
    const float dist = g_settings.scrubDistance * g_settings.scale;
    const auto p = player->GetPosition();
    g_scrubAt = {p.x + std::sin(h) * dist, p.y + std::cos(h) * dist, p.z};
    g_scrubHeading = h + 3.14159265f;  // facing Link
    g_scrubSinceNs = NowNs();
    g_scrubLeaving = false;
    world->AttachChild(node, true);
    g_scrubHost.reset(world);
    g_pose = ScrubPose{};
    if (LoadScrubAnims()) {
        ScrubFindBones();
        ScrubPlayClip("Appear", false, 0.0f, 0.0f);
        ScrubAnimate();
    }
    PlaceScrub(kBuried);
    spdlog::info("scrub shop: the scrub pops up in front of Link (under {}, x{:.2f} his size, {})",
                 g_link.root ? "Link's model" : "the world root", g_settings.scrubScale,
                 g_anims.ok ? "animated" : "bind pose");
}

void RemoveScrub() {
    if (!g_scrub) return;
    if (g_scrubHost) g_scrubHost->DetachChild(g_scrub.get());
    g_scrub.reset();
    g_scrubHost.reset();
    g_pose = ScrubPose{};
}

void UpdateScrub() {
    if (!g_scrub) return;
    if (auto* host = ScrubHost(); host && host != g_scrubHost.get()) {  // Link's model rebuilt (age switch)
        if (g_scrubHost) g_scrubHost->DetachChild(g_scrub.get());
        host->AttachChild(g_scrub.get(), true);
        g_scrubHost.reset(host);
    }
    const float t = static_cast<float>(NowNs() - g_scrubSinceNs) / 1e9f;
    auto smooth = [](float x) {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    };
    ScrubDirect();
    ScrubAnimate();
    if (g_scrubLeaving) {
        // Disappear dives him back under (or, with no clips, he just sinks); then down out of sight and gone
        const float dive = g_anims.ok ? (42.0f - 9.0f) / 30.0f : 0.0f;
        if (t >= dive + kSinkAway) {
            RemoveScrub();
            return;
        }
        PlaceScrub(t <= dive ? 0.0f : kBuried * smooth((t - dive) / kSinkAway));
        return;
    }
    PlaceScrub(g_anims.ok ? kBuried * (1.0f - smooth(t / kLeafRise)) : kBuried * (1.0f - smooth(t / 0.35f)));
}

void Close(const char* why) {
    s.phase = Phase::kClosed;
    if (g_scrub && !g_scrubLeaving) {  // he dives back into the ground (Disappear from the start of its leap)
        g_scrubLeaving = true;
        g_scrubSinceNs = NowNs();
        ScrubPlayClip("Disappear", false, 9.0f, 0.2f);
    }
    g_open = false;
    if (s.bought > 0) ++g_seedOwed;  // the seed is used up only when something was bought (sent from Tick)
    {
        std::lock_guard lock(ootdialogue::g_mutex);
        ootdialogue::g_snap = {};  // the window goes
    }
    g_dialogueWanted = false;
    spdlog::info("scrub shop: closed ({}), {} bought", why, s.bought);
}

// Skyrim-side effects of a good and the gold, once OoT's count is in (or at once for potions).
void Deliver(RE::PlayerCharacter* player, const Good& gd) {
    if (auto* gold = Gold()) player->RemoveItem(gold, gd.price, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    auto* av = player->AsActorValueOwner();
    if (gd.id == "red" && av) {
        av->RestoreActorValue(RE::ActorValue::kHealth, 100000.0f);
    } else if (gd.id == "green" && av) {
        av->RestoreActorValue(RE::ActorValue::kMagicka, 100000.0f);
    } else if (gd.id == "arrows") {
        RE::TESBoundObject* ammo = player->GetCurrentAmmo();
        if (!ammo) ammo = RE::TESForm::LookupByID<RE::TESBoundObject>(0x1397D);  // Iron Arrow
        if (ammo) player->AddObjectToContainer(ammo, nullptr, gd.count, nullptr);
    }
    ++s.bought;
    Say(Line("thanks"));
    ScrubReact("Talk_Happy");
    spdlog::info("scrub shop: sold {} for {} gold", gd.name, gd.price);
}

void Buy(RE::PlayerCharacter* player, int idx) {
    const auto& gd = g_data.goods[idx];
    if (player->GetGoldAmount() < gd.price) {
        Say(Line("short"));
        ScrubReact("Talk_Sad");
        return;
    }
    if (gd.stock.empty()) {  // potions: Skyrim only
        Deliver(player, gd);
        return;
    }
    if (!itemmenu::RequestAddCount(gd.stock.c_str(), gd.count)) {
        Say(Line("full"));
        ScrubReact("Talk_Sad");
        spdlog::info("scrub shop: {}: the reader didn't take the request", gd.name);
        return;
    }
    s.phase = Phase::kWaiting;
    s.pendingGood = idx;
    s.pendingSinceNs = NowNs();
}

void Publish() {
    std::lock_guard lock(ootdialogue::g_mutex);
    auto& d = ootdialogue::g_snap;
    d.open = true;
    d.takeover = true;
    d.speaker = g_data.speaker;
    if (d.lineSerial != s.serial + 1000000) {  // own serial range, apart from Skyrim dialogue's
        d.lineSerial = s.serial + 1000000;
        d.line = s.line;
        d.lineStartNs = s.lineNs;
    }
    d.topics.clear();
    if (s.phase != Phase::kLeaving) {
        for (const auto& gd : g_data.goods) d.topics.push_back(ootdialogue::Widen(gd.name.c_str()) + L"  -  " + std::to_wstring(gd.price));
        d.topics.push_back(L"Done");
    }
    d.selected = s.selected;
    d.topicsVisible = s.phase == Phase::kShopping;
    if (d.openNs == 0) d.openNs = s.openNs;
}

// Main thread, every frame, after ootdialogue::Tick.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!itemtools::g_openScrubShop) itemtools::g_openScrubShop = &Open;  // item_tools calls it on RT with the seed
    if (g_openRequest.exchange(false) && s.phase == Phase::kClosed) {
        if (!g_data.tried) LoadData();
        auto* ui = RE::UI::GetSingleton();
        if (!g_data.ok || !player || !loaded || !g_engaged || (ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME))) {
            spdlog::info("scrub shop: not opened (data {}, following {})", g_data.ok, g_engaged);
        } else {
            s = State{};
            s.phase = Phase::kShopping;
            s.openNs = NowNs();
            static bool first = true;
            Say(first && !Line("arrive_first").empty() ? Line("arrive_first") : Line("arrive"));
            first = false;
            g_nav = g_buys = g_backs = 0;
            g_open = true;
            PlayLinkVoice("nut_throw");  // the seed is thrown
            ShowScrub(player);
            spdlog::info("scrub shop: opened ({} gold)", player->GetGoldAmount());
        }
    }
    UpdateScrub();
    if (s.phase == Phase::kClosed) {
        if (g_seedSent) {
            int left = 0;
            const int r = itemmenu::AddCountAck(left);
            if (r != 2) {
                g_seedSent = false;
                if (r == 1) {
                    --g_seedOwed;
                    spdlog::info("scrub shop: one seed used, {} left", left);
                } else {
                    g_seedOwed = 0;  // refused or failed: don't keep trying
                    spdlog::info("scrub shop: the seed couldn't be taken ({})", r);
                }
            }
        } else if (g_seedOwed > 0 && itemmenu::RequestAddCount(kSeedStock, -1)) {
            g_seedSent = true;
        }
        return;
    }
    if (!player || !loaded || !g_engaged) {
        Close(!g_engaged ? "follow off" : "not loaded");
        return;
    }
    const int n = static_cast<int>(g_data.goods.size()) + 1;  // + Done
    // stick: one step per push
    const float sy = g_stickY.load();
    if (std::abs(sy) > 0.6f) {
        if (!s.stickHeld) g_nav += sy > 0 ? -1 : 1;
        s.stickHeld = true;
    } else if (std::abs(sy) < 0.3f) {
        s.stickHeld = false;
    }
    if (s.phase == Phase::kShopping) {
        if (const int dn = g_nav.exchange(0)) {
            s.selected = ((s.selected + dn) % n + n) % n;
            Say(s.selected < n - 1 ? GoodLine(g_data.goods[s.selected]) : Line(s.bought ? "anything_else" : "arrive"));
            ScrubReact("Talk");
        }
        if (g_backs.exchange(0) > 0) {
            s.phase = Phase::kLeaving;
            Say(Line(s.bought ? "bye_bought" : "bye_none"));
            s.leaveAtNs = NowNs() + 2'500'000'000LL;
        } else if (g_buys.exchange(0) > 0) {
            if (s.selected == n - 1) {
                s.phase = Phase::kLeaving;
                Say(Line(s.bought ? "bye_bought" : "bye_none"));
                s.leaveAtNs = NowNs() + 2'500'000'000LL;
            } else {
                Buy(player, s.selected);
            }
        }
    } else if (s.phase == Phase::kWaiting) {
        g_nav = g_buys = g_backs = 0;
        int newCount = 0;
        const int r = itemmenu::AddCountAck(newCount);
        if (r == 1) {
            spdlog::info("scrub shop: OoT's count is now {}", newCount);
            Deliver(player, g_data.goods[s.pendingGood]);
            s.phase = Phase::kShopping;
        } else if (r == 0 || r == -1 || NowNs() - s.pendingSinceNs > 3'000'000'000LL) {
            Say(Line("full"));
            ScrubReact("Talk_Sad");
            spdlog::info("scrub shop: {} not added ({})", g_data.goods[s.pendingGood].name,
                         r == 0 ? "bag full" : r == -1 ? "write failed" : "no answer from the reader");
            s.phase = Phase::kShopping;
        }
    } else if (s.phase == Phase::kLeaving) {
        g_nav = g_buys = g_backs = 0;
        if (NowNs() >= s.leaveAtNs) {
            Close(s.bought ? "done" : "nothing bought");
            return;
        }
    }
    Publish();
    g_dialogueWanted = true;
}

}  // namespace ootshop
