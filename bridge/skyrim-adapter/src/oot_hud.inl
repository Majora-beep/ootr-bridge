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
//   - on the left, under the magic meter, the remake's d-pad (user, 2026-11-28: the HUD should show "the ocarina being
//     dpad down", then "dpad left is for the ocarina", "the new ui should be on the left side of the screen"): left =
//     the ocarina (OoT plays it; the song lock sends its effect here), right =
//     Navi (the remake's own control guide, romfs UI/CtrlGuideSetTable: Navi on Right), down = the boots it puts on
//     (user, 2026-11-27: "when i hit down on the dpad" the boots; the reader's PlayerStatus.EquipBoot), lit while
//     they're on; up empty. (OoT's two item shortcut slots, GameData Enum #65 / #125, are not d-pad buttons.)
//   - while the reader keeps OoT's resources full (unlimited, host flag kUnlimited) the counts shown are still Link's
//     real ones (the reader's ledger: user, 2026-11-28, "unlimited refills should be on the oot side NOT the skyrim
//     side"); the bow's count is then Skyrim's arrows (the ones it really shoots; OoT's quiver is kept full)
// Art: textures\oot\hud\hud.dds (tools/make_oot_hud.py) and the item menu's icons (textures\oot\items\icons.dds,
// SKSE\Plugins\OoTBridgeItemMenu.txt, the other session's tools/make_item_menu.py).

namespace oothud {

// The Lens of Truth (another session's src/lens_truth.inl: OoT's d-pad up turns it on; it finds what the Lens shows).
// Until that file is in, stand-ins that keep the Lens off; with it, plugin.cpp declares these and it defines them.
#if !__has_include("lens_truth.inl")
namespace lenstruth {
struct Mark {
    RE::NiPoint3 head;
    int kind;
};
bool Active() { return false; }
float Blend() { return 0.0f; }
const std::vector<Mark>& Marks() {
    static const std::vector<Mark> none;
    return none;
}
}  // namespace lenstruth
#endif

struct Snapshot {
    bool show = false;
    float magicka = 0.0f, magickaMax = 0.0f;
    std::int32_t gold = 0;
    bool child = false;
    std::string rtIcon;      // icon name of the RT item ("" none)
    std::int32_t rtCount = -1;
    bool rtUsable = true;
    std::wstring action;     // A's verb ("Mine", "Talk"; "" nothing)
    std::wstring actionName; // ...and what it is done to ("Iron Ore Vein"; "" none)
    bool actionCrime = false;  // stealing / trespassing: the verb in red, as Skyrim's prompt
    std::string weaponModel; // X: the equipped Skyrim weapon's model (lower case, under meshes\), "" none
    std::string weaponType;  // ...and its type for the fallback icon ("sword", "mace", "warhammer"...)
    std::string bowModel;    // the Skyrim bow OoT's bow uses (itemtools::PickBow): its model, as weaponModel ("" none)
    std::wstring bowName;
    struct Pad {
        std::string icon;    // "" = empty
        std::int32_t count = -1;
        bool usable = true;
    };
    bool dpad = false;       // the d-pad is drawn (the reader's item block is live)
    Pad up, left, down;      // up the Lens of Truth, left the ocarina, down the boots; right is always Navi (the
                             // remake's own d-pad, 2026-11-29 redesign)
    bool bootsOn = false;
    float rupee = 0.0f;      // the rupee count's opacity: up when rupees are collected, then fading (0 = hidden)
    // the stamina wheel (user, 2026-11-29: "replace the skyrim stamina bar with a botw/totk/skyward sword style stamina
    // wheel"): Skyrim's stamina, beside Link on screen, while it isn't full
    float stamina = 0.0f, staminaMax = 0.0f;
    float wheelX = 0.0f, wheelY = 0.0f;  // the wheel's centre, shares of the screen
    float wheelAlpha = 0.0f;             // 0 hidden
    bool exhausted = false;              // ran dry: red until full again, as in BotW
    int wheelStyle = 0;                  // g_settings.staminaWheelStyle: 0 BotW, 1 Skyward Sword
    // the Lens of Truth's overlay (user, 2026-11-29, through the "Lens of Truth mechanics" session: "exactly how it is
    // in oot"): its fade, how long since it came on (the ripple), Link's chest on screen, the marks over the secret
    // vampires / werewolves it shows
    bool lensActive = false;
    float lensBlend = 0.0f, lensT = 99.0f, lensX = 0.5f, lensY = 0.5f;
    struct LensMark {
        float x, y, scale;
        int kind;
    };
    std::vector<LensMark> lensMarks;
};


bool IsBowValue(std::string_view value) {
    return value == "Bow" || value == "FireArrow" || value == "IceArrow" || value == "LightArrow";
}

// Skyrim arrows of the kind the bow would shoot (the equipped ammo), refreshed a few times a second
std::int32_t SkyrimArrows(RE::PlayerCharacter* player) {
    static std::int32_t cached = -1;
    if (!g_quarterTick && cached != -1) return cached;
    cached = -1;
    if (auto* ammo = player->GetCurrentAmmo()) {
        const auto counts = player->GetInventoryCounts();
        const auto it = counts.find(ammo);
        cached = it != counts.end() ? it->second : 0;
    }
    return cached;
}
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
        spdlog::info("hud: Skyrim's magicka meter {} ({}), stamina meter {}", movie->IsAvailable(kMeter) ? "found" : "NOT found",
                     kMeter, movie->IsAvailable("_root.HUDMovieBaseInstance.Stamina") ? "found" : "NOT found");
    }
    movie->SetVariable("_root.HUDMovieBaseInstance.Magica._visible", RE::GFxValue(!hide));
    // the stamina wheel's job; with it off the meter is left alone (another stamina mod may hide or restyle it)
    static bool staminaTouched = false;
    if (g_settings.staminaWheel || staminaTouched) {
        movie->SetVariable("_root.HUDMovieBaseInstance.Stamina._visible", RE::GFxValue(!hide || !g_settings.staminaWheel));
        staminaTouched = g_settings.staminaWheel;
    }
}

// The stamina wheel's state (main thread, every frame): Skyrim's stamina, where Link's head is on screen, the BotW
// rules - up while stamina is below full (or exhausted), red from running dry until full again, gone ~1 s after full.
void UpdateWheel(RE::PlayerCharacter* player, Snapshot& s) {
    static bool exhausted = false;
    static long long lastLowNs = 0;  // the last frame the stamina was below full (0 = not since loading)
    static float sx = -1.0f, sy = -1.0f;
    auto* av = player->AsActorValueOwner();
    s.stamina = av ? std::max(0.0f, av->GetActorValue(RE::ActorValue::kStamina)) : 0.0f;
    s.staminaMax = std::max(1.0f, player->GetActorValueMax(RE::ActorValue::kStamina));
    const bool full = s.stamina >= s.staminaMax - 0.5f;
    if (s.stamina <= 0.5f && !exhausted) {
        exhausted = true;
        spdlog::info("hud: stamina ran out (wheel red until full)");
    }
    if (full) exhausted = false;
    s.exhausted = exhausted;
    const long long now = NowNs();
    if (!full) lastLowNs = now;
    const float sinceLow = lastLowNs ? static_cast<float>(now - lastLowNs) / 1e9f : 1e9f;
    float alpha = full ? std::clamp(1.0f - (sinceLow - 0.8f) / 0.4f, 0.0f, 1.0f) : 1.0f;  // full again: 0.8 s, then fade
    // beside Link (the follow-mode player is Link): BotW's by his head, Skyward Sword's lower, by his waist (user,
    // 2026-11-30: "the skyward sword stamina bar is lower in relation to the player than the botw one"); that point on
    // screen, then DrawWheel's layout offsets
    s.wheelStyle = g_settings.staminaWheelStyle;
    auto* cam = alpha > 0.0f ? RE::Main::WorldRootCamera() : nullptr;
    if (cam) {
        RE::NiPoint3 head = player->GetPosition();
        head.z += std::clamp(player->GetHeight(), 60.0f, 200.0f) * (s.wheelStyle == 1 ? 0.5f : 0.85f);
        float x = 0, y = 0, z = 0;
        if (cam->WorldPtToScreenPt3(head, x, y, z, 1e-5f) && z > 0.0f) {
            y = 1.0f - y;  // the projection's y runs up
            if (sx < 0.0f) {
                sx = x;
                sy = y;
            }
            sx += (x - sx) * 0.35f;  // smoothed: the camera's sway doesn't shake it
            sy += (y - sy) * 0.35f;
        } else {
            alpha = 0.0f;  // behind the camera (first person, a cutscene)
        }
    } else if (alpha <= 0.0f) {
        sx = sy = -1.0f;
    }
    s.wheelX = sx;
    s.wheelY = sy;
    s.wheelAlpha = sx < 0.0f ? 0.0f : alpha;
}

void DrawLensCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H);  // below (render thread)

// The Lens of Truth's state for the overlay (main thread): its fade, when it came on, Link's chest and the marks on screen.
void UpdateLens(RE::PlayerCharacter* player, Snapshot& s) {
    static long long startNs = 0;
    static float lastBlend = 0.0f;
    s.lensActive = lenstruth::Active();
    s.lensBlend = std::clamp(lenstruth::Blend(), 0.0f, 1.0f);
    if (s.lensBlend > 0.0f && lastBlend <= 0.0f) {
        startNs = NowNs();
        spdlog::info("hud: Lens of Truth overlay up");
    }
    lastBlend = s.lensBlend;
    s.lensT = startNs ? static_cast<float>(NowNs() - startNs) / 1e9f : 99.0f;
    s.lensMarks.clear();
    if (s.lensBlend <= 0.0f) return;
    auto* cam = RE::Main::WorldRootCamera();
    if (!cam) return;
    RE::NiPoint3 chest = player->GetPosition();
    chest.z += std::clamp(player->GetHeight(), 60.0f, 200.0f) * 0.55f;
    float x = 0, y = 0, z = 0;
    if (cam->WorldPtToScreenPt3(chest, x, y, z, 1e-5f) && z > 0.0f) {
        s.lensX = x;
        s.lensY = 1.0f - y;  // the projection's y runs up
    }
    const RE::NiPoint3 from = player->GetPosition();
    for (const auto& m : lenstruth::Marks()) {
        if (s.lensMarks.size() >= 12) break;
        if (!cam->WorldPtToScreenPt3(m.head, x, y, z, 1e-5f) || z <= 0.0f) continue;  // behind the camera
        const float dist = std::max(1.0f, from.GetDistance(m.head));
        s.lensMarks.push_back({x, 1.0f - y, std::clamp(900.0f / dist, 0.45f, 1.3f), m.kind});
    }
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
        if (itemmenu::Unlimited() && IsBowValue(items.rtValue)) {  // OoT's quiver is kept full: Skyrim's arrows count
            s.rtCount = SkyrimArrows(player);
            s.rtUsable = s.rtUsable || s.rtCount != 0;
        }
    }
    // the remake's d-pad: left the ocarina, right Navi, down the boots
    if (items.valid) {
        s.dpad = true;
        auto cell = [&](const char* value) -> const ootbridge::ItemSlot* {
            for (std::uint32_t i = 0; i < std::min<std::uint32_t>(items.slotCount, ootbridge::kMaxItemSlots); ++i) {
                if (std::strcmp(items.slots[i].value, value) == 0 && items.slots[i].owned) return &items.slots[i];
            }
            return nullptr;
        };
        const int oc = itemmenu::Ocarina();  // the reader's IsGet.Item_Ocarina_* (an older reader: its grid cell)
        if (oc == 2) s.left.icon = "Item_Ocarina_Time";
        else if (oc == 1) s.left.icon = "Item_Ocarina_Fairy";
        else if (const auto* o = oc < 0 ? cell("Ocarina") : nullptr) s.left.icon = o->icon;
        // the pair d-pad down puts on; before the reader knows, whichever special boots Link owns
        const int eq = itemmenu::DpadBoot();
        const auto* boots = eq == 1 ? cell("HeavyBoot") : eq == 2 ? cell("HoverBoot") : nullptr;
        if (!boots && eq <= 0) boots = cell("HeavyBoot") ? cell("HeavyBoot") : cell("HoverBoot");
        if (boots) {
            s.down.icon = boots->icon;
            s.down.usable = boots->usable != 0;
        }
        s.bootsOn = items.bootsValid && items.boots != 0;
        // d-pad up: what the remake's head armor slot holds (2026-12-01, the mask system: the Lens of Truth or a mask,
        // chosen on the Equipment tab); an older reader: the Lens of Truth, as before
        const int head = itemmenu::DpadHead();
        if (head >= 2 && head < 2 + ootbridge::kMaskCount) {
            s.up.icon = std::string("Armor_Child_Mask_") + ootbridge::kMaskKinds[head - 2];
            s.up.usable = g_linkChild;
        } else if (const auto* lens = head == 0 ? nullptr : cell("GlassTruth")) {
            s.up.icon = lens->icon;
            s.up.usable = lens->usable != 0;
        }
        static std::string lastPad = "?";
        if (const std::string now = s.left.icon + " / " + s.down.icon; now != lastPad) {
            lastPad = now;
            spdlog::info("hud: d-pad left {}, right Navi, down {}", s.left.icon.empty() ? "(no ocarina)" : s.left.icon,
                         s.down.icon.empty() ? "(no boots)" : s.down.icon);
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
    // the bow (user, 2026-11-29: "it should function like how the sword icon does and show the skyrim bow you have
    // equipped"): the bow OoT's bow fires in Skyrim (item_tools.inl PickBow: the one last used, else the strongest),
    // looked up a few times a second
    {
        static std::string bowModel;
        static std::wstring bowName;
        static bool once = false;
        if (g_quarterTick || !once) {
            once = true;
            bowModel.clear();
            bowName.clear();
            if (auto* bw = itemtools::PickBow(player); bw && bw->GetModel()) {
                std::string m = bw->GetModel();
                std::transform(m.begin(), m.end(), m.begin(), [](unsigned char ch) { return ch == '/' ? '\\' : static_cast<char>(std::tolower(ch)); });
                if (m.rfind("meshes\\", 0) == 0) m = m.substr(7);
                bowModel = m;
                bowName = ootdialogue::Widen(bw->GetName());
            }
        }
        s.bowModel = bowModel;
        s.bowName = bowName;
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
            // Skyrim's own activate text ("Mine\nIron Ore Vein"), as its prompt showed; else ActionText's guess
            // ("A: Open - Wooden Door")
            std::string verb, name;
            RE::BSString text;
            if (auto* base = ref->GetBaseObject(); base && base->GetActivateText(ref, text) && text.c_str()) {
                std::string t = text.c_str();
                for (std::size_t lt; (lt = t.find('<')) != std::string::npos;) {  // markup (font colours)
                    const auto gt = t.find('>', lt);
                    t.erase(lt, gt == std::string::npos ? std::string::npos : gt - lt + 1);
                }
                const auto nl = t.find('\n');
                verb = t.substr(0, nl);
                if (nl != std::string::npos) name = t.substr(nl + 1);
            }
            if (verb.empty()) {
                const std::string t = ActionText(ref);
                const auto v0 = t.find(": "), dash = t.find(" - ");
                verb = t.substr(v0 == std::string::npos ? 0 : v0 + 2, dash == std::string::npos ? std::string::npos
                                                                                               : dash - (v0 + 2));
                if (dash != std::string::npos) name = t.substr(dash + 3);
            }
            s.action = ootdialogue::Widen(verb.c_str());
            s.actionName = ootdialogue::Widen(name.c_str());
            s.actionCrime = ref->IsCrimeToActivate();
        }
    }
    if (epona::Riding()) {  // on horseback A is Epona's: "Faster" / "Get off"
        s.action = epona::ActionWord();
        s.actionName.clear();
        s.actionCrime = false;
    }
    if (g_settings.staminaWheel) UpdateWheel(player, s);  // off: wheelAlpha stays 0, DrawWheel draws nothing
    UpdateLens(player, s);
    if (!g_drawUnder) g_drawUnder = &DrawLensCallback;  // the Lens overlay, under the hearts (hearts_hud.inl)
    {  // rupees (user, 2026-11-29: "rupee counter should not always be on the screen ... it should only appear when
       // collecting a rupee than it should fade away"): up when the gold goes up, held, then faded out
        menuui::LoadData();
        static std::int32_t lastGold = -1;
        static long long shownAt = 0;
        const long long nowNs = NowNs();
        if (lastGold >= 0 && s.gold > lastGold) {
            shownAt = nowNs;
            spdlog::info("hud: rupees +{} ({}), counter shown", s.gold - lastGold, s.gold);
        }
        lastGold = s.gold;
        const float hold = menuui::L("hud.rupee", 4, 2.0f), since = shownAt ? static_cast<float>(nowNs - shownAt) / 1e9f : 1e9f;
        s.rupee = std::clamp(1.0f - (since - hold) / 0.6f, 0.0f, 1.0f);  // held, then a 0.6 s fade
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

void DrawWheelSS(DirectX::SpriteBatch& b, const Snapshot& s, float W, float H);  // below

// The stamina wheel (BotW / TotK): a thick inner wheel for the first StaminaPerWheel, a thin outer ring
// for the rest (a full circle = PerOuterRing more, or all of it when there is more than that); the outer ring empties
// first. Green; red while exhausted (pulsing). Segments are one sprite turned round the centre.
void DrawWheel(DirectX::SpriteBatch& b, const Snapshot& s, float W, float H) {
    if (s.wheelAlpha <= 0.0f || s.staminaMax <= 0.0f) return;
    if (s.wheelStyle == 1) return DrawWheelSS(b, s, W, H);
    using menuui::L;
    auto* sheet = menuui::gpu.sheet.Get();
    const float d = L("hud.wheel", 0, 0.078f) * H;
    const float cx = s.wheelX * W + L("hud.wheel", 1, 0.085f) * H, cy = s.wheelY * H + L("hud.wheel", 2, -0.02f) * H;
    const int segs = std::max(8, static_cast<int>(L("hud.wheel", 3, 120.0f)));
    const float perIn = std::max(1.0f, L("hud.wheel", 4, 100.0f)), perOut = std::max(1.0f, L("hud.wheel", 5, 200.0f));
    const float canvas = d * 1.27f * 1.04f;  // the sprites' square spans the outer ring (tools/make_oot_menu.py WHEEL)
    const float a = s.wheelAlpha;
    const float inCap = std::min(s.staminaMax, perIn), outCap = std::max(0.0f, s.staminaMax - perIn);
    const float inFrac = std::clamp(s.stamina / inCap, 0.0f, 1.0f);
    const float outFrac = outCap > 0.0f ? std::clamp((s.stamina - inCap) / std::max(outCap, perOut), 0.0f, 1.0f) : 0.0f;
    const float outRing = outCap > 0.0f ? std::min(1.0f, outCap / perOut) : 0.0f;  // how much of a circle it spans
    float pulse = 1.0f;
    if (s.exhausted) pulse = 0.75f + 0.25f * std::sin(static_cast<float>(NowNs() % 1000000000LL) / 1e9f * 6.2831853f);
    const DirectX::XMFLOAT3 col = s.exhausted ? DirectX::XMFLOAT3{0.9f * pulse, 0.2f * pulse, 0.14f * pulse}
                                              : DirectX::XMFLOAT3{0.36f, 0.86f, 0.32f};
    auto fillRing = [&](const char* key, float frac) {
        const RECT* r = menuui::S(key);
        if (!r || frac <= 0.0f) return;
        const float w = static_cast<float>(r->right - r->left), h = static_cast<float>(r->bottom - r->top);
        const float scale = canvas / w;
        const float n = segs * frac;
        for (int i = 0; i < static_cast<int>(std::ceil(n)); ++i) {
            const float part = std::min(1.0f, n - i);  // the last segment fades with the remainder
            b.Draw(sheet, DirectX::XMFLOAT2{cx, cy}, r, menuui::Col(col.x, col.y, col.z, a * part),
                   6.2831853f * (i + 0.5f) / segs, DirectX::XMFLOAT2{w * 0.5f, h * 0.5f}, scale);
        }
    };
    menuui::Spr(b, "wheel bg inner", cx, cy, canvas, canvas, menuui::Col(1, 1, 1, a));
    if (outRing > 0.0f) {
        if (outRing >= 0.999f) {
            menuui::Spr(b, "wheel bg outer", cx, cy, canvas, canvas, menuui::Col(1, 1, 1, a));
        } else if (const RECT* r = menuui::S("wheel seg outer")) {  // a partial ring: its backing as far as it goes
            const float w = static_cast<float>(r->right - r->left), h = static_cast<float>(r->bottom - r->top);
            for (int i = 0; i < static_cast<int>(segs * outRing); ++i) {
                b.Draw(sheet, DirectX::XMFLOAT2{cx, cy}, r, menuui::Col(0, 0, 0, 0.45f * a), 6.2831853f * (i + 0.5f) / segs,
                       DirectX::XMFLOAT2{w * 0.5f, h * 0.5f}, canvas / w);
            }
        }
    }
    fillRing("wheel seg inner", inFrac);
    fillRing("wheel seg outer", outFrac);  // already a share of a full circle
}

// The Skyward Sword stamina gauge (user, 2026-11-30, from their reference shots): one lime-slice disc in a gold rim for
// all of Skyrim's stamina (Skyward Sword has a single gauge), by Link's waist, on his right as far out as BotW's. It drains right to left - the used-up
// part grows clockwise from 12 o'clock, so what is left when low is the slice just left of the top ("the low segments
// should be on the left side"). Lime; flashing red under a quarter (the user wanted that, though Skyward Sword's own
// doesn't); red, pulsing, while exhausted. The face is drawn whole and dark wedges (one sprite turned round the centre)
// cover the used-up part, so the slices keep their shape (tools/make_oot_menu.py sswheel_sprites).
void DrawWheelSS(DirectX::SpriteBatch& b, const Snapshot& s, float W, float H) {
    using menuui::L;
    auto* sheet = menuui::gpu.sheet.Get();
    const RECT* empty = menuui::S("sswheel empty");
    if (!empty) return;
    const float d = L("hud.sswheel", 0, 0.06f) * H;  // the disc's diameter
    const float cx = s.wheelX * W + L("hud.sswheel", 1, 0.15f) * H, cy = s.wheelY * H + L("hud.sswheel", 2, 0.0f) * H;
    const int segs = std::max(8, static_cast<int>(L("hud.sswheel", 3, 120.0f)));
    const float canvas = d * 1.46f;  // the sprites' square spans the rim and the tab (SSWHEEL_RMAX disc radii)
    const float a = s.wheelAlpha;
    const float frac = std::clamp(s.stamina / s.staminaMax, 0.0f, 1.0f);
    const float t = static_cast<float>(NowNs() % 1000000000LL) / 1e9f;  // one cycle a second
    const DirectX::XMFLOAT3 lime{0.6f, 0.92f, 0.2f}, red{0.95f, 0.22f, 0.14f};
    DirectX::XMFLOAT3 col = lime;
    if (s.exhausted) {
        const float p = 0.8f + 0.2f * std::sin(t * 6.2831853f);
        col = {red.x * p, red.y * p, red.z * p};
    } else if (frac < 0.25f) {  // nearly empty: flashing between lime and red, faster as it runs out
        const float k = 0.5f + 0.5f * std::sin(t * 6.2831853f * (frac < 0.12f ? 3.0f : 2.0f));
        col = {lime.x + (red.x - lime.x) * k, lime.y + (red.y - lime.y) * k, lime.z + (red.z - lime.z) * k};
    }
    menuui::Spr(b, "sswheel face", cx, cy, canvas, canvas, menuui::Col(col.x, col.y, col.z, a));
    const float w = static_cast<float>(empty->right - empty->left), h = static_cast<float>(empty->bottom - empty->top);
    const float used = segs * (1.0f - frac);
    for (int i = 0; i < static_cast<int>(std::ceil(used)); ++i) {
        const float part = std::min(1.0f, used - i);  // the boundary wedge covers by the remainder
        b.Draw(sheet, DirectX::XMFLOAT2{cx, cy}, empty, menuui::Col(1, 1, 1, a * part), 6.2831853f * (i + 0.5f) / segs,
               DirectX::XMFLOAT2{w * 0.5f, h * 0.5f}, canvas / w);
    }
    menuui::Spr(b, "sswheel frame", cx, cy, canvas, canvas, menuui::Col(1, 1, 1, a));
}

// The Lens of Truth's screen overlay, drawn under the hearts and the compass (hearts_hud.inl g_drawUnder). The remake's
// Lens is a 3D effect on Link (Effect/Ref_Player_GlassOfTruth: an ink ripple out of him and a screen aura); here, from
// its UI art: the vignette (Vignetting_00) in the Lens's violet, a faint tint, the wispy Truth ring bursting out of Link
// as it comes on and turning slowly round the screen while it is on, and the Sheikah eye (MessageWindowTruthMark) over
// what the Lens shows (red: a vampire, amber: a werewolf). All faded by the Lens's own fade (lenstruth::Blend).
void DrawLens(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    Snapshot s;
    {
        std::lock_guard lock(g_mutex);
        if (!g_snap.show || g_snap.lensBlend <= 0.0f) return;
        s.lensBlend = g_snap.lensBlend;
        s.lensT = g_snap.lensT;
        s.lensX = g_snap.lensX;
        s.lensY = g_snap.lensY;
        s.lensMarks = g_snap.lensMarks;
    }
    if (!menuui::EnsureArt(device)) return;
    auto* sheet = menuui::gpu.sheet.Get();
    const float a = s.lensBlend;
    const float t = static_cast<float>(NowNs() % 60000000000LL) / 1e9f;
    menuui::Put(b, sheet, menuui::S("white"), 0, 0, W, H, menuui::Col(0.16f, 0.06f, 0.28f, 0.16f * a));
    menuui::Put(b, sheet, menuui::S("lens vignette"), 0, 0, W, H, menuui::Col(0.24f, 0.08f, 0.42f, 0.9f * a));
    if (const RECT* ring = menuui::S("lens ring")) {
        const float rw = static_cast<float>(ring->right - ring->left), rh = static_cast<float>(ring->bottom - ring->top);
        const DirectX::XMFLOAT2 org{rw * 0.5f, rh * 0.5f};
        // the burst out of Link as the Lens comes on: two rings, the second a little behind
        for (int k = 0; k < 2; ++k) {
            const float u = (s.lensT - k * 0.15f) / 0.9f;
            if (u <= 0.0f || u >= 1.0f) continue;
            const float size = (0.12f + std::pow(u, 0.6f) * 2.2f) * std::max(W, H);
            const float ra = std::pow(1.0f - u, 1.5f) * a;
            b.Draw(sheet, DirectX::XMFLOAT2{s.lensX * W, s.lensY * H}, ring, menuui::Col(0.82f, 0.62f, 1.0f, ra),
                   u * 1.2f + k, org, size / rw);
        }
        // while on: the ring turning slowly, large and faint, round the screen's middle
        const float big = std::max(W, H) * 1.15f;
        b.Draw(sheet, DirectX::XMFLOAT2{W * 0.5f, H * 0.5f}, ring, menuui::Col(0.7f, 0.5f, 1.0f, 0.13f * a), t * 0.12f, org,
               big / rw);
    }
    for (const auto& m : s.lensMarks) {
        const float size = 0.06f * H * m.scale, bob = std::sin(t * 3.0f) * 0.006f * H;
        const DirectX::XMFLOAT3 col = m.kind == 2 ? DirectX::XMFLOAT3{1.0f, 0.74f, 0.3f} : DirectX::XMFLOAT3{1.0f, 0.36f, 0.36f};
        menuui::Spr(b, "lens mark", m.x * W, m.y * H - size * 0.6f + bob, size * 1.085f, size, menuui::Col(col.x, col.y, col.z, a));
    }
}

// The remake's vignette (Vignetting_00), black, while Z-targeting (lock_camera.inl); under the Lens and the HUD.
void DrawLockVignette(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    if (H > 0.0f) lockcam::g_aspect = W / H;
    const float a = lockcam::g_vignette.load();
    if (a <= 0.003f || !menuui::EnsureArt(device)) return;
    menuui::Put(b, menuui::gpu.sheet.Get(), menuui::S("lens vignette"), 0, 0, W, H, menuui::Col(0.0f, 0.0f, 0.0f, a));
}

void DrawLensCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    try {
        DrawLockVignette(b, device, W, H);
        DrawLens(b, device, W, H);
    } catch (...) {
        spdlog::error("hud: the Lens overlay threw; off for this session");
        g_drawUnder = nullptr;
    }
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

    if (aimcam::ShowReticle() || itemtools::MountedAiming()) DrawReticle(b, hud, W, H);  // + the bow on horseback
    epona::DrawCarrots(b, device, W, H);  // Epona's carrots, top centre, while riding
    // 2026-11-29, user: "completely redesign the UI you made to resemble the oot remake even more" (with a screenshot of
    // the remake's HUD): the remake's own pieces and places, from src/menu_ui.inl's art (tools/make_oot_menu.py).
    if (!menuui::EnsureArt(device)) return;
    using menuui::L;
    auto* sheet = menuui::gpu.sheet.Get();
    const DirectX::XMVECTORF32 white{{{1, 1, 1, 1}}};
    DrawWheel(b, s, W, H);
    const DirectX::XMFLOAT3 kWhite{1, 1, 1}, kGreen{0.5f, 0.95f, 0.38f}, kRed{1.0f, 0.5f, 0.42f};

    // where hearts_hud.inl puts the hearts (INI HeartSize / HeartsX / HeartsY): the magic and the d-pad hang off them
    const int containers = std::max(1, g_hearts.containers.load());
    const float size = std::max(8.0f, g_settings.heartSize * H);
    const int rows = g_hearts.show.load() ? (containers + 9) / 10 : 1;
    const float hx0 = g_settings.heartsX * W + size * 0.5f;  // the first heart's centre
    const float lastRow = g_settings.heartsY * H + size * 0.5f + (rows - 1) * size * hearts::kHeartRowStep;

    // the magic meter: the remake's segmented green bar under the hearts, longer with more magicka (OoT's double magic)
    const float magicY = lastRow + L("hud.magic", 1) * H;
    if (s.magickaMax > 0.0f) {
        const float mh = L("hud.magic", 2) * H, mx = hx0 - size * 0.33f;
        // as long as Skyrim's max magicka (user, 2026-11-29: "increase or decrease in size depending on the amount of
        // magicka ... like the hearts do for health"): 100 = half a row of hearts (OoT's magic), 200 = a row (double
        // magic), on up to 400 (two rows' length); never shorter than a quarter of 100
        const float unit = L("hud.magic", 3) * H;  // 100 magicka
        menuui::MagicBar(b, mx, magicY, unit * menuui::MagicLength(s.magickaMax), mh, s.magicka / s.magickaMax, unit);
        if (s.lensActive) {  // the remake's magic meter glows while the Lens drains it (PaMpGauge_00 IsGlassTruth)
            const float pulse = 0.55f + 0.35f * std::sin(static_cast<float>(NowNs() % 1200000000LL) / 1.2e9f * 6.2831853f);
            const float w = unit * menuui::MagicLength(s.magickaMax);
            menuui::Put(b, sheet, menuui::S("mp glow"), mx - mh * 0.9f, magicY - mh * 1.4f, w + mh * 1.8f, mh * 2.8f,
                        menuui::Col(0.78f, 0.55f, 1.0f, pulse * s.lensBlend));
        }
    }

    // the d-pad, under the magic, as the remake's HUD has it (PaGuideCross_00; user, 2026-11-29: "why not just copy the
    // one from oot like you did for the menus?"): up the Lens of Truth and down the boots chosen in the menu's Equipment
    // tab in the remake's shield slots (down's flipped; a warm glow while the Lens / the boots are on), left the
    // ocarina, right Navi, the remake's d-pad glyph (its External font's U+E049) between
    if (s.dpad) {
        const float cx = hx0 + (L("hud.dpad", 0) - L("hud.hearts", 0)) * H, cy = magicY + L("hud.dpad", 1) * H;
        const float arm = L("hud.dpad", 2) * H, side = L("hud.dpad", 3) * H;
        const float eh = L("hud.dpad.size", 0) * H, is = L("hud.dpad.size", 1) * H, cs = L("hud.dpad.size", 2) * H;
        const float ew = eh * menuui::Aspect(menuui::S("hud equip"));
        auto slot = [&](const Snapshot::Pad& pad, float y, bool flip, bool lit) {
            if (lit) menuui::Spr(b, "hud equip glow", cx, y, ew * 1.2f, eh * 1.2f, white, flip);
            menuui::Spr(b, "hud equip", cx, y, ew, eh, pad.icon.empty() ? menuui::Col(1, 1, 1, 0.55f) : white, flip);
            if (!pad.icon.empty()) {
                menuui::Icon(b, pad.icon, cx, y + (flip ? 0.04f : -0.04f) * eh, ew * 0.84f,
                             pad.usable ? white : menuui::Col(0.45f, 0.45f, 0.45f, 0.6f));
            }
        };
        slot(s.up, cy - arm, false, s.lensActive || masks::Worn() >= 0);  // lit while the Lens or a mask is on
        slot(s.down, cy + arm, true, s.bootsOn);
        if (!s.left.icon.empty()) menuui::Icon(b, s.left.icon, cx - side, cy, is);
        menuui::Spr(b, "navi", cx + side, cy, is, is, menuui::Col(1, 1, 1, 0.65f));
        menuui::Spr(b, "dpad", cx, cy, cs * 1.25f, cs * 1.25f);
    }

    // top right, the remake's item box: RT's item with its count (green while OoT's stock is kept full), and our X box
    // for the sword (user, 2026-11-26: "sword is the X button no B"), each with its button under it
    auto box = [&](const char* key, float& bx, float& by, float& bs) {
        bs = L(key, 2) * H;
        bx = W - L(key, 0) * H;
        by = L(key, 1) * H;
        menuui::Spr(b, "hud item", bx, by, bs, bs);
    };
    auto tag = [&](const char* glyph, float bx, float by, float bs) {
        const RECT* g = menuui::S(glyph);
        const float th = L("hud.tag", 0) * H;
        menuui::PutC(b, sheet, g, bx, by + L("hud.tag", 1) * H * (bs / (0.148f * H)), th * menuui::Aspect(g), th);
    };
    float bx = 0, by = 0, bs = 0;
    box("hud.r.rt", bx, by, bs);
    if (!s.rtIcon.empty()) {
        menuui::Icon(b, menuui::BowSwap(s.rtIcon), bx, by, bs * 0.66f, s.rtUsable ? white : menuui::Col(0.5f, 0.5f, 0.5f, 0.55f));
        if (s.rtCount >= 0) {
            menuui::Digits(b, std::to_string(s.rtCount), bx + bs * 0.36f, by + bs * 0.36f, L("hud.count", 0) * H,
                           s.rtCount == 0 ? kRed : itemmenu::Unlimited() ? kGreen : kWhite);
        }
    }
    tag("btn RT", bx, by, bs);
    {  // over the box, as the remake's HUD: RB (the quick select, src/item_menu.inl) between its page dots
        const RECT* g = menuui::S("btn RB");
        const float th = L("hud.rb", 0) * H, dot = L("hud.rb", 2) * H;
        const float ty = by - bs * 0.5f * 0.77f - L("hud.rb", 1) * H - th * 0.5f, tw = th * menuui::Aspect(g);
        menuui::PutC(b, sheet, g, bx, ty, tw, th);
        constexpr float kDots[4] = {-2.8f, -1.2f, 1.2f, 2.8f};  // two dots each side, the leftmost lit (item pages)
        for (int k = 0; k < 4; ++k) {
            const float off = (kDots[k] < 0 ? -tw * 0.5f : tw * 0.5f) + kDots[k] * dot;
            menuui::Spr(b, k == 0 ? "page on" : "page off", bx + off, ty, dot, dot);
        }
    }
    box("hud.r.x", bx, by, bs);
    {
        const RECT* wr = nullptr;
        if (r.weapons && !s.weaponModel.empty()) {
            if (auto it = r.weaponRects.find(s.weaponModel); it != r.weaponRects.end()) wr = &it->second;
            else if (auto jt = r.weaponTypeRects.find(s.weaponType); jt != r.weaponTypeRects.end()) wr = &jt->second;
        }
        if (wr) menuui::PutC(b, r.weapons.Get(), wr, bx, by, bs * 0.7f, bs * 0.7f);
        else menuui::Icon(b, s.child ? "Weapon_Sword_Kokiri" : "Weapon_Sword_Master", bx, by, bs * 0.7f);  // no weapon
    }
    tag("btn X", bx, by, bs);

    // A: what the action button does in Skyrim and to what ("Mine  Iron Ore Vein  (A)"), bottom centre on the remake's
    // fading bar; Skyrim's own prompt is kept empty meanwhile (plugin.cpp UpdatePrompt)
    if (!s.action.empty()) {
        const float ay = L("hud.action", 0) * H, ah = L("hud.action", 1) * H, px = L("hud.action", 2) * H;
        const RECT* bar = menuui::S("action bar");
        const float gap = px * 0.45f, gw = px * 1.15f;
        const float vw = menuui::TextW(s.action, px), nw = s.actionName.empty() ? 0.0f : menuui::TextW(s.actionName, px);
        const float total = vw + (nw > 0.0f ? gap + nw : 0.0f) + gap + gw;
        menuui::PutC(b, sheet, bar, W * 0.5f, ay, std::max(ah * menuui::Aspect(bar), total + ah * 4.0f), ah);
        float x = W * 0.5f - total * 0.5f;
        menuui::Text(b, s.action, x, ay, px, -1, s.actionCrime ? DirectX::XMFLOAT4{1.0f, 0.42f, 0.36f, 1} : DirectX::XMFLOAT4{1, 1, 1, 1});
        x += vw + gap;
        if (nw > 0.0f) {
            menuui::Text(b, s.actionName, x, ay, px, -1, {0.86f, 0.82f, 0.74f, 1});
            x += nw + gap;
        }
        menuui::Spr(b, "btn A", x + gw * 0.5f, ay, gw, gw);
    }

    // rupees, bottom left, only after collecting some, fading away (the item menu always shows them)
    if (s.rupee > 0.0f) {
        const float a = s.rupee;
        const float rx = L("hud.rupee", 0) * H, ry = L("hud.rupee", 1) * H, rs = L("hud.rupee", 2) * H, dh = L("hud.rupee", 3) * H;
        const std::string n = menuui::Grouped(s.gold);
        const float nw = menuui::DigitsWidth(n, dh);
        menuui::Put(b, sheet, menuui::S("num base"), rx - rs * 0.35f, ry - rs * 0.45f, rs * 1.3f + nw + rs * 0.8f, rs * 0.9f,
                    menuui::Col(1, 1, 1, a));
        menuui::Spr(b, "rupee", rx, ry, rs, rs, menuui::Col(1, 1, 1, a));
        menuui::Digits(b, n, rx + rs * 0.62f + nw, ry + dh * 0.5f, dh, {1, 1, 1}, a);
    }
}

// The Skyrim bow's icon (the item menu's bow cell, the RT box): its model's icon, else the bow type's. Render thread.
bool BowIcon(ID3D11ShaderResourceView*& tex, RECT& rect, std::wstring& name) {
    if (!r.weapons) return false;
    std::string model;
    {
        std::lock_guard lock(g_mutex);
        model = g_snap.bowModel;
        name = g_snap.bowName;
    }
    if (model.empty()) return false;
    if (auto it = r.weaponRects.find(model); it != r.weaponRects.end()) rect = it->second;
    else if (auto jt = r.weaponTypeRects.find("bow"); jt != r.weaponTypeRects.end()) rect = jt->second;
    else return false;
    tex = r.weapons.Get();
    return true;
}

// For the item menu's header (src/menu_ui.inl): the magic and gold this HUD last read.
void MenuStats(float& magicka, float& magickaMax, int& gold) {
    std::lock_guard lock(g_mutex);
    magicka = g_snap.magicka;
    magickaMax = g_snap.magickaMax;
    gold = g_snap.gold;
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
