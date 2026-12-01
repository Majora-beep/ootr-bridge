// ---- The item menu's Settings tab (user, 2026-11-29: "i dont want oot bridge settings to be bound to a controller
// input, you can add a new menu tab to the custom menu we added with the back button") ------------------------------
// The fifth tab of the Back menu (Equipment | Items | Shouts | Powers | Settings; LB / RB flip to it). Replaces the
// SKSE Menu Framework page of the same day, which opened on SMF's own LB double press.
// Included by plugin.cpp inside its anonymous namespace after every feature file (it points at their settings);
// item_menu.inl forward-declares Tick / Draw and calls them for kTabSettings.
//
// The list: the bridge settings read while playing (a change applies at once). D-pad / stick up and down picks one;
// left / right sets it (off / on, a step down / up, the choice before / after), A flips it; each change is written to
// its key in Data\SKSE\Plugins\OoTBridgeSkyrim.ini (WritePrivateProfileStringA: that line only, comments stay), so it
// is kept. The info panel shows what the setting does. Settings read only at data load stay INI-only.
// Left out on purpose: ItemMenu (switching the menu off from inside it would lose this tab).
// MenuPause: changing Skyrim's time mode while this menu holds the time would leave it frozen / slowed (UpdateMenuTime
// undoes by mode), so the choice is shown at once but item_menu.inl applies it after the menu closes (g_menuPauseUi).

namespace settingstab {

enum class Kind { Bool, Float, Pause, Choice };  // Choice: an int picked from names (fmt: "A|B|C")

struct Item {
    const char* group;    // heading it sits under
    const char* section;  // INI section of the key
    const char* key;
    const char* label;
    const char* help;
    Kind kind;
    void* ptr;
    float lo = 0.0f, hi = 1.0f, step = 0.1f;
    const char* fmt = "{:.2f}";  // Float: the value's format; Choice: the choices' names, '|' between
};

const std::vector<Item>& Items() {
    static const std::vector<Item> items = {
        {"Follow and camera", "Follow", "FollowOnLaunch", "Follow mode at launch", "Follow mode starts by itself after the first save loads, once OoT's Link is there. Off: press the hotkey (F7) yourself.",
         Kind::Bool, &g_settings.followOnLaunch},
        {"Follow and camera", "Follow", "Camera", "Camera follows OoT's", "Skyrim's third-person camera turns with OoT's camera.",
         Kind::Bool, &g_settings.camera},
        {"Follow and camera", "Follow", "CameraSmoothing", "Camera smoothing", "0 snaps Skyrim's camera to OoT's; higher is softer.",
         Kind::Float, &g_settings.cameraSmoothing, 0.0f, 1.0f, 0.02f},
        {"Follow and camera", "Follow", "RunSpeed", "Link's run speed", "OoT metres per second that count as a full stick forward in Skyrim.",
         Kind::Float, &g_settings.runSpeed, 0.5f, 12.0f, 0.1f, "{:.1f} m/s"},
        {"Follow and camera", "Follow", "SprintBoost", "Sprint speed", "How much faster than OoT's run the B-sprint goes.",
         Kind::Float, &g_settings.sprintBoost, 1.0f, 3.0f, 0.05f, "x{:.2f}"},
        {"Follow and camera", "Follow", "HitboxMatchLink", "Hitbox the size of Link", "While following, the player's collision and hit shapes are as tall as child or adult Link.",
         Kind::Bool, &g_settings.hitboxMatchLink},

        {"Link and HUD", "Model", "ClothPhysics", "Cloth physics", "Spring physics on Link's cap, tunic and the other cloth bones.",
         Kind::Bool, &g_settings.cloth},
        {"Link and HUD", "Gear", "ShowGear", "Skyrim weapons on Link", "Skyrim's weapons and shields drawn on Link's model.",
         Kind::Bool, &g_settings.showGear},
        {"Link and HUD", "Combat", "OoTHud", "OoT HUD", "The remake's HUD while following: buttons, magic, rupees, d-pad.",
         Kind::Bool, &g_settings.ootHud},
        {"Link and HUD", "Combat", "StaminaWheel", "Stamina wheel", "A Zelda stamina wheel by Link instead of Skyrim's stamina bar (its look: the next setting). Off for another stamina mod.",
         Kind::Bool, &g_settings.staminaWheel},
        {"Link and HUD", "Combat", "StaminaWheelStyle", "Stamina wheel style", "Breath of the Wild: a green ring beside Link's head. Skyward Sword: a lime-slice gauge in a gold rim by his waist, flashing red when nearly empty.",
         Kind::Choice, &g_settings.staminaWheelStyle, 0.0f, 1.0f, 1.0f, "Breath of the Wild|Skyward Sword"},
        {"Link and HUD", "Combat", "FloatingHealthBars", "Floating health bars", "Small health bars over hurt enemies' heads, as in Breath of the Wild (bosses get the boss bar instead). Skyrim's enemy bar stays hidden while this or the boss bar is on.",
         Kind::Bool, &enemybars::g_cfg.floating},
        {"Link and HUD", "Combat", "BossHealthBar", "Boss health bar", "Bosses and dragons get a large gold-trimmed health bar at the bottom of the screen for the whole fight, and no floating bar.",
         Kind::Bool, &enemybars::g_cfg.boss},
        {"Link and HUD", "Hearts", "ShowHearts", "Hearts", "Hearts instead of Skyrim's health bar while following.",
         Kind::Bool, &g_settings.showHearts},
        {"Link and HUD", "Hearts", "HeartSize", "Heart size", "Heart height, as a share of the screen.",
         Kind::Float, &g_settings.heartSize, 0.02f, 0.08f, 0.002f, "{:.3f}"},
        {"Link and HUD", "Combat", "OoTCompass", "OoT compass", "Skyrim's compass bar restyled like the remake.",
         Kind::Bool, &g_settings.ootCompass},
        {"Link and HUD", "Combat", "OoTDialogue", "OoT dialogue window", "NPCs' lines in the remake's dialogue box.",
         Kind::Bool, &g_settings.ootDialogue},
        {"Link and HUD", "Combat", "LinkVoices", "Link's voice", "Link's shouts on swings, jumps and hits.",
         Kind::Bool, &g_settings.linkVoices},
        {"Link and HUD", "Combat", "VoiceVolume", "Voice volume", "How loud Link's voice is.",
         Kind::Float, &g_settings.voiceVolume, 0.0f, 2.0f, 0.1f, "{:.1f}"},

        {"Combat", "Combat", "SwingAttacks", "OoT's swings hit", "OoT's sword swings deal Skyrim damage when their hitbox goes live.",
         Kind::Bool, &g_settings.swingAttacks},
        {"Combat", "Combat", "HitEffects", "Hit effects", "The remake's sparks where the blade lands, the big flare on a killing blow, a white-blue flash when the hit is blocked.",
         Kind::Bool, &g_settings.hitEffects},
        {"Combat", "Combat", "HitSounds", "OoT hit sounds", "The remake's sounds when the sword hits, kills, is blocked or strikes a wall.",
         Kind::Bool, &g_settings.hitSounds},
        {"Combat", "Combat", "ReplaceImpactSounds", "Replace Skyrim's impact sounds", "Skyrim's own impact sounds are muted on Link's sword hits, so only OoT's hit sounds play (needs OoT hit sounds on).",
         Kind::Bool, &g_settings.replaceImpactSounds},
        {"Combat", "Combat", "WallSparks", "Sparks on walls", "The blade striking a wall throws sparks and smoke, with the stone clink.",
         Kind::Bool, &g_settings.wallSparks},
        {"Combat", "LockOn", "LockOn", "Z-targeting", "Lock on to Skyrim enemies with OoT's Z-target.",
         Kind::Bool, &g_settings.lockOn},
        {"Combat", "LockOn", "TalkFocus", "Talk focus", "Z with no enemy around focuses someone to talk to: the lock-on camera, Navi in green, no shield and no arrows.",
         Kind::Bool, &g_settings.talkFocus},
        {"Combat", "LockOn", "LockNPCs", "Z-target anyone", "Neutral NPCs can be targeted too, not only enemies.",
         Kind::Bool, &g_settings.lockNPCs},
        {"Combat", "LockOn", "LockArrows", "Lock-on arrows", "The remake's arrows over the target.",
         Kind::Bool, &g_settings.lockArrows},
        {"Combat", "LockOn", "LockCamera", "Z-target camera", "The remake's lock-on camera: Link and the target framed from beside him, reframing as the fight moves.",
         Kind::Bool, &lockcam::g_cfg.camera},
        {"Combat", "LockOn", "LockDOF", "Z-target depth of field", "What is behind the target blurs while locked on.",
         Kind::Bool, &lockcam::g_cfg.dof},
        {"Combat", "LockOn", "LockDOFStrength", "Depth of field strength", "How strong the blur behind the target is.",
         Kind::Float, &lockcam::g_cfg.dofStrength, 0.0f, 1.0f, 0.05f, "{:.2f}"},
        {"Combat", "LockOn", "LockVignette", "Z-target vignette", "The remake's dark screen edges while locked on (0 = none).",
         Kind::Float, &lockcam::g_cfg.vignette, 0.0f, 1.0f, 0.05f, "{:.2f}"},
        {"Combat", "Shield", "Deflect", "Shield deflect", "A timed block staggers the attacker, as OoT's shield does.",
         Kind::Bool, &deflect::g_cfg.on},
        {"Combat", "Shield", "DeflectReflect", "Deflect sends arrows back", "Arrows met by a timed block fly back at whoever shot them.",
         Kind::Bool, &deflect::g_cfg.reflect},
        {"Combat", "GreatSpin", "GreatSpin", "Great Spin perk", "The charged spin's bigger reach and magic damage.",
         Kind::Bool, &greatspin::g_cfg.on},
        {"Combat", "DoubleDefense", "DoubleDefense", "Double Defense perk", "Half damage taken, gold-rimmed hearts.",
         Kind::Bool, &doubledefense::g_cfg.on},
        {"Combat", "HitReacts", "DamageFlash", "Red flash when hurt", "Link pulses red for a moment after he takes damage, as in OoT.",
         Kind::Bool, &damageflash::g_cfg.on},

        {"Navi", "LockOn", "ShowNavi", "Navi", "Navi flies with Link and marks the target.",
         Kind::Bool, &g_settings.showNavi},
        {"Navi", "LockOn", "NaviLight", "Navi's light", "She lights up what is around her.",
         Kind::Bool, &g_settings.naviLight},
        {"Navi", "Navi", "NaviHints", "Hints", "Navi's quest and place hints on D-pad right.",
         Kind::Bool, &g_settings.naviHints},
        {"Navi", "Navi", "NaviComments", "Little comments", "Her remarks in the speech balloon.",
         Kind::Bool, &g_settings.naviComments},
        {"Navi", "Navi", "NaviAlerts", "Alerts", "She calls out when Link walks into danger.",
         Kind::Bool, &g_settings.naviAlerts},
        {"Navi", "Navi", "NaviVoice", "\"Hey!\" and \"Listen!\"", "Her voice when she has something to say.",
         Kind::Bool, &g_settings.naviVoice},
        {"Navi", "Navi", "NaviTextSpeed", "Text speed", "Letters a second in her balloon.",
         Kind::Float, &g_settings.naviTextSpeed, 5.0f, 200.0f, 5.0f, "{:.0f}"},

        {"Items and tools", "ItemMenu", "MenuPause", "World in this menu", "What Skyrim does while this menu is open. A change shows from the next time it opens.",
         Kind::Pause, nullptr},
        {"Items and tools", "Tools", "OoTTools", "OoT tools in Skyrim", "The bow, bombs, hookshot and the other RT tools act in Skyrim.",
         Kind::Bool, &itemtools::g_tools.on},
        {"Items and tools", "Tools", "MagicArrows", "Magic arrows", "Fire, ice and light arrows carry their spell.",
         Kind::Bool, &itemtools::g_tools.magicArrows},
        {"Items and tools", "Tools", "HookshotRange", "Hookshot range", "How far the hookshot reaches, in Skyrim units.",
         Kind::Float, &itemtools::g_tools.hookshotRange, 100.0f, 5000.0f, 50.0f, "{:.0f}"},
        {"Items and tools", "Ocarina", "OoTSongs", "Ocarina songs", "Songs played on OoT's ocarina act in Skyrim.",
         Kind::Bool, &g_settings.ootSongs},
        {"Items and tools", "Ocarina", "OoTSongBanner", "Song banner", "The song's name on screen when it is played.",
         Kind::Bool, &g_settings.ootSongBanner},
        {"Items and tools", "Resources", "UnlimitedResources", "OoT's stock kept full", "Arrows, bombs and the rest never run out on the OoT side.",
         Kind::Bool, &g_settings.unlimitedResources},
        {"Items and tools", "Tunics", "Tunics", "Zora and Goron tunics", "The tunics' look, water breathing and resistances.",
         Kind::Bool, &tunics::g_cfg.on},

        {"World", "Drops", "EnemyDrops", "Enemy drops", "Defeated enemies drop OoT pickups.",
         Kind::Bool, &ootdrops::g_enemy.on},
        {"World", "Drops", "EnemyDropRate", "Drop rate", "Times the chance of a drop.",
         Kind::Float, &ootdrops::g_enemy.rate, 0.0f, 5.0f, 0.1f, "x{:.1f}"},
        {"World", "Drops", "Smash", "Swings break pots", "Link's swings break pots, barrels and other breakables.",
         Kind::Bool, &ootsmash::g_cfg.on},
        {"World", "Outfit", "OutfitRecognition", "NPCs see Link's look", "Outfit Recognition Framework's comments are about Link's tunic, not the hidden Skyrim armour.",
         Kind::Bool, &outfitlook::g_cfg.orf},
        {"World", "Outfit", "NpcRemarks", "NPC remarks on Link", "NPCs Link walks up to may say something about him (his age, tunic, fairy, sword) in a balloon.",
         Kind::Bool, &outfitlook::g_cfg.remarks},
        {"World", "Outfit", "NpcRemarkChance", "Remark chance", "The chance an NPC says something as Link walks up.",
         Kind::Float, &outfitlook::g_cfg.chance, 0.0f, 1.0f, 0.05f, "{:.2f}"},
        {"World", "Grass", "GrassCutting", "Grass cutting", "The sword cuts grass, with OoT drops.",
         Kind::Bool, &ootgrass::g_cfg.on},

        {"Epona and riding", "Epona", "EponaRide", "Ride like Epona", "Skyrim horses ridden with OoT's steering and carrots.",
         Kind::Bool, &epona::g_cfg.on},
        {"Epona and riding", "Epona", "EponaAutoJump", "Jumps on her own", "The horse jumps fences by itself.",
         Kind::Bool, &epona::g_cfg.autoJump},
        {"Epona and riding", "Epona", "EponaCamera", "Riding camera", "Skyrim's horse camera on the right stick while riding.",
         Kind::Bool, &epona::g_cfg.camera},
        {"Epona and riding", "Epona", "EponaVoices", "Her voice", "Epona's neighs.",
         Kind::Bool, &epona::g_cfg.voices},

        {"Parkour", "Parkour", "Glide", "Glide", "Hold Jump while falling to glide, once the paraglider is found.",
         Kind::Bool, &g_settings.glide},
        {"Parkour", "Parkour", "MantleLedgeRules", "Ledge rules", "No climbing onto steep tops, invisible walls, trees or ramps.",
         Kind::Bool, &g_settings.mantleLedgeRules},
        {"Parkour", "Parkour", "MantleVault", "Vault low obstacles", "Fences and rails are climbed over, not onto.",
         Kind::Bool, &g_settings.mantleVault},

        {"Other mods", "OtherMods", "SmfMenuTakesPad", "SKSE Menu Framework takes the pad", "While one of its windows is open, Skyrim has the controller, not OoT.",
         Kind::Bool, &modcompat::g_cfg.smfMenuTakesPad},
    };
    return items;
}

constexpr const wchar_t* kPauseNames[3] = {L"Runs on", L"Paused", L"Slowed"};

int PauseShown() {
    const int ui = itemmenu::g_menuPauseUi.load();
    return ui >= 0 ? ui : itemmenu::g_menuTime.mode;
}

std::atomic<int> g_cur{0};

std::vector<std::string_view> ChoiceNames(const Item& it) {
    std::vector<std::string_view> out;
    std::string_view s = it.fmt;
    for (size_t at; (at = s.find('|')) != std::string_view::npos; s.remove_prefix(at + 1)) out.push_back(s.substr(0, at));
    out.push_back(s);
    return out;
}

std::string ValueText(const Item& it) {
    switch (it.kind) {
        case Kind::Bool: return *static_cast<bool*>(it.ptr) ? "On" : "Off";
        case Kind::Float: return fmt::format(fmt::runtime(it.fmt), *static_cast<float*>(it.ptr));
        case Kind::Pause: return "";
        case Kind::Choice: {
            const auto names = ChoiceNames(it);
            const int v = *static_cast<int*>(it.ptr);
            return v >= 0 && v < static_cast<int>(names.size()) ? std::string(names[v]) : std::to_string(v);
        }
    }
    return "";
}

void Save(const Item& it, const std::string& v) {
    static const std::string ini = [] {
        std::error_code ec;
        return std::filesystem::absolute("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini", ec).string();
    }();
    const bool ok = ::WritePrivateProfileStringA(it.section, it.key, v.c_str(), ini.c_str()) != 0;
    spdlog::info("settings tab: [{}] {}={}{}", it.section, it.key, v, ok ? "" : " (NOT saved to the INI)");
}

// Main thread (item_menu.inl's Tick, while the Settings tab is up).
void Tick(int dx, int dy, bool select) {
    const auto& items = Items();
    const int n = static_cast<int>(items.size());
    int c = std::clamp(g_cur.load(), 0, n - 1);
    if (dy) c = std::clamp(c + dy, 0, n - 1);
    g_cur = c;
    if (!dx && !select) return;
    const auto& it = items[c];
    switch (it.kind) {
        case Kind::Bool: {
            auto& v = *static_cast<bool*>(it.ptr);
            const bool nv = select ? !v : dx > 0;
            if (nv == v) return;
            v = nv;
            Save(it, v ? "1" : "0");
            return;
        }
        case Kind::Float: {
            if (!dx) return;
            auto& v = *static_cast<float*>(it.ptr);
            const float nv = std::clamp(std::round((v + it.step * dx) / it.step * 1000.0f) / 1000.0f * it.step, it.lo, it.hi);
            if (std::abs(nv - v) < 1e-6f) return;
            v = nv;
            Save(it, fmt::format("{:g}", v));
            return;
        }
        case Kind::Pause: {
            const int nv = ((PauseShown() + (select ? 1 : dx)) % 3 + 3) % 3;
            itemmenu::g_menuPauseUi = nv;
            Save(it, std::to_string(nv));
            return;
        }
        case Kind::Choice: {  // left / right step through, A goes round
            auto& v = *static_cast<int*>(it.ptr);
            const int count = static_cast<int>(ChoiceNames(it).size());
            const int nv = select ? (v + 1) % count : std::clamp(v + dx, 0, count - 1);
            if (nv == v) return;
            v = nv;
            Save(it, std::to_string(v));
            return;
        }
    }
}

// Render thread.
void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    using namespace menuui;
    if (!EnsureArt(device)) return;
    ootdialogue::EnsureLoaded(device);
    const Frame f = MakeFrame(W, H);
    DrawFrame(b, f, 5, false);  // the Settings tab (the Map came first, 2026-11-30)
    const auto& items = Items();
    const int n = static_cast<int>(items.size());
    const int cur = std::clamp(g_cur.load(), 0, n - 1);
    // lines: a heading before each group, then its settings
    struct Line { int item; const char* heading; };
    std::vector<Line> lines;
    int curLine = 0;
    for (int i = 0; i < n; ++i) {
        if (i == 0 || std::strcmp(items[i].group, items[i - 1].group) != 0) lines.push_back({-1, items[i].group});
        if (i == cur) curLine = static_cast<int>(lines.size());
        lines.push_back({i, nullptr});
    }
    const int total = static_cast<int>(lines.size());
    const float x0 = L("settings.list", 0, -1700.0f), x1 = L("settings.list", 1, 140.0f);
    const float y0 = L("settings.list", 2, -830.0f), rowH = L("settings.list", 3, 76.0f);
    const int visible = std::max(4, static_cast<int>(L("settings.list", 4, 23.0f)));
    const float px = L("settings.text", 0, 56.0f) * f.k, hpx = L("settings.text", 1, 60.0f) * f.k;
    static int top = 0;  // render thread only
    if (curLine < top + 1) top = curLine - 1;
    if (curLine > top + visible - 2) top = curLine - visible + 2;
    top = std::clamp(top, 0, std::max(0, total - visible));
    const RECT* white = S("white");
    for (int li = top; li < std::min(total, top + visible); ++li) {
        const float y = f.Y(y0 + (li - top) * rowH);
        const auto& ln = lines[li];
        if (ln.heading) {
            Text(b, ootdialogue::Widen(ln.heading), f.X(x0), y, hpx, -1, {1.0f, 0.82f, 0.35f, 1});
            if (white) Put(b, gpu.sheet.Get(), white, f.X(x0), y + hpx * 0.55f, (x1 - x0) * f.k, 2.0f, Col(1.0f, 0.82f, 0.35f, 0.35f));
            continue;
        }
        const auto& it = items[ln.item];
        const bool here = ln.item == cur;
        if (here && white) {
            const float pulse = 0.22f + 0.08f * std::sin(static_cast<float>(NowNs() % 2000000000LL) / 2e9f * 6.2831853f);
            Put(b, gpu.sheet.Get(), white, f.X(x0 - 30.0f), y - rowH * 0.46f * f.k, (x1 - x0 + 60.0f) * f.k, rowH * 0.92f * f.k,
                Col(1.0f, 0.86f, 0.5f, pulse));
        }
        const DirectX::XMFLOAT4 labelCol = here ? DirectX::XMFLOAT4{1, 1, 1, 1} : DirectX::XMFLOAT4{0.9f, 0.86f, 0.78f, 1};
        Text(b, ootdialogue::Widen(it.label), f.X(x0 + 40.0f), y, px, -1, labelCol);
        std::wstring value = it.kind == Kind::Pause ? kPauseNames[std::clamp(PauseShown(), 0, 2)] : ootdialogue::Widen(ValueText(it).c_str());
        if (here) value = L"<  " + value + L"  >";
        DirectX::XMFLOAT4 valueCol = labelCol;
        if (it.kind == Kind::Bool) valueCol = *static_cast<bool*>(it.ptr) ? DirectX::XMFLOAT4{0.6f, 1.0f, 0.45f, 1} : DirectX::XMFLOAT4{0.72f, 0.66f, 0.6f, 1};
        Text(b, value, f.X(x1), y, px, 1, valueCol);
    }
    // more above / below: a faint arrow-ish marker at the list's ends
    if (top > 0) Text(b, L"...", f.X((x0 + x1) * 0.5f), f.Y(y0 - rowH * 0.7f), px, 0, {0.9f, 0.86f, 0.78f, 0.7f});
    if (top + visible < total) Text(b, L"...", f.X((x0 + x1) * 0.5f), f.Y(y0 + visible * rowH - rowH * 0.4f), px, 0, {0.9f, 0.86f, 0.78f, 0.7f});
    const auto& it = items[cur];
    DrawInfo(b, f, "", ootdialogue::Widen(it.label), ootdialogue::Widen(it.help), L"", false);  // (the note line is red: warnings only)
    DrawHints(b, f, true);
}

}  // namespace settingstab
