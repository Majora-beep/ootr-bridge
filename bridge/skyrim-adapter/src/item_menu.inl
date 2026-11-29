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
void Refresh(RE::PlayerCharacter* p, bool shouts);
void Tick(RE::PlayerCharacter* p, int dx, int dy, bool select);
void Draw(DirectX::SpriteBatch& batch, ID3D11Device* device, float W, float H);
bool OnRt();
void ClearRt(const char* why);
void RtDown(RE::PlayerCharacter* p);
void RtUp(RE::PlayerCharacter* p);
}
// src/menu_ui.inl (2026-11-29, the remake-style redesign): the Items page's cells sit where the remake's do, so the
// cursor is a cell index there, not a grid index; the drawing lives there too.
namespace menuui {
int CellCount();
int CellSlot(const ootbridge::ItemsBlock& snap, int cell, int& potion);
int CellOf(const ootbridge::ItemsBlock& snap, const char* value, int potionKind);
int Step(int cur, int dx, int dy);
int QuickCount(const ootbridge::ItemsBlock& snap);
int QuickCell(const ootbridge::ItemsBlock& snap, int index);
int QuickIndexOf(const ootbridge::ItemsBlock& snap, int cell);
}
namespace itemmenu {
void DrawItemsPage(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H);
void DrawQuick(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H);  // src/menu_ui.inl
}

namespace itemmenu {

// The Business Scrub seed is on RT on the Skyrim side only (OoT's RT holds Empty meanwhile); scrub_shop.inl opens on RT.
bool g_rtScrubSeed = false;
bool RtIsScrubSeed() { return g_rtScrubSeed; }
// The Ocarina on Skyrim's RT: no longer offered (2026-11-28, user: "the ocarina shouldnt be in the items tab anymore, i
// want it to be triggered the same way it is in oot"): OoT plays it from its own d-pad left and the song lock sends the
// song's effect here (ocarina.inl PollOoTSong). Kept false; the RT path in item_tools.inl stays unreachable.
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
bool g_itemsHasSongLock = false;  // the mapping reaches the song lock fields (a reader from 2026-11-28 on)
bool g_itemsHasDpad = false;      // ...and the unlimited / boots / shortcut fields

ootbridge::ItemsBlock* MapItems() {
    if (g_items) return g_items;
    static Clock::time_point lastTry{};
    const auto now = Clock::now();
    if (now - lastTry < std::chrono::seconds(2)) return nullptr;
    lastTry = now;
    HANDLE h = ::OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, ootbridge::kItemsMappingName);
    if (!h) return nullptr;
    // an older reader's block is shorter (the fields appended on 2026-11-28 missing): the longest view that maps
    void* view = ::MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ootbridge::ItemsBlock));
    g_itemsHasDpad = g_itemsHasSongLock = view != nullptr;
    if (!view) {
        view = ::MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, offsetof(ootbridge::ItemsBlock, shortcut1));
        g_itemsHasSongLock = view != nullptr;
    }
    if (!view) view = ::MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, offsetof(ootbridge::ItemsBlock, songLock));
    if (view && !g_itemsHasDpad) {
        spdlog::info("item menu: an older reader's item block (song lock {}, unlimited / d-pad no)", g_itemsHasSongLock);
    }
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
// 0 OoT's items, 1 Skyrim's shouts, 2 its powers (user, 2026-11-29: "add more pages to our custom ui menu for
// powers"); LB goes back a tab, RB on, round and round
constexpr int kTabs = 3;
std::atomic<int> page{0};
std::atomic<int> pageFlips{0};  // tab steps not handled yet (signed)
std::atomic<float> stickX{0.0f}, stickY{0.0f};
// The RB quick select (user, 2026-11-29, through the "Passthrough method attempt" session: "can you make an RB menu for
// skyrim like in OOT so it works better", "whatever gear item is selected in the skyrim side should be auto equipped
// on the oot side"): the remake's ShortCut carousel. RB pressed while following opens it, the left stick / d-pad
// slides it, letting go of RB (or A) puts the centred item on OoT's item button (the same reader request as the grid),
// B cancels. The cursor is an index into menuui::QuickCell's list (owned items in the Items page's order + potions).
std::atomic<bool> quickOpen{false};
std::atomic<int> quickCursor{0};
std::atomic<int> quickDowns{0}, quickUps{0}, quickNav{0}, quickPicks{0}, quickCancels{0};

long long NowNsI() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

// From InputSink, for every input event. Returns true when the event was the menu's (the sink then skips it).
bool OnInput(RE::InputEvent* e) {
    if (e->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
    if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {
        if (!open.load() && !quickOpen.load()) return false;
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
    // RB while following (and the grid closed): the quick select. Skyrim doesn't get RB meanwhile.
    if (code == 0x200 && !open.load()) {
        if (!g_engaged || !g_ootHasPad) return false;  // not following: Skyrim's own RB
        if (b->IsDown()) ++quickDowns;
        if (b->IsUp()) ++quickUps;
        return true;
    }
    if (quickOpen.load()) {
        if (b->IsDown()) {
            switch (code) {
                case 0x1: case 0x4: --quickNav; break;  // d-pad up / left
                case 0x2: case 0x8: ++quickNav; break;  // d-pad down / right
                case 0x1000: ++quickPicks; break;       // A: choose now
                case 0x2000: ++quickCancels; break;     // B: close, nothing changed
                default: break;
            }
        }
        return true;  // every pad button belongs to the quick select while it is up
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
            case 0x100: --pageFlips; break; // LB: the tab before
            case 0x200: ++pageFlips; break; // RB: the next tab
            default: break;
        }
    }
    return true;  // every pad button belongs to the grid while it is up
}

// ---- main thread ----
// The item the reader just put on OoT's RT (2026-11-29: a Deku Nut pressed 0.3 s after the pick still read as the
// slingshot, the reader's item block catching up 0.3 s after its answer): trusted over the block for 1.5 s.
std::string g_rtJustPut;
Clock::time_point g_rtJustPutAt{};
std::string_view RtJustPut() {
    return Clock::now() - g_rtJustPutAt < std::chrono::milliseconds(1500) ? std::string_view(g_rtJustPut)
                                                                          : std::string_view();
}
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

bool WantsPad() { return open.load() || quickOpen.load(); }  // OoT's input held meanwhile (kWantsPad)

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

// Put the item in a cell on RT (OoT's item button, the reader's request; potions and the scrub seed Skyrim-side).
// Shared by the grid and the quick select. Returns 0 nothing there, 1 refused (notice set), 2 chosen, 3 already on
// RT, 4 the Ocarina (not an RT item any more).
int ChooseCell(ootbridge::ItemsBlock* b, const ootbridge::ItemsBlock& snap, int cell, long long now, const char* who) {
    int kind = 0;
    const int c = menuui::CellSlot(snap, cell, kind);  // the catalogue slot in the cell, or a potion
    if (c < 0 && !kind) return 0;
    if (kind) {  // a Skyrim potion
        if (PotionCount(kind) <= 0) {
            notice = 4;
            noticeUntilNs = now + 1500000000LL;
            return 1;
        }
        if (g_rtPotion.load() == kind) return 3;
        if (std::strcmp(snap.rtValue, "Empty") != 0) RequestEmptyRt(kind == 1 ? "health potions" : "magicka potions");
        g_rtPotion = kind;
        g_rtOcarina = false;
        g_rtScrubSeed = false;
        thuum::ClearRt("a potion chosen");
        spdlog::info("{}: {} potions -> Skyrim's RT ({} carried)", who, kind == 1 ? "health" : "magicka", PotionCount(kind));
        return 2;
    }
    const auto& s = snap.slots[c];
    if (!s.value[0]) return 0;
    if (!s.owned) {
        notice = 3;
        noticeUntilNs = now + 1500000000LL;
        return 1;
    }
    if (!s.usable) {
        notice = s.ageBlocked == 2 ? 2 : 1;
        noticeUntilNs = now + 1500000000LL;
        return 1;
    }
    if (std::strcmp(s.value, "Ocarina") == 0) return 4;  // an older reader's catalogue: not for RT any more
    if (std::strcmp(s.value, "ScrubBusinessSeed") == 0) {
        // the Business Scrub seed (2026-11-26): never put on OoT's RT (OoT would start its scrub event and shop); OoT's
        // RT is emptied and the Skyrim-side shop opens on RT instead (item_tools.inl)
        if (g_rtScrubSeed) return 3;
        std::memset(b->requestValue, 0, sizeof(b->requestValue));
        std::memcpy(b->requestValue, "Empty", 5);
        const auto seq = b->requestSeq.load() + 1;
        b->requestSeq.store(seq, std::memory_order_release);
        g_pending = {seq, Clock::now(), "Empty (Business Scrub seed on Skyrim's RT)"};
        g_rtScrubSeed = true;
        g_rtOcarina = false;
        g_rtPotion = 0;
        thuum::ClearRt("the Business Scrub seed chosen");
        spdlog::info("{}: Business Scrub seed -> Skyrim's RT; OoT's RT emptied (request {})", who, seq);
        return 2;
    }
    if (std::strcmp(s.value, snap.rtValue) == 0 && !g_rtScrubSeed && !g_rtPotion.load() && !thuum::OnRt()) return 3;
    g_rtScrubSeed = false;
    g_rtOcarina = false;
    g_rtPotion = 0;
    thuum::ClearRt("an OoT item chosen");
    std::memset(b->requestValue, 0, sizeof(b->requestValue));
    std::memcpy(b->requestValue, s.value, std::min(sizeof(b->requestValue) - 1, std::strlen(s.value)));
    const auto seq = b->requestSeq.load() + 1;
    b->requestSeq.store(seq, std::memory_order_release);
    g_pending = {seq, Clock::now(), s.value};
    spdlog::info("{}: {} -> RT (request {})", who, s.value, seq);  // the reader writes it and pulses OoT's pause
    return 2;
}

void QuickClose(const char* why) {
    if (quickOpen.exchange(false)) {
        spdlog::info("quick select: closed ({})", why);
        if (!open.load()) g_overlayWanted = false;
        stickX = 0.0f;
        stickY = 0.0f;
    }
}

// Main thread, every frame (from Tick): open on RB, slide, choose on RB's release.
void QuickTick(RE::PlayerCharacter* player, bool loaded, ootbridge::ItemsBlock* b, const ootbridge::ItemsBlock& snap,
               bool have, long long now) {
    const int downs = quickDowns.exchange(0), ups = quickUps.exchange(0);
    if (!quickOpen.load()) {
        quickNav = 0;
        quickPicks = 0;
        quickCancels = 0;
        if (downs <= 0) return;
        if (open.load() || !g_engaged || !g_ootHasPad || !loaded || !player || SkyrimMenuWantsPad()) return;
        if (!have || menuui::CellCount() == 0) {
            spdlog::info("quick select: RB, but {} isn't there", have ? "the menu art" : "the reader's item data");
            return;
        }
        const int n = menuui::QuickCount(snap);
        if (n == 0) {
            spdlog::info("quick select: RB, but Link has nothing to put on RT");
            return;
        }
        const int at = menuui::QuickIndexOf(snap, menuui::CellOf(snap, g_rtScrubSeed ? "ScrubBusinessSeed" : snap.rtValue,
                                                                  g_rtPotion.load()));
        quickCursor = std::max(0, at);
        notice = 0;
        quickOpen = true;
        g_overlayWanted = true;
        spdlog::info("quick select: opened ({} items, RT has {})", n, snap.rtValue);
        if (ups > 0) QuickClose("RB let go at once");  // a press and release in one frame: a tap, nothing chosen
        return;
    }
    if (!g_engaged || !loaded || !player || !have || SkyrimMenuWantsPad() || open.load()) {
        QuickClose(!g_engaged ? "follow off" : !loaded ? "game paused / loading" : !have ? "item data gone" : "another menu");
        return;
    }
    const int n = menuui::QuickCount(snap);
    if (n == 0) {
        QuickClose("nothing left");
        return;
    }
    if (quickCancels.exchange(0) > 0) {
        QuickClose("cancelled (B)");
        return;
    }
    // d-pad steps, then the stick with OoT-like repeat (first step at once, then after 0.35 s every 0.12 s)
    int dx = quickNav.exchange(0);
    {
        static int sd = 0;
        static long long nextNs = 0;
        const float sx = stickX.load(), sy = stickY.load();
        const int nd = sx > 0.6f ? 1 : sx < -0.6f ? -1 : sy > 0.6f ? -1 : sy < -0.6f ? 1 : 0;
        if (nd != sd) {
            sd = nd;
            if (nd) {
                dx += nd;
                nextNs = now + 350000000LL;
            }
        } else if (nd && now >= nextNs) {
            dx += nd;
            nextNs = now + 120000000LL;
        }
    }
    if (dx) quickCursor = ((quickCursor.load() + dx) % n + n) % n;  // a carousel: round and round
    if (ups > 0 || quickPicks.exchange(0) > 0) {
        const int r = ChooseCell(b, snap, menuui::QuickCell(snap, std::clamp(quickCursor.load(), 0, n - 1)), now, "quick select");
        QuickClose(r == 2 ? "item chosen" : r == 3 ? "already on RT" : r == 1 ? "can't use that now" : "nothing chosen");
    }
}

// Skyrim's time while the grid or the quick select is up (user, 2026-11-29: "the custom menu and quick menu should pause
// skyrim like it pauses oot, you can also add an option feature in the ini to make it do a slowdown instead of pause,
// but pause should be on by default"). INI [ItemMenu] MenuPause: 1 = paused (Main::freezeTime, as the console's
// frozen time: the world stands still, the overlay and the pad go on), 2 = slowed to MenuSlowdown (the global time
// multiplier, as slow-time effects), 0 = Skyrim runs on. Read here from the INI (plugin.cpp's key chain is at the
// compiler's nesting limit). The bridge's tick keeps running while frozen: TimerThread queues it as an SKSE task.
struct MenuTime {
    bool read = false;
    int mode = 1;
    float slow = 0.25f;
    bool active = false;     // we changed Skyrim's time
    bool froze = false;      // we set freezeTime (it wasn't set already)
    float savedMult = 1.0f;  // the time multiplier before the slowdown
} g_menuTime;

void ReadMenuTimeIni() {
    g_menuTime.read = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == ';' || eq == std::string::npos) continue;
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        std::erase_if(key, [](char c) { return c == ' ' || c == '\t'; });
        if (const auto sc = value.find(';'); sc != std::string::npos) value.resize(sc);
        try {
            if (key == "MenuPause") g_menuTime.mode = std::clamp(std::stoi(value), 0, 2);
            else if (key == "MenuSlowdown") g_menuTime.slow = std::clamp(std::stof(value), 0.05f, 1.0f);
        } catch (...) {
            spdlog::warn("ini: bad value for {}: {}", key, value);
        }
    }
    spdlog::info("item menu: Skyrim's time while a bridge menu is up: {}", g_menuTime.mode == 1 ? "paused"
                                                                        : g_menuTime.mode == 2 ? std::format("slowed to {:.2f}", g_menuTime.slow)
                                                                                               : std::string("running"));
}

// Main thread, every tick.
void UpdateMenuTime() {
    if (!g_menuTime.read) ReadMenuTimeIni();
    const bool want = (open.load() || quickOpen.load()) && g_menuTime.mode != 0;
    auto* main = RE::Main::GetSingleton();
    auto* timer = RE::BSTimer::GetSingleton();
    if (want && !g_menuTime.active) {
        g_menuTime.active = true;
        if (g_menuTime.mode == 1 && main) {
            g_menuTime.froze = !main->GetRuntimeData().freezeTime;
            main->GetRuntimeData().freezeTime = true;
            spdlog::info("item menu: Skyrim paused");
        } else if (g_menuTime.mode == 2 && timer) {
            g_menuTime.savedMult = RE::BSTimer::QGlobalTimeMultiplier();
            timer->SetGlobalTimeMultiplier(g_menuTime.slow, true);
            spdlog::info("item menu: Skyrim slowed to {:.2f} (was {:.2f})", g_menuTime.slow, g_menuTime.savedMult);
        }
    } else if (!want && g_menuTime.active) {
        g_menuTime.active = false;
        if (g_menuTime.mode == 1 && main && g_menuTime.froze) {
            main->GetRuntimeData().freezeTime = false;
            spdlog::info("item menu: Skyrim resumed");
        } else if (g_menuTime.mode == 2 && timer) {
            timer->SetGlobalTimeMultiplier(g_menuTime.savedMult > 0.0f ? g_menuTime.savedMult : 1.0f, true);
            spdlog::info("item menu: Skyrim back to speed {:.2f}", g_menuTime.savedMult);
        }
        g_menuTime.froze = false;
    }
}

void Tick(RE::PlayerCharacter* player, bool loaded) {
    UpdateMenuTime();  // pause / slow Skyrim while a bridge menu is up (state as of the last tick)
    if (g_engaged && loaded) RefreshPotions(player);
    auto* b = MapItems();
    ootbridge::ItemsBlock snap{};
    const bool have = b && Snapshot(snap);
    const long long now = NowNsI();
    QuickTick(player, loaded, b, snap, have, now);  // the RB quick select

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
        } else if (menuui::CellCount() == 0) {
            spdlog::info("item menu: Back held, but the menu art isn't there (SKSE\\Plugins\\OoTBridgeMenuUI.txt)");
            RE::SendHUDMessage::ShowHUDMessage("OoT Bridge: the item menu's art is missing (run tools/make_oot_menu.py)",
                                               nullptr, false);
        } else {
            // the cursor starts on the item on RT (a potion, the scrub seed, OoT's RT item), else the first cell
            int c = menuui::CellOf(snap, g_rtScrubSeed ? "ScrubBusinessSeed" : snap.rtValue, g_rtPotion.load());
            cursor = std::max(0, c);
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
    if (const int flips = pageFlips.exchange(0); flips % kTabs) {
        page = ((page.load() + flips) % kTabs + kTabs) % kTabs;
        if (page.load() >= 1) thuum::Refresh(player, page.load() == 1);  // the shouts' or the powers' list
    }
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
    if (page.load() >= 1) {
        thuum::Tick(player, dx, dy, selects.exchange(0) > 0);
        return;
    }
    if (dx || dy) {
        cursor = menuui::Step(cursor.load(), dx, dy);  // to the nearest cell that way, on the remake's layout
        notice = 0;
    }
    if (selects.exchange(0) > 0) {
        switch (ChooseCell(b, snap, cursor.load(), now, "item menu")) {
            case 2: Close("item chosen"); break;  // like OoT's menu: choosing closes it; the reader writes within ~50 ms
            case 3: Close("already on RT"); break;
            case 4: Close("the Ocarina is OoT's d-pad left"); break;
            default: break;  // nothing there, or refused (the notice says why)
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

// "equip <sword>" (the reader writes PlayerStatus.EquipWeapon if Link owns it; item_tools.inl BiggoronTick). The answer
// comes back through AddCountAck like a count request (one request at a time either way).
bool RequestEquip(const char* sword) {
    auto* b = g_items;
    if (!b || !sword) return false;
    if (g_add.seq || (g_pending.seq && b->ackSeq.load() != g_pending.seq)) return false;
    // requestValue holds 23 characters: "equip Weapon_Sword_Biggoron" (27) arrived cut short and was refused
    // (2026-11-29), so the sword goes by its short name ("equip Biggoron"); the reader adds Weapon_Sword_ back
    constexpr std::string_view kPrefix = "Weapon_Sword_";
    std::string_view shortName = sword;
    if (shortName.starts_with(kPrefix)) shortName.remove_prefix(kPrefix.size());
    char req[sizeof(b->requestValue)]{};
    std::snprintf(req, sizeof(req), "equip %.*s", static_cast<int>(shortName.size()), shortName.data());
    std::memcpy(b->requestValue, req, sizeof(req));
    const auto seq = b->requestSeq.load() + 1;
    b->requestSeq.store(seq, std::memory_order_release);
    g_add = {seq, Clock::now()};
    spdlog::info("item menu: asking the reader to equip OoT's {} (request {})", sword, seq);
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

// The song lock (items.h, appended fields): the last song OoT played under it and its counter; false with an older
// reader or while the reader hasn't found the lock's flags. ootSong is written before ootSongSeq, so a new seq comes
// with its song.
// The reader keeps OoT's ammo / magic / life full now (host flag kUnlimited).
bool Unlimited() {
    auto* b = g_items;
    return b && g_itemsHasDpad && b->valid && b->unlimited != 0;
}

// Which ocarina Link has, for the d-pad (0 none, 1 Fairy Ocarina, 2 Ocarina of Time); -1 unknown.
int Ocarina() {
    auto* b = g_items;
    if (!b || !g_itemsHasDpad || !b->valid || !b->shortcutsValid) return -1;
    return b->ocarina;
}

// The boots OoT's d-pad down puts on (0 none, 1 Iron, 2 Hover); -1 with an older reader or before it knows.
int DpadBoot() {
    auto* b = g_items;
    if (!b || !g_itemsHasDpad || !b->valid || !b->shortcutsValid) return -1;
    return b->equipBoot;
}

bool OoTSong(std::uint8_t& seq, int& song, bool& lockOn) {
    auto* b = g_items;
    if (!b || !g_itemsHasSongLock || !b->valid || !b->songLockValid) return false;
    seq = *reinterpret_cast<volatile const std::uint8_t*>(&b->ootSongSeq);
    std::atomic_thread_fence(std::memory_order_acquire);
    song = *reinterpret_cast<volatile const std::uint8_t*>(&b->ootSong);
    lockOn = b->songLock != 0;
    return true;
}

// The reader's answer to the last request (logged; a refusal is shown).
void CheckAck() {
    auto* b = g_items;
    if (!b || !g_pending.seq) return;
    if (b->ackSeq.load(std::memory_order_acquire) == g_pending.seq) {
        const int r = b->ackResult;
        spdlog::info("item menu: reader {} {} for RT", r == 1 ? "put" : r == 0 ? "refused" : "failed to write", g_pending.value);
        if (r == 1 && g_pending.value.find(' ') == std::string::npos) {
            g_rtJustPut = g_pending.value;
            g_rtJustPutAt = Clock::now();
        }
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
    if (quickOpen.load() && !open.load()) {
        DrawQuick(batch, device, W, H);  // src/menu_ui.inl: the remake's quick select carousel
        return;
    }
    if (!open.load()) return;
    if (page.load() >= 1) {
        thuum::Draw(batch, device, W, H);
        return;
    }
    DrawItemsPage(batch, device, W, H);  // src/menu_ui.inl: the remake's Items screen (2026-11-29)
}

void DrawCallback(DirectX::SpriteBatch& batch, ID3D11Device* device, float width, float height) {
    Draw(batch, device, width, height);
}

}  // namespace itemmenu
