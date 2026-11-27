// ---- The Thu'um page of the item menu: Skyrim shouts and powers on RT ---------------------------------------------
// User, 2026-11-27: "could we expand the in game menu we made to add stuff like shouts and powers to that menu, of
// course that would also mean i would want to have them bound to the tool slot. i feel it also strikes a good game
// balance like this". Included by plugin.cpp after dialogue_ui.inl (its font) inside the anonymous namespace.
//
// LB / RB in the item menu flips to this page: every shout the player knows with at least one unlocked word (pips
// show the words unlocked) and every greater / lesser power (race, standing stone, quest rewards). A puts it on RT:
// it is equipped in Skyrim's voice slot and OoT's RT is emptied (OoT has no such item; as with the Business Scrub
// seed). RT then drives Skyrim's own voice action - pressed = ActionVoice, let go = ActionVoiceRelease - so holding RT
// longer shouts more words, and the shout cooldown, the words unlocked and the once-a-day greater powers all stay
// Skyrim's. Choosing an OoT item on the items page (or OoT changing its RT) takes the Thu'um off RT.
// Words: a word is unlocked when its form flag 0x10000 is set (Papyrus IsWordUnlocked reads byte +0x12 & 1; SkyrimSE
// 1.7.104, read from the exe 2026-11-27).

namespace thuum {

struct Entry {
    RE::FormID id = 0;
    bool shout = false;
    std::string name;
    int words = 0;  // shouts: words unlocked (1-3)
};
std::mutex g_mutex;
std::vector<Entry> g_entries;  // copy for the render thread (under g_mutex)
std::atomic<int> g_cursor{0};
std::atomic<RE::FormID> g_onRt{0};
std::atomic<bool> g_onRtShout{false};
constexpr RE::FormID kActionVoice = 0x13008, kActionVoiceRelease = 0x13457;  // Skyrim.esm AACT
constexpr RE::FormID kVoiceSlot = 0x25BEE;                                  // Skyrim.esm EQUP Voice

bool OnRt() { return g_onRt.load() != 0; }
bool RtIsShout() { return g_onRtShout.load(); }

void ClearRt(const char* why) {
    if (g_onRt.exchange(0)) spdlog::info("thu'um: off RT ({})", why);
}

bool WordUnlocked(const RE::TESWordOfPower* w) { return w && (w->formFlags & 0x10000u) != 0; }

std::vector<Entry> Collect(RE::PlayerCharacter* p) {
    std::vector<Entry> out;
    std::set<RE::FormID> seen;
    auto addSpell = [&](RE::SpellItem* s) {
        if (!s || !seen.insert(s->GetFormID()).second) return;
        const auto t = s->GetSpellType();
        if (t != RE::MagicSystem::SpellType::kPower && t != RE::MagicSystem::SpellType::kLesserPower) return;
        const char* n = s->GetName();
        if (!n || !*n) return;
        out.push_back({s->GetFormID(), false, n, 0});
    };
    auto addShout = [&](RE::TESShout* sh) {
        if (!sh || !seen.insert(sh->GetFormID()).second) return;
        int words = 0;
        for (const auto& v : sh->variations) {
            if (v.word && WordUnlocked(v.word)) ++words;
        }
        const char* n = sh->GetName();
        if (words == 0 || !n || !*n) return;
        out.push_back({sh->GetFormID(), true, n, words});
    };
    auto addList = [&](RE::TESSpellList::SpellData* sl) {
        if (!sl) return;
        for (std::uint32_t i = 0; i < sl->numSpells && sl->spells; ++i) addSpell(sl->spells[i]);
        for (std::uint32_t i = 0; i < sl->numShouts && sl->shouts; ++i) addShout(sl->shouts[i]);
    };
    if (auto* base = p->GetActorBase()) addList(base->actorEffects);
    if (auto* race = p->GetRace()) addList(race->actorEffects);
    for (auto* s : p->GetActorRuntimeData().addedSpells) addSpell(s);
    std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.shout != b.shout ? a.shout : a.name < b.name;  // shouts first, then powers, by name
    });
    if (out.size() > 30) out.resize(30);
    return out;
}

// The page came up (main thread): fresh list, the cursor on what is on RT.
void Refresh(RE::PlayerCharacter* p) {
    auto list = p ? Collect(p) : std::vector<Entry>{};
    int c = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].id == g_onRt.load()) c = static_cast<int>(i);
    }
    std::size_t shouts = 0;
    for (auto& e : list) shouts += e.shout ? 1 : 0;
    spdlog::info("thu'um: page shown, {} shouts and {} powers", shouts, list.size() - shouts);
    std::lock_guard lock(g_mutex);
    g_entries = std::move(list);
    g_cursor = c;
}

bool Equip(RE::PlayerCharacter* p, RE::FormID id) {
    auto* em = RE::ActorEquipManager::GetSingleton();
    auto* form = RE::TESForm::LookupByID(id);
    if (!em || !form || !p) return false;
    if (auto* sh = form->As<RE::TESShout>()) {
        em->EquipShout(p, sh);
    } else if (auto* sp = form->As<RE::SpellItem>()) {
        em->EquipSpell(p, sp, RE::TESForm::LookupByID<RE::BGSEquipSlot>(kVoiceSlot));
    } else {
        return false;
    }
    return true;
}

// Main thread, while the page is up: cursor moves and A.
void Tick(RE::PlayerCharacter* p, int dx, int dy, bool select) {
    std::vector<Entry> list;
    {
        std::lock_guard lock(g_mutex);
        list = g_entries;
    }
    const int n = static_cast<int>(list.size());
    if (n == 0) return;
    constexpr int cols = 6;
    const int rows = (n + cols - 1) / cols;
    if (dx || dy) {
        int c = g_cursor.load(), x = c % cols, y = c / cols;
        x = ((x + dx) % cols + cols) % cols;
        y = ((y + dy) % rows + rows) % rows;
        g_cursor = std::min(y * cols + x, n - 1);
    }
    if (!select) return;
    const auto& e = list[std::clamp(g_cursor.load(), 0, n - 1)];
    if (!Equip(p, e.id)) {
        spdlog::info("thu'um: {} could not be equipped", e.name);
        return;
    }
    g_onRt = e.id;
    g_onRtShout = e.shout;
    itemmenu::g_rtScrubSeed = false;
    itemmenu::g_rtOcarina = false;
    itemmenu::g_rtPotion = 0;
    itemmenu::RequestEmptyRt(e.name.c_str());
    spdlog::info("thu'um: {} ({}{}) -> RT", e.name, e.shout ? "shout, words " : "power", e.shout ? std::to_string(e.words) : "");
    itemmenu::Close("Thu'um chosen");
}

// From item_tools.inl while following, the Thu'um on RT: RT down / up.
void RtDown(RE::PlayerCharacter* p) {
    const RE::FormID id = g_onRt.load();
    if (!p || !id) return;
    if (auto* sel = p->GetActorRuntimeData().selectedPower; !sel || sel->GetFormID() != id) {
        Equip(p, id);  // something else took the voice slot (Skyrim's favourites, a script): ours back
    }
    const float recovery = p->GetVoiceRecoveryTime();
    const bool ok = PerformAction(p, kActionVoice);
    auto* form = RE::TESForm::LookupByID(id);
    spdlog::info("thu'um: RT down -> {} {} (voice recovery {:.1f} s)", form ? form->GetName() : "?",
                 ok ? "started" : "refused", recovery);
}

void RtUp(RE::PlayerCharacter* p) {
    if (!p || !g_onRt.load()) return;
    const bool ok = PerformAction(p, kActionVoiceRelease);
    spdlog::info("thu'um: RT up -> release {}", ok ? "sent" : "refused");
}

// For the HUD: the RT icon dims while the Thu'um recovers.
bool Recovering(RE::PlayerCharacter* p) { return p && p->GetVoiceRecoveryTime() > 0.0f; }

// Render thread: the page, in the items page's frame.
void Draw(DirectX::SpriteBatch& batch, ID3D11Device* device, float W, float H) {
    using namespace itemmenu;
    std::vector<Entry> list;
    {
        std::lock_guard lock(g_mutex);
        list = g_entries;
    }
    ootdialogue::EnsureLoaded(device);
    constexpr int cols = 6;
    const int n = static_cast<int>(list.size());
    const int rows = std::max(1, (n + cols - 1) / cols);
    const float cell = H * kCell, gap = cell * kGap;  // the items page's compact proportions (item_menu.inl)
    const float gridW = cols * cell + (cols - 1) * gap, gridH = rows * cell + (rows - 1) * gap;
    const float k = H / 1440.0f * kTextScale;
    const float padX = cell * kPadX, top = cell * kTop, bottom = cell * kBottom;
    const float panelW = gridW + 2 * padX, panelH = gridH + top + bottom;
    const float px = (W - panelW) * 0.5f, py = (H - panelH) * 0.45f;
    Put(batch, g_spr.icons.Get(), Rect("ui white"), px - 3, py - 3, panelW + 6, panelH + 6, Tint(0.27f, 0.43f, 0.55f, 0.9f));
    Put(batch, g_spr.icons.Get(), Rect("ui white"), px, py, panelW, panelH, Tint(0.03f, 0.045f, 0.06f, 0.88f));
    Text(batch, "label #title_thuum", px + padX, py + top * 0.14f, k * 1.2f, DirectX::Colors::White);
    const float gx = px + padX, gy = py + top;
    const int cur = std::clamp(g_cursor.load(), 0, std::max(0, n - 1));
    for (int i = 0; i < n; ++i) {
        const auto& e = list[i];
        const float x = gx + (i % cols) * (cell + gap), y = gy + (i / cols) * (cell + gap);
        const bool onRt = e.id == g_onRt.load();
        Put(batch, g_spr.icons.Get(), Rect(onRt ? "ui equipped" : "ui slot"), x, y, cell, cell, DirectX::Colors::White);
        Put(batch, g_spr.icons.Get(), Rect(e.shout ? "icon #shout" : "icon #power"), x + cell * 0.06f, y + cell * 0.06f,
            cell * 0.88f, cell * 0.88f, DirectX::Colors::White);
        if (e.shout) {  // three pips: the words unlocked
            for (int w = 0; w < 3; ++w) {
                const float d = cell * 0.13f, wx = x + cell * 0.5f + (w - 1) * d * 1.3f - d * 0.5f, wy = y + cell * 0.82f;
                Put(batch, g_spr.icons.Get(), Rect("ui white"), wx, wy, d, d,
                    w < e.words ? Tint(1.0f, 0.82f, 0.35f, 1.0f) : Tint(0.25f, 0.25f, 0.3f, 0.9f));
            }
        }
        if (onRt) Text(batch, "label #rt", x + cell * 0.02f, y - cell * 0.02f, k * 0.9f, Tint(1.0f, 0.85f, 0.35f, 1.0f));
        if (i == cur) Put(batch, g_spr.icons.Get(), Rect("ui cursor"), x - cell * 0.06f, y - cell * 0.06f, cell * 1.12f,
                          cell * 1.12f, DirectX::Colors::White);
    }
    const float ty = gy + gridH + bottom * 0.12f;
    if (n == 0) {
        Text(batch, "label #thuum_none", gx, gy + cell * 0.3f, k, Tint(0.8f, 0.8f, 0.8f, 1.0f));
    } else if (ootdialogue::r.text) {
        const auto& f = *ootdialogue::r.text;
        const float sc = (0.03f * H * kTextScale) / ootdialogue::kTextPx;
        ootdialogue::Text(batch, f, ootdialogue::Widen(list[cur].name.c_str()), gx, ty, sc, {1, 1, 1, 1}, 1.0f);
    }
    Text(batch, "label #hint_thuum", gx, ty + bottom * 0.45f, k * 0.95f, Tint(0.75f, 0.8f, 0.9f, 0.9f));
}

}  // namespace thuum
