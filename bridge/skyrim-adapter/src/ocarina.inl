// The ocarina, played in Skyrim. User, 2026-11-27: "start working on the songs, but with the sun song when the time of
// day changes make sure it activate it via the wait function and a blackscreen or perferably your own cutscene as
// instantly changing the time can be buggy in skyrim", "the cutscene can be as simple as panning up to the sky, it also
// wont need to play indoors". Included by plugin.cpp inside its anonymous namespace after scrub_shop.inl.
//
// Until 2026-11-28 it was opened by RT with the Ocarina put on Skyrim's RT from the item menu (itemmenu::RtIsOcarina,
// itemtools::g_openOcarina = ootocarina::Open; OoT's pad held while up). The Ocarina is out of the menu now: OoT plays
// it from its own d-pad left and PollOoTSong (below) does the song's effect; the Skyrim-side staff stays for Open().
// Notes: A = D (OoT's A), right stick or d-pad down/right/left/up = F/A/B/D (OoT's C buttons); B puts it away. The
// remake's own note sounds, song recordings and screen art (tools/export_ocarina.py -> Data\Sound\oot\ocarina,
// textures\oot\hud\ocarina.dds, SKSE\Plugins\OoTBridgeOcarina.json with the remake's song titles and captions). A song
// counts when the last notes played are its notes and Link knows it (itemmenu::LearnedSongs, the save's
// IsGet.Item_Melody_* flags); then its crest, title and caption show, the melody plays and its effect follows - the
// 2026-11-21 song plan (pre-passthrough chat):
//   Zelda's Lullaby -> Skyrim's Calm on hostile actors nearby      Epona's Song -> Epona to Link (child: calms animals)
//   Saria's Song    -> Clairvoyance                                Sun's Song   -> dawn/dusk through Skyrim's own wait;
//   Song of Time    -> the age switch (as F10 / the shrine)          outdoors behind a pan up to the sky; undead stagger
//   Song of Storms  -> thunderstorm, or clear skies if it rains    warp songs   -> map markers (JSON), not in combat
//
// Songs played on OoT's own ocarina (user, 2026-11-28: the passthrough uses OoT's UI and "the dpad function for the
// actual ocarina with animations"): the Longshot mod "OoTBridge Song Lock" (tools/make_song_lock.py) and the reader
// keep the song's effect out of OoT while following and tell us the song (items.h ootSong / ootSongSeq).
// PollOoTSong then runs the same song phases from kSong on, with OoT's tune, staff and animation as the show: no notes
// taken here, OoT's pad not held while the song plays (only for the Sun's Song's wait and a warp's fade), and our own
// recording only with OoTSongSound=1. INI [Ocarina] OoTSongs / OoTSongSound / OoTSongBanner.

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
// The song list (user, 2026-11-29: "like in oot when the song sheet menu is open i can pull up a sub menu to see the
// inputs for all the songs"): LS while the ocarina is out shows / hides every learned song with its notes as Xbox
// buttons. LS: the remake gives the left stick's click nothing to do, so OoT (which sees the pad too) ignores it.
constexpr std::uint32_t kSongListButton = 0x40;  // LS
std::atomic<bool> g_songList{false};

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
    bool fromOoT = false;    // played on OoT's ocarina (PollOoTSong), not here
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
    bool oot = false;      // OoT's ocarina (its note buttons, OoTNoteButtons), not the Skyrim-side one (A / d-pad)
    struct ListSong {
        std::wstring title;
        std::string notes;
        int emblem = 0;
    };
    bool songList = false;           // the song list is up
    std::vector<ListSong> list;      // the songs Link knows, in the remake's order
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

// OoT's ocarina is out (guest status kOcarinaOut: d-pad left; user, 2026-11-28: "ocarina still not being activated in
// skyrim when DPAD left is hit"): our ocarina screen comes up with it and goes when OoT puts it away; the song lock's
// song then fills the staff (PollOoTSong). OoT's notes themselves aren't known here (the remake's note buttons depend
// on its OcarinaKeyAssign option), so the staff stays empty until the song.
std::atomic<bool> g_ootOut{false};
void SetOoTOcarinaOut(bool out) { g_ootOut = out; }
bool InHands() { return g_ootOut.load() || s.phase != Phase::kClosed; }
// OoT's pad is held while our ocarina is out; for a song from OoT only through the Sun's Song and a warp (OoT is in
// its own song event meanwhile, and Link must move again as soon as it ends)
bool WantsPad() {
    if (s.phase == Phase::kClosed) return false;
    return !s.fromOoT || (s.phase != Phase::kPlaying && s.phase != Phase::kSong && s.phase != Phase::kDone);
}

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
    // OoT's own ocarina out: its note buttons (A/X/Y/L/R, set in Longshot 2026-11-28) are OoT's, so the bridge's own pad
    // handlers (lock-on, Navi's hint, the tools) don't see them meanwhile
    if (g_ootOut.load() && e->GetDevice() == RE::INPUT_DEVICE::kGamepad &&
        e->GetEventType() == RE::INPUT_EVENT_TYPE::kButton) {
        const auto* b = e->AsButtonEvent();
        if (b && b->IsDown() && b->GetIDCode() == kSongListButton) {
            g_songList = !g_songList.load();
            spdlog::info("ocarina: song list {}", g_songList.load() ? "shown" : "hidden");
            return true;
        }
        if (b && b->IsDown()) {
            // the note this button plays in OoT (OoTNoteButtons: low D, F, A, B, high D) -> our staff
            static std::array<std::uint32_t, 5> codes{};
            static bool parsed = false;
            if (!parsed) {
                parsed = true;
                const std::pair<const char*, std::uint32_t> names[] = {
                    {"A", 0x1000}, {"B", 0x2000}, {"X", 0x4000}, {"Y", 0x8000}, {"LB", 0x100}, {"RB", 0x200},
                    {"UP", 0x1}, {"DOWN", 0x2}, {"LEFT", 0x4}, {"RIGHT", 0x8}, {"LS", 0x40}, {"RS", 0x80}};
                std::string list = g_settings.ootNoteButtons;
                std::size_t k = 0, pos = 0;
                while (k < codes.size() && pos <= list.size()) {
                    const auto end = std::min(list.find(',', pos), list.size());
                    std::string tok = list.substr(pos, end - pos);
                    std::erase_if(tok, [](char c) { return c == ' '; });
                    std::transform(tok.begin(), tok.end(), tok.begin(), [](char c) { return static_cast<char>(std::toupper(c)); });
                    for (const auto& [n, code] : names) {
                        if (tok == n) codes[k] = code;
                    }
                    ++k;
                    pos = end + 1;
                }
                spdlog::info("ocarina: OoT's note buttons {} -> {:#x} {:#x} {:#x} {:#x} {:#x}", list, codes[0], codes[1],
                             codes[2], codes[3], codes[4]);
            }
            constexpr char kNotes[5] = {'A', 'v', '>', '<', '^'};  // low D, F, A, B, high D (N64: A, C-down/right/left/up)
            for (std::size_t k = 0; k < codes.size(); ++k) {
                if (codes[k] && b->GetIDCode() == codes[k]) QueueNote(kNotes[k]);
            }
        }
        return true;
    }
    if (s.phase == Phase::kClosed || s.fromOoT || e->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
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
        case kSongListButton: g_songList = !g_songList.load(); break;  // LS: the song list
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
        } else if (!eponahorse::Summon(player)) {  // Epona herself, and only her (src/epona_horse.inl, 2026-11-29)
            Say("No horse answers the call.");
            spdlog::info("ocarina: Epona's Song: no Epona (EponaSummon=0, or EponaBaseHorse is not a horse)");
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
    const bool banner = !s.fromOoT || g_settings.ootSongBanner;
    g_snap.show = true;
    g_snap.staff = banner && (s.phase == Phase::kPlaying || s.phase == Phase::kSong);
    g_snap.notes = s.played;
    g_snap.song = (banner && s.phase == Phase::kSong) ? s.song : -1;
    g_snap.songT = PhaseT();
    if (s.song >= 0) {
        g_snap.title = g_songs[s.song].title;
        g_snap.caption = g_songs[s.song].caption;
        g_snap.emblem = g_songs[s.song].emblem;
    }
    g_snap.message = NowNs() < s.messageUntil ? ootdialogue::Widen(s.message.c_str()) : std::wstring();
    g_snap.fade = fade;
    g_snap.fadeWhite = white;
    g_snap.oot = s.fromOoT || g_ootOut.load();
    g_snap.songList = g_songList.load() && s.phase == Phase::kPlaying;
    g_snap.list.clear();
    if (g_snap.songList) {
        const std::uint32_t known = itemmenu::LearnedSongs();
        for (const auto& sg : g_songs) {
            if ((known >> sg.bit) & 1) g_snap.list.push_back({sg.title, sg.notes, sg.emblem});
        }
    }
}

// A song OoT Link played on OoT's own ocarina under the song lock -> its effect here, from kSong on (the reader
// passes it on when OoT has recognised it, so our wait for the tune runs alongside OoT's replay of it).
void PollOoTSong(RE::PlayerCharacter* player, bool loaded) {
    static int lastSeq = -1;
    static int lastLock = -1;
    std::uint8_t seq = 0;
    int song = -1;
    bool lockOn = false;
    if (!itemmenu::OoTSong(seq, song, lockOn)) return;
    if (static_cast<int>(lockOn) != lastLock) {
        lastLock = lockOn;
        spdlog::info("ocarina: OoT's song lock {} (reader)", lockOn ? "on: OoT's songs come here" : "off");
    }
    if (lastSeq < 0 || seq == lastSeq) {  // the first look only learns the counter
        lastSeq = seq;
        return;
    }
    lastSeq = seq;
    if (!g_loaded) Load();
    int k = -1;
    for (std::size_t i = 0; i < g_songs.size(); ++i) {
        if (g_songs[i].bit == song) k = static_cast<int>(i);
    }
    const char* id = k >= 0 ? g_songs[k].id.c_str() : "?";
    if (!g_settings.ootSongs) {
        spdlog::info("ocarina: OoT played song {} ({}); OoTSongs=0, nothing here", song, id);
        return;
    }
    if (k < 0 || g_songs[k].effect.empty()) {
        spdlog::info("ocarina: OoT played song {} ({}); no effect here", song, id);
        return;
    }
    if (!player || !loaded || !g_engaged) {
        spdlog::info("ocarina: OoT played {}, but not following / not loaded; no effect here", id);
        return;
    }
    if (s.phase != Phase::kClosed && !(s.fromOoT && s.phase == Phase::kPlaying)) {  // our screen for OoT's: go on
        spdlog::info("ocarina: OoT played {} while a song is still going here; skipped", id);
        return;
    }
    const auto& sg = g_songs[k];
    s = State{};
    s.fromOoT = true;
    s.song = k;
    s.played = sg.notes.size() > 8 ? sg.notes.substr(sg.notes.size() - 8) : sg.notes;
    s.openNs = NowNs();
    SetPhase(Phase::kSong);
    if (g_settings.ootSongSound) {
        Sound("ui_success", false);
        Sound(sg.sound, true);
    }
    spdlog::info("ocarina: OoT played {} (song lock) -> {} here", sg.id, sg.effect);
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!itemtools::g_openOcarina) itemtools::g_openOcarina = &Open;
    PollOoTSong(player, loaded);
    // OoT's ocarina out / away -> our screen up / down (only the empty staff; a song moves on to kSong)
    {
        const bool out = g_ootOut.load();
        if (out && s.phase == Phase::kClosed && g_settings.ootSongs && g_settings.ootSongBanner && player && loaded &&
            g_engaged) {
            if (!g_loaded) Load();
            if (g_loadOk) {
                s = State{};
                s.fromOoT = true;
                s.openNs = NowNs();
                SetPhase(Phase::kPlaying);
                {
                    std::lock_guard lock(g_inputMutex);
                    g_pendingNotes.clear();
                }
                spdlog::info("ocarina: OoT's ocarina out (d-pad left): our screen up");
            }
        } else if (!out && s.fromOoT && s.phase == Phase::kPlaying) {
            Close("OoT put its ocarina away");
            return;
        }
    }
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
    if (s.phase == Phase::kClosed) {
        g_songList = false;  // the ocarina's away: the list goes with it
        return;
    }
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
            if (s.fromOoT) {
                // OoT's ocarina: OoT plays the notes (its own sound); they are mirrored onto the staff here, and a
                // learned song on them goes on here at once (OoT's song lock report then finds this song going and
                // is skipped; it is the only route when OoT doesn't get the notes)
                std::string notes;
                {
                    std::lock_guard lock(g_inputMutex);
                    notes.swap(g_pendingNotes);
                }
                const std::uint32_t known = itemmenu::LearnedSongs();
                for (char n : notes) {
                    // its note here too (2026-11-29: "ocarina inputs track but there is no audio in skyrim for it")
                    if (const char* snd = NoteSound(n)) Sound(snd, false);
                    s.played.push_back(n);
                    if (s.played.size() > 8) s.played.erase(0, s.played.size() - 8);
                    for (std::size_t k = 0; k < g_songs.size(); ++k) {
                        const auto& sg = g_songs[k];
                        if (sg.notes.empty() || s.played.size() < sg.notes.size() || !((known >> sg.bit) & 1)) continue;
                        if (s.played.compare(s.played.size() - sg.notes.size(), sg.notes.size(), sg.notes) != 0) continue;
                        if (!g_settings.ootSongs || sg.effect.empty()) continue;
                        s.song = static_cast<int>(k);
                        if (g_settings.ootSongSound) {
                            Sound("ui_success", false);
                            Sound(sg.sound, true);
                        }
                        SetPhase(Phase::kSong);
                        spdlog::info("ocarina: {} played on OoT's ocarina (its note buttons, seen here) -> {}", sg.id, sg.effect);
                        break;
                    }
                    if (s.phase == Phase::kSong) break;
                }
                break;
            }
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

// The Xbox button names of the five notes (low D, F, A, B, high D): OoT's ocarina by OoTNoteButtons, the Skyrim-side
// one A and the d-pad. Sprites "xbox <name>" in src/menu_ui.inl's menu.dds.
std::array<std::string, 5> NoteButtons(bool oot) {
    std::array<std::string, 5> keys{"A", "DOWN", "RIGHT", "LEFT", "UP"};
    if (!oot) return keys;
    const std::string& list = g_settings.ootNoteButtons;
    std::size_t k = 0, pos = 0;
    while (k < keys.size() && pos <= list.size()) {
        const auto end = std::min(list.find(',', pos), list.size());
        std::string tok = list.substr(pos, end - pos);
        std::erase_if(tok, [](char c) { return c == ' '; });
        std::transform(tok.begin(), tok.end(), tok.begin(), [](char c) { return static_cast<char>(std::toupper(c)); });
        if (!tok.empty()) keys[k] = tok;
        ++k;
        pos = end + 1;
    }
    return keys;
}
int NoteLine(char n) { return n == 'A' ? 0 : n == 'v' ? 1 : n == '>' ? 2 : n == '<' ? 3 : 4; }

// The song list: a dark panel over the upper screen, two columns of the songs Link knows - crest, title, notes.
void DrawSongList(DirectX::SpriteBatch& b, ID3D11Device* device, ID3D11ShaderResourceView* tex, const Snapshot& sn, float W,
                  float H, float sheetTop) {
    if (!menuui::EnsureArt(device)) return;
    const auto keys = NoteButtons(sn.oot);
    const float top = 0.08f * H, bottom = std::max(top + 0.3f * H, sheetTop - 0.02f * H);
    const float pw = std::min(W * 0.92f, 1.45f * H), px = (W - pw) * 0.5f;
    menuui::Put(b, menuui::gpu.sheet.Get(), menuui::S("white"), px, top, pw, bottom - top, menuui::Col(0.03f, 0.025f, 0.02f, 0.82f));
    const float titlePx = 0.034f * H;
    menuui::Text(b, L"Songs", W * 0.5f, top + 0.04f * H, titlePx);
    if (const RECT* deco = menuui::S("deco")) {
        const float dw = 0.6f * H;
        menuui::PutC(b, menuui::gpu.sheet.Get(), deco, W * 0.5f, top + 0.075f * H, dw, dw / menuui::Aspect(deco));
    }
    if (sn.list.empty()) {
        menuui::Text(b, L"Link hasn't learned any songs yet", W * 0.5f, (top + bottom) * 0.5f, 0.026f * H, 0,
                     {0.85f, 0.82f, 0.75f, 1});
        return;
    }
    const int perCol = std::max(1, static_cast<int>((sn.list.size() + 1) / 2));
    const float rowsTop = top + 0.1f * H, rowH = std::min(0.075f * H, (bottom - rowsTop - 0.015f * H) / perCol);
    const float colW = pw * 0.5f;
    const float emb = rowH * 0.82f, glyph = rowH * 0.5f;
    const DirectX::XMVECTORF32 white{{{1, 1, 1, 1}}};
    for (std::size_t i = 0; i < sn.list.size(); ++i) {
        const auto& song = sn.list[i];
        const int col = static_cast<int>(i) / perCol, row = static_cast<int>(i) % perCol;
        const float x0 = px + col * colW + colW * 0.04f, cy = rowsTop + row * rowH + rowH * 0.5f;
        const RECT em = Emblem(song.emblem);
        menuui::PutC(b, tex, &kFrame, x0 + emb * 0.5f, cy, emb, emb);
        menuui::PutC(b, tex, &em, x0 + emb * 0.5f, cy, emb * 0.66f, emb * 0.66f);
        menuui::Text(b, song.title, x0 + emb * 1.15f, cy - rowH * 0.2f, rowH * 0.34f, -1, {1.0f, 0.93f, 0.67f, 1});
        float gx = x0 + emb * 1.15f + glyph * 0.5f;
        for (char n : song.notes) {
            menuui::Spr(b, "xbox " + keys[NoteLine(n)], gx, cy + rowH * 0.2f, glyph, glyph, white);
            gx += glyph * 1.05f;
        }
    }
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
    // 2026-11-29, user: "the ocarina song sheet menu should be a bit smaller and lower on the screen so i can actually see
    // link playing it": 0.52 of the width (~1000 px at 1080p, top at mid-screen) -> 0.62 of the height, at the bottom edge
    const float sw = 0.62f * H, sh = sw * 436.0f / 1024.0f;
    const float sx = (W - sw) * 0.5f, sy = H * 0.99f - sh;
    if (sn.staff) {
        b.Draw(tex, rect(sx, sy, sw, sh), &kParchment, white);
        // five lines, low D at the bottom
        const float top = sy + sh * 0.28f, bottom = sy + sh * 0.74f, gap = (bottom - top) / 4.0f;
        const DirectX::XMVECTORF32 ink{{{0.30f * 0.55f, 0.22f * 0.55f, 0.12f * 0.55f, 0.55f}}};
        for (int k = 0; k < 5; ++k) b.Draw(tex, rect(sx + sw * 0.08f, top + k * gap - 1.0f, sw * 0.84f, 2.0f), &kWhite, ink);
        // each note as the Xbox button that plays it (user, 2026-11-29: the sheet "should show the xbox controller
        // buttons pressed", not OoT's C arrows): OoT's ocarina by OoTNoteButtons (low D, F, A, B, high D), the
        // Skyrim-side one A and the d-pad; sprites from src/menu_ui.inl's menu.dds (tools/make_oot_menu.py)
        const float head = gap * 1.9f;
        std::array<std::string, 5> keys{"A", "DOWN", "RIGHT", "LEFT", "UP"};
        if (sn.oot) {
            std::string list = g_settings.ootNoteButtons;
            std::size_t k = 0, pos = 0;
            while (k < keys.size() && pos <= list.size()) {
                const auto end = std::min(list.find(',', pos), list.size());
                std::string tok = list.substr(pos, end - pos);
                std::erase_if(tok, [](char c) { return c == ' '; });
                std::transform(tok.begin(), tok.end(), tok.begin(), [](char c) { return static_cast<char>(std::toupper(c)); });
                if (!tok.empty()) keys[k] = tok;
                ++k;
                pos = end + 1;
            }
        }
        const bool art = menuui::EnsureArt(device);
        // the song list's button, bottom right of the sheet: "(LS) Songs"
        if (art && sn.song < 0) {
            const float g = 0.03f * H, hx = sx + sw * 0.9f, hy = sy + sh * 0.88f;
            menuui::Text(b, L"Songs", hx - g * 0.75f, hy, 0.02f * H, 1, {0.25f, 0.18f, 0.08f, 1});
            menuui::Spr(b, "xbox LS", hx, hy, g, g);
        }
        for (std::size_t i = 0; i < sn.notes.size(); ++i) {
            const char n = sn.notes[i];
            const int line = n == 'A' ? 0 : n == 'v' ? 1 : n == '>' ? 2 : n == '<' ? 3 : 4;
            const float cx = sx + sw * (0.15f + 0.7f * (static_cast<float>(i) + 0.5f) / 8.0f);
            const float cy = bottom - line * gap;
            const float glow = sn.song >= 0 ? 0.5f + 0.5f * std::sin(sn.songT * 8.0f) : 0.0f;
            if (art && menuui::S("xbox " + keys[line])) {
                const float g = 1.0f + 0.25f * glow;  // the song's notes pulse
                menuui::Spr(b, "xbox " + keys[line], cx, cy, head * g, head * g);
                continue;
            }
            // no menu art: OoT's own note heads and arrows, as before
            const bool isA = n == 'A';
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
    if (sn.songList) DrawSongList(b, device, tex, sn, W, H, sy);
    // the song: its crest, title and caption over the staff
    if (sn.song >= 0) {
        const float a = std::clamp(sn.songT / 0.3f, 0.0f, 1.0f);
        const DirectX::XMVECTORF32 c{{{a, a, a, a}}};
        const float fs = 0.1f * H, fx = W * 0.5f, fy = sy - fs * 0.62f;
        const float ring = fs * (1.1f + 0.25f * std::fmod(sn.songT, 1.0f));
        const float ra = a * (1.0f - std::fmod(sn.songT, 1.0f));
        const DirectX::XMVECTORF32 rc{{{ra, ra * 0.9f, ra * 0.6f, ra}}};
        b.Draw(tex, rect(fx - ring * 0.5f, fy - ring * 0.5f, ring, ring), &kRing, rc);
        b.Draw(tex, rect(fx - fs * 0.5f, fy - fs * 0.5f, fs, fs), &kFrame, c);
        const RECT em = Emblem(sn.emblem);
        b.Draw(tex, rect(fx - fs * 0.33f, fy - fs * 0.33f, fs * 0.66f, fs * 0.66f), &em, c);
        if (const auto* nf = ootdialogue::r.name.get()) {
            const float ts = 0.028f * H / ootdialogue::kNamePx;
            const float w = ootdialogue::Measure(*nf, sn.title) * ts;
            ootdialogue::Text(b, *nf, sn.title, fx - w * 0.5f, sy + sh * 0.06f, ts, {1.0f, 0.93f, 0.67f, 1}, a);
        }
        if (const auto* tf = ootdialogue::r.text.get()) {
            const float ts = 0.017f * H / ootdialogue::kTextPx;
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
