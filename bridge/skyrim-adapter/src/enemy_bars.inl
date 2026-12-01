// OoT-style enemy health (user, 2026-11-30: "can you make oot style enemy healthbars to replace the skyrim ones as
// well as zelda style floating health bars that can be enabled or disabled", then "also when these are active skyrims
// base healthbars should be disabled"). Included by plugin.cpp inside its anonymous namespace after oot_hud.inl
// (uses menu_ui.inl's art and the dialogue font); settings_tab.inl points at g_cfg. Drawn through hearts_hud.inl's
// Present hook (g_drawEnemyBars / g_enemyBarsWanted), under the hearts and the rest of the HUD.
//
// While following (as the hearts), on two switches ([Combat] FloatingHealthBars / BossHealthBar, and the bridge menu's
// Settings tab):
//   - floating bars (BotW / TotK) for every enemy that isn't a boss: a small red pill over each hostile actor's head
//     within FloatingBarRange that is hurt and fighting, was hurt lately, was hit by Link or is Z-targeted; a pale trail
//     shows the health just lost; sized by distance, hidden behind walls, fading when no longer due.
//   - bosses only (dragons, Skyrim's Boss location refs; user, 2026-11-30: "bosses shouldnt get a floating healthbar
//     they should get a full oot style healthbar on screen like it has for its bosses"; OoT and the remake have no boss
//     gauge, only the title card, so it is built from the remake's pieces): a wide gold-rimmed pill at the bottom centre
//     with the boss's name in gold on the nameplate, framed by the four corner ornaments, filling up as the fight starts.
//     Shown for the whole fight (hostile and fighting, or hurt lately, within 8000 units) until the boss is dead and
//     drained. BossHealthBar off: bosses get a (bigger) floating bar like everyone else.
//   A top-centre target bar with the name (2026-11-30) was dropped the next day (user: "you are giving a full healthbar
//   to any named NPC, thats not what i wanted just boss enemies, everything else should have just a floating healthbar").
// While either is on, Skyrim's own enemy meter (HUD movie _root.HUDMovieBaseInstance.EnemyHealth_mc) is hidden;
// it is shown again when both are off, follow mode ends or a menu takes over.
// Art: menu.dds sprites "enemy fill / trail / title / deco", "float base / fill" (tools/make_oot_menu.py); an older
// menu.dds without them falls back to the remake's segmented magic gauge in red.

namespace enemybars {

struct Cfg {
    bool floating = true;    // FloatingHealthBars
    bool boss = true;        // BossHealthBar
    float range = 3000.0f;   // FloatingBarRange: Skyrim units from the player
    float hold = 6.0f;       // EnemyBarHold: seconds a bar stays after the last hit
} g_cfg;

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
            if (key == "FloatingHealthBars") g_cfg.floating = std::stoi(value) != 0;
            if (key == "BossHealthBar") g_cfg.boss = std::stoi(value) != 0;
            if (key == "FloatingBarRange") g_cfg.range = std::clamp(std::stof(value), 300.0f, 10000.0f);
            if (key == "EnemyBarHold") g_cfg.hold = std::clamp(std::stof(value), 1.0f, 60.0f);
        } catch (...) {
        }
    }
    spdlog::info("enemy bars: FloatingHealthBars={} BossHealthBar={} range {:.0f}, hold {:.1f} s", g_cfg.floating, g_cfg.boss,
                 g_cfg.range, g_cfg.hold);
}

// ---- hits (TESHitEvent: who Link hit) ----
std::mutex g_hitMutex;
RE::ActorHandle g_hitByPlayer;
long long g_hitByPlayerNs = 0;

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    static HitSink* Get() {
        static HitSink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->cause || e->target.get() == e->cause.get()) return RE::BSEventNotifyControl::kContinue;
        if (e->cause->IsPlayerRef()) {
            if (auto* a = e->target->As<RE::Actor>()) {
                std::lock_guard lock(g_hitMutex);
                g_hitByPlayer = a->GetHandle();
                g_hitByPlayerNs = NowNs();
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// kDataLoaded
void Install() {
    LoadSettings();
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESHitEvent>(HitSink::Get());
}

// ---- state (main thread) ----
struct Track {
    float health = -1.0f;      // last frame's health
    float frac = 1.0f;         // health / max
    float trail = 1.0f;        // the pale trail (health just lost), catching up after a moment
    long long hurtNs = 0;      // when its health last went down
    long long losNs = 0;       // when line of sight was last checked
    bool los = true;
    float alpha = 0.0f;        // the floating bar's fade
    long long seenNs = 0;      // the last frame it was looked at (old tracks are dropped)
};
std::unordered_map<std::uint32_t, Track> g_tracks;  // by actor handle

struct FloatBar {
    float x, y, w, frac, trail, alpha;
    bool boss;
};
struct BossBar {
    bool show = false;
    std::wstring name;
    float frac = 1.0f, trail = 1.0f, alpha = 0.0f;
    float intro = 1.0f;  // filling up as the fight starts (0..1)
};
struct Snapshot {
    BossBar boss;  // the boss bar (bottom centre)
    std::vector<FloatBar> bars;
};
std::mutex g_mutex;
Snapshot g_snap;

constexpr RE::FormID kLocRefTypeBoss = 0x130F7;  // Skyrim.esm LCRT Boss
bool IsBossActor(RE::Actor* a) {
    if (a->HasKeywordString("ActorTypeDragon")) return true;
    auto* x = a->extraList.GetByType<RE::ExtraLocationRefType>();
    return x && x->locRefType && x->locRefType->GetFormID() == kLocRefTypeBoss;
}

float HealthOf(RE::Actor* a, float& max) {
    max = std::max(1.0f, a->GetActorValueMax(RE::ActorValue::kHealth));
    auto* av = a->AsActorValueOwner();
    return av ? std::max(0.0f, av->GetActorValue(RE::ActorValue::kHealth)) : max;
}

// Health, its trail and the time it was last hurt, for one actor this frame.
Track& Follow(RE::Actor* a, long long now, float dt) {
    Track& t = g_tracks[a->GetHandle().native_handle()];
    if (t.seenNs == now) return t;  // already this frame
    float max = 1.0f;
    const float hp = a->IsDead() ? 0.0f : HealthOf(a, max);
    if (t.health >= 0.0f && hp < t.health - 0.01f) t.hurtNs = now;
    t.health = hp;
    t.frac = std::clamp(hp / max, 0.0f, 1.0f);
    if (t.trail < t.frac || t.seenNs == 0) t.trail = t.frac;  // healed (or new): no trail
    else if (now - t.hurtNs > 450000000LL) t.trail = std::max(t.frac, t.trail - dt * 0.7f);  // held, then it drains
    t.seenNs = now;
    return t;
}

void SetSkyrimEnemyMeterHidden(bool hide) {
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    if (!movie) return;
    constexpr const char* kMeter = "_root.HUDMovieBaseInstance.EnemyHealth_mc";
    static bool checked = false;
    if (!checked) {
        checked = true;
        spdlog::info("enemy bars: Skyrim's enemy meter {} ({})", movie->IsAvailable(kMeter) ? "found" : "NOT found", kMeter);
    }
    movie->SetVariable("_root.HUDMovieBaseInstance.EnemyHealth_mc._visible", RE::GFxValue(!hide));
}

void DrawCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H);  // below (render thread)

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!g_drawEnemyBars) g_drawEnemyBars = &DrawCallback;
    menuui::LoadData();  // the layout numbers (once)
    static bool meterHidden = false;
    const bool want = (g_cfg.floating || g_cfg.boss) && g_engaged && loaded && player && !player->IsDead() &&
                      !SkyrimMenuWantsPad();
    if (!want) {
        if (meterHidden) {
            meterHidden = false;
            SetSkyrimEnemyMeterHidden(false);
            spdlog::info("enemy bars: off, Skyrim's enemy meter back");
        }
        g_enemyBarsWanted = false;
        g_tracks.clear();
        std::lock_guard lock(g_mutex);
        g_snap = {};
        return;
    }
    // every frame: the HUD's modes (sneaking, combat...) set its pieces' _visible again on their own
    SetSkyrimEnemyMeterHidden(true);
    if (!meterHidden) {
        meterHidden = true;
        spdlog::info("enemy bars: on (floating bars {}, boss bar {}), Skyrim's enemy meter hidden", g_cfg.floating, g_cfg.boss);
    }

    const long long now = NowNs();
    static long long lastNs = 0;
    const float dt = lastNs ? std::clamp(static_cast<float>(now - lastNs) / 1e9f, 0.0f, 0.1f) : 0.0f;
    lastNs = now;
    const long long holdNs = static_cast<long long>(g_cfg.hold * 1e9f);
    const RE::NiPoint3 from = player->GetPosition();
    auto* cam = RE::Main::WorldRootCamera();
    auto* lists = RE::ProcessLists::GetSingleton();

    RE::ActorHandle hitBy;
    long long hitByNs = 0;
    {
        std::lock_guard lock(g_hitMutex);
        hitBy = g_hitByPlayer;
        hitByNs = g_hitByPlayerNs;
    }
    RE::Actor* lockTarget = nullptr;
    if (g_lock.active && !g_lock.talk) {  // a talk focus gets no enemy bar
        auto p = g_lock.target.get();
        lockTarget = p.get();
    }

    Snapshot s;
    constexpr float kBossRange = 8000.0f;  // dragons circle far
    RE::Actor* bossPick = nullptr;         // the boss to show if none is shown yet: Z-target, else hurt lately, else nearest
    float bossScore = 1e30f;
    static RE::ActorHandle bossShown;
    if (lists) {
        for (auto& handle : lists->highActorHandles) {
            auto ptr = handle.get();
            RE::Actor* a = ptr.get();
            if (!a || a == player || a->IsDisabled() || !a->Is3DLoaded() || a->IsPlayerTeammate()) continue;
            const float dist = from.GetDistance(a->GetPosition());
            if (dist > std::max(g_cfg.range, kBossRange)) continue;
            Track& t = Follow(a, now, dt);
            const bool hostile = a->IsHostileToActor(player);
            const bool hitByLink = hitBy == a->GetHandle() && now - hitByNs < holdNs;
            const bool recent = t.hurtNs && now - t.hurtNs < holdNs;
            if (g_cfg.boss && IsBossActor(a)) {  // the boss bar's candidates; never a floating bar
                if (!a->IsDead() && ((hostile && (a->IsInCombat() || recent)) || hitByLink)) {
                    const float since = static_cast<float>(now - t.hurtNs) / 1e9f;
                    const float score = a == lockTarget ? -1e9f : recent ? -1e6f + since : dist;
                    if (score < bossScore) {
                        bossScore = score;
                        bossPick = a;
                    }
                }
                continue;
            }
            if (dist > g_cfg.range) continue;
            if (!g_cfg.floating || !cam) continue;
            // due: hostile and (hurt while fighting, or hurt lately), or hit by Link lately; not once dead and drained
            bool due = (hostile && ((a->IsInCombat() && t.frac < 0.999f) || recent)) || hitByLink ||
                       (a == lockTarget && hostile);
            if (a->IsDead() && t.trail <= t.frac + 0.001f) due = false;
            if (due && now - t.losNs > 300000000LL) {  // a few times a second: not through walls
                t.losNs = now;
                bool unused = false;
                t.los = player->HasLineOfSight(a, unused);
            }
            const bool show = due && (t.los || a == lockTarget);
            t.alpha = std::clamp(t.alpha + (show ? dt / 0.15f : -dt / 0.4f), 0.0f, 1.0f);
            if (t.alpha <= 0.0f || s.bars.size() >= 16) continue;
            RE::NiPoint3 head = a->GetPosition();
            const float height = std::clamp(a->GetHeight(), 40.0f, 1500.0f);
            head.z += height * (1.0f + menuui::L("hud.float", 3, 0.035f)) + 10.0f;
            float x = 0, y = 0, z = 0;
            if (!cam->WorldPtToScreenPt3(head, x, y, z, 1e-5f) || z <= 0.0f || x < -0.1f || x > 1.1f || y < -0.1f || y > 1.1f)
                continue;
            const bool big = IsBossActor(a);  // (boss bar off: bosses float too, bigger)
            const float nearW = menuui::L("hud.float", 0, 0.075f), farW = menuui::L("hud.float", 1, 0.042f);
            const float w = std::clamp(nearW * 700.0f / std::max(dist, 1.0f), farW, nearW) * (big ? 1.35f : 1.0f);
            s.bars.push_back({x, 1.0f - y, w, t.frac, t.trail, t.alpha, big});
        }
    }
    for (auto it = g_tracks.begin(); it != g_tracks.end();) {  // actors no longer near
        it = now - it->second.seenNs > 2000000000LL ? g_tracks.erase(it) : std::next(it);
    }

    // the boss bar: kept on its boss for the whole fight (until it is dead and drained, or far / out of the fight)
    {
        static BossBar last;
        RE::Actor* cur = nullptr;
        if (g_cfg.boss && bossShown) {
            auto p = bossShown.get();
            RE::Actor* a = p.get();
            if (a && !a->IsDisabled() && a->Is3DLoaded() && from.GetDistance(a->GetPosition()) < kBossRange) {
                const Track& t = Follow(a, now, dt);
                const bool recent = t.hurtNs && now - t.hurtNs < holdNs;
                const bool fighting = a->IsHostileToActor(player) && a->IsInCombat();
                if (a->IsDead() ? t.trail > 0.001f : fighting || recent) cur = a;
            }
        }
        if (!cur && g_cfg.boss && bossPick) {
            cur = bossPick;
            bossShown = cur->GetHandle();
            last.intro = 0.0f;
            last.alpha = 0.0f;
            spdlog::info("enemy bars: boss bar for {} ({:08X})", cur->GetDisplayFullName(), cur->GetFormID());
        }
        if (cur) {
            const Track& t = Follow(cur, now, dt);
            last.show = true;
            last.name = ootdialogue::Widen(cur->GetDisplayFullName());
            last.frac = t.frac;
            last.trail = t.trail;
            last.alpha = std::min(1.0f, last.alpha + dt / 0.35f);
            last.intro = std::min(1.0f, last.intro + dt / 1.2f);
        } else {
            bossShown = {};
            if (last.show) {
                last.alpha = std::max(0.0f, last.alpha - dt / 0.8f);
                if (last.alpha <= 0.0f) last = {};
            }
        }
        s.boss = last;
    }

    const bool anything = s.boss.show || !s.bars.empty();
    {
        std::lock_guard lock(g_mutex);
        g_snap = std::move(s);
    }
    g_enemyBarsWanted = anything;
}

// ---- render thread ----
// A gauge: the dark base, the trail and the red fill tiled at the sprite's own aspect (its segments keep their shape),
// the frame on top. Falls back to the magic meter's green strip (tinted) without the enemy sprites.
void Gauge(DirectX::SpriteBatch& b, float x, float cy, float w, float h, float frac, float trail, float a) {
    auto* sheet = menuui::gpu.sheet.Get();
    const float y = cy - h * 0.5f;
    menuui::Put(b, sheet, menuui::S("mp base"), x, y, w, h, menuui::Col(1, 1, 1, a));
    const RECT* fill = menuui::S("enemy fill");
    const RECT* trailSpr = menuui::S("enemy trail");
    const bool fallback = !fill;
    if (fallback) fill = trailSpr = menuui::S("mp fill");
    if (!fill) return;
    const float unit = h * menuui::Aspect(fill);
    auto tiles = [&](const RECT* spr, float upto, DirectX::FXMVECTOR col) {
        const float filled = w * std::clamp(upto, 0.0f, 1.0f);
        const float srcW = static_cast<float>(spr->right - spr->left);
        for (float at = 0.0f; at < filled - 0.5f; at += unit) {
            const float piece = std::min(unit, filled - at);
            const RECT part{spr->left, spr->top, spr->left + std::max(1L, static_cast<LONG>(srcW * piece / unit)), spr->bottom};
            menuui::Put(b, sheet, &part, x + at, y, piece, h, col);
        }
    };
    if (trail > frac + 0.002f) tiles(trailSpr, trail, fallback ? menuui::Col(1.0f, 1.0f, 0.6f, a * 0.8f) : menuui::Col(1.0f, 0.9f, 0.62f, a));
    tiles(fill, frac, fallback ? menuui::Col(1.0f, 0.3f, 0.25f, a) : menuui::Col(1, 1, 1, a));
    menuui::Put(b, sheet, menuui::S("mp frame"), x, y, w, h, menuui::Col(1, 1, 1, a));
}

// A pill sprite at any length: its round ends kept (half its height each), the middle stretched; drawn only up to
// clipW pixels from the left (the health left), the source cut to match.
void Slice3(DirectX::SpriteBatch& b, ID3D11ShaderResourceView* tex, const RECT* src, float x, float y, float w, float h,
            float clipW, DirectX::FXMVECTOR col) {
    if (!src || clipW <= 0.5f) return;
    const float sw = static_cast<float>(src->right - src->left), sh = static_cast<float>(src->bottom - src->top);
    const float scap = std::min(sh * 0.5f, sw * 0.5f), cap = std::min(h * 0.5f * (scap / (sh * 0.5f)), w * 0.5f);
    const float dx[4] = {0.0f, cap, w - cap, w};
    const float sx[4] = {0.0f, scap, sw - scap, sw};
    for (int i = 0; i < 3; ++i) {
        const float d0 = dx[i], d1 = std::min(dx[i + 1], clipW);
        if (d1 <= d0 + 0.01f) break;
        const float k = (d1 - d0) / std::max(0.01f, dx[i + 1] - dx[i]);  // the share of this slice drawn
        const RECT part{src->left + static_cast<LONG>(sx[i]), src->top,
                        src->left + std::max(static_cast<LONG>(sx[i]) + 1, static_cast<LONG>(sx[i] + (sx[i + 1] - sx[i]) * k)),
                        src->bottom};
        menuui::Put(b, tex, &part, x + d0, y, d1 - d0, h, col);
    }
}

// The pill bar (user, 2026-11-30: "use the circled style" - the floating bar's look): the dark rimmed pill, the pale trail, the red fill (orange-red for a boss). Without the sprites: the segmented gauge.
void Pill(DirectX::SpriteBatch& b, float x, float cy, float w, float h, float frac, float trail, float a, bool boss) {
    auto* sheet = menuui::gpu.sheet.Get();
    const RECT* base = menuui::S("float base");
    const RECT* fill = menuui::S("float fill");
    if (!base || !fill) {
        Gauge(b, x, cy, w, h, frac, trail, a);
        return;
    }
    const float y = cy - h * 0.5f;
    Slice3(b, sheet, base, x, y, w, h, w, menuui::Col(1, 1, 1, a));
    if (trail > frac + 0.002f) Slice3(b, sheet, fill, x, y, w, h, w * std::clamp(trail, 0.0f, 1.0f), menuui::Col(1.0f, 0.88f, 0.6f, a));
    Slice3(b, sheet, fill, x, y, w, h, w * std::clamp(frac, 0.0f, 1.0f),
           boss ? menuui::Col(1.0f, 0.36f, 0.12f, a) : menuui::Col(0.9f, 0.13f, 0.1f, a));
}

// The boss bar, bottom centre: name over the bar on the nameplate, the four corner ornaments round both, the wide
// gold-rimmed pill filling up over the first second.
void DrawBoss(DirectX::SpriteBatch& b, const BossBar& t, float W, float H) {
    if (!t.show || t.alpha <= 0.0f) return;
    using menuui::L;
    auto* sheet = menuui::gpu.sheet.Get();
    const float a = t.alpha;
    const float cy = L("hud.boss", 0, 0.938f) * H, bh = L("hud.boss", 1, 0.03f) * H;
    const float bw = std::min(L("hud.boss", 2, 0.95f) * H, W * 0.8f), px = L("hud.boss", 3, 0.042f) * H;
    const float x0 = W * 0.5f - bw * 0.5f;
    const float ny = cy - bh * 0.5f - px * 0.78f;
    const float top = ny - px * 0.8f, bottom = cy + bh * 0.5f + bh * 0.7f;
    menuui::PutC(b, sheet, menuui::S("enemy title"), W * 0.5f, (top + bottom) * 0.5f, bw * 1.16f, (bottom - top) * 1.25f,
                 menuui::Col(1, 1, 1, a));
    if (const RECT* d = menuui::S("enemy deco")) {
        const float dh = (bottom - top) * 0.62f, dw = dh * menuui::Aspect(d), m = bh * 1.1f;
        const float l = x0 - m, r = x0 + bw + m;
        const DirectX::XMVECTORF32 c = menuui::Col(1, 1, 1, a);
        auto corner = [&](float x, float y, DirectX::SpriteEffects fx) {
            const RECT dst{static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + dw), static_cast<LONG>(y + dh)};
            b.Draw(sheet, dst, d, c, 0.0f, DirectX::XMFLOAT2{0, 0}, fx);
        };
        corner(l, top, DirectX::SpriteEffects_None);
        corner(r - dw, top, DirectX::SpriteEffects_FlipHorizontally);
        corner(l, bottom - dh, DirectX::SpriteEffects_FlipVertically);
        corner(r - dw, bottom - dh, DirectX::SpriteEffects_FlipBoth);
    }
    const DirectX::XMFLOAT4 shadow{0, 0, 0, 0.75f * a}, gold{1.0f, 0.86f, 0.5f, a};
    menuui::Text(b, t.name, W * 0.5f + px * 0.05f, ny + px * 0.06f, px, 0, shadow);
    menuui::Text(b, t.name, W * 0.5f, ny, px, 0, gold);
    const RECT* base = menuui::S("boss base");
    const RECT* fill = menuui::S("float fill");
    const float frac = std::min(t.frac, t.intro), trail = std::min(t.trail, t.intro);
    if (!base || !fill) {
        Pill(b, x0, cy, bw, bh, frac, trail, a, true);
        return;
    }
    const float y = cy - bh * 0.5f;
    Slice3(b, sheet, base, x0, y, bw, bh, bw, menuui::Col(1, 1, 1, a));
    if (trail > frac + 0.002f) Slice3(b, sheet, fill, x0, y, bw, bh, bw * trail, menuui::Col(1.0f, 0.88f, 0.6f, a));
    Slice3(b, sheet, fill, x0, y, bw, bh, bw * frac, menuui::Col(0.88f, 0.1f, 0.1f, a));
}

void DrawFloating(DirectX::SpriteBatch& b, const std::vector<FloatBar>& bars, float W, float H) {
    const float hk = menuui::L("hud.float", 2, 0.17f);
    for (const auto& f : bars) {
        const float w = f.w * H, h = std::max(5.0f, w * hk);
        Pill(b, f.x * W - w * 0.5f, f.y * H - h * 0.5f, w, h, f.frac, f.trail, f.alpha, f.boss);
    }
}

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    Snapshot s;
    {
        std::lock_guard lock(g_mutex);
        s = g_snap;
    }
    if (!s.boss.show && s.bars.empty()) return;
    if (!menuui::EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);  // the name's font
    static bool warned = false;
    if (!warned && !menuui::S("enemy fill")) {
        warned = true;
        spdlog::warn("enemy bars: menu.dds has no enemy sprites yet (rerun tools/make_oot_menu.py); using the magic meter's");
    }
    DrawFloating(b, s.bars, W, H);
    DrawBoss(b, s.boss, W, H);
}

void DrawCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    try {
        Draw(b, device, W, H);
    } catch (...) {
        spdlog::error("enemy bars: drawing threw; off for this session");
        g_drawEnemyBars = nullptr;
    }
}

}  // namespace enemybars
