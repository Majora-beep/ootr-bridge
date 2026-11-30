// Navi's little comments. User, 2026-11-29: "can you have navi make little comments when certain things happen in
// skyrim like she does in oot with the speech bubbles, these comments shouldnt interrupt gameplay at all just like in
// oot". Included by plugin.cpp right after navi_hints.inl, inside the same namespace (navihints): it shares the hint
// files, their parser and conditions (Score), the voice and the render hook.
//
// A comment is a short line in the remake's Navi speech balloon (PaBalloonMessage_00: BalloonWindowNavi_00 fill +
// BalloonWindowNaviGlow_00 edge, textures\oot\hud\navi_balloon.dds from tools/make_navi_balloon.py) floating just
// above Navi on screen, its tail pointing at her. No input is taken, nothing pauses, Navi keeps flying as she does;
// the balloon fades out after a few seconds. Only while following, never over a menu, the dialogue window or her
// hint window.
//
// What she comments on is data: a "comments" list in any hint file (SKSE\Plugins\OoTBridgeNaviHints\*.json), each
// with an "event" plus the hints' own conditions (location, keyword, time, quest, ...) and a few of its own:
//   enterLocation   Link walks into a location (once per location and comment each session)
//   combat          a fight starts
//   lockOn          Z-targeting picks a new target          "targetKeyword" / "targetRace" / "targetHostile"
//   kill            the last Z-targeted enemy dies           (the same target conditions)
//   lowHealth       health drops under a quarter
//   night / dawn    20:00 / 06:00 pass while outdoors
//   weather         the weather turns                        "weather": rain / snow / cloudy / clear
//   levelUp         the player levels up
//   idle            Link stands still                        "idleSeconds" (default 120)
//   swim            Link starts swimming
// "chance" (0-1) and "cooldown" (seconds, default 300) per comment; INI [Navi] NaviCommentGap between any two.

namespace navihints {

std::mt19937& CommentRng() {
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}

struct CommentState {
    bool init = false;
    bool showing = false;
    std::int64_t endNs = 0, lastAnyNs = 0;
    std::map<std::string, std::int64_t> lastNs;  // per comment id
    std::set<std::string> once;                  // "id|location" for enterLocation, "id|idle stretch" for idle
    RE::FormID loc = 0;
    bool combat = false, low = false, swimming = false;
    RE::ActorHandle lockTarget, killWatch;
    std::int64_t killWatchUntil = 0;
    int dayZone = -1;  // 0 day, 1 night
    RE::TESWeather* weather = nullptr;
    std::uint16_t level = 0;
    RE::NiPoint3 idlePos{};
    std::int64_t idleSince = 0;
    float sx = -1.0f, sy = -1.0f;  // smoothed anchor
} g_cs;

const char* WeatherKind() {
    auto* sky = RE::Sky::GetSingleton();
    auto* w = sky ? sky->currentWeather : nullptr;
    if (!w) return "";
    using F = RE::TESWeather::WeatherDataFlag;
    if (w->data.flags.any(F::kSnow)) return "snow";
    if (w->data.flags.any(F::kRainy)) return "rain";
    if (w->data.flags.any(F::kCloudy)) return "cloudy";
    return "clear";
}

bool TargetOk(const Hint& c, RE::Actor* target, RE::PlayerCharacter* player) {
    if (c.targetKeywords.empty() && c.targetRaces.empty() && c.targetHostile < 0) return true;
    if (!target) return false;
    if (!c.targetKeywords.empty() &&
        std::none_of(c.targetKeywords.begin(), c.targetKeywords.end(), [&](const std::string& k) { return target->HasKeywordString(k); }))
        return false;
    if (!c.targetRaces.empty()) {
        auto* race = target->GetRace();
        if (std::none_of(c.targetRaces.begin(), c.targetRaces.end(),
                         [&](const std::string& r) { return IEq(EdOf(race), r) || IEq(NameOf(race), r); }))
            return false;
    }
    if (c.targetHostile >= 0 && target->IsHostileToActor(player) != (c.targetHostile == 1)) return false;
    return true;
}

void ShowComment(const std::wstring& text) {
    const std::int64_t now = NowNs();
    const float secs = std::clamp(2.2f + static_cast<float>(text.size()) * 0.05f, 2.5f, 7.0f);
    g_cs.showing = true;
    g_cs.endNs = now + static_cast<std::int64_t>(secs * 1e9);
    std::lock_guard lock(g_mutex);
    g_snap.comment = text;
    g_snap.commentStartNs = now;
    g_snap.commentEndNs = g_cs.endNs;
}

void HideComment() {
    if (!g_cs.showing) return;
    g_cs.showing = false;
    std::lock_guard lock(g_mutex);
    g_snap.comment.clear();
}

bool CommentShowing() { return g_cs.showing; }

// One of the event's comments that fit, if any (and if Navi isn't still busy with the last one).
bool Fire(const char* ev, RE::PlayerCharacter* player, const Place& p, RE::Actor* target = nullptr, float idleFor = 0.0f) {
    const std::int64_t now = NowNs();
    if (g_cs.showing) return false;
    if (g_cs.lastAnyNs && now - g_cs.lastAnyNs < static_cast<std::int64_t>(g_settings.naviCommentGap * 1e9)) return false;
    const RE::FormID locId = !p.chain.empty() ? p.chain[0]->GetFormID() : 0;
    const std::string weather = WeatherKind();
    int best = -1;
    std::vector<Hint*> picks;
    for (auto& c : g_comments) {
        if (!IEq(c.event, ev)) continue;
        if (auto it = g_cs.lastNs.find(c.id); it != g_cs.lastNs.end() &&
                                              now - it->second < static_cast<std::int64_t>(c.cooldown * 1e9))
            continue;
        if (IEq(ev, "enterLocation") && g_cs.once.contains(std::format("{}|{:08X}", c.id, locId))) continue;
        if (IEq(ev, "idle") && (idleFor < c.idleSeconds || g_cs.once.contains(std::format("{}|{}", c.id, g_cs.idleSince))))
            continue;
        if (!TargetOk(c, target, player)) continue;
        if (!c.weather.empty() && !IEq(c.weather, weather)) continue;
        const int s = Score(c, p, player);
        if (s < 0) continue;
        if (s > best) {
            best = s;
            picks.clear();
        }
        if (s == best) picks.push_back(&c);
    }
    if (picks.empty()) return false;
    Hint* c = picks[std::uniform_int_distribution<size_t>(0, picks.size() - 1)(CommentRng())];
    // the place / idle stretch counts as seen even if the dice say no, so she doesn't try again every tick
    if (IEq(ev, "enterLocation")) g_cs.once.insert(std::format("{}|{:08X}", c->id, locId));
    if (IEq(ev, "idle")) g_cs.once.insert(std::format("{}|{}", c->id, g_cs.idleSince));
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(CommentRng()) > c->chance) return false;
    const auto& line = c->text[std::uniform_int_distribution<size_t>(0, c->text.size() - 1)(CommentRng())];
    ShowComment(Fill(ootdialogue::Widen(line.c_str()), player, p));
    g_cs.lastNs[c->id] = now;
    g_cs.lastAnyNs = now;
    Voice(c->voice);
    spdlog::info("navi comments: \"{}\" on {} (score {})", c->id, ev, best);
    return true;
}

// Where the balloon points: Navi on screen (above Link's head when she isn't shown). Every frame while it shows.
void UpdateAnchor(RE::PlayerCharacter* player) {
    RE::NiPoint3 at;
    if (g_navi.host && g_navi.posValid) {
        at = g_navi.pos;
        at.z += 10.0f * g_settings.naviScale;
    } else {
        at = player->GetPosition();
        at.z += std::clamp(player->GetHeight(), 60.0f, 200.0f) * 1.05f;
    }
    auto* cam = RE::Main::WorldRootCamera();
    float x = 0, y = 0, z = 0;
    const bool ok = cam && cam->WorldPtToScreenPt3(at, x, y, z, 1e-5f) && z > 0.0f;
    if (ok) {
        y = 1.0f - y;  // the projection's y runs up
        if (g_cs.sx < 0.0f) {
            g_cs.sx = x;
            g_cs.sy = y;
        }
        g_cs.sx += (x - g_cs.sx) * 0.3f;  // smoothed: her drifting and the camera's sway don't shake it
        g_cs.sy += (y - g_cs.sy) * 0.3f;
    }
    std::lock_guard lock(g_mutex);
    g_snap.commentAnchor = ok;
    g_snap.commentX = g_cs.sx;
    g_snap.commentY = g_cs.sy;
}

// Main thread, every frame (from navihints::Tick).
void CommentsTick(RE::PlayerCharacter* player, bool loaded, bool blocked) {
    const std::int64_t now = NowNs();
    if (g_cs.showing && (now > g_cs.endNs || blocked || g_open || !g_engaged)) HideComment();
    if (g_cs.showing && player) UpdateAnchor(player);
    if (!g_cs.showing) g_cs.sx = g_cs.sy = -1.0f;
    if (!g_settings.naviComments || !g_engaged || !loaded || !player) {
        g_cs.init = false;
        return;
    }
    if (!g_quarterTick) return;
    EnsureLoaded();
    const Place p = Here(player);
    auto* av = player->AsActorValueOwner();
    const float hp = av ? av->GetActorValue(RE::ActorValue::kHealth) : 1.0f;
    const float hpMax = av ? std::max(1.0f, av->GetPermanentActorValue(RE::ActorValue::kHealth)) : 1.0f;
    const auto* cal = RE::Calendar::GetSingleton();
    const float hour = cal ? cal->GetHour() : 12.0f;
    const int dayZone = (hour >= 20.0f || hour < 6.0f) ? 1 : 0;
    auto* sky = RE::Sky::GetSingleton();
    RE::TESWeather* weather = sky ? sky->currentWeather : nullptr;
    const auto* state = player->AsActorState();
    const bool swimming = state && state->IsSwimming();
    const bool combat = player->IsInCombat();
    const RE::FormID locId = !p.chain.empty() ? p.chain[0]->GetFormID() : 0;
    const auto pos = player->GetPosition();
    auto lockPtr = g_lock.target.get();
    RE::Actor* locked = g_lock.active ? lockPtr.get() : nullptr;

    if (!g_cs.init) {  // first look (after loading, or following again): what is now is no news
        g_cs.init = true;
        g_cs.loc = locId;
        g_cs.combat = combat;
        g_cs.low = hp / hpMax < 0.25f;
        g_cs.dayZone = dayZone;
        g_cs.weather = weather;
        g_cs.level = player->GetLevel();
        g_cs.swimming = swimming;
        g_cs.idlePos = pos;
        g_cs.idleSince = now;
        g_cs.lockTarget = locked ? locked->GetHandle() : RE::ActorHandle{};
        return;
    }
    if (blocked || g_open) return;  // nothing new while a menu or her window is up (the edges below wait)

    // idle: Link hasn't moved
    if ((pos - g_cs.idlePos).Length() > 60.0f || combat) {
        g_cs.idlePos = pos;
        g_cs.idleSince = now;
    }
    const float idleFor = static_cast<float>(now - g_cs.idleSince) / 1e9f;

    // the edges, most urgent first; one comment at most (Fire refuses while one shows or within NaviCommentGap)
    const bool low = hp > 0.0f && hp / hpMax < 0.25f;
    if (low && !g_cs.low) {
        Fire("lowHealth", player, p);
        g_cs.low = true;
    } else if (hp / hpMax > 0.5f) {
        g_cs.low = false;  // healed well up: the next drop counts again
    }

    if (locked && locked->GetHandle() != g_cs.lockTarget) {
        Fire("lockOn", player, p, locked);
        if (g_lock.hostile) {
            g_cs.killWatch = locked->GetHandle();
            g_cs.killWatchUntil = now + 15'000'000'000LL;
        }
    }
    g_cs.lockTarget = locked ? locked->GetHandle() : RE::ActorHandle{};
    if (locked && g_lock.hostile && locked->GetHandle() == g_cs.killWatch) g_cs.killWatchUntil = now + 15'000'000'000LL;
    if (g_cs.killWatch) {
        auto w = g_cs.killWatch.get();
        if (w && w->IsDead()) {
            Fire("kill", player, p, w.get());
            g_cs.killWatch = {};
        } else if (!w || now > g_cs.killWatchUntil) {
            g_cs.killWatch = {};
        }
    }

    if (combat && !g_cs.combat) Fire("combat", player, p);
    g_cs.combat = combat;

    if (locId != g_cs.loc) {
        Fire("enterLocation", player, p);
        g_cs.loc = locId;
    }

    const std::uint16_t level = player->GetLevel();
    if (level > g_cs.level) Fire("levelUp", player, p);
    g_cs.level = level;

    if (weather != g_cs.weather) {
        static std::string lastKind;
        const std::string kind = WeatherKind();
        if (!p.interior && kind != lastKind && !lastKind.empty()) Fire("weather", player, p);
        lastKind = kind;
        g_cs.weather = weather;
    }

    if (dayZone != g_cs.dayZone) {
        if (!p.interior) Fire(dayZone == 1 ? "night" : "dawn", player, p);
        g_cs.dayZone = dayZone;
    }

    if (swimming && !g_cs.swimming) Fire("swim", player, p);
    g_cs.swimming = swimming;

    if (idleFor > 5.0f && !combat) Fire("idle", player, p, nullptr, idleFor);
}

// ---- render thread ----
Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> g_balloonTex;
bool g_balloonTried = false;

// One speech balloon in the remake's balloon art: Navi's comments, and other speakers' lines (outfit_look.inl's NPC
// remarks: their name on the first line, in nameColor). Anchored where its tail points (0..1 of the screen, y down).
struct Balloon {
    std::wstring text, name;
    std::int64_t startNs = 0, endNs = 0;
    bool anchor = false;
    float x = 0.5f, y = 0.25f;
    RE::NiColor fill, edge;
    DirectX::XMFLOAT4 nameColor{1.0f, 0.85f, 0.45f, 1.0f};
};

void DrawBalloon(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H, const Balloon& bl) {
    if (bl.text.empty()) return;
    if (!g_balloonTried) {
        g_balloonTried = true;
        if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\hud\\navi_balloon.dds", nullptr, &g_balloonTex))) {
            g_balloonTex.Reset();
            spdlog::warn("navi comments: textures\\oot\\hud\\navi_balloon.dds not loaded (tools/make_navi_balloon.py); "
                         "her comments show in a plain box");
        }
    }
    using namespace ootdialogue;
    const std::int64_t now = NowNs();
    const float local = static_cast<float>(now - bl.startNs) / 1e9f;
    const float left = static_cast<float>(bl.endNs - now) / 1e9f;
    const float in = std::clamp(local / 0.18f, 0.0f, 1.0f);
    const float alpha = in * std::clamp(left / 0.35f, 0.0f, 1.0f);
    if (alpha <= 0.0f) return;
    const float pop = 0.8f + 0.2f * (1.0f - (1.0f - in) * (1.0f - in));  // grows in, like the remake's balloons
    const auto& tf = *r.text;
    const float k = std::max(0.3f, g_settings.naviCommentScale) * pop;
    const float ts = 0.021f * H / kTextPx * k;
    auto lines = Wrap(tf, bl.text, 0.30f * W / ts);
    const size_t first = bl.name.empty() ? 0 : 1;  // lines[0] is the speaker's name
    if (first) lines.insert(lines.begin(), bl.name);
    float textW = 0.0f;
    for (const auto& l : lines) textW = std::max(textW, Measure(tf, l) * ts);
    const float lineH = tf.GetLineSpacing() * ts * 1.1f;
    const float textH = lineH * static_cast<float>(lines.size());
    // the balloon (171x117 in the remake): body x 13-157, y 13-93; tail tip at (35, 103)
    const float sc = std::max(0.62f * H / 1080.0f * k, (textH + 0.022f * H * k) / 80.0f);
    const float pad = 24.0f * sc;
    const float mid = std::max(0.0f, textW + 2.0f * pad - 144.0f * sc);
    const float bw = 171.0f * sc + mid, bh = 117.0f * sc;
    const float ax = bl.anchor ? bl.x * W : 0.5f * W;
    const float ay = bl.anchor ? bl.y * H : 0.25f * H;
    float x0 = ax - 35.0f * sc, y0 = ay - 0.012f * H - 103.0f * sc;
    x0 = std::clamp(x0, 0.01f * W, std::max(0.01f * W, 0.99f * W - bw));
    y0 = std::clamp(y0, 0.01f * H, std::max(0.01f * H, 0.95f * H - bh));
    if (g_balloonTex) {
        const auto& fc = bl.fill;
        const auto& ec = bl.edge;
        const float fa = alpha * 0.88f;
        const DirectX::XMVECTORF32 fill{{{fc.red * fa, fc.green * fa, fc.blue * fa, fa}}};
        const DirectX::XMVECTORF32 edge{{{ec.red * alpha, ec.green * alpha, ec.blue * alpha, 0.0f}}};  // added light
        auto slices = [&](int cellX, DirectX::FXMVECTOR col) {
            const float xs[4] = {x0, x0 + 60.0f * sc, x0 + 60.0f * sc + 52.0f * sc + mid, x0 + bw};
            const int src[4] = {0, 60, 112, 171};
            for (int i = 0; i < 3; ++i) {
                const RECT sr{cellX + src[i], 0, cellX + src[i + 1], 117};
                const RECT dr{static_cast<LONG>(xs[i]), static_cast<LONG>(y0), static_cast<LONG>(xs[i + 1]),
                              static_cast<LONG>(y0 + bh)};
                b.Draw(g_balloonTex.Get(), dr, &sr, col);
            }
        };
        slices(0, fill);
        slices(256, edge);
    } else {
        Sprite(b, kWindow, {x0 + 10.0f * sc, y0 + 10.0f * sc, bw - 20.0f * sc, 85.0f * sc}, alpha);
    }
    const float cx = x0 + (13.0f * sc + bw - 14.0f * sc) * 0.5f;
    const float cy = y0 + 53.0f * sc;
    for (size_t i = 0; i < lines.size(); ++i) {
        const float lw = Measure(tf, lines[i]) * ts;
        Text(b, tf, lines[i], cx - lw * 0.5f, cy - textH * 0.5f + lineH * static_cast<float>(i) + (lineH - tf.GetLineSpacing() * ts) * 0.5f,
             ts, i < first ? bl.nameColor : DirectX::XMFLOAT4{1, 1, 1, 1}, alpha);
    }
}

void DrawComment(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H, const Snap& s) {
    if (s.comment.empty()) return;
    Balloon bl;
    bl.text = s.comment;
    bl.startNs = s.commentStartNs;
    bl.endNs = s.commentEndNs;
    bl.anchor = s.commentAnchor;
    bl.x = s.commentX;
    bl.y = s.commentY;
    bl.fill = g_settings.naviCommentFill;
    bl.edge = g_settings.naviColorIdle;
    DrawBalloon(b, device, W, H, bl);
}

}  // namespace navihints
