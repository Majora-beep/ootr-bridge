// OoT hearts in place of Skyrim's health bar while following (user, 2026-11-25: "convert skyrims healthbar into
// hearts like in oot when follow mode is on"). Included by plugin.cpp inside its anonymous namespace, after the
// follow-mode code (needs g_settings, g_engaged, SkyrimMenuWantsPad, g_quarterTick, g_secondTick).
//
// What is shown: as many heart containers as Link has in OoT (GuestState::maxLife is in quarter hearts: 52 = 13
// hearts, measured 2026-11-25), or HeartContainers from the INI; Skyrim's health fills them in quarters (any health
// left shows at least a quarter). The heart holding the last quarter beats, faster under a quarter of max health.
// Sprites: textures\oot\hud\hearts.dds (tools/make_hud_hearts.py, the remake's own HUD pieces: 0..4 quarters).
//
// How: Skyrim's health meter (HUD movie _root.HUDMovieBaseInstance.Health) is made invisible, and the hearts are
// drawn with DirectXTK's SpriteBatch from a hook on the swap chain's Present (vtable slot 8), straight onto the back
// buffer, top left like OoT. Every D3D11 state SpriteBatch touches is saved before and restored after (Skyrim caches
// its own states), as ImGui's DX11 backend does.

// Extension point for other overlays (the item menu, src/item_menu.inl): set g_drawOverlay once (e.g. at data load)
// and raise g_overlayWanted while it has something to show. It is called on the render thread inside the same
// SpriteBatch Begin/End as the hearts (premultiplied alpha, linear clamp), after them, with the device (for loading
// textures on first use) and the back buffer size in pixels. Exceptions are caught; drawing then stops for the session.
using OverlayDrawFn = void (*)(DirectX::SpriteBatch& batch, ID3D11Device* device, float width, float height);
OverlayDrawFn g_drawOverlay = nullptr;
std::atomic<bool> g_overlayWanted{false};
// A second slot, the same way, for the OoT dialogue window (src/dialogue_ui.inl); drawn after the first.
OverlayDrawFn g_drawDialogue = nullptr;
std::atomic<bool> g_dialogueWanted{false};
// And one for the OoT HUD (src/oot_hud.inl): drawn after the hearts, before the item menu (which stays on top).
OverlayDrawFn g_drawHud = nullptr;
// Drawn first, under the hearts and the compass (the Lens of Truth's screen overlay, src/oot_hud.inl), while the HUD is.
OverlayDrawFn g_drawUnder = nullptr;
std::atomic<bool> g_hudWanted{false};
// And the restyled compass bar (src/compass_ui.inl): drawn before the OoT HUD.
OverlayDrawFn g_drawCompass = nullptr;
std::atomic<bool> g_compassWanted{false};
// And the ocarina (src/ocarina.inl): drawn last, over everything (its warp fade covers the screen).
OverlayDrawFn g_drawOcarina = nullptr;
std::atomic<bool> g_ocarinaWanted{false};
// And Navi's hint window / "Navi wants to talk" prompt (src/navi_hints.inl): after the dialogue window, before the ocarina.
OverlayDrawFn g_drawNavi = nullptr;
std::atomic<bool> g_naviWanted{false};
// And the enemy health bars (src/enemy_bars.inl): the target's bar and the floating ones, under the hearts and the HUD.
OverlayDrawFn g_drawEnemyBars = nullptr;
std::atomic<bool> g_enemyBarsWanted{false};

struct HeartsShared {
    std::atomic<bool> show{false};
    std::atomic<int> containers{0};
    std::atomic<int> quarters{0};
    std::atomic<bool> low{false};
    // Double Defense (src/double_defense.inl): the gold rim (hearts.dds row 1), and when it was gained (the rims'
    // white flash and glow, row 2 - the remake's DefenceBorn).
    std::atomic<bool> doubleDefense{false};
    std::atomic<long long> ddGainNs{0};
} g_hearts;

// OoT's lock-on arrows (2026-11-25): four arrows round the Z-target, pointing in, flying in on lock and turning
// slowly, tinted LockArrowColor (red). Projected on the main thread (UpdateLockArrows, from UpdateHearts) into screen
// shares; drawn in the same Present pass as the hearts. textures\oot\hud\lockon_arrow.dds (tools/make_lockon_arrow.py).
struct ArrowsShared {
    std::atomic<bool> show{false};
    std::atomic<float> x{0.0f}, y{0.0f}, r{0.0f};  // centre (share of width / height), radius (share of height)
    std::atomic<long long> sinceNs{0};             // when this target was locked (fly-in)
} g_arrows;

namespace hearts {
using Microsoft::WRL::ComPtr;

struct Gpu {
    bool tried = false, failed = false;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    std::unique_ptr<DirectX::SpriteBatch> batch;
    std::unique_ptr<DirectX::CommonStates> states;
    ComPtr<ID3D11ShaderResourceView> tex;
    ComPtr<ID3D11ShaderResourceView> arrowTex;  // null if missing: hearts still draw
    ComPtr<ID3D11ShaderResourceView> arrowTrimTex;  // OoT's white edge, drawn untinted over the arrow (null: no trim)
    ComPtr<ID3D11ShaderResourceView> arrowGlowTex;  // the soft halo under each arrow, additive (null: no halo)
    ComPtr<ID3D11ShaderResourceView> whiteTex;  // 1x1 white: the age switch's black fade (g_screenBlack)
    bool ddRows = false;  // hearts.dds has the Double Defense rows (480x288; an older 480x96 atlas has not)
    std::uint64_t frames = 0;
} g;

// The remake's heart spacing, in heart sizes (its HUD: a column step a little under the heart, rows tucked closer).
constexpr float kHeartStep = 0.89f, kHeartRowStep = 0.69f;

// The atlas tile for a heart holding q quarters: row 0 plain, row 1 Double Defense's gold rim.
RECT HeartSrc(int q) {
    const long row = g.ddRows && g_hearts.doubleDefense.load(std::memory_order_relaxed) ? 96 : 0;
    return RECT{q * 96, row, q * 96 + 96, row + 96};
}

// Double Defense gained: each rim flashes white and glows, heart by heart (the remake's DefenceBorn). Render thread.
void DrawDoubleDefenseFlash(DirectX::SpriteBatch& b, DirectX::XMFLOAT2 pos, float scale, int i) {
    if (!g.ddRows || !g_hearts.doubleDefense.load(std::memory_order_relaxed)) return;
    const long long since = g_hearts.ddGainNs.load(std::memory_order_relaxed);
    if (since <= 0) return;
    const float t = static_cast<float>(NowNs() - since) / 1e9f - 0.06f * i;
    if (t < 0.0f || t > 1.0f) return;
    const float glow = std::sin(t * 3.14159265f);               // swells and fades over the second
    const float white = std::clamp(1.0f - t / 0.6f, 0.0f, 1.0f);  // the white rim melts into the gold
    const RECT glowSrc{0, 192, 96, 288}, whiteSrc{96, 192, 192, 288};
    const DirectX::XMFLOAT2 origin{48.0f, 48.0f};
    b.Draw(g.tex.Get(), pos, &glowSrc, DirectX::XMVECTORF32{{{glow, glow, glow, glow}}}, 0.0f, origin,
           scale * (1.0f + 0.15f * glow));
    b.Draw(g.tex.Get(), pos, &whiteSrc, DirectX::XMVECTORF32{{{white, white, white, white}}}, 0.0f, origin, scale);
}

// Link's hearts anywhere, the same sprites (the item menu's header draws them small, as the remake's menu does).
// x0 y0 = the first heart's centre. Render thread, inside the Present pass's batch.
void DrawHeartsAt(DirectX::SpriteBatch& b, float x0, float y0, float size, float step, float rowStep) {
    if (!g.tex) return;
    const int containers = std::clamp(g_hearts.containers.load(), 0, 20);
    const int quarters = g_hearts.quarters.load();
    for (int i = 0; i < containers; ++i) {
        const int q = std::clamp(quarters - 4 * i, 0, 4);
        const RECT src = HeartSrc(q);
        b.Draw(g.tex.Get(), DirectX::XMFLOAT2{x0 + (i % 10) * step, y0 + (i / 10) * rowStep}, &src, DirectX::Colors::White,
               0.0f, DirectX::XMFLOAT2{48.0f, 48.0f}, size / 96.0f);
    }
}

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
PresentFn s_present = nullptr;

// Everything SpriteBatch sets, saved before drawing and put back after.
struct StateBackup {
    UINT scissorCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    UINT viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_RECT scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ID3D11RasterizerState* rs = nullptr;
    ID3D11BlendState* blend = nullptr;
    FLOAT blendFactor[4]{};
    UINT sampleMask = 0;
    UINT stencilRef = 0;
    ID3D11DepthStencilState* ds = nullptr;
    ID3D11ShaderResourceView* psSRV = nullptr;
    ID3D11SamplerState* psSampler = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr;
    ID3D11DomainShader* dsh = nullptr;
    UINT psInstCount = 256, vsInstCount = 256, gsInstCount = 256;
    ID3D11ClassInstance* psInst[256]{};
    ID3D11ClassInstance* vsInst[256]{};
    ID3D11ClassInstance* gsInst[256]{};
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11Buffer* ib = nullptr;
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* vsCB = nullptr;
    UINT ibOffset = 0, vbStride = 0, vbOffset = 0;
    DXGI_FORMAT ibFormat = DXGI_FORMAT_UNKNOWN;
    ID3D11InputLayout* layout = nullptr;
    ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView* dsv = nullptr;

    void Save(ID3D11DeviceContext* c) {
        c->RSGetScissorRects(&scissorCount, scissors);
        c->RSGetViewports(&viewportCount, viewports);
        c->RSGetState(&rs);
        c->OMGetBlendState(&blend, blendFactor, &sampleMask);
        c->OMGetDepthStencilState(&ds, &stencilRef);
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
        c->PSGetShaderResources(0, 1, &psSRV);
        c->PSGetSamplers(0, 1, &psSampler);
        c->PSGetShader(&ps, psInst, &psInstCount);
        c->VSGetShader(&vs, vsInst, &vsInstCount);
        c->VSGetConstantBuffers(0, 1, &vsCB);
        c->GSGetShader(&gs, gsInst, &gsInstCount);
        c->HSGetShader(&hs, nullptr, nullptr);
        c->DSGetShader(&dsh, nullptr, nullptr);
        c->IAGetPrimitiveTopology(&topology);
        c->IAGetIndexBuffer(&ib, &ibFormat, &ibOffset);
        c->IAGetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
        c->IAGetInputLayout(&layout);
    }
    template <class T>
    static void Drop(T*& p) {
        if (p) p->Release();
        p = nullptr;
    }
    void Restore(ID3D11DeviceContext* c) {
        c->RSSetScissorRects(scissorCount, scissors);
        c->RSSetViewports(viewportCount, viewports);
        c->RSSetState(rs);
        c->OMSetBlendState(blend, blendFactor, sampleMask);
        c->OMSetDepthStencilState(ds, stencilRef);
        c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv);
        c->PSSetShaderResources(0, 1, &psSRV);
        c->PSSetSamplers(0, 1, &psSampler);
        c->PSSetShader(ps, psInst, psInstCount);
        c->VSSetShader(vs, vsInst, vsInstCount);
        c->VSSetConstantBuffers(0, 1, &vsCB);
        c->GSSetShader(gs, gsInst, gsInstCount);
        c->HSSetShader(hs, nullptr, 0);
        c->DSSetShader(dsh, nullptr, 0);
        c->IASetPrimitiveTopology(topology);
        c->IASetIndexBuffer(ib, ibFormat, ibOffset);
        c->IASetVertexBuffers(0, 1, &vb, &vbStride, &vbOffset);
        c->IASetInputLayout(layout);
        Drop(rs), Drop(blend), Drop(ds), Drop(psSRV), Drop(psSampler), Drop(ps), Drop(vs), Drop(vsCB), Drop(gs), Drop(hs),
            Drop(dsh), Drop(ib), Drop(vb), Drop(layout), Drop(dsv);
        for (auto*& r : rtvs) Drop(r);
        for (UINT i = 0; i < psInstCount; ++i) Drop(psInst[i]);
        for (UINT i = 0; i < vsInstCount; ++i) Drop(vsInst[i]);
        for (UINT i = 0; i < gsInstCount; ++i) Drop(gsInst[i]);
    }
};

bool Init(IDXGISwapChain* sc) {
    if (FAILED(sc->GetDevice(IID_PPV_ARGS(&g.device)))) {
        spdlog::warn("hearts: no D3D11 device from the swap chain; hearts off");
        return false;
    }
    g.device->GetImmediateContext(&g.ctx);
    const HRESULT hr = DirectX::CreateDDSTextureFromFile(g.device.Get(), L"Data\\textures\\oot\\hud\\hearts.dds", nullptr,
                                                         &g.tex);
    if (FAILED(hr)) {
        spdlog::warn("hearts: textures\\oot\\hud\\hearts.dds not loaded (hr {:#x}); hearts off",
                     static_cast<std::uint32_t>(hr));
        return false;
    }
    {
        ComPtr<ID3D11Resource> res;
        ComPtr<ID3D11Texture2D> t2;
        g.tex->GetResource(&res);
        D3D11_TEXTURE2D_DESC td{};
        if (res && SUCCEEDED(res.As(&t2))) t2->GetDesc(&td);
        g.ddRows = td.Height >= 288;
        if (!g.ddRows) spdlog::warn("hearts: hearts.dds is {}x{}, without the Double Defense rows (rebuild it: "
                                    "tools/make_hud_hearts.py); no gold rim", td.Width, td.Height);
    }
    if (FAILED(DirectX::CreateDDSTextureFromFile(g.device.Get(), L"Data\\textures\\oot\\hud\\lockon_arrow.dds", nullptr,
                                                 &g.arrowTex))) {
        spdlog::warn("hearts: textures\\oot\\hud\\lockon_arrow.dds not loaded; lock-on arrows off");
    }
    if (FAILED(DirectX::CreateDDSTextureFromFile(g.device.Get(), L"Data\\textures\\oot\\hud\\lockon_arrow_trim.dds", nullptr,
                                                 &g.arrowTrimTex))) {
        spdlog::warn("hearts: textures\\oot\\hud\\lockon_arrow_trim.dds not loaded; lock-on arrows without the white trim");
    }
    if (FAILED(DirectX::CreateDDSTextureFromFile(g.device.Get(), L"Data\\textures\\oot\\hud\\lockon_arrow_glow.dds", nullptr,
                                                 &g.arrowGlowTex))) {
        spdlog::warn("hearts: textures\\oot\\hud\\lockon_arrow_glow.dds not loaded; lock-on arrows without their halo");
    }
    {
        const std::uint32_t white = 0xFFFFFFFFu;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 1;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init{&white, 4, 4};
        ComPtr<ID3D11Texture2D> t;
        if (FAILED(g.device->CreateTexture2D(&td, &init, &t)) ||
            FAILED(g.device->CreateShaderResourceView(t.Get(), nullptr, &g.whiteTex))) {
            spdlog::warn("hearts: no 1x1 white texture; the age switch fade is off");
        }
    }
    g.batch = std::make_unique<DirectX::SpriteBatch>(g.ctx.Get());
    g.states = std::make_unique<DirectX::CommonStates>(g.device.Get());
    spdlog::info("hearts: renderer ready");
    return true;
}

void Draw(IDXGISwapChain* sc) {
    if (g.failed) return;
    if (!g.tried) {
        g.tried = true;
        if (!Init(sc)) {
            g.failed = true;
            return;
        }
    }
    const bool heartsOn = g_hearts.show.load(std::memory_order_relaxed);
    const bool overlayOn = g_drawOverlay && g_overlayWanted.load(std::memory_order_relaxed);
    const bool dialogueOn = g_drawDialogue && g_dialogueWanted.load(std::memory_order_relaxed);
    const bool hudOn = g_drawHud && g_hudWanted.load(std::memory_order_relaxed);
    const bool compassOn = g_drawCompass && g_compassWanted.load(std::memory_order_relaxed);
    const bool ocarinaOn = g_drawOcarina && g_ocarinaWanted.load(std::memory_order_relaxed);
    const bool naviOn = g_drawNavi && g_naviWanted.load(std::memory_order_relaxed);
    const bool enemyOn = g_drawEnemyBars && g_enemyBarsWanted.load(std::memory_order_relaxed);
    const int containers = heartsOn ? std::clamp(g_hearts.containers.load(), 0, 20) : 0;
    const int quarters = g_hearts.quarters.load();
    const bool arrowsOn = g_arrows.show.load(std::memory_order_relaxed) && g.arrowTex;
    const float black = g.whiteTex ? std::clamp(g_screenBlack.load(std::memory_order_relaxed), 0.0f, 1.0f) : 0.0f;
    if (containers <= 0 && !overlayOn && !arrowsOn && !dialogueOn && !hudOn && !compassOn && !ocarinaOn && !naviOn && !enemyOn && black <= 0.0f)
        return;
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    D3D11_TEXTURE2D_DESC desc{};
    back->GetDesc(&desc);
    // Community Shaders' HDR output (2026-11-29, traversal_compat.inl): the art is sRGB for an 8-bit back buffer
    // 2026-11-29: Community Shaders' Upscaling makes the buffer 10-bit for frame generation and keeps the SDR (sRGB)
    // colour space when its HDR is off, where 8-bit sRGB art draws right: only an HDR colour space is warned about
    // (its "HDR Display" / "enableHDR" in SettingsUser.json; no file or no key keeps the warning).
    static bool hdrWarned = false;
    bool hdrSpace = true;
    if (!hdrWarned && desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM) {
        std::ifstream f("Data\\SKSE\\Plugins\\CommunityShaders\\SettingsUser.json");
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string js = ss.str();
        const auto at = js.find("\"enableHDR\"");
        if (at != std::string::npos) {
            const auto colon = js.find(':', at);
            const auto v = colon != std::string::npos ? js.find_first_not_of(" \t", colon + 1) : std::string::npos;
            hdrSpace = v != std::string::npos && js.compare(v, 4, "true") == 0;
        }
    }
    if (!hdrWarned && hdrSpace &&
        (desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM || desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)) {
        hdrWarned = true;
        spdlog::warn("hearts: the back buffer is HDR (format {}, Community Shaders' HDR?) - the OoT HUD's colours may "
                     "look washed out or dim; turn HDR off there if they do", static_cast<int>(desc.Format));
    }
    // A view made per frame and dropped after: holding the back buffer would block the game's ResizeBuffers.
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(g.device->CreateRenderTargetView(back.Get(), nullptr, &rtv))) {
        if (g.frames++ == 0) spdlog::warn("hearts: no render target view on the back buffer (format {})", static_cast<int>(desc.Format));
        return;
    }
    StateBackup saved;
    saved.Save(g.ctx.Get());
    ID3D11RenderTargetView* rt = rtv.Get();
    g.ctx->OMSetRenderTargets(1, &rt, nullptr);
    const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(desc.Width), static_cast<float>(desc.Height), 0.0f, 1.0f};
    g.ctx->RSSetViewports(1, &vp);

    const float W = static_cast<float>(desc.Width), H = static_cast<float>(desc.Height);
    const float size = std::max(8.0f, g_settings.heartSize * H);
    const float step = size * kHeartStep, rowStep = size * kHeartRowStep;  // the remake's spacing (2026-11-29)
    const float x0 = g_settings.heartsX * W + size * 0.5f, y0 = g_settings.heartsY * H + size * 0.5f;
    const int lastFilled = quarters > 0 ? (quarters - 1) / 4 : -1;
    const double t = std::chrono::duration<double>(Clock::now() - g_start).count();
    const double rate = g_hearts.low.load() ? 2.6 : 1.3;  // beats per second
    const float beat = static_cast<float>(std::max(0.0, std::sin(t * rate * 2.0 * 3.14159265)));
    g.batch->Begin(DirectX::SpriteSortMode_Deferred, g.states->AlphaBlend(), g.states->LinearClamp());
    if (hudOn && g_drawUnder) g_drawUnder(*g.batch, g.device.Get(), W, H);  // under everything else
    if (enemyOn) g_drawEnemyBars(*g.batch, g.device.Get(), W, H);  // world-side bars, under the hearts and the HUD
    for (int i = 0; i < containers; ++i) {
        const int q = std::clamp(quarters - 4 * i, 0, 4);
        const RECT src = HeartSrc(q);
        const float scale = size / 96.0f * (i == lastFilled ? 1.0f + 0.12f * beat * beat : 1.0f);
        const DirectX::XMFLOAT2 pos{x0 + (i % 10) * step, y0 + (i / 10) * rowStep};
        g.batch->Draw(g.tex.Get(), pos, &src, DirectX::Colors::White, 0.0f, DirectX::XMFLOAT2{48.0f, 48.0f}, scale);
        DrawDoubleDefenseFlash(*g.batch, pos, scale, i);
    }
    if (arrowsOn) {
        const float cx = g_arrows.x.load() * W, cy = g_arrows.y.load() * H;
        const float r = std::max(18.0f, g_arrows.r.load() * H);
        const float ta = static_cast<float>(std::max(0LL, NowNs() - g_arrows.sinceNs.load())) / 1e9f;
        const float fly = 1.0f + 2.0f * std::pow(std::max(0.0f, 1.0f - ta / 0.2f), 2.0f);  // OoT's arrows close in
        const float spin = std::fmod(ta * 1.2f, 6.2831853f);
        // 2026-11-29 (a remake screenshot): smaller than before against the ring (the triangle ~1/3 of its radius),
        // pale salmon fill, white trim, a soft warm halo (tools/make_lockon_arrow.py)
        const float size = std::clamp(r * 0.38f, 12.0f, 0.05f * H);
        const auto& c = g_settings.lockArrowColor;
        const DirectX::XMVECTORF32 tint{{{c.red, c.green, c.blue, 1.0f}}};
        const auto& gc = g_settings.lockArrowGlow;
        const DirectX::XMVECTORF32 glowTint{{{gc.red, gc.green, gc.blue, 0.0f}}};  // alpha 0: added (premultiplied)
        const bool glow = g.arrowGlowTex && gc.red + gc.green + gc.blue > 0.0f;
        for (int k = 0; k < 4; ++k) {
            const float a = spin + 0.7853982f + k * 1.5707963f;
            const DirectX::XMFLOAT2 pos{cx + std::cos(a) * r * fly, cy + std::sin(a) * r * fly};
            // the sprite's tip points down (+y); turned by a + 90 degrees it points at the centre
            if (glow) {  // 128 px, twice the sprite's area round the same triangle
                g.batch->Draw(g.arrowGlowTex.Get(), pos, nullptr, glowTint, a + 1.5707963f, DirectX::XMFLOAT2{64.0f, 64.0f},
                              size / 64.0f);
            }
            g.batch->Draw(g.arrowTex.Get(), pos, nullptr, tint, a + 1.5707963f, DirectX::XMFLOAT2{32.0f, 32.0f}, size / 64.0f);
            // User, 2026-11-27: "add a white trim along the arrows of the ztargetting feature" - untinted, over the fill
            if (g.arrowTrimTex) {
                g.batch->Draw(g.arrowTrimTex.Get(), pos, nullptr, DirectX::Colors::White, a + 1.5707963f,
                              DirectX::XMFLOAT2{32.0f, 32.0f}, size / 64.0f);
            }
        }
    }
    if (compassOn) g_drawCompass(*g.batch, g.device.Get(), W, H);
    if (hudOn) g_drawHud(*g.batch, g.device.Get(), W, H);
    if (overlayOn) g_drawOverlay(*g.batch, g.device.Get(), W, H);
    if (dialogueOn) g_drawDialogue(*g.batch, g.device.Get(), W, H);
    if (naviOn) g_drawNavi(*g.batch, g.device.Get(), W, H);
    if (ocarinaOn) g_drawOcarina(*g.batch, g.device.Get(), W, H);
    if (black > 0.0f) {  // the age switch's fade, over everything (premultiplied: black at this alpha)
        const RECT full{0, 0, static_cast<long>(W), static_cast<long>(H)};
        g.batch->Draw(g.whiteTex.Get(), full, DirectX::XMVECTORF32{{{0.0f, 0.0f, 0.0f, black}}});
    }
    g.batch->End();
    saved.Restore(g.ctx.Get());
    if (g.frames++ % 3600 == 0) {
        spdlog::info("hearts: drawn {} containers, {} quarters, back buffer {}x{} format {}", containers, quarters, desc.Width,
                     desc.Height, static_cast<int>(desc.Format));
    }
}

HRESULT STDMETHODCALLTYPE Present(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (g_hearts.show.load(std::memory_order_relaxed) || g_arrows.show.load(std::memory_order_relaxed) ||
        (g_drawOverlay && g_overlayWanted.load(std::memory_order_relaxed)) ||
        (g_drawDialogue && g_dialogueWanted.load(std::memory_order_relaxed)) ||
        (g_drawHud && g_hudWanted.load(std::memory_order_relaxed)) ||
        (g_drawCompass && g_compassWanted.load(std::memory_order_relaxed)) ||
        (g_drawOcarina && g_ocarinaWanted.load(std::memory_order_relaxed)) ||
        (g_drawNavi && g_naviWanted.load(std::memory_order_relaxed)) ||
        (g_drawEnemyBars && g_enemyBarsWanted.load(std::memory_order_relaxed)) ||
        g_screenBlack.load(std::memory_order_relaxed) > 0.0f) {
        try {
            Draw(sc);
        } catch (...) {
            g.failed = true;
            spdlog::error("hearts: drawing threw; hearts off for this session");
        }
    }
    return s_present(sc, sync, flags);
}
}  // namespace hearts

void InstallPresentHook() {
    auto* window = RE::BSGraphics::Renderer::GetCurrentRenderWindow();
    auto* sc = window ? reinterpret_cast<IDXGISwapChain*>(window->swapChain) : nullptr;
    if (!sc) {
        spdlog::warn("hearts: no swap chain at data load; hearts off");
        return;
    }
    void** vtbl = *reinterpret_cast<void***>(sc);
    hearts::s_present = reinterpret_cast<hearts::PresentFn>(vtbl[8]);
    const auto hook = reinterpret_cast<std::uintptr_t>(&hearts::Present);
    REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtbl[8]), &hook, sizeof(hook));
    spdlog::info("hearts: Present hooked");
}

// Skyrim's own health meter: invisible while the hearts are up, back when they go.
void SetSkyrimHealthBarHidden(bool hide) {
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    if (!movie) return;
    static bool checked = false;
    constexpr const char* kMeter = "_root.HUDMovieBaseInstance.Health";
    if (!checked) {
        checked = true;
        spdlog::info("hearts: Skyrim's health meter {} ({})", movie->IsAvailable(kMeter) ? "found" : "NOT found", kMeter);
    }
    movie->SetVariable("_root.HUDMovieBaseInstance.Health._visible", RE::GFxValue(!hide));
}

// Where the lock-on arrows go this frame: the target's chest on screen, sized by how tall its upper half looks.
void UpdateLockArrows() {
    static RE::ActorHandle shownFor;
    auto ptr = g_lock.target.get();
    RE::Actor* a = g_settings.lockArrows && g_lock.active && !g_lock.talk ? ptr.get() : nullptr;  // none on a talk focus
    auto* cam = a ? RE::Main::WorldRootCamera() : nullptr;
    if (!cam) {
        g_arrows.show = false;
        shownFor = {};
        return;
    }
    const RE::NiPoint3 centre = LockPoint(a);
    RE::NiPoint3 top = a->GetPosition();
    top.z += std::clamp(a->GetHeight(), 40.0f, 600.0f);
    float x = 0, y = 0, z = 0, x2 = 0, y2 = 0, z2 = 0;
    if (!cam->WorldPtToScreenPt3(centre, x, y, z, 1e-5f) || z < 0.0f || !cam->WorldPtToScreenPt3(top, x2, y2, z2, 1e-5f)) {
        g_arrows.show = false;  // behind the camera
        return;
    }
    if (a->GetHandle() != shownFor) {
        shownFor = a->GetHandle();
        g_arrows.sinceNs = NowNs();
    }
    g_arrows.x = x;
    g_arrows.y = 1.0f - y;  // the projection's y runs up
    g_arrows.r = std::clamp(std::abs(y2 - y) * 1.3f, 0.03f, 0.4f);
    g_arrows.show = true;
}

void UpdateHearts(RE::PlayerCharacter* player, const ootbridge::GuestState& guest, bool loaded) {
    UpdateLockArrows();  // the arrows ride along with the hearts' per-tick update
    static bool meterHidden = false;
    const bool want = g_settings.showHearts && g_engaged && loaded && player && !player->IsDead() && !SkyrimMenuWantsPad();
    if (!want) {
        g_hearts.show = false;
        if (meterHidden) {
            SetSkyrimHealthBarHidden(false);
            meterHidden = false;
            spdlog::info("hearts: off, Skyrim's health bar back");
        }
        return;
    }
    int containers = g_settings.heartContainers;
    if (containers <= 0) containers = guest.maxLife > 0 ? (guest.maxLife + 3) / 4 : 10;
    containers = std::clamp(containers, 1, 20);
    const float cur = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    const float max = player->GetActorValueMax(RE::ActorValue::kHealth);
    const float frac = max > 0.0f ? std::clamp(cur / max, 0.0f, 1.0f) : 0.0f;
    const int quarters = cur > 0.0f ? std::clamp(static_cast<int>(std::ceil(frac * containers * 4 - 1e-4f)), 1, containers * 4) : 0;
    g_hearts.containers = containers;
    g_hearts.quarters = quarters;
    g_hearts.low = frac < 0.25f;
    g_hearts.show = true;
    if (!meterHidden || g_quarterTick) {  // re-asserted: the HUD may show its meters again on its own
        SetSkyrimHealthBarHidden(true);
        if (!meterHidden) {
            spdlog::info("hearts: on ({} containers{}), Skyrim's health bar hidden", containers,
                         g_settings.heartContainers > 0 ? ", from the INI" : guest.maxLife > 0 ? ", Link's in OoT" : ", default");
        }
        meterHidden = true;
    }
    static int lastQuarters = -1;
    if (g_secondTick && quarters != lastQuarters) {
        lastQuarters = quarters;
        spdlog::info("hearts: health {:.0f}/{:.0f} -> {}/{} quarters", cur, max, quarters, containers * 4);
    }
}
