// The bridge menu's Map tab: Skyrim's world maps drawn in the OoT remake's style. User, 2026-11-30: "can you resdesign
// skyrims map in OOT style and add it to a menu tab in our custom back menu?", with screenshots of the remake's map
// (the tapestry through soft clouds at the screen's edges, the compass rose, Navi for Link, "Move / Zoom / Current
// Location / Back"; zoomed in, place names on parchment scroll banners); "zooming in should give us more info like town
// locations like in oot"; "dont forget solestheim and the other DLC areas it should also swap to those maps".
// Included by plugin.cpp inside its anonymous namespace after menu_ui.inl (its art and drawing helpers).
//
// Maps: tools/make_skyrim_map.py from the user's own plugins - textures\oot\ui\map_<name>.dds (Tamriel, Blackreach,
// the Forgotten Vale, the Soul Cairn, Solstheim) and SKSE\Plugins\OoTBridgeMap.txt (each map's worldspace and world
// rectangle, every map marker). The map shown is the player's worldspace's (a worldspace that uses its parent's map
// data - the walled cities - shows the parent's); indoors, the last one the player was outside in. Map markers show
// once discovered (ExtraMapMarker kVisible), with the game's own names; cities and towns are drawn on the map itself.

namespace menumap {

struct MapDef {
    std::string name, plugin, dds;
    std::uint32_t local = 0;
    float wx0 = 0, wx1 = 1, wy0 = 0, wy1 = 1;
    int w = 1, h = 1;
    RE::TESWorldSpace* world = nullptr;
    bool resolved = false;
};
struct MarkerDef {
    int map = -1;
    std::string plugin;
    std::uint32_t local = 0;
    int kind = 0;  // TNAM as the plugin stores it: 3 a city, 2 a town (make_skyrim_map.py)
    float x = 0, y = 0;
};
std::vector<MapDef> g_maps;
std::vector<MarkerDef> g_markers;
std::once_flag g_loadOnce;
constexpr int kCity = 3, kTown = 2;

void Load() {
    std::call_once(g_loadOnce, [] {
        std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeMap.txt");
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            const auto tab = line.find('\t');
            if (tab == std::string::npos) continue;
            const std::string kind = line.substr(0, tab);
            std::istringstream in(line.substr(tab + 1));
            if (kind == "map") {
                MapDef m;
                std::string local;
                in >> m.name >> m.plugin >> local >> m.dds >> m.wx0 >> m.wx1 >> m.wy0 >> m.wy1 >> m.w >> m.h;
                m.local = static_cast<std::uint32_t>(std::stoul(local, nullptr, 16));
                g_maps.push_back(std::move(m));
            } else if (kind == "marker") {
                MarkerDef k;
                std::string map, local;
                in >> map >> k.plugin >> local >> k.kind >> k.x >> k.y;
                k.local = static_cast<std::uint32_t>(std::stoul(local, nullptr, 16));
                for (int i = 0; i < static_cast<int>(g_maps.size()); ++i) {
                    if (g_maps[i].name == map) k.map = i;
                }
                if (k.map >= 0) g_markers.push_back(std::move(k));
            }
        }
        spdlog::info("map: {} maps, {} map markers{}", g_maps.size(), g_markers.size(),
                     g_maps.empty() ? " - none: run tools/make_skyrim_map.py" : "");
    });
}

// The map for a worldspace (main thread): its own, else its parent's when it uses the parent's map data.
int MapForWorld(RE::TESWorldSpace* w) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    for (int depth = 0; w && depth < 4; ++depth) {
        for (int i = 0; i < static_cast<int>(g_maps.size()); ++i) {
            auto& m = g_maps[i];
            if (!m.resolved) {
                m.resolved = true;
                m.world = dh ? dh->LookupForm<RE::TESWorldSpace>(m.local, m.plugin) : nullptr;
            }
            if (m.world == w) return i;
        }
        if (w->parentWorld && w->parentUseFlags.any(RE::TESWorldSpace::ParentUseFlag::kUseMapData)) w = w->parentWorld;
        else break;
    }
    return -1;
}

// Where the player last stood on a map (main thread; indoors the map shows this).
struct Where {
    int map = -1;
    float x = 0, y = 0, heading = 0;
    bool live = false;  // he is on that map now
} g_where;

void Track(RE::PlayerCharacter* p) {
    static int n = 0;
    if (!p || (++n % 8) != 0) return;
    Load();
    auto* w = p->GetWorldspace();
    const int m = w ? MapForWorld(w) : -1;
    if (m >= 0) {
        const auto pos = p->GetPosition();
        g_where = {m, pos.x, pos.y, p->GetAngleZ(), true};
    } else {
        g_where.live = false;
    }
}

// ---- what the render thread draws ----
struct Label {
    float px, py;  // map pixels
    std::wstring name;
    int kind = 0;
    bool travel = false;
};
struct View {
    int map = -1;
    float cx = 0, cy = 0, zoom = 1.0f;  // the map pixel at the screen's centre; 1 = the whole map fits
    bool player = false, indoors = false;
    float ppx = 0, ppy = 0, heading = 0;
    std::vector<Label> marks;
};
std::mutex g_mutex;
View g_view;

float ToPx(const MapDef& m, float wx) { return (wx - m.wx0) / (m.wx1 - m.wx0) * m.w; }
float ToPy(const MapDef& m, float wy) { return (m.wy1 - wy) / (m.wy1 - m.wy0) * m.h; }

// The tab came up (main thread): the map to show, the player on it, the discovered places with their names.
void Open(RE::PlayerCharacter* p) {
    Load();
    Track(p);
    View v;
    v.map = g_where.map >= 0 ? g_where.map : (g_maps.empty() ? -1 : 0);
    if (v.map < 0) {
        std::lock_guard lock(g_mutex);
        g_view = v;
        return;
    }
    const auto& m = g_maps[v.map];
    v.player = g_where.map == v.map;
    v.indoors = !g_where.live;
    v.ppx = ToPx(m, g_where.x);
    v.ppy = ToPy(m, g_where.y);
    v.heading = g_where.heading;
    v.cx = v.player ? v.ppx : m.w * 0.5f;
    v.cy = v.player ? v.ppy : m.h * 0.5f;
    v.zoom = 1.0f;
    auto* dh = RE::TESDataHandler::GetSingleton();
    int shown = 0;
    for (const auto& k : g_markers) {
        if (k.map != v.map || !dh) continue;
        auto* ref = dh->LookupForm<RE::TESObjectREFR>(k.local, k.plugin);
        auto* xm = ref ? ref->extraList.GetByType<RE::ExtraMapMarker>() : nullptr;
        auto* md = xm ? xm->mapData : nullptr;
        if (!md || !md->flags.any(RE::MapMarkerData::Flag::kVisible)) continue;  // not discovered yet
        const char* nm = md->locationName.GetFullName();
        v.marks.push_back({ToPx(m, k.x), ToPy(m, k.y), ootdialogue::Widen(nm ? nm : ""), k.kind,
                           md->flags.any(RE::MapMarkerData::Flag::kCanTravelTo)});
        ++shown;
    }
    spdlog::info("map: {} shown ({}{}), {} places discovered", m.name, v.player ? "Link on it" : "Link not on it",
                 v.indoors ? ", indoors: the last place outside" : "", shown);
    std::lock_guard lock(g_mutex);
    g_view = std::move(v);
}

// Main thread, every frame the tab is up: the left stick / d-pad move the map, the right stick zooms, X goes back to
// the player ("Current Location").
void Tick(int dx, int dy, float lx, float ly, float ry, bool locate, long long nowNs) {
    static long long last = 0;
    const float dt = last ? std::clamp(static_cast<float>(nowNs - last) / 1e9f, 0.0f, 0.1f) : 0.0f;
    last = nowNs;
    std::lock_guard lock(g_mutex);
    auto& v = g_view;
    if (v.map < 0) return;
    const auto& m = g_maps[v.map];
    if (locate && v.player) {
        v.cx = v.ppx;
        v.cy = v.ppy;
        v.zoom = std::max(v.zoom, 2.6f);
    }
    const float dead = 0.2f;
    if (std::abs(ry) > dead) v.zoom = std::clamp(v.zoom * std::exp(ry * 1.8f * dt), 1.0f, 6.0f);
    const float span = static_cast<float>(std::max(m.w, m.h)) / v.zoom;  // about the visible width, map pixels
    if (std::abs(lx) > dead) v.cx += lx * span * 0.6f * dt;
    if (std::abs(ly) > dead) v.cy -= ly * span * 0.6f * dt;
    v.cx += dx * span * 0.12f;
    v.cy += dy * span * 0.12f;
    v.cx = std::clamp(v.cx, 0.0f, static_cast<float>(m.w));
    v.cy = std::clamp(v.cy, 0.0f, static_cast<float>(m.h));
}

// ---- render thread ----
struct Gpu {
    std::unordered_map<int, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> tex;
    std::unordered_map<int, bool> failed;
} gpu;

ID3D11ShaderResourceView* MapTex(ID3D11Device* device, int map) {
    if (map < 0 || map >= static_cast<int>(g_maps.size()) || gpu.failed[map]) return nullptr;
    auto& t = gpu.tex[map];
    if (!t) {
        const std::wstring path = L"Data\\textures\\oot\\ui\\" + ootdialogue::Widen(g_maps[map].dds.c_str());
        if (FAILED(DirectX::CreateDDSTextureFromFile(device, path.c_str(), nullptr, &t))) {
            gpu.failed[map] = true;
            spdlog::warn("map: {} not loaded", g_maps[map].dds);
            return nullptr;
        }
    }
    return t.Get();
}

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    using namespace menuui;
    if (!EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);
    View v;
    {
        std::lock_guard lock(g_mutex);
        v = g_view;
    }
    const Frame f = MakeFrame(W, H);
    auto* sheet = menuui::gpu.sheet.Get();
    const float t = static_cast<float>(NowNs() % 600000000000LL) / 1e9f;
    Put(b, sheet, S("white"), 0, 0, W, H, Col(0.76f, 0.58f, 0.3f));  // the parchment round the map
    auto* tex = MapTex(device, v.map);
    if (tex && v.map >= 0) {
        const auto& m = g_maps[v.map];
        const float scale = std::min(W / m.w, H / m.h) * v.zoom;
        const float ox = W * 0.5f - v.cx * scale, oy = H * 0.5f - v.cy * scale;
        const RECT dst{static_cast<LONG>(ox), static_cast<LONG>(oy), static_cast<LONG>(ox + m.w * scale),
                       static_cast<LONG>(oy + m.h * scale)};
        b.Draw(tex, dst, nullptr, DirectX::Colors::White);  // the whole map texture
        auto sx = [&](float px) { return ox + px * scale; };
        auto sy = [&](float py) { return oy + py * scale; };
        // places found: an icon from a little way in; zoomed in, cities, towns and every place found get their name on
        // the remake's scroll banner (towns first, so places don't hide them)
        const bool names = v.zoom >= 1.8f;
        const float icon = std::clamp(0.022f * H * std::sqrt(v.zoom), 0.02f * H, 0.045f * H);
        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& k : v.marks) {
                const bool town = k.kind == kCity || k.kind == kTown;
                if ((pass == 0) == town) continue;
                const float x = sx(k.px), y = sy(k.py);
                if (x < -0.1f * W || x > 1.1f * W || y < -0.1f * H || y > 1.1f * H) continue;
                if (!town && v.zoom >= 1.25f) Spr(b, "map door", x, y, icon, icon);
                if (!names && !(town && v.zoom >= 1.25f)) continue;
                const float px = (town ? 0.026f : 0.021f) * H;
                const float tw = TextW(k.name, px), bh = px * 1.9f, bw = tw + bh * 1.6f;
                const float by = y - (town ? 0.045f * H : icon * 0.5f + bh * 0.55f);
                Spr(b, "map banner", x, by, bw, bh);
                menuui::Text(b, k.name, x, by, px, 0, {0.2f, 0.14f, 0.07f, 1});
            }
        }
        // Link: Navi glowing where he is, the arrow the way he faces (the remake's map has Navi for Link)
        if (v.player) {
            const float x = sx(v.ppx), y = sy(v.ppy), s = 0.05f * H, pulse = 0.85f + 0.15f * std::sin(t * 4.0f);
            if (const RECT* ar = S("map arrow")) {
                const float aw = static_cast<float>(ar->right - ar->left), ah = static_cast<float>(ar->bottom - ar->top);
                b.Draw(sheet, DirectX::XMFLOAT2{x, y}, ar, Col(1, 1, 1, v.indoors ? 0.5f : 1.0f), v.heading,
                       DirectX::XMFLOAT2{aw * 0.5f, ah * 0.85f}, s * 0.9f / aw);
            }
            Spr(b, "navi", x, y, s * pulse, s * pulse, Col(1, 1, 1, v.indoors ? 0.6f : 1.0f));
        }
    } else {
        menuui::Text(b, L"No map here", f.cx, f.cy, 0.04f * H, 0, {0.25f, 0.17f, 0.08f, 1});
    }
    // the remake's clouds round the edges (one soft frame, breathing a little) and its compass rose, faint, bottom left
    {
        const float breathe = 1.0f + 0.01f * std::sin(t * 0.4f);
        Spr(b, "map clouds", W * 0.5f, H * 0.5f, W * breathe, H * breathe);
        const float ds = 0.36f * H;
        Spr(b, "map deco", ds * 0.42f, H - ds * 0.42f, ds, ds, Col(1, 1, 1, 0.45f));
    }
    if (v.indoors && v.player) {
        menuui::Text(b, L"Indoors: where you last were outside", f.cx, 0.14f * H, 0.024f * H, 0, {0.25f, 0.17f, 0.08f, 1});
    }
    DrawHeader(b, f, 0);  // the menu's header and tabs over the map (the Map tab is the first)
    // bottom right, as the remake's map: Move (LS)  Zoom (RS)  Current Location (X)  Back (B)
    {
        const float y = 0.955f * H, px = 0.026f * H, g = px * 1.15f;
        const std::pair<std::wstring, const char*> items[4] = {
            {L"Move", "xbox LS"}, {L"Zoom", "xbox RS"}, {L"Current Location", "btn X"}, {Word("back", L"Back"), "btn B"}};
        float total = 0.0f;
        for (const auto& it : items) total += TextW(it.first, px) + g + 0.03f * H;
        const RECT* bar = S("action bar");
        PutC(b, sheet, bar, W - total * 0.5f - 0.02f * H, y, total + 0.12f * H, 0.055f * H);
        float x = W - total - 0.01f * H;
        for (const auto& it : items) {
            menuui::Text(b, it.first, x, y, px, -1);
            x += TextW(it.first, px) + 0.006f * H;
            Spr(b, it.second, x + g * 0.5f, y, g, g);
            x += g + 0.024f * H;
        }
    }
}

}  // namespace menumap
