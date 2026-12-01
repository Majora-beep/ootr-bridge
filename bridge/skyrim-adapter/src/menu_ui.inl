// The remake-style item menu (Items and Thu'um pages) and the art the HUD shares with it. User, 2026-11-29:
// "completely redesign the UI you made to resemble the oot remake even more", with screenshots of the remake's HUD and
// its Items / Equipment / Collection screens. Included by plugin.cpp inside its anonymous namespace after
// thuum_menu.inl (item_menu.inl, thuum_menu.inl and oot_hud.inl call in here through forward declarations).
//
// Art and layout: tools/make_oot_menu.py, from the remake's own UI textures, fonts and item text:
//   textures\oot\ui\menu.dds        cells (the remake's 14 item-cell shapes: idle, gold "on RT", cursor), the Items
//                                   panel's embossed background, the header with its scrollwork, tabs, glyphs, digits,
//                                   the HUD's d-pad slots, RT box, magic bar, Navi
//   textures\oot\ui\menu_icons.dds  item icons at 256 px (the info panel's big picture, the HUD)
//   SKSE\Plugins\OoTBridgeMenuUI.txt   sprite rects, the Items-page cells, layout numbers
//   SKSE\Plugins\OoTBridgeMenuText.txt item names and captions (the remake's own text), ui words
// Menu coordinates are the remake's 3840x2160 canvas, origin at the screen centre, y down, scaled by H / 2160.
// The screen: a header across the top (hearts, magic, tabs, rupees), the item cells on the left on the remake's
// embossed wood, the info panel on the right (big picture, name, caption), button hints bottom right.

namespace oothud {  // src/oot_hud.inl: the magic and gold the HUD last read (main thread snapshot)
void MenuStats(float& magicka, float& magickaMax, int& gold);
// the Skyrim bow OoT's bow uses (itemtools::PickBow): its icon in weapon_icons.dds and its name; false = none
bool BowIcon(ID3D11ShaderResourceView*& tex, RECT& rect, std::wstring& name);
}

namespace menuui {
using Microsoft::WRL::ComPtr;

// The magic bar's length in "per 100 magicka" units: Skyrim's max magicka / 100, from a quarter up to 4 (400 magicka).
// Shared by the HUD (src/oot_hud.inl) and the menu header, so both grow and shrink with the character's magicka.
float MagicLength(float maxMagicka) { return std::clamp(maxMagicka / 100.0f, 0.25f, 4.0f); }

struct Cell {
    float x = 0, y = 0;
    int shape = 8;
    std::vector<std::string> values;  // RT enum values that live here; "#potion1" / "#potion2" = Skyrim's potions
};

struct Data {
    std::once_flag once;
    bool ok = false;
    std::unordered_map<std::string, RECT> spr, ico;
    std::unordered_map<std::string, std::vector<float>> lay;
    std::vector<Cell> cells;
    std::unordered_map<std::string, std::wstring> names, captions, words;
} d;

struct Gpu {
    bool tried = false, failed = false;
    ComPtr<ID3D11ShaderResourceView> sheet, icons;
} gpu;

std::string Trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

// The text files, once (main or render thread, whichever asks first).
void LoadData() {
    std::call_once(d.once, [] {
        std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeMenuUI.txt");
        std::string line;
        while (std::getline(f, line)) {
            line = Trim(line);
            if (line.empty() || line[0] == '#') continue;
            const auto sp = line.find(' '), tab = line.find('\t');
            if (sp == std::string::npos || tab == std::string::npos || tab < sp) continue;
            const std::string kind = line.substr(0, sp), key = line.substr(sp + 1, tab - sp - 1);
            std::istringstream in(line.substr(tab + 1));
            if (kind == "sprite" || kind == "icon") {
                long x = 0, y = 0, w = 0, h = 0;
                in >> x >> y >> w >> h;
                (kind == "sprite" ? d.spr : d.ico)[key] = RECT{x, y, x + w, y + h};
            } else if (kind == "cell") {
                Cell c;
                std::string vals;
                in >> c.x >> c.y >> c.shape >> vals;
                std::istringstream vs(vals);
                for (std::string v; std::getline(vs, v, ',');) c.values.push_back(v);
                d.cells.push_back(std::move(c));
            } else if (kind == "L") {
                std::vector<float> v;
                for (float x; in >> x;) v.push_back(x);
                d.lay[key] = std::move(v);
            }
        }
        std::ifstream t("Data\\SKSE\\Plugins\\OoTBridgeMenuText.txt");
        while (std::getline(t, line)) {
            line = Trim(line);
            if (line.empty() || line[0] == '#') continue;
            const auto sp = line.find(' '), tab = line.find('\t');
            if (sp == std::string::npos || tab == std::string::npos || tab < sp) continue;
            const std::string kind = line.substr(0, sp), key = line.substr(sp + 1, tab - sp - 1);
            auto text = ootdialogue::Widen(line.substr(tab + 1).c_str());
            if (kind == "name") d.names[key] = std::move(text);
            else if (kind == "caption") d.captions[key] = std::move(text);
            else if (kind == "ui") d.words[key] = std::move(text);
        }
        d.ok = !d.cells.empty() && !d.spr.empty();
        spdlog::info("menu ui: {} sprites, {} icons, {} item cells, {} layout numbers, {} item names{}", d.spr.size(),
                     d.ico.size(), d.cells.size(), d.lay.size(), d.names.size(),
                     d.ok ? "" : " - incomplete: run tools/make_oot_menu.py");
    });
}

float L(const char* key, int i, float def = 0.0f) {
    const auto it = d.lay.find(key);
    return it != d.lay.end() && i < static_cast<int>(it->second.size()) ? it->second[i] : def;
}
const RECT* S(const std::string& key) {
    const auto it = d.spr.find(key);
    return it == d.spr.end() ? nullptr : &it->second;
}
const RECT* I(const std::string& key) {
    const auto it = d.ico.find(key);
    return it == d.ico.end() ? nullptr : &it->second;
}
std::wstring Word(const char* key, const wchar_t* def) {
    const auto it = d.words.find(key);
    return it == d.words.end() ? std::wstring(def) : it->second;
}
std::wstring Name(const std::string& icon, const char* fallback) {
    const auto it = d.names.find(icon);
    return it != d.names.end() ? it->second : ootdialogue::Widen(fallback);
}
std::wstring Caption(const std::string& icon) {
    const auto it = d.captions.find(icon);
    return it != d.captions.end() ? it->second : std::wstring();
}

// Render thread: the two textures (and the text files).
bool EnsureArt(ID3D11Device* device) {
    if (gpu.failed) return false;
    if (gpu.tried) return true;
    gpu.tried = true;
    LoadData();
    const HRESULT h1 = DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\ui\\menu.dds", nullptr, &gpu.sheet);
    const HRESULT h2 = DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\ui\\menu_icons.dds", nullptr, &gpu.icons);
    gpu.failed = !d.ok || FAILED(h1) || FAILED(h2);
    if (gpu.failed) {
        spdlog::warn("menu ui: art not loaded (data {}, menu.dds hr {:#x}, menu_icons.dds hr {:#x}); run tools/make_oot_menu.py",
                     d.ok, static_cast<unsigned>(h1), static_cast<unsigned>(h2));
    }
    return !gpu.failed;
}

// ---- drawing helpers (premultiplied colours, as the batch blends) ----
inline DirectX::XMVECTORF32 Col(float r, float g, float b, float a = 1.0f) { return {{{r * a, g * a, b * a, a}}}; }

void Put(DirectX::SpriteBatch& b, ID3D11ShaderResourceView* tex, const RECT* src, float x, float y, float w, float h,
         DirectX::FXMVECTOR c = DirectX::Colors::White, bool flipY = false) {
    if (!src || !tex) return;
    const RECT dst{static_cast<LONG>(std::lround(x)), static_cast<LONG>(std::lround(y)), static_cast<LONG>(std::lround(x + w)),
                   static_cast<LONG>(std::lround(y + h))};
    b.Draw(tex, dst, src, c, 0.0f, DirectX::XMFLOAT2{0, 0},
           flipY ? DirectX::SpriteEffects_FlipVertically : DirectX::SpriteEffects_None);
}
// centred, sized by height (width from the sprite's aspect) or by both
void PutC(DirectX::SpriteBatch& b, ID3D11ShaderResourceView* tex, const RECT* src, float cx, float cy, float w, float h,
          DirectX::FXMVECTOR c = DirectX::Colors::White, bool flipY = false) {
    Put(b, tex, src, cx - w * 0.5f, cy - h * 0.5f, w, h, c, flipY);
}
void Spr(DirectX::SpriteBatch& b, const std::string& key, float cx, float cy, float w, float h,
         DirectX::FXMVECTOR c = DirectX::Colors::White, bool flipY = false) {
    PutC(b, gpu.sheet.Get(), S(key), cx, cy, w, h, c, flipY);
}
float Aspect(const RECT* r) { return r ? static_cast<float>(r->right - r->left) / std::max(1L, r->bottom - r->top) : 1.0f; }

// An item icon from menu_icons.dds, in a square of side `size`. "#skyrimbow" = the Skyrim bow OoT's bow uses (user,
// 2026-11-29: the bow "should function like how the sword icon does and show the skyrim bow you have equipped"), from
// tools/make_weapon_icons.py's weapon_icons.dds.
constexpr const char* kSkyrimBow = "#skyrimbow";
void Icon(DirectX::SpriteBatch& b, const std::string& key, float cx, float cy, float size,
          DirectX::FXMVECTOR c = DirectX::Colors::White) {
    if (key == kSkyrimBow) {
        ID3D11ShaderResourceView* tex = nullptr;
        RECT rc{};
        std::wstring name;
        if (oothud::BowIcon(tex, rc, name)) PutC(b, tex, &rc, cx, cy, size, size, c);
        return;
    }
    PutC(b, gpu.icons.Get(), I(key), cx, cy, size, size, c);
}
// OoT's Fairy Bow icon -> the Skyrim bow's, when there is one (else the key as it was); name gets the bow's name.
std::string BowSwap(const std::string& key, std::wstring* name = nullptr) {
    if (key != "Weapon_Range_Bow") return key;
    ID3D11ShaderResourceView* tex = nullptr;
    RECT rc{};
    std::wstring n;
    if (!oothud::BowIcon(tex, rc, n)) return key;
    if (name && !n.empty()) *name = n;
    return kSkyrimBow;
}
bool HasIcon(const std::string& key) { return I(key) != nullptr; }

// The magic bar at any length: the dark base and the frame stretch; the green fill is tiled, one copy of the remake's
// segmented strip per `unit` pixels (100 magicka), so its segments keep their size however long the bar is.
void MagicBar(DirectX::SpriteBatch& b, float x, float cy, float w, float h, float frac, float unit) {
    auto* sheet = gpu.sheet.Get();
    const float y = cy - h * 0.5f;
    Put(b, sheet, S("mp base"), x, y, w, h);
    const RECT* fill = S("mp fill");
    const float filled = w * std::clamp(frac, 0.0f, 1.0f);
    if (fill && filled > 0.0f && unit > 1.0f) {
        const float srcW = static_cast<float>(fill->right - fill->left);
        for (float at = 0.0f; at < filled - 0.5f; at += unit) {
            const float piece = std::min(unit, filled - at);  // the last copy cut to the remainder
            const RECT part{fill->left, fill->top, fill->left + std::max(1L, static_cast<LONG>(srcW * piece / unit)), fill->bottom};
            Put(b, sheet, &part, x + at, y, piece, h);
        }
    }
    Put(b, sheet, S("mp frame"), x, y, w, h);
}

// The remake's count digits (NinDev-NumberDeco), right / bottom aligned; tint multiplies the white fill.
float DigitsWidth(const std::string& s, float h) {
    float w = 0.0f;
    for (char ch : s) {
        if (const RECT* r = S(std::string("digit ") + ch)) w += (r->right - r->left) * (h / std::max(1L, r->bottom - r->top)) * 0.8f;
    }
    return w;
}
void Digits(DirectX::SpriteBatch& b, const std::string& s, float right, float bottom, float h, DirectX::XMFLOAT3 tint = {1, 1, 1},
            float alpha = 1.0f) {
    float x = right - DigitsWidth(s, h);
    for (char ch : s) {
        const RECT* r = S(std::string("digit ") + ch);
        if (!r) continue;
        const float w = (r->right - r->left) * (h / std::max(1L, r->bottom - r->top));
        Put(b, gpu.sheet.Get(), r, x, bottom - h, w, h, Col(tint.x, tint.y, tint.z, alpha));
        x += w * 0.8f;
    }
}
std::string Grouped(int n) {  // 1000 -> "1,000", as the remake's rupee count
    std::string s = std::to_string(std::max(0, n));
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

// Text in the remake's face (Clarimo UD PE DemiBold, the dialogue font). align: 0 centre, 1 right end at x, -1 left.
float TextW(const std::wstring& s, float px) {
    if (!ootdialogue::r.text || s.empty()) return 0.0f;
    return ootdialogue::Measure(*ootdialogue::r.text, s) * px / ootdialogue::kTextPx;
}
void Text(DirectX::SpriteBatch& b, const std::wstring& s, float x, float cy, float px, int align = 0,
          DirectX::XMFLOAT4 col = {1, 1, 1, 1}, bool body = false) {
    if (!ootdialogue::r.text || s.empty()) return;
    // body: the remake's regular text face (Cetra Display Pro Regular) for descriptions; else its Medium
    const auto& f = body && ootdialogue::r.body ? *ootdialogue::r.body : *ootdialogue::r.text;
    const float sc = px / ootdialogue::kTextPx;
    const float w = ootdialogue::Measure(f, s) * sc;
    const float left = align == 0 ? x - w * 0.5f : align > 0 ? x - w : x;
    ootdialogue::Text(b, f, s, left, cy - f.GetLineSpacing() * sc * 0.52f, sc, col, col.w);
}

// ---- the menu's frame ----
struct Frame {
    float W, H, k, cx, cy;
    float X(float u) const { return cx + u * k; }
    float Y(float u) const { return cy + u * k; }
};

Frame MakeFrame(float W, float H) { return Frame{W, H, H / 2160.0f, W * 0.5f, H * 0.5f}; }

// Backdrop, the info panel's backdrop, then the header (DrawHeader). tab: 0 Map, 1 Equipment, 2 Items, 3 Shouts,
// 4 Powers, 5 Settings.
void DrawHeader(DirectX::SpriteBatch& b, const Frame& f, int tab);  // below

void DrawFrame(DirectX::SpriteBatch& b, const Frame& f, int tab, bool itemsBackground) {
    auto* sheet = gpu.sheet.Get();
    // everything under the menu: opaque, as the remake's menu
    Put(b, sheet, S("white"), 0, 0, f.W, f.H, Col(0.045f, 0.036f, 0.028f));
    if (itemsBackground) {
        const RECT* bg = S("bg items");
        const float u = L("bg.items", 2, 3.0f);
        if (bg) Put(b, sheet, bg, f.X(L("bg.items", 0)), f.Y(L("bg.items", 1)), (bg->right - bg->left) * u * f.k,
                    (bg->bottom - bg->top) * u * f.k);
    } else {
        Put(b, sheet, S("bg plain"), 0, f.Y(L("bg.left", 1)), f.X(L("bg.left", 2)), f.H, Col(0.62f, 0.55f, 0.48f));
    }
    {
        const float l = f.X(L("bg.info", 0));
        Put(b, sheet, S("bg info"), l, 0, f.W - l, f.H);
        Put(b, sheet, S("white"), l - 2.0f, 0, 3.0f, f.H, Col(0.55f, 0.43f, 0.25f, 0.55f));  // the panels' seam
    }
    DrawHeader(b, f, tab);
}

// The header alone (the Map tab draws it over its map): the wood band, tabs, hearts, magic, rupees, the page arrow.
void DrawHeader(DirectX::SpriteBatch& b, const Frame& f, int tab) {
    auto* sheet = gpu.sheet.Get();
    // header: the remake's wood band with its scrollwork, across the screen
    if (const RECT* hd = S("header")) {
        const float h = (hd->bottom - hd->top) * 2.0f * L("header", 1, 1.5f) * f.k * std::max(1.0f, f.W / (3840.0f * f.k));
        Put(b, sheet, hd, 0, f.Y(L("header", 0)), f.W, h);
    }
    // tabs
    // five tabs since the Settings tab (2026-11-29): the spacing and the selected box shrink by tabs[3] (default 0.85)
    // so LB / RB stay clear of the hearts and the rupees
    const float squeeze = L("tabs", 3, 0.75f);  // six tabs since the Map (2026-11-30)
    const float ty = f.Y(L("tabs", 0)), tsp = L("tabs", 1) * f.k * squeeze, tpx = L("tabs", 2) * f.k * 0.9f;
    constexpr int kTabCount = 6;
    const std::wstring labels[kTabCount] = {Word("tab.map", L"Map"), Word("tab.equipment", L"Equipment"),
                                            Word("tab.items", L"Items"), Word("tab.shouts", L"Shouts"),
                                            Word("tab.powers", L"Powers"), Word("tab.settings", L"Settings")};
    const float mid = (kTabCount - 1) * 0.5f;
    for (int i = 0; i < kTabCount; ++i) {
        const float tx = f.cx + (i - mid) * tsp;
        if (i == tab) {
            const float sw = L("tab.sel", 0) * f.k * squeeze, sh = L("tab.sel", 1) * f.k;
            Put(b, sheet, S("tab sel"), tx - sw * 0.5f, 0, sw, sh);
        }
        Text(b, labels[i], tx, ty, tpx, 0, i == tab ? DirectX::XMFLOAT4{1, 1, 1, 1} : DirectX::XMFLOAT4{0.88f, 0.84f, 0.76f, 1});
    }
    const float so = L("shoulder", 0) * f.k, sgh = L("shoulder", 1) * f.k;
    for (int i : {-1, 1}) {
        const RECT* g = S(i < 0 ? "btn LB" : "btn RB");
        PutC(b, sheet, g, f.cx + i * (mid * tsp + so), ty, sgh * Aspect(g), sgh);
    }
    // hearts and magic, top left (the remake's menu keeps them in its header)
    hearts::DrawHeartsAt(b, f.X(L("hearts", 0)), f.Y(L("hearts", 1)), L("hearts", 2) * f.k, L("hearts", 3) * f.k,
                         L("hearts", 4) * f.k);
    float mp = 0, mpMax = 0;
    int gold = 0;
    oothud::MenuStats(mp, mpMax, gold);
    if (mpMax > 0.0f) {
        const float x = f.X(L("magic", 0)), cy = f.Y(L("magic", 1)), h = L("magic", 2) * f.k;
        const float unit = L("magic", 3) * f.k;  // 100 magicka
        MagicBar(b, x, cy, unit * MagicLength(mpMax), h, mp / mpMax, unit);  // as long as the max magicka (as the HUD's)
    }
    // rupees, top right
    {
        const float rx = f.X(L("rupee", 0)), ry = f.Y(L("rupee", 1)), rs = L("rupee", 2) * f.k, dh = L("rupee", 3) * f.k;
        Spr(b, "rupee", rx, ry, rs, rs);
        const std::string n = Grouped(gold);
        Digits(b, n, rx + rs * 0.62f + DigitsWidth(n, dh), ry + dh * 0.5f, dh);
    }
    // the page arrow at the left edge
    const float as = L("arrow", 2) * f.k;
    Spr(b, "arrow", f.X(L("arrow", 0)), f.Y(L("arrow", 1)), as, as);
}

// Bottom right: "Select (A)  Back (B)" (select = false: Back only).
void DrawHints(DirectX::SpriteBatch& b, const Frame& f, bool select) {
    float x = f.X(L("hints", 0));
    const float y = f.Y(L("hints", 1)), px = L("hints", 2) * f.k, g = L("hints", 3) * f.k;
    const std::pair<std::wstring, const char*> items[2] = {{Word("back", L"Back"), "btn B"}, {Word("select", L"Select"), "btn A"}};
    for (int i = 0; i < (select ? 2 : 1); ++i) {
        Spr(b, items[i].second, x - g * 0.5f, y, g, g);
        x -= g + 10.0f * f.k * 2.0f;
        Text(b, items[i].first, x, y, px, 1);
        x -= TextW(items[i].first, px) + 70.0f * f.k;
    }
}

// The info panel: big picture, name, the ornament, the caption, a note (age / not found) in red under it.
void DrawInfo(DirectX::SpriteBatch& b, const Frame& f, const std::string& icon, const std::wstring& name,
              const std::wstring& caption, const std::wstring& note, bool dim) {
    const float ix = f.X(L("info.icon", 0)), iy = f.Y(L("info.icon", 1)), is = L("info.icon", 2) * f.k;
    if (!icon.empty()) Icon(b, icon, ix, iy, is, dim ? Col(0.55f, 0.55f, 0.55f, 0.85f) : DirectX::XMVECTORF32{{{1, 1, 1, 1}}});
    if (name.empty()) return;
    const float nx = f.X(L("info.name", 0));
    Text(b, name, nx, f.Y(L("info.name", 1)), L("info.name", 2) * f.k);
    const RECT* deco = S("deco");
    const float dw = L("info.deco", 2) * f.k;
    PutC(b, gpu.sheet.Get(), deco, f.X(L("info.deco", 0)), f.Y(L("info.deco", 1)), dw, dw / Aspect(deco));
    float y = L("info.caption", 1);
    const float px = L("info.caption", 2) * f.k, step = L("info.caption", 3), wrap = L("info.caption", 4) * f.k;
    if (!caption.empty() && ootdialogue::r.text) {
        const float sc = px / ootdialogue::kTextPx;
        const auto& cf = ootdialogue::r.body ? *ootdialogue::r.body : *ootdialogue::r.text;  // the regular face
        for (const auto& line : ootdialogue::Wrap(cf, caption, wrap / sc)) {
            Text(b, line, nx, f.Y(y), px, 0, {0.93f, 0.9f, 0.85f, 1}, true);
            y += step;
        }
    }
    if (!note.empty()) Text(b, note, nx, f.Y(std::max(y + step * 0.4f, L("info.note", 1))), L("info.note", 2) * f.k, 0,
                            {1.0f, 0.55f, 0.45f, 1});
}

// One cell: the shape (gold when its item is on RT), the cursor's darkening, the icon, the count, the cursor ring.
void DrawCell(DirectX::SpriteBatch& b, const Frame& f, float cx, float cy, int shape, bool onRt, bool cursorHere,
              const std::string& icon, bool usable, int count, bool full, float scale = 1.0f) {
    // scale: the Equipment tab's two rows draw their cells smaller (2026-11-29)
    const float size = 467.0f * L("shape.scale", 0, 1.5f) * f.k * scale;  // the half-res sprites cover the full 467 texels
    const std::string n = std::to_string(std::clamp(shape, 0, 13));
    Spr(b, (onRt ? "equip " : "cell ") + n, cx, cy, size, size);
    if (cursorHere) Spr(b, "inner " + n, cx, cy, size, size);
    const std::string sk = "shape." + n;
    const float bw = L(sk.c_str(), 0, 250.0f) * f.k * scale, bh = L(sk.c_str(), 1, 250.0f) * f.k * scale,
                fill = L(sk.c_str(), 2, 0.9f);
    if (!icon.empty()) {
        const std::string pose = icon + "_PouchIcon";  // the menu's own pose of the item, where the remake has one
        Icon(b, HasIcon(pose) ? pose : icon, cx, cy, std::max(bw, bh) * fill,
             usable ? DirectX::XMVECTORF32{{{1, 1, 1, 1}}} : Col(0.42f, 0.42f, 0.42f, 0.6f));
        if (count >= 0) {
            const DirectX::XMFLOAT3 tint = count == 0 ? DirectX::XMFLOAT3{1.0f, 0.5f, 0.42f}
                                         : full       ? DirectX::XMFLOAT3{0.5f, 0.95f, 0.38f}
                                                      : DirectX::XMFLOAT3{1, 1, 1};
            Digits(b, std::to_string(count), cx + bw * 0.5f + 3.0f * f.k, cy + bh * 0.5f + 3.0f * f.k, L("count", 0) * f.k, tint);
        }
    }
    if (cursorHere) {
        const float cs = 600.0f * L("shape.scale", 0, 1.5f) * f.k * scale;
        const float pulse = 0.85f + 0.15f * std::sin(static_cast<float>(NowNs() % 2000000000LL) / 2e9f * 6.2831853f);
        Spr(b, "cursor " + n, cx, cy, cs, cs, Col(1, 1, 1, pulse));
    }
}

// ---- Items page cells: where each OoT item lives, cursor moves between them ----
int CellCount() {
    LoadData();
    return static_cast<int>(d.cells.size());
}

// The catalogue slot shown in a cell (-1 none); potion = 1 / 2 for Skyrim's potion cells.
int CellSlot(const ootbridge::ItemsBlock& snap, int cell, int& potion) {
    potion = 0;
    if (cell < 0 || cell >= CellCount()) return -1;
    const auto& c = d.cells[cell];
    for (const auto& v : c.values) {
        if (v == "#potion1") potion = 1;
        if (v == "#potion2") potion = 2;
    }
    if (potion) return -1;
    const int count = static_cast<int>(std::min<std::uint32_t>(snap.slotCount, ootbridge::kMaxItemSlots));
    for (int i = 0; i < count; ++i) {
        for (const auto& v : c.values) {
            if (v == snap.slots[i].value) return i;
        }
    }
    return -1;
}

// The cell that shows an RT value (or potion kind), -1 none.
int CellOf(const ootbridge::ItemsBlock& snap, const char* value, int potionKind) {
    for (int i = 0; i < CellCount(); ++i) {
        int p = 0;
        const int s = CellSlot(snap, i, p);
        if (potionKind ? p == potionKind : (s >= 0 && value && *value && std::strcmp(snap.slots[s].value, value) == 0)) return i;
    }
    return -1;
}

// The cursor's next cell in a direction (the cells sit on the remake's irregular layout): the nearest cell that lies
// that way, sideways distance counting double; none that way = stay.
int Step(int cur, int dx, int dy) {
    const int n = CellCount();
    if (n == 0) return 0;
    cur = std::clamp(cur, 0, n - 1);
    for (int pass = 0; pass < 2; ++pass) {
        const int sx = pass == 0 ? (dx > 0) - (dx < 0) : 0, sy = pass == 0 ? 0 : (dy > 0) - (dy < 0);
        for (int rep = 0; rep < std::abs(pass == 0 ? dx : dy) && (sx || sy); ++rep) {
            int best = -1;
            float bestScore = 1e9f;
            for (int i = 0; i < n; ++i) {
                if (i == cur) continue;
                const float ox = d.cells[i].x - d.cells[cur].x, oy = d.cells[i].y - d.cells[cur].y;
                const float along = ox * sx + oy * sy, side = std::abs(ox * sy) + std::abs(oy * sx);
                if (along < 40.0f || side > along * 1.8f + 120.0f) continue;
                const float score = along + side * 2.0f;
                if (score < bestScore) {
                    bestScore = score;
                    best = i;
                }
            }
            if (best >= 0) cur = best;
        }
    }
    return cur;
}

// ---- the RB quick select's list: the Items page's cells that hold something to put on RT, in their order ----
bool QuickHas(const ootbridge::ItemsBlock& snap, int cell) {
    int potion = 0;
    const int s = CellSlot(snap, cell, potion);
    return potion != 0 || (s >= 0 && snap.slots[s].value[0] && snap.slots[s].owned);
}
int QuickCount(const ootbridge::ItemsBlock& snap) {
    int n = 0;
    for (int i = 0; i < CellCount(); ++i) n += QuickHas(snap, i) ? 1 : 0;
    return n;
}
int QuickCell(const ootbridge::ItemsBlock& snap, int index) {
    for (int i = 0; i < CellCount(); ++i) {
        if (QuickHas(snap, i) && index-- == 0) return i;
    }
    return -1;
}
int QuickIndexOf(const ootbridge::ItemsBlock& snap, int cell) {
    int n = 0;
    for (int i = 0; i < CellCount(); ++i) {
        if (!QuickHas(snap, i)) continue;
        if (i == cell) return n;
        ++n;
    }
    return -1;
}

}  // namespace menuui

// ---- the RB quick select (item_menu.inl's Draw calls this): the remake's ShortCut carousel - the screen dimmed, the
// items in a row across the middle in its item boxes, the cursor fixed in the centre with arrows beside it, the name
// under it, the buttons under that ----
namespace itemmenu {
void DrawQuick(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    using namespace menuui;
    ootbridge::ItemsBlock snap{};
    if (!Snapshot(snap) || !EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);
    const Frame f = MakeFrame(W, H);
    auto* sheet = gpu.sheet.Get();
    Put(b, sheet, S("white"), 0, 0, W, H, Col(0, 0, 0, 0.55f));
    const int n = QuickCount(snap);
    if (n == 0) return;
    const int cur = std::clamp(quickCursor.load(), 0, n - 1);
    const float rowY = f.Y(L("qs.row", 0)), box = L("qs.row", 1) * f.k, step = L("qs.row", 2) * f.k, cs = L("qs.row", 3) * f.k;
    const bool full = Unlimited();
    struct Shown {
        std::string icon, origIcon;
        std::wstring name, note;
        bool usable = true, onRt = false;
        int count = -1;
    };
    auto shown = [&](int index) {
        Shown sh;
        const int cell = QuickCell(snap, index);
        int potion = 0;
        const int s = CellSlot(snap, cell, potion);
        if (potion) {
            sh.icon = sh.origIcon = kPotionIcon[potion];
            sh.count = PotionCount(potion);
            sh.usable = sh.count > 0;
            sh.onRt = g_rtPotion.load() == potion;
            sh.name = Name(potion == 1 ? "#potion1" : "#potion2", potion == 1 ? "Health Potions" : "Magicka Potions");
            if (!sh.usable) sh.note = Word("no_potions", L"You have none of these");
        } else if (s >= 0) {
            const auto& slot = snap.slots[s];
            sh.origIcon = slot.icon;
            sh.name = Name(slot.icon, slot.name);
            sh.icon = BowSwap(slot.icon, &sh.name);
            sh.count = slot.count;
            sh.usable = slot.usable != 0;
            sh.onRt = std::strcmp(slot.value, snap.rtValue) == 0 && !g_rtScrubSeed && !g_rtPotion.load() && !thuum::OnRt();
            if (std::strcmp(slot.value, "ScrubBusinessSeed") == 0) sh.onRt = g_rtScrubSeed;
            if (!sh.usable) sh.note = slot.ageBlocked == 2 ? Word("child_only", L"Child Only") : Word("adult_only", L"Adult Only");
        }
        return sh;
    };
    // the row: each item once, at its signed distance from the cursor round the carousel; fading toward the edges
    const int reach = std::min(4, n / 2);  // each item once: up to 4 each side
    for (int pass = 0; pass < 2; ++pass) {  // far ones first, the centre last (drawn over its neighbours)
        for (int d = -reach; d <= reach; ++d) {
            if ((pass == 1) != (d == 0)) continue;
            if (d > 0 && n == 2 * d) continue;  // an even count: the opposite item once, on the left
            const int idx = ((cur + d) % n + n) % n;
            const Shown sh = shown(idx);
            const float a = std::clamp(1.0f - (std::abs(d) - 2.5f) / 1.5f, 0.0f, 1.0f);
            if (a <= 0.0f) continue;
            const float sc = d == 0 ? 1.1f : 1.0f, x = f.cx + d * step, sz = box * sc;
            if (sh.onRt) Spr(b, "hud item glow", x, rowY, sz * 1.08f, sz * 1.08f, Col(1.0f, 0.82f, 0.35f, a));
            Spr(b, "hud item", x, rowY, sz, sz, Col(1, 1, 1, a));
            Icon(b, sh.icon, x, rowY, sz * 0.68f, sh.usable ? Col(1, 1, 1, a) : Col(0.42f, 0.42f, 0.42f, 0.6f * a));
            if (sh.count >= 0 && !sh.icon.empty()) {
                const DirectX::XMFLOAT3 tint = sh.count == 0 ? DirectX::XMFLOAT3{1.0f, 0.5f, 0.42f}
                                             : full           ? DirectX::XMFLOAT3{0.5f * a, 0.95f * a, 0.38f * a}
                                                              : DirectX::XMFLOAT3{a, a, a};
                Digits(b, std::to_string(sh.count), x + sz * 0.4f, rowY + sz * 0.42f, L("count", 0) * f.k, tint);
            }
        }
    }
    // the cursor, its arrows, the name
    const float pulse = 0.88f + 0.12f * std::sin(static_cast<float>(NowNs() % 1500000000LL) / 1.5e9f * 6.2831853f);
    Spr(b, "qs cursor", f.cx, rowY, cs, cs, Col(1, 1, 1, pulse));
    if (n > 1) {
        const float ad = L("qs.arrows", 0) * f.k, as = L("qs.arrows", 1) * f.k;
        const RECT* ar = S("arrow");
        PutC(b, sheet, ar, f.cx - ad, rowY, as, as);
        if (ar) {
            const RECT d{static_cast<LONG>(f.cx + ad - as * 0.5f), static_cast<LONG>(rowY - as * 0.5f),
                         static_cast<LONG>(f.cx + ad + as * 0.5f), static_cast<LONG>(rowY + as * 0.5f)};
            b.Draw(sheet, d, ar, DirectX::Colors::White, 0.0f, DirectX::XMFLOAT2{0, 0}, DirectX::SpriteEffects_FlipHorizontally);
        }
    }
    const Shown c = shown(cur);
    menuui::Text(b, c.name, f.cx, f.Y(L("qs.text", 0)), L("qs.text", 1) * f.k);
    if (!c.note.empty()) {
        menuui::Text(b, c.note, f.cx, f.Y(L("qs.text", 0)) + L("qs.text", 1) * f.k * 1.1f, L("qs.text", 1) * f.k * 0.8f, 0,
             {1.0f, 0.55f, 0.45f, 1});
    }
    // title and buttons
    menuui::Text(b, Word("quick", L"Quick Select"), f.cx, f.Y(L("qs.title", 0)), L("qs.title", 1) * f.k, 0, {0.95f, 0.9f, 0.8f, 1});
    {
        const float y = f.Y(L("qs.hint", 0)), px = L("qs.hint", 1) * f.k, g = px * 1.05f;
        const std::wstring sel = Word("select", L"Select"), back = Word("back", L"Back");
        const RECT* rb = S("btn RB");
        const float rbw = g * Aspect(rb);
        const float total = rbw + 12 * f.k + TextW(sel, px) + 90 * f.k + g + 12 * f.k + TextW(back, px);
        float x = f.cx - total * 0.5f;
        PutC(b, sheet, rb, x + rbw * 0.5f, y, rbw, g);
        x += rbw + 12 * f.k;
        menuui::Text(b, sel, x, y, px, -1);
        x += TextW(sel, px) + 90 * f.k;
        Spr(b, "btn B", x + g * 0.5f, y, g, g);
        x += g + 12 * f.k;
        menuui::Text(b, back, x, y, px, -1);
    }
}
}  // namespace itemmenu

// ---- the Equipment tab (item_menu.inl's Draw calls this): the remake's equipment cells - the boots (the pair d-pad
// down puts on is gold, "Worn" under the pair Link has on) and the tunics (2026-11-29: Kokiri, Goron, Zora; the worn
// one gold and "Worn"; adult only) side by side, and under them d-pad up (2026-12-01, the mask system: the Lens of Truth
// and the remake's ten masks; the one d-pad up puts on is gold, "Worn" while it is on). Cell places: EquipCellPos. ----
namespace itemmenu {
void DrawEquipment(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    using namespace menuui;
    ootbridge::ItemsBlock snap{};
    if (!Snapshot(snap) || !EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);
    const Frame f = MakeFrame(W, H);
    DrawFrame(b, f, 1, false);  // the Equipment tab
    const int cur = std::clamp(equipCursor.load(), 0, kEquipCells - 1);
    const int dpad = DpadBoot();
    constexpr float kScale = 0.6f, kHeadScale = 0.55f, kRow0Head = -730.0f, kHeadHead = -150.0f;
    const auto heading = [&](const char* glyph, const std::wstring& text, float x0, float y) {
        float x = f.X(x0 - 150.0f);
        if (glyph) {
            Spr(b, glyph, x, f.Y(y), 90.0f * f.k, 90.0f * f.k);
            x += 70.0f * f.k;
        }
        menuui::Text(b, text, x, f.Y(y), 80.0f * f.k, -1, {0.95f, 0.9f, 0.8f, 1});
    };
    const auto pos = [&](int c, float& x, float& y) {
        int row;
        float mx, my;
        EquipCellPos(c, row, mx, my);
        x = f.X(mx), y = f.Y(my);
    };
    const auto worn = [&](float x, float y, float scale) {
        menuui::Text(b, Word("worn", L"Worn"), x, y + 345.0f * scale * f.k, 52.0f * f.k, 0, {0.75f, 0.95f, 0.6f, 1});
    };
    const auto slotOf = [&](const char* value) -> const ootbridge::ItemSlot* {
        for (std::uint32_t i = 0; i < std::min<std::uint32_t>(snap.slotCount, ootbridge::kMaxItemSlots); ++i) {
            if (std::strcmp(snap.slots[i].value, value) == 0) return &snap.slots[i];
        }
        return nullptr;
    };
    std::string infoIcon;
    std::wstring infoName, infoCaption, infoNote;
    bool infoDim = false;
    // the boots: "Boots" with d-pad down's glyph, as the HUD's d-pad
    heading("xbox DOWN", Word("boots", L"Boots"), kEqX0, kRow0Head);
    for (int k = 0; k < 2; ++k) {
        const ootbridge::ItemSlot* slot = slotOf(kBootValues[k]);
        const bool owned = slot && slot->owned, usable = owned && slot->usable;
        float x, y;
        pos(k, x, y);
        DrawCell(b, f, x, y, 16, owned && dpad == k + 1, k == cur, owned ? std::string(slot->icon) : std::string(), usable, -1,
                 false, kScale);
        if (owned && snap.bootsValid && snap.boots == k + 1) worn(x, y, kScale);
        if (k != cur) continue;
        if (owned) {
            infoIcon = slot->icon;
            infoName = Name(slot->icon, slot->name);
            infoCaption = Caption(slot->icon);
            infoDim = !usable;
            if (!usable) infoNote = slot->ageBlocked == 2 ? Word("child_only", L"Child Only") : Word("adult_only", L"Adult Only");
            else if (dpad != k + 1) infoNote = Word("boots_hint", L"Select: put them on D-pad down");
        } else {
            infoNote = Word("not_owned", L"Not found yet");
        }
    }
    // the tunics
    heading(nullptr, Word("tunics", L"Tunics"), kEqTunicX0, kRow0Head);
    const int tunic = WornTunic();
    const bool child = g_linkChild;
    for (int k = 0; k < 3; ++k) {
        const bool owned = TunicOwned(k), usable = owned && (!child || k == 0);
        float x, y;
        pos(kTunicCell0 + k, x, y);
        const bool here = kTunicCell0 + k == cur;
        DrawCell(b, f, x, y, 16, owned && tunic == k, here, owned ? std::string(kTunicIcons[k]) : std::string(), usable, -1,
                 false, kScale);
        if (owned && tunic == k) worn(x, y, kScale);
        if (!here) continue;
        if (owned) {
            infoIcon = kTunicIcons[k];
            infoName = Name(kTunicIcons[k], kTunicNames[k]);
            infoCaption = Caption(kTunicIcons[k]);
            infoDim = !usable;
            if (!usable) infoNote = Word("adult_only", L"Adult Only");
            else if (tunic != k) infoNote = Word("tunic_hint", L"Select: wear it");
        } else {
            infoNote = Word("not_owned", L"Not found yet");
        }
        if (usable && !TunicsKnown()) infoNote = L"Skyrim side only: restart the reader so OoT Link changes too";
    }
    // d-pad up: the Lens of Truth, then the masks (child Link's, as in OoT)
    heading("xbox UP", Word("dpad_up", L"D-pad Up"), kEqX0, kHeadHead);
    const int head = DpadHead();
    const bool headOn = HeadOn();
    const ootbridge::ItemSlot* lens = slotOf("GlassTruth");
    for (int h = 0; h < kHeadCells; ++h) {
        const int c = kHeadCell0 + h;
        std::string icon;
        std::wstring fallback;
        bool owned, usable;
        if (h == 0) {
            owned = lens && lens->owned;
            usable = owned;
            icon = "Armor_GlassTruth";
            fallback = L"Lens of Truth";
        } else {
            owned = MaskOwned(h - 1);
            usable = owned && child;
            icon = std::string("Armor_Child_Mask_") + ootbridge::kMaskKinds[h - 1];
            fallback = L"Mask";
        }
        float x, y;
        pos(c, x, y);
        const bool on = owned && head == h + 1;
        DrawCell(b, f, x, y, 16, on, c == cur, owned ? icon : std::string(), usable, -1, false, kHeadScale);
        if (on && headOn) worn(x, y, kHeadScale);
        if (c != cur) continue;
        if (owned) {
            infoIcon = icon;
            infoName = Name(icon, h == 0 && lens ? lens->name : "");
            if (infoName.empty()) infoName = fallback;
            infoCaption = Caption(icon);
            infoDim = !usable;
            if (!usable) infoNote = Word("child_only", L"Child Only");
            else if (head != h + 1) infoNote = Word("head_hint", L"Select: put it on D-pad up");
            else if (h > 0) infoNote = Word("head_mask_hint", L"D-pad up: put it on or take it off");
        } else {
            infoNote = Word("not_owned", L"Not found yet");
        }
    }
    if (NowNsI() < noticeUntilNs.load()) {
        switch (notice.load()) {
            case 1: infoNote = Word("child_only", L"Child Only"); break;
            case 2: infoNote = Word("adult_only", L"Adult Only"); break;
            case 3: infoNote = Word("not_owned", L"Not found yet"); break;
            case 5: infoNote = L"Restart the reader to change D-pad up"; break;
            default: break;
        }
    }
    DrawInfo(b, f, infoIcon, infoName, infoCaption, infoNote, infoDim);
    DrawHints(b, f, !infoIcon.empty());
}
}  // namespace itemmenu

// ---- the Items page (item_menu.inl's Draw calls this) ----
namespace itemmenu {
void DrawItemsPage(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    using namespace menuui;
    ootbridge::ItemsBlock snap{};
    if (!Snapshot(snap) || !EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);
    const Frame f = MakeFrame(W, H);
    DrawFrame(b, f, 2, true);  // the Items tab (Map | Equipment | Items | Shouts | Powers | Settings)
    const int cur = std::clamp(cursor.load(), 0, std::max(0, CellCount() - 1));
    const bool full = Unlimited();
    std::string infoIcon;
    std::wstring infoName, infoCaption, infoNote;
    bool infoDim = false;
    for (int i = 0; i < CellCount(); ++i) {
        const auto& c = d.cells[i];
        int potion = 0;
        const int s = CellSlot(snap, i, potion);
        std::string icon;
        bool usable = true, onRt = false;
        int count = -1;
        if (potion) {
            icon = kPotionIcon[potion];
            count = PotionCount(potion);
            usable = count > 0;
            onRt = g_rtPotion.load() == potion;
        } else if (s >= 0) {
            const auto& slot = snap.slots[s];
            if (slot.value[0] && slot.owned) {
                icon = BowSwap(slot.icon);  // the bow cell shows the Skyrim bow in use
                count = slot.count;
                usable = slot.usable != 0;
            }
            onRt = slot.value[0] && std::strcmp(slot.value, snap.rtValue) == 0 && !g_rtScrubSeed && !g_rtPotion.load() &&
                   !thuum::OnRt();
            if (std::strcmp(slot.value, "ScrubBusinessSeed") == 0) onRt = g_rtScrubSeed;
        }
        const float x = f.X(c.x), y = f.Y(c.y);
        DrawCell(b, f, x, y, c.shape, onRt, i == cur, icon, usable, count, full && count > 0);
        if (i != cur) continue;
        if (potion) {
            const std::string key = potion == 1 ? "#potion1" : "#potion2";
            infoIcon = icon;
            infoName = Name(key, potion == 1 ? "Health Potions" : "Magicka Potions");
            infoCaption = Caption(key);
            if (count <= 0) infoNote = Word("no_potions", L"You have none of these");
        } else if (!icon.empty()) {
            const auto& slot = snap.slots[s];
            infoIcon = icon;
            infoName = Name(slot.icon, slot.name);  // the remake's name and caption, by OoT's own icon
            if (icon == kSkyrimBow) BowSwap(slot.icon, &infoName);  // ...but the Skyrim bow's name
            infoCaption = Caption(slot.icon);
            infoDim = !usable;
            if (!usable) infoNote = slot.ageBlocked == 2 ? Word("child_only", L"Child Only") : Word("adult_only", L"Adult Only");
        }
    }
    if (notice.load() == 3 && NowNsI() < noticeUntilNs.load()) infoNote = Word("not_owned", L"Not found yet");
    DrawInfo(b, f, infoIcon, infoName, infoCaption, infoNote, infoDim);
    DrawHints(b, f, !infoIcon.empty());
}
}  // namespace itemmenu

// ---- the Thu'um page (thuum_menu.inl's Draw calls this) ----
namespace thuum {
void DrawPage(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H, const std::vector<Entry>& list, int cur) {
    using namespace menuui;
    if (!EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);
    const Frame f = MakeFrame(W, H);
    const bool shouts = g_showShouts.load();
    DrawFrame(b, f, shouts ? 3 : 4, false);
    const int n = static_cast<int>(list.size());
    const int cols = std::max(1, static_cast<int>(L("thuum.grid", 4, 6)));
    // pages of 5 rows: the one the cursor is on (the cursor runs on through them; Tick's grid spans the whole list)
    constexpr int kRows = 5;
    const int perPage = cols * kRows, pages = std::max(1, (n + perPage - 1) / perPage);
    const int pageNo = std::clamp(cur, 0, std::max(0, n - 1)) / perPage, first = pageNo * perPage;
    for (int i = first; i < std::min(n, first + perPage); ++i) {
        const auto& e = list[i];
        const int at = i - first;
        const float x = f.X(L("thuum.grid", 0) + (at % cols) * L("thuum.grid", 2)), y = f.Y(L("thuum.grid", 1) + (at / cols) * L("thuum.grid", 3));
        const int shape = e.shout ? 10 : 12;
        DrawCell(b, f, x, y, shape, e.id == g_onRt.load(), i == cur, e.shout ? "#shout" : "#power", true, -1, false);
        if (e.shout) {  // three pips under the icon: the words unlocked
            const float pd = 30.0f * f.k, py = y + L(("shape." + std::to_string(shape)).c_str(), 1, 300.0f) * f.k * 0.5f - pd;
            for (int w = 0; w < 3; ++w) {
                Spr(b, "white", x + (w - 1) * pd * 1.6f, py, pd, pd,
                    w < e.words ? Col(1.0f, 0.82f, 0.35f) : Col(0.22f, 0.2f, 0.2f, 0.9f));
            }
        }
    }
    if (pages > 1) {  // the page dots under the grid, the lit one this page; arrows when there are pages each way
        const float py = f.Y(L("thuum.grid", 1) + kRows * L("thuum.grid", 3) - L("thuum.grid", 3) * 0.35f);
        const float gx = f.X(L("thuum.grid", 0) + (cols - 1) * 0.5f * L("thuum.grid", 2));
        const float dot = 26.0f * f.k, gap = 52.0f * f.k;
        for (int k = 0; k < pages; ++k) {
            Spr(b, k == pageNo ? "page on" : "page off", gx + (k - (pages - 1) * 0.5f) * gap, py, dot, dot);
        }
        const float as = 110.0f * f.k, ax = (pages - 1) * 0.5f * gap + 90.0f * f.k;
        const RECT* ar = S("arrow");
        if (pageNo > 0) PutC(b, gpu.sheet.Get(), ar, gx - ax, py, as, as);
        if (pageNo < pages - 1 && ar) {
            const RECT d{static_cast<LONG>(gx + ax - as * 0.5f), static_cast<LONG>(py - as * 0.5f),
                         static_cast<LONG>(gx + ax + as * 0.5f), static_cast<LONG>(py + as * 0.5f)};
            b.Draw(gpu.sheet.Get(), d, ar, DirectX::Colors::White, 0.0f, DirectX::XMFLOAT2{0, 0},
                   DirectX::SpriteEffects_FlipHorizontally);
        }
    }
    if (n == 0) {
        Text(b, shouts ? Word("shouts_none", L"No shouts learned yet") : Word("powers_none", L"No powers learned yet"),
             f.X(-800), f.Y(0), 70.0f * f.k);
        DrawHints(b, f, false);
        return;
    }
    const auto& e = list[std::clamp(cur, 0, n - 1)];
    std::wstring cap = e.shout ? Word("shout", L"Shout")
                     : e.greater ? Word("power_greater", L"Greater Power: once a day")
                                 : Word("power_lesser", L"Lesser Power: as often as you like");
    if (e.shout) {
        std::wstring w = Word("words", L"Words of Power learned: {0} of 3");
        if (const auto p = w.find(L"{0}"); p != std::wstring::npos) w.replace(p, 3, std::to_wstring(e.words));
        cap += L". " + w;
    }
    DrawInfo(b, f, e.shout ? "#shout" : "#power", ootdialogue::Widen(e.name.c_str()), cap, L"", false);
    DrawHints(b, f, true);
}
}  // namespace thuum
