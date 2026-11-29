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
// The remake's model (meshes\oot\npc\scrub_business.nif, tools/export_scrub_nif.py: bind pose, arms lowered) on the
// world's scene root - not on the player's 3D, where the body hiding would cull him: in front of Link, facing him,
// popping up out of the ground as the shop opens and sinking back when it closes (as the remake's scrub does).
RE::NiPointer<RE::NiNode> g_scrub;
// 2026-11-28 ("the scrub merchant model doesnt appear"): alone on the world's scene root he was never drawn (things hung
// under Link's own root - drops, the hookshot's chain, Nayru's crystal - are); now under g_link.root like them, his
// world placement turned into that root's frame every frame. The world root only when Link's model isn't there.
RE::NiPointer<RE::NiNode> g_scrubHost;
RE::NiPoint3 g_scrubAt{};
float g_scrubHeading = 0.0f;
std::int64_t g_scrubSinceNs = 0;
bool g_scrubLeaving = false;
constexpr float kScrubModelHeight = 2.684f;  // metres, the exported model (leaf top)

void PlaceScrub(float rise) {
    if (!g_scrub) return;
    const float unitsPerMetre = g_settings.scale;  // world units per OoT metre (Link's own scale)
    const float scale = g_settings.scrubHeight / kScrubModelHeight * unitsPerMetre / kModelUnits;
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
    const float height = g_settings.scrubHeight * unitsPerMetre;
    const RE::NiPoint3 at = g_scrubAt + RE::NiPoint3{0.0f, 0.0f, -height * (1.0f - rise)};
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
    PlaceScrub(0.0f);
    spdlog::info("scrub shop: the scrub pops up in front of Link (under {})", g_link.root ? "Link's model" : "the world root");
}

void RemoveScrub() {
    if (!g_scrub) return;
    if (g_scrubHost) g_scrubHost->DetachChild(g_scrub.get());
    g_scrub.reset();
    g_scrubHost.reset();
}

void UpdateScrub() {
    if (!g_scrub) return;
    if (auto* host = ScrubHost(); host && host != g_scrubHost.get()) {  // Link's model rebuilt (age switch)
        if (g_scrubHost) g_scrubHost->DetachChild(g_scrub.get());
        host->AttachChild(g_scrub.get(), true);
        g_scrubHost.reset(host);
    }
    const float t = static_cast<float>(NowNs() - g_scrubSinceNs) / 1e9f;
    constexpr float kRise = 0.35f, kSink = 0.3f;
    if (g_scrubLeaving) {
        if (t >= kSink) {
            RemoveScrub();
            return;
        }
        PlaceScrub(1.0f - t / kSink);
        return;
    }
    float rise = std::clamp(t / kRise, 0.0f, 1.0f);
    rise = rise * rise * (3.0f - 2.0f * rise);
    const float bob = rise >= 1.0f ? 0.02f * std::sin(t * 3.0f) : 0.0f;
    PlaceScrub(rise + bob);
}

void Close(const char* why) {
    s.phase = Phase::kClosed;
    if (g_scrub && !g_scrubLeaving) {  // he sinks back into the ground
        g_scrubLeaving = true;
        g_scrubSinceNs = NowNs();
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
    spdlog::info("scrub shop: sold {} for {} gold", gd.name, gd.price);
}

void Buy(RE::PlayerCharacter* player, int idx) {
    const auto& gd = g_data.goods[idx];
    if (player->GetGoldAmount() < gd.price) {
        Say(Line("short"));
        return;
    }
    if (gd.stock.empty()) {  // potions: Skyrim only
        Deliver(player, gd);
        return;
    }
    if (!itemmenu::RequestAddCount(gd.stock.c_str(), gd.count)) {
        Say(Line("full"));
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
