// The remake's UI sounds on the bridge's own windows (user, 2026-11-30: "can you work on a zelda based music/sound/ui
// sound overhaul for skyrim"). Skyrim's own menus get theirs from OoTBridgeAudio.esp (tools/make_oot_audio.py: its
// sound descriptors pointed at the remake's clips); the windows drawn by this DLL had no sound at all. Included by
// plugin.cpp after the windows it listens to (item_menu.inl, thuum_menu.inl, settings_tab.inl, dialogue_ui.inl,
// hearts_hud.inl), in its anonymous namespace.
//
// It changes none of them: Tick (main thread, every frame, after them) compares what they show with the last frame and
// plays the remake's sound for what changed:
//   the item menu (hold Back) opened / closed, LB / RB tab, cursor moved (any tab), an item / boots / tunic chosen,
//   a refusal; the RB quick select opened / slid / closed / chose; the dialogue window's new line and its close;
//   and OoT's low-health beep while the hearts are critical (OoT's own thresholds, below).
// Clips: Data\Sound\oot\ui\<clip>.wav, names from SKSE\Plugins\OoTBridgeUISounds.txt (name=clip). Played 2D through
// Skyrim's audio (BSAudioManager), on the output model Skyrim's UI descriptors use.
//
// INI [Sounds]: UISounds (1 on), UIVolume (0..1, 1), HeartAlert (1: OoT's beep at low hearts), HeartAlertSeconds (0.9).

namespace uisounds {

struct Config {
    bool read = false;
    bool on = true;
    float volume = 1.0f;
    bool heartAlert = true;
    float alertSeconds = 0.9f;
} g_cfg;
std::unordered_map<std::string, std::string> g_clips;  // name -> clip

void ReadConfig() {
    g_cfg.read = true;
    std::string section, line;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    while (std::getline(f, line)) {
        if (const auto c = line.find_first_of(";#"); c != std::string::npos) line.erase(c);
        auto trim = [](std::string s) {
            const auto a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
        };
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = line;
            continue;
        }
        if (section != "[Sounds]") continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        try {
            if (k == "UISounds") g_cfg.on = std::stoi(v) != 0;
            else if (k == "UIVolume") g_cfg.volume = std::clamp(std::stof(v), 0.0f, 1.0f);
            else if (k == "HeartAlert") g_cfg.heartAlert = std::stoi(v) != 0;
            else if (k == "HeartAlertSeconds") g_cfg.alertSeconds = std::clamp(std::stof(v), 0.3f, 5.0f);
        } catch (...) {
        }
    }
    std::ifstream lf("Data\\SKSE\\Plugins\\OoTBridgeUISounds.txt");
    while (std::getline(lf, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq != std::string::npos) g_clips[line.substr(0, eq)] = line.substr(eq + 1);
    }
    spdlog::info("ui sounds: {} (volume {:.2f}), heart alert {} every {:.2f} s, {} clips listed", g_cfg.on ? "on" : "off",
                 g_cfg.volume, g_cfg.heartAlert ? "on" : "off", g_cfg.alertSeconds, g_clips.size());
    if (g_clips.empty()) spdlog::warn("ui sounds: SKSE\\Plugins\\OoTBridgeUISounds.txt missing (run tools/make_oot_audio.py)");
}

// Skyrim's 2D output model (the one its UI descriptors use, SOMMono01400_2D), looked up once
const RE::BSISoundOutputModel* OutputModel2D() {
    static const RE::BSISoundOutputModel* model = nullptr;
    static bool looked = false;
    if (!looked) {
        looked = true;
        if (auto* o = RE::TESForm::LookupByID<RE::BGSSoundOutput>(0x000B75FB)) model = o;
        if (!model) spdlog::warn("ui sounds: Skyrim's 2D output model (0xB75FB) not found; sounds follow the player");
    }
    return model;
}

RE::BSSoundHandle g_last;
void Play(const char* name) {
    if (!g_cfg.read) ReadConfig();
    if (!g_cfg.on || g_cfg.volume <= 0.0f) return;
    const auto it = g_clips.find(name);
    if (it == g_clips.end()) return;
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!audio) return;
    for (const char* fmt : {"Sound\\oot\\ui\\{}.wav", "Data\\Sound\\oot\\ui\\{}.wav"}) {
        const std::string f = std::vformat(fmt, std::make_format_args(it->second));
        RE::BSResource::ID id;
        id.GenerateFromPath(f.c_str());
        RE::BSSoundHandle h;
        audio->GetSoundHandleByFile(h, id, 0x1A, 128);
        if (!h.IsValid()) continue;
        if (const auto* m = OutputModel2D()) {
            h.SetOutputModel(m);
        } else if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Get3D()) {
            h.SetObjectToFollow(p->Get3D());
        }
        h.SetVolume(g_cfg.volume);
        if (h.Play()) {
            g_last = h;
            return;
        }
    }
    static int warned = 0;
    if (warned++ < 3) spdlog::warn("ui sounds: {} ({}) not found under Sound\\oot\\ui", name, it->second);
}

// OoT's critical health (LifeMeter_IsCritical): at or under 1 heart with up to 5 containers, 1.5 up to 10,
// 2 up to 15, 2.75 above. In quarters.
int CriticalQuarters(int containers) {
    return containers <= 5 ? 4 : containers <= 10 ? 6 : containers <= 15 ? 8 : 11;
}

// what the windows showed last frame
struct Seen {
    bool menu = false, quick = false, dialogue = false;
    int page = 0, cursor = 0, equipCursor = 0, thuumCursor = 0, settingsCursor = 0, quickCursor = 0, notice = 0;
    std::uint32_t pendingSeq = 0;
    int boot = 0, tunic = -1, localTunic = 0, potion = 0;
    bool scrub = false;
    RE::FormID thuumRt = 0;
    std::uint64_t line = 0;
} g_seen;
long long g_nextAlertNs = 0;

void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!g_cfg.read) ReadConfig();
    Seen now;
    now.menu = itemmenu::open.load();
    now.quick = itemmenu::quickOpen.load();
    now.page = itemmenu::page.load();
    now.cursor = itemmenu::cursor.load();
    now.equipCursor = itemmenu::equipCursor.load();
    now.thuumCursor = thuum::g_cursor.load();
    now.settingsCursor = settingstab::g_cur.load();
    now.quickCursor = itemmenu::quickCursor.load();
    now.notice = itemmenu::notice.load();
    now.pendingSeq = itemmenu::g_pending.seq;
    now.boot = itemmenu::g_bootWanted.load();
    now.tunic = itemmenu::g_tunicWanted.load();
    now.localTunic = itemmenu::g_localTunic.load();
    now.potion = itemmenu::g_rtPotion.load();
    now.scrub = itemmenu::g_rtScrubSeed;
    now.thuumRt = thuum::g_onRt.load();
    {
        std::lock_guard lock(ootdialogue::g_mutex);
        now.dialogue = ootdialogue::g_snap.open;
        now.line = ootdialogue::g_snap.lineSerial;
    }
    const Seen was = g_seen;
    g_seen = now;

    // what was just chosen (the grid and the quick select close on a choice, in the same frame)
    const char* chosen = nullptr;
    if (now.boot != was.boot && now.boot) chosen = now.boot == 2 ? "BootsHover" : "BootsIron";
    else if ((now.tunic != was.tunic && now.tunic >= 0) || now.localTunic != was.localTunic) chosen = "Tunic";
    else if (now.pendingSeq != was.pendingSeq || now.potion != was.potion || now.scrub != was.scrub ||
             now.thuumRt != was.thuumRt) chosen = "MenuEquip";

    // the item menu
    if (now.menu && !was.menu) {
        Play("MenuOpen");
    } else if (!now.menu && was.menu) {
        Play(chosen ? chosen : "MenuClose");
        chosen = nullptr;
    } else if (now.menu) {
        if (now.page != was.page) {
            constexpr int tabs = itemmenu::kTabs;
            const int step = ((now.page - was.page) % tabs + tabs) % tabs;
            Play(step <= tabs / 2 ? "MenuTabRight" : "MenuTabLeft");
        } else if (now.notice != was.notice && now.notice) {
            Play("MenuError");
        } else if (chosen) {  // chosen with the menu staying up (the Thu'um / Settings tabs)
            Play(chosen);
            chosen = nullptr;
        } else if ((now.page == itemmenu::kTabItems && now.cursor != was.cursor) ||
                   (now.page == itemmenu::kTabEquipment && now.equipCursor != was.equipCursor) ||
                   (itemmenu::ThuumTab(now.page) && now.thuumCursor != was.thuumCursor) ||
                   (now.page == itemmenu::kTabSettings && now.settingsCursor != was.settingsCursor)) {
            Play("MenuCursor");
        }
    }

    // the RB quick select
    if (now.quick && !was.quick) {
        Play("QuickOpen");
    } else if (!now.quick && was.quick) {
        Play(chosen ? chosen : "QuickClose");
        chosen = nullptr;
    } else if (now.quick && now.quickCursor != was.quickCursor) {
        Play("MenuCursor");
    }

    // the dialogue window: a new line, and its close
    if (now.dialogue && now.line != was.line && now.line != 0 && was.dialogue) {
        Play("TextNext");
    } else if (!now.dialogue && was.dialogue) {
        Play("TextEnd");
    }

    // OoT's low-health beep
    const bool critical = g_cfg.heartAlert && loaded && player && !player->IsDead() && g_hearts.show.load() &&
                          !now.menu && !now.quick && !SkyrimMenuWantsPad() && g_hearts.quarters.load() > 0 &&
                          g_hearts.quarters.load() <= CriticalQuarters(g_hearts.containers.load());
    const long long t = NowNs();
    if (!critical) {
        g_nextAlertNs = 0;
    } else if (t >= g_nextAlertNs) {
        Play("HeartAlert");
        g_nextAlertNs = t + static_cast<long long>(g_cfg.alertSeconds * 1e9);
    }
}

}  // namespace uisounds
