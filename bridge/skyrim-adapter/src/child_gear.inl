// ---- young Link's starting gear: the Kokiri Sword and Deku Shield ----------------------------------------------------
// User, 2026-12-01: "implement some type of feature where turning into young link will give you the kokiri sword and
// shield if you do not have it in your inventory already or in a personal storage". Included by plugin.cpp after
// masks.inl (inside the anonymous namespace).
//
// When OoT's Link turns into a child (g_linkChild false -> true: a Song of Time / shrine switch, or the first child pose
// after the game starts), once the age switch's fade is over, the player gets Relics of Hyrule's Kokiri Sword and Deku
// Shield - each only if the player has none:
//  - "has" = any weapon whose name holds "Kokiri Sword" (its Duplicate and Reforged count) / any armor whose name holds
//    "Deku Shield" (+1..+5, the Keaton ones count) in the inventory, or stored away.
//  - "stored away" = put by the player into a container or another actor (a home chest, a follower) outside a barter
//    menu (selling isn't storing). Those containers are remembered in the co-save (record 'KGST', through
//    epona_horse.inl's callbacks, the plugin's one co-save); a remembered container whose reference is in memory and no
//    longer holds one is forgotten, one that isn't in memory (its cell unloaded) counts as still holding it. Gear
//    stored before this feature existed isn't known about.
//  - A given item is equipped when that hand is empty (sword: right hand, shield: left hand).
// The forms: KokiriSwordRoH 0x00D680 and ArmorDekuShield 0x3532BC in RelicsofHyruleDragonborn.esp; with another Relics
// of Hyrule plugin (or none), the first weapon named exactly "Kokiri Sword" / armor named exactly "Deku Shield" loaded.
// Without either, nothing is given (logged once).
// INI [Gear]: YoungLinkStarterGear=1 (0 = off), YoungLinkStarterEquip=1.

namespace childgear {

struct Cfg {
    bool enabled = true;
    bool equip = true;
} g_cfg;

constexpr std::uint32_t kStoreRecord = 'KGST';
std::mutex g_mutex;
std::unordered_set<RE::FormID> g_swordStores, g_shieldStores;  // containers the player put one into

RE::TESObjectWEAP* g_sword = nullptr;
RE::TESObjectARMO* g_shield = nullptr;
bool g_tried = false;
bool g_lastChild = false;
bool g_pending = false;
Clock::time_point g_pendingSince{};

bool IsSwordName(const char* n) { return n && LowerStr(n).find("kokiri sword") != std::string::npos; }
bool IsShieldName(const char* n) { return n && LowerStr(n).find("deku shield") != std::string::npos; }
// 1 = a Kokiri Sword, 2 = a Deku Shield, 0 = neither
int KindOf(const RE::TESForm* f) {
    if (!f) return 0;
    if (f->Is(RE::FormType::Weapon) && IsSwordName(f->GetName())) return 1;
    if (f->Is(RE::FormType::Armor) && IsShieldName(f->GetName())) return 2;
    return 0;
}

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
            if (key == "YoungLinkStarterGear") g_cfg.enabled = std::stoi(value) != 0;
            if (key == "YoungLinkStarterEquip") g_cfg.equip = std::stoi(value) != 0;
        } catch (...) {
        }
    }
}

void Init() {
    g_tried = true;
    LoadSettings();
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    if (dh->LookupModByName("RelicsofHyruleDragonborn.esp")) {
        g_sword = dh->LookupForm<RE::TESObjectWEAP>(0x00D680, "RelicsofHyruleDragonborn.esp");
        g_shield = dh->LookupForm<RE::TESObjectARMO>(0x3532BC, "RelicsofHyruleDragonborn.esp");
    }
    if (!g_sword) {
        for (auto* w : dh->GetFormArray<RE::TESObjectWEAP>()) {
            if (w && w->GetName() && std::string_view(w->GetName()) == "Kokiri Sword") {
                g_sword = w;
                break;
            }
        }
    }
    if (!g_shield) {
        for (auto* a : dh->GetFormArray<RE::TESObjectARMO>()) {
            if (a && a->GetName() && std::string_view(a->GetName()) == "Deku Shield" && a->IsShield()) {
                g_shield = a;
                break;
            }
        }
    }
    spdlog::info("young Link's gear: Kokiri Sword {}, Deku Shield {} (YoungLinkStarterGear={}, equip {})",
                 g_sword ? fmt::format("{:08X}", g_sword->GetFormID()) : "not found",
                 g_shield ? fmt::format("{:08X}", g_shield->GetFormID()) : "not found", g_cfg.enabled, g_cfg.equip);
}

// ---- co-save (epona_horse.inl's callbacks) ----
void SaveStores(SKSE::SerializationInterface* s) {
    std::lock_guard lock(g_mutex);
    if (!s->OpenRecord(kStoreRecord, 1)) return;
    for (auto* set : {&g_swordStores, &g_shieldStores}) {
        const auto n = static_cast<std::uint32_t>(set->size());
        s->WriteRecordData(&n, sizeof(n));
        for (RE::FormID id : *set) s->WriteRecordData(&id, sizeof(id));
    }
}
void LoadStores(SKSE::SerializationInterface* s, std::uint32_t version) {
    if (version != 1) return;
    std::lock_guard lock(g_mutex);
    for (auto* set : {&g_swordStores, &g_shieldStores}) {
        std::uint32_t n = 0;
        if (!s->ReadRecordData(&n, sizeof(n))) return;
        for (std::uint32_t i = 0; i < n && i < 10000; ++i) {
            RE::FormID old = 0, now = 0;
            if (!s->ReadRecordData(&old, sizeof(old))) return;
            if (s->ResolveFormID(old, now)) set->insert(now);
        }
    }
    spdlog::info("young Link's gear: {} container(s) hold a Kokiri Sword, {} a Deku Shield (from the save)",
                 g_swordStores.size(), g_shieldStores.size());
}
void RevertStores() {
    std::lock_guard lock(g_mutex);
    g_swordStores.clear();
    g_shieldStores.clear();
    g_pending = false;
}

// ---- the player storing one away ----
class Sink : public RE::BSTEventSink<RE::TESContainerChangedEvent> {
public:
    static Sink* Get() {
        static Sink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e,
                                          RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (!e || e->oldContainer != 0x14 || e->newContainer == 0 || e->newContainer == 0x14 || e->itemCount <= 0)
            return RE::BSEventNotifyControl::kContinue;
        const int kind = KindOf(RE::TESForm::LookupByID(e->baseObj));
        if (!kind) return RE::BSEventNotifyControl::kContinue;
        if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen(RE::BarterMenu::MENU_NAME))
            return RE::BSEventNotifyControl::kContinue;  // sold, not stored
        std::lock_guard lock(g_mutex);
        (kind == 1 ? g_swordStores : g_shieldStores).insert(e->newContainer);
        spdlog::info("young Link's gear: a {} stored in {:08X}", kind == 1 ? "Kokiri Sword" : "Deku Shield", e->newContainer);
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool InventoryHas(RE::TESObjectREFR* ref, int kind) {
    if (!ref) return false;
    auto counts = ref->GetInventoryCounts([kind](RE::TESBoundObject& o) { return KindOf(&o) == kind; });
    for (auto& [obj, n] : counts)
        if (n > 0) return true;
    return false;
}

// One stored away: a remembered container still holding one (or out of memory: assumed to).
bool Stored(int kind) {
    std::lock_guard lock(g_mutex);
    auto& set = kind == 1 ? g_swordStores : g_shieldStores;
    bool any = false;
    for (auto it = set.begin(); it != set.end();) {
        auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(*it);
        if (!ref) {  // its cell isn't loaded: can't look, so it still counts
            any = true;
            ++it;
        } else if (ref->IsDeleted() || !InventoryHas(ref, kind)) {
            spdlog::info("young Link's gear: {:08X} no longer holds a {}: forgotten", *it,
                         kind == 1 ? "Kokiri Sword" : "Deku Shield");
            it = set.erase(it);
        } else {
            any = true;
            ++it;
        }
    }
    return any;
}

void Give(RE::PlayerCharacter* player) {
    if (!g_tried) Init();
    if (!g_cfg.enabled) return;
    if (!g_sword && !g_shield) {
        spdlog::info("young Link's gear: no Kokiri Sword / Deku Shield form loaded (Relics of Hyrule?): nothing given");
        return;
    }
    auto* em = RE::ActorEquipManager::GetSingleton();
    std::vector<std::string> given;
    auto give = [&](RE::TESBoundObject* item, int kind, bool left) {
        if (!item) return;
        const char* what = kind == 1 ? "Kokiri Sword" : "Deku Shield";
        if (InventoryHas(player, kind)) {
            spdlog::info("young Link's gear: the player already has a {}", what);
            return;
        }
        if (Stored(kind)) {
            spdlog::info("young Link's gear: a {} is stored away: not given", what);
            return;
        }
        player->AddObjectToContainer(item, nullptr, 1, nullptr);
        given.emplace_back(item->GetName());
        const bool handEmpty = left ? !player->GetEquippedObject(true) : !player->GetEquippedObject(false);
        if (g_cfg.equip && em && handEmpty) {
            em->EquipObject(player, item, nullptr, 1, kind == 1 ? itemtools::HandSlot(false) : nullptr, false, false,
                            false, true);
        }
        spdlog::info("young Link's gear: {} ({:08X}) added{}", item->GetName(), item->GetFormID(),
                     g_cfg.equip && handEmpty ? " and equipped" : "");
    };
    give(g_sword, 1, false);
    give(g_shield, 2, true);
    if (given.empty()) return;
    const std::string msg = given.size() == 2 ? fmt::format("You got the {} and the {}!", given[0], given[1])
                                              : fmt::format("You got the {}!", given[0]);
    RE::SendHUDMessage::ShowHUDMessage(msg.c_str(), nullptr, false);
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    static bool registered = false;
    if (!registered) {
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESContainerChangedEvent>(Sink::Get());
            registered = true;
        }
    }
    const bool child = g_linkChild;
    if (child && !g_lastChild) {
        g_pending = true;
        g_pendingSince = Clock::now();
    }
    if (!child) g_pending = false;  // grew up again before it was given
    g_lastChild = child;
    if (!g_pending || !loaded || !player || player->IsDead()) return;
    // after the age switch's fade-in, and a moment more so it lands once young Link is on screen
    if (g_ageSwap.stage != 0 || Clock::now() - g_pendingSince < std::chrono::milliseconds(1500)) return;
    g_pending = false;
    Give(player);
}

}  // namespace childgear
