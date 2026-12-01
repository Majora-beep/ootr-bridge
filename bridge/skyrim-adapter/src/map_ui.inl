// The bridge menu's Map tab: Skyrim's world maps drawn in the OoT remake's style. User, 2026-11-30: "can you resdesign
// skyrims map in OOT style and add it to a menu tab in our custom back menu?", with screenshots of the remake's map
// (the tapestry through soft clouds at the screen's edges, the compass rose, Navi for Link, "Move / Zoom / Current
// Location / Back"; zoomed in, place names on parchment scroll banners); "zooming in should give us more info like town
// locations like in oot"; "dont forget solestheim and the other DLC areas it should also swap to those maps".
// 2026-12-01: "the custom map you made in the menu functions nothing like an oot or skyrim map, i should also be able
// to do stuff like place waypoints on that map". Now it works like both: a cursor (LS) that pans the map at the edges
// and snaps to what it passes over, the place under it named; A on a place you can travel to fast travels there (asked
// first, as Skyrim does), A anywhere else sets your waypoint (A on it again removes it; Y always sets / removes it);
// the active quests' targets show as the remake's gold chevrons. The waypoint is kept in the save (the co-save,
// epona_horse.inl's callbacks), shows on the compass and over the world as the remake's target, and goes once Link
// reaches it.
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

float ToPx(const MapDef& m, float wx) { return (wx - m.wx0) / (m.wx1 - m.wx0) * m.w; }
float ToPy(const MapDef& m, float wy) { return (m.wy1 - wy) / (m.wy1 - m.wy0) * m.h; }
float FromPx(const MapDef& m, float px) { return m.wx0 + px / m.w * (m.wx1 - m.wx0); }
float FromPy(const MapDef& m, float py) { return m.wy1 - py / m.h * (m.wy1 - m.wy0); }

// ---- the player's waypoint (main thread; kept in the co-save) ----
struct Waypoint {
    int map = -1;
    float x = 0, y = 0;  // world units on that map's worldspace
    float z = 0;         // the ground there, once its land was loaded (else the player's height stands in)
    bool haveZ = false;
};
Waypoint g_wp;
constexpr std::uint32_t kWaypointRecord = 'MWPT';
constexpr float kReachedUnits = 300.0f;  // ~4 m: close enough and it goes

void ClearWaypoint() { g_wp = {}; }
void SetWaypoint(int map, float x, float y) {
    g_wp = {map, x, y, 0.0f, false};
    spdlog::info("map: waypoint set on {} at ({:.0f}, {:.0f})", map >= 0 ? g_maps[map].name : "?", x, y);
}

void SaveWaypoint(SKSE::SerializationInterface* s) {
    if (g_wp.map < 0 || g_wp.map >= static_cast<int>(g_maps.size())) return;
    const std::string& name = g_maps[g_wp.map].name;
    const auto n = static_cast<std::uint32_t>(name.size());
    if (!s->OpenRecord(kWaypointRecord, 1)) return;
    s->WriteRecordData(&n, sizeof(n));
    s->WriteRecordData(name.data(), n);
    s->WriteRecordData(&g_wp.x, sizeof(float));
    s->WriteRecordData(&g_wp.y, sizeof(float));
}

void LoadWaypoint(SKSE::SerializationInterface* s, std::uint32_t version) {
    ClearWaypoint();
    if (version != 1) return;
    std::uint32_t n = 0;
    if (!s->ReadRecordData(&n, sizeof(n)) || n > 256) return;
    std::string name(n, '\0');
    float x = 0, y = 0;
    if (s->ReadRecordData(name.data(), n) != n || !s->ReadRecordData(&x, sizeof(x)) || !s->ReadRecordData(&y, sizeof(y)))
        return;
    Load();
    for (int i = 0; i < static_cast<int>(g_maps.size()); ++i) {
        if (g_maps[i].name == name) {
            g_wp = {i, x, y, 0.0f, false};
            spdlog::info("map: waypoint from the save on {} at ({:.0f}, {:.0f})", name, x, y);
        }
    }
}

// Where the player last stood on a map (main thread; indoors the map shows this).
struct Where {
    int map = -1;
    float x = 0, y = 0, heading = 0;
    bool live = false;  // he is on that map now
} g_where;

// What the HUD shows of the waypoint (compass_ui.inl draws it on the compass and over the world).
struct Hud {
    bool show = false;      // the waypoint is on the map Link is on, outdoors
    float bearing = 0;      // degrees from north, clockwise (the compass's)
    float dist = 0;         // world units
    bool onScreen = false;  // its spot in front of the camera
    float sx = 0, sy = 0;   // screen, 0..1 from the top left
};
std::mutex g_hudMutex;
Hud g_hud;

void TrackWaypoint(RE::PlayerCharacter* p) {
    Hud h;
    if (g_wp.map >= 0 && g_where.live && g_where.map == g_wp.map && p) {
        const auto pos = p->GetPosition();
        const float dx = g_wp.x - pos.x, dy = g_wp.y - pos.y;
        h.dist = std::hypot(dx, dy);
        if (h.dist < kReachedUnits) {
            spdlog::info("map: waypoint reached");
            RE::SendHUDMessage::ShowHUDMessage("Waypoint reached", nullptr, false);
            ClearWaypoint();
        } else {
            h.show = true;
            h.bearing = std::fmod(std::atan2(dx, dy) * 57.29578f + 360.0f, 360.0f);
            if (!g_wp.haveZ && h.dist < 6000.0f) {  // the ground under it, once its land is loaded
                float z = 0.0f;
                auto* tes = RE::TES::GetSingleton();
                if (tes && tes->GetLandHeight(RE::NiPoint3{g_wp.x, g_wp.y, pos.z + 2000.0f}, z)) {
                    g_wp.z = z;
                    g_wp.haveZ = true;
                }
            }
            const float z = (g_wp.haveZ ? g_wp.z : pos.z) + 120.0f;
            float x = 0, y = 0, d = 0;
            if (auto* cam = RE::Main::WorldRootCamera();
                cam && cam->WorldPtToScreenPt3(RE::NiPoint3{g_wp.x, g_wp.y, z}, x, y, d, 1e-5f) && d > 0.0f &&
                x >= 0.0f && x <= 1.0f && y >= 0.0f && y <= 1.0f) {
                h.onScreen = true;
                h.sx = x;
                h.sy = 1.0f - y;
            }
        }
    }
    std::lock_guard lock(g_hudMutex);
    g_hud = h;
}

void Track(RE::PlayerCharacter* p) {
    static int n = 0;
    if (!p) return;
    if ((++n % 8) == 0) {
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
    TrackWaypoint(p);
}

// ---- what the render thread draws ----
struct Label {
    float px, py;  // map pixels
    std::wstring name;
    int kind = 0;
    bool travel = false;
    RE::FormID ref = 0;  // the map marker (fast travel goes to it)
};
enum class Hover { kNone, kPlace, kQuest, kWaypoint };
struct View {
    int map = -1;
    float cx = 0, cy = 0, zoom = 1.0f;  // the map pixel at the screen's centre; 1 = the whole map fits
    float curX = -1, curY = 0.5f;       // the cursor, in screen heights from the top left
    bool player = false, indoors = false;
    float ppx = 0, ppy = 0, heading = 0;
    std::vector<Label> marks, quests;
    bool wp = false;
    float wpx = 0, wpy = 0;
    Hover hover = Hover::kNone;
    int hoverIdx = -1;
    int confirm = -1;  // the place asked about ("Travel to ...?"), or -1
    std::wstring notice;
    long long noticeUntil = 0;
};
std::mutex g_mutex;
View g_view;
std::atomic<float> g_aspect{16.0f / 9.0f};  // the screen's, from the last Draw

void SyncWaypoint(View& v) {
    v.wp = g_wp.map >= 0 && g_wp.map == v.map;
    if (v.wp) {
        v.wpx = ToPx(g_maps[v.map], g_wp.x);
        v.wpy = ToPy(g_maps[v.map], g_wp.y);
    }
}

// The active quests' targets on this map: the target itself when it is outside on this map, else (indoors) the map
// marker of the place it is in (its location's, or a parent location's), as Skyrim's own map shows a dungeon's door.
void CollectQuests(RE::PlayerCharacter* p, View& v) {
    const auto& m = g_maps[v.map];
    auto onMap = [&](RE::TESObjectREFR* r) {
        auto* w = r ? r->GetWorldspace() : nullptr;
        return w && MapForWorld(w) == v.map;
    };
    std::vector<std::pair<RE::TESQuest*, RE::TESObjectREFR*>> found;
    {
        RE::BSSpinLockGuard guard(p->GetQuestTargetsLock());
        for (auto& [quest, targets] : p->GetQuestTargets()) {
            if (!quest || !targets || !quest->IsActive()) continue;
            for (auto* t : *targets) {
                if (!t) continue;
                auto ref = quest->GetAliasedRef(t->alias).get();
                if (ref) found.emplace_back(quest, ref.get());
            }
        }
    }
    for (auto& [quest, ref] : found) {
        RE::TESObjectREFR* at = onMap(ref) ? ref : nullptr;
        if (!at) {
            for (auto* loc = ref->GetCurrentLocation(); loc && !at; loc = loc->parentLoc) {
                auto marker = loc->worldLocMarker.get();
                if (marker && onMap(marker.get())) at = marker.get();
            }
        }
        if (!at) continue;
        const auto pos = at->GetPosition();
        const char* nm = quest->GetFullName();
        v.quests.push_back({ToPx(m, pos.x), ToPy(m, pos.y), ootdialogue::Widen(nm ? nm : ""), 0, false, 0});
    }
}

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
    v.zoom = v.player ? 2.0f : 1.0f;
    v.curX = g_aspect.load() * 0.5f;
    v.curY = 0.5f;
    auto* dh = RE::TESDataHandler::GetSingleton();
    for (const auto& k : g_markers) {
        if (k.map != v.map || !dh) continue;
        auto* ref = dh->LookupForm<RE::TESObjectREFR>(k.local, k.plugin);
        auto* xm = ref ? ref->extraList.GetByType<RE::ExtraMapMarker>() : nullptr;
        auto* md = xm ? xm->mapData : nullptr;
        if (!md || !md->flags.any(RE::MapMarkerData::Flag::kVisible)) continue;  // not discovered yet
        const char* nm = md->locationName.GetFullName();
        v.marks.push_back({ToPx(m, k.x), ToPy(m, k.y), ootdialogue::Widen(nm ? nm : ""), k.kind,
                           md->flags.any(RE::MapMarkerData::Flag::kCanTravelTo), ref->GetFormID()});
    }
    if (p) CollectQuests(p, v);
    SyncWaypoint(v);
    spdlog::info("map: {} shown ({}{}), {} places discovered, {} quest targets, waypoint {}", m.name,
                 v.player ? "Link on it" : "Link not on it", v.indoors ? ", indoors: the last place outside" : "",
                 v.marks.size(), v.quests.size(), v.wp ? "on it" : "none here");
    std::lock_guard lock(g_mutex);
    g_view = std::move(v);
}

// B while the tab is up (main thread): closes the travel question if one is open (true), else the menu closes.
bool Cancel() {
    std::lock_guard lock(g_mutex);
    if (g_view.confirm < 0) return false;
    g_view.confirm = -1;
    return true;
}

void Notice(View& v, std::wstring text, long long nowNs) {
    v.notice = std::move(text);
    v.noticeUntil = nowNs + 2500000000LL;
}

// Main thread, every frame the tab is up. The left stick moves the cursor (the map pans when it reaches the edges), the
// d-pad steps the map, the right stick zooms on the cursor, X goes back to the player ("Current Location"); A and Y as
// at the top. Returns the map marker to fast travel to (the caller closes the menu first), or nullptr.
RE::TESObjectREFR* Tick(RE::PlayerCharacter* p, int dx, int dy, float lx, float ly, float ry, bool locate, bool select,
                        bool waypoint, long long nowNs) {
    static long long last = 0;
    const float dt = last ? std::clamp(static_cast<float>(nowNs - last) / 1e9f, 0.0f, 0.1f) : 0.0f;
    last = nowNs;
    std::lock_guard lock(g_mutex);
    auto& v = g_view;
    if (v.map < 0) return nullptr;
    const auto& m = g_maps[v.map];
    const float aspect = g_aspect.load();
    if (v.curX < 0) v.curX = aspect * 0.5f;
    auto scaleOf = [&](float zoom) { return std::min(aspect / m.w, 1.0f / m.h) * zoom; };  // screen heights per map px
    float sH = scaleOf(v.zoom);
    const float ocx = aspect * 0.5f, ocy = 0.5f;
    auto toS = [&](float px, float py) { return std::pair{ocx + (px - v.cx) * sH, ocy + (py - v.cy) * sH}; };

    // the travel question: A goes, B (Cancel) or any move closes it
    if (v.confirm >= 0) {
        if (select && v.confirm < static_cast<int>(v.marks.size())) {
            const auto& k = v.marks[v.confirm];
            v.confirm = -1;
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(k.ref);
            if (ref) {
                spdlog::info("map: fast travel to map marker {:08X}", k.ref);
                return ref;
            }
        }
        return nullptr;
    }

    if (locate && v.player) {
        v.cx = v.ppx;
        v.cy = v.ppy;
        v.zoom = std::max(v.zoom, 2.6f);
        v.curX = ocx;
        v.curY = ocy;
        sH = scaleOf(v.zoom);
    }
    const float dead = 0.18f;
    auto curve = [&](float s) {
        const float a = std::clamp((std::abs(s) - dead) / (1.0f - dead), 0.0f, 1.0f);
        return std::copysign(a * std::sqrt(a), s);
    };
    // zoom on the cursor: the map point under it stays under it
    if (std::abs(ry) > dead) {
        const float px = v.cx + (v.curX - ocx) / sH, py = v.cy + (v.curY - ocy) / sH;
        v.zoom = std::clamp(v.zoom * std::exp(curve(ry) * 1.8f * dt), 1.0f, 8.0f);
        sH = scaleOf(v.zoom);
        v.cx = px - (v.curX - ocx) / sH;
        v.cy = py - (v.curY - ocy) / sH;
    }
    // the cursor; past the margins it pushes the map instead
    const float speed = 0.75f;  // screen heights a second at full tilt
    const float mx = curve(lx), my = curve(ly);
    v.curX += mx * speed * dt;
    v.curY -= my * speed * dt;
    const float x0 = 0.1f, x1 = aspect - 0.1f, y0 = 0.17f, y1 = 0.88f;  // inside the clouds, under the tabs
    if (v.curX < x0) { v.cx += (v.curX - x0) / sH; v.curX = x0; }
    if (v.curX > x1) { v.cx += (v.curX - x1) / sH; v.curX = x1; }
    if (v.curY < y0) { v.cy += (v.curY - y0) / sH; v.curY = y0; }
    if (v.curY > y1) { v.cy += (v.curY - y1) / sH; v.curY = y1; }
    const float span = 1.0f / sH;  // about a screen height, map pixels
    v.cx += dx * span * 0.15f;
    v.cy += dy * span * 0.15f;
    v.cx = std::clamp(v.cx, 0.0f, static_cast<float>(m.w));
    v.cy = std::clamp(v.cy, 0.0f, static_cast<float>(m.h));

    // what the cursor is over: the nearest thing within reach (the waypoint first, then quests, then places);
    // with the stick let go, the cursor eases onto it, as Skyrim's map cursor does
    v.hover = Hover::kNone;
    v.hoverIdx = -1;
    float best = 0.035f;
    auto consider = [&](float px, float py, Hover h, int i, float bias) {
        const auto [sx, sy] = toS(px, py);
        const float d = std::hypot(sx - v.curX, sy - v.curY) - bias;
        if (d < best) {
            best = d;
            v.hover = h;
            v.hoverIdx = i;
        }
    };
    if (v.wp) consider(v.wpx, v.wpy, Hover::kWaypoint, 0, 0.006f);
    for (int i = 0; i < static_cast<int>(v.quests.size()); ++i) consider(v.quests[i].px, v.quests[i].py, Hover::kQuest, i, 0.004f);
    for (int i = 0; i < static_cast<int>(v.marks.size()); ++i) {
        const auto& k = v.marks[i];
        const bool town = k.kind == kCity || k.kind == kTown;
        if (!town && v.zoom < 1.25f) continue;  // not drawn yet at this zoom
        consider(k.px, k.py, Hover::kPlace, i, 0.0f);
    }
    if (v.hover != Hover::kNone && mx == 0.0f && my == 0.0f) {
        const float px = v.hover == Hover::kWaypoint ? v.wpx : v.hover == Hover::kQuest ? v.quests[v.hoverIdx].px : v.marks[v.hoverIdx].px;
        const float py = v.hover == Hover::kWaypoint ? v.wpy : v.hover == Hover::kQuest ? v.quests[v.hoverIdx].py : v.marks[v.hoverIdx].py;
        const auto [sx, sy] = toS(px, py);
        const float k = std::min(1.0f, dt * 12.0f);
        v.curX += (std::clamp(sx, x0, x1) - v.curX) * k;
        v.curY += (std::clamp(sy, y0, y1) - v.curY) * k;
    }

    auto placeWaypoint = [&]() {
        const float px = v.cx + (v.curX - ocx) / sH, py = v.cy + (v.curY - ocy) / sH;
        if (v.hover == Hover::kPlace || v.hover == Hover::kQuest) {  // on a place: on the place itself
            const auto& k = v.hover == Hover::kPlace ? v.marks[v.hoverIdx] : v.quests[v.hoverIdx];
            SetWaypoint(v.map, FromPx(m, k.px), FromPy(m, k.py));
        } else {
            SetWaypoint(v.map, FromPx(m, px), FromPy(m, py));
        }
        SyncWaypoint(v);
        Notice(v, L"Waypoint set", nowNs);
    };
    auto removeWaypoint = [&]() {
        ClearWaypoint();
        SyncWaypoint(v);
        spdlog::info("map: waypoint removed");
        Notice(v, L"Waypoint removed", nowNs);
    };
    if (waypoint) {
        if (v.hover == Hover::kWaypoint) removeWaypoint();
        else placeWaypoint();
    } else if (select) {
        if (v.hover == Hover::kWaypoint) {
            removeWaypoint();
        } else if (v.hover == Hover::kPlace) {
            const auto& k = v.marks[v.hoverIdx];
            if (!k.travel) {
                Notice(v, L"You can't fast travel there yet", nowNs);
            } else if (p && p->IsInCombat()) {
                Notice(v, L"You cannot fast travel while in combat", nowNs);
            } else {
                v.confirm = v.hoverIdx;
            }
        } else {
            placeWaypoint();
        }
    }
    return nullptr;
}

// After Tick returned a place: Skyrim's own fast travel to it (Game.FastTravel: the time passes, the load screen).
void FastTravel(RE::TESObjectREFR* dest) {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm || !dest) return;
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
    std::unique_ptr<RE::BSScript::IFunctionArguments> args{RE::MakeFunctionArguments(static_cast<RE::TESObjectREFR*>(dest))};
    if (!vm->DispatchStaticCall("Game", "FastTravel", args.get(), callback)) spdlog::warn("map: Game.FastTravel not called");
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

// A name on the remake's scroll banner, centred at x, its middle at y.
void Banner(DirectX::SpriteBatch& b, const std::wstring& name, float x, float y, float px) {
    using namespace menuui;
    const float tw = TextW(name, px), bh = px * 1.9f, bw = tw + bh * 1.6f;
    Spr(b, "map banner", x, y, bw, bh);
    menuui::Text(b, name, x, y, px, 0, {0.2f, 0.14f, 0.07f, 1});
}

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    using namespace menuui;
    if (!EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);
    if (H > 0.0f) g_aspect = W / H;
    View v;
    {
        std::lock_guard lock(g_mutex);
        v = g_view;
    }
    const Frame f = MakeFrame(W, H);
    auto* sheet = menuui::gpu.sheet.Get();
    const float t = static_cast<float>(NowNs() % 600000000000LL) / 1e9f;
    const bool haveArt = S("map cursor") != nullptr;  // menu.dds from before 2026-12-01 has no cursor / pin / quest art
    Put(b, sheet, S("white"), 0, 0, W, H, Col(0.76f, 0.58f, 0.3f));  // the parchment round the map
    auto* tex = MapTex(device, v.map);
    std::wstring hoverName;
    if (tex && v.map >= 0) {
        const auto& m = g_maps[v.map];
        const float scale = std::min(W / m.w, H / m.h) * v.zoom;
        const float ox = W * 0.5f - v.cx * scale, oy = H * 0.5f - v.cy * scale;
        const RECT dst{static_cast<LONG>(ox), static_cast<LONG>(oy), static_cast<LONG>(ox + m.w * scale),
                       static_cast<LONG>(oy + m.h * scale)};
        b.Draw(tex, dst, nullptr, DirectX::Colors::White);  // the whole map texture
        auto sx = [&](float px) { return ox + px * scale; };
        auto sy = [&](float py) { return oy + py * scale; };
        auto inView = [&](float x, float y) { return x > -0.1f * W && x < 1.1f * W && y > -0.1f * H && y < 1.1f * H; };
        // places found: an icon from a little way in; zoomed in, cities, towns and every place found get their name on
        // the remake's scroll banner (towns first, so places don't hide them); the one under the cursor always
        const bool names = v.zoom >= 1.8f;
        const float icon = std::clamp(0.022f * H * std::sqrt(v.zoom), 0.02f * H, 0.045f * H);
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < static_cast<int>(v.marks.size()); ++i) {
                const auto& k = v.marks[i];
                const bool town = k.kind == kCity || k.kind == kTown;
                if ((pass == 0) == town) continue;
                const float x = sx(k.px), y = sy(k.py);
                if (!inView(x, y)) continue;
                const bool hovered = v.hover == Hover::kPlace && v.hoverIdx == i;
                if (hovered) hoverName = k.name;
                if (!town && v.zoom >= 1.25f) {
                    const float s = icon * (hovered ? 1.3f : 1.0f);
                    Spr(b, "map door", x, y, s, s, Col(1, 1, 1, k.travel ? 1.0f : 0.6f));
                }
                if (hovered || (!names && !(town && v.zoom >= 1.25f))) continue;  // the hovered one goes on top, below
                const float px = (town ? 0.026f : 0.021f) * H;
                Banner(b, k.name, x, y - (town ? 0.045f * H : icon * 0.5f + px * 1.05f), px);
            }
        }
        // the active quests' targets: the remake's gold chevrons, bobbing a little
        if (haveArt) {
            for (int i = 0; i < static_cast<int>(v.quests.size()); ++i) {
                const auto& q = v.quests[i];
                const float x = sx(q.px), y = sy(q.py);
                if (!inView(x, y)) continue;
                const bool hovered = v.hover == Hover::kQuest && v.hoverIdx == i;
                if (hovered) hoverName = q.name;
                const float s = 0.04f * H * (hovered ? 1.25f : 1.0f);
                Spr(b, "map quest", x, y - s * 0.5f - 0.004f * H * std::sin(t * 3.0f + i), s, s);
            }
        }
        // the waypoint: the remake's target
        if (v.wp && haveArt) {
            const float x = sx(v.wpx), y = sy(v.wpy);
            const bool hovered = v.hover == Hover::kWaypoint;
            if (hovered) hoverName = L"Waypoint";
            const float s = 0.045f * H * (hovered ? 1.2f : 1.0f) * (1.0f + 0.05f * std::sin(t * 4.0f));
            Spr(b, "map pin", x, y, s, s);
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
        // the cursor, and the name of what it is over on a banner above it
        const float cxp = v.curX * H, cyp = v.curY * H;
        if (haveArt) {
            const float cs = 0.06f * H * (v.hover != Hover::kNone ? 1.15f : 1.0f);
            Spr(b, "map cursor", cxp, cyp, cs, cs, Col(1, 1, 1, 0.85f + 0.15f * std::sin(t * 5.0f)));
        }
        if (!hoverName.empty()) Banner(b, hoverName, cxp, cyp - 0.06f * H, 0.028f * H);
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
    if (NowNs() < v.noticeUntil && !v.notice.empty()) {
        Banner(b, v.notice, f.cx, 0.15f * H, 0.026f * H);
    } else if (v.indoors && v.player) {
        menuui::Text(b, L"Indoors: where you last were outside", f.cx, 0.15f * H, 0.024f * H, 0, {0.25f, 0.17f, 0.08f, 1});
    }
    // the travel question, as Skyrim asks it
    if (v.confirm >= 0 && v.confirm < static_cast<int>(v.marks.size())) {
        const std::wstring q = L"Travel to " + v.marks[v.confirm].name + L"?";
        const float px = 0.032f * H;
        Banner(b, q, f.cx, 0.44f * H, px);
        const float y = 0.52f * H, g = px * 1.2f;
        const std::wstring yes = L"Yes", no = L"No";
        menuui::Text(b, yes, f.cx - 0.05f * H, y, px * 0.85f, 1, {0.2f, 0.14f, 0.07f, 1});
        Spr(b, "btn A", f.cx - 0.03f * H, y, g, g);
        Spr(b, "btn B", f.cx + 0.03f * H, y, g, g);
        menuui::Text(b, no, f.cx + 0.05f * H, y, px * 0.85f, -1, {0.2f, 0.14f, 0.07f, 1});
    }
    DrawHeader(b, f, 0);  // the menu's header and tabs over the map (the Map tab is the first)
    // bottom right, as the remake's map: Move (LS)  Zoom (RS)  <what A does> (A)  [Waypoint (Y)]  Current Location (X)
    // Back (B)
    {
        const float y = 0.955f * H, px = 0.026f * H, g = px * 1.15f;
        std::vector<std::pair<std::wstring, const char*>> items = {{L"Move", "xbox LS"}, {L"Zoom", "xbox RS"}};
        if (v.confirm < 0) {
            const bool travel = v.hover == Hover::kPlace && v.hoverIdx >= 0 && v.marks[v.hoverIdx].travel;
            items.push_back({v.hover == Hover::kWaypoint ? L"Remove Waypoint" : travel ? L"Fast Travel" : L"Set Waypoint", "btn A"});
            if (travel) items.push_back({L"Waypoint", "btn Y"});
        }
        items.push_back({L"Current Location", "btn X"});
        items.push_back({Word("back", L"Back"), "btn B"});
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

// The waypoint on the HUD (compass_ui.inl, while its compass is shown): on the compass bar at its bearing, and over
// the world where it is (with the distance) when it is in front of the camera.
void DrawHud(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H, float x0, float x1, float cy, float bh,
             float deg0, float deg360, float alpha) {
    Hud h;
    {
        std::lock_guard lock(g_hudMutex);
        h = g_hud;
    }
    if (!h.show || !menuui::EnsureArt(device) || !menuui::S("map pin")) return;
    const float per = deg360 - deg0;
    const float s = bh * 1.1f;
    for (int k = -2; k <= 2; ++k) {
        const float x = deg0 + (h.bearing / 360.0f + k) * per;
        if (x < x0 || x > x1) continue;
        const float edge = std::min(x - x0, x1 - x);
        const float fade = alpha * std::clamp(edge / ((x1 - x0) * 0.08f), 0.0f, 1.0f);
        menuui::Spr(b, "map pin", x, cy, s, s, menuui::Col(1, 1, 1, fade));
    }
    if (h.onScreen) {
        const float x = h.sx * W, y = h.sy * H, ps = 0.04f * H;
        menuui::Spr(b, "map pin", x, y, ps, ps, menuui::Col(1, 1, 1, 0.9f * alpha));
        const int metres = static_cast<int>(h.dist / 70.0f);  // ~70 units a metre
        menuui::Text(b, std::to_wstring(metres) + L" m", x, y + ps * 0.85f, 0.02f * H, 0, {1, 1, 1, alpha});
    }
}

}  // namespace menumap
