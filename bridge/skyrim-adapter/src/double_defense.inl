// The Double Defense perk (user, 2026-11-29: "can you add a high level perk that is the same as the Double Defense
// upgrade in oot? it would add a gold trim around the hearts just like in oot as well"). Included by plugin.cpp
// inside its anonymous namespace after hearts_hud.inl (needs g_hearts, NowNs).
//
// The perk: PERK OoTBridge_DoubleDefense in OoTBridgeDoubleDefense.esp (tools/make_double_defense_esp.py; a light
// plugin, master Skyrim.esm, needs Light Armor 90). OoT's Double Defense halves the damage Link takes; the perk's own
// entry points do it (Skyrim applies them, follow mode or not): Mod Incoming Damage x DoubleDefenseFactor (weapons,
// arrows, bashes, creatures) and Mod Incoming Spell Magnitude x DoubleDefenseFactor for fire / frost / shock spells
// (destruction, dragon breath). The factor in the plugin is 0.5; at data load both entries are set from the INI.
// The perk is hung in the Light Armor constellation as a second child of Matching Set (Skyrim.esm 0x51B17, else the
// perk named "Matching Set", else the tree's root) - beside Deft Movement at the top - on the nearest free grid cell,
// by adding a BGSSkillPerkTreeNode at run time, as great_spin.inl does: no skill tree record is overridden.
//
// The look (the remake's P_DoubleDefense panes, hearts_hud.inl): while the player has the perk the hearts have the
// gold rim (hearts.dds row 1); when it is gained the rims flash white and glow, heart by heart (DefenceBorn).

namespace doubledefense {

struct Cfg {
    bool on = true;        // off: the perk does nothing (factor 1) and the hearts stay plain
    float factor = 0.5f;   // damage taken x this
    bool look = true;      // the gold rim on the hearts
} g_cfg;

constexpr const char* kPlugin = "OoTBridgeDoubleDefense.esp";
constexpr RE::FormID kPerkLocal = 0x800;
constexpr RE::FormID kMatchingSet = 0x51B17;  // Skyrim.esm, Light Armor 70

RE::BGSPerk* g_perk = nullptr;

void LoadSettings() {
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
            if (key == "DoubleDefense") g_cfg.on = std::stoi(value) != 0;
            if (key == "DoubleDefenseLook") g_cfg.look = std::stoi(value) != 0;
            if (key == "DoubleDefenseFactor") g_cfg.factor = std::clamp(std::stof(value), 0.0f, 1.0f);
        } catch (...) {
        }
    }
    spdlog::info("double defense: DoubleDefense={} factor {:.2f}, look {}", g_cfg.on, g_cfg.factor, g_cfg.look);
}

// Both entry points' multiplier (the plugin's 0.5) from the INI.
void SetFactor() {
    const float k = g_cfg.on ? g_cfg.factor : 1.0f;
    int set = 0;
    for (auto* e : g_perk->perkEntries) {
        if (!e || e->GetType() != RE::PERK_ENTRY_TYPE::kEntryPoint) continue;
        auto* ep = static_cast<RE::BGSEntryPointPerkEntry*>(e);
        auto* fd = ep->functionData;
        if (!fd || fd->GetType() != RE::BGSEntryPointFunctionData::ENTRY_POINT_FUNCTION_DATA::kOneValue) continue;
        static_cast<RE::BGSEntryPointFunctionDataOneValue*>(fd)->data = k;
        ++set;
    }
    spdlog::info("double defense: damage taken x{:.2f} ({} entry points)", k, set);
}

// ---- the perk in the Light Armor tree (kDataLoaded) ----
void InstallPerk() {
    LoadSettings();
    auto* dh = RE::TESDataHandler::GetSingleton();
    g_perk = dh ? dh->LookupForm<RE::BGSPerk>(kPerkLocal, kPlugin) : nullptr;
    if (!g_perk) {
        spdlog::warn("double defense: {} is not in the load order: no Double Defense perk (tick it in the mod manager)",
                     kPlugin);
        return;
    }
    SetFactor();
    auto* av = RE::ActorValueList::GetActorValueInfo(RE::ActorValue::kLightArmor);
    if (!av || !av->perkTree) {
        spdlog::warn("double defense: no Light Armor perk tree; the perk can't be placed");
        return;
    }
    std::vector<RE::BGSSkillPerkTreeNode*> nodes;
    std::vector<RE::BGSSkillPerkTreeNode*> todo{av->perkTree};
    while (!todo.empty()) {
        auto* n = todo.back();
        todo.pop_back();
        if (!n || std::find(nodes.begin(), nodes.end(), n) != nodes.end()) continue;
        nodes.push_back(n);
        for (auto* c : n->children) todo.push_back(c);
    }
    std::uint32_t maxIndex = 0;
    RE::BGSSkillPerkTreeNode *byId = nullptr, *byName = nullptr;
    std::vector<std::pair<std::int64_t, std::int64_t>> used;
    for (auto* n : nodes) {
        maxIndex = std::max(maxIndex, n->index);
        used.emplace_back(n->perkGridX, n->perkGridY);
        if (n->perk == g_perk) {
            spdlog::info("double defense: the perk is already in the Light Armor tree (node {})", n->index);
            return;
        }
        if (n->perk && n->perk->GetFormID() == kMatchingSet) byId = n;
        if (n->perk && n->perk->GetName() && std::string_view(n->perk->GetName()) == "Matching Set") byName = n;
        spdlog::info("double defense: Light Armor node {} {} grid ({}, {}), {} children", n->index,
                     n->perk ? n->perk->GetName() : "(root)", n->perkGridX, n->perkGridY, n->children.size());
    }
    auto* parent = byId ? byId : byName ? byName : av->perkTree;
    // the nearest free grid cell, above the parent first (the constellation grows upward), beside Deft Movement
    static constexpr int kTry[][2] = {{0, 1}, {1, 1}, {-1, 1}, {1, 0}, {-1, 0}, {0, 2}, {1, 2}, {-1, 2}, {2, 1},
                                      {-2, 1}, {2, 2}, {-2, 2}, {2, 0}, {-2, 0}, {0, 3}, {1, 3}, {-1, 3}};
    std::int64_t gx = parent->perkGridX, gy = static_cast<std::int64_t>(parent->perkGridY) + 1;
    for (auto& t : kTry) {
        const std::int64_t x = static_cast<std::int64_t>(parent->perkGridX) + t[0];
        const std::int64_t y = static_cast<std::int64_t>(parent->perkGridY) + t[1];
        if (x >= 0 && y >= 0 &&
            std::find(used.begin(), used.end(), std::pair<std::int64_t, std::int64_t>{x, y}) == used.end()) {
            gx = x;
            gy = y;
            break;
        }
    }
    auto* node = new RE::BGSSkillPerkTreeNode(static_cast<std::int32_t>(maxIndex + 1), av);
    node->perk = g_perk;
    node->unk48 = parent->unk48;
    node->perkGridX = static_cast<std::uint32_t>(gx);
    node->perkGridY = static_cast<std::uint32_t>(gy);
    node->horizontalPosition = 0.0f;
    node->verticalPosition = 0.0f;
    node->associatedSkill = av;
    parent->children.push_back(node);
    node->parents.push_back(parent);
    spdlog::info("double defense: perk {:08X} placed in the Light Armor tree as node {} under {} at grid ({}, {})",
                 g_perk->GetFormID(), node->index, parent->perk ? parent->perk->GetName() : "the root", gx, gy);
}

bool Owned(RE::PlayerCharacter* p) { return g_cfg.on && g_perk && p && p->HasPerk(g_perk); }

// Every tick: the hearts' gold rim, and the flash when the perk is gained (not when a save that has it loads).
void Tick(RE::PlayerCharacter* player, bool loaded) {
    static bool known = false, had = false;
    if (!loaded || !player) {
        known = false;  // a load: the next owned state is the save's, not a gain
        g_hearts.doubleDefense = false;
        return;
    }
    const bool has = Owned(player);
    if (known && has && !had) {
        g_hearts.ddGainNs = NowNs();
        spdlog::info("double defense: gained - hearts take the gold rim, damage taken x{:.2f}", g_cfg.factor);
    } else if (known && !has && had) {
        spdlog::info("double defense: lost");
    }
    known = true;
    had = has;
    g_hearts.doubleDefense = has && g_cfg.look;
}

}  // namespace doubledefense
