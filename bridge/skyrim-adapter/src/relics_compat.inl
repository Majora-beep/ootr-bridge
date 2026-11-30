// Relics of Hyrule (user, 2026-11-29: "ive installed relics of hyrule ... also the ocarina songs should trigger the relic
// of hyrule song equivalent"). Its songs are lesser powers in RelicsofHyruleDragonborn.esp (MAGOOT*: Zelda's Lullaby,
// Saria's Song, Song of Time ...), each a bundle of effects plus its OcarinaCooldownScript; their effects carry
// conditions GetItemCount(MAGOOTOcarinaOfTimeRoH) == 1 OR GetItemCount(MAGOOTOcarinaFairyRoH) == 1 (the Song of Time:
// the Ocarina of Time only), and its cooldown keyword (OcarinaSongKeywordRoH: no second song while one lasts).
//  - A song OoT Link plays (on OoT's ocarina under the song lock, or the Skyrim-side staff) also casts the Relics of
//    Hyrule song of the same name on the player, after the bridge's own effect has started (ocarina.inl Effect):
//      Zelda's Lullaby, Saria's Song, Sun's Song, Song of Time (opens its Blocks of Time and time gates), Song of
//      Storms, and the six warp songs (Minuet: disease / poison resistance, Bolero: fire resistance, Serenade: frost
//      resistance and water breathing, Requiem: magicka, Nocturne: invisibility, Prelude: light against the undead) -
//      the warp itself stays the bridge's.
//    Epona's Song: only with RelicsEponaSong=1 or when the bridge's Epona summon is off (EponaSummon=0): otherwise
//    Relics of Hyrule would bring its own Epona as well as ours.
//  - Its ocarinas follow OoT's (RelicsOcarina=1): OoT Link owning the Ocarina of Time / the Fairy Ocarina puts one
//    MAGOOTOcarinaOfTimeRoH / MAGOOTOcarinaFairyRoH in the player's inventory (never a second: its conditions want
//    exactly one; never taken away). This also gives you Relics of Hyrule's own ocarina early, outside its quest.
// INI: RelicsSongs=1, RelicsEponaSong=0, RelicsOcarina=1.
// The spells are found by local form ID in RelicsofHyruleDragonborn.esp; with another Relics of Hyrule plugin, by name
// (the lesser power of that name with the most effects). Included in plugin.cpp after mirror_shield.inl.

namespace relicscompat {

struct Cfg {
    bool songs = true;
    bool eponaSong = false;
    bool ocarina = true;
    // songs whose bridge-side effect is skipped, Relics of Hyrule's (and the replay / banner) only (user, 2026-11-30:
    // "remove the bridge side effect for the song of time, sarias song": no age switch, no Clairvoyance). INI
    // BridgeSongEffectsOff, song ids as in SKSE\Plugins\OoTBridgeOcarina.json; empty = every bridge effect on.
    std::vector<std::string> bridgeOff{"TimeSong", "SariaSong"};
    // songs whose Relics of Hyrule spell is NOT cast, the bridge's effect only (user, 2026-11-30: "disable the sun song
    // and storm song effects on relics of hyrule too"). INI RelicsSongsOff.
    std::vector<std::string> relicsOff{"SunSong", "StormSong"};
} g_cfg;

std::vector<std::string> SongList(const std::string& value) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : value + ",") {
        if (c == ',' || c == ';') {
            const auto a = cur.find_first_not_of(" \t"), b = cur.find_last_not_of(" \t");
            if (a != std::string::npos) out.push_back(cur.substr(a, b - a + 1));
            cur.clear();
        } else {
            cur += c;
        }
    }
    return out;
}

constexpr const char* kPlugins[] = {"RelicsofHyruleDragonborn.esp", "RelicsofHyrule.esp", "RelicsofHyruleDawnguard.esp"};
const char* g_plugin = nullptr;

struct SongSpell {
    const char* id;        // ocarina.inl's Song::id (SKSE\Plugins\OoTBridgeOcarina.json)
    std::uint32_t local;   // RelicsofHyruleDragonborn.esp local form ID
    const char* name;
    RE::SpellItem* spell = nullptr;
};
SongSpell g_songs[] = {
    {"ZeldaLullaby", 0x0C6113, "Zelda's Lullaby"},   {"EponaSong", 0x0A0BBA, "Epona's Song"},
    {"SariaSong", 0x783B9E, "Saria's Song"},         {"SunSong", 0x0A0BBF, "Sun's Song"},
    {"TimeSong", 0x0BC222, "Song of Time"},          {"StormSong", 0x0B723F, "Song of Storms"},
    {"ForestMinuet", 0x0AD303, "Minuet of Forest"},  {"FireBolero", 0x0AD2FF, "Bolero of Fire"},
    {"WaterSerenade", 0x0AD301, "Serenade of Water"}, {"SpiritRequiem", 0x0AD306, "Requiem of Spirit"},
    {"ShadowNocturne", 0x0AAB29, "Nocturne of Shadow"}, {"LightPrelude", 0x0AD30E, "Prelude of Light"},
};
RE::TESBoundObject* g_ocarinaTime = nullptr;   // MAGOOTOcarinaOfTimeRoH 0x0B2478
RE::TESBoundObject* g_ocarinaFairy = nullptr;  // MAGOOTOcarinaFairyRoH 0x4F395B
bool g_ready = false, g_tried = false;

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
            if (key == "RelicsSongs") g_cfg.songs = std::stoi(value) != 0;
            if (key == "RelicsEponaSong") g_cfg.eponaSong = std::stoi(value) != 0;
            if (key == "RelicsOcarina") g_cfg.ocarina = std::stoi(value) != 0;
            if (key == "BridgeSongEffectsOff") g_cfg.bridgeOff = SongList(value);
            if (key == "RelicsSongsOff") g_cfg.relicsOff = SongList(value);
        } catch (...) {
        }
    }
}

// The spell for a name from Relics of Hyrule's plugin: the local ID's when it has that name, else the lesser power of
// that name from the plugin with the most effects (the song itself, not its shade / contact copies).
RE::SpellItem* FindSong(RE::TESDataHandler* dh, const SongSpell& s) {
    if (auto* sp = dh->LookupForm<RE::SpellItem>(s.local, g_plugin); sp && sp->GetFullName() &&
                                                                       std::string_view(sp->GetFullName()) == s.name) {
        return sp;
    }
    RE::SpellItem* best = nullptr;
    for (auto* sp : dh->GetFormArray<RE::SpellItem>()) {
        if (!sp || !sp->GetFullName() || std::string_view(sp->GetFullName()) != s.name) continue;
        auto* file = sp->GetFile(0);
        if (!file || std::string_view(file->GetFilename()) != g_plugin) continue;
        if (sp->GetSpellType() != RE::MagicSystem::SpellType::kLesserPower) continue;
        if (!best || sp->effects.size() > best->effects.size()) best = sp;
    }
    return best;
}

void Init() {
    g_tried = true;
    LoadSettings();
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    for (const char* p : kPlugins) {
        if (dh->LookupModByName(p)) {
            g_plugin = p;
            break;
        }
    }
    if (!g_plugin) {
        spdlog::info("relics: Relics of Hyrule not loaded");
        return;
    }
    int found = 0;
    for (auto& s : g_songs) {
        s.spell = FindSong(dh, s);
        if (s.spell) ++found;
        else spdlog::warn("relics: no song spell \"{}\" in {}", s.name, g_plugin);
    }
    g_ocarinaTime = dh->LookupForm<RE::TESBoundObject>(0x0B2478, g_plugin);
    g_ocarinaFairy = dh->LookupForm<RE::TESBoundObject>(0x4F395B, g_plugin);
    g_ready = true;
    spdlog::info("relics: {} loaded: {}/{} song spells (RelicsSongs={}, RelicsEponaSong={}), ocarinas {} / {} "
                 "(RelicsOcarina={})", g_plugin, found, std::size(g_songs), g_cfg.songs, g_cfg.eponaSong,
                 g_ocarinaTime ? g_ocarinaTime->GetName() : "-", g_ocarinaFairy ? g_ocarinaFairy->GetName() : "-",
                 g_cfg.ocarina);
}

// ocarina.inl Effect: true = leave out the bridge's own effect for this song (BridgeSongEffectsOff).
bool BridgeEffectOff(const std::string& id) {
    if (!g_tried) Init();
    return std::find(g_cfg.bridgeOff.begin(), g_cfg.bridgeOff.end(), id) != g_cfg.bridgeOff.end();
}

// ocarina.inl Effect: a song's effect starts.
void OnSong(RE::PlayerCharacter* player, const std::string& id) {
    if (!g_tried) Init();
    if (!g_ready || !g_cfg.songs || !player) return;
    if (std::find(g_cfg.relicsOff.begin(), g_cfg.relicsOff.end(), id) != g_cfg.relicsOff.end()) {
        spdlog::info("relics: {}: Relics of Hyrule's song not cast (RelicsSongsOff); the bridge's effect only", id);
        return;
    }
    if (id == "EponaSong" && !g_cfg.eponaSong && eponahorse::g_cfg.summon) {
        spdlog::info("relics: Epona's Song: the bridge's Epona answers (RelicsEponaSong=0); Relics of Hyrule's not cast");
        return;
    }
    for (auto& s : g_songs) {
        if (id != s.id || !s.spell) continue;
        const bool hasOcarina = (g_ocarinaTime && player->GetItemCount(g_ocarinaTime) > 0) ||
                                (g_ocarinaFairy && player->GetItemCount(g_ocarinaFairy) > 0);
        if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
            caster->CastSpellImmediate(s.spell, false, player, 1.0f, false, 0.0f, player);
        }
        spdlog::info("relics: {} -> Relics of Hyrule's {} ({:08X}){}", id, s.name, s.spell->GetFormID(),
                     hasOcarina ? "" : " - but the player has no Relics of Hyrule ocarina: its effects need one");
        return;
    }
}

// Its ocarinas kept with OoT's (once a second).
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!loaded || !player) return;
    if (!g_tried) Init();
    if (!g_ready || !g_cfg.ocarina) return;
    static long long next = 0;
    const long long now = NowNs();
    if (now < next) return;
    next = now + 1000000000LL;
    const int oot = itemmenu::Ocarina();  // 0 none, 1 Fairy, 2 Time; -1 unknown
    auto give = [&](RE::TESBoundObject* item) {
        if (!item || player->GetItemCount(item) > 0) return;
        player->AddObjectToContainer(item, nullptr, 1, nullptr);
        spdlog::info("relics: OoT Link has it: Relics of Hyrule's {} added to the inventory", item->GetName());
    };
    if (oot == 2) give(g_ocarinaTime);
    if (oot == 1) give(g_ocarinaFairy);
}

}  // namespace relicscompat
