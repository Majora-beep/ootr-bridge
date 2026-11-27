// The ocarina, played in Skyrim. User, 2026-11-27: "start working on the songs, but with the sun song when the time of
// day changes make sure it activate it via the wait function and a blackscreen or perferably your own cutscene as
// instantly changing the time can be buggy in skyrim", "the cutscene can be as simple as panning up to the sky, it also
// wont need to play indoors". Included by plugin.cpp inside its anonymous namespace after scrub_shop.inl.
//
// OoT never plays it: the item menu writes Empty to OoT's RT and keeps the Ocarina Skyrim-side (other session,
// itemmenu::RtIsOcarina); RT then calls itemtools::g_openOcarina = ootocarina::Open. OoT's pad is held while it is up.
// Notes: A = D (OoT's A), right stick or d-pad down/right/left/up = F/A/B/D (OoT's C buttons); B puts it away. The
// remake's own note sounds, song recordings and screen art (tools/export_ocarina.py -> Data\Sound\oot\ocarina,
// textures\oot\hud\ocarina.dds, SKSE\Plugins\OoTBridgeOcarina.json with the remake's song titles and captions). A song
// counts when the last notes played are its notes and Link knows it (itemmenu::LearnedSongs, the save's
// IsGet.Item_Melody_* flags); then its crest, title and caption show, the melody plays and its effect follows - the
// 2026-11-21 song plan (pre-passthrough chat):
//   Zelda's Lullaby -> Skyrim's Calm on hostile actors nearby      Epona's Song -> your horse to Link (child: calms animals)
//   Saria's Song    -> Clairvoyance                                Sun's Song   -> dawn/dusk through Skyrim's own wait;
//   Song of Time    -> the age switch (as F10 / the shrine)          outdoors behind a pan up to the sky; undead stagger
//   Song of Storms  -> thunderstorm, or clear skies if it rains    warp songs   -> map markers (JSON), not in combat

namespace ootocarina {

struct Song {
    int bit = 0, emblem = 0;
    std::string id, notes, sound, effect, warp;
    std::wstring title, caption;
    float seconds = 3.0f;  // the recording's length
};
std::vector<Song> g_songs;
bool g_loaded = false, g_loadOk = false;

enum class Phase { kClosed, kPlaying, kSong, kSunPanUp, kSunWaitOpen, kSunWaiting, kSunPanDown, kWarpOut, kWarpIn, kDone };
std::atomic<bool> g_openRequest{false};
std::mutex g_inputMutex;
std::string g_pendingNotes;
std::atomic<int> g_closes{0};
std::atomic<float> g_rsX{0.0f}, g_rsY{0.0f};

struct State {
    Phase phase = Phase::kClosed;
    std::string played;      // notes so far (OoT keeps the last 8)
    int song = -1;           // index into g_songs once recognised
    std::int64_t since = 0;  // phase start
    std::int64_t openNs = 0;
    bool stickHeld = false;
    float lookFrom = 0.0f;
    bool outdoors = true;
    int waitHours = 0;
    bool waitAsked = false;  // the wait menu was asked for
    std::string message;     // shown under the staff (refusals)
    std::int64_t messageUntil = 0;
} s;

// the render thread's copy
struct Snapshot {
    bool show = false;
    bool staff = false;
    std::string notes;
    int song = -1;
    float songT = 0.0f;
    std::wstring title, caption, message;
    int emblem = 0;
    float fade = 0.0f;     // full-screen fade 0..1
    bool fadeWhite = false;
};
std::mutex g_mutex;
Snapshot g_snap;

float WavSeconds(const std::string& name) {
    std::error_code ec;
    const auto size = std::filesystem::file_size("Data\\Sound\\oot\\ocarina\\" + name + ".wav", ec);
    return ec ? 3.0f : static_cast<float>(size > 44 ? size - 44 : 0) / (48000.0f * 2.0f);
}

bool Load() {
    g_loaded = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeOcarina.json");
    if (!f) {
        spdlog::warn("ocarina: SKSE\\Plugins\\OoTBridgeOcarina.json not found; ocarina off");
        return false;
    }
    try {
        nlohmann::json j;
        f >> j;
        for (const auto& sj : j["songs"]) {
            Song sg;
            sg.bit = sj.value("bit", 0);
            sg.emblem = sj.value("emblem", sg.bit);
            sg.id = sj.value("id", std::string());
            sg.notes = sj.value("notes", std::string());
            sg.sound = sj.value("sound", std::string());
            sg.effect = sj.value("effect", std::string());
            sg.warp = sj.value("warp", std::string());
            sg.title = ootdialogue::Widen(sj.value("title", sg.id).c_str());
            sg.caption = ootdialogue::Widen(sj.value("caption", std::string()).c_str());
            sg.seconds = WavSeconds(sg.sound);
            g_songs.push_back(std::move(sg));
        }
    } catch (const std::exception& e) {
        spdlog::warn("ocarina: OoTBridgeOcarina.json unreadable ({}); ocarina off", e.what());
        return false;
    }
    g_loadOk = !g_songs.empty();
    spdlog::info("ocarina: {} songs loaded", g_songs.size());
    return g_loadOk;
}

// ---- sounds (Skyrim's audio, the voices' path form; Windows PlaySound if none works) ----
RE::BSSoundHandle g_melody;
void Sound(const std::string& name, bool melody) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* audio = RE::BSAudioManager::GetSingleton();
    const std::string forms[3] = {"Sound\\oot\\ocarina\\" + name + ".wav", "oot\\ocarina\\" + name + ".wav",
                                  "Data\\Sound\\oot\\ocarina\\" + name + ".wav"};
    if (audio) {
        for (int k = (g_voicePathForm < 3 ? g_voicePathForm : 0); k < 3; ++k) {
            RE::BSResource::ID id;
            id.GenerateFromPath(forms[k].c_str());
            RE::BSSoundHandle h;
            audio->GetSoundHandleByFile(h, id, 0x1A, 128);
            if (!h.IsValid()) continue;
            h.SetVolume(g_settings.voiceVolume);
            if (auto* node = player ? player->Get3D() : nullptr) h.SetObjectToFollow(node);
            if (h.Play()) {
                if (melody) {
                    if (g_melody.IsValid()) g_melody.Stop();
                    g_melody = h;
                }
                return;
            }
            if (g_voicePathForm < 3) break;  // the known-good form failed: don't wander
        }
    }
    const std::wstring file = L"Data\\Sound\\oot\\ocarina\\" + std::wstring(name.begin(), name.end()) + L".wav";
    ::PlaySoundW(file.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
}

const char* NoteSound(char n) {
    switch (n) {
        case 'A': return "Ocarina_D";
        case 'v': return "Ocarina_F";
        case '>': return "Ocarina_A";
        case '<': return "Ocarina_B";
        case '^': return "Ocarina_HighD";
        default: return nullptr;
    }
}

void Open() { g_openRequest = true; }
bool IsBusy() { return s.phase != Phase::kClosed; }
bool WantsPad() { return s.phase != Phase::kClosed; }

// the Sun's Song's look up at the sky (FollowCamera asks; plugin.cpp)
float g_look = 0.0f;
bool g_lookActive = false;
bool LookOverride(float& look) {
    if (!g_lookActive) return false;
    look = g_look;
    return true;
}

void QueueNote(char n) {
    std::lock_guard lock(g_inputMutex);
    if (g_pendingNotes.size() < 8) g_pendingNotes.push_back(n);
}

// From InputSink: every pad event while the ocarina is out is the ocarina's.
bool OnInput(RE::InputEvent* e) {
    if (s.phase == Phase::kClosed || e->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
    if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {
        auto* t = static_cast<RE::ThumbstickEvent*>(e);
        if (t->IsRight()) {
            g_rsX = t->xValue;
            g_rsY = t->yValue;
        }
        return true;
    }
    if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) return true;
    const auto* b = e->AsButtonEvent();
    if (!b || !b->IsDown()) return true;
    switch (b->GetIDCode()) {
        case 0x1000: QueueNote('A'); break;  // A
        case 0x1: QueueNote('^'); break;     // d-pad up
        case 0x2: QueueNote('v'); break;     // down
        case 0x4: QueueNote('<'); break;     // left
        case 0x8: QueueNote('>'); break;     // right
        case 0x2000: ++g_closes; break;      // B
        default: break;
    }
    return true;
}

void Say(std::string text, float secs = 3.0f) {
    s.message = std::move(text);
    s.messageUntil = NowNs() + static_cast<std::int64_t>(secs * 1e9);
}

void SetPhase(Phase p) {
    s.phase = p;
    s.since = NowNs();
}

float PhaseT() { return static_cast<float>(NowNs() - s.since) / 1e9f; }

void Close(const char* why) {
    if (s.phase == Phase::kClosed) return;
    g_lookActive = false;
    SetPhase(Phase::kClosed);
    if (g_melody.IsValid()) g_melody.Stop();
    {
        std::lock_guard lock(g_mutex);
        g_snap = {};
    }
    g_ocarinaWanted = false;
    spdlog::info("ocarina: put away ({})", why);
}

// ---- song effects ----
std::vector<RE::Actor*> ActorsNear(RE::PlayerCharacter* player, float radius) {
    std::vector<RE::Actor*> out;
    auto* pl = RE::ProcessLists::GetSingleton();
    if (!pl) return out;
    const auto at = player->GetPosition();
    for (auto& h : pl->highActorHandles) {
        auto a = h.get();
        if (!a || a.get() == player || a->IsDead()) continue;
        if (a->GetPosition().GetDistance(at) <= radius) out.push_back(a.get());
    }
    return out;
}

RE::SpellItem* SpellNamed(const char* name) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return nullptr;
    for (auto* sp : dh->GetFormArray<RE::SpellItem>()) {
        if (sp && sp->GetSpellType() == RE::MagicSystem::SpellType::kSpell && sp->GetFullName() &&
            std::string_view(sp->GetFullName()) == name) {
            return sp;
        }
    }
    return nullptr;
}

void Cast(RE::PlayerCharacter* player, RE::SpellItem* sp, RE::TESObjectREFR* target) {
    if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
        caster->CastSpellImmediate(sp, false, target, 1.0f, false, 0.0f, player);
    }
}

RE::TESWeather* FindWeather(bool storm) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return nullptr;
    using F = RE::TESWeather::WeatherDataFlag;
    RE::TESWeather* rainy = nullptr;
    for (auto* w : dh->GetFormArray<RE::TESWeather>()) {
        if (!w) continue;
        if (storm) {
            if (w->data.flags.any(F::kRainy)) {
                if (w->data.thunderLightningFrequency > 0) return w;
                if (!rainy) rainy = w;
            }
        } else if (w->data.flags.any(F::kPleasant)) {
            return w;
        }
    }
    return rainy;
}

RE::TESObjectREFR* FindMapMarker(const std::string& name) {
    auto* tamriel = RE::TESForm::LookupByID<RE::TESWorldSpace>(0x3C);
    if (!tamriel || !tamriel->persistentCell || name.empty()) return nullptr;
    RE::TESObjectREFR* found = nullptr;
    tamriel->persistentCell->ForEachReference([&](RE::TESObjectREFR* r) {
        if (auto* xm = r ? r->extraList.GetByType<RE::ExtraMapMarker>() : nullptr; xm && xm->mapData) {
            const char* n = xm->mapData->locationName.GetFullName();
            if (n && name == n) {
                found = r;
                return RE::BSContainer::ForEachResult::kStop;
            }
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return found;
}

void Stagger(RE::Actor* a, float magnitude) {
    a->SetGraphVariableFloat("staggerMagnitude", magnitude);
    a->NotifyAnimationGraph("staggerStart");
}

// the song's effect; the Sun's Song and the warps go on through their own phases
void Effect(RE::PlayerCharacter* player, const Song& sg) {
    spdlog::info("ocarina: {} -> {}", sg.id, sg.effect);
    if (sg.effect == "calm") {
        auto* calm = SpellNamed("Calm");
        int n = 0;
        if (calm) {
            for (auto* a : ActorsNear(player, 2500.0f)) {
                if (a->IsHostileToActor(player) || a->IsInCombat()) {
                    Cast(player, calm, a);
                    ++n;
                }
            }
        }
        spdlog::info("ocarina: Calm on {} actors{}", n, calm ? "" : " (no Calm spell found)");
        SetPhase(Phase::kDone);
    } else if (sg.effect == "horse") {
        if (g_linkChild) {  // the child's Epona's Song calms the animals around him
            auto* calm = SpellNamed("Calm");
            for (auto* a : ActorsNear(player, 2500.0f)) {
                if (calm && a->HasKeywordString("ActorTypeAnimal")) Cast(player, calm, a);
            }
        } else {
            auto horse = player->GetPlayerRuntimeData().lastRiddenMount.get();
            if (horse && !horse->IsDead()) {
                horse->MoveTo(player);
                const float h = player->GetAngleZ() + 1.5707963f;
                const auto p = player->GetPosition();
                horse->SetPosition({p.x + std::sin(h) * 250.0f, p.y + std::cos(h) * 250.0f, p.z + 20.0f}, true);
                spdlog::info("ocarina: Epona's Song: {} called to Link", horse->GetDisplayFullName());
            } else {
                Say("No horse answers the call.");
                spdlog::info("ocarina: Epona's Song: no horse (none ridden yet, or dead)");
            }
        }
        SetPhase(Phase::kDone);
    } else if (sg.effect == "clairvoyance") {
        if (auto* sp = SpellNamed("Clairvoyance")) Cast(player, sp, player);
        SetPhase(Phase::kDone);
    } else if (sg.effect == "age") {
        g_ageToggleSource = "song";
        g_ageToggle = true;
        SetPhase(Phase::kDone);
    } else if (sg.effect == "storm") {
        auto* sky = RE::Sky::GetSingleton();
        const bool raining = sky && sky->currentWeather &&
                             sky->currentWeather->data.flags.any(RE::TESWeather::WeatherDataFlag::kRainy);
        if (auto* w = FindWeather(!raining); sky && w) {
            sky->ForceWeather(w, true);
            spdlog::info("ocarina: Song of Storms: {} ({:08X})", raining ? "clear skies" : "storm", w->GetFormID());
        }
        if (!raining) Sound("storm", false);
        SetPhase(Phase::kDone);
    } else if (sg.effect == "sun") {
        auto* cell = player->GetParentCell();
        s.outdoors = cell && !cell->IsInteriorCell();
        const float hour = RE::Calendar::GetSingleton() ? RE::Calendar::GetSingleton()->GetHour() : 12.0f;
        const float target = (hour >= 6.0f && hour < 18.0f) ? 18.0f : 6.0f;  // day -> dusk, night -> dawn
        s.waitHours = std::clamp(static_cast<int>(std::ceil(std::fmod(target - hour + 24.0f, 24.0f))), 1, 24);
        for (auto* a : ActorsNear(player, 1500.0f)) {  // the sun stuns the undead
            if (a->HasKeywordString("ActorTypeUndead")) Stagger(a, 1.0f);
        }
        spdlog::info("ocarina: Sun's Song: {:.1f} h -> wait {} h ({})", hour, s.waitHours, s.outdoors ? "outdoors: sky pan" : "indoors");
        s.lookFrom = 0.0f;
        SetPhase(s.outdoors ? Phase::kSunPanUp : Phase::kSunWaitOpen);
    } else if (sg.effect == "warp") {
        if (player->IsInCombat()) {
            Say("Warp songs don't work in combat.");
            SetPhase(Phase::kDone);
            return;
        }
        if (!FindMapMarker(sg.warp)) {
            Say("The song can't find its destination (" + sg.warp + ").");
            spdlog::warn("ocarina: warp map marker \"{}\" not found", sg.warp);
            SetPhase(Phase::kDone);
            return;
        }
        SetPhase(Phase::kWarpOut);
    } else {
        SetPhase(Phase::kDone);
    }
}

void Publish(float fade, bool white) {
    std::lock_guard lock(g_mutex);
    g_snap.show = true;
    g_snap.staff = s.phase == Phase::kPlaying || s.phase == Phase::kSong;
    g_snap.notes = s.played;
    g_snap.song = (s.phase == Phase::kSong) ? s.song : -1;
    g_snap.songT = PhaseT();
    if (s.song >= 0) {
        g_snap.title = g_songs[s.song].title;
        g_snap.caption = g_songs[s.song].caption;
        g_snap.emblem = g_songs[s.song].emblem;
    }
    g_snap.message = NowNs() < s.messageUntil ? ootdialogue::Widen(s.message.c_str()) : std::wstring();
    g_snap.fade = fade;
    g_snap.fadeWhite = white;
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!itemtools::g_openOcarina) itemtools::g_openOcarina = &Open;
    if (!itemtools::g_skyrimRt.onRt) {  // Skyrim's potions on RT (item_menu.inl; set here, after item_tools.inl)
        itemtools::g_skyrimRt.onRt = [] { return itemmenu::g_rtPotion.load() != 0; };
        itemtools::g_skyrimRt.use = [](RE::PlayerCharacter* p) { itemmenu::DrinkPotion(p); };
        itemtools::g_skyrimRt.clear = [] { itemmenu::g_rtPotion = 0; };
    }
    if (g_openRequest.exchange(false) && s.phase == Phase::kClosed) {
        if (!g_loaded) Load();
        if (!g_loadOk || !player || !loaded || !g_engaged) {
            spdlog::info("ocarina: not taken out (data {}, following {})", g_loadOk, g_engaged);
        } else {
            s = State{};
            SetPhase(Phase::kPlaying);
            s.openNs = NowNs();
            {
                std::lock_guard lock(g_inputMutex);
                g_pendingNotes.clear();
            }
            g_closes = 0;
            Sound("ui_open", false);
            spdlog::info("ocarina: taken out (songs known {:#05x})", itemmenu::LearnedSongs() & 0xFFF);
        }
    }
    if (s.phase == Phase::kClosed) return;
    if (!player || !loaded) {
        // the wait menu pauses the game: the Sun's Song keeps waiting through it
        if (s.phase != Phase::kSunWaiting && s.phase != Phase::kSunWaitOpen) {
            Close("not loaded");
            return;
        }
    }
    float fade = 0.0f;
    bool white = false;
    switch (s.phase) {
        case Phase::kPlaying: {
            if (g_closes.exchange(0) > 0) {
                Sound("ui_close", false);
                Close("B");
                return;
            }
            // right stick: one note per push
            const float rx = g_rsX.load(), ry = g_rsY.load();
            const float mag = std::hypot(rx, ry);
            if (mag > 0.7f && !s.stickHeld) {
                s.stickHeld = true;
                QueueNote(std::abs(rx) > std::abs(ry) ? (rx > 0 ? '>' : '<') : (ry > 0 ? '^' : 'v'));
            } else if (mag < 0.35f) {
                s.stickHeld = false;
            }
            std::string notes;
            {
                std::lock_guard lock(g_inputMutex);
                notes.swap(g_pendingNotes);
            }
            const std::uint32_t known = itemmenu::LearnedSongs();
            for (char n : notes) {
                if (const char* snd = NoteSound(n)) Sound(snd, false);
                s.played.push_back(n);
                if (s.played.size() > 8) s.played.erase(0, s.played.size() - 8);
                for (std::size_t k = 0; k < g_songs.size(); ++k) {
                    const auto& sg = g_songs[k];
                    if (sg.notes.empty() || s.played.size() < sg.notes.size()) continue;
                    if (s.played.compare(s.played.size() - sg.notes.size(), sg.notes.size(), sg.notes) != 0) continue;
                    if (!((known >> sg.bit) & 1)) {
                        spdlog::info("ocarina: {} played, but Link hasn't learned it", sg.id);
                        continue;
                    }
                    s.song = static_cast<int>(k);
                    Sound("ui_success", false);
                    Sound(sg.sound, true);
                    SetPhase(Phase::kSong);
                    spdlog::info("ocarina: {} recognised", sg.id);
                    break;
                }
                if (s.phase == Phase::kSong) break;
            }
            break;
        }
        case Phase::kSong: {
            const auto& sg = g_songs[s.song];
            // the melody plays first; warp songs (17-21 s, orchestrated) warp a few seconds in, the music going on
            const float wait = sg.effect == "warp" ? 4.0f : std::min(sg.seconds, 6.5f) + 0.3f;
            if (PhaseT() >= wait) Effect(player, sg);
            break;
        }
        case Phase::kSunPanUp: {
            const float t = std::clamp(PhaseT() / 1.6f, 0.0f, 1.0f);
            const float e = t * t * (3.0f - 2.0f * t);
            g_lookActive = true;
            g_look = s.lookFrom + (-1.25f - s.lookFrom) * e;  // Skyrim look angle: negative = up
            if (t >= 1.0f) SetPhase(Phase::kSunWaitOpen);
            break;
        }
        case Phase::kSunWaitOpen: {
            auto* ui = RE::UI::GetSingleton();
            if (ui && !ui->IsMenuOpen(RE::SleepWaitMenu::MENU_NAME)) {
                if (!s.waitAsked) {
                    s.waitAsked = true;
                    RE::SleepWaitMenu::ToggleOpenMenu(false);  // Skyrim's own wait menu (not sleeping)
                }
                if (PhaseT() > 1.5f) {  // refused (enemies nearby, ...)
                    Say("You can't wait right now.");
                    spdlog::info("ocarina: Sun's Song: Skyrim wouldn't open its wait menu");
                    SetPhase(s.outdoors ? Phase::kSunPanDown : Phase::kDone);
                }
                break;
            }
            auto menu = ui ? ui->GetMenu(RE::SleepWaitMenu::MENU_NAME) : nullptr;
            if (menu && menu->uiMovie && menu->fxDelegate) {
                menu->uiMovie->SetVisible(false);  // the sky is the show
                RE::GFxValue hours(static_cast<double>(s.waitHours));
                menu->fxDelegate->Callback(menu->uiMovie.get(), "OK", &hours, 1);  // what the menu's OK does
                spdlog::info("ocarina: Sun's Song: waiting {} h", s.waitHours);
                SetPhase(Phase::kSunWaiting);
            }
            break;
        }
        case Phase::kSunWaiting: {
            auto* ui = RE::UI::GetSingleton();
            if (!ui || !ui->IsMenuOpen(RE::SleepWaitMenu::MENU_NAME) || PhaseT() > 40.0f) {
                if (ui && ui->IsMenuOpen(RE::SleepWaitMenu::MENU_NAME)) RE::SleepWaitMenu::ToggleOpenMenu(false);
                spdlog::info("ocarina: Sun's Song: wait over");
                SetPhase(s.outdoors ? Phase::kSunPanDown : Phase::kDone);
            }
            break;
        }
        case Phase::kSunPanDown: {
            const float t = std::clamp(PhaseT() / 1.4f, 0.0f, 1.0f);
            const float e = t * t * (3.0f - 2.0f * t);
            g_lookActive = true;
            g_look = -1.25f + (0.0f + 1.25f) * e;
            if (t >= 1.0f) {
                g_lookActive = false;
                SetPhase(Phase::kDone);
            }
            break;
        }
        case Phase::kWarpOut: {
            fade = std::clamp(PhaseT() / 0.9f, 0.0f, 1.0f);
            white = true;
            if (PhaseT() >= 1.0f) {
                if (auto* marker = FindMapMarker(g_songs[s.song].warp)) {
                    player->MoveTo(marker);
                    spdlog::info("ocarina: warped to {}", g_songs[s.song].warp);
                }
                SetPhase(Phase::kWarpIn);
                fade = 1.0f;
            }
            break;
        }
        case Phase::kWarpIn: {
            white = true;
            fade = 1.0f - std::clamp((PhaseT() - 1.2f) / 1.0f, 0.0f, 1.0f);  // hold white while the area loads
            if (PhaseT() >= 2.3f) SetPhase(Phase::kDone);
            break;
        }
        case Phase::kDone: {
            if (PhaseT() > 0.6f && NowNs() >= s.messageUntil) {
                Close("song done");
                return;
            }
            break;
        }
        default:
            break;
    }
    Publish(fade, white);
    g_ocarinaWanted = true;
}

// ---- render thread ----
struct Gpu {
    bool tried = false, failed = false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> tex;
} r;
constexpr RECT kParchment{0, 0, 1024, 436}, kFrame{0, 440, 160, 600}, kHead{0, 660, 48, 708}, kAGlyph{48, 660, 141, 753},
    kArrow{141, 660, 237, 756}, kRing{237, 660, 408, 831}, kWhite{408, 660, 416, 668};

RECT Emblem(int k) {
    const LONG x = 160 + (k % 7) * 107, y = 440 + (k / 7) * 107;
    return RECT{x, y, x + 107, y + 107};
}

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    if (r.failed) return;
    if (!r.tried) {
        r.tried = true;
        if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\hud\\ocarina.dds", nullptr, &r.tex))) {
            spdlog::warn("ocarina: textures\\oot\\hud\\ocarina.dds not loaded; no ocarina screen");
            r.failed = true;
            return;
        }
    }
    ootdialogue::EnsureLoaded(device);
    Snapshot sn;
    {
        std::lock_guard lock(g_mutex);
        if (!g_snap.show) return;
        sn = g_snap;
    }
    auto* tex = r.tex.Get();
    auto rect = [](float x, float y, float w, float h) {
        return RECT{static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h)};
    };
    const DirectX::XMVECTORF32 white{{{1, 1, 1, 1}}};
    const float sw = 0.52f * W, sh = sw * 436.0f / 1024.0f;
    const float sx = (W - sw) * 0.5f, sy = H * 0.96f - sh;
    if (sn.staff) {
        b.Draw(tex, rect(sx, sy, sw, sh), &kParchment, white);
        // five lines, low D at the bottom
        const float top = sy + sh * 0.28f, bottom = sy + sh * 0.74f, gap = (bottom - top) / 4.0f;
        const DirectX::XMVECTORF32 ink{{{0.30f * 0.55f, 0.22f * 0.55f, 0.12f * 0.55f, 0.55f}}};
        for (int k = 0; k < 5; ++k) b.Draw(tex, rect(sx + sw * 0.08f, top + k * gap - 1.0f, sw * 0.84f, 2.0f), &kWhite, ink);
        const float head = gap * 1.7f;
        for (std::size_t i = 0; i < sn.notes.size(); ++i) {
            const char n = sn.notes[i];
            const int line = n == 'A' ? 0 : n == 'v' ? 1 : n == '>' ? 2 : n == '<' ? 3 : 4;
            const float cx = sx + sw * (0.15f + 0.7f * (static_cast<float>(i) + 0.5f) / 8.0f);
            const float cy = bottom - line * gap;
            const bool isA = n == 'A';
            const float glow = sn.song >= 0 ? 0.5f + 0.5f * std::sin(sn.songT * 8.0f) : 0.0f;
            const DirectX::XMFLOAT3 col = isA ? DirectX::XMFLOAT3{0.35f, 0.55f, 1.0f} : DirectX::XMFLOAT3{1.0f, 0.85f, 0.25f};
            const DirectX::XMVECTORF32 c{{{col.x + glow * 0.3f, col.y + glow * 0.3f, col.z + glow * 0.3f, 1.0f}}};
            b.Draw(tex, rect(cx - head * 0.5f, cy - head * 0.5f, head, head), &kHead, c);
            if (isA) {
                b.Draw(tex, rect(cx - head * 0.4f, cy - head * 0.4f, head * 0.8f, head * 0.8f), &kAGlyph, white);
            } else {
                const float rot = n == 'v' ? 0.0f : n == '^' ? 3.14159265f : n == '<' ? 1.5707963f : -1.5707963f;
                const DirectX::XMVECTORF32 dark{{{0.25f, 0.18f, 0.05f, 1.0f}}};
                b.Draw(tex, DirectX::XMFLOAT2{cx, cy}, &kArrow, dark, rot, DirectX::XMFLOAT2{48.0f, 48.0f}, head * 0.75f / 96.0f);
            }
        }
    }
    // the song: its crest, title and caption over the staff
    if (sn.song >= 0) {
        const float a = std::clamp(sn.songT / 0.3f, 0.0f, 1.0f);
        const DirectX::XMVECTORF32 c{{{a, a, a, a}}};
        const float fs = 0.15f * H, fx = W * 0.5f, fy = sy - fs * 0.62f;
        const float ring = fs * (1.1f + 0.25f * std::fmod(sn.songT, 1.0f));
        const float ra = a * (1.0f - std::fmod(sn.songT, 1.0f));
        const DirectX::XMVECTORF32 rc{{{ra, ra * 0.9f, ra * 0.6f, ra}}};
        b.Draw(tex, rect(fx - ring * 0.5f, fy - ring * 0.5f, ring, ring), &kRing, rc);
        b.Draw(tex, rect(fx - fs * 0.5f, fy - fs * 0.5f, fs, fs), &kFrame, c);
        const RECT em = Emblem(sn.emblem);
        b.Draw(tex, rect(fx - fs * 0.33f, fy - fs * 0.33f, fs * 0.66f, fs * 0.66f), &em, c);
        if (const auto* nf = ootdialogue::r.name.get()) {
            const float ts = 0.036f * H / ootdialogue::kNamePx;
            const float w = ootdialogue::Measure(*nf, sn.title) * ts;
            ootdialogue::Text(b, *nf, sn.title, fx - w * 0.5f, sy + sh * 0.06f, ts, {1.0f, 0.93f, 0.67f, 1}, a);
        }
        if (const auto* tf = ootdialogue::r.text.get()) {
            const float ts = 0.022f * H / ootdialogue::kTextPx;
            const float w = ootdialogue::Measure(*tf, sn.caption) * ts;
            ootdialogue::Text(b, *tf, sn.caption, fx - w * 0.5f, sy + sh * 0.84f, ts, {0.25f, 0.18f, 0.08f, 1}, a);
        }
    }
    if (!sn.message.empty()) {
        if (const auto* tf = ootdialogue::r.text.get()) {
            const float ts = 0.026f * H / ootdialogue::kTextPx;
            const float w = ootdialogue::Measure(*tf, sn.message) * ts;
            ootdialogue::Text(b, *tf, sn.message, (W - w) * 0.5f, H * 0.62f, ts, {1, 1, 1, 1}, 1.0f);
        }
    }
    if (sn.fade > 0.0f) {
        const float v = sn.fadeWhite ? sn.fade : 0.0f;
        const DirectX::XMVECTORF32 c{{{v, v, v, sn.fade}}};
        b.Draw(tex, rect(0, 0, W, H), &kWhite, c);
    }
}

void DrawCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    try {
        Draw(b, device, W, H);
    } catch (...) {
        r.failed = true;
        spdlog::error("ocarina: drawing threw; ocarina screen off for this session");
    }
}

}  // namespace ootocarina
