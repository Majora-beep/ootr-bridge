// The remake's masks in Skyrim (user, 2026-12-01: "can you port over the mask system from oot, it will also need a menu
// that lets me unequip the lens of truth so it will be triggered with dpad up, these masks will also work as replacers
// for the relics of hyrule masks"). Included by plugin.cpp after relics_compat.inl (inside the anonymous namespace);
// declarations in plugin.cpp's forward block (namespace masks), read by item_models.inl (the mask on Link's head),
// oot_hud.inl (d-pad up lit) and outfit_look.inl (NPC remarks about the mask).
//
// The remake's own system: OoT's d-pad up puts on whatever PlayerStatus.EquipHeadArmor names - the Lens of Truth
// (Armor_GlassTruth) or a mask (Armor_Child_Mask_<kind>) - and IsActiveHeadArmor is set while it is on. The reader
// publishes both (items.h headArmor / headActive / masksOwned) and the Equipment tab's "D-pad Up" row picks what goes
// there (item_menu.inl RequestHead -> reader "head <kind>"). Masks are child Link's, as in OoT (the reader refuses them
// for adult Link and takes one off d-pad up when Longshot's age toggle makes him an adult).
// What OoT does with a mask on (the Bunny Hood's speed, NPCs' reactions in Hyrule) happens in OoT itself; following,
// Link's steps in Skyrim are OoT's, so the Bunny Hood's pace carries over by itself. The Skyrim side adds:
//  - the mask on Link's head (item_models.inl, "mask_<kind>" in OoTBridgeItemModels.json, the remake's model on Head_2);
//  - Relics of Hyrule (MasksRelics=1): its Keaton Mask, Mask of Truth and Zora Mask stand for OoT's. Wearing OoT's
//    puts Relics of Hyrule's on the player too (added for the time it is worn when the player has none, taken off and
//    taken back after), so its effects work: the Mask of Truth's keyword makes its Gossip Stones talk, the Zora Mask
//    gives water breathing. The other way round (MasksRelicsWorn=1), a Relics of Hyrule mask the player puts on in
//    Skyrim is worn by Link as the remake's mask (any age: on adult Link it is drawn MaskAdultScale larger);
//  - the Mask of Truth reads minds (MaskTruthThoughts=1): an NPC or animal under the crosshair has its thoughts told
//    in a HUD line - what it thinks of you (its relationship rank with the player), a bounty it remembers, a secret
//    vampire's hunger or a werewolf's beast (lenstruth::SecretKind) - once per actor per MaskTruthSeconds;
//  - NPC remarks: OoTBridgeRemarks\*.json lines can ask for "mask" (outfit_look.inl), 10_Masks.json has the lines.
// Not saved with a mask we added: on saving, Relics of Hyrule's mask that stands for OoT's is taken off and back
// (it comes back on the next frame if OoT's mask is still on).
// INI [Masks]: MasksRelics=1, MasksRelicsWorn=1, MaskTruthThoughts=1, MaskTruthSeconds=90, MaskAdultScale=1.25.

namespace masks {

struct Cfg {
    bool relics = true;
    bool relicsWorn = true;
    bool truthThoughts = true;
    float truthSeconds = 90.0f;
    float adultScale = 1.25f;
} g_cfg;

constexpr int kKeaton = 0, kTruth = 7, kZora = 5;  // ootbridge::kMaskKinds indexes

// Relics of Hyrule's masks for OoT's (RelicsofHyruleDragonborn.esp local form IDs, 6.6.3.A.9): the one put on for
// OoT's first, then the others that count as that mask when the player wears them.
struct RelicsMask {
    int kind;
    std::uint32_t wear;                  // put on the player while OoT's mask is on
    std::vector<std::uint32_t> also;     // its other records (leveled-list variants, the old Keaton)
    RE::TESObjectARMO* wearForm = nullptr;
    std::vector<RE::TESObjectARMO*> forms;  // wear + also, found
};
RelicsMask g_relics[] = {
    {kKeaton, 0x3AE702, {0x5F68C2}},                      // KeatonMask, KeatonMaskOld
    {kTruth, 0x3A95F7, {}},                               // MaskofTruthRoH (MaskofTruthKeywordRoH: its Gossip Stones)
    {kZora, 0x785742, {0x6572DE, 0x6572E3, 0x7C7BF7}},    // ZoraMaskURoH, ...L, ...H, ...UShock (water breathing)
};
bool g_tried = false;

int g_worn = -1;           // the mask Link wears (kMaskKinds index), -1 none
bool g_fromRelics = false; // ...because the player put on a Relics of Hyrule mask
// Relics of Hyrule's mask we put on for OoT's
RE::TESObjectARMO* g_ours = nullptr;
bool g_oursAdded = false;  // ...and added to the inventory for it (taken back when it comes off)

int Worn() { return g_worn; }
bool FromRelics() { return g_fromRelics; }
float AdultScale() { return g_cfg.adultScale; }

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
            if (key == "MasksRelics") g_cfg.relics = std::stoi(value) != 0;
            if (key == "MasksRelicsWorn") g_cfg.relicsWorn = std::stoi(value) != 0;
            if (key == "MaskTruthThoughts") g_cfg.truthThoughts = std::stoi(value) != 0;
            if (key == "MaskTruthSeconds") g_cfg.truthSeconds = std::clamp(std::stof(value), 0.0f, 3600.0f);
            if (key == "MaskAdultScale") g_cfg.adultScale = std::clamp(std::stof(value), 0.5f, 3.0f);
        } catch (...) {
        }
    }
}

void Init() {
    g_tried = true;
    LoadSettings();
    relicscompat::BridgeEffectOff("");  // makes relicscompat find Relics of Hyrule's plugin (g_plugin)
    auto* dh = RE::TESDataHandler::GetSingleton();
    int found = 0;
    if (dh && relicscompat::g_plugin) {
        for (auto& r : g_relics) {
            r.wearForm = dh->LookupForm<RE::TESObjectARMO>(r.wear, relicscompat::g_plugin);
            if (r.wearForm) r.forms.push_back(r.wearForm), ++found;
            for (auto id : r.also) {
                if (auto* a = dh->LookupForm<RE::TESObjectARMO>(id, relicscompat::g_plugin)) r.forms.push_back(a);
            }
        }
    }
    spdlog::info("masks: Relics of Hyrule {}: {}/{} of its masks stand for OoT's (MasksRelics={}, MasksRelicsWorn={}); "
                 "Mask of Truth thoughts {} (every {:.0f} s per actor)",
                 relicscompat::g_plugin ? relicscompat::g_plugin : "not loaded", found, std::size(g_relics), g_cfg.relics,
                 g_cfg.relicsWorn, g_cfg.truthThoughts ? "on" : "off", g_cfg.truthSeconds);
}

const char* KindName(int k) { return k >= 0 && k < ootbridge::kMaskCount ? ootbridge::kMaskKinds[k] : "none"; }

RelicsMask* RelicsFor(int kind) {
    for (auto& r : g_relics) {
        if (r.kind == kind && r.wearForm) return &r;
    }
    return nullptr;
}

// The OoT mask on d-pad up that is on now (-1 none). Following only: OoT Link is the one wearing it.
int OoTMask() {
    if (!g_engaged || !itemmenu::HeadOn()) return -1;
    const int h = itemmenu::g_items ? itemmenu::g_items->headArmor : 0;
    return h >= 2 && h < 2 + ootbridge::kMaskCount ? h - 2 : -1;
}

// A Relics of Hyrule mask the player wears that we didn't put on: its kind, -1 none.
int PlayerRelicsMask(RE::PlayerCharacter* player) {
    for (auto& r : g_relics) {
        for (auto* a : r.forms) {
            if (a == g_ours) continue;
            if (player->GetWornArmor(a->GetFormID())) return r.kind;
        }
    }
    return -1;
}

void TakeOursOff(RE::PlayerCharacter* player, const char* why) {
    if (!g_ours) return;
    auto* em = RE::ActorEquipManager::GetSingleton();
    if (player && em && player->GetWornArmor(g_ours->GetFormID())) em->UnequipObject(player, g_ours, nullptr, 1, nullptr, false, false, false, true);
    if (player && g_oursAdded && player->GetItemCount(g_ours) > 0) {
        player->RemoveItem(g_ours, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    }
    spdlog::info("masks: Relics of Hyrule's {} off ({}{})", g_ours->GetName(), why, g_oursAdded ? ", taken back" : "");
    g_ours = nullptr;
    g_oursAdded = false;
}

void PutOursOn(RE::PlayerCharacter* player, RelicsMask& r) {
    auto* em = RE::ActorEquipManager::GetSingleton();
    if (!em) return;
    g_ours = r.wearForm;
    g_oursAdded = player->GetItemCount(r.wearForm) <= 0;
    if (g_oursAdded) player->AddObjectToContainer(r.wearForm, nullptr, 1, nullptr);
    em->EquipObject(player, r.wearForm, nullptr, 1, nullptr, false, false, false, true);
    spdlog::info("masks: OoT's {} mask -> Relics of Hyrule's {} ({:08X}) on the player{}", KindName(r.kind),
                 r.wearForm->GetName(), r.wearForm->GetFormID(), g_oursAdded ? " (added for as long as it is worn)" : "");
}

// ---- the Mask of Truth: thoughts ----
int RelationshipRank(RE::Actor* a, RE::PlayerCharacter* player) {
    for (int r = 4; r >= -4; --r) {
        RE::TESConditionItem item;
        item.data.functionData.function = RE::FUNCTION_DATA::FunctionID::kGetRelationshipRank;
        item.data.functionData.params[0] = static_cast<RE::TESObjectREFR*>(player);
        item.data.comparisonValue.f = static_cast<float>(r);
        item.data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kEqualTo;
        item.data.object = RE::CONDITIONITEMOBJECT::kSelf;
        RE::ConditionCheckParams params(a, player);
        if (item(params)) return r;
    }
    return 0;
}

std::string Thought(RE::Actor* a, RE::PlayerCharacter* player) {
    const std::string name = a->GetDisplayFullName() ? a->GetDisplayFullName() : "It";
    auto* race = a->GetRace();
    const bool person = race && race->HasKeywordString("ActorTypeNPC");
    if (!person) {
        if (a->IsHostileToActor(player)) return name + " is sizing you up as its next meal.";
        static const char* animal[] = {" wonders whether you have something to eat.", " is listening for danger.",
                                       " would like to be left in peace.", " thinks you smell strange."};
        return name + animal[a->GetFormID() % std::size(animal)];
    }
    if (const int secret = lenstruth::SecretKind(a); secret == 1) return name + " hides a terrible hunger... for blood.";
    else if (secret == 2) return name + " feels the beast stirring, waiting for the moon.";
    if (a->IsHostileToActor(player)) return name + " wants to hurt you.";
    if (a->IsGuard()) {
        if (auto* crime = a->GetCrimeFaction(); crime && player->GetCrimeGoldValue(crime) > 0) {
            return name + " is thinking about the bounty on your head.";
        }
    }
    if (a->IsChild()) return name + " wants to know where you got that mask.";
    switch (RelationshipRank(a, player)) {
        case 4: return name + " can't stop thinking about you.";
        case 3: return name + " would follow you anywhere.";
        case 2:
        case 1: return name + " is glad you came by.";
        case -1: return name + " doesn't trust you one bit.";
        case -2:
        case -3: return name + " wishes you would go away.";
        case -4: return name + " wants you dead.";
        default: break;
    }
    if (a->IsGuard()) return name + " is counting the hours until the end of the watch.";
    static const char* plain[] = {" doesn't know what to make of a child in a mask.", " is worried about money.",
                                  " is thinking about supper.", " wonders what you are hiding under there.",
                                  " misses someone far away.", " thinks the weather has been strange lately."};
    return name + plain[a->GetFormID() % std::size(plain)];
}

void TruthTick(RE::PlayerCharacter* player) {
    static std::map<RE::FormID, long long> told;  // actor -> when (ns)
    auto* pick = RE::CrosshairPickData::GetSingleton();
    if (!pick) return;
    auto ref = pick->GetActiveTarget().get();
    auto* a = ref ? ref->As<RE::Actor>() : nullptr;
    if (!a || a == player || a->IsDead() || !a->Is3DLoaded() || a->IsInCombat()) return;
    const long long now = NowNs();
    auto& last = told[a->GetFormID()];
    if (last && now - last < static_cast<long long>(g_cfg.truthSeconds * 1e9)) return;
    last = now;
    const std::string text = "Mask of Truth: " + Thought(a, player);
    RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, false);
    spdlog::info("masks: {} ({:08X}): {}", a->GetName(), a->GetFormID(), text);
}

// SKSE messages: never saved with Relics of Hyrule's mask we added; a load forgets ours (the save has what it has).
void OnSaveOrLoad(const char* why) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (std::string_view(why) == "saving") {
        TakeOursOff(player, "saving");
    } else {
        g_ours = nullptr;
        g_oursAdded = false;
        g_worn = -1;
        g_fromRelics = false;
    }
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!loaded || !player) return;
    if (!g_tried) Init();
    const int oot = OoTMask();
    // Relics of Hyrule's mask stands for OoT's
    RelicsMask* want = g_cfg.relics && oot >= 0 && !player->IsDead() ? RelicsFor(oot) : nullptr;
    if (g_ours && (!want || want->wearForm != g_ours)) TakeOursOff(player, oot >= 0 ? "another mask" : "OoT's mask came off");
    if (want && !g_ours) PutOursOn(player, *want);
    // the mask Link wears: OoT's, else a Relics of Hyrule mask the player put on
    int worn = oot;
    bool fromRelics = false;
    if (worn < 0 && g_cfg.relicsWorn && g_engaged) {
        static long long next = 0;
        static int cached = -1;
        if (const long long now = NowNs(); now >= next) {  // 4 times a second is plenty
            next = now + 250000000LL;
            cached = PlayerRelicsMask(player);
        }
        worn = cached;
        fromRelics = worn >= 0;
    }
    if (worn != g_worn || fromRelics != g_fromRelics) {
        spdlog::info("masks: Link {} {}{}", worn >= 0 ? "wears the" : "takes off the", KindName(worn >= 0 ? worn : g_worn),
                     worn >= 0 ? (fromRelics ? " mask (a Relics of Hyrule mask the player put on)" : " mask (OoT's d-pad up)") : " mask");
        g_worn = worn;
        g_fromRelics = fromRelics;
    }
    if (g_worn == kTruth && g_cfg.truthThoughts && g_engaged) TruthTick(player);
}

}  // namespace masks
