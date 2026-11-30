// The Zora and Goron tunics (user, 2026-11-29: "add in the zora and gorgon tunic, zora tunic will let you breathe
// underwater ... the gorgon tunic would do ... a high fire resist"; "zora tunic can also give frost resist on top of
// underwater breathing, as well as letting you swim in cold water without penalties for survival mode and mods that add
// debuffs to cold water"; "add some type of guard where child link is never in a situation where these tunics are
// equipped"). Included by plugin.cpp inside its anonymous namespace after item_models.inl (needs g_link, g_linkChild,
// g_engaged and itemmenu's WornTunic()).
//
// The look: adult Link's NIF holds all three tunics (tools/export_oot_skeleton_nif.py): shapes Tunic_Kokiri_*,
// Tunic_Goron_*, Tunic_Zora_*, every one skinned to OoT's skeleton like the Kokiri tunic, so the streamed pose and the
// remake's cloth (oot_cloth.inl: the Ph_SkirtAdult / Collar / Belt / Cap bones) move them the same. Only the worn
// tunic's shapes are shown. Child Link's NIF has no Tunic_ shapes: he is never touched.
// Which tunic: itemmenu::WornTunic() - OoT's PlayerStatus.EquipArmor as the reader publishes it (so a tunic changed in
// OoT's own menu shows too), or the one just chosen in the Equipment tab; always the Kokiri one for child Link (the
// reader also puts OoT's child back in the Kokiri tunic and the adult's back on when he grows up).
//
// The effects: OoTBridgeTunics.esp (tools/make_tunics_esp.py, a light plugin) has two abilities on Skyrim's own
// constant effects - OoTBridge_ZoraTunic (water breathing + frost resistance) and OoTBridge_GoronTunic (fire
// resistance). The player has the worn tunic's ability while following adult Link, never otherwise (re-checked every
// tick, so a save or a reload can't leave one behind). Magnitudes come from the INI at data load.
// Cold water: Survival Mode chills a swimmer through one ability, Survival_FreezingWaterCheckSpell (its effect's
// condition: IsSwimming == 1; its script then adds cold and casts the freezing water damage). At data load every effect
// of that spell (and of the spells listed in ColdWaterSpells) gets one more condition in front: HasSpell
// OoTBridge_ZoraTunic == 0. The game re-checks ability conditions by itself, so while the Zora tunic is worn the cold
// water effect never starts; nothing is written into the save.
// Extras (user, 2026-11-29: "Yes, add them"): the Zora Tunic swims faster (swim::g_speedMult) and its swim dash costs
// less stamina (swim::g_dashCostMult); the Goron Tunic cuts fire's lingering burns short (a hostile fire effect with a
// duration on the player is dispelled after GoronTunicBurnMax seconds: dragon breath, fire runes, burning DoTs from
// mods) and shrugs off a stagger that starts right after a fire hit (dragon fireballs; the Iron Boots' way of ending it).

namespace tunics {

struct Cfg {
    bool on = true;
    float zoraFrost = 50.0f;   // % frost resistance
    float goronFire = 75.0f;   // % fire resistance (Skyrim caps the total at 85)
    bool coldWater = true;     // the Zora tunic keeps freezing water from chilling
    std::string coldSpells;    // more cold-water spells: "Plugin.esp|0x123, Other.esp|0x456"
    float zoraSwim = 1.5f;     // swimming pace x this
    float zoraDash = 0.5f;     // swim dash stamina x this
    float burnMax = 0.5f;      // s a hostile fire effect may last on the Goron Tunic's wearer (0 = no cut)
    bool fireStagger = true;   // the Goron Tunic shrugs off staggers from fire hits
} g_cfg;
RE::BGSKeyword* g_kwFire = nullptr;  // Skyrim.esm MagicDamageFire
std::atomic<long long> g_fireHitNs{0};  // the player's last hit by a fire spell (TESHitEvent)

constexpr const char* kPlugin = "OoTBridgeTunics.esp";
constexpr RE::FormID kZoraLocal = 0x800, kGoronLocal = 0x801;
RE::SpellItem* g_zora = nullptr;
RE::SpellItem* g_goron = nullptr;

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
            if (key == "Tunics") g_cfg.on = std::stoi(value) != 0;
            if (key == "ZoraTunicFrostResist") g_cfg.zoraFrost = std::clamp(std::stof(value), 0.0f, 100.0f);
            if (key == "GoronTunicFireResist") g_cfg.goronFire = std::clamp(std::stof(value), 0.0f, 100.0f);
            if (key == "ZoraTunicColdWater") g_cfg.coldWater = std::stoi(value) != 0;
            if (key == "ColdWaterSpells") g_cfg.coldSpells = value;
            if (key == "ZoraTunicSwimSpeed") g_cfg.zoraSwim = std::clamp(std::stof(value), 0.5f, 3.0f);
            if (key == "ZoraTunicDashCost") g_cfg.zoraDash = std::clamp(std::stof(value), 0.0f, 1.0f);
            if (key == "GoronTunicBurnMax") g_cfg.burnMax = std::clamp(std::stof(value), 0.0f, 60.0f);
            if (key == "GoronTunicFireStagger") g_cfg.fireStagger = std::stoi(value) != 0;
        } catch (...) {
        }
    }
    spdlog::info("tunics: Tunics={} Zora frost {:.0f}%, swim x{:.2f}, dash cost x{:.2f}, cold water {} (extra spells \"{}\"); "
                 "Goron fire {:.0f}%, burns cut after {:.1f} s, fire staggers shrugged off {}",
                 g_cfg.on, g_cfg.zoraFrost, g_cfg.zoraSwim, g_cfg.zoraDash, g_cfg.coldWater, g_cfg.coldSpells,
                 g_cfg.goronFire, g_cfg.burnMax, g_cfg.fireStagger);
}

// One effect's resistance magnitude (the effect with that actor value) := value.
void SetResist(RE::SpellItem* s, RE::ActorValue av, float value) {
    for (auto* e : s->effects) {
        if (e && e->baseEffect && e->baseEffect->data.primaryAV == av) e->effectItem.magnitude = value;
    }
}

// "HasSpell OoTBridge_ZoraTunic == 0" in front of each of the spell's effects' conditions (AND with the rest).
int GuardColdSpell(RE::SpellItem* s) {
    int n = 0;
    for (auto* e : s->effects) {
        if (!e) continue;
        bool already = false;
        for (auto* c = e->conditions.head; c; c = c->next) {
            already = already || (c->data.functionData.function.get() == RE::FUNCTION_DATA::FunctionID::kHasSpell &&
                                  c->data.functionData.params[0] == g_zora);
        }
        if (already) continue;
        auto* c = new RE::TESConditionItem();
        c->data.dataID = 0;
        c->data.object = RE::CONDITIONITEMOBJECT::kSelf;
        c->data.functionData.function = RE::FUNCTION_DATA::FunctionID::kHasSpell;
        c->data.functionData.params[0] = g_zora;
        c->data.functionData.params[1] = nullptr;
        c->data.comparisonValue.f = 0.0f;
        c->data.flags.isOR = false;
        c->data.flags.global = false;
        c->data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kEqualTo;
        c->next = e->conditions.head;
        e->conditions.head = c;
        ++n;
    }
    return n;
}

// A spell (or other magic item) with a fire damage effect.
bool IsFire(RE::FormID id) {
    auto* f = id ? RE::TESForm::LookupByID(id) : nullptr;
    auto* mi = f ? f->As<RE::MagicItem>() : nullptr;
    if (!mi || !g_kwFire) return false;
    for (auto* e : mi->effects) {
        if (e && e->baseEffect && e->baseEffect->HasKeyword(g_kwFire)) return true;
    }
    return false;
}

// The player hit by fire: noted for the Goron Tunic's stagger shrug.
struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    static HitSink* Get() {
        static HitSink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (e && e->target && e->target->IsPlayerRef() && IsFire(e->source)) g_fireHitNs = NowNs();
        return RE::BSEventNotifyControl::kContinue;
    }
};

// kDataLoaded: the abilities, their magnitudes, the cold-water guards.
void Install() {
    LoadSettings();
    g_kwFire = RE::TESForm::LookupByID<RE::BGSKeyword>(0x1CEAD);
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton(); events && g_cfg.on) {
        events->AddEventSink<RE::TESHitEvent>(HitSink::Get());
    }
    auto* dh = RE::TESDataHandler::GetSingleton();
    g_zora = dh ? dh->LookupForm<RE::SpellItem>(kZoraLocal, kPlugin) : nullptr;
    g_goron = dh ? dh->LookupForm<RE::SpellItem>(kGoronLocal, kPlugin) : nullptr;
    if (!g_zora || !g_goron) {
        spdlog::warn("tunics: {} is not in the load order: the tunics only change Link's look (tick it in the mod manager)",
                     kPlugin);
        return;
    }
    SetResist(g_zora, RE::ActorValue::kResistFrost, g_cfg.zoraFrost);
    SetResist(g_goron, RE::ActorValue::kResistFire, g_cfg.goronFire);
    if (!g_cfg.on || !g_cfg.coldWater) return;
    std::vector<std::pair<std::string, RE::FormID>> list{{"ccQDRSSE001-SurvivalMode.esl", 0x883}};  // the freezing water check
    std::stringstream ss(g_cfg.coldSpells);
    std::string item;
    while (std::getline(ss, item, ',')) {
        const auto bar = item.find('|');
        if (bar == std::string::npos) continue;
        auto trim = [](std::string v) {
            const auto a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
        };
        try {
            list.emplace_back(trim(item.substr(0, bar)), static_cast<RE::FormID>(std::stoul(trim(item.substr(bar + 1)), nullptr, 0)));
        } catch (...) {
            spdlog::warn("tunics: ColdWaterSpells entry \"{}\" not understood (Plugin.esp|0x123)", item);
        }
    }
    for (auto& [plugin, id] : list) {
        auto* s = dh->LookupForm<RE::SpellItem>(id & 0xFFFFFF, plugin);
        if (!s) {
            if (plugin.rfind("ccQDRSSE001", 0) != 0) spdlog::warn("tunics: cold-water spell {}|{:#x} not found", plugin, id);
            continue;
        }
        spdlog::info("tunics: cold-water spell {:08X} \"{}\" ({}): {} effects now need the Zora Tunic off", s->GetFormID(),
                     s->GetName(), plugin, GuardColdSpell(s));
    }
}

// The worn tunic's shapes shown, the others hidden. Shapes are found once per model (root).
struct Looks {
    RE::NiPointer<RE::NiNode> root;
    std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, int>> shapes;  // shape, tunic (0 Kokiri, 1 Goron, 2 Zora)
    int shown = -1;
} g_looks;

void Dress(int tunic) {
    RE::NiNode* root = g_link.root.get();
    if (root != g_looks.root.get()) {
        g_looks = Looks{};
        g_looks.root.reset(root);
        int count[3] = {0, 0, 0};
        if (root) {
            std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
                if (!o) return;
                if (o->AsGeometry()) {
                    const std::string_view n(o->name.c_str());
                    const int k = n.rfind("Tunic_Kokiri_", 0) == 0  ? 0
                                  : n.rfind("Tunic_Goron_", 0) == 0 ? 1
                                  : n.rfind("Tunic_Zora_", 0) == 0  ? 2
                                                                    : -1;
                    if (k >= 0) {
                        g_looks.shapes.emplace_back(RE::NiPointer<RE::NiAVObject>(o), k);
                        ++count[k];
                    }
                }
                if (auto* nn = o->AsNode()) {
                    for (auto& ch : nn->GetChildren()) walk(ch.get());
                }
            };
            walk(root);
        }
        if (root && !g_linkChild) {
            spdlog::info("tunics: Link's model has {} Kokiri, {} Goron, {} Zora tunic shapes{}", count[0], count[1], count[2],
                         count[1] + count[2] ? "" : " (an older NIF: rebuild linkadult_oot.nif for the tunics)");
        }
    }
    if (g_looks.shapes.empty() || tunic == g_looks.shown) return;
    // a tunic the model lacks: keep the Kokiri one
    const bool has = std::any_of(g_looks.shapes.begin(), g_looks.shapes.end(), [&](auto& p) { return p.second == tunic; });
    const int show = has ? tunic : 0;
    for (auto& [o, k] : g_looks.shapes) o->SetAppCulled(k != show);
    g_looks.shown = tunic;
    spdlog::info("tunics: Link wears the {} tunic", show == 1 ? "Goron" : show == 2 ? "Zora" : "Kokiri");
}

// The worn tunic's ability while following adult Link; none otherwise.
void Effects(RE::PlayerCharacter* player, int tunic, bool active) {
    if (!player || !g_zora || !g_goron) return;
    const auto keep = [&](RE::SpellItem* s, bool want) {
        const bool has = player->HasSpell(s);
        if (want && !has) {
            player->AddSpell(s);
            spdlog::info("tunics: {} ability on", s->GetName());
        } else if (!want && has) {
            player->RemoveSpell(s);
            spdlog::info("tunics: {} ability off", s->GetName());
        }
    };
    keep(g_zora, active && tunic == 2);
    keep(g_goron, active && tunic == 1);
}

// The Goron Tunic's extras: lingering fire effects cut short, a stagger right after a fire hit ended.
void GoronExtras(RE::PlayerCharacter* player) {
    if (g_cfg.burnMax > 0.0f && g_kwFire) {
        std::vector<RE::ActiveEffect*> cut;
        auto* mt = player->AsMagicTarget();
        if (auto* list = mt ? mt->GetActiveEffectList() : nullptr) {
            for (auto* ae : *list) {
                auto* mg = ae && ae->effect ? ae->effect->baseEffect : nullptr;
                if (!mg || ae->duration <= 0.0f || ae->elapsedSeconds <= g_cfg.burnMax ||
                    ae->flags.any(RE::ActiveEffect::Flag::kDispelled) || !mg->IsDetrimental() || !mg->HasKeyword(g_kwFire)) {
                    continue;
                }
                cut.push_back(ae);
            }
        }
        for (auto* ae : cut) {
            spdlog::info("tunics: Goron Tunic: \"{}\" burn cut after {:.1f} of {:.1f} s",
                         ae->effect->baseEffect->GetName(), ae->elapsedSeconds, ae->duration);
            ae->Dispel(true);
        }
    }
    const long long now = NowNs();
    if (g_cfg.fireStagger && now - g_playerStaggerNs.load() < 150000000LL && now - g_fireHitNs.load() < 750000000LL) {
        player->NotifyAnimationGraph("staggerStop");
        g_playerStaggerNs = 0;
        spdlog::info("tunics: Goron Tunic: stagger from fire shrugged off");
    }
}

void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!loaded || !player) return;
    const int tunic = g_cfg.on && !g_linkChild ? itemmenu::WornTunic() : 0;  // child Link: never a special tunic
    if (!g_linkChild) Dress(tunic);
    const bool active = g_cfg.on && g_engaged && !g_linkChild;
    Effects(player, tunic, active);
    swim::g_speedMult = active && tunic == 2 ? g_cfg.zoraSwim : 1.0f;
    swim::g_dashCostMult = active && tunic == 2 ? g_cfg.zoraDash : 1.0f;
    if (active && tunic == 1) GoronExtras(player);
}

}  // namespace tunics
