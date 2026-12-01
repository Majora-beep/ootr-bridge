// ---- FreeClimb (BotW-style climbing) with follow mode ---------------------------------------------------------------
// User, 2026-11-29: "i just added the freeclimb mod, now its manadtory this mod is compatible with everything as it adds
// botw style climbing which is something i would really like to work with oot bridge, you could even take the climbing
// animation that link uses in oot and make it compatible with this mod".
// Included by plugin.cpp after parkour_compat.inl (needs CastIgnoringActors, MantleCancel, MantleSize, g_followPos,
// g_fall, SetMovementControls). Link's model on the wall is freeclimb_pose.inl's.
//
// What FreeClimb 0.5.0 is (read from FreeClimb.dll's strings and imports, FreeClimb.ini and its animation pack; no
// source shipped, no game run yet):
//  - An SKSE plugin with no API (it exports only SKSEPlugin_*). It takes the player's character controller (gravity off
//    on the wall; "restored gravity" when it lets go), moves the player itself and poses Skyrim's skeleton with its own
//    pose layer from meshes\actors\character\animations\FreeClimb\pack.json: one HKX clip per slot - hang, up, down,
//    left, right, reach, hopUp/Left/Right, kick*, runUp/Left/Right/Diagonal* (wall run), jumpCatch, ledgeCatch,
//    contextMantle (over the top), drop, dropBack, backFlipOut...
//  - Getting on: jump at a wall (JumpToAttach=1) or its chord (keyboard W/A/D + Space, pad LB + Y). On the wall the
//    stick / WASD climb, Y hops, LB runs, B drops. The keyboard is read with GetAsyncKeyState, and its input pauses
//    while Skyrim is not the foreground window.
//  - It won't start while a weapon is drawn, sneaking, swimming, mounted, SkyParkour runs, in a synced or
//    animation-driven move, with movement controls off, below RequiredToGrab stamina...
//
// Follow mode made it impossible and would fight it: follow pins the player every frame (FreeClimb's moves undone),
// refuses Skyrim's Jump and movement input, and OoT owns the pad. Now:
//  - Whenever FreeClimb holds the player (however it got there), follow pauses like on a chair: no SetPosition or
//    heading, Skyrim's movement input accepted, and Skyrim takes the controller (OoT's input is held by the reader, so
//    Link stands still in OoT). The stick, Y, LB and B are FreeClimb's. When it lets go (on top, or dropped and landed)
//    follow carries on from where it left the player and the pad goes back to OoT.
//  - BotW's "run at a wall and climb": a follow step refused by a wall the bridge's own mantle can't take (the mantle
//    comes first: a ledge within its reach still gets OoT's mantle clips), met head-on, near vertical and still a wall
//    at 1.8 m, stops Link there. Pushing FreeClimbPushSeconds, or jumping in OoT, hands him over: follow pauses, Link
//    faces the wall and Skyrim's own Jump is pressed through its JumpHandler, which FreeClimb's JumpToAttach catches.
//    No catch within FreeClimbCatchSeconds (FreeClimb refused it: stamina, surface...) and follow resumes; that wall
//    is left alone for 3 s.
//  - Detecting "on the wall" without an API: the controller's gravity (FreeClimb zeroes it), and FreeClimb's log
//    (SKSE\FreeClimb.log): "Motion a -> b" lines name its slot, "Released: why" ends a climb. The log also gives the
//    pose its motion when FreeClimb writes those lines; otherwise the motion is read from how it moves the player.

namespace freeclimb {

struct Config {
    bool follow = true;            // FreeClimbFollow: walls follow can't mantle hand Link over to FreeClimb
    float pushSeconds = 0.25f;     // FreeClimbPushSeconds: pushing into such a wall this long starts the climb
    float catchSeconds = 2.5f;     // FreeClimbCatchSeconds: how long Link waits at the wall for Y / LB+Y
    bool ootClips = true;          // FreeClimbOoTClips: Link's model plays the remake's Wall_Climb clips on the wall
    float wallOffset = 0.0f;       // FreeClimbWallOffset: extra units toward the wall (+) / away (-) for Link's model
    bool autoWallGap = true;       // FreeClimbAutoWallGap: Link's hands put on the wall (measured each frame)
    float fastSpeed = 220.0f;      // FreeClimbFastSpeed: units/s along the wall from which the Move_Fast clips play
    float hopSpeed = 480.0f;       // FreeClimbHopSpeed: units/s along the wall from which a move counts as a hop
    float clipRate = 1.0f;         // FreeClimbClipRate: the climb clips' speed at FreeClimb's full climbing speed (1 = their own)
    bool autoGrab = true;          // FreeClimbAutoGrab: the bridge presses FreeClimb's keyboard chord at the wall
    bool hook = true;              // FreeClimbHook: hooked onto a bare wall, Link is held there for FreeClimb to take
    float hookSeconds = 2.0f;      // FreeClimbHookSeconds: how long he's held at the claw before dropping as before
} g_cfg;

float Secs(Clock::duration d) { return std::chrono::duration<float>(d).count(); }

bool ParseKey(const std::string& key, const std::string& value) {
    if (key == "FreeClimbFollow") {
        g_cfg.follow = std::stoi(value) != 0;
    } else if (key == "FreeClimbPushSeconds") {
        g_cfg.pushSeconds = std::clamp(std::stof(value), 0.0f, 3.0f);
    } else if (key == "FreeClimbCatchSeconds") {
        g_cfg.catchSeconds = std::clamp(std::stof(value), 0.3f, 5.0f);
    } else if (key == "FreeClimbOoTClips") {
        g_cfg.ootClips = std::stoi(value) != 0;
    } else if (key == "FreeClimbWallOffset") {
        g_cfg.wallOffset = std::clamp(std::stof(value), -100.0f, 100.0f);
    } else if (key == "FreeClimbAutoWallGap") {
        g_cfg.autoWallGap = std::stoi(value) != 0;
    } else if (key == "FreeClimbFastSpeed") {
        g_cfg.fastSpeed = std::clamp(std::stof(value), 20.0f, 2000.0f);
    } else if (key == "FreeClimbHopSpeed") {
        g_cfg.hopSpeed = std::clamp(std::stof(value), 50.0f, 5000.0f);
    } else if (key == "FreeClimbClipRate") {
        g_cfg.clipRate = std::clamp(std::stof(value), 0.1f, 5.0f);
    } else if (key == "FreeClimbAutoGrab") {
        g_cfg.autoGrab = std::stoi(value) != 0;
    } else if (key == "FreeClimbHook") {
        g_cfg.hook = std::stoi(value) != 0;
    } else if (key == "FreeClimbHookSeconds") {
        g_cfg.hookSeconds = std::clamp(std::stof(value), 0.3f, 10.0f);
    } else {
        return false;
    }
    return true;
}

struct State {
    bool loaded = false;          // FreeClimb.dll is loaded and its FreeClimb.ini has Enabled=1
    bool jumpToAttach = true;     // its JumpToAttach (what the handover's jump relies on)
    float maxNormalZ = 0.70f;     // its [Detection] MaxNormalZ: steeper surfaces only
    float requiredStamina = 12.0f;
    // its [Movement] speeds (units/s): the climb clips play at their own rate at these (freeclimb_pose.inl)
    float upSpeed = 100.0f, downSpeed = 78.0f, sideSpeed = 82.0f, runSpeed = 379.5f, diagRun = 1.15f;
    bool staminaOn = true;
    // on the wall
    bool attached = false;        // FreeClimb holds the player now
    bool gravityOff = false;
    int gravityFrames = 0;
    Clock::time_point gravityBackAt{}, attachedAt{}, zeroSince{};
    bool logAttached = false;     // its log: a Motion line since the last Released
    bool traversalKeyboard = false;  // its "Traversal input: keyboard" (grabbed with the keyboard chord)
    bool logLive = false;         // its log could be opened: its attach / release lines decide "on the wall"
    int rejectsThis = 0;          // its "Climb entry rejected" lines since this handover
    float rejectT = 0.0f;         // seconds into the handover of the first one
    std::string rejectWhy;
    std::string slot;             // its log's current motion slot ("" = not known)
    Clock::time_point slotAt{};
    std::uint64_t motionLines = 0;
    // the handover from follow
    bool handoff = false;         // follow is paused for FreeClimb (catching or climbing)
    bool caught = false;          // FreeClimb has the player (since this handover)
    bool jumped = false;
    bool jumpChecked = false;
    Clock::time_point handoffAt{}, releasedAt{}, cooldownUntil{};
    float pushTime = 0.0f;
    float wallHeading = 0.0f;     // facing into the wall handed over
    int chordStage = 0;           // FreeClimbAutoGrab's key presses this handover (ChordTick)
    Clock::time_point chordUpAt{};  // when those keys were last let go
    bool keysDown = false;
    // from the hookshot (item_tools.inl PullTick): held at the claw while FreeClimb gets its chance
    bool hook = false;
    RE::NiPoint3 holdPos{};
    int hookResult = -1;          // the last hook handover: 1 FreeClimb took him, 0 it didn't, -1 none
    std::string padChord = "LB+Y";  // FreeClimb.ini [Gamepad] Entry (shown while he hangs)
    Clock::time_point pushSeen{};
    Clock::time_point refusedLogAt{};
    int relayLines = 0;           // FreeClimb log lines copied into this log during a handover
    std::uint64_t climbs = 0, handoffs = 0, misses = 0;
    // its motion along the wall, for the pose (units/s, eased; and this frame's own step)
    RE::NiPoint3 lastPos{};
    bool lastValid = false;
    Clock::time_point lastAt{};
    float vUp = 0.0f, vSide = 0.0f, vIn = 0.0f;
    float stepUp = 0.0f, stepSide = 0.0f;  // this frame (units)
    float wallDist = -1.0f;                // actor origin to the wall in front (units), -1 = none
} g;

void LoadChord(const std::string& ini);  // with the grab, below

// ---- FreeClimb's log ----
struct LogTail {
    bool init = false, missing = false;
    std::filesystem::path path;
    std::uint64_t off = 0;
    std::string partial;
    Clock::time_point next{};
} g_log;

void OnLogLine(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
    const auto now = Clock::now();
    if (const auto m = line.find("Motion "); m != std::string_view::npos) {
        if (const auto a = line.find(" -> ", m); a != std::string_view::npos) {
            std::string slot(line.substr(a + 4));
            while (!slot.empty() && !std::isalnum(static_cast<unsigned char>(slot.back()))) slot.pop_back();
            if (g.motionLines++ == 0) spdlog::info("freeclimb: its log names its motions (first: {}); the pose follows them", slot);
            g.slot = slot;
            g.slotAt = now;
            g.logAttached = slot != "0";  // "-> 0": no motion, off the wall
        }
    }
    // its pose layer binding to the player (PoseRuntime::attach) = on the wall; its pose release = off
    if (line.find("Character rig attached") != std::string_view::npos) {
        g.logAttached = true;
        g.slotAt = now;
        spdlog::info("freeclimb: its log: on the wall");
    }
    if (line.find("Pose release:") != std::string_view::npos) g.logAttached = false;
    if (const auto r = line.find("Traversal input: "); r != std::string_view::npos) {
        g.traversalKeyboard = line.substr(r + 17).rfind("keyboard", 0) == 0;
        spdlog::info("freeclimb: it climbs on {} input{}", g.traversalKeyboard ? "keyboard" : "gamepad",
                     g.traversalKeyboard ? " - the bridge passes the pad on as its keys (stick WASD, Y Space, LB Shift)" : "");
    }
    if (const auto r = line.find("Climb entry rejected: "); r != std::string_view::npos && g.handoff && !g.caught) {
        std::string why(line.substr(r + 22, 60));
        why = why.substr(0, why.find(';'));
        if (g.rejectsThis++ == 0) g.rejectT = Secs(now - g.handoffAt);
        g.rejectWhy = why;
        spdlog::info("freeclimb: FreeClimb refused the grab ({}), try {}", why, g.rejectsThis);
    }
    if (const auto r = line.find("Released: "); r != std::string_view::npos) {
        g.logAttached = false;
        g.slot.clear();
        spdlog::info("freeclimb: FreeClimb let go ({})", line.substr(r + 10));
    }
    // while the bridge waits for its catch, what FreeClimb says about it goes into this log too
    if (g.handoff && !g.caught && g.relayLines < 12) {
        ++g.relayLines;
        spdlog::info("freeclimb log: {}", line.substr(0, 300));
    } else if (line.find("Cannot attach") != std::string_view::npos || line.find("Pose binding rejected") != std::string_view::npos ||
               line.find("Released") != std::string_view::npos || line.find("veto") != std::string_view::npos ||
               line.find("manual ") != std::string_view::npos || line.find("invalidated") != std::string_view::npos ||
               line.find("restoring native control") != std::string_view::npos) {
        static int relayed = 0;  // its Diagnostics=1 log is chatty: why it lets go, at most 300 lines a session
        if (relayed++ < 300) spdlog::info("freeclimb log: {}", line.substr(0, 400));
    }
}

void PollLog() {
    const auto now = Clock::now();
    if (g_log.missing || now < g_log.next) return;
    g_log.next = now + std::chrono::milliseconds(100);
    if (!g_log.init) {
        g_log.init = true;
        // it writes Data\SKSE\FreeClimb.log (under MO2: overwrite\SKSE), not the SKSE log folder in My Games
        std::error_code ec;
        g_log.path = std::filesystem::absolute("Data\\SKSE\\FreeClimb.log", ec);
        if (ec || !std::filesystem::exists(g_log.path, ec)) {
            const auto dir = SKSE::log::log_directory();
            if (!dir) {
                g_log.missing = true;
                return;
            }
            g_log.path = *dir / "FreeClimb.log";
        }
        spdlog::info("freeclimb: reading its log at {}", g_log.path.string());
        g_log.off = std::filesystem::exists(g_log.path, ec) ? std::filesystem::file_size(g_log.path, ec) : 0;  // its startup lines: skipped
        if (ec) g_log.off = 0;
    }
    HANDLE h = ::CreateFileW(g_log.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    if (!g.logLive) {
        g.logLive = true;
        spdlog::info("freeclimb: its log is readable - its own attach / release lines now decide when Link is on the wall");
    }
    LARGE_INTEGER size{};
    if (::GetFileSizeEx(h, &size)) {
        const auto sz = static_cast<std::uint64_t>(size.QuadPart);
        if (sz < g_log.off) g_log.off = 0;  // a new log (restarted)
        if (sz > g_log.off) {
            std::string buf(static_cast<std::size_t>(std::min<std::uint64_t>(sz - g_log.off, 256 * 1024)), '\0');
            LARGE_INTEGER at{};
            at.QuadPart = static_cast<LONGLONG>(g_log.off);
            DWORD got = 0;
            if (::SetFilePointerEx(h, at, nullptr, FILE_BEGIN) &&
                ::ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) {
                g_log.off += got;
                buf.resize(got);
                g_log.partial += buf;
                std::size_t start = 0;
                for (std::size_t nl; (nl = g_log.partial.find('\n', start)) != std::string::npos; start = nl + 1) {
                    OnLogLine(std::string_view(g_log.partial).substr(start, nl - start));
                }
                g_log.partial.erase(0, start);
                if (g_log.partial.size() > 4096) g_log.partial.clear();
            }
        }
    }
    ::CloseHandle(h);
}

// ---- detection ----
void OnDataLoaded() {
    g.loaded = false;
    if (!::GetModuleHandleW(L"FreeClimb.dll")) {
        spdlog::info("freeclimb: FreeClimb.dll not loaded - follow keeps its own wall rules");
        return;
    }
    std::error_code ec;
    const auto ini = std::filesystem::absolute("Data\\SKSE\\Plugins\\FreeClimb.ini", ec).string();
    auto getf = [&](const char* sec, const char* key, float def) {
        char buf[32]{};
        ::GetPrivateProfileStringA(sec, key, "", buf, sizeof(buf), ini.c_str());
        return buf[0] ? std::strtof(buf, nullptr) : def;
    };
    const bool enabled = ::GetPrivateProfileIntA("General", "Enabled", 1, ini.c_str()) != 0;
    g.jumpToAttach = ::GetPrivateProfileIntA("General", "JumpToAttach", 1, ini.c_str()) != 0;
    g.maxNormalZ = std::clamp(getf("Detection", "MaxNormalZ", 0.70f), 0.0f, 1.0f);
    g.staminaOn = ::GetPrivateProfileIntA("Stamina", "Enabled", 1, ini.c_str()) != 0;
    g.requiredStamina = getf("Stamina", "RequiredToGrab", 12.0f);
    g.upSpeed = std::max(1.0f, getf("Movement", "UpSpeed", 100.0f));
    g.downSpeed = std::max(1.0f, getf("Movement", "DownSpeed", 78.0f));
    g.sideSpeed = std::max(1.0f, getf("Movement", "SideSpeed", 82.0f));
    g.runSpeed = std::max(1.0f, getf("Movement", "WallRunSpeed", 379.5f));
    g.diagRun = std::max(0.1f, getf("Movement", "DiagonalRunMultiplier", 1.15f));
    {
        char buf[64]{};
        ::GetPrivateProfileStringA("Gamepad", "Entry", "LB+Y", buf, sizeof(buf), ini.c_str());
        g.padChord = buf[0] ? buf : "LB+Y";
    }
    LoadChord(ini);
    g.loaded = enabled;
    spdlog::info("freeclimb: FreeClimb.dll loaded{}; follow {} (push {:.2f} s into a wall the mantle can't take{}), "
                 "Link's model {} on the wall; its JumpToAttach {}, MaxNormalZ {:.2f}, grab stamina {}",
                 enabled ? "" : " but Enabled=0 in FreeClimb.ini (left alone)",
                 g_cfg.follow ? "hands Link over" : "does NOT hand Link over (FreeClimbFollow=0)", g_cfg.pushSeconds,
                 g.jumpToAttach ? "" : " - JumpToAttach=0: the handover's jump won't catch",
                 g_cfg.ootClips ? "plays the remake's Wall_Climb clips" : "shows FreeClimb's own pose (FreeClimbOoTClips=0)",
                 g.jumpToAttach ? "on" : "off", g.maxNormalZ, g.staminaOn ? std::format("{:.0f}", g.requiredStamina) : std::string("off"));
}

bool OtherModHasGravity(RE::PlayerCharacter* player) {
    bool v = false;
    if (player->GetGraphVariableBool("bParaGliding", v) && v) return true;   // Skyrim's Paraglider
    if (player->GetGraphVariableBool("SkyParkourOngoing", v) && v) return true;  // SkyParkour's own climb
    return false;
}

// Every frame (main loop, before follow): is FreeClimb holding the player, and how does it move him along the wall.
void Tick(RE::PlayerCharacter* player) {
    if (!g.loaded || !player) return;
    PollLog();
    const auto now = Clock::now();
    auto* ctrl = player->GetCharController();
    // 2026-11-29 test: one frame read "off" with gravity still 0 (follow resumed mid-climb and pulled him off). Once on
    // the wall only the gravity itself counts, and it must be back for 0.25 s.
    const bool zeroG = ctrl && ctrl->gravity < 0.05f;
    const bool gOff = zeroG && (g.gravityOff || (!player->IsOnMount() && !OtherModHasGravity(player)));
    if (gOff) {
        g.gravityFrames = std::min(g.gravityFrames + 1, 1000);
        g.gravityBackAt = {};
    } else {
        g.gravityFrames = 0;
        if (g.gravityBackAt.time_since_epoch().count() == 0) g.gravityBackAt = now;
    }
    // 2026-11-29 second test: gravity read 0 for ~0.3 s at a time while Link just ran (FreeClimb's log: never attached,
    // attachmentsSinceLoad=0) - each blip paused follow ("link just stands still temporarily"). Gravity alone now has to
    // stay 0 for 0.45 s (0.1 s while follow is waiting for a catch it handed over); its log's attach lines count at once.
    if (gOff && g.gravityFrames == 1) g.zeroSince = now;
    const float need = g.handoff && !g.caught ? 0.1f : 0.45f;
    const bool wasOff = g.gravityOff;
    g.gravityOff = (gOff && Secs(now - g.zeroSince) >= need) || (wasOff && (gOff || now - g.gravityBackAt < std::chrono::milliseconds(250)));
    // 2026-12-01: gravity read 0 for ~0.8 s as Link ran up a slope (FreeClimb's log: nothing that minute) and follow
    // paused - "link will just stand completely still". With its log readable only its own lines count; gravity back
    // to normal for 2 s clears a release line that never came.
    if (g.logAttached && !zeroG && g.gravityBackAt.time_since_epoch().count() != 0 && now - g.gravityBackAt > std::chrono::seconds(2)) {
        g.logAttached = false;
        spdlog::info("freeclimb: its log said climbing, but gravity has been normal for 2 s - off the wall");
    }
    const bool longZeroG = gOff && Secs(now - g.zeroSince) >= 1.5f;  // a grab its log didn't report (blips were <= 0.8 s)
    const bool attached = g.logLive ? (g.logAttached || longZeroG || (g.attached && g.gravityOff && !g.logAttached && wasOff)) : g.gravityOff;
    if (attached != g.attached) {
        g.attached = attached;
        if (attached) g.attachedAt = now;
        // what the player was doing as FreeClimb let go (2026-11-29: it let go ~0.2 s after every catch): its pad
        // buttons (it reads XInput itself: B drops, Y hops, LB runs), the stick, the air, the states it refuses
        std::string why;
        if (!attached) {
            auto* pc = RE::PlayerControls::GetSingleton();
            const auto* st = player->AsActorState();
            bool jumpState = false, synced = false;
            player->GetGraphVariableBool("bInJumpState", jumpState);
            player->GetGraphVariableBool("bIsSynced", synced);
            why = std::format(" after {:.2f} s; pad{}{}{}{}{}, move ({:.2f}, {:.2f}), midair {}, jump state {}, synced {}, "
                              "weapon {}, sneaking {}",
                              Secs(now - g.attachedAt), paraglide::PadDown(0x2000) ? " B" : "", paraglide::PadDown(0x8000) ? " Y" : "",
                              paraglide::PadDown(0x0100) ? " LB" : "", paraglide::PadDown(0x1000) ? " A" : "",
                              paraglide::PadDown(0x0200) ? " RB" : "", pc ? pc->data.moveInputVec.x : 0.0f,
                              pc ? pc->data.moveInputVec.y : 0.0f, player->IsInMidair(), jumpState, synced,
                              st && st->IsWeaponDrawn(), st && st->IsSneaking());
        }
        spdlog::info("freeclimb: {} the wall (gravity {:.2f}{}{}){}", attached ? "on" : "off", ctrl ? ctrl->gravity : -1.0f,
                     g.logAttached ? ", its log: climbing" : "", g.slot.empty() ? "" : std::format(", slot {}", g.slot), why);
        g.lastValid = false;
        g.vUp = g.vSide = g.vIn = 0.0f;
    }
    // its motion along the wall: up, sideways (right +), into the wall (+)
    const auto pos = player->GetPosition();
    const float dt = g.lastValid ? std::clamp(std::chrono::duration<float>(now - g.lastAt).count(), 1e-3f, 0.1f) : 0.0f;
    g.stepUp = g.stepSide = 0.0f;
    if (attached && g.lastValid && dt > 0.0f) {
        const RE::NiPoint3 d = pos - g.lastPos;
        if (d.Length() < 300.0f) {  // not a teleport
            const float yaw = player->GetAngleZ(), sy = std::sin(yaw), cy = std::cos(yaw);
            g.stepUp = d.z;
            g.stepSide = d.x * cy - d.y * sy;
            const float in = d.x * sy + d.y * cy;
            const float k = std::min(1.0f, dt * 12.0f);
            g.vUp += (g.stepUp / dt - g.vUp) * k;
            g.vSide += (g.stepSide / dt - g.vSide) * k;
            g.vIn += (in / dt - g.vIn) * k;
        }
    }
    g.lastPos = pos;
    g.lastAt = now;
    g.lastValid = true;
    // how far the wall is in front of the player (for the model's hands)
    g.wallDist = -1.0f;
    if (attached) {
        auto* cell = player->GetParentCell();
        if (auto* world = cell ? cell->GetbhkWorld() : nullptr) {
            RE::CFilter filter;
            player->GetCollisionFilterInfo(filter);
            // the nearest of knee, chest and head height (2026-11-30: one chest-height ray met a cliff where it leans
            // back, "wall 65 u", and the model was moved 48 u toward it - Link inside the rock)
            const float yaw = player->GetAngleZ(), s = g_settings.scale * MantleSize();
            constexpr float kLook = 150.0f;
            for (const float h : {0.5f * s, 1.1f * s, 1.6f * s}) {
                const float f = CastIgnoringActors(world, filter, {pos.x, pos.y, pos.z + h},
                                                   {pos.x + std::sin(yaw) * kLook, pos.y + std::cos(yaw) * kLook, pos.z + h});
                if (f <= 1.0f && (g.wallDist < 0.0f || f * kLook < g.wallDist)) g.wallDist = f * kLook;
            }
        }
    }
}

bool Climbing() { return g.loaded && g.attached; }

// Skyrim takes the controller from OoT (SkyrimMenuWantsPad): while follow has handed Link to FreeClimb.
bool WantsPad() { return g.loaded && g.handoff && g_engaged; }

// Follow wants movement controls off except while FreeClimb has Link (its input is Skyrim's movement).
bool Holding() { return g.loaded && g.handoff; }

// ---- the handover ----

void Begin(RE::PlayerCharacter* player, const char* why) {
    MantleCancel("FreeClimb");
    g_fall.active = false;
    if (g_animMode >= 2) SetMoveInput(0.0f);
    SetMovementControls(true);
    g.relayLines = 0;
    ++g.handoffs;
    auto* ctrl = player->GetCharController();
    spdlog::info("freeclimb: follow paused - {} (handover #{}, gravity {:.2f}, Skyrim {})", why, g.handoffs,
                 ctrl ? ctrl->gravity : -1.0f, SkyrimIsForeground() ? "focused" : "NOT focused: FreeClimb ignores input then");
}

// ---- the grab, pressed for the player: FreeClimb's keyboard chord ([Controls] Entry, W+A+D+Space) through Windows'
// SendInput (2026-11-30: "LB pauses oot because its used for the weapon menu" - its pad chord LB+Y reached OoT when
// pressed on the run). FreeClimb reads the keyboard with GetAsyncKeyState, which SendInput feeds; Skyrim gets the keys
// too (forward + Jump at the wall: its JumpToAttach). No pad button is pressed, so OoT sees nothing. Only while Skyrim
// is the foreground window (the keys go to the focused window).
std::vector<WORD> g_chord;  // scan codes, the last one pressed after the others

WORD ScanFor(std::string k) {
    std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    UINT vk = 0;
    if (k.size() == 1 && std::isalnum(static_cast<unsigned char>(k[0]))) vk = static_cast<UINT>(std::toupper(static_cast<unsigned char>(k[0])));
    else if (k == "space") vk = VK_SPACE;
    else if (k == "shift" || k == "lshift") vk = VK_LSHIFT;
    else if (k == "ctrl" || k == "control" || k == "lctrl") vk = VK_LCONTROL;
    else if (k == "alt" || k == "lalt") vk = VK_LMENU;
    return vk ? static_cast<WORD>(::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) : 0;
}

std::vector<WORD> g_letGo;  // FreeClimb's [Controls] Backward + Hop: a push off the wall (L3 on the wall, 2026-11-30)
// the pad passed on to FreeClimb's keys while it climbs on keyboard input: Forward, Backward, Left, Right, RunModifier, Hop
std::array<WORD, 6> g_relayKey{};
std::array<bool, 6> g_relayDown{};

void LoadChord(const std::string& ini) {
    {
        static constexpr const char* kKeys[6][2] = {{"Forward", "W"}, {"Backward", "S"}, {"Left", "A"},
                                                    {"Right", "D"}, {"RunModifier", "Shift"}, {"Hop", "Space"}};
        for (int i = 0; i < 6; ++i) {
            char v[32]{};
            ::GetPrivateProfileStringA("Controls", kKeys[i][0], kKeys[i][1], v, sizeof(v), ini.c_str());
            g_relayKey[i] = ScanFor(v);
        }
    }
    {
        char back[32]{}, hop[32]{};
        ::GetPrivateProfileStringA("Controls", "Backward", "S", back, sizeof(back), ini.c_str());
        ::GetPrivateProfileStringA("Controls", "Hop", "Space", hop, sizeof(hop), ini.c_str());
        g_letGo.clear();
        if (const WORD b = ScanFor(back)) g_letGo.push_back(b);
        if (const WORD h = ScanFor(hop)) g_letGo.push_back(h);
    }
    char buf[64]{};
    ::GetPrivateProfileStringA("Controls", "Entry", "W+A+D+Space", buf, sizeof(buf), ini.c_str());
    g_chord.clear();
    std::string s(buf), tok;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '+') {
            tok.erase(0, tok.find_first_not_of(" \t"));
            tok.erase(tok.find_last_not_of(" \t") + 1);
            if (const WORD sc = ScanFor(tok)) g_chord.push_back(sc);
            tok.clear();
        } else {
            tok += s[i];
        }
    }
    spdlog::info("freeclimb: its keyboard entry {} -> {} keys the bridge presses at a wall (FreeClimbAutoGrab {})", buf,
                 g_chord.size(), g_cfg.autoGrab ? "on" : "off");
}

void SendScans(const WORD* sc, std::size_t n, bool up) {
    std::vector<INPUT> in(n);
    for (std::size_t i = 0; i < n; ++i) {
        in[i].type = INPUT_KEYBOARD;
        in[i].ki.wScan = sc[i];
        in[i].ki.dwFlags = KEYEVENTF_SCANCODE | (up ? KEYEVENTF_KEYUP : 0);
    }
    if (n) ::SendInput(static_cast<UINT>(n), in.data(), sizeof(INPUT));
}

void ReleaseChord() {
    if (!g.keysDown) return;
    SendScans(g_chord.data(), g_chord.size(), true);
    g.keysDown = false;
    g.chordUpAt = Clock::now();
}

// t: seconds since the handover. Two tries: the keys but the last at 0.15 s, the last at 0.25 s, all up at 0.6 s; again
// from 1.3 s.
void ChordTick(float t) {
    if (!g_cfg.autoGrab || g_chord.empty() || !SkyrimIsForeground()) {
        ReleaseChord();
        return;
    }
    const int attempt = g.chordStage / 3;
    if (attempt >= 2) return;
    // try 2 at 1.3 s, or as soon as FreeClimb refused try 1 (its keys up first)
    const float base = attempt == 0 ? 0.15f : g.rejectsThis > 0 ? std::max(0.65f, g.rejectT + 0.1f) : 1.3f;
    const int step = g.chordStage % 3;
    if (step == 0 && t >= base) {
        SendScans(g_chord.data(), g_chord.size() - 1, false);
        g.keysDown = true;
        ++g.chordStage;
    } else if (step == 1 && t >= base + 0.1f) {
        SendScans(&g_chord.back(), 1, false);
        ++g.chordStage;
        spdlog::info("freeclimb: grab pressed for the player (its keyboard chord, try {})", attempt + 1);
    } else if (step == 2 && t >= base + 0.45f) {
        ReleaseChord();
        ++g.chordStage;
    }
}

// L3 on the wall lets go (user, 2026-11-30: "pressing L3 again doesnt deactivate climb it should"). FreeClimb won't take
// one pad button for both Entry and Drop (Entry=LS + Drop=LS: it dropped its whole pad section back to LB+Y / B), so
// the bridge reads L3 itself while FreeClimb holds Link and presses its keyboard push-off: Backward, then Hop.
bool g_letGoDown = false;
Clock::time_point g_letGoAt{};
int g_letGoStage = 0;  // 0 idle, 1 Backward down, 2 Hop down

void ReleaseLetGo() {
    if (g_letGoDown) SendScans(g_letGo.data(), g_letGo.size(), true);
    g_letGoDown = false;
    g_letGoStage = 0;
}

// The pad, read straight from XInput (Skyrim may not have it, OoT's input is held anyway).
struct PadNow { bool ok = false; float lx = 0.0f, ly = 0.0f; std::uint16_t buttons = 0; };
PadNow ReadPad() {
    struct Raw { std::uint32_t packet; std::uint16_t buttons; std::uint8_t lt, rt; std::int16_t lx, ly, rx, ry; };
    using GetState = std::uint32_t(__stdcall*)(std::uint32_t, Raw*);
    static GetState get = [] {
        HMODULE m = ::LoadLibraryW(L"xinput1_4.dll");
        if (!m) m = ::LoadLibraryW(L"xinput9_1_0.dll");
        return m ? reinterpret_cast<GetState>(::GetProcAddress(m, "XInputGetState")) : nullptr;
    }();
    PadNow p;
    for (std::uint32_t i = 0; get && i < 4 && !p.ok; ++i) {
        Raw r{};
        if (get(i, &r) == 0) {
            p.ok = true;
            p.lx = r.lx / 32767.0f;
            p.ly = r.ly / 32767.0f;
            p.buttons = r.buttons;
        }
    }
    return p;
}

// 2026-12-01 ("i triggered it but link got stuck in i couldnt climb up or down despite being in the animation"):
// grabbed with the bridge's keyboard chord, FreeClimb climbs on keyboard input ("Traversal input: keyboard") and
// ignores the pad's stick. So while it does, the pad goes on to its keys: stick -> Forward / Backward / Left / Right,
// LB -> RunModifier, Y -> Hop (SendInput; key down / up only on changes).
void RelayTick(bool active) {
    std::array<bool, 6> want{};
    if (active) {
        const PadNow p = ReadPad();
        if (p.ok) {
            constexpr float kDead = 0.35f;
            want = {p.ly > kDead, p.ly < -kDead, p.lx < -kDead, p.lx > kDead, (p.buttons & 0x0100) != 0, (p.buttons & 0x8000) != 0};
        }
    }
    for (int i = 0; i < 6; ++i) {
        if (want[i] == g_relayDown[i] || !g_relayKey[i]) continue;
        SendScans(&g_relayKey[i], 1, !want[i]);
        g_relayDown[i] = want[i];
    }
}

void LetGoTick(RE::PlayerCharacter* player) {
    static bool l3Was = true;  // a click already held at the catch (the grab) doesn't count
    const auto now = Clock::now();
    // L3, or B (FreeClimb's own pad drop, which it ignores while it climbs on keyboard input)
    const bool l3 = paraglide::PadDown(0x0040) || (g.traversalKeyboard && paraglide::PadDown(0x2000));
    // 2026-12-01 ("when getting to the top link just freezes and i cant control him anymore" / "i can free link by
    // cancelling the climb despite being on top on the object standing"): FreeClimb's climb-over (slot 42, 1.87 s) put
    // itself on hold for good on a sloped rock top ("Traversal hold ... motion=42 phase=0.000 reason=mantle support
    // changed"). Still in it 2.4 s after it began: the same cancel L3 / B gives, pressed for the player.
    static bool unstuck = false;
    bool stuck = false;
    if (g.slot == "42") {
        stuck = !unstuck && Secs(now - g.slotAt) > 2.4f;
    } else {
        unstuck = false;
    }
    const bool press = (l3 && !l3Was) || stuck;
    if (press && g_letGoStage == 0 && Secs(now - g.attachedAt) > 0.4f && g_letGo.size() == 2 && SkyrimIsForeground()) {
        SendScans(&g_letGo[0], 1, false);
        g_letGoDown = true;
        g_letGoStage = 1;
        g_letGoAt = now;
        if (stuck) {
            unstuck = true;
            spdlog::info("freeclimb: its climb-over is stuck ({:.1f} s in slot 42) - cancelling the climb for the player",
                         Secs(now - g.slotAt));
        } else {
            spdlog::info("freeclimb: L3 / B on the wall - pushing off (FreeClimb's Backward + Hop keys)");
        }
    }
    l3Was = l3;
    if (g_letGoStage == 1 && Secs(now - g_letGoAt) >= 0.08f) {
        SendScans(&g_letGo[1], 1, false);
        g_letGoStage = 2;
    } else if (g_letGoStage == 2 && Secs(now - g_letGoAt) >= 0.4f) {
        ReleaseLetGo();
    }
    (void)player;
}

void End(RE::PlayerCharacter* player, const char* why) {
    ReleaseChord();
    ReleaseLetGo();
    RelayTick(false);
    if (g.hook) {
        g.hookResult = g.caught ? 1 : 0;  // PullTick reads it: the pull ends, or hangs on and drops as before
    }
    g.handoff = false;
    g.caught = false;
    g.pushTime = 0.0f;
    const auto pos = player->GetPosition();
    g_followPos = pos;
    g_lastSetPos = pos;
    g_shownValid = false;
    if (g.hook) {
        g.hook = false;
    } else if (player->IsInMidair()) {
        g_fall = {true, 0.0f, pos.z};  // still in the air: follow's own fall takes it down
    }
    if (auto* pc = RE::PlayerControls::GetSingleton()) {  // a stick still held must not keep walking / turning
        pc->data.moveInputVec = RE::NiPoint2{0.0f, 0.0f};
        pc->data.lookInputVec = RE::NiPoint2{0.0f, 0.0f};
    }
    spdlog::info("freeclimb: follow resumes at ({:.1f}, {:.1f}, {:.1f}) - {} ({} climbs, {} misses)", pos.x, pos.y, pos.z, why,
                 g.climbs, g.misses);
}

// FollowTick, right after the engage: true while follow is paused for FreeClimb (the caller returns).
bool FollowPaused(RE::PlayerCharacter* player) {
    if (!g.loaded || !player) return false;
    const auto now = Clock::now();
    if (!g.handoff) {
        if (!g.attached) return false;
        g.handoff = true;  // FreeClimb caught the player by itself
        g.caught = true;
        ++g.climbs;
        g.handoffAt = now;
        g.releasedAt = {};
        Begin(player, "FreeClimb took the player");
    }
    if (g_controlsOff) SetMovementControls(true);
    if (g.attached) {
        ReleaseChord();
        LetGoTick(player);  // L3: push off the wall
        RelayTick(g.traversalKeyboard && g_letGoStage == 0 && SkyrimIsForeground());  // the pad as its keys
        if (!g.caught) {
            g.caught = true;
            ++g.climbs;
            spdlog::info("freeclimb: caught the wall {:.2f} s after the handover - climbing (stick: climb, Y: hop, LB: run, "
                         "L3 or B: let go)", Secs(now - g.handoffAt));
        }
        g.releasedAt = {};
        return true;
    }
    RelayTick(false);  // off the wall: the relayed keys up at once
    if (!g.caught && g.hook) {
        // hooked onto a bare wall: held at the claw (never falling: no fall damage, the pull's drop is the fallback),
        // facing it. Skyrim's Jump is pressed once (a rise is let through: JumpToAttach), and the pad is Skyrim's, so
        // FreeClimb's own chord catches it too.
        const float since = Secs(now - g.handoffAt);
        const auto pos = player->GetPosition();
        g.holdPos.z = std::max(g.holdPos.z, std::min(pos.z, g.holdPos.z + 120.0f));
        if ((pos - g.holdPos).Length() > 0.5f) player->SetPosition(g.holdPos, true);
        player->SetHeading(g.wallHeading);
        ChordTick(since);
        if (since < g_cfg.hookSeconds) return true;
        ++g.misses;
        End(player, "FreeClimb didn't take him off the hookshot (he drops as before)");
        return false;
    }
    if (!g.caught) {
        // at the wall, waiting for the player's own press: FreeClimb reads the pad (XInput) and keyboard itself, so a
        // jump the bridge presses inside Skyrim never starts it (2026-11-29 test: the pressed jump lifted the player,
        // FreeClimb didn't even probe). Skyrim has the pad now (OoT's input held), so Y is Skyrim's Jump -> its
        // JumpToAttach, and LB+Y its chord. Pulling the stick away from the wall gives Link back to follow at once.
        const float since = Secs(now - g.handoffAt);
        if (since < 0.1f) player->SetHeading(g.wallHeading);  // square to the wall (follow turned him this frame)
        ChordTick(since);  // FreeClimbAutoGrab: the grab pressed for the player (keyboard chord)
        // refused twice, or both tries done and nothing for 0.4 s: Link carries on now (2026-12-01: he stood the whole
        // 2.5 s after FreeClimb refused - "body clearance blocked" at a rock face)
        if (g_cfg.autoGrab && !player->IsInMidair() &&
            (g.rejectsThis >= 2 || (g.chordStage >= 6 && !g.keysDown && now - g.chordUpAt > std::chrono::milliseconds(400)))) {
            ++g.misses;
            g.cooldownUntil = now + std::chrono::seconds(2);
            End(player, g.rejectsThis ? "FreeClimb refused the grab" : "FreeClimb didn't take the grab");
            return false;
        }
        // (not while the bridge's own chord keys are down or just up: its A + D read as the stick hard sideways - the
        // 2026-11-30 test ended two auto-grabs that way)
        const bool ownKeys = g.keysDown || (g.chordUpAt.time_since_epoch().count() != 0 && now - g.chordUpAt < std::chrono::milliseconds(300));
        if (since > 0.25f && !ownKeys && !player->IsInMidair()) {
            auto* pc = RE::PlayerControls::GetSingleton();
            const auto mv = pc ? pc->data.moveInputVec : RE::NiPoint2{};
            if (mv.y < -0.4f || std::abs(mv.x) > 0.75f) {
                g.cooldownUntil = now + std::chrono::seconds(2);
                End(player, "the stick turned away from the wall");
                return false;
            }
        }
        if (since < g_cfg.catchSeconds) return true;
        if (player->IsInMidair() && since < g_cfg.catchSeconds + 3.0f) return true;  // let the missed jump land first
        ++g.misses;
        g.cooldownUntil = now + std::chrono::seconds(3);
        End(player, "FreeClimb didn't catch the wall (its log lines above say why, when it wrote any)");
        return false;
    }
    // FreeClimb let go: wait while the player still falls by Skyrim's physics, then follow again
    if (g.releasedAt.time_since_epoch().count() == 0) g.releasedAt = now;
    // a moment's grace: FreeClimb often lets go and grabs again within a few frames (top-outs, hops, re-grips), and
    // taking the pad back in between knocked him off the wall in the 2026-11-29 test
    if (now - g.releasedAt < std::chrono::milliseconds(400)) return true;
    if (player->IsInMidair() && now - g.releasedAt < std::chrono::seconds(4)) return true;
    End(player, "FreeClimb let go");
    return false;
}

// The hookshot left Link hanging under its claw on a wall with nothing to climb onto (item_tools.inl PullTick): true =
// he's handed to FreeClimb (held at `at`, facing `heading`, for FreeClimbHookSeconds); false = drop as before.
bool HookCatch(RE::PlayerCharacter* player, const RE::NiPoint3& at, float heading) {
    if (!g.loaded || !g_cfg.follow || !g_cfg.hook || g.handoff || !player) return false;
    const auto* st = player->AsActorState();
    if (st && st->IsWeaponDrawn()) {
        spdlog::info("freeclimb: hooked onto a bare wall with a weapon drawn - FreeClimb won't take him; he drops");
        return false;
    }
    if (g.staminaOn) {
        auto* av = player->AsActorValueOwner();
        if (av && av->GetActorValue(RE::ActorValue::kStamina) < g.requiredStamina) {
            spdlog::info("freeclimb: hooked onto a bare wall, too little stamina to grab; he drops");
            return false;
        }
    }
    const auto now = Clock::now();
    g.handoff = true;
    g.hook = true;
    g.caught = false;
    g.jumped = false;
    g.jumpChecked = false;
    g.handoffAt = now;
    g.releasedAt = {};
    g.pushTime = 0.0f;
    g.holdPos = at;
    g.wallHeading = heading;
    g.hookResult = -1;
    g.chordStage = 0;
    g.rejectsThis = 0;
    Begin(player, "hooked onto a bare wall");
    const std::string msg = g_cfg.autoGrab ? std::string("Hookshot: grabbing the wall...") : std::format("Hookshot: {} to climb", g.padChord);
    RE::SendHUDMessage::ShowHUDMessage(msg.c_str(), nullptr, false);
    return true;
}

// PullTick, once follow is back after a hook handover: did FreeClimb take him? (read once)
int TakeHookResult() {
    const int r = g.hookResult;
    g.hookResult = -1;
    return r;
}

// The follow step was refused by a wall and the mantle found no ledge: 0 = not FreeClimb's, 1 = pushing into a
// climbable wall (the caller stops Link there, no slide), 2 = handed over.
int ConsiderWall(RE::PlayerCharacter* player, const RE::NiPoint3& pos, const RE::NiPoint3& step, bool jumping) {
    if (!g.loaded || !g_cfg.follow || g.handoff || !player) return 0;
    const auto now = Clock::now();
    if (now < g.cooldownUntil) return 0;
    RE::NiPoint3 dir{step.x, step.y, 0.0f};
    const float len = dir.Length();
    if (len < 1e-4f) return 0;
    dir = dir * (1.0f / len);
    auto* cell = player->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (!world) return 0;
    RE::CFilter filter;
    player->GetCollisionFilterInfo(filter);
    const float s = g_settings.scale * MantleSize();
    constexpr float kReach = 70.0f;
    RE::NiPoint3 n{};
    const float fc = CastIgnoringActors(world, filter, {pos.x, pos.y, pos.z + 1.0f * s},
                                        {pos.x + dir.x * kReach, pos.y + dir.y * kReach, pos.z + 1.0f * s}, nullptr, &n);
    if (fc > 1.0f || g_lastCastLayer == RE::COL_LAYER::kInvisibleWall) return 0;
    const float nh = std::hypot(n.x, n.y);
    if (std::abs(n.z) > g.maxNormalZ || nh < 1e-3f) return 0;           // a slope FreeClimb won't hold
    if (-(dir.x * n.x + dir.y * n.y) / nh < 0.707f) return 0;            // glancing: follow slides along it
    const float fh = CastIgnoringActors(world, filter, {pos.x, pos.y, pos.z + 1.8f * s},
                                        {pos.x + dir.x * kReach, pos.y + dir.y * kReach, pos.z + 1.8f * s});
    if (fh > 1.0f) return 0;  // low: not a climb (the mantle's, or nothing)
    auto refuse = [&](const char* why) {
        if (now - g.refusedLogAt > std::chrono::seconds(5)) {
            g.refusedLogAt = now;
            spdlog::info("freeclimb: a climbable wall, but {}", why);
        }
        return 0;
    };
    const auto* st = player->AsActorState();
    if (st && st->IsWeaponDrawn()) return refuse("a weapon is drawn (FreeClimb won't climb with one out: put the sword away)");
    if (st && st->IsSneaking()) return refuse("sneaking (FreeClimb won't start crouched)");
    if (g.staminaOn) {
        auto* av = player->AsActorValueOwner();
        if (av && av->GetActorValue(RE::ActorValue::kStamina) < g.requiredStamina) return refuse("too little stamina to grab");
    }
    const float gap = Secs(now - g.pushSeen);
    g.pushTime = gap < 0.15f ? g.pushTime + gap : 0.0f;
    g.pushSeen = now;
    // a jump starts it at once only out of combat (OoT's sidesteps / backflips lift Link too: 2026-12-01)
    if (!(jumping && !g_lock.active) && g.pushTime < g_cfg.pushSeconds) return 1;
    // hand over: face the wall, pause follow; FollowPaused presses the jump
    g.handoff = true;
    g.caught = false;
    g.jumped = false;
    g.jumpChecked = false;
    g.handoffAt = now;
    g.releasedAt = {};
    g.pushTime = 0.0f;
    g.wallHeading = std::atan2(-n.x, -n.y);
    g.chordStage = 0;
    g.rejectsThis = 0;
    player->SetHeading(g.wallHeading);
    Begin(player, jumping ? "Link jumped at a wall" : "Link pushed into a wall");
    const std::string msg = g_cfg.autoGrab ? std::string("Climbing...") : std::format("Climb: {}", g.padChord);
    RE::SendHUDMessage::ShowHUDMessage(msg.c_str(), nullptr, false);
    spdlog::info("freeclimb: waiting {:.1f} s for {} (FreeClimb reads the pad itself); stick away = carry on",
                 g_cfg.catchSeconds, g.padChord);
    return 2;
}

}  // namespace freeclimb
