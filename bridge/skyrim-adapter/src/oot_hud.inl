// OoT-style HUD while following. User, 2026-11-26: "work on a game UI similar to OOTs for skyrim, so i can see what
// item i have selected among other things". Included by plugin.cpp inside its anonymous namespace after
// dialogue_ui.inl (shares its fonts) and item_menu.inl (reads the reader's item block through itemmenu::Snapshot).
// Drawn through hearts_hud.inl's Present hook (g_drawHud / g_hudWanted), after the hearts, under the item menu.
//
// What it shows (only while following, like the hearts; hidden while a Skyrim menu has the pad):
//   - top right, the remake's buttons: X (green) = Link's sword (user, 2026-11-26: "sword is the X button no B") (Kokiri Sword as a child, Master Sword as an adult);
//     A (blue) = what the action button does in Skyrim right now ("Talk", "Open", ... from the follow prompt, blank when
//     OoT's own A has something to do); RT (yellow) = the item on RT (the one picked in the item menu), with its count
//   - under the hearts: the magic meter = Skyrim's magicka (Skyrim's own Magicka bar is hidden meanwhile); longer
//     with more max magicka, like OoT's double magic
//   - bottom left: the rupee counter = Skyrim's gold
// Art: textures\oot\hud\hud.dds (tools/make_oot_hud.py) and the item menu's icons (textures\oot\items\icons.dds,
// SKSE\Plugins\OoTBridgeItemMenu.txt, the other session's tools/make_item_menu.py).

namespace oothud {

struct Snapshot {
    bool show = false;
    float magicka = 0.0f, magickaMax = 0.0f;
    std::int32_t gold = 0;
    bool child = false;
    std::string rtIcon;      // icon name of the RT item ("" none)
    std::int32_t rtCount = -1;
    bool rtUsable = true;
    std::wstring action;     // A's word ("" nothing)
    std::string weaponModel; // X: the equipped Skyrim weapon's model (lower case, under meshes\), "" none
    std::string weaponType;  // ...and its type for the fallback icon ("sword", "mace", "warhammer"...)
};
std::mutex g_mutex;
Snapshot g_snap;

void SetSkyrimMagickaHidden(bool hide) {
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    if (!movie) return;
    static bool checked = false;
    constexpr const char* kMeter = "_root.HUDMovieBaseInstance.Magica";
    if (!checked) {
        checked = true;
        spdlog::info("hud: Skyrim's magicka meter {} ({})", movie->IsAvailable(kMeter) ? "found" : "NOT found", kMeter);
    }
    movie->SetVariable("_root.HUDMovieBaseInstance.Magica._visible", RE::GFxValue(!hide));
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded, const ootbridge::GuestState& guest) {
    static bool meterHidden = false;
    const bool want = g_settings.ootHud && g_engaged && loaded && player && !player->IsDead() && !SkyrimMenuWantsPad();
    if (!want) {
        if (meterHidden) {
            meterHidden = false;
            SetSkyrimMagickaHidden(false);
            spdlog::info("hud: off, Skyrim's magicka bar back");
        }
        g_hudWanted = false;
        std::lock_guard lock(g_mutex);
        g_snap.show = false;
        return;
    }
    Snapshot s;
    s.show = true;
    auto* av = player->AsActorValueOwner();
    s.magicka = av ? av->GetActorValue(RE::ActorValue::kMagicka) : 0.0f;
    s.magickaMax = player->GetActorValueMax(RE::ActorValue::kMagicka);
    s.gold = player->GetGoldAmount();
    s.child = g_linkChild;
    // the RT item, from the reader's item block (the item menu maps it)
    itemmenu::MapItems();
    static ootbridge::ItemsBlock items{};
    if (itemmenu::Snapshot(items) && items.rtValue[0]) {
        for (std::uint32_t i = 0; i < std::min<std::uint32_t>(items.slotCount, ootbridge::kMaxItemSlots); ++i) {
            const auto& slot = items.slots[i];
            if (slot.value[0] && std::strcmp(slot.value, items.rtValue) == 0) {
                s.rtIcon = slot.icon;
                s.rtCount = slot.count;
                s.rtUsable = slot.usable != 0;
                break;
            }
        }
    }
    // RT: a Skyrim shout or power from the Thu'um page (thuum_menu.inl), dimmed while the Thu'um recovers
    if (thuum::OnRt()) {
        s.rtIcon = thuum::RtIsShout() ? "#shout" : "#power";
        s.rtCount = -1;
        s.rtUsable = !thuum::Recovering(player);
    }
    // X: the weapon Link swings (user, 2026-11-26: "master sword should not always be the sword icon it should have a
    // mini icon of the actual sword equipped") - the Skyrim weapon in his right hand (the melee one while OoT's bow
    // borrowed the hand). Icons per weapon model from tools/make_weapon_icons.py, else per weapon type.
    {
        RE::TESObjectWEAP* w = nullptr;
        if (auto* f = player->GetEquippedObject(false); f && f->Is(RE::FormType::Weapon)) w = f->As<RE::TESObjectWEAP>();
        if (w && (w->IsBow() || w->IsCrossbow())) {
            if (auto* melee = itemtools::SavedMelee()) w = melee;
        }
        if (w && w->GetModel()) {
            std::string m = w->GetModel();
            std::transform(m.begin(), m.end(), m.begin(), [](unsigned char ch) { return ch == '/' ? '\\' : static_cast<char>(std::tolower(ch)); });
            if (m.rfind("meshes\\", 0) == 0) m = m.substr(7);
            s.weaponModel = m;
            using WT = RE::WEAPON_TYPE;
            switch (w->GetWeaponType()) {
                case WT::kHandToHandMelee: s.weaponType = "fists"; break;
                case WT::kOneHandSword: s.weaponType = "sword"; break;
                case WT::kOneHandDagger: s.weaponType = "dagger"; break;
                case WT::kOneHandAxe: s.weaponType = "waraxe"; break;
                case WT::kOneHandMace: s.weaponType = "mace"; break;
                case WT::kTwoHandSword: s.weaponType = "greatsword"; break;
                case WT::kTwoHandAxe: s.weaponType = w->HasKeywordString("WeapTypeWarhammer") ? "warhammer" : "battleaxe"; break;
                case WT::kBow: s.weaponType = "bow"; break;
                case WT::kStaff: s.weaponType = "staff"; break;
                case WT::kCrossbow: s.weaponType = "crossbow"; break;
                default: break;
            }
        }
    }
    // the Ocarina is on RT Skyrim-side only too (ocarina.inl plays it); the slot names the Fairy Ocarina or the
    // Ocarina of Time, whichever Link has
    if (itemmenu::RtIsOcarina()) {
        for (std::uint32_t i = 0; i < std::min<std::uint32_t>(items.slotCount, ootbridge::kMaxItemSlots); ++i) {
            if (std::strcmp(items.slots[i].value, "Ocarina") == 0) {
                s.rtIcon = items.slots[i].icon;
                s.rtCount = -1;
                s.rtUsable = true;
                break;
            }
        }
    }
    // the Business Scrub seed is on RT Skyrim-side only (OoT's RT holds Empty so OoT never opens its shop)
    if (itemmenu::RtIsScrubSeed()) {
        s.rtIcon = "Item_ScrubBusinessSeed";
        s.rtCount = -1;
        for (std::uint32_t i = 0; i < std::min<std::uint32_t>(items.slotCount, ootbridge::kMaxItemSlots); ++i) {
            if (std::strcmp(items.slots[i].icon, "Item_ScrubBusinessSeed") == 0) {
                s.rtCount = items.slots[i].count;
                s.rtUsable = items.slots[i].count > 0;
                break;
            }
        }
    }
    // Skyrim's potions on RT (item menu, 2026-11-27): OoT's Red / Green Potion bottle with the number carried
    if (const int kind = itemmenu::RtPotion()) {
        s.rtIcon = kind == 1 ? "Item_Bottle_RedPotion" : "Item_Bottle_GreenPotion";
        s.rtCount = itemmenu::PotionCount(kind);
        s.rtUsable = s.rtCount > 0;
    }
    // A: what the action button uses in Skyrim (the follow prompt's target), only while OoT's own A is free
    if (g_promptRef && (guest.status & ootbridge::guest_status::kPromptEmpty)) {
        if (auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(g_promptRef)) {
            std::string t = ActionText(ref);
            const auto sp = t.find(' ');
            if (sp != std::string::npos) t.resize(sp);
            s.action = ootdialogue::Widen(t.c_str());
        }
    }
    if (!meterHidden || g_quarterTick) {  // re-asserted: the HUD may show its meters again on its own
        SetSkyrimMagickaHidden(true);
        if (!meterHidden) spdlog::info("hud: on, Skyrim's magicka bar hidden");
        meterHidden = true;
    }
    static std::string lastRt = "?";
    if (s.rtIcon != lastRt) {
        lastRt = s.rtIcon;
        spdlog::info("hud: RT item {}", s.rtIcon.empty() ? "none" : s.rtIcon);
    }
    {
        std::lock_guard lock(g_mutex);
        g_snap = std::move(s);
    }
    g_hudWanted = true;
}

// ---- render thread ----
struct Gpu {
    bool tried = false, failed = false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> hud, icons, weapons;
    std::unordered_map<std::string, RECT> iconRects;  // "Item_Hookshot" -> rect in icons.dds
    std::unordered_map<std::string, RECT> weaponRects, weaponTypeRects;  // model / type -> rect in weapon_icons.dds
} r;

constexpr RECT kBase{0, 0, 128, 128}, kRing{128, 0, 256, 128}, kSwordKid{256, 0, 384, 128}, kSwordAdult{384, 0, 512, 128},
    kRupee{512, 0, 640, 128}, kLetterA{640, 0, 704, 64}, kLetterX{768, 0, 832, 64}, kGlow{896, 0, 1024, 128},
    kMpFrame{0, 128, 512, 152}, kMpBase{0, 152, 512, 176}, kMpFill{0, 176, 512, 200}, kNumBase{0, 208, 512, 288},
    kBowPtr{640, 128, 672, 192}, kBowPtrSh{672, 128, 704, 192}, kBowDot{704, 128, 736, 160}, kBowDotSh{736, 128, 768, 160};

// OoT's aim reticle (aim_camera.inl decides when): four ticks round a dot, with their shadows, at the screen's centre.
void DrawReticle(DirectX::SpriteBatch& b, ID3D11ShaderResourceView* hud, float W, float H) {
    const float cx = W * 0.5f, cy = H * 0.5f;
    const float tick = 0.032f * H, gap = 0.022f * H + tick * 0.5f, dot = 0.02f * H;
    const DirectX::XMVECTORF32 shadow{{{0.0f, 0.0f, 0.0f, 0.55f}}}, white{{{1.0f, 1.0f, 1.0f, 1.0f}}};
    for (int pass = 0; pass < 2; ++pass) {
        const RECT& ptr = pass == 0 ? kBowPtrSh : kBowPtr;
        const auto& col = pass == 0 ? shadow : white;
        for (int k = 0; k < 4; ++k) {
            const float a = k * 1.5707963f;
            const DirectX::XMFLOAT2 at{cx + std::sin(a) * gap, cy - std::cos(a) * gap};
            b.Draw(hud, at, &ptr, col, a, DirectX::XMFLOAT2{16.0f, 32.0f}, tick / 64.0f);
        }
        b.Draw(hud, DirectX::XMFLOAT2{cx, cy}, pass == 0 ? &kBowDotSh : &kBowDot, col, 0.0f, DirectX::XMFLOAT2{16.0f, 16.0f},
               dot / 32.0f);
    }
}

bool Load(ID3D11Device* device) {
    r.tried = true;
    if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\hud\\hud.dds", nullptr, &r.hud))) {
        spdlog::warn("hud: textures\\oot\\hud\\hud.dds not loaded; OoT HUD off");
        return false;
    }
    if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\items\\icons.dds", nullptr, &r.icons))) {
        spdlog::warn("hud: textures\\oot\\items\\icons.dds not loaded; no RT item icon");
    }
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeItemMenu.txt");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("icon ", 0) != 0) continue;
        const auto tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::istringstream in(line.substr(tab + 1));
        int x = 0, y = 0, w = 0, h = 0;
        if (in >> x >> y >> w >> h) r.iconRects[line.substr(5, tab - 5)] = RECT{x, y, x + w, y + h};
    }
    if (SUCCEEDED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\items\\weapon_icons.dds", nullptr, &r.weapons))) {
        std::ifstream wf("Data\\SKSE\\Plugins\\OoTBridgeWeaponIcons.txt");
        while (std::getline(wf, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto t1 = line.find('\t');
            if (t1 == std::string::npos) continue;
            int x = 0, y = 0, w = 0, h = 0;
            if (line.rfind("type\t", 0) == 0) {
                const auto t2 = line.find('\t', t1 + 1);
                if (t2 == std::string::npos) continue;
                std::istringstream in(line.substr(t2 + 1));
                if (in >> x >> y >> w >> h) r.weaponTypeRects[line.substr(t1 + 1, t2 - t1 - 1)] = RECT{x, y, x + w, y + h};
            } else {
                std::istringstream in(line.substr(t1 + 1));
                if (in >> x >> y >> w >> h) r.weaponRects[line.substr(0, t1)] = RECT{x, y, x + w, y + h};
            }
        }
    }
    spdlog::info("hud: art loaded, {} item icons, {} weapon icons ({} types)", r.iconRects.size(), r.weaponRects.size(),
                 r.weaponTypeRects.size());
    return true;
}

void Sprite(DirectX::SpriteBatch& b, ID3D11ShaderResourceView* tex, const RECT& src, float cx, float cy, float w, float h,
            DirectX::XMFLOAT3 tint = {1, 1, 1}, float alpha = 1.0f) {
    const RECT d{static_cast<LONG>(cx - w * 0.5f), static_cast<LONG>(cy - h * 0.5f), static_cast<LONG>(cx + w * 0.5f),
                 static_cast<LONG>(cy + h * 0.5f)};
    const DirectX::XMVECTORF32 c{{{tint.x * alpha, tint.y * alpha, tint.z * alpha, alpha}}};  // premultiplied
    b.Draw(tex, d, &src, c);
}

void Label(DirectX::SpriteBatch& b, const std::wstring& s, float cx, float cy, float px, DirectX::XMFLOAT4 col) {
    if (s.empty() || !ootdialogue::r.text) return;
    const auto& f = *ootdialogue::r.text;
    const float sc = px / ootdialogue::kTextPx;
    const float w = ootdialogue::Measure(f, s) * sc;
    ootdialogue::Text(b, f, s, cx - w * 0.5f, cy - f.GetLineSpacing() * sc * 0.5f, sc, col, 1.0f);
}

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    if (r.failed) return;
    if (!r.tried && !Load(device)) {
        r.failed = true;
        return;
    }
    ootdialogue::EnsureLoaded(device);  // the text font
    Snapshot s;
    {
        std::lock_guard lock(g_mutex);
        if (!g_snap.show) return;
        s = g_snap;
    }
    auto* hud = r.hud.Get();

    if (aimcam::ShowReticle()) DrawReticle(b, hud, W, H);

    // the magic meter, under the hearts
    if (s.magickaMax > 0.0f) {
        const int containers = std::max(1, g_hearts.containers.load());
        const float size = std::max(8.0f, g_settings.heartSize * H);
        const int rows = g_hearts.show.load() ? (containers + 9) / 10 : 0;
        const float mx = g_settings.heartsX * W, my = g_settings.heartsY * H + rows * size * 0.92f + 0.012f * H;
        const float mw = 0.20f * H * std::clamp(std::sqrt(s.magickaMax / 100.0f), 1.0f, 2.0f), mh = 0.022f * H;
        const float frac = std::clamp(s.magicka / s.magickaMax, 0.0f, 1.0f);
        const DirectX::XMVECTORF32 white{{{1, 1, 1, 1}}};
        b.Draw(hud, RECT{static_cast<LONG>(mx), static_cast<LONG>(my), static_cast<LONG>(mx + mw), static_cast<LONG>(my + mh)},
               &kMpBase, white);
        if (frac > 0.0f) {
            const RECT src{kMpFill.left, kMpFill.top, kMpFill.left + static_cast<LONG>(512 * frac), kMpFill.bottom};
            b.Draw(hud, RECT{static_cast<LONG>(mx), static_cast<LONG>(my), static_cast<LONG>(mx + mw * frac),
                             static_cast<LONG>(my + mh)}, &src, white);
        }
        b.Draw(hud, RECT{static_cast<LONG>(mx), static_cast<LONG>(my), static_cast<LONG>(mx + mw), static_cast<LONG>(my + mh)},
               &kMpFrame, white);
    }

    // rupees, bottom left
    {
        const float rs = 0.055f * H, rx = g_settings.heartsX * W, ry = 0.93f * H;
        Sprite(b, hud, kNumBase, rx + rs * 0.3f + rs * 1.6f, ry, rs * 3.2f, rs * 0.9f);
        Sprite(b, hud, kRupee, rx + rs * 0.5f, ry, rs, rs);
        wchar_t num[16];
        std::swprintf(num, 16, L"%d", std::max(0, s.gold));
        const std::wstring n(num);
        const float px = 0.034f * H;
        if (ootdialogue::r.text) {
            const auto& f = *ootdialogue::r.text;
            const float sc = px / ootdialogue::kTextPx;
            ootdialogue::Text(b, f, n, rx + rs * 1.05f, ry - f.GetLineSpacing() * sc * 0.5f, sc, {1, 1, 1, 1}, 1.0f);
        }
    }

    // the buttons, top right
    const float d = 0.105f * H;
    const DirectX::XMFLOAT3 green{0.45f, 0.9f, 0.45f}, blue{0.45f, 0.62f, 1.0f}, yellow{1.0f, 0.85f, 0.3f};
    struct Btn {
        float x, y;
        DirectX::XMFLOAT3 col;
    };
    const Btn bB{W - 0.37f * H, 0.10f * H, green}, bA{W - 0.25f * H, 0.14f * H, blue}, bR{W - 0.11f * H, 0.10f * H, yellow};
    for (const Btn* k : {&bB, &bA, &bR}) {
        Sprite(b, hud, kGlow, k->x, k->y, d * 1.05f, d * 1.05f, k->col, 0.35f);
        Sprite(b, hud, kBase, k->x, k->y, d, d);
        Sprite(b, hud, kRing, k->x, k->y, d, d, k->col);
    }
    {
        const RECT* wr = nullptr;
        if (r.weapons && !s.weaponModel.empty()) {
            if (auto it = r.weaponRects.find(s.weaponModel); it != r.weaponRects.end()) wr = &it->second;
            else if (auto jt = r.weaponTypeRects.find(s.weaponType); jt != r.weaponTypeRects.end()) wr = &jt->second;
        }
        if (wr) {
            Sprite(b, r.weapons.Get(), *wr, bB.x, bB.y, d * 0.82f, d * 0.82f);
        } else {
            Sprite(b, hud, s.child ? kSwordKid : kSwordAdult, bB.x, bB.y, d * 0.78f, d * 0.78f);  // no weapon: OoT's sword
        }
    }
    if (!s.action.empty()) Label(b, s.action, bA.x, bA.y, 0.024f * H, {1, 1, 1, 1});
    if (!s.rtIcon.empty() && r.icons) {
        const auto it = r.iconRects.find(s.rtIcon);
        if (it != r.iconRects.end()) {
            Sprite(b, r.icons.Get(), it->second, bR.x, bR.y, d * 0.78f, d * 0.78f, {1, 1, 1}, s.rtUsable ? 1.0f : 0.4f);
        }
        if (s.rtCount >= 0) {
            Label(b, std::to_wstring(s.rtCount), bR.x + d * 0.32f, bR.y + d * 0.3f, 0.022f * H,
                  s.rtCount == 0 ? DirectX::XMFLOAT4{1.0f, 0.45f, 0.4f, 1} : DirectX::XMFLOAT4{1, 1, 1, 1});
        }
    }
    const float ls = 0.03f * H;
    Sprite(b, hud, kLetterX, bB.x - d * 0.38f, bB.y + d * 0.38f, ls, ls, green);  // the sword button is X
    Sprite(b, hud, kLetterA, bA.x - d * 0.38f, bA.y + d * 0.38f, ls, ls, blue);
    Label(b, L"RT", bR.x - d * 0.4f, bR.y + d * 0.38f, 0.022f * H, {1.0f, 0.86f, 0.47f, 1});
}

void DrawCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    try {
        Draw(b, device, W, H);
    } catch (...) {
        r.failed = true;
        spdlog::error("hud: drawing threw; OoT HUD off for this session");
    }
}

}  // namespace oothud
