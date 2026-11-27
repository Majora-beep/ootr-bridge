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

namespace itemmenu {
using Microsoft::WRL::ComPtr;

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

void Tick(RE::PlayerCharacter* player, bool loaded) {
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
            cursor = c;
            navX = navY = selects = closes = 0;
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
    const int cols = std::max<int>(1, snap.columns);
    const int count = static_cast<int>(snap.slotCount);
    const int rows = (count + cols - 1) / cols;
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
    if (dx || dy) {
        int c = cursor.load();
        int x = c % cols, y = c / cols;
        x = ((x + dx) % cols + cols) % cols;
        y = ((y + dy) % rows + rows) % rows;
        c = std::min(y * cols + x, count - 1);
        cursor = c;
        notice = 0;
    }
    if (selects.exchange(0) > 0) {
        const int c = cursor.load();
        const auto& s = snap.slots[c];
        if (!s.value[0]) {
            // an empty cell: nothing
        } else if (!s.owned) {
            notice = 3;
            noticeUntilNs = now + 1500000000LL;
        } else if (!s.usable) {
            notice = s.ageBlocked == 2 ? 2 : 1;
            noticeUntilNs = now + 1500000000LL;
        } else if (std::strcmp(s.value, snap.rtValue) == 0) {
            Close("already on RT");
            return;
        } else {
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
    ootbridge::ItemsBlock snap{};
    if (!Snapshot(snap)) return;
    const int cols = std::max<int>(1, snap.columns);
    const int count = static_cast<int>(std::min<std::uint32_t>(snap.slotCount, ootbridge::kMaxItemSlots));
    const int rows = (count + cols - 1) / cols;
    const float cell = H * 0.1f, gap = cell * 0.1f;
    const float gridW = cols * cell + (cols - 1) * gap, gridH = rows * cell + (rows - 1) * gap;
    const float k = H / 1440.0f;  // text sprites were made for a 1440p screen
    const float padX = cell * 0.5f, top = cell * 0.9f, bottom = cell * 1.1f;
    const float panelW = gridW + 2 * padX, panelH = gridH + top + bottom;
    const float px = (W - panelW) * 0.5f, py = (H - panelH) * 0.45f;
    // panel: dark, then a thin warm rim
    Put(batch, g_spr.icons.Get(), Rect("ui white"), px - 3, py - 3, panelW + 6, panelH + 6, Tint(0.55f, 0.43f, 0.27f, 0.9f));
    Put(batch, g_spr.icons.Get(), Rect("ui white"), px, py, panelW, panelH, Tint(0.06f, 0.045f, 0.03f, 0.88f));
    Text(batch, "label #title", px + padX, py + top * 0.18f, k * 1.2f, DirectX::Colors::White);
    const float gx = px + padX, gy = py + top;
    const int cur = std::clamp(cursor.load(), 0, std::max(0, count - 1));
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
    // bottom line: the item under the cursor (or why it can't be used), and the buttons
    const auto& s = snap.slots[cur];
    const float ty = gy + gridH + bottom * 0.12f;
    const int note = notice.load();
    if (note && NowNsI() < noticeUntilNs.load()) {
        static constexpr const char* kNotes[] = {"", "label #adult_only", "label #child_only", "label #not_owned"};
        Text(batch, kNotes[note], gx, ty, k, Tint(1.0f, 0.55f, 0.45f, 1.0f));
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
