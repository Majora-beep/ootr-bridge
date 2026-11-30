// ---- Animated Interactions (Nexus 143798, 1.8.1) with follow mode; Link's own door push and chest opening ----------
// User, 2026-11-29: "ive added a few new mods again, can you do the compatibility pass on them i know i want Animated
// Interactions to be fully compatible", then "you could use links own door opening animation from oot".
// Included by plugin.cpp after freeclimb_pose.inl (needs g_link, g_mantleAnims, swim::Overlay, LinkJoint).
//
// What Animated Interactions does (read from AnimatedInteractions.dll's code, its INIs, ESP and Nemesis patch; no
// source published): pressing Skyrim's Activate on an item, a door, a container or a corpse plays an idle on the player
// (II_TakeItem / Low / High / Custom, II_UseDoor, II_IdleSearchChest, II_IdleSearchBody from Animated Interactions.esp,
// 0_Master.hkx events TakeItem, UseDoor, UseChest, UseKneel), turns the player to face the object (its own
// PlayerCharacter::Update hook, YawSpeedMultiplier degrees a frame), pitches the spine (graph variable
// II_AnimationSpinePitch) and shows the taken item in the hand (an ANIO whose model it swaps for the item's). The
// activation itself waits for the clip's TriggerActivate annotation: it keeps {ref, player}, and its TriggerStored puts
// the ref back on CrosshairPickData and calls PlayerCharacter::ActivatePickRef. A flag is up from the activation until
// the clip's InteractEnd / IdleStop. Activate decides by the base form type: CONT, DOOR, NPC_ (dead) and everything
// takeable (ARMO BOOK LIGH MISC APPA WEAP AMMO KEYM ALCH NOTE SLGM SCRL...); ACTI, FURN, FLOR, TREE, INGR and live NPCs go
// straight to the original.
//
// Problems with the bridge, and what is done:
//  1. It crashes Skyrim 1.7.104 on its own. Two of its hooks are call patches at fixed offsets inside game functions
//     (CommonLib write_call): the Activate one at ActivateHandler::ProcessButton (ID 42420) +0x1EF and the anim-object
//     one at ID 43576 +0x22A - its 1.6.x offsets. In 1.7.104 those functions are laid out like 1.5.97's (AI's own SE
//     offsets 0x1D5 / 0x21F are where the calls are: 42420+0x1D5 calls ActivatePickRef, ID 40548; 43576+0x21F calls
//     ID 15703), so its patches land mid-instruction (42420+0x1EF is inside "add rsp,40h / pop rdi / ret", 43576+0x22A
//     inside "cmp rcx,rax / je") and its saved originals are garbage: the first Activate press would crash. It writes
//     them in its SKSEPlugin_Load, before this DLL loads (name order) and before any game frame. RepairAtLoad (from
//     SKSEPluginLoad) checks AI's exact build (the instructions that pick its offsets, the stores of its originals, its
//     TriggerStored prologue) and the game bytes around both sites, then puts each misplaced call back where it
//     belongs: the original 5 bytes restored, AI's trampoline called from the real call site, AI's saved original set
//     to that site's own target (so a chain with any other mod's hook there holds). Anything unexpected: nothing
//     written, logged. Everything else AI resolves exists in the 1.7.104 Address Library (checked offline).
//  2. Follow refuses Skyrim's Activate input while OoT has the pad, and follow's A activates with ActivateRef: AI never
//     saw it. Now follow's A on something AI animates goes the way Skyrim's Activate button does: the target is put on
//     CrosshairPickData and the function at ProcessButton's ActivatePickRef call (AI's hook after the repair) is called
//     with the player. Living NPCs, horses, furniture etc. keep the old path. Young Link keeps the old path too (the
//     Skyrim skeleton is adult Link's rig only: nothing of AI's clip could show on him).
//  3. AI's clips play on the hidden Skyrim body. While AI's flag is up after such an activation, Link's model copies
//     Skyrim's skeleton (the seated / riding mode): the whole body while Link stands still in OoT, from the spine up
//     while he moves (AI's clips are blended to movement; his legs stay OoT's). Follow stops setting the heading while
//     the whole body is Skyrim's, so AI's turn toward the object runs (follow's heading resumes from there, eased).
//     AI's item in the hand (an "AnimObject*" node under Skyrim's hand bone) is left visible meanwhile and moved onto
//     Link's wrist. A watchdog calls AI's TriggerStored if its activation is still waiting 3 s on (a clip that never
//     played), so nothing is left unopened.
//  4. Doors and chests use Link's own clips (the user's idea): the remake's DoorPushOpenL (the left hand pushes the door
//     ~0.2 s in, the arm drops at ~1 s; arms and back only, so his OoT legs keep walking) and its treasure chest opening
//     (Demo_Front_OpenTreasureBox_Adult, the whole body: bend, lift the lid ~1.2 s in). The door / chest is activated
//     by the bridge at the push / the lift (a load door a little later, so the push shows before the load screen), not
//     through AI. Locked ones are activated at once (lockpicking / the key). A chest is a CONT whose name or model says
//     "chest"; other containers and corpses are AI's. Child Link plays the adult clips too (rotations only, as the
//     swim and mantle clips do). Moving off before a chest opens cancels it.
//
// INI [OtherMods]: AnimIntRoute=1 (2.), AnimIntPose=1 (3.), OoTDoorClip=1, OoTChestClip=1 (4.). The repair (1.) always
// runs when AI's build and the game bytes match: it only fixes a crash.

namespace animint {

struct Config {
    bool route = true;      // AnimIntRoute: follow's A goes through Animated Interactions' Activate hook
    bool pose = true;       // AnimIntPose: Link's model copies Skyrim's skeleton while AI's clip plays
    bool ootDoor = true;    // OoTDoorClip: the remake's door push on Skyrim doors
    bool ootChest = true;   // OoTChestClip: the remake's treasure chest opening on Skyrim chests
} g_cfg;

bool ParseKey(const std::string& key, const std::string& value) {
    bool* b = key == "AnimIntRoute" ? &g_cfg.route : key == "AnimIntPose" ? &g_cfg.pose
            : key == "OoTDoorClip"  ? &g_cfg.ootDoor : key == "OoTChestClip" ? &g_cfg.ootChest : nullptr;
    if (!b) return false;
    *b = std::stoi(value) != 0;
    return true;
}

// ---- 1. Animated Interactions' hooks on 1.7.104 -------------------------------------------------------------------
struct Ai {
    std::uintptr_t base = 0;
    std::uintptr_t siteActivate = 0;      // ProcessButton's call to ActivatePickRef (42420 + 0x1D5)
    volatile std::uint8_t* busy = nullptr;  // AI's "interaction in progress" flag
    std::uintptr_t* stored = nullptr;     // AI's waiting activation {ref, player}
    void (*triggerStored)() = nullptr;    // AI's TriggerStored
    bool loaded = false, hooksOk = false;
} g_ai;

std::uintptr_t RipTarget(std::uintptr_t insn, int dispAt, int len) {
    return insn + len + static_cast<std::intptr_t>(*reinterpret_cast<const std::int32_t*>(insn + dispAt));
}
std::uintptr_t CallTarget(std::uintptr_t site) { return RipTarget(site, 1, 5); }
bool Bytes(std::uintptr_t at, std::initializer_list<std::uint8_t> want) {
    std::size_t i = 0;
    for (const auto b : want) {
        if (*reinterpret_cast<const std::uint8_t*>(at + i++) != b) return false;
    }
    return true;
}
bool IsCall(std::uintptr_t at) { return *reinterpret_cast<const std::uint8_t*>(at) == 0xE8; }

// One misplaced call: `bad` (AI's patch) back to the original bytes, AI's trampoline called from `good` instead, AI's
// saved original = what `good` called before.
bool MoveCall(const char* what, std::uintptr_t good, std::uintptr_t bad, const std::uint8_t (&orig)[5], std::uintptr_t* aiOrig) {
    const std::uintptr_t stub = CallTarget(bad);
    const std::uintptr_t was = CallTarget(good);
    const auto rel = static_cast<std::intptr_t>(stub) - static_cast<std::intptr_t>(good + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) {
        spdlog::warn("animated interactions: {} - its trampoline is out of call range; left alone", what);
        return false;
    }
    std::uint8_t call[5] = {0xE8};
    const auto rel32 = static_cast<std::int32_t>(rel);
    std::memcpy(call + 1, &rel32, 4);
    *aiOrig = was;
    REL::safe_write(bad, orig, sizeof(orig));
    REL::safe_write(good, call, sizeof(call));
    const std::uintptr_t exe = REL::Module::get().base();
    spdlog::info("animated interactions: {} hook moved from SkyrimSE+{:X} (mid-instruction) to the real call at "
                 "SkyrimSE+{:X}; it now chains to {:X}",
                 what, bad - exe, good - exe, was);
    return true;
}

void RepairAtLoad() {
    HMODULE mod = ::GetModuleHandleW(L"AnimatedInteractions.dll");
    if (!mod) return;
    g_ai.loaded = true;
    const auto ai = reinterpret_cast<std::uintptr_t>(mod);
    g_ai.base = ai;
    // AI 1.8.1 (AnimatedInteractions.dll 2025-03-27, sha256 358c6670...): the offset picks, the stores of its
    // originals, its busy flag / waiting activation / TriggerStored. Read from the instructions, not hardcoded.
    const bool build = Bytes(ai + 0x41F59, {0xB8, 0xD5, 0x01, 0, 0, 0xB9, 0xEF, 0x01, 0, 0}) &&
                       Bytes(ai + 0x41DF4, {0xBB, 0x1F, 0x02, 0, 0, 0xB9, 0x2A, 0x02, 0, 0}) &&
                       Bytes(ai + 0x41F89, {0x48, 0x89, 0x1D}) && Bytes(ai + 0x41E44, {0x48, 0x89, 0x1D}) &&
                       Bytes(ai + 0x432EB, {0x86, 0x05}) && Bytes(ai + 0x432FD, {0x0F, 0x11, 0x05}) &&
                       Bytes(ai + 0x441C0, {0x48, 0x8B, 0xC4, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x48, 0x83, 0x3D});
    if (!build) {
        spdlog::info("animated interactions: loaded, but not the 1.8.1 build this bridge knows - its hooks are left as "
                     "they are and follow's A doesn't go through it");
        return;
    }
    auto* origActivate = reinterpret_cast<std::uintptr_t*>(RipTarget(ai + 0x41F89, 3, 7));
    auto* origAnimObj = reinterpret_cast<std::uintptr_t*>(RipTarget(ai + 0x41E44, 3, 7));
    g_ai.busy = reinterpret_cast<volatile std::uint8_t*>(RipTarget(ai + 0x432EB, 2, 6));
    g_ai.stored = reinterpret_cast<std::uintptr_t*>(RipTarget(ai + 0x432FD, 3, 7));
    g_ai.triggerStored = reinterpret_cast<void (*)()>(ai + 0x441C0);

    const std::uintptr_t a = REL::ID(42420).address(), b = REL::ID(43576).address();
    const std::uintptr_t pickRef = REL::ID(40548).address();
    // the 1.7.104 layout: real calls at +0x1D5 / +0x21F, AI's patches mid-instruction at +0x1EF / +0x22A
    static constexpr std::uint8_t kOrigA[5] = {0x83, 0xC4, 0x40, 0x5F, 0xC3};  // (48) 83 C4 40 | 5F | C3
    static constexpr std::uint8_t kOrigB[5] = {0x3B, 0xC8, 0x74, 0x25, 0x48};  // (48) 3B C8 | 74 25 | 48 (85 C0)
    bool fixedA = false, fixedB = false;
    if (IsCall(a + 0x1D5) && IsCall(a + 0x1EF) && Bytes(a + 0x1EE, {0x48}) && Bytes(a + 0x1F4, {0x48}) &&
        Bytes(a + 0x1CF, {0x80, 0x7B, 0x18, 0x00})) {
        fixedA = MoveCall("Activate", a + 0x1D5, a + 0x1EF, kOrigA, origActivate);
    } else if (IsCall(a + 0x1D5) && CallTarget(a + 0x1D5) != pickRef && !IsCall(a + 0x1EF)) {
        fixedA = true;  // already at the real call (a fixed AI, or another runtime)
    }
    if (IsCall(b + 0x21F) && IsCall(b + 0x22A) && Bytes(b + 0x229, {0x48}) && Bytes(b + 0x22F, {0x85, 0xC0})) {
        fixedB = MoveCall("anim object", b + 0x21F, b + 0x22A, kOrigB, origAnimObj);
    } else if (IsCall(b + 0x21F) && !IsCall(b + 0x22A)) {
        fixedB = true;
    }
    g_ai.siteActivate = a + 0x1D5;
    g_ai.hooksOk = fixedA && fixedB;
    if (!g_ai.hooksOk) {
        spdlog::warn("animated interactions: its hook sites don't look like this bridge expects (Activate {}, anim object "
                     "{}); if Skyrim crashes on Activate, disable Animated Interactions",
                     fixedA ? "ok" : "unknown", fixedB ? "ok" : "unknown");
    }
}

bool Usable() { return g_ai.hooksOk && g_ai.busy && g_ai.siteActivate; }
bool AiBusy() { return Usable() && *g_ai.busy != 0; }

// ---- shared state ---------------------------------------------------------------------------------------------
enum class Kind { None, Ai, Door, Chest };
struct Run {
    Kind kind = Kind::None;
    RE::ObjectRefHandle ref;
    RE::FormID id = 0;
    float t = 0.0f;           // seconds since it started (game time: stops under menus)
    float triggerAt = 0.0f;   // Door / Chest: when the bridge activates it
    float endAt = 0.0f;       // Door / Chest: clip end (blend out after)
    bool triggered = false, cancelled = false, loadDoor = false;
    bool sawBusy = false, menuSeen = false, watchdog = false;
    float quietFor = 0.0f, menuGoneFor = 0.0f, fade = 0.0f;
    int clip = -1;
} g_run;
int g_poseMode = 0;  // this frame: 0 OoT, 1 Skyrim's from the spine up, 2 Skyrim's whole body

bool MenuOpen() {
    auto* ui = RE::UI::GetSingleton();
    return ui && (ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME) || ui->IsMenuOpen(RE::LockpickingMenu::MENU_NAME) ||
                  ui->IsMenuOpen(RE::BarterMenu::MENU_NAME) || ui->IsMenuOpen(RE::GiftMenu::MENU_NAME));
}

bool Contains(std::string_view hay, std::string_view needle) {
    if (needle.size() > hay.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool eq = true;
        for (std::size_t k = 0; k < needle.size() && eq; ++k)
            eq = std::tolower(static_cast<unsigned char>(hay[i + k])) == std::tolower(static_cast<unsigned char>(needle[k]));
        if (eq) return true;
    }
    return false;
}

bool IsChest(RE::TESObjectREFR* ref, RE::TESBoundObject* base) {
    const char* name = base->GetName();
    if (name && Contains(name, "chest")) return true;
    auto* model = base->As<RE::TESModel>();
    return model && model->GetModel() && Contains(model->GetModel(), "chest");
}

// AI animates these (its Activate hook's jump table over the base form type)
bool AiTakes(RE::FormType t) {
    switch (t) {
        case RE::FormType::Armor: case RE::FormType::Book: case RE::FormType::Light: case RE::FormType::Misc:
        case RE::FormType::Apparatus: case RE::FormType::Weapon: case RE::FormType::Ammo: case RE::FormType::KeyMaster:
        case RE::FormType::AlchemyItem: case RE::FormType::Note: case RE::FormType::SoulGem: case RE::FormType::Scroll:
            return true;
        default:
            return false;
    }
}

// ---- 2. follow's A through AI's Activate hook ----------------------------------------------------------------------
bool ActivateThroughAi(RE::PlayerCharacter* player, RE::TESObjectREFR* ref, const char* what) {
    if (AiBusy()) {
        // AI passes activations straight through while its flag is up: just activate
        spdlog::info("animated interactions: still busy with the last one - {:08X} activated directly", ref->GetFormID());
        return false;
    }
    auto* pick = RE::CrosshairPickData::GetSingleton();
    if (!pick) return false;
    // +4: the pick's target handle, where AI's own TriggerStored writes it too
    *reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::uintptr_t>(pick) + 4) = ref->GetHandle().native_handle();
    using Fn = void (*)(RE::PlayerCharacter*);
    reinterpret_cast<Fn>(CallTarget(g_ai.siteActivate))(player);
    g_run = {};
    g_run.kind = Kind::Ai;
    g_run.ref = ref->GetHandle();
    g_run.id = ref->GetFormID();
    g_run.sawBusy = AiBusy();
    spdlog::info("animated interactions: A on {} {:08X} sent through its Activate hook ({})", what, ref->GetFormID(),
                 g_run.sawBusy ? "it animates it" : "it activated it at once");
    return true;
}

// ---- 4. the remake's door push / chest opening ---------------------------------------------------------------------
bool StartClip(Kind kind, RE::TESObjectREFR* ref) {
    if (!LoadMantleAnims()) return false;
    static int door = -2, chest = -2;
    if (door == -2) {
        door = g_mantleAnims.Find("DoorPushOpenL_0cm_F_Ang0_FootL");
        chest = g_mantleAnims.Find("Demo_Front_OpenTreasureBox_Adult");
        if (door < 0 || chest < 0)
            spdlog::warn("doors: DoorPushOpenL / Demo_Front_OpenTreasureBox missing from OoTBridgeLinkAnims.bin (re-run "
                         "tools/bake_link_anims.py)");
    }
    const int ci = kind == Kind::Door ? door : chest;
    if (ci < 0) return false;
    g_run = {};
    g_run.kind = kind;
    g_run.ref = ref->GetHandle();
    g_run.id = ref->GetFormID();
    g_run.clip = ci;
    g_run.loadDoor = kind == Kind::Door && ref->extraList.GetByType<RE::ExtraTeleport>() != nullptr;
    // frames at 30/s: the door push touches at ~6, the arm is down at ~30; the lid comes up at ~30-36, the hands
    // leave it ~63
    g_run.triggerAt = kind == Kind::Chest ? 1.2f : g_run.loadDoor ? 0.6f : 0.3f;
    g_run.endAt = kind == Kind::Chest ? 2.1f : 0.95f;
    spdlog::info("{}: Link's own clip on {:08X} ({}), opened {:.1f} s in", kind == Kind::Door ? "doors" : "chests",
                 ref->GetFormID(), g_mantleAnims.clips[ci].name, g_run.triggerAt);
    return true;
}

void Fire(RE::PlayerCharacter* player) {
    g_run.triggered = true;
    auto r = g_run.ref.get();
    if (!r) {
        spdlog::info("doors: {:08X} is gone; nothing opened", g_run.id);
        return;
    }
    const bool ok = r->ActivateRef(player, 0, nullptr, 1, false);
    spdlog::info("{}: {:08X} activated at the clip's {} -> {}", g_run.kind == Kind::Door ? "doors" : "chests", g_run.id,
                 g_run.kind == Kind::Door ? "push" : "lid", ok ? "ok" : "refused");
}

// ActivateInFront's hook: true when this took the activation.
bool OnActivate(RE::PlayerCharacter* player, RE::TESObjectREFR* ref) {
    if (!ref || !player) return false;
    if (g_run.kind == Kind::Door || g_run.kind == Kind::Chest) {
        if (!g_run.triggered) return true;  // one at a time: the clip already opens something
    }
    auto* base = ref->GetBaseObject();
    if (!base) return false;
    const auto type = base->GetFormType();
    const bool locked = ref->IsLocked();
    if (type == RE::FormType::Door && g_cfg.ootDoor && !locked && StartClip(Kind::Door, ref)) return true;
    if (type == RE::FormType::Container && g_cfg.ootChest && !locked && IsChest(ref, base) && StartClip(Kind::Chest, ref))
        return true;
    if (!g_cfg.route || !Usable() || g_linkChild) return false;
    const char* what = nullptr;
    if (type == RE::FormType::Door) what = "a door";
    else if (type == RE::FormType::Container) what = "a container";
    else if (type == RE::FormType::NPC) {
        auto* actor = ref->As<RE::Actor>();
        if (actor && actor->IsDead()) what = "a corpse";
    } else if (AiTakes(type)) what = "an item";
    return what && ActivateThroughAi(player, ref, what);
}

// Every frame from PlayerUpdateHook (game time).
void Tick(RE::PlayerCharacter* player, float dt) {
    if (g_run.kind == Kind::None || !player) return;
    dt = std::clamp(dt, 0.0f, 0.1f);
    g_run.t += dt;
    const bool moving = g_linkSpeed > 0.5f;
    if (g_run.kind == Kind::Door || g_run.kind == Kind::Chest) {
        if (g_run.kind == Kind::Chest && !g_run.triggered && moving && !g_run.cancelled) {
            g_run.cancelled = true;
            g_run.endAt = g_run.t;
            spdlog::info("chests: Link moved off before {:08X} opened; not opened", g_run.id);
        }
        if (!g_run.triggered && !g_run.cancelled && g_run.t >= g_run.triggerAt) Fire(player);
        if (g_run.t > g_run.endAt + 0.4f || (g_run.cancelled && g_run.t > g_run.endAt + 0.25f)) g_run = {};
        return;
    }
    // AI's clip: until its flag drops (InteractEnd / IdleStop), with time limits for a clip that never came
    const bool busy = AiBusy();
    const bool menu = MenuOpen();
    if (busy) g_run.sawBusy = true;
    if (menu) {
        g_run.menuSeen = true;
        g_run.menuGoneFor = 0.0f;
    } else if (g_run.menuSeen) {
        g_run.menuGoneFor += dt;
    }
    g_run.quietFor = busy ? 0.0f : g_run.quietFor + dt;
    if (!g_run.watchdog && g_run.sawBusy && busy && !menu && !g_run.menuSeen && g_run.t > 3.0f && g_ai.stored &&
        g_ai.stored[0] != 0 && g_ai.triggerStored) {
        g_run.watchdog = true;
        spdlog::warn("animated interactions: {:08X} still waiting for its clip after 3 s - opening it via its "
                     "TriggerStored", g_run.id);
        g_ai.triggerStored();
    }
    const bool done = (g_run.sawBusy && g_run.quietFor > 0.15f) || (!g_run.sawBusy && g_run.t > 0.5f) ||
                      (!menu && !g_run.menuSeen && g_run.t > 5.0f) || (g_run.menuSeen && g_run.menuGoneFor > 2.5f);
    if (done) {
        spdlog::info("animated interactions: {:08X} done after {:.1f} s{}", g_run.id, g_run.t,
                     g_run.sawBusy ? "" : " (it played nothing)");
        g_run = {};
    }
}

// ---- 3. Link's model during AI's clip ----------------------------------------------------------------------------
// LinkModelFrame, before choosing who poses the model.
int PoseMode() {
    g_poseMode = 0;
    if (g_run.kind == Kind::Ai && g_cfg.pose && g_run.sawBusy && !g_linkChild && g_engaged)
        g_poseMode = g_linkSpeed > 0.5f ? 1 : 2;
    return g_poseMode;
}
bool HoldsHeading() { return g_poseMode == 2; }
bool ShowAnimObjects() { return g_poseMode != 0; }

// HideBodyParts: AI's item in the hand stays drawn while Link's hands are Skyrim's.
bool KeepVisible(RE::NiAVObject* o) {
    if (!ShowAnimObjects() || !o) return false;
    const char* n = o->name.c_str();
    if (!n || std::strncmp(n, "AnimObject", 10) != 0) return false;
    RE::BSVisit::TraverseScenegraphGeometries(o, [](RE::BSGeometry* g) {
        if (g->GetAppCulled()) g->SetAppCulled(false);
        return RE::BSVisit::BSVisitControl::kContinue;
    });
    if (o->GetAppCulled()) o->SetAppCulled(false);
    return true;
}

// After posing: AI's item from Skyrim's hand onto Link's wrist (the two skeletons differ by a few centimetres).
std::unordered_map<RE::NiAVObject*, RE::NiTransform> g_animObjLocal;
void AfterPose(RE::NiNode* player3D) {
    if (!ShowAnimObjects() || !player3D) {
        g_animObjLocal.clear();
        return;
    }
    static constexpr std::pair<const char*, const char*> kHands[] = {{"NPC R Hand [RHnd]", "Wrist_R"},
                                                                     {"NPC L Hand [LHnd]", "Wrist_L"}};
    for (const auto& [skyName, ootName] : kHands) {
        auto* hand = player3D->GetObjectByName(skyName);
        auto* handNode = hand ? hand->AsNode() : nullptr;
        auto* wrist = LinkJoint(ootName);
        if (!handNode || !wrist) continue;
        const RE::NiPoint3 delta = wrist->world.translate - handNode->world.translate;
        const float s = handNode->world.scale > 1e-4f ? handNode->world.scale : 1.0f;
        for (auto& c : handNode->GetChildren()) {
            if (!c || !c->name.c_str() || std::strncmp(c->name.c_str(), "AnimObject", 10) != 0) continue;
            auto [it, fresh] = g_animObjLocal.try_emplace(c.get(), c->local);
            c->local.translate = it->second.translate + handNode->world.rotate.Transpose() * delta / s;
            RE::NiUpdateData u{};
            c->Update(u);
        }
    }
}

// ApplyLinkPose's overlay chain: the door push / chest opening over OoT's live pose.
void PoseOverlay() {
    if ((g_run.kind != Kind::Door && g_run.kind != Kind::Chest) || g_run.clip < 0 || !g_mantleAnims.ok) return;
    const float t = std::min(g_run.t, g_run.endAt);
    const float in = std::clamp(g_run.t / 0.12f, 0.0f, 1.0f);
    const float out = std::clamp(1.0f - (g_run.t - g_run.endAt) / (g_run.cancelled ? 0.25f : 0.4f), 0.0f, 1.0f);
    const float w = Smooth01(std::min(in, out));
    // the door: arms and back (his OoT legs keep their stance or walk); the chest: the whole body bends over it
    swim::Overlay(g_run.clip, t, w, true, g_run.kind == Kind::Door);
}

void OnDataLoaded() {
    if (!g_ai.loaded) return;
    spdlog::info("animated interactions: {} - follow's A {} (AnimIntRoute), Link copies its clips {} (AnimIntPose); "
                 "Link's own door push {}, chest opening {}",
                 g_ai.hooksOk ? "hooks repaired / in place" : "hooks NOT verified", g_cfg.route && Usable() ? "goes through it" : "doesn't use it",
                 g_cfg.pose ? "on" : "off", g_cfg.ootDoor ? "on" : "off", g_cfg.ootChest ? "on" : "off");
    if (auto* dh = RE::TESDataHandler::GetSingleton(); dh && !dh->LookupModByName("Animated Interactions.esp"))
        spdlog::warn("animated interactions: its DLL is loaded but Animated Interactions.esp isn't - its idles won't play");
}

}  // namespace animint

// ---- Better Third Person Selection 0.9.0 (same batch) --------------------------------------------------------------
// Its 3D selection widget marks the object IT would activate (its SelectionHook picks the crosshair target), but while
// OoT has the pad follow's A activates FindInFront's target, and its own Activate hook never runs (Skyrim's Activate
// input is refused): the widget pointed at the wrong thing. Its exported RequestPluginAPI(0) returns a BTPS_API whose
// vtable slot 2 is HideSelectionWidget(std::string source) and slot 3 ShowSelectionWidget(std::string source) (read from
// the std::function lambdas each slot builds; slots 0-1 and 4-9 are other calls). The widget is hidden under the
// source "OoTBridge" while OoT has the pad and shown again when Skyrim gets it back. The source is short (SSO, no heap
// crosses the two CRTs; BTPS's callee destroys the by-value string, as MSVC passes it).
namespace btps {

struct Api {
    virtual void Slot0() = 0;
    virtual void Slot1() = 0;
    virtual void HideSelectionWidget(std::string source) = 0;
    virtual void ShowSelectionWidget(std::string source) = 0;
};
Api* g_api = nullptr;
int g_hidden = -1;  // last applied: 1 hidden by us, 0 shown

void OnDataLoaded() {
    HMODULE mod = ::GetModuleHandleW(L"BetterThirdPersonSelection.dll");
    if (!mod) return;
    using Req = void* (*)(int);
    auto* req = reinterpret_cast<Req>(::GetProcAddress(mod, "RequestPluginAPI"));
    g_api = req ? static_cast<Api*>(req(0)) : nullptr;
    spdlog::info("selection: Better Third Person Selection loaded; {}", g_api ? "its widget is hidden while OoT has the pad "
                 "(follow's A uses its own target)" : "its API isn't there - its widget may mark another object than A uses");
}

// Every frame (main thread): who has the pad.
void Tick() {
    if (!g_api) return;
    const int want = (g_blockGameplay.load(std::memory_order_relaxed) || g_blockPadOnly.load(std::memory_order_relaxed)) ? 1 : 0;
    if (want == g_hidden) return;
    g_hidden = want;
    if (want) g_api->HideSelectionWidget("OoTBridge");
    else g_api->ShowSelectionWidget("OoTBridge");
    spdlog::info("selection: Better Third Person Selection's widget {}", want ? "hidden (OoT has the pad)" : "shown again");
}

}  // namespace btps
