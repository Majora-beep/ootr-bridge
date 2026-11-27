// OoT item menu in Skyrim (user, 2026-11-25: switching OoT items from Skyrim "as fast and as easily as i can in OOT",
// "perhaps a seperate menu mimicking oot"; adult Link can't use child items). Included by plugin.cpp after
// hearts_hud.inl (draws through its overlay hook) inside the anonymous namespace.
//
// Hold Back (MenuButton) for ItemMenuHoldMs while following: a 6 x 4 grid like OoT's item screen, from the reader's
// ItemWatch (Local\OoTBridge_Items_v1, bridge/protocol/include/ootbridge/items.h): Link's items with counts, greyed
// when his age can't use them, the RT item marked. D-pad or left stick moves, A puts the item on RT (the reader writes
// OoT's RT item flag, docs/ITEMS.md), B or Back closes. A tap of Back still opens Skyrim's menu. While the grid is up,
// OoT's input is held (kWantsPad) and Skyrim refuses the pad, so the buttons only drive the grid.
// Sprites: textures\oot\items\icons.dds + text.dds, SKSE\Plugins\OoTBridgeItemMenu.txt (tools/make_item_menu.py).
// ootbridge/items.h is included at the top of plugin.cpp (outside the anonymous namespace).

namespace thuum {  // src/thuum_menu.inl: the Thu'um page (Skyrim shouts and powers on RT)
void Refresh(RE::PlayerCharacter* p);
void Tick(RE::PlayerCharacter* p, int dx, int dy, bool select);
void Draw(DirectX::SpriteBatch& batch, ID3D11Device* device, float W, float H);
bool OnRt();
void ClearRt(const char* why);
void RtDown(RE::PlayerCharacter* p);
void RtUp(RE::PlayerCharacter* p);
}

namespace itemmenu {

// The Business Scrub seed is on RT on the Skyrim side only (OoT's RT holds Empty meanwhile); scrub_shop.inl opens on RT.
bool g_rtScrubSeed = false;
bool RtIsScrubSeed() { return g_rtScrubSeed; }
// The Ocarina, likewise Skyrim-side only (OoT's RT enum has none; the songs are played in Skyrim: ocarina.inl).
bool g_rtOcarina = false;
bool RtIsOcarina() { return g_rtOcarina; }
using Microsoft::WRL::ComPtr;

// Skyrim's own potions (user, 2026-11-27: "add skyrim health and magicka potions to that menu"): two cells after OoT's
// grid, shown with OoT's Red Potion (health) and Green Potion (magicka) bottles and the number the player carries.
// Skyrim-side only like the Ocarina (OoT's RT holds Empty); RT drinks the potion that best covers what's missing
// (item_tools.inl's g_skyrimRt hook, set up from ocarina.inl, which is included after item_tools.inl).
constexpr int kPotionCells = 2;
std::atomic<int> g_rtPotion{0};  // 0 none, 1 health, 2 magicka
std::atomic<int> g_potionCount[3]{};
constexpr const char* kPotionIcon[3] = {"", "Item_Bottle_RedPotion", "Item_Bottle_GreenPotion"};
constexpr const char* kPotionLabel[3] = {"", "label #potion_health", "label #potion_magicka"};
int RtPotion() { return g_rtPotion.load(); }
int PotionCount(int kind) { return kind == 1 || kind == 2 ? g_potionCount[kind].load() : 0; }
RE::ActorValue PotionAv(int kind) { return kind == 1 ? RE::ActorValue::kHealth : RE::ActorValue::kMagicka; }

// How much of av the potion gives back (0: not a restore potion for it): a beneficial value change, not a fortify.
float RestoreAmount(RE::AlchemyItem* a, RE::ActorValue av) {
    if (!a || a->IsFood() || a->IsPoison()) return 0.0f;
    float best = 0.0f;
    for (auto* eff : a->effects) {
        auto* m = eff ? eff->baseEffect : nullptr;
        if (!m || m->IsDetrimental() || m->data.primaryAV != av) continue;
        if (m->GetArchetype() != RE::EffectArchetypes::ArchetypeID::kValueModifier) continue;
        if (m->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kRecover)) continue;  // a fortify
        best = std::max(best, eff->effectItem.magnitude * std::max(1.0f, static_cast<float>(eff->effectItem.duration)));
    }
    return best;
}

// The player's potions of a kind: how many in all, and the one to drink for `missing` (the weakest that covers it,
// else the strongest).
RE::AlchemyItem* FindPotion(RE::PlayerCharacter* p, int kind, float missing, int& total) {
    total = 0;
    RE::AlchemyItem *cover = nullptr, *strongest = nullptr;
    float coverAmt = 0.0f, strongAmt = 0.0f;
    const auto av = PotionAv(kind);
    auto inv = p->GetInventory([](RE::TESBoundObject& o) { return o.Is(RE::FormType::AlchemyItem); });
    for (auto& [obj, data] : inv) {
        if (data.first <= 0 || !obj) continue;
        auto* a = obj->As<RE::AlchemyItem>();
        const float amt = RestoreAmount(a, av);
        if (amt <= 0.0f) continue;
        total += data.first;
        if (amt >= missing && (!cover || amt < coverAmt)) {
            cover = a;
            coverAmt = amt;
        }
        if (!strongest || amt > strongAmt) {
            strongest = a;
            strongAmt = amt;
        }
    }
    return cover ? cover : strongest;
}

float Missing(RE::PlayerCharacter* p, RE::ActorValue av) {
    return std::max(0.0f, p->GetActorValueMax(av) - p->AsActorValueOwner()->GetActorValue(av));
}

// Counts for the grid and the HUD (main thread, every 0.5 s).
void RefreshPotions(RE::PlayerCharacter* p) {
    static Clock::time_point last{};
    const auto now = Clock::now();
    if (!p || now - last < std::chrono::milliseconds(500)) return;
    last = now;
    for (int k = 1; k <= 2; ++k) {
        int total = 0;
        FindPotion(p, k, 0.0f, total);
        g_potionCount[k] = total;
    }
}

// RT with a potion on it (item_tools.inl, through g_skyrimRt): drink one, as Skyrim's own favourites would.
void DrinkPotion(RE::PlayerCharacter* p) {
    const int kind = g_rtPotion.load();
    if (!p || !kind) return;
    const auto av = PotionAv(kind);
    const float missing = Missing(p, av);
    int total = 0;
    auto* a = FindPotion(p, kind, missing, total);
    if (!a) {
        RE::SendHUDMessage::ShowHUDMessage(kind == 1 ? "No health potions" : "No magicka potions", nullptr, false);
        spdlog::info("item menu: RT with {} potions on it, but the player has none", kind == 1 ? "health" : "magicka");
        return;
    }
    RE::ActorEquipManager::GetSingleton()->EquipObject(p, a);
    g_potionCount[kind] = std::max(0, total - 1);
    spdlog::info("item menu: RT -> drank {} ({:.0f} {} missing; {} left)", a->GetName(), missing,
                 kind == 1 ? "health" : "magicka", total - 1);
}

ootbridge::ItemsBlock* g_items = nullptr;

ootbridge::ItemsBlock* MapItems() {
    if (g_items) return g_items;
    static Clock::time_point lastTry{};
    const auto now = Clock::now();
    if (now - lastTry < std::chrono::seconds(2)) return nullptr;
    lastTry = now;
    HANDLE h = ::OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, ootbridge::kItemsMappingName);
    if (!h) return nullptr;
    void* view = ::MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ootbridge::ItemsBlock));
    if (!view) {
        ::CloseHandle(h);
        return nullptr;
    }
    auto* b = static_cast<ootbridge::ItemsBlock*>(view);
    if (b->magic != ootbridge::kItemsMagic || b->version != ootbridge::kItemsVersion) {
        spdlog::warn("item menu: Local\\OoTBridge_Items_v1 has an unknown layout (magic {:#x}, version {})", b->magic,
                     b->version);
        ::UnmapViewOfFile(view);
        ::CloseHandle(h);
        return nullptr;
    }
    spdlog::info("item menu: reader's item block mapped");
    g_items = b;
    return b;
}

// Consistent copy of the reader's part (seqlock); false if it is being written all the time or not valid.
bool Snapshot(ootbridge::ItemsBlock& out) {
    auto* b = g_items;
    if (!b) return false;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const auto before = b->seq.load(std::memory_order_acquire);
        if (before & 1u) continue;
        std::memcpy(static_cast<void*>(&out), static_cast<const void*>(b), offsetof(ootbridge::ItemsBlock, requestSeq));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (b->seq.load(std::memory_order_relaxed) == before) return out.valid != 0;
    }
    return false;
}

// ---- state shared between the input sink, the main thread and the render thread ----
std::atomic<bool> open{false};
std::atomic<int> cursor{0};
std::atomic<int> notice{0};              // 0 none, 1 adult can't, 2 child can't, 3 not found yet
std::atomic<long long> noticeUntilNs{0};
std::atomic<long long> backDownNs{0};    // Back held since (0 = up)
std::atomic<bool> backFired{false};      // this hold already opened the grid
std::atomic<int> navX{0}, navY{0};       // d-pad steps not handled yet
std::atomic<int> selects{0}, closes{0};
std::atomic<int> page{0};       // 0 OoT's items, 1 the Thu'um (Skyrim shouts and powers; LB / RB flips)
std::atomic<int> pageFlips{0};
std::atomic<float> stickX{0.0f}, stickY{0.0f};

long long NowNsI() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

// From InputSink, for every input event. Returns true when the event was the menu's (the sink then skips it).
bool OnInput(RE::InputEvent* e) {
    if (e->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
    if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {
        if (!open.load()) return false;
        auto* t = static_cast<RE::ThumbstickEvent*>(e);
        if (t->IsLeft()) {
            stickX = t->xValue;
            stickY = t->yValue;
        }
        return true;
    }
    if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) return false;
    const auto* b = e->AsButtonEvent();
    if (!b) return false;
    const auto code = b->GetIDCode();
    if (g_settings.menuButton && code == g_settings.menuButton) {
        if (b->IsDown() || b->IsUp()) {  // diagnostic (2026-11-26: "the menu didnt work", and no Back was logged)
            spdlog::info("item menu: MenuButton {:#x} {} (held {:.2f} s, grid {}, following {}, OoT has pad {})", code,
                         b->IsDown() ? "down" : "up", b->HeldDuration(), open.load() ? "open" : "closed", g_engaged,
                         g_ootHasPad);
        }
        if (open.load()) {
            if (b->IsDown()) ++closes;
            if (b->IsUp()) backDownNs = 0;
            return true;
        }
        if (!g_settings.itemMenu) {  // no grid: Back is Skyrim's menu on press, as before
            if (b->IsDown()) g_menuPressed = true;
            return true;
        }
        if (b->IsDown()) {
            backDownNs = NowNsI();
            backFired = false;
        } else if (b->IsUp()) {
            if (!backFired.load() && backDownNs.load() != 0) g_menuPressed = true;  // a tap: Skyrim's menu
            backDownNs = 0;
        }
        return true;
    }
    if (!open.load()) return false;
    if (b->IsDown()) {
        switch (code) {
            case 0x1: --navY; break;     // d-pad up
            case 0x2: ++navY; break;     // down
            case 0x4: --navX; break;     // left
            case 0x8: ++navX; break;     // right
            case 0x1000: ++selects; break;  // A
            case 0x2000: ++closes; break;   // B
            case 0x100:                     // LB
            case 0x200: ++pageFlips; break; // RB: the other page
            default: break;
        }
    }
    return true;  // every pad button belongs to the grid while it is up
}

// ---- main thread ----
struct Pending {
    std::uint32_t seq = 0;
    Clock::time_point at{};
    std::string value;
} g_pending;

void Close(const char* why) {
    if (open.exchange(false)) {
        spdlog::info("item menu: closed ({})", why);
    }
    g_overlayWanted = false;
    stickX = 0.0f;
    stickY = 0.0f;
}

bool WantsPad() { return open.load(); }

// OoT's RT emptied (an item that lives on the Skyrim side only: the Business Scrub seed, a shout or power).
void RequestEmptyRt(const char* why) {
    auto* b = g_items;
    if (!b) return;
    std::memset(b->requestValue, 0, sizeof(b->requestValue));
    std::memcpy(b->requestValue, "Empty", 5);
    const auto seq = b->requestSeq.load() + 1;
    b->requestSeq.store(seq, std::memory_order_release);
    g_pending = {seq, Clock::now(), std::string("Empty (") + why + " on Skyrim's RT)"};
}

void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (g_engaged && loaded) RefreshPotions(player);
    auto* b = MapItems();
    ootbridge::ItemsBlock snap{};
    const bool have = b && Snapshot(snap);
    const long long now = NowNsI();

    // Hold Back -> open
    const long long down = backDownNs.load();
    if (!open.load() && down != 0 && !backFired.load() &&
        now - down >= static_cast<long long>(g_settings.itemMenuHoldMs) * 1000000LL) {
        backFired = true;
        if (!g_engaged || !g_ootHasPad || !loaded || !player) {
            // not following: a long Back is just Skyrim's (no message in normal Skyrim play)
            spdlog::info("item menu: Back held, but not opened (following {}, OoT has pad {}, loaded {})", g_engaged,
                         g_ootHasPad, loaded);
        } else if (!have) {
            spdlog::info("item menu: Back held, but the reader's item data isn't there");
            RE::SendHUDMessage::ShowHUDMessage("OoT Bridge: OoT's items aren't available (restart the reader)", nullptr, false);
        } else {
            int c = 0;
            for (std::uint32_t i = 0; i < snap.slotCount; ++i) {
                if (std::strcmp(snap.slots[i].value, snap.rtValue) == 0 && snap.slots[i].value[0]) {
                    c = static_cast<int>(i);
                    break;
                }
            }
            if (const int k = g_rtPotion.load()) c = static_cast<int>(snap.slotCount) + k - 1;
            cursor = c;
            navX = navY = selects = closes = pageFlips = 0;
            page = 0;
            notice = 0;
            open = true;
            g_overlayWanted = true;
            spdlog::info("item menu: opened (RT has {})", snap.rtValue);
        }
    }
    if (!open.load()) return;

    if (!g_engaged || !loaded || !player || !have || SkyrimMenuWantsPad()) {
        Close(!g_engaged ? "follow off" : !loaded ? "game paused / loading" : !have ? "item data gone" : "Skyrim menu");
        return;
    }
    if (closes.exchange(0) > 0) {
        Close("closed by the player");
        return;
    }
    if (pageFlips.exchange(0) % 2) {
        page = 1 - page.load();
        if (page.load() == 1) thuum::Refresh(player);
    }
    const int cols = std::max<int>(1, snap.columns);
    const int count = static_cast<int>(std::min<std::uint32_t>(snap.slotCount, ootbridge::kMaxItemSlots));
    const int total = count + kPotionCells;  // OoT's cells, then Skyrim's potions
    const int rows = (total + cols - 1) / cols;
    // d-pad steps, then the stick with OoT-like repeat (first step at once, then after 0.35 s every 0.12 s)
    int dx = navX.exchange(0), dy = navY.exchange(0);
    {
        static int sdx = 0, sdy = 0;
        static long long nextNs = 0;
        const float sx = stickX.load(), sy = stickY.load();
        const int ndx = sx > 0.6f ? 1 : sx < -0.6f ? -1 : 0;
        const int ndy = sy > 0.6f ? -1 : sy < -0.6f ? 1 : 0;  // stick up = row up
        if (ndx != sdx || ndy != sdy) {
            sdx = ndx;
            sdy = ndy;
            if (ndx || ndy) {
                dx += ndx;
                dy += ndy;
                nextNs = now + 350000000LL;
            }
        } else if ((ndx || ndy) && now >= nextNs) {
            dx += ndx;
            dy += ndy;
            nextNs = now + 120000000LL;
        }
    }
    if (page.load() == 1) {
        thuum::Tick(player, dx, dy, selects.exchange(0) > 0);
        return;
    }
    if (dx || dy) {
        int c = cursor.load();
        int x = c % cols, y = c / cols;
        x = ((x + dx) % cols + cols) % cols;
        y = ((y + dy) % rows + rows) % rows;
        c = std::min(y * cols + x, total - 1);
        cursor = c;
        notice = 0;
    }
    if (selects.exchange(0) > 0) {
        const int c = std::clamp(cursor.load(), 0, total - 1);
        if (c >= count) {  // a Skyrim potion
            const int kind = c - count + 1;
            if (PotionCount(kind) <= 0) {
                notice = 4;
                noticeUntilNs = now + 1500000000LL;
                return;
            }
            if (g_rtPotion.load() != kind) {
                if (std::strcmp(snap.rtValue, "Empty") != 0) RequestEmptyRt(kind == 1 ? "health potions" : "magicka potions");
                g_rtPotion = kind;
                g_rtOcarina = false;
                g_rtScrubSeed = false;
                thuum::ClearRt("a potion chosen");
                spdlog::info("item menu: {} potions -> Skyrim's RT ({} carried)", kind == 1 ? "health" : "magicka",
                             PotionCount(kind));
            }
            Close("item chosen");
            return;
        }
        const auto& s = snap.slots[c];
        if (!s.value[0]) {
            // an empty cell: nothing
        } else if (!s.owned) {
            notice = 3;
            noticeUntilNs = now + 1500000000LL;
        } else if (!s.usable) {
            notice = s.ageBlocked == 2 ? 2 : 1;
            noticeUntilNs = now + 1500000000LL;
        } else if (std::strcmp(s.value, "Ocarina") == 0) {
            if (!g_rtOcarina) {
                RequestEmptyRt("the Ocarina");
                g_rtOcarina = true;
                g_rtPotion = 0;
                g_rtScrubSeed = false;
                thuum::ClearRt("the Ocarina chosen");
                spdlog::info("item menu: the Ocarina -> Skyrim's RT; OoT's RT emptied");
            }
            Close("item chosen");
            return;
        } else if (std::strcmp(s.value, "ScrubBusinessSeed") == 0) {
            // the Business Scrub seed (2026-11-26): never put on OoT's RT (OoT would start its scrub event and
            // shop); OoT's RT is emptied and the Skyrim-side shop opens on RT instead (item_tools.inl)
            if (!g_rtScrubSeed) {
                std::memset(b->requestValue, 0, sizeof(b->requestValue));
                std::memcpy(b->requestValue, "Empty", 5);
                const auto seq = b->requestSeq.load() + 1;
                b->requestSeq.store(seq, std::memory_order_release);
                g_pending = {seq, Clock::now(), "Empty (Business Scrub seed on Skyrim's RT)"};
                g_rtScrubSeed = true;
                g_rtOcarina = false;
                g_rtPotion = 0;
                thuum::ClearRt("the Business Scrub seed chosen");
                spdlog::info("item menu: Business Scrub seed -> Skyrim's RT; OoT's RT emptied (request {})", seq);
            }
            Close("item chosen");
            return;
        } else if (std::strcmp(s.value, snap.rtValue) == 0 && !g_rtScrubSeed && !g_rtPotion.load()) {
            Close("already on RT");
            return;
        } else {
            g_rtScrubSeed = false;
            g_rtOcarina = false;
            g_rtPotion = 0;
            thuum::ClearRt("an OoT item chosen");
            std::memset(b->requestValue, 0, sizeof(b->requestValue));
            std::memcpy(b->requestValue, s.value, std::min(sizeof(b->requestValue) - 1, std::strlen(s.value)));
            const auto seq = b->requestSeq.load() + 1;
            b->requestSeq.store(seq, std::memory_order_release);
            g_pending = {seq, Clock::now(), s.value};
            spdlog::info("item menu: {} -> RT (request {})", s.value, seq);
            Close("item chosen");  // like OoT's menu: choosing closes it; the reader writes within ~50 ms
            return;
        }
    }
}

// ---- count changes in OoT (the Skyrim-side Business Scrub shop, scrub_shop.inl): "add <stock> <delta>" over the
// same request channel; the reader answers with ackResult and the new count in `reserved`. stock: Bomb, Bombchu,
// Arrow, DekuSeed, DekuNut, DekuStick, ScrubBusinessSeed. Clamped to the bag OoT Link owns.
struct AddRequest {
    std::uint32_t seq = 0;
    Clock::time_point at{};
} g_add;

bool RequestAddCount(const char* stock, int delta) {
    auto* b = g_items;
    if (!b || !stock) return false;
    if (g_add.seq || (g_pending.seq && b->ackSeq.load() != g_pending.seq)) return false;  // one at a time
    char req[sizeof(b->requestValue)]{};
    std::snprintf(req, sizeof(req), "add %s %d", stock, delta);
    std::memcpy(b->requestValue, req, sizeof(req));
    const auto seq = b->requestSeq.load() + 1;
    b->requestSeq.store(seq, std::memory_order_release);
    g_add = {seq, Clock::now()};
    spdlog::info("item menu: asking the reader for {} {:+d} (request {})", stock, delta, seq);
    return true;
}

// 2 still pending, 1 done (newCount set), 0 refused, -1 failed or no answer in 3 s.
int AddCountAck(int& newCount) {
    auto* b = g_items;
    if (!b || !g_add.seq) return -1;
    if (b->ackSeq.load(std::memory_order_acquire) == g_add.seq) {
        const int r = b->ackResult;
        newCount = static_cast<int>(b->reserved);
        g_add.seq = 0;
        return r;
    }
    if (Clock::now() - g_add.at > std::chrono::seconds(3)) {
        spdlog::warn("item menu: no answer from the reader for count request {}", g_add.seq);
        g_add.seq = 0;
        return -1;
    }
    return 2;
}

// The learned ocarina songs (bit = Ocarina_00.msbt order, 0 Zelda's Lullaby .. 11 Prelude of Light); all of them
// (0xFFFFFFFF) until the reader has published them.
std::uint32_t LearnedSongs() {
    static ootbridge::ItemsBlock snap{};
    if (!g_items || !Snapshot(snap) || !snap.songsValid) return 0xFFFFFFFFu;
    return static_cast<std::uint32_t>(snap.songsLo) | (static_cast<std::uint32_t>(snap.songsHi) << 8);
}

// The reader's answer to the last request (logged; a refusal is shown).
void CheckAck() {
    auto* b = g_items;
    if (!b || !g_pending.seq) return;
    if (b->ackSeq.load(std::memory_order_acquire) == g_pending.seq) {
        const int r = b->ackResult;
        spdlog::info("item menu: reader {} {} for RT", r == 1 ? "put" : r == 0 ? "refused" : "failed to write", g_pending.value);
        if (r != 1) {
            RE::SendHUDMessage::ShowHUDMessage(r == 0 ? "OoT Bridge: OoT refused that item"
                                                      : "OoT Bridge: couldn't switch OoT's item (HOS_CONTROL_MEM=rw?)",
                                               nullptr, false);
        }
        g_pending.seq = 0;
    } else if (Clock::now() - g_pending.at > std::chrono::seconds(3)) {
        spdlog::warn("item menu: no answer from the reader for {} (request {})", g_pending.value, g_pending.seq);
        RE::SendHUDMessage::ShowHUDMessage("OoT Bridge: the reader didn't switch the item (restart the reader?)", nullptr,
                                           false);
        g_pending.seq = 0;
    }
}

// ---- render thread ----
// Panel proportions, shared with the Thu'um page (fractions of the screen height / of a cell).
constexpr float kCell = 0.068f, kGap = 0.07f, kPadX = 0.32f, kTop = 0.72f, kBottom = 0.95f, kTextScale = 0.8f;
struct Sprites {
    bool tried = false, failed = false;
    ComPtr<ID3D11ShaderResourceView> icons, text;
    std::unordered_map<std::string, RECT> rects;  // "icon X", "ui X", "label X", "digit X"
} g_spr;

bool LoadSprites(ID3D11Device* device) {
    if (g_spr.tried) return !g_spr.failed;
    g_spr.tried = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeItemMenu.txt");
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::istringstream nums(line.substr(tab + 1));
        long x = 0, y = 0, w = 0, h = 0;
        nums >> x >> y >> w >> h;
        g_spr.rects[line.substr(0, tab)] = RECT{x, y, x + w, y + h};
    }
    const HRESULT h1 = DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\items\\icons.dds", nullptr,
                                                         g_spr.icons.GetAddressOf());
    const HRESULT h2 = DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\items\\text.dds", nullptr,
                                                         g_spr.text.GetAddressOf());
    g_spr.failed = g_spr.rects.empty() || FAILED(h1) || FAILED(h2);
    if (g_spr.failed) {
        spdlog::warn("item menu: sprites not loaded ({} sprite rects, icons hr {:#x}, text hr {:#x})", g_spr.rects.size(),
                     static_cast<unsigned>(h1), static_cast<unsigned>(h2));
    } else {
        spdlog::info("item menu: sprites loaded ({} rects)", g_spr.rects.size());
    }
    return !g_spr.failed;
}

const RECT* Rect(const std::string& key) {
    const auto it = g_spr.rects.find(key);
    return it == g_spr.rects.end() ? nullptr : &it->second;
}

inline DirectX::XMVECTORF32 Tint(float r, float g, float b, float a) {  // premultiplied
    return {{{r * a, g * a, b * a, a}}};
}

void Put(DirectX::SpriteBatch& batch, ID3D11ShaderResourceView* tex, const RECT* src, float x, float y, float w, float h,
         DirectX::FXMVECTOR color) {
    if (!src) return;
    const RECT dst{static_cast<long>(x), static_cast<long>(y), static_cast<long>(x + w), static_cast<long>(y + h)};
    batch.Draw(tex, dst, src, color);
}

// A text sprite at its own size times k; returns its width.
float Text(DirectX::SpriteBatch& batch, const std::string& key, float x, float y, float k, DirectX::FXMVECTOR color) {
    const RECT* r = Rect(key);
    if (!r) return 0.0f;
    const float w = static_cast<float>(r->right - r->left) * k, h = static_cast<float>(r->bottom - r->top) * k;
    Put(batch, g_spr.text.Get(), r, x, y, w, h, color);
    return w;
}

void DrawNumber(DirectX::SpriteBatch& batch, int n, float right, float bottom, float k) {
    const std::string s = std::to_string(std::max(0, n));
    float w = 0.0f, h = 0.0f;
    for (char ch : s) {
        if (const RECT* r = Rect(std::string("digit ") + ch)) {
            w += (r->right - r->left) * k * 0.72f;
            h = (r->bottom - r->top) * k;
        }
    }
    float x = right - w;
    for (char ch : s) {
        if (const RECT* r = Rect(std::string("digit ") + ch)) {
            Put(batch, g_spr.text.Get(), r, x - (r->right - r->left) * k * 0.14f, bottom - h,
                (r->right - r->left) * k, h, DirectX::Colors::White);
            x += (r->right - r->left) * k * 0.72f;
        }
    }
}

void Draw(DirectX::SpriteBatch& batch, ID3D11Device* device, float W, float H) {
    if (!open.load() || !LoadSprites(device)) return;
    if (page.load() == 1) {
        thuum::Draw(batch, device, W, H);
        return;
    }
    ootbridge::ItemsBlock snap{};
    if (!Snapshot(snap)) return;
    const int cols = std::max<int>(1, snap.columns);
    const int count = static_cast<int>(std::min<std::uint32_t>(snap.slotCount, ootbridge::kMaxItemSlots));
    const int total = count + kPotionCells;  // OoT's cells, then Skyrim's potions
    const int rows = (total + cols - 1) / cols;
    // 2026-11-27, user: "making that ui menu for gear we made a bit smaller and more compact" - cells 10% -> 6.8% of
    // the screen height, tighter gaps and margins, text scaled down with them (kCell etc. are shared with the Thu'um page)
    const float cell = H * kCell, gap = cell * kGap;
    const float gridW = cols * cell + (cols - 1) * gap, gridH = rows * cell + (rows - 1) * gap;
    const float k = H / 1440.0f * kTextScale;  // text sprites were made for a 1440p screen
    const float padX = cell * kPadX, top = cell * kTop, bottom = cell * kBottom;
    const float panelW = gridW + 2 * padX, panelH = gridH + top + bottom;
    const float px = (W - panelW) * 0.5f, py = (H - panelH) * 0.45f;
    // panel: dark, then a thin warm rim
    Put(batch, g_spr.icons.Get(), Rect("ui white"), px - 3, py - 3, panelW + 6, panelH + 6, Tint(0.55f, 0.43f, 0.27f, 0.9f));
    Put(batch, g_spr.icons.Get(), Rect("ui white"), px, py, panelW, panelH, Tint(0.06f, 0.045f, 0.03f, 0.88f));
    Text(batch, "label #title", px + padX, py + top * 0.14f, k * 1.2f, DirectX::Colors::White);
    const float gx = px + padX, gy = py + top;
    const int cur = std::clamp(cursor.load(), 0, std::max(0, total - 1));
    for (int i = 0; i < count; ++i) {
        const auto& s = snap.slots[i];
        const float x = gx + (i % cols) * (cell + gap), y = gy + (i / cols) * (cell + gap);
        const bool onRt = s.value[0] && std::strcmp(s.value, snap.rtValue) == 0;
        Put(batch, g_spr.icons.Get(), Rect(onRt ? "ui equipped" : "ui slot"), x, y, cell, cell, DirectX::Colors::White);
        if (s.value[0] && s.owned) {
            const auto col = s.usable ? DirectX::XMVECTORF32{{{1, 1, 1, 1}}} : Tint(0.45f, 0.45f, 0.45f, 0.55f);
            Put(batch, g_spr.icons.Get(), Rect(std::string("icon ") + s.icon), x + cell * 0.06f, y + cell * 0.06f,
                cell * 0.88f, cell * 0.88f, col);
            if (s.count >= 0) DrawNumber(batch, s.count, x + cell * 0.96f, y + cell * 1.0f, k * 1.05f);
        }
        if (onRt) Text(batch, "label #rt", x + cell * 0.02f, y - cell * 0.02f, k * 0.9f, Tint(1.0f, 0.85f, 0.35f, 1.0f));
        if (i == cur) Put(batch, g_spr.icons.Get(), Rect("ui cursor"), x - cell * 0.06f, y - cell * 0.06f, cell * 1.12f,
                          cell * 1.12f, DirectX::Colors::White);
    }
    // Skyrim's potions, after OoT's cells
    for (int j = 0; j < kPotionCells; ++j) {
        const int i = count + j, kind = j + 1, n = PotionCount(kind);
        const float x = gx + (i % cols) * (cell + gap), y = gy + (i / cols) * (cell + gap);
        const bool onRt = g_rtPotion.load() == kind;
        Put(batch, g_spr.icons.Get(), Rect(onRt ? "ui equipped" : "ui slot"), x, y, cell, cell, DirectX::Colors::White);
        const auto col = n > 0 ? DirectX::XMVECTORF32{{{1, 1, 1, 1}}} : Tint(0.45f, 0.45f, 0.45f, 0.55f);
        Put(batch, g_spr.icons.Get(), Rect(std::string("icon ") + kPotionIcon[kind]), x + cell * 0.06f, y + cell * 0.06f,
            cell * 0.88f, cell * 0.88f, col);
        DrawNumber(batch, n, x + cell * 0.96f, y + cell * 1.0f, k * 1.05f);
        if (onRt) Text(batch, "label #rt", x + cell * 0.02f, y - cell * 0.02f, k * 0.9f, Tint(1.0f, 0.85f, 0.35f, 1.0f));
        if (i == cur) Put(batch, g_spr.icons.Get(), Rect("ui cursor"), x - cell * 0.06f, y - cell * 0.06f, cell * 1.12f,
                          cell * 1.12f, DirectX::Colors::White);
    }
    // bottom line: the item under the cursor (or why it can't be used), and the buttons
    const float ty = gy + gridH + bottom * 0.12f;
    const int note = notice.load();
    static const ootbridge::ItemSlot kNone{};
    const auto& s = cur < count ? snap.slots[cur] : kNone;
    if (note && NowNsI() < noticeUntilNs.load()) {
        static constexpr const char* kNotes[] = {"", "label #adult_only", "label #child_only", "label #not_owned",
                                                 "label #no_potions"};
        Text(batch, kNotes[std::clamp(note, 0, 4)], gx, ty, k, Tint(1.0f, 0.55f, 0.45f, 1.0f));
    } else if (cur >= count) {
        const int kind = cur - count + 1;
        Text(batch, kPotionLabel[kind], gx, ty, k * 1.05f,
             PotionCount(kind) > 0 ? DirectX::XMVECTORF32{{{1, 1, 1, 1}}} : Tint(0.6f, 0.6f, 0.6f, 1.0f));
    } else if (s.value[0] && s.owned) {
        Text(batch, std::string("label ") + s.name, gx, ty, k * 1.05f,
             s.usable ? DirectX::XMVECTORF32{{{1, 1, 1, 1}}} : Tint(0.6f, 0.6f, 0.6f, 1.0f));
    }
    Text(batch, "label #hint", gx, ty + bottom * 0.45f, k * 0.95f, Tint(0.85f, 0.8f, 0.7f, 0.9f));
}

void DrawCallback(DirectX::SpriteBatch& batch, ID3D11Device* device, float width, float height) {
    Draw(batch, device, width, height);
}

}  // namespace itemmenu
