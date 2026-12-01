// Underwater NG and Underwater Bubbles with OoT Link's swimming and diving (user, 2026-12-01: "i added underwater NG can
// you make sure our diving system is compatible, and see if there are any improvements to be made using this mod", then
// "also make sure underwater bubbles is compatible"). Included by plugin.cpp after LinkJoint (needs swim::, g_link,
// g_engaged, LinkJoint).
//
// What they do (Underwater NG 1.0.1.4: README, DLL strings, UnderwaterNG.esp; Underwater Bubbles 2.2: its INI, DLL, NIF):
//  - Both blow breath bubbles from an art object whose NIF attaches to the actor's "NPC Head [Head]" (bubbles.nif,
//    AttachT). Underwater NG also has drowning bubbles and, out of the water, drips (on the head / spine).
//  - Underwater NG: underwater visibility, audio, wetness, temperature, disease, a Diving skill (perks 0x850-0x856), and
//    buoyancy - a vertical drift added at the player's movement stage plus extra stamina / air use for heavy worn gear.
//
// Where they meet follow mode:
//  - The bubbles came from the wrong place. While following, the hidden Skyrim skeleton walks upright at the player's
//    position, and in water that position is the surface (swim_core.inl: the swim clips' origin is the surface, Link's
//    head is there and his body hangs below it). Swimming, the Skyrim head is ~1.5 m over the water (no bubbles, fine);
//    diving, it is ~1.5 m above Link's real head, so the bubbles rose from empty water over him. Here, while Link is in
//    the water, the Skyrim head node is moved onto Link's own Head joint each frame (after LinkModelFrame posed him), so
//    both mods' bubbles - and Underwater NG's drowning stream - come from Link's mouth. Its old place is put back when he
//    leaves the water. INI UnderwaterHeadSync.
//  - Buoyancy: follow mode pins the player where OoT's step and swim_core.inl put him every frame (plugin.cpp
//    SetPosition), so Underwater NG's drift never moves Link - sinking is the Iron Boots' job, as in OoT. Nothing to do.
//  - Air: Link's air is his stamina (swim_core.inl, user 2026-11-29); Water Breathing (the Zora Tunic, potions, Argonians)
//    stops it. Underwater NG's Deep Lungs perk gives "a short grace period at the start of a dive" through its own effect
//    (UnderwaterNG_DeepLungsMGEF): while that effect is on the player, Link's air doesn't drain either. INI UnderwaterNGDeepLungs.
//  - Swim speed: Underwater NG's "Base swim speed" (25-200 %, its Buoyancy page, fBaseSwimSpeedPercent in
//    SKSE\Plugins\UnderwaterNG.ini) scales voluntary Skyrim swimming, which follow mode replaces. Link's swim pace takes it
//    too, so the one slider sets both. Read at load and every 5 s (the menu saves as you drag). INI UnderwaterNGSwimSpeed.
//  - Both mods together blow two sets of breath bubbles: logged as a warning (turn one off - Underwater NG's
//    "Breath bubbles" toggle on its Wetness, Bubbles & Effects page, or the Underwater Bubbles mod).
namespace uwcompat {

using Clock = std::chrono::steady_clock;

struct Config {
    bool headSync = true, deepLungs = true, swimSpeed = true;
    bool loaded = false;
} g_cfg;

bool g_ung = false, g_bubbles = false;  // the DLLs are loaded
RE::EffectSetting* g_deepLungs = nullptr;

void LoadSettings() {
    g_cfg.loaded = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) continue;
        auto trim = [](std::string v) {
            const auto a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
        };
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        try {
            if (key == "UnderwaterHeadSync") g_cfg.headSync = std::stoi(value) != 0;
            else if (key == "UnderwaterNGDeepLungs") g_cfg.deepLungs = std::stoi(value) != 0;
            else if (key == "UnderwaterNGSwimSpeed") g_cfg.swimSpeed = std::stoi(value) != 0;
        } catch (...) {
        }
    }
    g_ung = GetModuleHandleW(L"UnderwaterNG.dll") != nullptr;
    g_bubbles = GetModuleHandleW(L"UnderwaterBubbles.dll") != nullptr;
    if (auto* dh = RE::TESDataHandler::GetSingleton(); dh && g_ung)
        g_deepLungs = dh->LookupForm<RE::EffectSetting>(0x830, "UnderwaterNG.esp");  // UnderwaterNG_DeepLungsMGEF
    spdlog::info("underwater: Underwater NG {}, Underwater Bubbles {}; UnderwaterHeadSync={} UnderwaterNGDeepLungs={} ({}) "
                 "UnderwaterNGSwimSpeed={}",
                 g_ung ? "loaded" : "not loaded", g_bubbles ? "loaded" : "not loaded", g_cfg.headSync, g_cfg.deepLungs,
                 g_deepLungs ? "effect found" : "no effect", g_cfg.swimSpeed);
    if (g_ung && g_bubbles)
        spdlog::warn("underwater: both Underwater NG and Underwater Bubbles blow breath bubbles - two sets on Link; turn "
                     "one off (Underwater NG: Wetness, Bubbles & Effects > Breath bubbles)");
}

// Deep Lungs' grace on the player: Link's air (stamina) doesn't drain (swim_core.inl asks).
bool BreathesFreely(RE::PlayerCharacter* player) {
    if (!g_cfg.loaded) LoadSettings();
    if (!g_cfg.deepLungs || !g_deepLungs || !player) return false;
    auto* mt = player->AsMagicTarget();
    return mt && mt->HasMagicEffect(g_deepLungs);
}

// Underwater NG's Base swim speed -> swim::g_baseSpeedMult.
void ReadSwimSpeed() {
    static Clock::time_point last{};
    const auto now = Clock::now();
    if (now - last < std::chrono::seconds(5)) return;
    last = now;
    float mult = 1.0f;
    if (g_cfg.swimSpeed && g_ung) {
        std::ifstream f("Data\\SKSE\\Plugins\\UnderwaterNG.ini");
        std::string line;
        while (std::getline(f, line)) {
            const auto eq = line.find('=');
            if (eq == std::string::npos || line.find("fBaseSwimSpeedPercent") == std::string::npos) continue;
            try {
                mult = std::clamp(std::stof(line.substr(eq + 1)), 25.0f, 200.0f) / 100.0f;
            } catch (...) {
            }
        }
    }
    if (std::abs(mult - swim::g_baseSpeedMult) > 0.001f) {
        spdlog::info("underwater: Link's swim pace x{:.2f} (Underwater NG's Base swim speed)", mult);
        swim::g_baseSpeedMult = mult;
    }
}

// ---- the Skyrim head on Link's head while he is in the water ----
struct HeadState {
    bool on = false;
    RE::NiPoint3 savedLocal{};
    RE::NiPointer<RE::NiAVObject> head;
} g_head;

void RestoreHead(const char* why) {
    if (!g_head.on) return;
    g_head.on = false;
    if (auto* h = g_head.head.get()) {
        h->local.translate = g_head.savedLocal;
        RE::NiUpdateData u{};
        h->Update(u);
    }
    g_head.head.reset();
    spdlog::info("underwater: Skyrim head back in place ({})", why);
}

void SyncHead(RE::PlayerCharacter* player) {
    const bool inWater = swim::Active() || swim::g_bed;
    if (!g_cfg.headSync || !g_engaged || !inWater || !g_link.shown || !player || player->IsDead()) {
        RestoreHead(!inWater ? "out of the water" : "follow / model off");
        return;
    }
    auto* root = player->Get3D(false);
    auto* head = root ? root->GetObjectByName("NPC Head [Head]") : nullptr;
    auto* link = LinkJoint("Head");
    if (!head || !head->parent || !link) {
        RestoreHead("no head node");
        return;
    }
    if (g_head.on && g_head.head.get() != head) RestoreHead("skeleton changed");
    if (!g_head.on) {
        g_head.on = true;
        g_head.head.reset(head);
        g_head.savedLocal = head->local.translate;
        const auto d = head->world.translate - link->world.translate;
        spdlog::info("underwater: Skyrim head moved onto Link's head for the bubbles (was {:.0f} u away, {:+.0f} u up)",
                     d.Length(), d.z);
    }
    const auto& pw = head->parent->world;
    const float s = pw.scale > 1e-4f ? pw.scale : 1.0f;
    head->local.translate = (pw.rotate.Transpose() * (link->world.translate - pw.translate)) / s;
    RE::NiUpdateData u{};
    head->Update(u);
}

// PlayerUpdate, after LinkModelFrame (Link's joints are where they are drawn this frame).
void Frame(RE::PlayerCharacter* player) {
    if (!g_cfg.loaded) LoadSettings();
    ReadSwimSpeed();
    SyncHead(player);
}

}  // namespace uwcompat
