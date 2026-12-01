// NPCs notice Link's look (user, 2026-11-29: "ive added in outfit recognition framework, can you make it work with oot
// bridge and have them comment on links appearance, some comments about link being a child are important when playing
// as child link"). Included by plugin.cpp inside its anonymous namespace after navi_comments.inl (uses navihints'
// balloon, DrawBalloon) and master_sword.inl (IsMasterSword); navi_hints.inl forward-declares Tick / DrawRemark /
// RemarkShowing, calls Tick from its own and draws the remark in its overlay slot.
//
// 1. Outfit Recognition Framework (ORF, "Outfit Recognition Framework.esp"): its ~1800 voiced hello lines are
//    conditioned on WornHasKeyword ORF_<x> run on the player. While following, the player's own 3D (Skyrim armour
//    included) is hidden and Link is what NPCs see, so the ORF keywords are answered by Link's look instead: Skyrim's
//    WornHasKeyword condition function (its SCRIPT_FUNCTION table entry, the table every condition is evaluated through)
//    is wrapped; for the player, while following, an ORF_ keyword is true when Link's look has it (INI [Outfit]: the
//    Kokiri tunic = ORF_Green + ORF_FromOtherGame + ORF_OutOfPlace, Goron = Red, Zora = Blue, child Link adds
//    ORF_Flimsy) and false otherwise (OutfitHideSkyrimGear: the hidden Skyrim armour's keywords don't count, so a
//    revealing outfit under Link draws no remarks - and nothing suggestive is said to child Link). Every other keyword,
//    every other actor and the time not following go to Skyrim's own function. Nothing is written to forms or the save.
//    OutfitLinkIsMale: GetPCIsSex (ORF's and Skyrim's lines that depend on the player's sex) answers for Link, a boy,
//    while following.
// 2. Remarks of the bridge's own (ORF has no lines about a child, and none about fairies, Hylian boots or the Master
//    Sword): an NPC Link walks up to may say a line from SKSE\Plugins\OoTBridgeRemarks\*.json in a speech balloon over
//    their head (Navi's balloon art, darker, their name on top). Each line has conditions on Link (age, tunic, boots,
//    Navi, sword drawn, the Master Sword) and on the speaker (child, guard, sex, race), the place and the hour; child
//    Link's lines weigh more (their "weight"). An NPC rolls NpcRemarkChance once per approach, says at most one line per
//    NpcRemarkHours game hours and never the same line twice in a session; NpcRemarkGap s between any two remarks. Never
//    in combat, from hostile, sleeping or speaking NPCs, while sneaking, over menus or Navi's window.

namespace outfitlook {

struct Cfg {
    bool orf = true;          // OutfitRecognition
    bool hideGear = true;     // OutfitHideSkyrimGear
    bool linkMale = true;     // OutfitLinkIsMale
    std::string kokiri = "ORF_Green, ORF_FromOtherGame, ORF_OutOfPlace";
    std::string goron = "ORF_Red, ORF_FromOtherGame, ORF_OutOfPlace";
    std::string zora = "ORF_Blue, ORF_FromOtherGame, ORF_OutOfPlace";
    std::string child = "ORF_Green, ORF_FromOtherGame, ORF_OutOfPlace, ORF_Flimsy";
    bool remarks = true;      // NpcRemarks
    float range = 450.0f;     // NpcRemarkRange (units)
    float chance = 0.6f;      // NpcRemarkChance
    float gap = 40.0f;        // NpcRemarkGap (s)
    float hours = 24.0f;      // NpcRemarkHours (game hours per NPC)
    bool voicedOnly = false;  // NpcRemarkVoicedOnly: only lines the speaker has a voice clip for
    float voicedWeight = 4.0f;  // NpcRemarkVoicedWeight: a voiced line weighs this much more
} g_cfg;

std::string TrimS(std::string v) {
    const auto a = v.find_first_not_of(" \t\r\n"), b = v.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}

void LoadSettings() {
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeSkyrim.ini");
    std::string line;
    while (std::getline(f, line)) {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) continue;
        const std::string key = TrimS(line.substr(0, eq)), value = TrimS(line.substr(eq + 1));
        try {
            if (key == "OutfitRecognition") g_cfg.orf = std::stoi(value) != 0;
            if (key == "OutfitHideSkyrimGear") g_cfg.hideGear = std::stoi(value) != 0;
            if (key == "OutfitLinkIsMale") g_cfg.linkMale = std::stoi(value) != 0;
            if (key == "OutfitKokiri") g_cfg.kokiri = value;
            if (key == "OutfitGoron") g_cfg.goron = value;
            if (key == "OutfitZora") g_cfg.zora = value;
            if (key == "OutfitChild") g_cfg.child = value;
            if (key == "NpcRemarks") g_cfg.remarks = std::stoi(value) != 0;
            if (key == "NpcRemarkRange") g_cfg.range = std::clamp(std::stof(value), 100.0f, 3000.0f);
            if (key == "NpcRemarkChance") g_cfg.chance = std::clamp(std::stof(value), 0.0f, 1.0f);
            if (key == "NpcRemarkGap") g_cfg.gap = std::clamp(std::stof(value), 0.0f, 3600.0f);
            if (key == "NpcRemarkHours") g_cfg.hours = std::clamp(std::stof(value), 0.0f, 24.0f * 30.0f);
            if (key == "NpcRemarkVoicedOnly") g_cfg.voicedOnly = std::stoi(value) != 0;
            if (key == "NpcRemarkVoicedWeight") g_cfg.voicedWeight = std::clamp(std::stof(value), 0.0f, 100.0f);
        } catch (...) {
        }
    }
}

// ---- 1. ORF's keywords answered by Link's look ----

// Every ORF_ keyword in the load order (ORF's own and any patch's), sorted by address; fixed after Install (the hook
// reads it from any thread). Bit i of g_mask: Link's look has g_orf[i] (the first 64).
std::vector<RE::BGSKeyword*> g_orf;
std::atomic<std::uint64_t> g_mask{0};
std::atomic<bool> g_following{false};
using CondFn = RE::SCRIPT_FUNCTION::Condition_t;
CondFn* g_origWorn = nullptr;
CondFn* g_origSex = nullptr;
bool g_selfTested = false;

int IndexOf(const RE::BGSKeyword* k) {
    const auto it = std::lower_bound(g_orf.begin(), g_orf.end(), k);
    return it != g_orf.end() && *it == k ? static_cast<int>(it - g_orf.begin()) : -1;
}

bool IsPlayerObj(const RE::TESObjectREFR* o) { return o && o == RE::PlayerCharacter::GetSingleton(); }

bool WornHasKeywordHook(RE::TESObjectREFR* obj, void* p1, void* p2, double& result) {
    if (g_following.load(std::memory_order_relaxed) && p1 && IsPlayerObj(obj)) {
        const int i = IndexOf(static_cast<RE::BGSKeyword*>(p1));
        if (i >= 0) {
            const bool has = i < 64 && ((g_mask.load(std::memory_order_relaxed) >> i) & 1);
            if (has || g_cfg.hideGear) {
                result = has ? 1.0 : 0.0;
                return true;
            }
        }
    }
    return g_origWorn(obj, p1, p2, result);
}

bool GetPCIsSexHook(RE::TESObjectREFR* obj, void* p1, void* p2, double& result) {
    if (g_following.load(std::memory_order_relaxed) && g_cfg.linkMale) {
        result = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p1)) == 0 ? 1.0 : 0.0;  // 0 = male
        return true;
    }
    return g_origSex(obj, p1, p2, result);
}

// The keyword names of one INI list -> bits of g_orf.
std::uint64_t MaskOf(const std::string& list) {
    std::uint64_t m = 0;
    std::stringstream ss(list);
    std::string name;
    while (std::getline(ss, name, ',')) {
        name = TrimS(name);
        if (name.empty()) continue;
        bool found = false;
        for (size_t i = 0; i < g_orf.size() && i < 64; ++i) {
            if (navihints::IEq(navihints::EdOf(g_orf[i]), name)) {
                m |= 1ull << i;
                found = true;
            }
        }
        if (!found) spdlog::warn("outfit: keyword \"{}\" (INI [Outfit]) is not an ORF keyword in the load order", name);
    }
    return m;
}
std::uint64_t g_maskKokiri = 0, g_maskGoron = 0, g_maskZora = 0, g_maskChild = 0;

void Install() {
    LoadSettings();
    if (auto* dh = RE::TESDataHandler::GetSingleton()) {
        for (auto* k : dh->GetFormArray<RE::BGSKeyword>()) {
            const char* ed = navihints::EdOf(k);
            if (std::strncmp(ed, "ORF_", 4) == 0 && !navihints::IEq(ed, "ORF_Ignore")) g_orf.push_back(k);
        }
    }
    std::sort(g_orf.begin(), g_orf.end());
    if (g_orf.empty()) {
        spdlog::info("outfit: Outfit Recognition Framework is not loaded (no ORF_ keywords): only the bridge's own NPC remarks");
    } else {
        g_maskKokiri = MaskOf(g_cfg.kokiri);
        g_maskGoron = MaskOf(g_cfg.goron);
        g_maskZora = MaskOf(g_cfg.zora);
        g_maskChild = MaskOf(g_cfg.child);
        if (auto* fn = RE::SCRIPT_FUNCTION::LocateScriptCommand("WornHasKeyword"); fn && fn->conditionFunction) {
            g_origWorn = fn->conditionFunction;
            CondFn* const hook = &WornHasKeywordHook;
            REL::safe_write(reinterpret_cast<std::uintptr_t>(&fn->conditionFunction), &hook, sizeof(hook));
        }
        if (auto* fn = RE::SCRIPT_FUNCTION::LocateScriptCommand("GetPCIsSex"); fn && fn->conditionFunction) {
            g_origSex = fn->conditionFunction;
            CondFn* const hook = &GetPCIsSexHook;
            REL::safe_write(reinterpret_cast<std::uintptr_t>(&fn->conditionFunction), &hook, sizeof(hook));
        }
        spdlog::info("outfit: Outfit Recognition Framework found, {} ORF keywords{}; WornHasKeyword {}, GetPCIsSex {} "
                     "(OutfitRecognition={} OutfitHideSkyrimGear={} OutfitLinkIsMale={})",
                     g_orf.size(), g_orf.size() > 64 ? " (only the first 64 can be Link's)" : "",
                     g_origWorn ? "answered for Link while following" : "NOT found",
                     g_origSex ? "answered for Link while following" : "NOT found", g_cfg.orf, g_cfg.hideGear, g_cfg.linkMale);
    }
    spdlog::info("outfit: NPC remarks {} (range {:.0f}, chance {:.2f}, gap {:.0f} s, {:.0f} game hours per NPC)",
                 g_cfg.remarks ? "on" : "off", g_cfg.range, g_cfg.chance, g_cfg.gap, g_cfg.hours);
}

std::string MaskNames(std::uint64_t m) {
    std::string s;
    for (size_t i = 0; i < g_orf.size() && i < 64; ++i)
        if ((m >> i) & 1) s += std::string(s.empty() ? "" : ", ") + navihints::EdOf(g_orf[i]);
    return s.empty() ? "none" : s;
}

// Main thread: what Link looks like now, for the hook.
void UpdateLook(RE::PlayerCharacter* player, bool loaded) {
    const bool following = g_cfg.orf && g_engaged && loaded && player && g_origWorn;
    const std::uint64_t m = g_linkChild ? g_maskChild
                            : itemmenu::WornTunic() == 1 ? g_maskGoron
                            : itemmenu::WornTunic() == 2 ? g_maskZora
                                                         : g_maskKokiri;
    static std::uint64_t lastLogged = ~0ull;
    if (following && m != lastLogged) {
        lastLogged = m;
        spdlog::info("outfit: NPCs see {} Link: {}", g_linkChild ? "child" : "adult", MaskNames(m));
    }
    g_mask.store(m, std::memory_order_relaxed);
    g_following.store(following, std::memory_order_relaxed);
    if (following && !g_selfTested && !g_orf.empty()) {  // once: does Skyrim's condition code go through our function?
        g_selfTested = true;
        for (size_t i = 0; i < g_orf.size() && i < 64; ++i) {
            if (!((m >> i) & 1)) continue;
            RE::TESConditionItem item;
            item.data.functionData.function = RE::FUNCTION_DATA::FunctionID::kWornHasKeyword;
            item.data.functionData.params[0] = g_orf[i];
            item.data.comparisonValue.f = 1.0f;
            item.data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kEqualTo;
            item.data.object = RE::CONDITIONITEMOBJECT::kSelf;
            RE::ConditionCheckParams params(player, player);
            const bool ok = item(params);
            spdlog::info("outfit: self-test WornHasKeyword {} on the player = {} ({})", navihints::EdOf(g_orf[i]), ok,
                         ok ? "ORF hears Link's look" : "UNEXPECTED: Skyrim's conditions don't go through the hook");
            break;
        }
    }
}

// ---- 2. the bridge's own remarks ----

struct Remark {
    std::string id;
    std::wstring text;
    int age = -1;          // 0 adult, 1 child
    int tunic = -1;        // 0 Kokiri, 1 Goron, 2 Zora
    int boots = -1;        // 0 Kokiri, 1 Iron, 2 Hover
    int mask = -1;         // "mask" (2026-12-01): 0..9 ootbridge::kMaskKinds, kMaskNone, kMaskAny
    int fairy = -1, weaponDrawn = -1, masterSword = -1, interior = -1, night = -1;
    int speakerChild = -1, speakerGuard = -1, speakerSex = -1;  // sex: 0 male, 1 female
    std::vector<std::string> races, locKeywords;
    float weight = 1.0f;
    float rare = 0.0f;     // > 0: only in this share of the remarks (rolled each time), e.g. 0.005
    std::string once;      // non-empty: one line of this group (the id for "once": true) a session, by one NPC
    int specificity = 0;
};
std::vector<Remark> g_remarks;
constexpr int kMaskNone = 100, kMaskAny = 101;
std::set<std::string> g_onceSaid;  // "once" remarks already said this session
std::filesystem::file_time_type g_filesStamp{};
size_t g_filesCount = 0;
std::int64_t g_lastScanNs = 0;
constexpr const wchar_t* kRemarkFolder = L"Data\\SKSE\\Plugins\\OoTBridgeRemarks";

int Tri(const nlohmann::json& j, const char* k) {
    if (!j.contains(k)) return -1;
    return j[k].get<bool>() ? 1 : 0;
}
int Pick(const nlohmann::json& j, const char* k, std::initializer_list<const char*> names) {
    if (!j.contains(k)) return -1;
    const std::string v = j[k].get<std::string>();
    int i = 0;
    for (const char* n : names) {
        if (navihints::IEq(v, n)) return i;
        ++i;
    }
    throw std::runtime_error(std::format("\"{}\": \"{}\" is not one of the choices", k, v));
}
std::vector<std::string> List(const nlohmann::json& j, const char* k) {
    std::vector<std::string> out;
    if (!j.contains(k)) return out;
    if (j[k].is_string()) out.push_back(j[k].get<std::string>());
    else for (const auto& e : j[k]) out.push_back(e.get<std::string>());
    return out;
}

// Voiced remarks (tools/make_remark_voices.py: xVASynth's Skyrim voices -> OoTBridgeRemarks.esp, one topic per voiced
// remark whose INFO's GetIsVoiceType conditions name the voice types that have a clip;
// SKSE\Plugins\OoTBridgeRemarkVoices.json maps remark id -> topic and clip length). The NPC says it through Skyrim's own dialogue
// (Papyrus OoTBridgeRemarkSay.Speak -> ObjectReference.Say): voice, lip sync, head tracking.
struct VoiceInfo {
    RE::FormID local = 0;
    RE::TESTopic* topic = nullptr;
    float seconds = 0.0f;
};
std::map<std::string, VoiceInfo> g_voices;
RE::TESQuest* g_voiceQuest = nullptr;
std::filesystem::file_time_type g_voicesStamp{};
constexpr const char* kVoicePlugin = "OoTBridgeRemarks.esp";
constexpr const wchar_t* kVoiceMap = L"Data\\SKSE\\Plugins\\OoTBridgeRemarkVoices.json";

void LoadVoices() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto stamp = fs::last_write_time(kVoiceMap, ec);
    if (ec) {
        if (!g_voices.empty()) g_voices.clear();
        return;
    }
    if (stamp == g_voicesStamp) return;
    g_voicesStamp = stamp;
    g_voices.clear();
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh || !dh->LookupLoadedModByName(kVoicePlugin) && !dh->LookupLoadedLightModByName(kVoicePlugin)) {
        spdlog::warn("outfit remarks: OoTBridgeRemarkVoices.json is there but {} is not in the load order: remarks stay "
                     "unvoiced (tick it in the mod manager)", kVoicePlugin);
        return;
    }
    try {
        std::ifstream f(fs::path(kVoiceMap), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const auto j = nlohmann::json::parse(ss.str(), nullptr, true, true);
        g_voiceQuest = dh->LookupForm<RE::TESQuest>(std::stoul(j.value("quest", std::string("0x800")), nullptr, 16), kVoicePlugin);
        int missing = 0;
        for (const auto& [id, v] : j.at("remarks").items()) {
            VoiceInfo vi;
            vi.local = std::stoul(v.at("topic").get<std::string>(), nullptr, 16);
            vi.topic = dh->LookupForm<RE::TESTopic>(vi.local, kVoicePlugin);
            vi.seconds = v.value("seconds", 0.0f);
            if (!vi.topic) ++missing;
            g_voices[id] = vi;
        }
        spdlog::info("outfit remarks: {} voiced remarks ({} topics not found in {}), quest {}", g_voices.size(), missing,
                     kVoicePlugin, g_voiceQuest ? "found" : "NOT found");
    } catch (const std::exception& ex) {
        spdlog::warn("outfit remarks: OoTBridgeRemarkVoices.json not read: {}", ex.what());
    }
}

// The remark's voiced topic, if this speaker's voice type has a clip for it.
const VoiceInfo* VoiceFor(const Remark& r, RE::Actor* a) {
    const auto it = g_voices.find(r.id);
    if (it == g_voices.end() || !it->second.topic || it->second.topic->numTopicInfos == 0) return nullptr;
    auto* info = it->second.topic->topicInfos[0];
    if (!info || !info->objConditions.IsTrue(a, RE::PlayerCharacter::GetSingleton())) return nullptr;
    return &it->second;
}

void Speak(RE::Actor* a, const VoiceInfo& v) {
    if (g_voiceQuest && !g_voiceQuest->IsRunning()) {
        const bool ok = g_voiceQuest->Start();
        spdlog::info("outfit remarks: quest OoTBridgeRemarks started ({})", ok ? "ok" : "FAILED");
    }
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm) return;
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
    std::unique_ptr<RE::BSScript::IFunctionArguments> args{
        RE::MakeFunctionArguments(static_cast<RE::TESObjectREFR*>(a), static_cast<RE::TESTopic*>(v.topic))};
    if (!vm->DispatchStaticCall("OoTBridgeRemarkSay", "Speak", args.get(), callback))
        spdlog::warn("outfit remarks: OoTBridgeRemarkSay.Speak not called (Scripts\\OoTBridgeRemarkSay.pex missing?)");
}

void LoadRemarks(bool force) {
    LoadVoices();
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> files;
    fs::file_time_type newest{};
    for (const auto& e : fs::directory_iterator(kRemarkFolder, ec)) {
        if (!e.is_regular_file() || e.path().extension() != L".json") continue;
        files.push_back(e.path());
        newest = std::max(newest, e.last_write_time(ec));
    }
    if (!force && newest == g_filesStamp && files.size() == g_filesCount) return;
    g_filesStamp = newest;
    g_filesCount = files.size();
    std::sort(files.begin(), files.end());
    std::vector<Remark> all;
    for (const auto& path : files) {
        const std::string name = navihints::Narrow(path);
        std::ifstream f(path, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        nlohmann::json j;
        try {
            j = nlohmann::json::parse(ss.str(), nullptr, true, true);
        } catch (const std::exception& ex) {
            spdlog::warn("outfit remarks: {} not loaded: {}", name, ex.what());
            continue;
        }
        if (!j.is_object() || !j.contains("remarks") || !j["remarks"].is_array()) {
            spdlog::warn("outfit remarks: {} not loaded: expected {{\"remarks\": [ ... ]}}", name);
            continue;
        }
        int n = 0, i = 0;
        for (const auto& e : j["remarks"]) {
            ++i;
            try {
                Remark r;
                r.id = e.value("id", std::format("{}#{}", name, i));
                static const std::set<std::string> known = {"id", "text", "age", "tunic", "boots", "fairy", "weaponDrawn",
                                                            "masterSword", "interior", "night", "speaker", "speakerSex", "mask",
                                                            "speakerRace", "locationKeyword", "weight", "rare", "once",
                                                            "comment", "_comment"};
                for (const auto& [k, v] : e.items())
                    if (!known.contains(k)) spdlog::warn("outfit remarks: {}: \"{}\" has an unknown key \"{}\" (ignored)", name, r.id, k);
                r.text = ootdialogue::Widen(e.at("text").get<std::string>().c_str());
                r.age = Pick(e, "age", {"adult", "child"});
                r.tunic = Pick(e, "tunic", {"kokiri", "goron", "zora"});
                r.boots = Pick(e, "boots", {"kokiri", "iron", "hover"});
                if (e.contains("mask")) {  // "none", "any" or a mask: keaton, skull, spooky, bunny, goron, zora, gerudo,
                    const std::string m = e["mask"].get<std::string>();  // truth, amiibo0 (Link), amiibo1 (Zelda)
                    if (navihints::IEq(m, "none")) r.mask = kMaskNone;
                    else if (navihints::IEq(m, "any")) r.mask = kMaskAny;
                    for (int k = 0; k < ootbridge::kMaskCount; ++k)
                        if (navihints::IEq(m, ootbridge::kMaskKinds[k])) r.mask = k;
                    if (r.mask < 0) spdlog::warn("outfit remarks: {}: \"{}\" has an unknown mask \"{}\"", name, r.id, m);
                }
                r.fairy = Tri(e, "fairy");
                r.weaponDrawn = Tri(e, "weaponDrawn");
                r.masterSword = Tri(e, "masterSword");
                r.interior = Tri(e, "interior");
                r.night = Tri(e, "night");
                if (e.contains("speaker")) {
                    const int s = Pick(e, "speaker", {"adult", "child", "guard"});
                    r.speakerChild = s == 1 ? 1 : 0;
                    if (s == 2) r.speakerGuard = 1;
                }
                r.speakerSex = Pick(e, "speakerSex", {"male", "female"});
                r.races = List(e, "speakerRace");
                r.locKeywords = List(e, "locationKeyword");
                r.weight = std::max(0.0f, e.value("weight", 1.0f));
                r.rare = std::clamp(e.value("rare", 0.0f), 0.0f, 1.0f);
                if (e.contains("once")) r.once = e["once"].is_string() ? e["once"].get<std::string>() : e["once"].get<bool>() ? r.id : "";
                for (int v : {r.age, r.tunic, r.boots, r.mask, r.fairy, r.weaponDrawn, r.masterSword, r.interior, r.night,
                              r.speakerGuard, r.speakerSex})
                    r.specificity += v >= 0 ? 1 : 0;
                r.specificity += (r.speakerChild == 1) + !r.races.empty() + !r.locKeywords.empty();
                std::erase_if(all, [&](const Remark& o) { return o.id == r.id; });  // a later file's id replaces
                all.push_back(std::move(r));
                ++n;
            } catch (const std::exception& ex) {
                spdlog::warn("outfit remarks: {}: remark #{} not loaded ({})", name, i, ex.what());
            }
        }
        spdlog::info("outfit remarks: {}: {} remarks", name, n);
    }
    g_remarks = std::move(all);
}

struct LinkNow {
    int age = 0, tunic = 0, boots = 0, mask = -1;
    bool fairy = false, drawn = false, master = false, interior = false, night = false;
    navihints::Place place;
};

bool RemarkFits(const Remark& r, const LinkNow& l, RE::Actor* a) {
    auto is = [](int want, bool have) { return want < 0 || (want == 1) == have; };
    if (r.age >= 0 && r.age != l.age) return false;
    if (r.tunic >= 0 && r.tunic != l.tunic) return false;
    if (r.boots >= 0 && r.boots != l.boots) return false;
    if (r.mask == kMaskNone && l.mask >= 0) return false;
    if (r.mask == kMaskAny && l.mask < 0) return false;
    if (r.mask >= 0 && r.mask < kMaskNone && r.mask != l.mask) return false;
    if (!is(r.fairy, l.fairy) || !is(r.weaponDrawn, l.drawn) || !is(r.masterSword, l.master) ||
        !is(r.interior, l.interior) || !is(r.night, l.night))
        return false;
    if (!is(r.speakerChild, a->IsChild()) || !is(r.speakerGuard, a->IsGuard())) return false;
    if (r.speakerSex >= 0) {
        auto* npc = a->GetActorBase();
        if (!npc || (npc->GetSex() == RE::SEX::kFemale) != (r.speakerSex == 1)) return false;
    }
    if (!r.races.empty()) {
        auto* race = a->GetRace();
        const std::string ed = navihints::EdOf(race), nm = navihints::NameOf(race);
        if (std::none_of(r.races.begin(), r.races.end(), [&](const std::string& x) {
                return navihints::IEq(ed, x) || navihints::IEq(nm, x) || navihints::IEq(ed, x + "Race");
            }))
            return false;
    }
    if (!r.locKeywords.empty()) {
        bool any = false;
        for (auto* loc : l.place.chain)
            for (const auto& k : r.locKeywords) any = any || loc->HasKeywordString(k);
        if (!any) return false;
    }
    return true;
}

struct NpcMemory {
    float lastHour = -1e9f;            // game hours passed at their last remark
    std::set<std::string> said;
};
struct RemarkState {
    std::map<RE::FormID, NpcMemory> npcs;
    std::map<RE::FormID, bool> rolled;  // NPCs in range now: their roll for this approach
    bool showing = false;
    RE::ActorHandle speaker;
    std::int64_t endNs = 0, lastNs = 0;
    float sx = -1.0f, sy = -1.0f;
} g_rs;

struct RemarkSnap {
    std::wstring text, name;
    std::int64_t startNs = 0, endNs = 0;
    bool anchor = false;
    float x = 0.5f, y = 0.25f;
};
std::mutex g_snapMutex;
RemarkSnap g_snap;

std::mt19937& Rng() {
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}

float GameHours() {
    const auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() : 0.0f;
}

bool Speaking(RE::Actor* a) {  // a Skyrim line (an ORF hello, say) is on its way out of this NPC
    auto* sm = RE::SubtitleManager::GetSingleton();
    if (!sm) return false;
    RE::BSSpinLockGuard guard(sm->lock);
    for (const auto& s : sm->subtitles)
        if (s.speaker.get().get() == a) return true;
    return false;
}

bool HeadOnScreen(RE::Actor* a, float& x, float& y) {
    RE::NiPoint3 at = a->GetPosition();
    at.z += std::clamp(a->GetHeight(), 50.0f, 250.0f) * 1.06f;
    if (auto* head = a->GetNodeByName("NPC Head [Head]")) at = head->world.translate + RE::NiPoint3{0.0f, 0.0f, 22.0f};
    auto* cam = RE::Main::WorldRootCamera();
    float z = 0.0f;
    if (!cam || !cam->WorldPtToScreenPt3(at, x, y, z, 1e-5f) || z <= 0.0f) return false;
    y = 1.0f - y;
    return x > 0.02f && x < 0.98f && y > 0.02f && y < 0.98f;
}

void Hide() {
    if (!g_rs.showing) return;
    g_rs.showing = false;
    g_rs.speaker = {};
    std::lock_guard lock(g_snapMutex);
    g_snap.text.clear();
}

void Show(RE::Actor* a, const Remark& r, const VoiceInfo* voice) {
    const std::int64_t now = NowNs();
    float secs = std::clamp(2.5f + static_cast<float>(r.text.size()) * 0.055f, 3.0f, 8.0f);
    if (voice) {
        Speak(a, *voice);
        if (voice->seconds > 0.5f) secs = std::clamp(voice->seconds + 0.6f, 2.0f, 15.0f);  // as long as the clip
    }
    g_rs.showing = true;
    g_rs.speaker = a->GetHandle();
    g_rs.endNs = now + static_cast<std::int64_t>(secs * 1e9);
    g_rs.lastNs = now;
    g_rs.sx = g_rs.sy = -1.0f;
    auto& mem = g_rs.npcs[a->GetFormID()];
    mem.lastHour = GameHours();
    mem.said.insert(r.id);
    if (!r.once.empty()) g_onceSaid.insert(r.once);
    std::lock_guard lock(g_snapMutex);
    g_snap.text = r.text;
    g_snap.name = ootdialogue::Widen(a->GetDisplayFullName());
    g_snap.startNs = now;
    g_snap.endNs = g_rs.endNs;
    g_snap.anchor = false;
}

const Remark* Choose(RE::Actor* a, const LinkNow& l) {
    const auto& said = g_rs.npcs[a->GetFormID()].said;
    std::vector<const Remark*> picks;
    std::vector<float> weights;
    for (const auto& r : g_remarks) {
        if (r.weight <= 0.0f || said.contains(r.id) || (!r.once.empty() && g_onceSaid.contains(r.once))) continue;
        if (r.rare > 0.0f && std::uniform_real_distribution<float>(0.0f, 1.0f)(Rng()) >= r.rare) continue;  // not this time
        if (!RemarkFits(r, l, a)) continue;
        const bool voiced = VoiceFor(r, a) != nullptr;
        if (g_cfg.voicedOnly && !voiced) continue;
        picks.push_back(&r);
        weights.push_back(r.weight * (1.0f + 0.5f * static_cast<float>(r.specificity)) *  // fitting the moment wins
                          (voiced ? g_cfg.voicedWeight : 1.0f));
    }
    if (picks.empty()) return nullptr;
    std::discrete_distribution<size_t> d(weights.begin(), weights.end());
    return picks[d(Rng())];
}

bool Eligible(RE::Actor* a, RE::PlayerCharacter* player, float& dist) {
    if (!a || a == player || !a->Is3DLoaded() || a->IsDead() || a->IsDisabled() || a->IsInCombat()) return false;
    if (!a->HasKeywordString("ActorTypeNPC") || a->IsHostileToActor(player)) return false;
    auto* npc = a->GetActorBase();
    if (!npc || !npc->voiceType) return false;
    if (const auto* st = a->AsActorState()) {
        if (st->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSleeping || st->IsBleedingOut() || st->IsUnconscious())
            return false;
    }
    dist = (a->GetPosition() - player->GetPosition()).Length();
    return dist <= g_cfg.range;
}

bool Facing(RE::Actor* a, RE::PlayerCharacter* player) {
    const RE::NiPoint3 d = player->GetPosition() - a->GetPosition();
    const float len = std::sqrt(d.x * d.x + d.y * d.y);
    if (len < 1.0f) return true;
    const float h = a->GetAngleZ();
    return (std::sin(h) * d.x + std::cos(h) * d.y) / len > 0.26f;  // within ~75 degrees of where they look
}

void Tick(RE::PlayerCharacter* player, bool loaded, bool blocked) {
    UpdateLook(player, loaded);
    const std::int64_t now = NowNs();
    if (g_rs.showing) {
        auto sp = g_rs.speaker.get();
        RE::Actor* a = sp.get();
        if (now > g_rs.endNs || blocked || !g_engaged || !player || !a || a->IsDead() || a->IsInCombat() ||
            (a->GetPosition() - player->GetPosition()).Length() > g_cfg.range * 2.5f) {
            Hide();
        } else {
            float x = 0.0f, y = 0.0f;
            const bool ok = HeadOnScreen(a, x, y);
            if (ok) {
                if (g_rs.sx < 0.0f) g_rs.sx = x, g_rs.sy = y;
                g_rs.sx += (x - g_rs.sx) * 0.35f;
                g_rs.sy += (y - g_rs.sy) * 0.35f;
            }
            std::lock_guard lock(g_snapMutex);
            g_snap.anchor = ok;
            g_snap.x = g_rs.sx;
            g_snap.y = g_rs.sy;
        }
    }
    if (!g_cfg.remarks || !g_engaged || !loaded || !player || !g_quarterTick) {
        if (!g_engaged) g_rs.rolled.clear();
        return;
    }
    if (now - g_lastScanNs > 5'000'000'000LL || g_remarks.empty()) {
        LoadVoices();
        LoadRemarks(false);  // at the first look, and again when a file changes (checked every 5 s)
        g_lastScanNs = now;
    }
    if (g_rs.showing || blocked || g_remarks.empty() || navihints::CommentShowing()) return;
    if (g_rs.lastNs && now - g_rs.lastNs < static_cast<std::int64_t>(g_cfg.gap * 1e9)) return;
    if (player->IsSneaking()) return;  // unnoticed

    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return;
    std::set<RE::FormID> inRange;
    RE::Actor* best = nullptr;
    float bestDist = 1e9f;
    for (auto& handle : lists->highActorHandles) {
        auto ap = handle.get();
        RE::Actor* a = ap.get();
        float dist = 0.0f;
        if (!Eligible(a, player, dist)) continue;
        const RE::FormID id = a->GetFormID();
        inRange.insert(id);
        auto [it, fresh] = g_rs.rolled.try_emplace(id, false);
        if (fresh) it->second = std::uniform_real_distribution<float>(0.0f, 1.0f)(Rng()) < g_cfg.chance;  // once per approach
        if (!it->second) continue;
        if (auto m = g_rs.npcs.find(id); m != g_rs.npcs.end() && GameHours() - m->second.lastHour < g_cfg.hours) continue;
        if (dist >= bestDist || !Facing(a, player) || Speaking(a)) continue;
        bool arg = false;
        if (!a->HasLineOfSight(player, arg)) continue;
        float x, y;
        if (!HeadOnScreen(a, x, y)) continue;
        best = a;
        bestDist = dist;
    }
    std::erase_if(g_rs.rolled, [&](const auto& kv) { return !inRange.contains(kv.first); });  // left: a new roll next time
    if (!best) return;

    LinkNow l;
    l.age = g_linkChild ? 1 : 0;
    l.tunic = g_linkChild ? 0 : itemmenu::WornTunic();
    l.boots = itemmenu::g_items && itemmenu::g_items->bootsValid ? std::min<int>(itemmenu::g_items->boots, 2) : 0;
    l.mask = masks::Worn();
    l.fairy = g_navi.host && g_navi.posValid;
    l.drawn = player->AsActorState() && player->AsActorState()->IsWeaponDrawn();
    l.master = mastersword::IsMasterSword(player->GetEquippedObject(false)) ||
               mastersword::IsMasterSword(player->GetEquippedObject(true));
    l.place = navihints::Here(player);
    l.interior = l.place.interior;
    const float hour = RE::Calendar::GetSingleton() ? RE::Calendar::GetSingleton()->GetHour() : 12.0f;
    l.night = hour >= 20.0f || hour < 6.0f;
    const Remark* r = Choose(best, l);
    if (!r) {
        g_rs.rolled[best->GetFormID()] = false;  // nothing fits them now: not again this approach
        return;
    }
    const VoiceInfo* voice = VoiceFor(*r, best);
    Show(best, *r, voice);
    spdlog::info("outfit remarks: {} says \"{}\" ({} Link, {})", best->GetDisplayFullName(), r->id,
                 g_linkChild ? "child" : "adult", voice ? "voiced" : "text only");
}

bool RemarkShowing() { return g_rs.showing; }

// Render thread (navihints::Draw).
void DrawRemark(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    RemarkSnap s;
    {
        std::lock_guard lock(g_snapMutex);
        s = g_snap;
    }
    if (s.text.empty() || !s.anchor) return;  // only over the speaker: off screen it waits (or runs out)
    navihints::Balloon bl;
    bl.text = s.text;
    bl.name = s.name;
    bl.startNs = s.startNs;
    bl.endNs = s.endNs;
    bl.anchor = true;
    bl.x = s.x;
    bl.y = s.y;
    bl.fill = RE::NiColor{0.10f, 0.08f, 0.06f};
    bl.edge = RE::NiColor{0.80f, 0.74f, 0.62f};
    navihints::DrawBalloon(b, device, W, H, bl);
}

}  // namespace outfitlook
