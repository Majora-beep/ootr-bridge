// Skyrim's compass bar restyled like the remake. User, 2026-11-26: "can you do something with the compass" ->
// "Restyle the compass bar". Included by plugin.cpp inside its anonymous namespace after oot_hud.inl; drawn through
// hearts_hud.inl's Present hook (g_drawCompass / g_compassWanted), before the OoT HUD.
//
// How (vanilla interface/hudmenu.swf, read from Skyrim - Interface.bsa: the compass clip
// _root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass holds DirectionRect (the scrolling N/E/S/W strip, with a
// ThreeSixty child at 360 degrees), hCompassFrame (the frame), MarkerHolder / QuestHolder (the markers) and
// CompassMask_mc (the window)): the strip and the frame are made invisible, Skyrim's markers stay as they are, and the
// remake's bar, end swirls, centre notch and the direction letters are drawn over the same place. Where each direction
// goes is read from Skyrim's own (invisible, still moving) strip every frame: its 0 and its ThreeSixty child taken to
// the screen, so the letters line up with Skyrim's markers whatever the compass's width or angle. Shown whenever
// Skyrim's compass is (its holder's _visible/_alpha, the compass's own _visible, the HUD movie visible).
// Art: textures\oot\hud\compass.dds (tools/make_oot_compass.py); letters in the name font (Cetra).

namespace ootcompass {

constexpr const char* kHolder = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder";
constexpr const char* kCompass = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass";
constexpr const char* kStrip = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.DirectionRect";
// 2026-11-26 first run: "strip true, 360 false, frame false, window true" - ThreeSixty and hCompassFrame are not where
// the SWF's string order suggested. Now: the 0/360 marks are looked for beside the strip (Compass.Zero/ThreeSixty) and in
// it; the frame is any child of the compass with "frame" in its name; without 0/360 marks the camera's heading is used.
constexpr const char* kThreeSixty = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.DirectionRect.ThreeSixty";
constexpr const char* kZeroC = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.Zero";
constexpr const char* kThreeSixtyC = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.ThreeSixty";
std::vector<std::string> g_framePaths;  // children of the compass hidden with the strip
constexpr const char* kMask = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.CompassMask_mc";

struct Snapshot {
    bool show = false;
    float alpha = 1.0f;
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0;  // the compass window on screen, pixels
    float deg0 = 0, deg360 = 0;            // screen x of the strip's 0 and 360 degrees
};
std::mutex g_mutex;
Snapshot g_snap;

double Num(const RE::GFxValue& obj, const char* member, double fallback = 0.0) {
    RE::GFxValue v;
    if (obj.GetMember(member, &v) && v.IsNumber()) return v.GetNumber();
    return fallback;
}

bool Bool(const RE::GFxValue& obj, const char* member, bool fallback = true) {
    RE::GFxValue v;
    if (obj.GetMember(member, &v) && v.IsBool()) return v.GetBool();
    return fallback;
}

void SetStyledHidden(RE::GFxMovieView* movie, bool hide) {
    movie->SetVariable((std::string(kStrip) + "._visible").c_str(), RE::GFxValue(!hide));
    for (const auto& f : g_framePaths) movie->SetVariable((f + "._visible").c_str(), RE::GFxValue(!hide));
}

std::string Members(RE::GFxMovieView* movie, const char* path) {
    RE::GFxValue v;
    if (!movie->GetVariable(&v, path) || !(v.IsObject() || v.IsDisplayObject())) return "(not there)";
    std::string names;
    v.VisitMembers([&](const char* name, const RE::GFxValue& m) {
        if (names.size() < 1200) {
            names += name;
            names += m.IsDisplayObject() ? "* " : " ";
        }
    });
    return names;
}

float CameraHeadingDeg() {
    auto* cam = RE::Main::WorldRootCamera();
    if (!cam) return 0.0f;
    const auto& r = cam->world.rotate;  // the camera looks down its own X axis
    const float fx = r.entry[0][0], fy = r.entry[1][0];
    return std::fmod(std::atan2(fx, fy) * 57.29578f + 720.0f, 360.0f);
}

// Main thread, every frame.
// User, 2026-11-29: "make the compass thinner and a tiny bit higher up on the screen". Higher: Skyrim's whole compass
// holder (its markers with it) is lifted by this share of the screen height while the restyle is on; the bar follows
// its window as before. Thinner: the bar's height in Draw.
constexpr double kLift = 0.012;

void Tick() {
    static bool hidden = false, broken = false, logged = false;
    static bool lifted = false;
    static double baseY = 0.0, liftedY = 0.0;  // the holder's own _y, and the one we set
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    auto off = [&]() {
        if (hidden && movie) SetStyledHidden(movie, false);
        hidden = false;
        if (lifted && movie && movie->IsAvailable(kHolder)) {  // Skyrim's compass back where it was
            movie->SetVariable((std::string(kHolder) + "._y").c_str(), RE::GFxValue(baseY));
        }
        lifted = false;
        g_compassWanted = false;
        std::lock_guard lock(g_mutex);
        g_snap.show = false;
    };
    if (!g_settings.ootCompass || !movie || broken) {
        off();
        return;
    }
    if (!logged) {
        logged = true;
        const bool ok = movie->IsAvailable(kStrip) && movie->IsAvailable(kMask);
        spdlog::info("compass: Skyrim's compass parts {} (strip {}, window {}; 0/360 marks: beside the strip {}/{}, in it {})",
                     ok ? "found" : "NOT found", movie->IsAvailable(kStrip), movie->IsAvailable(kMask),
                     movie->IsAvailable(kZeroC), movie->IsAvailable(kThreeSixtyC), movie->IsAvailable(kThreeSixty));
        spdlog::info("compass: compass children: {}", Members(movie, kCompass));
        spdlog::info("compass: strip children: {}", Members(movie, kStrip));
        RE::GFxValue comp;
        if (movie->GetVariable(&comp, kCompass)) {
            comp.VisitMembers([&](const char* name, const RE::GFxValue& m) {
                std::string n = name;
                std::string low = n;
                for (auto& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (m.IsDisplayObject() && low.find("frame") != std::string::npos) {
                    g_framePaths.push_back(std::string(kCompass) + "." + n);
                }
            });
        }
        std::string frames;
        for (const auto& f : g_framePaths) frames += f + " ";
        spdlog::info("compass: frame parts hidden: {}", frames.empty() ? std::string("none found") : frames);
        if (!ok) {
            broken = true;  // a replaced HUD: leave Skyrim's compass alone
            off();
            return;
        }
    }
    // 2026-11-28 crash (SkyrimSE.exe+0xD0DDA6 under mask.Invoke("getBounds"), the moment Skyrim went to the
    // background): no Scaleform calls while Skyrim isn't the foreground window - the bar keeps its last frame - and
    // the window clip must still resolve before anything is asked of it
    if (!SkyrimIsForeground()) return;
    if (!movie->IsAvailable(kMask) || !movie->IsAvailable(kStrip)) {
        off();
        return;
    }
    RE::GFxValue holder, compass, strip, mask, root;
    if (!movie->GetVariable(&holder, kHolder) || !movie->GetVariable(&compass, kCompass) ||
        !movie->GetVariable(&strip, kStrip) || !movie->GetVariable(&mask, kMask) || !movie->GetVariable(&root, "_root")) {
        off();
        return;
    }
    const float alpha = static_cast<float>(std::clamp(Num(holder, "_alpha", 100.0), 0.0, 100.0) / 100.0);
    const bool visible = movie->GetVisible() && Bool(holder, "_visible") && Bool(compass, "_visible") && alpha > 0.01f &&
                         !(ui->GameIsPaused());
    if (!hidden || g_quarterTick) {  // re-asserted, in case the HUD shows them again on its own
        SetStyledHidden(movie, true);
        hidden = true;
    }
    {  // lift the holder; re-based whenever Skyrim moves it itself (a resolution change, a HUD reset)
        const RE::GRectF stage = movie->GetVisibleFrameRect();
        const double y = Num(holder, "_y");
        if (stage.Height() > 0.0f && (!lifted || std::abs(y - liftedY) > 0.01)) {
            baseY = y;
            liftedY = baseY - kLift * stage.Height();
            holder.SetMember("_y", RE::GFxValue(liftedY));
            if (!lifted) spdlog::info("compass: lifted {:.1f} stage px (holder _y {:.1f})", baseY - liftedY, baseY);
            lifted = true;
        }
    }
    if (!visible) {
        g_compassWanted = false;
        std::lock_guard lock(g_mutex);
        g_snap.show = false;
        return;
    }
    // the window, in stage coordinates
    RE::GFxValue bounds;
    if (!mask.Invoke("getBounds", &bounds, &root, 1) || !bounds.IsObject()) {
        off();
        return;
    }
    const double bx0 = Num(bounds, "xMin"), bx1 = Num(bounds, "xMax"), by0 = Num(bounds, "yMin"), by1 = Num(bounds, "yMax");
    // the strip's 0 and 360 degrees, in stage coordinates
    auto toGlobal = [&](RE::GFxValue& clip, double x) {
        RE::GFxValue pt;
        movie->CreateObject(&pt);
        pt.SetMember("x", RE::GFxValue(x));
        pt.SetMember("y", RE::GFxValue(0.0));
        clip.Invoke("localToGlobal", nullptr, &pt, 1);
        return Num(pt, "x", x);
    };
    double g0 = 0.0, g360 = 0.0;
    const char* how = "";
    RE::GFxValue zeroC, threeC, three;
    if (movie->GetVariable(&zeroC, kZeroC) && movie->GetVariable(&threeC, kThreeSixtyC) && zeroC.IsDisplayObject() &&
        threeC.IsDisplayObject()) {
        // marks beside the strip: Skyrim moves the strip between them as the angle goes 0..360, so 360 degrees on the
        // strip is their distance; north is the strip's own 0
        const double span = std::abs(toGlobal(compass, Num(zeroC, "_x")) - toGlobal(compass, Num(threeC, "_x")));
        g0 = toGlobal(strip, 0.0);
        g360 = g0 + span;
        how = "0/360 marks beside the strip";
    } else if (movie->GetVariable(&three, kThreeSixty) && three.IsDisplayObject()) {
        g0 = toGlobal(strip, 0.0);
        g360 = toGlobal(strip, Num(three, "_x"));
        how = "360 mark in the strip";
    } else {
        // no marks: the camera's heading, half a turn across the window
        const double w = bx1 - bx0;
        const double cx = (bx0 + bx1) * 0.5;
        g0 = cx - CameraHeadingDeg() / 360.0 * (2.0 * w);
        g360 = g0 + 2.0 * w;
        how = "camera heading";
    }
    static const char* lastHow = nullptr;
    if (lastHow != how) {
        lastHow = how;
        spdlog::info("compass: directions placed from the {}", how);
    }
    // stage -> screen
    const RE::GRectF vr = movie->GetVisibleFrameRect();
    RE::GViewport vp;
    movie->GetViewport(&vp);
    if (vr.Width() <= 0.0f || vr.Height() <= 0.0f || vp.width <= 0 || vp.height <= 0 || std::abs(g360 - g0) < 1.0) {
        off();
        return;
    }
    auto sx = [&](double x) { return static_cast<float>(vp.left + (x - vr.left) / vr.Width() * vp.width); };
    auto sy = [&](double y) { return static_cast<float>(vp.top + (y - vr.top) / vr.Height() * vp.height); };
    Snapshot s;
    s.show = true;
    s.alpha = alpha;
    s.x0 = sx(bx0);
    s.x1 = sx(bx1);
    s.y0 = sy(by0);
    s.y1 = sy(by1);
    s.deg0 = sx(g0);
    s.deg360 = sx(g360);
    static int geomLogs = 0;
    if (g_secondTick && geomLogs < 5) {
        ++geomLogs;
        const float span = (s.x1 - s.x0) / std::abs(s.deg360 - s.deg0) * 360.0f;
        const float centreDeg = std::fmod((((s.x0 + s.x1) * 0.5f - s.deg0) / (s.deg360 - s.deg0) * 360.0f) + 720.0f, 360.0f);
        spdlog::info("compass: window {:.0f}-{:.0f} x {:.0f}-{:.0f} px, shows {:.0f} degrees, centre {:.0f} deg "
                     "(camera heading {:.0f})",
                     s.x0, s.x1, s.y0, s.y1, span, centreDeg,
                     CameraHeadingDeg());
    }
    {
        std::lock_guard lock(g_mutex);
        g_snap = s;
    }
    g_compassWanted = true;
}

// ---- render thread ----
struct Gpu {
    bool tried = false, failed = false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> tex;
} r;
constexpr RECT kBody{0, 0, 858, 113}, kEdges{0, 113, 858, 226}, kSwirl{0, 226, 170, 396}, kNotch{170, 226, 266, 322},
    kDot{266, 226, 298, 258};

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    if (r.failed) return;
    if (!r.tried) {
        r.tried = true;
        if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\hud\\compass.dds", nullptr, &r.tex))) {
            spdlog::warn("compass: textures\\oot\\hud\\compass.dds not loaded; compass restyle off");
            r.failed = true;
            return;
        }
    }
    ootdialogue::EnsureLoaded(device);  // the name font for the letters
    Snapshot s;
    {
        std::lock_guard lock(g_mutex);
        if (!g_snap.show) return;
        s = g_snap;
    }
    const float a = s.alpha;
    const float cx = (s.x0 + s.x1) * 0.5f, cy = (s.y0 + s.y1) * 0.5f, mw = s.x1 - s.x0;
    // 2026-11-29 thinner again ("make the compass thinner"): 0.035H / 0.8 of the window -> 0.026H / 0.6
    const float bh = std::max(0.026f * H, (s.y1 - s.y0) * 0.6f), bw = mw * 1.12f;
    const DirectX::XMVECTORF32 c{{{a, a, a, a}}};
    auto rect = [](float x, float y, float w, float h) {
        return RECT{static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h)};
    };
    b.Draw(r.tex.Get(), rect(cx - bw * 0.5f, cy - bh * 0.5f, bw, bh), &kBody, c);
    b.Draw(r.tex.Get(), rect(cx - bw * 0.5f, cy - bh * 0.5f, bw, bh), &kEdges, c);
    const float sw = bh * 1.1f;
    b.Draw(r.tex.Get(), rect(cx - bw * 0.5f - sw * 0.55f, cy - sw * 0.5f, sw, sw), &kSwirl, c);
    b.Draw(r.tex.Get(), DirectX::XMFLOAT2{cx + bw * 0.5f + sw * 0.55f, cy}, &kSwirl, c, 0.0f, DirectX::XMFLOAT2{85, 85},
           DirectX::XMFLOAT2{sw / 170.0f, sw / 170.0f}, DirectX::SpriteEffects_FlipHorizontally);

    // the directions, where Skyrim's strip puts them
    const float per = s.deg360 - s.deg0;  // screen px per 360 degrees (sign follows the strip)
    static constexpr struct {
        float deg;
        const wchar_t* label;
    } kDirs[] = {{0, L"N"}, {45, nullptr}, {90, L"E"}, {135, nullptr}, {180, L"S"}, {225, nullptr}, {270, L"W"}, {315, nullptr}};
    const auto* font = ootdialogue::r.name.get();
    const float ns = 0.02f * H / ootdialogue::kNamePx;  // letters shrunk with the bar so they still fit inside it
    for (const auto& d : kDirs) {
        for (int k = -2; k <= 2; ++k) {
            const float x = s.deg0 + (d.deg / 360.0f + k) * per;
            if (x < s.x0 || x > s.x1) continue;
            const float edge = std::min(x - s.x0, s.x1 - x);
            const float fade = a * std::clamp(edge / (mw * 0.08f), 0.0f, 1.0f);
            if (d.label && font) {
                const std::wstring l(d.label);
                const float w = ootdialogue::Measure(*font, l) * ns;
                const DirectX::XMFLOAT4 col = d.deg == 0 ? DirectX::XMFLOAT4{1.0f, 0.47f, 0.35f, 1} : DirectX::XMFLOAT4{1, 1, 1, 1};
                ootdialogue::Text(b, *font, l, x - w * 0.5f, cy - font->GetLineSpacing() * ns * 0.5f, ns, col, fade);
            } else {
                const float ds = 0.0065f * H;
                const DirectX::XMVECTORF32 dc{{{0.8f * fade, 0.8f * fade, 0.8f * fade, 0.8f * fade}}};
                b.Draw(r.tex.Get(), rect(x - ds * 0.5f, cy - ds * 0.5f, ds, ds), &kDot, dc);
            }
        }
    }
    const float nh = bh * 0.45f;
    b.Draw(r.tex.Get(), rect(cx - nh * 0.5f, cy - bh * 0.5f - nh * 0.55f, nh, nh), &kNotch, c);
    // the Map tab's waypoint, on the bar and over the world (map_ui.inl)
    menumap::DrawHud(b, device, W, H, s.x0, s.x1, cy, bh, s.deg0, s.deg360, a);
}

void DrawCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    try {
        Draw(b, device, W, H);
    } catch (...) {
        r.failed = true;
        spdlog::error("compass: drawing threw; compass restyle off for this session");
    }
}

}  // namespace ootcompass
