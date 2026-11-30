// Navi's hints in Skyrim. User, 2026-11-28: "build the navi feature, where pressing right on the dpad has navi give you a
// hint in skyrim, there should also be some type of framework where you can add more hints for navi depending on your
// location in skyrim so its compatible with all skyrim location mods ... generate the base hints for skyrim yourself
// if youd like but make them editable". Included by plugin.cpp inside its anonymous namespace after sneak.inl (uses the
// dialogue window's art and fonts, ootdialogue::r, and draws through hearts_hud.inl's g_drawNavi slot).
//
// D-pad right (INI [Navi] NaviHintButton, a Skyrim gamepad code) while following, or NaviHintKey on the keyboard at
// any time: Navi says "Hey!" / "Listen!" (her remake voice, Sound\oot\navi, tools/make_navi_sounds.py), flies in front
// of Link (NaviFrame: Talking()) and her hint types out in the remake's talk window with her name tag. Pressing again
// while it types shows the page at once (or turns it); on the last page it closes the window, and the next press gives
// her next hint for this place.
//
// The hints are data: every *.json in Data\SKSE\Plugins\OoTBridgeNaviHints\ (loaded in file-name order, re-read when a
// file changes, so edits show on the next press). Any mod can add its own file there. A hint picks where it applies
// by the player's BGSLocation and its parents (Skyrim.esm's own chain: Bleak Falls Barrow -> Falkreath Hold), the
// location keywords (LocTypeDungeon, LocTypeDraugrCrypt... which location mods reuse, so their places get the generic
// hints with no file of their own), the cell, the worldspace, and conditions (a quest's state, Link's age, day/night,
// combat, level). Forms are named as "Plugin.esp|0x123456" (load-order proof), by editor ID, or by in-game name.
// The most specific match comes first; repeated presses walk through the rest. docs/NAVI.md has the format.
//
// Alerts: a hint marked "alert" for the place Link just walked into makes Navi call out once ("Hey!"), glow
// NaviColorTalk and show a small Navi prompt until it is read (OoT's C-up Navi), at most every NaviAlertCooldown s.

// outfit_look.inl (included after navi_comments.inl): NPCs' remarks on Link's look, drawn in this slot
namespace outfitlook {
bool RemarkShowing();
void Tick(RE::PlayerCharacter* player, bool loaded, bool blocked);
void DrawRemark(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H);
}

namespace navihints {

constexpr const wchar_t* kFolder = L"Data\\SKSE\\Plugins\\OoTBridgeNaviHints";

// ---- helpers ----
std::string Trim(std::string_view s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos) return {};
    const auto b = s.find_last_not_of(" \t\r\n");
    return std::string(s.substr(a, b - a + 1));
}
bool IEq(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}
std::string RefOf(const RE::TESForm* f) {  // "Plugin.esm|0x00ABCD", as a hint file names it
    if (!f) return "-";
    const auto* file = f->GetFile(0);
    if (!file) return std::format("0x{:08X}", f->GetFormID());
    return std::format("{}|0x{:06X}", file->GetFilename(), f->GetLocalFormID());
}
const char* NameOf(const RE::TESForm* f) {
    const char* n = f ? f->GetName() : nullptr;
    return n && *n ? n : "";
}
const char* EdOf(const RE::TESForm* f) {  // the editor ID, when Skyrim keeps it (cells, worldspaces, keywords, quests)
    const char* e = f ? f->GetFormEditorID() : nullptr;
    return e && *e ? e : "";
}
std::string Narrow(const std::filesystem::path& p) {
    const std::wstring w = p.filename().wstring();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

// ---- the data ----
struct Ref {               // a form named in a hint file
    std::string text;      // as written
    bool pluginRef = false;
    RE::FormID id = 0;     // pluginRef: resolved (0 = that plugin isn't loaded: never matches)
    RE::FormID byEditorId = 0;  // a plain name that is also an editor ID Skyrim keeps in memory
};

struct QuestCond {
    Ref quest;
    int running = -1, completed = -1;  // -1 = either
    int minStage = -1, maxStage = -1;
    bool resolved = false;
    RE::TESQuest* form = nullptr;
};

struct Hint {
    std::string id, file;
    std::vector<Ref> locations, cells, worldspaces;
    std::vector<std::string> keywords;
    int interior = -1;       // -1 either, 0 outdoors, 1 indoors
    std::vector<QuestCond> quests;
    int age = -1;            // -1 either, 0 adult, 1 child
    int night = -1;          // -1 either, 0 day, 1 night
    int combat = -1;
    int minLevel = 0, maxLevel = 0;
    int priority = 0;
    bool alert = false;
    std::string voice = "Attention";
    std::vector<std::string> text;
    // a comment's own keys (the "comments" lists, src/navi_comments.inl)
    std::string event;
    float chance = 1.0f, cooldown = 300.0f, idleSeconds = 120.0f;
    std::vector<std::string> targetKeywords, targetRaces;
    int targetHostile = -1;
    std::string weather;
};

std::vector<Hint> g_hints;
std::vector<Hint> g_comments;  // Navi's little comments (src/navi_comments.inl)
std::string g_signature;      // file names, sizes and times last loaded
bool g_loadedOnce = false;
int g_unresolved = 0;         // refs to plugins that aren't loaded (their hints just never match)

Ref MakeRef(const std::string& raw) {
    Ref r;
    r.text = Trim(raw);
    const auto bar = r.text.find('|');
    if (bar != std::string::npos) {
        r.pluginRef = true;
        const std::string plugin = Trim(std::string_view(r.text).substr(0, bar));
        const std::string idText = Trim(std::string_view(r.text).substr(bar + 1));
        auto* dh = RE::TESDataHandler::GetSingleton();
        const auto* file = dh ? dh->LookupModByName(plugin) : nullptr;
        if (file && file->compileIndex != 0xFF) {
            try {
                auto local = static_cast<RE::FormID>(std::stoul(idText, nullptr, 16));
                local &= file->IsLight() ? 0xFFFu : 0xFFFFFFu;
                r.id = dh->LookupFormID(local, plugin);
            } catch (...) {
                spdlog::warn("navi hints: \"{}\" has no readable form ID after the |", r.text);
            }
        }
        if (!r.id) ++g_unresolved;
        return r;
    }
    if (!r.text.empty()) {
        if (auto* f = RE::TESForm::LookupByEditorID(r.text)) r.byEditorId = f->GetFormID();
    }
    return r;
}

bool Matches(const RE::TESForm* f, const Ref& r) {
    if (!f) return false;
    if (r.pluginRef) return r.id != 0 && f->GetFormID() == r.id;
    if (r.byEditorId && f->GetFormID() == r.byEditorId) return true;
    const char* ed = EdOf(f);
    if (*ed && IEq(ed, r.text)) return true;
    const char* n = f->GetName();
    return n && *n && IEq(n, r.text);
}

// a string or a list of strings
std::vector<std::string> Strings(const nlohmann::json& v) {
    std::vector<std::string> out;
    if (v.is_string()) {
        out.push_back(v.get<std::string>());
    } else if (v.is_array()) {
        for (const auto& e : v)
            if (e.is_string()) out.push_back(e.get<std::string>());
    }
    return out;
}

int Tri(const nlohmann::json& v) { return v.is_boolean() ? (v.get<bool>() ? 1 : 0) : -1; }

QuestCond MakeQuest(const nlohmann::json& v) {
    QuestCond q;
    if (v.is_string()) {  // just a name: the quest is running
        q.quest = MakeRef(v.get<std::string>());
        q.running = 1;
        return q;
    }
    q.quest = MakeRef(v.value("id", std::string{}));
    if (v.contains("running")) q.running = Tri(v["running"]);
    if (v.contains("completed")) q.completed = Tri(v["completed"]);
    q.minStage = v.value("minStage", -1);
    q.maxStage = v.value("maxStage", -1);
    if (q.running < 0 && q.completed < 0) q.running = 1;  // stages alone: of the running quest (2026-11-29)
    return q;
}

bool ParseHint(const nlohmann::json& j, const std::string& file, size_t index, Hint& h, bool& disable) {
    static const std::set<std::string> kKnown = {"id", "disable", "location", "cell", "worldspace", "keyword",
                                                 "interior", "quest", "age", "time", "combat", "minLevel", "maxLevel",
                                                 "priority", "alert", "voice", "text", "comment", "_comment",
                                                 // comments (navi_comments.inl)
                                                 "event", "chance", "cooldown", "idleSeconds", "targetKeyword",
                                                 "targetRace", "targetHostile", "weather"};
    h.file = file;
    h.id = j.value("id", std::format("{}#{}", file, index + 1));
    for (auto it = j.begin(); it != j.end(); ++it)
        if (!kKnown.contains(it.key())) spdlog::warn("navi hints: {}: hint \"{}\": unknown key \"{}\" (ignored)", file, h.id, it.key());
    disable = j.value("disable", false);
    if (disable) return true;
    if (j.contains("location"))
        for (auto& s : Strings(j["location"])) h.locations.push_back(MakeRef(s));
    if (j.contains("cell"))
        for (auto& s : Strings(j["cell"])) h.cells.push_back(MakeRef(s));
    if (j.contains("worldspace"))
        for (auto& s : Strings(j["worldspace"])) h.worldspaces.push_back(MakeRef(s));
    if (j.contains("keyword"))
        for (auto& s : Strings(j["keyword"])) h.keywords.push_back(Trim(s));
    if (j.contains("interior")) h.interior = Tri(j["interior"]);
    if (j.contains("quest")) {
        const auto& q = j["quest"];
        if (q.is_array()) {
            for (const auto& e : q) h.quests.push_back(MakeQuest(e));
        } else {
            h.quests.push_back(MakeQuest(q));
        }
    }
    if (j.contains("age")) {
        const auto a = j["age"].is_string() ? j["age"].get<std::string>() : std::string{};
        h.age = IEq(a, "child") ? 1 : IEq(a, "adult") ? 0 : -1;
    }
    if (j.contains("time")) {
        const auto t = j["time"].is_string() ? j["time"].get<std::string>() : std::string{};
        h.night = IEq(t, "night") ? 1 : IEq(t, "day") ? 0 : -1;
    }
    if (j.contains("combat")) h.combat = Tri(j["combat"]);
    h.minLevel = j.value("minLevel", 0);
    h.maxLevel = j.value("maxLevel", 0);
    h.priority = j.value("priority", 0);
    h.alert = j.value("alert", false);
    if (j.contains("voice") && j["voice"].is_string()) h.voice = j["voice"].get<std::string>();
    if (j.contains("text")) h.text = Strings(j["text"]);
    if (j.contains("event") && j["event"].is_string()) h.event = Trim(j["event"].get<std::string>());
    h.chance = std::clamp(j.value("chance", 1.0f), 0.0f, 1.0f);
    h.cooldown = std::max(0.0f, j.value("cooldown", 300.0f));
    h.idleSeconds = std::max(5.0f, j.value("idleSeconds", 120.0f));
    if (j.contains("targetKeyword"))
        for (auto& s : Strings(j["targetKeyword"])) h.targetKeywords.push_back(Trim(s));
    if (j.contains("targetRace"))
        for (auto& s : Strings(j["targetRace"])) h.targetRaces.push_back(Trim(s));
    if (j.contains("targetHostile")) h.targetHostile = Tri(j["targetHostile"]);
    if (j.contains("weather") && j["weather"].is_string()) h.weather = Trim(j["weather"].get<std::string>());
    std::erase_if(h.text, [](const std::string& s) { return Trim(s).empty(); });
    if (h.text.empty()) {
        spdlog::warn("navi hints: {}: hint \"{}\" has no text (skipped)", file, h.id);
        return false;
    }
    return true;
}

std::vector<std::filesystem::path> HintFiles(std::string& signature) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(kFolder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        auto ext = it->path().extension().wstring();
        for (auto& c : ext) c = static_cast<wchar_t>(std::towlower(c));
        if (ext == L".json") files.push_back(it->path());
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return ::_wcsicmp(a.filename().c_str(), b.filename().c_str()) < 0;
    });
    signature.clear();
    for (const auto& f : files) {
        std::error_code e2;
        const auto size = std::filesystem::file_size(f, e2);
        const auto time = std::filesystem::last_write_time(f, e2).time_since_epoch().count();
        signature += std::format("{}:{}:{};", Narrow(f), size, time);
    }
    return files;
}

// How Navi words the quest you track in the journal (src: the "questLog" object of any hint file; a later file's keys
// win). {quest} {objective} {target}; the target sentences: {where} {direction} {distance}.
struct QuestLogText {
    std::string text = "Listen, Link! For \"{quest}\": {objective}. {target}";
    std::string target = "It's in {where}, {direction} of here, about {distance} away!";
    std::string targetNoWhere = "It's {direction} of here, about {distance} away!";
    std::string targetInside = "It's in {where}.";
    std::string targetHere = "It's really close, Link! Look around!";
    std::string optional = "{objective} (if you want)";
    std::string voice = "TalkToLink";
} g_ql;

void ApplyQuestLogText(const nlohmann::json& j, const std::string& file) {
    static const std::pair<const char*, std::string QuestLogText::*> kKeys[] = {
        {"text", &QuestLogText::text},           {"target", &QuestLogText::target},
        {"targetNoWhere", &QuestLogText::targetNoWhere}, {"targetInside", &QuestLogText::targetInside},
        {"targetHere", &QuestLogText::targetHere}, {"optional", &QuestLogText::optional},
        {"voice", &QuestLogText::voice}};
    for (auto it = j.begin(); it != j.end(); ++it) {
        bool known = false;
        for (const auto& [key, member] : kKeys)
            if (it.key() == key && it->is_string()) {
                g_ql.*member = it->get<std::string>();
                known = true;
            }
        if (!known && it.key() != "comment" && it.key() != "_comment")
            spdlog::warn("navi hints: {}: questLog: unknown key \"{}\" (ignored)", file, it.key());
    }
}

// (Re)load when the folder changed. Main thread (needs the data handler for form refs).
void EnsureLoaded() {
    std::string sig;
    const auto files = HintFiles(sig);
    if (g_loadedOnce && sig == g_signature) return;
    g_loadedOnce = true;
    g_signature = sig;
    g_unresolved = 0;
    g_ql = {};
    std::vector<Hint> hints, comments;
    int ok = 0;
    for (const auto& path : files) {
        const std::string name = Narrow(path);
        std::ifstream f(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        nlohmann::json j;
        try {
            j = nlohmann::json::parse(text, nullptr, true, true);  // // and /* */ comments allowed
        } catch (const nlohmann::json::parse_error& e) {
            const auto upto = std::min<size_t>(e.byte, text.size());
            const auto line = 1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(upto), '\n');
            spdlog::warn("navi hints: {} not loaded: JSON error near line {}: {}", name, line, e.what());
            continue;
        }
        // "requires": a plugin name or a list of them; a file for a mod is skipped whole when its plugin isn't loaded
        // (2026-11-30, 40_RelicsOfHyrule.json: its hints for vanilla dungeons name them by Skyrim.esm refs, which
        // would otherwise show without Relics of Hyrule)
        if (j.is_object() && j.contains("requires")) {
            std::vector<std::string> need;
            if (j["requires"].is_string()) need.push_back(j["requires"].get<std::string>());
            if (j["requires"].is_array()) {
                for (const auto& r : j["requires"]) {
                    if (r.is_string()) need.push_back(r.get<std::string>());
                }
            }
            auto* dh = RE::TESDataHandler::GetSingleton();
            const auto missing = std::find_if(need.begin(), need.end(), [&](const std::string& p) {
                return !dh || (!dh->LookupModByName(p) && !dh->LookupLoadedLightModByName(p));
            });
            if (missing != need.end()) {
                spdlog::info("navi hints: {} skipped: needs {}, not loaded", name, *missing);
                ++ok;
                continue;
            }
        }
        const bool hasQuestLog = j.is_object() && j.contains("questLog") && j["questLog"].is_object();
        if (hasQuestLog) ApplyQuestLogText(j["questLog"], name);
        const nlohmann::json* list = j.is_array() ? &j : (j.is_object() && j.contains("hints") ? &j["hints"] : nullptr);
        const nlohmann::json* clist = j.is_object() && j.contains("comments") ? &j["comments"] : nullptr;
        if ((!list || !list->is_array()) && (!clist || !clist->is_array())) {
            if (hasQuestLog) {
                ++ok;
                continue;
            }
            spdlog::warn("navi hints: {} not loaded: expected {{\"hints\": [ ... ]}} or {{\"comments\": [ ... ]}}", name);
            continue;
        }
        // a list of hints (or of comments, navi_comments.inl): the same id again (in this file or a later one) replaces
        // it; "disable": true removes it
        auto addList = [&](const nlohmann::json& arr, std::vector<Hint>& into, bool comment) {
            int n = 0;
            for (size_t i = 0; i < arr.size(); ++i) {
                const auto& e = arr[i];
                if (!e.is_object()) continue;
                Hint h;
                bool disable = false;
                try {
                    if (!ParseHint(e, name, i, h, disable)) continue;
                } catch (const std::exception& ex) {
                    spdlog::warn("navi hints: {}: {} #{} not loaded ({})", name, comment ? "comment" : "hint", i + 1, ex.what());
                    continue;
                }
                if (comment) {
                    if (!disable && h.event.empty()) {
                        spdlog::warn("navi hints: {}: comment \"{}\" has no \"event\" (skipped)", name, h.id);
                        continue;
                    }
                    if (!e.contains("voice")) h.voice = "SE_Navi_Emote00";  // a little chime, not her call
                } else if (!h.event.empty()) {
                    spdlog::warn("navi hints: {}: hint \"{}\" has an \"event\" - comments go in \"comments\"", name, h.id);
                }
                auto same = std::find_if(into.begin(), into.end(), [&](const Hint& o) { return o.id == h.id; });
                if (disable) {
                    if (same != into.end()) into.erase(same);
                    continue;
                }
                if (same != into.end()) {
                    *same = std::move(h);
                } else {
                    into.push_back(std::move(h));
                }
                ++n;
            }
            return n;
        };
        const int n = list && list->is_array() ? addList(*list, hints, false) : 0;
        const int nc = clist && clist->is_array() ? addList(*clist, comments, true) : 0;
        ++ok;
        spdlog::info("navi hints: {}: {} hints, {} comments", name, n, nc);
    }
    g_hints = std::move(hints);
    g_comments = std::move(comments);
    spdlog::info("navi hints: {} hints from {} of {} files in SKSE\\Plugins\\OoTBridgeNaviHints ({} refs to plugins not "
                 "loaded)", g_hints.size(), ok, files.size(), g_unresolved);
}

// ---- where Link is ----
struct Place {
    std::vector<RE::BGSLocation*> chain;  // current location, then its parents
    RE::TESObjectCELL* cell = nullptr;
    RE::TESWorldSpace* world = nullptr;
    bool interior = false;
};

Place Here(RE::PlayerCharacter* p) {
    Place pl;
    for (auto* l = p->GetCurrentLocation(); l && pl.chain.size() < 16; l = l->parentLoc) {
        if (std::find(pl.chain.begin(), pl.chain.end(), l) != pl.chain.end()) break;
        pl.chain.push_back(l);
    }
    pl.cell = p->GetParentCell();
    pl.world = p->GetWorldspace();
    pl.interior = pl.cell && pl.cell->IsInteriorCell();
    return pl;
}

bool QuestOk(QuestCond& q) {
    if (!q.resolved) {
        q.resolved = true;
        if (q.quest.pluginRef) {
            q.form = q.quest.id ? RE::TESForm::LookupByID<RE::TESQuest>(q.quest.id) : nullptr;
        } else {
            q.form = q.quest.byEditorId ? RE::TESForm::LookupByID<RE::TESQuest>(q.quest.byEditorId) : nullptr;
            if (!q.form && !q.quest.text.empty()) q.form = RE::TESForm::LookupByEditorID<RE::TESQuest>(q.quest.text);
        }
    }
    auto* quest = q.form;
    if (!quest) return false;  // a quest from a plugin that isn't loaded
    if (q.running >= 0 && quest->IsRunning() != (q.running != 0)) return false;
    if (q.completed >= 0 && quest->IsCompleted() != (q.completed != 0)) return false;
    const int stage = quest->GetCurrentStageID();
    if (q.minStage >= 0 && stage < q.minStage) return false;
    if (q.maxStage >= 0 && stage > q.maxStage) return false;
    return true;
}

// How well a hint fits here: -1 not at all, else higher = more specific (shown first).
int Score(Hint& h, const Place& p, RE::PlayerCharacter* player) {
    int best = 0, terms = 0;
    if (!h.cells.empty()) {
        if (!std::any_of(h.cells.begin(), h.cells.end(), [&](const Ref& r) { return Matches(p.cell, r); })) return -1;
        best = std::max(best, 1000);
        ++terms;
    }
    if (!h.locations.empty()) {
        int depth = -1;
        for (size_t d = 0; d < p.chain.size() && depth < 0; ++d)
            for (const auto& r : h.locations)
                if (Matches(p.chain[d], r)) {
                    depth = static_cast<int>(d);
                    break;
                }
        if (depth < 0) return -1;
        best = std::max(best, std::max(300, 800 - 60 * depth));
        ++terms;
    }
    if (!h.keywords.empty()) {
        int depth = -1;
        for (size_t d = 0; d < p.chain.size() && depth < 0; ++d)
            for (const auto& k : h.keywords)
                if (p.chain[d]->HasKeywordString(k)) {
                    depth = static_cast<int>(d);
                    break;
                }
        if (depth < 0) return -1;
        best = std::max(best, std::max(120, 250 - 25 * depth));
        ++terms;
    }
    if (!h.worldspaces.empty()) {
        if (!std::any_of(h.worldspaces.begin(), h.worldspaces.end(), [&](const Ref& r) { return Matches(p.world, r); }))
            return -1;
        best = std::max(best, 100);
        ++terms;
    }
    if (h.interior >= 0) {
        if (p.interior != (h.interior != 0)) return -1;
        best = std::max(best, 20);
        ++terms;
    }
    int bonus = 10 * std::max(0, terms - 1);
    if (!h.quests.empty()) {
        for (auto& q : h.quests)
            if (!QuestOk(q)) return -1;
        bonus += terms ? 150 : 200;  // a quest's own hint: right after the place's own ones
        if (std::any_of(h.quests.begin(), h.quests.end(), [](const QuestCond& q) { return q.minStage >= 0 || q.maxStage >= 0; }))
            bonus += 50;  // ...a hint for this stage before one for the whole quest
    }
    if (h.age >= 0) {
        if (g_linkChild != (h.age == 1)) return -1;
        bonus += 20;
    }
    if (h.night >= 0) {
        const auto* cal = RE::Calendar::GetSingleton();
        const float hour = cal ? cal->GetHour() : 12.0f;
        const bool night = hour < 6.0f || hour >= 20.0f;
        if (night != (h.night == 1)) return -1;
        bonus += 20;
    }
    if (h.combat >= 0) {
        if (player->IsInCombat() != (h.combat == 1)) return -1;
        bonus += h.combat == 1 ? 400 : 0;  // a fight's hint goes before the place's
    }
    const int level = player->GetLevel();
    if (h.minLevel > 0 && level < h.minLevel) return -1;
    if (h.maxLevel > 0 && level > h.maxLevel) return -1;
    return std::max(0, best + bonus + h.priority);
}

struct Candidate {
    Hint* h;
    int score;
};
std::vector<Candidate> Candidates(const Place& p, RE::PlayerCharacter* player) {
    std::vector<Candidate> out;
    for (auto& h : g_hints) {
        const int s = Score(h, p, player);
        if (s >= 0) out.push_back({&h, s});
    }
    std::stable_sort(out.begin(), out.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    return out;
}

std::string PlaceText(const Place& p) {
    std::string s;
    for (size_t d = 0; d < p.chain.size(); ++d) {
        auto* l = p.chain[d];
        std::string kws;
        l->ForEachKeyword([&](RE::BGSKeyword* k) {
            const char* ed = EdOf(k);
            if (std::string_view(ed).starts_with("LocType")) kws += std::string(kws.empty() ? "" : ",") + ed;
            return RE::BSContainer::ForEachResult::kContinue;
        });
        s += std::format("{}location \"{}\" {}{}{}", d ? " < " : "", NameOf(l), RefOf(l),
                         *EdOf(l) ? std::format(" ({})", EdOf(l)) : std::string{},
                         kws.empty() ? std::string{} : " [" + kws + "]");
    }
    if (p.chain.empty()) s += "no location";
    if (p.cell) {
        s += std::format("; cell \"{}\" {} {}", NameOf(p.cell), EdOf(p.cell), RefOf(p.cell));
    }
    if (p.world) s += std::format("; worldspace {} {}", EdOf(p.world), RefOf(p.world));
    s += p.interior ? "; interior" : "; exterior";
    return s;
}

// ---- voice (the remake's, mod/sound/oot/navi) ----
// The clips on disk are listed once (2026-11-28: "navi sometimes doesnt play a voiceline" - picking a random number
// 00..09 hit clips that don't exist, and a clip that failed once was never tried again).
RE::BSSoundHandle g_voice;
std::map<std::string, std::vector<std::string>> g_clips;  // lower-case group ("attention") -> clip names on disk
std::map<std::string, std::string> g_clipNames;           // lower-case clip name -> clip name
bool g_clipsScanned = false;

std::string Lower(std::string v) {
    for (auto& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return v;
}

void ScanClips() {
    g_clipsScanned = true;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(L"Data\\Sound\\oot\\navi", ec), end; !ec && it != end; it.increment(ec)) {
        std::string name = Narrow(it->path());
        if (name.size() < 5 || Lower(name.substr(name.size() - 4)) != ".wav") continue;
        name.resize(name.size() - 4);
        std::string group = name;
        while (!group.empty() && std::isdigit(static_cast<unsigned char>(group.back()))) group.pop_back();
        g_clips[Lower(group)].push_back(name);
        g_clipNames[Lower(name)] = name;
    }
    spdlog::info("navi hints: {} voice clips in {} groups under Sound\\oot\\navi", g_clipNames.size(), g_clips.size());
}

bool PlayFile(const std::string& name) {
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!audio) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        for (const char* fmt : {"Sound\\oot\\navi\\{}.wav", "Data\\Sound\\oot\\navi\\{}.wav"}) {
            const std::string f = std::vformat(fmt, std::make_format_args(name));
            RE::BSResource::ID id;
            id.GenerateFromPath(f.c_str());
            RE::BSSoundHandle h;
            audio->GetSoundHandleByFile(h, id, 0x1A, 128);
            if (!h.IsValid()) continue;
            if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Get3D()) h.SetObjectToFollow(p->Get3D());
            if (g_voice.IsValid()) g_voice.Stop();
            if (h.Play()) {
                g_voice = h;
                return true;
            }
        }
    }
    spdlog::warn("navi hints: voice clip {} did not play", name);
    return false;
}

void Voice(const std::string& group) {
    if (!g_settings.naviVoice || group.empty() || IEq(group, "none")) return;
    if (!g_clipsScanned) ScanClips();
    std::vector<std::string> pool;
    if (auto exact = g_clipNames.find(Lower(group)); exact != g_clipNames.end()) {
        pool.push_back(exact->second);
    } else if (auto grp = g_clips.find(Lower(group)); grp != g_clips.end()) {
        pool = grp->second;
    } else if (g_clipNames.empty()) {  // no loose files seen (packed in a BSA?): try the names blind
        for (int i = 0; i < 10; ++i) pool.push_back(std::format("{}{:02}", group, i));
    }
    if (pool.empty()) {
        static int warned = 0;
        if (warned++ < 5) spdlog::warn("navi hints: no voice clip {} under Sound\\oot\\navi (tools/make_navi_sounds.py)", group);
        return;
    }
    static std::mt19937 rng{std::random_device{}()};
    const size_t start = std::uniform_int_distribution<size_t>(0, pool.size() - 1)(rng);
    for (size_t k = 0; k < pool.size(); ++k) {
        const auto& clip = pool[(start + k) % pool.size()];
        if (PlayFile(clip)) {
            spdlog::info("navi hints: voice {}", clip);
            return;
        }
    }
}

// ---- state: input sink -> main thread -> render thread ----
std::atomic<int> g_presses{0};
std::atomic<int> g_skips{0};                  // main -> render: show the page at once / turn it
std::atomic<std::uint64_t> g_lastPageSerial{0};  // render -> main: this hint's last page is fully typed (a press = next hint)
std::atomic<std::uint64_t> g_doneSerial{0};   // render -> main: this hint has been read and faded out

struct Snap {
    bool open = false;
    std::wstring text;
    std::int64_t startNs = 0;
    std::uint64_t serial = 0;
    float alert = 0.0f;  // the "Navi has something to say" prompt, 0..1
    // her little comment balloon (navi_comments.inl): text, when, and where Navi is on screen (0..1, y down)
    std::wstring comment;
    std::int64_t commentStartNs = 0, commentEndNs = 0;
    bool commentAnchor = false;
    float commentX = 0.5f, commentY = 0.2f;
};
std::mutex g_mutex;
Snap g_snap;

// navi_comments.inl (included after this file, same namespace)
void CommentsTick(RE::PlayerCharacter* player, bool loaded, bool blocked);
bool CommentShowing();
void DrawComment(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H, const Snap& s);

bool g_open = false;  // main thread's copy
std::uint64_t g_serial = 0;
std::string g_lastKey;  // the candidate list last walked through, and the next one to give
size_t g_next = 0;
std::set<std::string> g_heard;  // hint ids given this session

struct AlertState {
    bool pending = false;
    std::string hintId;
    std::int64_t sinceNs = 0, lastNs = 0;
    RE::FormID loc = 0, cell = 0;
    bool placeKnown = false;
} g_alert;

void Close(const char* why) {
    if (!g_open) return;
    g_open = false;
    {
        std::lock_guard lock(g_mutex);
        g_snap.open = false;
    }
    spdlog::info("navi hints: window closed ({})", why);
}

std::wstring Fill(std::wstring t, RE::PlayerCharacter* player, const Place& p) {
    auto replace = [&](const wchar_t* key, const std::wstring& value) {
        for (size_t at; (at = t.find(key)) != std::wstring::npos;) t.replace(at, std::wcslen(key), value);
    };
    replace(L"{player}", ootdialogue::Widen(NameOf(player)));
    const char* here = !p.chain.empty() ? NameOf(p.chain[0]) : NameOf(p.cell);
    replace(L"{location}", ootdialogue::Widen(*here ? here : "here"));
    std::string hold;
    for (auto* l : p.chain)
        if (l->HasKeywordString("LocTypeHold")) {
            hold = NameOf(l);
            break;
        }
    replace(L"{hold}", ootdialogue::Widen(hold.empty() ? "Skyrim" : hold.c_str()));
    return t;
}

// The call-out on a hint request: one of NaviHintVoice's entries at random ("Hey!" / "Listen!"), or the hint's own.
std::string RequestVoice(const std::string& own) {
    std::istringstream in(g_settings.naviHintVoice);
    std::vector<std::string> list;
    for (std::string w; in >> w;) list.push_back(w);
    if (list.empty()) return own;
    static std::mt19937 rng{std::random_device{}()};
    return list[std::uniform_int_distribution<size_t>(0, list.size() - 1)(rng)];
}

void Show(const std::wstring& text, const std::string& voice) {
    {
        std::lock_guard lock(g_mutex);
        g_snap.open = true;
        g_snap.text = text;
        g_snap.startNs = NowNs();
        g_snap.serial = ++g_serial;
    }
    g_open = true;
    Voice(voice);
}

// ---- the quest you track in the journal (user, 2026-11-29: "can you make navi hints based on your selected quest in
// your quest log, if not in a dungeon puzzle") ----
// Works for any quest, a mod's too: the newest objective shown for a quest marked active (tracked) in the journal picks
// the quest; each of its shown objectives becomes one hint, its text from the objective itself (<Alias=...> and
// <Global=...> filled in) and where its quest marker points (the target alias' ref, or for one indoors / elsewhere the
// world marker of its location or a parent location): direction and distance from Link. That hint goes first, right
// before the place's own hints and the hint files' hints for that quest - except in a dungeon, where the dungeon's own
// hints (its puzzles) go first and the quest comes after them.
struct Tracked {
    RE::TESQuest* quest = nullptr;
    std::vector<RE::BGSQuestObjective*> objectives;
};

Tracked TrackedQuest(RE::PlayerCharacter* player) {
    Tracked t;
    const auto& list = player->GetPlayerRuntimeData().objectives;
    for (const auto& inst : list) {  // newest last
        auto* o = inst.Objective;
        if (o && o->ownerQuest && inst.InstanceState == RE::QUEST_OBJECTIVE_STATE::kDisplayed && o->ownerQuest->IsActive())
            t.quest = o->ownerQuest;
    }
    if (!t.quest) return t;
    for (const auto& inst : list) {
        auto* o = inst.Objective;
        if (o && o->ownerQuest == t.quest && inst.InstanceState == RE::QUEST_OBJECTIVE_STATE::kDisplayed &&
            std::find(t.objectives.begin(), t.objectives.end(), o) == t.objectives.end())
            t.objectives.push_back(o);
    }
    return t;
}

void ReplaceAll(std::string& s, std::string_view key, std::string_view value) {
    for (size_t at = 0; (at = s.find(key, at)) != std::string::npos; at += value.size()) s.replace(at, key.size(), value);
}

std::string SplitCamel(const std::string& s) {  // "RiverwoodFriend" -> "Riverwood Friend" (an alias we can't fill)
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i && std::isupper(static_cast<unsigned char>(s[i])) && std::islower(static_cast<unsigned char>(s[i - 1])))
            out += ' ';
        out += s[i];
    }
    return out;
}

std::string TagValue(RE::TESQuest* quest, const std::string& kind, const std::string& name) {
    if (kind.starts_with("Global")) {
        auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(name);
        return g ? std::format("{}", static_cast<int>(g->value)) : std::string{};
    }
    if (kind.starts_with("Alias")) {
        for (auto* al : quest->aliases) {
            if (!al || !IEq(al->aliasName.c_str() ? al->aliasName.c_str() : "", name)) continue;
            if (auto ref = quest->GetAliasedRef(al->aliasID).get()) {
                const char* n = ref->GetDisplayFullName();
                if (n && *n) return n;
            }
            break;
        }
    }
    return SplitCamel(name);
}

std::string ObjectiveText(RE::BGSQuestObjective* o) {
    const std::string s = o->displayText.c_str() ? o->displayText.c_str() : "";
    std::string out;
    size_t i = 0;
    for (;;) {
        const size_t a = s.find('<', i);
        const size_t b = a == std::string::npos ? std::string::npos : s.find('>', a);
        if (b == std::string::npos) {
            out += s.substr(i);
            break;
        }
        out += s.substr(i, a - i);
        const std::string tag = s.substr(a + 1, b - a - 1);
        const size_t eq = tag.find('=');
        out += eq == std::string::npos ? std::string{} : TagValue(o->ownerQuest, tag.substr(0, eq), tag.substr(eq + 1));
        i = b + 1;
    }
    out = Trim(out);
    bool optional = false;
    if (out.rfind("(Optional)", 0) == 0) {
        optional = true;
        out = Trim(out.substr(10));
    }
    while (!out.empty() && (out.back() == '.' || out.back() == '!')) out.pop_back();
    if (optional && !out.empty()) {
        std::string t = g_ql.optional;
        ReplaceAll(t, "{objective}", out);
        out = t;
    }
    return out;
}

// Where a ref is on the map of `world`: itself outdoors, else the world marker of its location or a parent's.
bool OutdoorSpot(RE::TESObjectREFR* ref, RE::TESWorldSpace* world, RE::NiPoint3& out) {
    if (auto* cell = ref->GetParentCell(); cell && cell->IsExteriorCell() && ref->GetWorldspace() == world) {
        out = ref->GetPosition();
        return true;
    }
    for (auto* l = ref->GetCurrentLocation(); l; l = l->parentLoc) {
        auto m = l->worldLocMarker.get();
        auto* mc = m ? m->GetParentCell() : nullptr;
        if (mc && mc->IsExteriorCell() && m->GetWorldspace() == world) {
            out = m->GetPosition();
            return true;
        }
    }
    return false;
}

std::string TargetSentence(RE::BGSQuestObjective* o, RE::PlayerCharacter* player, const Place& p) {
    if (!o->targets || !o->numTargets) return {};
    RE::TESWorldSpace* world = p.interior ? nullptr : p.world;
    const auto pp = player->GetPosition();
    float bestD = std::numeric_limits<float>::max();
    RE::NiPoint3 best{};
    std::string bestWhere, anyWhere;
    bool here = false;
    for (std::uint32_t i = 0; i < o->numTargets; ++i) {
        auto* t = o->targets[i];
        if (!t) continue;
        auto ref = o->ownerQuest->GetAliasedRef(t->alias).get();
        if (!ref) continue;
        std::string where = NameOf(ref->GetCurrentLocation());
        if (anyWhere.empty()) anyWhere = where;
        if (p.interior && ref->GetParentCell() == p.cell) {
            here = true;
            continue;
        }
        RE::NiPoint3 spot;
        if (world && OutdoorSpot(ref.get(), world, spot)) {
            const float d = std::hypot(spot.x - pp.x, spot.y - pp.y);
            if (d < bestD) {
                bestD = d;
                best = spot;
                bestWhere = where;
            }
        }
    }
    if (here) return g_ql.targetHere;
    std::string s;
    if (bestD < std::numeric_limits<float>::max()) {
        if (bestD < 1500.0f) return g_ql.targetHere;  // ~20 m
        static constexpr const char* kDirs[] = {"north", "north-east", "east", "south-east",
                                                "south", "south-west", "west", "north-west"};
        const float deg = std::atan2(best.x - pp.x, best.y - pp.y) * 57.29578f;  // 0 = north (+Y), 90 = east (+X)
        const int dir = (static_cast<int>(std::floor((deg + 22.5f) / 45.0f)) % 8 + 8) % 8;
        const float metres = bestD / 70.0f;
        const std::string dist = metres < 1000.0f ? std::format("{} meters", std::max(10, static_cast<int>(metres / 10.0f + 0.5f) * 10))
                                                  : std::format("{:.1f} kilometers", metres / 1000.0f);
        const std::string hereName = !p.chain.empty() ? NameOf(p.chain[0]) : "";
        s = (bestWhere.empty() || IEq(bestWhere, hereName)) ? g_ql.targetNoWhere : g_ql.target;
        ReplaceAll(s, "{where}", bestWhere);
        ReplaceAll(s, "{direction}", kDirs[dir]);
        ReplaceAll(s, "{distance}", dist);
        return s;
    }
    if (!anyWhere.empty()) {
        s = g_ql.targetInside;
        ReplaceAll(s, "{where}", anyWhere);
    }
    return s;
}

Hint g_questHint;  // rebuilt on each press from the tracked quest

void AddQuestLog(std::vector<Candidate>& cands, const Place& p, RE::PlayerCharacter* player) {
    if (!g_settings.naviQuestHints) return;
    const Tracked tr = TrackedQuest(player);
    if (!tr.quest) {
        if (g_settings.naviHintDebug) spdlog::info("navi hints: no tracked quest with a shown objective");
        return;
    }
    g_questHint = Hint{};
    g_questHint.id = std::format("questlog.{}", *EdOf(tr.quest) ? EdOf(tr.quest) : std::format("{:08X}", tr.quest->GetFormID()));
    g_questHint.file = "the quest log";
    g_questHint.voice = g_ql.voice;
    const char* questName = *NameOf(tr.quest) ? NameOf(tr.quest) : EdOf(tr.quest);
    for (auto* o : tr.objectives) {
        const std::string objective = ObjectiveText(o);
        if (objective.empty()) continue;
        std::string line = g_ql.text;
        ReplaceAll(line, "{quest}", questName);
        ReplaceAll(line, "{objective}", objective);
        ReplaceAll(line, "{target}", TargetSentence(o, player, p));
        g_questHint.text.push_back(Trim(line));
    }
    if (g_questHint.text.empty()) return;
    bool inDungeon = false;
    for (size_t d = 0; d < std::min<size_t>(2, p.chain.size()); ++d) inDungeon |= p.chain[d]->HasKeywordString("LocTypeDungeon");
    int score = inDungeon ? 290 : 950;  // in a dungeon: after its own hints (>= 300), before the generic ones
    if (player->IsInCombat()) score = std::min(score, 350);
    for (auto& c : cands)  // the hint files' own hints for this quest: right after
        for (const auto& q : c.h->quests)
            if (q.form == tr.quest)  // stage hints first, then the whole-quest ones
                c.score = std::max(c.score, score - ((q.minStage >= 0 || q.maxStage >= 0) ? 1 : 2));
    cands.push_back({&g_questHint, score});
    std::stable_sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    if (g_settings.naviHintDebug)
        spdlog::info("navi hints: tracked quest \"{}\" {}: {} objectives shown{}", questName, RefOf(tr.quest),
                     g_questHint.text.size(), inDungeon ? " (in a dungeon: its hints first)" : "");
}

void Next(RE::PlayerCharacter* player) {
    EnsureLoaded();
    const Place p = Here(player);
    if (g_settings.naviHintDebug) spdlog::info("navi hints: here: {}", PlaceText(p));
    if (g_settings.naviHintDebug >= 2) {
        Show(ootdialogue::Widen(PlaceText(p).c_str()), "Think");
        return;
    }
    auto cands = Candidates(p, player);
    AddQuestLog(cands, p, player);
    // every line of every fitting hint, most specific hint first
    struct Item {
        Hint* h;
        size_t line;
        int score;
    };
    std::vector<Item> items;
    for (const auto& c : cands)
        for (size_t i = 0; i < c.h->text.size(); ++i) items.push_back({c.h, i, c.score});
    if (items.empty()) {
        Show(L"Hmm... I don't have anything to tell you right now.", RequestVoice("Think"));
        spdlog::info("navi hints: nothing fits here ({} hints loaded)", g_hints.size());
        return;
    }
    std::string key;
    for (const auto& c : cands) key += c.h->id + ";";
    if (key != g_lastKey) {
        g_lastKey = key;
        g_next = 0;
    }
    size_t pick = g_next % items.size();
    bool alerted = false;
    if (g_alert.pending) {  // the hint she called out about comes first
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].h->id == g_alert.hintId && items[i].line == 0) {
                pick = i;
                alerted = true;
                break;
            }
    }
    if (!alerted) ++g_next;
    g_alert.pending = false;
    const auto& it = items[pick];
    g_heard.insert(it.h->id);
    Show(Fill(ootdialogue::Widen(it.h->text[it.line].c_str()), player, p), RequestVoice(it.h->voice));
    spdlog::info("navi hints: \"{}\" line {}/{} (score {}, {} fitting hints, from {}) at \"{}\"", it.h->id, it.line + 1,
                 it.h->text.size(), it.score, cands.size(), it.h->file,
                 !p.chain.empty() ? NameOf(p.chain[0]) : NameOf(p.cell));
}

// Navi calls out when Link walks into a place that has an unread "alert" hint. Main thread, 4x a second.
void CheckAlert(RE::PlayerCharacter* player, bool blocked) {
    const auto* loc = player->GetCurrentLocation();
    const auto* cell = player->GetParentCell();
    const RE::FormID locId = loc ? loc->GetFormID() : 0, cellId = cell ? cell->GetFormID() : 0;
    const bool moved = !g_alert.placeKnown || locId != g_alert.loc || (cell && cell->IsInteriorCell() && cellId != g_alert.cell);
    const std::int64_t now = NowNs();
    if (g_alert.pending && (now - g_alert.sinceNs > 60'000'000'000LL || !g_engaged)) g_alert.pending = false;
    if (!moved) return;
    g_alert.placeKnown = true;
    g_alert.loc = locId;
    g_alert.cell = cellId;
    if (!g_settings.naviAlerts || !g_engaged || blocked) {
        g_alert.pending = false;
        return;
    }
    EnsureLoaded();
    const Place p = Here(player);
    const auto cands = Candidates(p, player);
    const Candidate* found = nullptr;
    for (const auto& c : cands)
        if (c.h->alert && !g_heard.contains(c.h->id)) {
            found = &c;
            break;
        }
    if (!found) {
        g_alert.pending = false;
        return;
    }
    const auto cooldown = static_cast<std::int64_t>(g_settings.naviAlertCooldown * 1e9);
    if (g_alert.lastNs && now - g_alert.lastNs < cooldown) return;
    g_alert.pending = true;
    g_alert.hintId = found->h->id;
    g_alert.sinceNs = g_alert.lastNs = now;
    Voice("Attention");
    spdlog::info("navi hints: Navi wants to talk (\"{}\" at \"{}\")", found->h->id,
                 !p.chain.empty() ? NameOf(p.chain[0]) : NameOf(p.cell));
}

// From InputSink, every input event. Counts the hint button / key; never swallows the event.
bool OnInput(RE::InputEvent* e) {
    if (!g_settings.naviHints || e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) return false;
    const auto* b = e->AsButtonEvent();
    if (!b || !b->IsDown()) return false;
    const auto code = b->GetIDCode();
    if (e->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
        if (g_settings.naviHintButton && code == g_settings.naviHintButton &&
            (!g_settings.naviHintNeedsFollow || (g_engaged && g_ootHasPad))) {
            ++g_presses;
        }
    } else if (e->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
        if (g_settings.naviHintKey && code == g_settings.naviHintKey) ++g_presses;
    }
    return false;
}

bool Talking() { return g_open; }
float Alerting() { return g_alert.pending ? 1.0f : 0.0f; }

// Main thread, every frame, after the other windows' ticks (they block it).
void Tick(RE::PlayerCharacter* player, bool loaded, bool inEvent) {
    const bool blocked = !loaded || !player || inEvent || SkyrimMenuWantsPad() ||
                         g_dialogueWanted.load(std::memory_order_relaxed) ||
                         g_overlayWanted.load(std::memory_order_relaxed) ||
                         g_ocarinaWanted.load(std::memory_order_relaxed) || itemget::WantsPad();
    if (g_open && blocked) Close("another window or a menu");
    if (g_open && g_doneSerial.load() == g_serial) Close("read");
    const int presses = g_presses.exchange(0);
    if (presses > 0 && g_settings.naviHints) {
        if (blocked) {
            static int logged = 0;
            if (logged++ < 5) spdlog::info("navi hints: button pressed but not now (menu, window, event or loading)");
        } else if (g_open && g_lastPageSerial.load() != g_serial) {
            ++g_skips;  // still typing: the page at once (or the next page)
        } else if (g_open) {
            Close("closed with the hint button");  // 2026-11-28: "i cannot close navi's dialogue window manually"
        } else {
            Next(player);
        }
    }
    if (g_quarterTick && loaded && player && g_settings.naviHints) CheckAlert(player, blocked);
    CommentsTick(player, loaded, blocked);
    outfitlook::Tick(player, loaded, blocked || g_open);  // NPCs' remarks on Link's look (outfit_look.inl)
    const float alert = g_alert.pending && !g_open && !blocked ? 1.0f : 0.0f;
    {
        std::lock_guard lock(g_mutex);
        g_snap.alert = alert;
    }
    g_naviWanted = g_open || alert > 0.0f || CommentShowing() || outfitlook::RemarkShowing();
}

// ---- render thread ----
// The remake's HUD Navi icon (user, 2026-11-29: "change the navi UI icon to an actual icon of navi instead of just the
// letters typed out"): textures\oot\hud\navi_icon.dds from tools/make_navi_icon.py, six 128x128 cells - shadow, body
// shadow, body, soft glow, rays, ring. Without it the old "Navi" name tags are drawn.
Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> g_iconTex;
bool g_iconTried = false;

bool IconLoaded(ID3D11Device* device) {
    if (!g_iconTried) {
        g_iconTried = true;
        if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\hud\\navi_icon.dds", nullptr, &g_iconTex))) {
            g_iconTex.Reset();
            spdlog::warn("navi hints: textures\\oot\\hud\\navi_icon.dds not loaded (tools/make_navi_icon.py); text tags instead");
        }
    }
    return g_iconTex != nullptr;
}

// Her icon centred at (cx, cy), `size` pixels across: glow tinted `glow` (added light), rays turning when `rays`.
void DrawIcon(DirectX::SpriteBatch& b, float cx, float cy, float size, float alpha, const RE::NiColor& glow, float t,
              bool rays) {
    auto piece = [&](int i, float scale, float rot, DirectX::XMVECTORF32 col, float dx = 0.0f, float dy = 0.0f) {
        const RECT src{i * 128, 0, i * 128 + 128, 128};
        b.Draw(g_iconTex.Get(), DirectX::XMFLOAT2{cx + dx, cy + dy}, &src, col, rot, DirectX::XMFLOAT2{64.0f, 64.0f},
               size / 128.0f * scale);
    };
    auto additive = [&](float k) {  // premultiplied colour with alpha 0 = added light
        return DirectX::XMVECTORF32{{{glow.red * k * alpha, glow.green * k * alpha, glow.blue * k * alpha, 0.0f}}};
    };
    const DirectX::XMVECTORF32 white{{{alpha, alpha, alpha, alpha}}};
    const float breathe = 0.5f + 0.5f * std::sin(t * 3.0f);
    // (checked offline against the atlas: a glow over the body washes her wings out, so it all stays behind her)
    piece(3, 1.55f + 0.1f * breathe, 0.0f, additive(0.45f + 0.25f * breathe));  // glow
    if (rays) piece(4, 1.3f, t * 0.9f, additive(0.55f));                         // rays turning
    piece(0, 1.0f, 0.0f, DirectX::XMVECTORF32{{{0.0f, 0.0f, 0.0f, 0.35f * alpha}}}, size * 0.03f, size * 0.04f);  // shadow
    piece(1, 1.0f, 0.0f, white);                                                  // body shadow (outline)
    piece(2, 1.0f, 0.0f, white);                                                  // body
}

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    if (!ootdialogue::EnsureLoaded(device)) return;
    const bool icon = IconLoaded(device);
    Snap s;
    {
        std::lock_guard lock(g_mutex);
        s = g_snap;
    }
    using namespace ootdialogue;
    const float t = std::chrono::duration<float>(Clock::now() - g_start).count();
    const auto& tf = *r.text;
    const auto& nf = *r.name;
    const DirectX::XMFLOAT4 kNaviBlue{0.72f, 0.9f, 1.0f, 1.0f};
    if (!s.open) outfitlook::DrawRemark(b, device, W, H);  // an NPC's remark on Link's look, over the NPC
    if (!s.open) DrawComment(b, device, W, H, s);  // her little comment balloon, over Navi

    // "Navi wants to talk": her icon bottom right, glowing her talk colour, rays turning, with a right arrow (the D-pad)
    if (!s.open && s.alert > 0.0f && icon) {
        const float size = 0.10f * H;
        const float cx = W * 0.955f - size * 0.9f, cy = H * 0.80f + std::sin(t * 2.5f) * size * 0.05f;
        DrawIcon(b, cx, cy, size, 1.0f, g_settings.naviColorTalk, t, true);
        const float pulse = 0.6f + 0.4f * (0.5f + 0.5f * std::sin(t * 5.0f));
        const float ah = size * 0.42f;
        b.Draw(r.atlas.Get(), DirectX::XMFLOAT2{cx + size * 0.85f, H * 0.80f}, &kArrow,
               DirectX::XMVECTORF32{{{pulse, pulse, pulse, pulse}}}, -1.5707963f, DirectX::XMFLOAT2{64, 64}, ah / 128.0f);
        return;
    }
    if (!s.open && s.alert > 0.0f) {
        const float pulse = 0.6f + 0.4f * (0.5f + 0.5f * std::sin(t * 5.0f));
        const float nh = 0.06f * H, ns = 0.026f * H / kNamePx;
        const std::wstring label = L"Navi";
        const float textW = Measure(nf, label) * ns;
        const float nw = std::max(nh * 220.0f / 80.0f, textW + nh * 1.6f);
        const Rect tag{W * 0.965f - nw, H * 0.78f, nw, nh};
        Sprite(b, kNameTag, tag, pulse);
        const auto& c = g_settings.naviColorTalk;
        Text(b, nf, label, tag.x + nh * 0.4f, tag.y + (nh - nf.GetLineSpacing() * ns) * 0.5f, ns,
             {c.red, c.green, c.blue, 1.0f}, pulse);
        const float ah = nh * 0.7f;
        b.Draw(r.atlas.Get(), DirectX::XMFLOAT2{tag.x + nw - nh * 0.5f, tag.y + nh * 0.5f}, &kArrow,
               DirectX::XMVECTORF32{{{pulse, pulse, pulse, pulse}}}, -1.5707963f, DirectX::XMFLOAT2{64, 64}, ah / 128.0f);
        return;
    }
    if (!s.open || s.text.empty()) return;

    // the hint's own timeline: pages typed then read; a press (g_skips) finishes a page's typing, or turns the page
    static std::uint64_t serial = 0;
    static float offset = 0.0f;
    static int skipsSeen = 0;
    if (s.serial != serial) {
        serial = s.serial;
        offset = 0.0f;
        skipsSeen = g_skips.load();
    }
    const float winH = 0.25f * H, winW = winH * 1467.0f / 400.0f;
    const Rect win{(W - winW) * 0.5f, H * 0.965f - winH, winW, winH};
    const float scale = 0.029f * H / kTextPx;
    const float tw = win.w * 0.76f;
    const auto lines = Wrap(tf, s.text, tw / scale);
    constexpr int kPerPage = 3;
    const int pages = std::max(1, static_cast<int>((lines.size() + kPerPage - 1) / kPerPage));
    const float cps = std::max(5.0f, g_settings.naviTextSpeed);
    std::vector<float> typed(pages), dur(pages);
    for (int pg = 0; pg < pages; ++pg) {
        size_t chars = 0;
        for (int k = pg * kPerPage; k < std::min<int>(static_cast<int>(lines.size()), (pg + 1) * kPerPage); ++k)
            chars += lines[k].size();
        typed[pg] = chars / cps;
        dur[pg] = typed[pg] + std::max(g_settings.naviReadSeconds, chars * 0.06f);
    }
    auto locate = [&](float local, int& page, float& in) {
        page = 0;
        in = local;
        while (page < pages - 1 && in >= dur[page]) in -= dur[page++];
    };
    float local = static_cast<float>(NowNs() - s.startNs) / 1e9f + offset;
    for (const int skips = g_skips.load(); skipsSeen < skips; ++skipsSeen) {
        int pg;
        float in;
        locate(local, pg, in);
        const float add = in < typed[pg] ? typed[pg] - in : dur[pg] - in;
        offset += add;
        local += add;
    }
    float total = 0.0f;
    for (float d : dur) total += d;
    int page;
    float in;
    locate(local, page, in);
    if (page == pages - 1 && in >= typed[page]) g_lastPageSerial = serial;
    const float fadeIn = std::clamp(local / 0.15f, 0.0f, 1.0f);
    const float fadeOut = std::clamp(1.0f - (local - total) / 0.3f, 0.0f, 1.0f);
    if (fadeOut <= 0.0f) {
        g_doneSerial = serial;
        return;
    }
    const float fade = fadeIn * fadeOut;
    const float rise = (1.0f - fadeIn) * 0.02f * H;
    Sprite(b, kWindow, {win.x, win.y + rise, win.w, win.h}, fade);
    if (icon) {  // her icon on the window's top-left corner, where a speaker's name tag goes
        const float size = 0.11f * H;
        DrawIcon(b, win.x + win.w * 0.085f + size * 0.5f, win.y + rise + size * 0.05f, size, fade, g_settings.naviColorIdle,
                 t, false);
    } else {  // her name tag
        const float nh = 0.072f * H, ns = 0.030f * H / kNamePx;
        const std::wstring name = L"Navi";
        const float textW = Measure(nf, name) * ns;
        const float nw = std::max(nh * 220.0f / 80.0f, textW + nh * 1.2f);
        const Rect tag{win.x + win.w * 0.08f, win.y + rise - nh * 0.55f, nw, nh};
        Sprite(b, kNameTag, tag, fade);
        Text(b, nf, name, tag.x + (nw - textW) * 0.5f, tag.y + (nh - nf.GetLineSpacing() * ns) * 0.5f, ns, kNaviBlue, fade);
    }
    const float lineH = tf.GetLineSpacing() * scale * 1.22f;
    size_t shown = static_cast<size_t>(std::max(0.0f, std::min(in, typed[page])) * cps + 0.5f);
    if (in >= typed[page]) shown = static_cast<size_t>(-1);
    const int first = page * kPerPage, last = std::min<int>(static_cast<int>(lines.size()), first + kPerPage);
    const float ty = win.y + rise + win.h * 0.5f - lineH * (last - first) * 0.5f + (lineH - tf.GetLineSpacing() * scale) * 0.5f;
    for (int k = first; k < last; ++k) {
        std::wstring part = lines[k];
        if (shown < part.size()) part.resize(shown);
        shown -= std::min(shown, lines[k].size());
        Text(b, tf, part, win.x + (win.w - tw) * 0.5f, ty + (k - first) * lineH, scale, {1, 1, 1, 1}, fade);
    }
    if (in >= typed[page] && page < pages - 1) {  // more to read
        const float ah = 0.05f * H;
        const float bob = std::abs(std::sin(t * 4.0f)) * 0.008f * H;
        Sprite(b, kArrow, {win.x + win.w * 0.5f - ah * 0.5f, win.y + win.h * 0.80f + bob, ah, ah}, fade);
    }
}

void DrawCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    static bool failed = false;
    if (failed) return;
    try {
        Draw(b, device, W, H);
    } catch (...) {
        failed = true;
        spdlog::error("navi hints: drawing threw; Navi's window off for this session");
    }
}

}  // namespace navihints
