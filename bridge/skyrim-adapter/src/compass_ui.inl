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
constexpr const char* kThreeSixty = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.DirectionRect.ThreeSixty";
constexpr const char* kFrame = "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass.hCompassFrame";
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
    movie->SetVariable((std::string(kFrame) + "._visible").c_str(), RE::GFxValue(!hide));
}

// Main thread, every frame.
void Tick() {
    static bool hidden = false, broken = false, logged = false;
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    auto off = [&]() {
        if (hidden && movie) SetStyledHidden(movie, false);
        hidden = false;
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
        const bool ok = movie->IsAvailable(kStrip) && movie->IsAvailable(kThreeSixty) && movie->IsAvailable(kFrame) &&
                        movie->IsAvailable(kMask);
        spdlog::info("compass: Skyrim's compass parts {} (strip {}, 360 {}, frame {}, window {})", ok ? "found" : "NOT all found",
                     movie->IsAvailable(kStrip), movie->IsAvailable(kThreeSixty), movie->IsAvailable(kFrame),
                     movie->IsAvailable(kMask));
        if (!ok) {
            broken = true;  // a replaced HUD: leave Skyrim's compass alone
            off();
            return;
        }
    }
    RE::GFxValue holder, compass, strip, three, mask, root;
    if (!movie->GetVariable(&holder, kHolder) || !movie->GetVariable(&compass, kCompass) ||
        !movie->GetVariable(&strip, kStrip) || !movie->GetVariable(&three, kThreeSixty) ||
        !movie->GetVariable(&mask, kMask) || !movie->GetVariable(&root, "_root")) {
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
    auto toGlobal = [&](double x) {
        RE::GFxValue pt;
        movie->CreateObject(&pt);
        pt.SetMember("x", RE::GFxValue(x));
        pt.SetMember("y", RE::GFxValue(0.0));
        strip.Invoke("localToGlobal", nullptr, &pt, 1);
        return Num(pt, "x", x);
    };
    const double threeX = Num(three, "_x");
    const double g0 = toGlobal(0.0), g360 = toGlobal(threeX);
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
                     RE::PlayerCharacter::GetSingleton()
                         ? std::fmod(RE::PlayerCharacter::GetSingleton()->GetAngleZ() * 57.29578f + 720.0f, 360.0f)
                         : 0.0f);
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
    (void)W;
    const float a = s.alpha;
    const float cx = (s.x0 + s.x1) * 0.5f, cy = (s.y0 + s.y1) * 0.5f, mw = s.x1 - s.x0;
    const float bh = std::max(0.05f * H, (s.y1 - s.y0) * 1.1f), bw = mw * 1.12f;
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
    const float ns = 0.03f * H / ootdialogue::kNamePx;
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
                const float ds = 0.008f * H;
                const DirectX::XMVECTORF32 dc{{{0.8f * fade, 0.8f * fade, 0.8f * fade, 0.8f * fade}}};
                b.Draw(r.tex.Get(), rect(x - ds * 0.5f, cy - ds * 0.5f, ds, ds), &kDot, dc);
            }
        }
    }
    const float nh = bh * 0.45f;
    b.Draw(r.tex.Get(), rect(cx - nh * 0.5f, cy - bh * 0.5f - nh * 0.55f, nh, nh), &kNotch, c);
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
