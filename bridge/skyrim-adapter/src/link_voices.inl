// Link's combat voice (user, 2026-11-25: "add in links combat voicelines, like his hyaats and sounds when he gets
// hit"). Included by plugin.cpp inside its anonymous namespace, before MainThreadTick. Follow mode only.
//
// Clips: the remake's own adult Link voice (tools/make_link_voices.py -> Data\Sound\oot\link\*.wav) and the list
// SKSE\Plugins\OoTBridgeVoices.txt ("event=clip,clip,..."). Events: slash / slash_big / spin / jump when OoT's swing
// starts (UpdateSwingAttacks), hurt_small / hurt / hurt_big when Skyrim's health drops (by the share of max health
// lost), death when the Skyrim character dies. One mouth: a new line stops the one still playing. A clip is never
// picked twice in a row.
//
// Played through Skyrim's own audio (BSAudioManager::GetSoundHandleByFile), following the player, so Skyrim's volume
// settings apply; the resource path form that works is found on the first play and kept. If none works, Windows'
// PlaySound plays the file directly (no volume control) and the log says so.

struct VoiceSet {
    std::vector<std::string> clips;
    int last = -1;
};
std::unordered_map<std::string, VoiceSet> g_voices;
bool g_voicesLoaded = false;
RE::BSSoundHandle g_voiceHandle;
// Which path form Skyrim's audio plays: candidates 0-2 are tried in turn; a form counts once a clip played through it
// is still playing 150 ms later (a path Skyrim can't find may still give a handle that "plays" silence). 3 = none
// worked: Windows PlaySound.
int g_voicePathForm = 0;
bool g_voiceVerified = false;
Clock::time_point g_voiceStartedAt{};
Clock::time_point g_lastVoiceAt{};  // any line (UpdateMoveVoices leaves a jump attack's own shout alone)

void LoadVoices() {
    if (g_voicesLoaded) return;
    g_voicesLoaded = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeVoices.txt");
    std::string line;
    int clips = 0;
    while (f && std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        auto& set = g_voices[line.substr(0, eq)];
        std::stringstream list(line.substr(eq + 1));
        std::string clip;
        while (std::getline(list, clip, ',')) {
            if (!clip.empty()) {
                set.clips.push_back(clip);
                ++clips;
            }
        }
    }
    spdlog::info("voices: {} events, {} clips{}", g_voices.size(), clips,
                 clips ? "" : " (SKSE\\Plugins\\OoTBridgeVoices.txt missing or empty: Link stays silent)");
}

bool TrySkyrimSound(const std::string& path, RE::PlayerCharacter* player) {
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!audio) return false;
    RE::BSResource::ID id;
    id.GenerateFromPath(path.c_str());
    RE::BSSoundHandle h;
    audio->GetSoundHandleByFile(h, id, 0x1A, 128);
    if (!h.IsValid()) return false;
    h.SetVolume(g_settings.voiceVolume * sneak::VoiceScale());  // quieter while sneaking
    if (auto* node = player ? player->Get3D() : nullptr) h.SetObjectToFollow(node);
    if (!h.Play()) return false;
    g_voiceHandle = h;
    return true;
}

void PlayLinkVoice(const char* event) {
    if (!g_settings.linkVoices) return;
    LoadVoices();
    // child Link only ever uses his own voice (tools/make_link_voices.py gives every event a child_ stand-in)
    auto it = g_voices.find(g_linkChild ? std::string("child_") + event : std::string(event));
    if (it == g_voices.end() || it->second.clips.empty()) return;
    g_lastVoiceAt = Clock::now();
    auto& set = it->second;
    static std::mt19937 rng{std::random_device{}()};
    int pick = static_cast<int>(rng() % set.clips.size());
    if (set.clips.size() > 1 && pick == set.last) pick = (pick + 1) % static_cast<int>(set.clips.size());
    set.last = pick;
    const std::string& clip = set.clips[pick];
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (g_voiceHandle.IsValid()) g_voiceHandle.Stop();  // one mouth
    const std::string forms[3] = {std::format("Sound\\oot\\link\\{}.wav", clip), std::format("oot\\link\\{}.wav", clip),
                                  std::format("Data\\Sound\\oot\\link\\{}.wav", clip)};
    while (g_voicePathForm < 3) {
        if (TrySkyrimSound(forms[g_voicePathForm], player)) {
            if (!g_voiceVerified) g_voiceStartedAt = Clock::now();  // checked by UpdateVoices
            return;
        }
        if (g_voiceVerified) return;  // a known-good form failed once: skip this line, keep the form
        spdlog::info("voices: Skyrim's audio gave no sound for \"{}\"", forms[g_voicePathForm]);
        ++g_voicePathForm;
    }
    if (!g_voiceVerified) {
        g_voiceVerified = true;
        spdlog::warn("voices: Skyrim's audio played none of the path forms; using Windows PlaySound (no volume control)");
    }
    const std::wstring file = std::wstring(L"Data\\Sound\\oot\\link\\") + std::wstring(clip.begin(), clip.end()) + L".wav";
    ::PlaySoundW(file.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
}

// Movement voices (user, 2026-11-26: Link "didnt make any sounds when jumping or anything non combat related").
// From OoT Link's height (GuestState::linkPos.y, metres) per guest frame:
//  - a jump: the vertical speed leaps up within a frame (>= 2 m/s more, from not rising) and then falls off under
//    gravity while Link is still above his take-off height. A step up (one-frame snap, then flat) or a slope (steady
//    climb) is not a jump. Z-targeted, a sideways hop is "sidestep", a backward one "backflip"; else "hop". Skipped if
//    a line just played (a jump attack has its own shout).
//  - a long drop: falling for 0.9 s screams ("fall"); landing after falling 0.75 s or more says "land_hard".
//  - the ledge mantle (src/mantle_core.inl): "climb" as Link jumps up to a tall ledge, "climb_top" as he pulls up.
void UpdateMoveVoices(const ootbridge::GuestState& guest) {
    namespace gs = ootbridge::guest_status;
    static bool known = false;
    static std::uint64_t lastTick = 0, lastClimbs = 0;
    static int lastPhase = -1;
    static double lastT = 0.0, impulseAt = -1.0, fallStart = -1.0;
    static float lastX = 0, lastY = 0, lastZ = 0, vy = 0, takeoffY = 0, peakVy = 0, hopX = 0, hopZ = 0;
    static bool screamed = false;
    static int logged = 0;
    const bool ok = g_settings.linkVoices && g_engaged && (guest.status & gs::kLinkFound) &&
                    !(guest.status & (gs::kInEvent | gs::kLoading));
    if (!ok) {
        known = false;
        return;
    }
    if (guest.tick == lastTick) return;
    lastTick = guest.tick;
    const float x = guest.linkPos.x, y = guest.linkPos.y, z = guest.linkPos.z;
    const double t = guest.time;
    if (!known || t - lastT > 0.25 || t <= lastT || std::abs(y - lastY) > 3.0f) {
        known = true;
        lastT = t;
        lastX = x, lastY = y, lastZ = z;
        vy = 0.0f;
        impulseAt = fallStart = -1.0;
        screamed = false;
        lastClimbs = g_mantle.climbs;
        lastPhase = g_mantle.phase;
        return;
    }
    // the mantle
    if (g_mantle.climbs != lastClimbs) {
        lastClimbs = g_mantle.climbs;
        lastPhase = g_mantle.phase;
        PlayLinkVoice(g_mantle.phase == 0 ? "climb" : "climb_top");
        spdlog::info("voices: {} (mantle)", g_mantle.phase == 0 ? "climb" : "climb_top");
    } else if (g_mantle.active && lastPhase == 0 && g_mantle.phase == 1) {
        lastPhase = 1;
        PlayLinkVoice("climb_top");
    }
    const float dt = static_cast<float>(t - lastT);
    const float newVy = (y - lastY) / dt, prevVy = vy;
    const float vx = (x - lastX) / dt, vz = (z - lastZ) / dt;
    const float prevY = lastY;
    lastT = t;
    lastX = x, lastY = y, lastZ = z;
    vy = newVy;
    const bool climbing = g_mantle.active;
    // a jump
    if (impulseAt < 0.0) {
        if (!climbing && newVy - prevVy >= 2.0f && newVy >= 1.5f && prevVy < 1.0f) {
            impulseAt = t;
            takeoffY = prevY;
            peakVy = newVy;
            hopX = vx, hopZ = vz;
        }
    } else {
        peakVy = std::max(peakVy, newVy);
        const float up = y - takeoffY;
        if (newVy > 0.0f && peakVy - newVy >= 0.5f && up >= 0.08f) {
            impulseAt = -1.0;
            const char* event = "hop";
            const float speed = std::hypot(hopX, hopZ);
            if (g_lock.active && speed > 0.5f) {
                const float f = guest.linkFacing;
                const float fwd = hopX * std::sin(f) + hopZ * std::cos(f);
                const float side = hopX * std::cos(f) - hopZ * std::sin(f);
                event = fwd < -0.5f * speed ? "backflip" : std::abs(side) > std::abs(fwd) ? "sidestep" : "hop";
            }
            if (Clock::now() - g_lastVoiceAt > std::chrono::milliseconds(400)) {
                PlayLinkVoice(event);
                if (logged++ < 40) spdlog::info("voices: {} (take-off {:.1f} m/s up, {:.1f} m/s across)", event, peakVy, speed);
            }
        } else if (t - impulseAt > 0.35 || (newVy <= 0.0f && up < 0.08f)) {
            if (logged++ < 40) spdlog::info("voices: rise of {:.1f} m/s was not a jump (step or slope)", peakVy);
            impulseAt = -1.0;
        }
    }
    // a long drop
    if (newVy < -1.0f && !climbing) {
        if (fallStart < 0.0) fallStart = t;
        if (!screamed && t - fallStart > 0.9) {
            screamed = true;
            PlayLinkVoice("fall");
            spdlog::info("voices: fall");
        }
    } else if (newVy > -0.3f && fallStart >= 0.0) {
        const double fell = t - fallStart;
        fallStart = -1.0;
        screamed = false;
        if (fell >= 0.75 && !climbing) {
            PlayLinkVoice("land_hard");
            spdlog::info("voices: land_hard (fell {:.2f} s)", fell);
        }
    }
}

// The Skyrim character's own grunts (attack, power attack, hit, death are dialogue in its voice type): while
// following, its base gets a voice type no dialogue line is written for. Created once at runtime (never saved: it is
// put back on every save and load, and whenever follow is off).
RE::BGSVoiceType* g_savedVoiceType = nullptr;
bool g_voiceTypeSwapped = false;

RE::BGSVoiceType* SilentVoiceType() {
    static RE::BGSVoiceType* silent = [] {
        auto* factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::BGSVoiceType>();
        auto* v = factory ? factory->Create() : nullptr;
        if (v) v->SetFormEditorID("OoTBridgeSilentVoice");
        spdlog::info("voices: silent voice type for the Skyrim character {}", v ? "made" : "NOT made");
        return v;
    }();
    return silent;
}

void RestorePlayerVoice(const char* why) {
    if (!g_voiceTypeSwapped) return;
    g_voiceTypeSwapped = false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (auto* base = player ? player->GetActorBase() : nullptr) base->voiceType = g_savedVoiceType;
    spdlog::info("voices: the Skyrim character's own voice is back ({})", why);
}

void UpdatePlayerVoiceMute(RE::PlayerCharacter* player, bool loaded) {
    const bool want = g_settings.muteSkyrimVoice && g_settings.linkVoices && player && loaded && g_followWanted;
    if (!want) {
        RestorePlayerVoice("follow off");
        return;
    }
    auto* base = player->GetActorBase();
    auto* silent = SilentVoiceType();
    if (!base || !silent || base->voiceType == silent) return;
    g_savedVoiceType = base->voiceType;  // also when something else changed it meanwhile (race menu)
    base->voiceType = silent;
    if (!g_voiceTypeSwapped) spdlog::info("voices: the Skyrim character's own voice is muted while following");
    g_voiceTypeSwapped = true;
}

// The Skyrim character's spoken sounds stopped while following (user, 2026-11-27: "when taking damage, link still has
// base skyrim voicelines and not his own" - with the silent voice type above in place; the player's grunts evidently
// don't come from its base's voice type). Its high process plays dialogue through soundHandles[2]: any that plays is
// stopped, except for 4 s after a Thu'um on RT (thuum_menu.inl sets g_thuumAtNs: the shout itself is spoken).
std::atomic<std::int64_t> g_thuumAtNs{0};

void StopSkyrimGrunts(RE::PlayerCharacter* player) {
    if (!player || !g_engaged || !g_settings.muteSkyrimVoice || !g_settings.linkVoices) return;
    if (NowNs() - g_thuumAtNs.load() < 4000000000LL) return;
    auto* proc = player->GetActorRuntimeData().currentProcess;
    auto* high = proc ? proc->high : nullptr;
    if (!high) return;
    static int logged = 0;
    for (auto& h : high->soundHandles) {
        if (h.IsValid() && h.IsPlaying()) {
            h.Stop();
            if (logged++ < 20) spdlog::info("voices: a Skyrim grunt of the player stopped");
        }
    }
}

// Hurt and death voices, from Skyrim's health. Runs every tick; acts only while follow mode is wanted.
void UpdateVoices(RE::PlayerCharacter* player, bool loaded) {
    if (loaded) StopSkyrimGrunts(player);
    static float lastHealth = -1.0f;
    static bool wasDead = false;
    static Clock::time_point lastHurt{};
    if (!g_voiceVerified && g_voicePathForm < 3 && g_voiceStartedAt.time_since_epoch().count() != 0 &&
        Clock::now() - g_voiceStartedAt > std::chrono::milliseconds(150)) {
        g_voiceStartedAt = {};
        if (g_voiceHandle.IsPlaying()) {
            g_voiceVerified = true;
            spdlog::info("voices: Skyrim's audio plays them (path form {})", g_voicePathForm);
        } else {
            spdlog::info("voices: path form {} gave a handle but no playing sound; trying the next", g_voicePathForm);
            ++g_voicePathForm;
        }
    }
    if (!player || !loaded || !g_settings.linkVoices) {
        lastHealth = -1.0f;
        return;
    }
    const bool dead = player->IsDead();
    if (dead && !wasDead && g_followWanted) {
        PlayLinkVoice("death");
        spdlog::info("voices: death");
    }
    wasDead = dead;
    const float cur = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    const float max = std::max(1.0f, player->GetActorValueMax(RE::ActorValue::kHealth));
    const float drop = lastHealth >= 0.0f ? lastHealth - cur : 0.0f;
    lastHealth = cur;
    if (!g_engaged || dead || drop < 1.0f) return;
    const auto now = Clock::now();
    if (now - lastHurt < std::chrono::milliseconds(400)) return;
    lastHurt = now;
    const float share = drop / max;
    const char* event = share < 0.06f ? "hurt_small" : share < 0.18f ? "hurt" : "hurt_big";
    PlayLinkVoice(event);
    static int logged = 0;
    if (logged++ < 30) spdlog::info("voices: {} (lost {:.0f} of {:.0f} health)", event, drop, max);
}
