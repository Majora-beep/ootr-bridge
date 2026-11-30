// OoT-style dialogue window over Skyrim's dialogue menu. User, 2026-11-26: "would it be possible to swap skyrims ui to be
// something similar to oot, stuff like dialogue windows". Included by plugin.cpp inside its anonymous namespace, after
// hearts_hud.inl (draws through its Present hook: g_drawDialogue / g_dialogueWanted).
//
// How: Skyrim's Dialogue Menu stays open and keeps all its input (keys, pad, mouse), but its movie clip
// (_root.DialogueMenu_mc) is made transparent and the HUD's subtitle is hidden. What it shows is read every frame on
// the main thread and drawn in the remake's style on the render thread:
//   - the NPC's line: Skyrim's SubtitleManager entry for the dialogue speaker, typed out letter by letter in the
//     remake's talk window, 3 lines a page (long lines turn their pages on their own), the name tag above it;
//   - the topics: the menu's own list (TopicList.entryList[i].text, TopicList.selectedIndex) as the remake's choice
//     buttons on the right, the selected one gold; whatever Skyrim selects (keys, pad, mouse) is what lights up.
// If the menu's list can't be read (another dialogue mod, a different SWF), Skyrim's menu is left visible and only the
// window with the NPC's line is drawn; the menu's members are logged once for a look.
//
// Art: textures\oot\ui\dialogue.dds (tools/make_dialogue_ui.py, the remake's message window pieces) and the remake's
// fonts converted to DirectXTK sprite fonts: dialogue_text.spritefont (Clarimo UD PE DemiBold), dialogue_name.spritefont
// (Cetra Display Pro Medium).

namespace ootdialogue {

// what the main thread saw, for the render thread
struct Snapshot {
    bool open = false;
    bool takeover = false;  // Skyrim's menu is hidden: draw the choices too
    std::wstring speaker;
    std::wstring line;
    std::uint64_t lineSerial = 0;
    std::int64_t lineStartNs = 0;
    std::vector<std::wstring> topics;
    int selected = -1;
    bool topicsVisible = false;
    std::int64_t openNs = 0;
};
std::mutex g_mutex;
Snapshot g_snap;
bool g_systemLine = false;  // the window shows a line of ours (item get), not Skyrim's dialogue

// A line of ours in the talk window (2026-11-29, the item get: "the camera doesnt pan infront of him with text say
// 'you found x' like it should"), when no Skyrim dialogue has the window.
void ShowSystemLine(const std::wstring& text) {
    std::lock_guard lock(g_mutex);
    if (g_snap.open && !g_systemLine) return;  // a conversation has it
    g_snap = {};
    g_snap.open = true;
    g_snap.line = text;
    g_snap.lineSerial = 0x5157E000u + static_cast<std::uint64_t>(NowNs() & 0xFFF);
    g_snap.lineStartNs = NowNs();
    g_snap.openNs = NowNs();
    g_systemLine = true;
}
void HideSystemLine() {
    std::lock_guard lock(g_mutex);
    if (!g_systemLine) return;
    g_snap = {};
    g_systemLine = false;
}

std::wstring Widen(const char* s) {
    if (!s || !*s) return {};
    const int len = static_cast<int>(std::strlen(s));
    int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, len, nullptr, 0);
    UINT cp = CP_UTF8;
    if (n <= 0) {  // not UTF-8: Skyrim's English strings are Windows-1252
        cp = 1252;
        n = ::MultiByteToWideChar(cp, 0, s, len, nullptr, 0);
    }
    std::wstring out(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) ::MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, s, len, out.data(), n);
    // the fonts have no ellipsis: three dots
    for (size_t p; (p = out.find(L'\x2026')) != std::wstring::npos;) out.replace(p, 1, L"...");
    return out;
}

constexpr const char* kMenuClip = "_root.DialogueMenu_mc";
constexpr const char* kTopicList = "_root.DialogueMenu_mc.TopicList";
constexpr const char* kTopicHolder = "_root.DialogueMenu_mc.TopicListHolder";
constexpr const char* kHudSubtitles[] = {"_root.HUDMovieBaseInstance.SubtitleTextHolder",
                                         "_root.HUDMovieBaseInstance.SubtitleText"};

void LogMembers(RE::GFxMovieView* movie, const char* path) {
    RE::GFxValue v;
    if (!movie->GetVariable(&v, path) || !(v.IsObject() || v.IsDisplayObject())) {
        spdlog::info("dialogue: {} is not there", path);
        return;
    }
    std::string names;
    v.VisitMembers([&](const char* name, const RE::GFxValue&) {
        if (names.size() < 1500) {
            names += name;
            names += ' ';
        }
    });
    spdlog::info("dialogue: members of {}: {}", path, names);
}

const char* HudSubtitlePath(RE::GFxMovieView* hud) {
    for (const char* p : kHudSubtitles) {
        if (hud->IsAvailable(p)) return p;
    }
    return nullptr;
}

void SetHudSubtitleHidden(bool hide) {
    static bool hidden = false;
    if (hide == hidden) {
        if (!hide) return;  // keep re-hiding while up: Skyrim shows it again with each line
    }
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    if (!movie) return;
    static bool logged = false;
    const char* path = HudSubtitlePath(movie);
    if (!logged) {
        logged = true;
        spdlog::info("dialogue: HUD subtitle {}", path ? path : "NOT found (it may show under the window)");
    }
    if (!path) return;
    movie->SetVariable((std::string(path) + "._visible").c_str(), RE::GFxValue(!hide));
    hidden = hide;
}

// Text with nothing but spaces in it counts as no text (2026-11-26: with subtitles off the HUD's box holds " ").
std::string Trimmed(const char* t) {
    if (!t) return {};
    std::string_view v(t);
    const auto a = v.find_first_not_of(" \t\r\n");
    if (a == std::string_view::npos) return {};
    const auto b = v.find_last_not_of(" \t\r\n");
    return std::string(v.substr(a, b - a + 1));
}

// The text Skyrim last put in the HUD's subtitle box (a text field inside SubtitleTextHolder).
std::string HudSubtitleText() {
    auto* ui = RE::UI::GetSingleton();
    auto menu = ui ? ui->GetMenu(RE::HUDMenu::MENU_NAME) : nullptr;
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    if (!movie) return {};
    static const char* known = nullptr;
    static constexpr const char* kPaths[] = {"_root.HUDMovieBaseInstance.SubtitleTextHolder.textField.text",
                                             "_root.HUDMovieBaseInstance.SubtitleTextHolder.SubtitleText.text",
                                             "_root.HUDMovieBaseInstance.SubtitleText.text"};
    RE::GFxValue v;
    if (known) {
        if (movie->GetVariable(&v, known) && v.IsString()) return Trimmed(v.GetString());
        return {};
    }
    for (const char* p : kPaths) {
        if (movie->GetVariable(&v, p) && v.IsString()) {
            known = p;
            spdlog::info("dialogue: HUD subtitle text at {}", p);
            return Trimmed(v.GetString());
        }
    }
    // not at a known name: the first child of the holder with a string "text"
    RE::GFxValue holder;
    if (!movie->GetVariable(&holder, kHudSubtitles[0]) || !holder.IsDisplayObject()) return {};
    std::string found, name;
    holder.VisitMembers([&](const char* n, const RE::GFxValue& child) {
        if (!found.empty() || !child.IsDisplayObject()) return;
        RE::GFxValue t;
        if (const_cast<RE::GFxValue&>(child).GetMember("text", &t) && t.IsString() && t.GetString() && *t.GetString()) {
            found = t.GetString();
            name = n;
        }
    });
    if (!found.empty()) {
        static std::string path;
        path = std::string(kHudSubtitles[0]) + "." + name + ".text";
        known = path.c_str();
        spdlog::info("dialogue: HUD subtitle text at {}", path);
    }
    return Trimmed(found.c_str());
}

// The full text of the topic the NPC is saying (all its responses), read from the game data once per topic: there
// with subtitles off (2026-11-26 test: subtitles off, the HUD box held " " and the subtitle list nothing).
const void* g_closedDialogue = nullptr;  // MenuTopicManager's last selected dialogue / response when the menu closed
const void* g_closedResponse = nullptr;
std::string TopicInfoText(RE::TESTopicInfo* info, RE::TESObjectREFR* speaker) {
    static RE::TESTopicInfo* cachedInfo = nullptr;
    static std::string cachedText;
    if (!info || !speaker || !info->parentTopic) return {};
    if (info == cachedInfo) return cachedText;
    cachedInfo = info;
    cachedText.clear();
    // Skyrim's own builder (DialogueItem::Ctor) loads the responses' text; the item is left to the game heap (small).
    auto* item = new RE::DialogueItem(info->parentTopic->ownerQuest, info->parentTopic, info, speaker);
    int n = 0;
    for (auto* resp : item->responses) {
        if (!resp) continue;
        const std::string t = Trimmed(resp->text.c_str());
        if (t.empty()) continue;
        if (!cachedText.empty()) cachedText += ' ';
        cachedText += t;
        ++n;
    }
    spdlog::info("dialogue: topic info {:08X}: {} response(s), {} letters", info->GetFormID(), n, cachedText.size());
    return cachedText;
}

// Main thread, every frame.
void Tick() {
    auto* ui = RE::UI::GetSingleton();
    const bool want = g_settings.ootDialogue && ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
    static bool wasOpen = false;
    static std::uint64_t serial = 0;
    static std::string lastLine;
    static bool diagnosed = false;
    if (!want) {
        if (wasOpen) {
            wasOpen = false;
            SetHudSubtitleHidden(false);
            if (auto* tm = RE::MenuTopicManager::GetSingleton()) {
                g_closedDialogue = tm->lastSelectedDialogue;
                g_closedResponse = tm->lastSelectedDialogue ? tm->lastSelectedDialogue->currentResponse : nullptr;
            }
            std::lock_guard lock(g_mutex);
            g_snap = {};
        }
        // a line of ours (the item get's "You found X!") keeps the window drawn (2026-11-30: "when finding a new item the
        // text prompt in oot style still doesnt show up" - ShowSystemLine set the line, and this tick turned the
        // window's draw flag off on every frame without a Skyrim conversation)
        {
            std::lock_guard lock(g_mutex);
            g_dialogueWanted = g_systemLine && g_snap.open;
        }
        return;
    }
    auto menu = ui->GetMenu(RE::DialogueMenu::MENU_NAME);
    auto* movie = menu ? menu->uiMovie.get() : nullptr;
    Snapshot s;
    s.open = true;
    if (!wasOpen) {
        wasOpen = true;
        lastLine.clear();
        s.openNs = NowNs();
        spdlog::info("dialogue: menu opened");
    }

    // speaker and line
    auto* topics = RE::MenuTopicManager::GetSingleton();
    RE::ObjectRefHandle speakerHandle = topics ? topics->speaker : RE::ObjectRefHandle{};
    if (topics && !speakerHandle) speakerHandle = topics->lastSpeaker;
    if (auto ref = speakerHandle.get()) s.speaker = Widen(ref->GetDisplayFullName());
    // The NPC's line, from the first source that has it (2026-11-26 test: the subtitle manager gave nothing, so the
    // others were added; the log names the one used):
    //   1. Skyrim's subtitle list, the entry for the dialogue speaker
    //   2. the text in the HUD's subtitle box (hidden by us, still filled by Skyrim)
    //   3. the dialogue system's current response (MenuTopicManager: there with subtitles off too)
    //   4. any entry in the subtitle list
    std::string line;
    const char* source = "";
    std::string anySub;
    int subCount = 0;
    if (auto* subs = RE::SubtitleManager::GetSingleton()) {
        RE::BSSpinLockGuard guard(subs->lock);
        for (auto& info : subs->subtitles) {
            ++subCount;
            const std::string text = Trimmed(info.subtitle.c_str());
            if (text.empty()) continue;
            if (anySub.empty()) anySub = text;
            if (speakerHandle && info.speaker == speakerHandle) {
                line = text;
                source = "subtitle list";
                break;
            }
        }
    }
    if (line.empty() && topics) {
        auto ref = speakerHandle.get();
        line = TopicInfoText(topics->currentTopicInfo ? topics->currentTopicInfo : nullptr, ref.get());
        if (!line.empty()) source = "topic info";
    }
    if (line.empty()) {
        line = HudSubtitleText();
        if (!line.empty()) source = "HUD subtitle";
    }
    // the last two only while the window has nothing yet (after a topic's text they would swap in a part of it)
    if (line.empty() && topics && lastLine.empty()) {
        auto* d = topics->lastSelectedDialogue;
        auto* node = d ? d->currentResponse : nullptr;
        auto* resp = node ? node->item : nullptr;
        // not the one left from the last conversation
        if (resp && !(d == g_closedDialogue && node == g_closedResponse)) line = Trimmed(resp->text.c_str());
        if (!line.empty()) source = "current response";
    }
    if (line.empty() && !anySub.empty() && lastLine.empty()) {
        line = anySub;
        source = "subtitle list (other speaker)";
    }
    if (!line.empty() && line != lastLine) {
        lastLine = line;
        ++serial;
        static int logged = 0;
        if (logged++ < 60) spdlog::info("dialogue: line {} from the {}: \"{}\"", serial, source, line.substr(0, 160));
    }
    {
        static std::int64_t noLineSince = 0;
        static bool reported = false;
        if (s.openNs) {
            noLineSince = s.openNs;
            reported = false;
        }
        if (lastLine.empty() && !reported && NowNs() - noLineSince > 3'000'000'000LL) {
            reported = true;
            auto* d = topics ? topics->lastSelectedDialogue : nullptr;
            spdlog::info("dialogue: no NPC line after 3 s: subtitle list {} entries, speaker {}, last dialogue {} "
                         "(responses node {}), current topic info {:08X}",
                         subCount, static_cast<bool>(speakerHandle), d ? "set" : "none",
                         d && d->currentResponse ? "set" : "none",
                         topics && topics->currentTopicInfo ? topics->currentTopicInfo->GetFormID() : 0u);
            if (auto* ui2 = RE::UI::GetSingleton()) {
                auto hud = ui2->GetMenu(RE::HUDMenu::MENU_NAME);
                if (auto* hm = hud ? hud->uiMovie.get() : nullptr) LogMembers(hm, kHudSubtitles[0]);
            }
        }
    }

    // the topic list
    bool listOk = false;
    if (movie) {
        RE::GFxValue list, entries;
        if (movie->GetVariable(&list, kTopicList) && list.IsObject() && list.GetMember("entryList", &entries) &&
            entries.IsArray()) {
            listOk = true;
            const std::uint32_t n = std::min<std::uint32_t>(entries.GetArraySize(), 64);
            for (std::uint32_t i = 0; i < n; ++i) {
                RE::GFxValue e, text;
                if (entries.GetElement(i, &e) && e.IsObject() && e.GetMember("text", &text) && text.IsString()) {
                    s.topics.push_back(Widen(text.GetString()));
                } else {
                    s.topics.emplace_back();
                }
            }
            RE::GFxValue sel;
            if (list.GetMember("selectedIndex", &sel) && sel.IsNumber()) s.selected = static_cast<int>(sel.GetNumber());
            s.topicsVisible = true;
            RE::GFxValue holder, vis, alpha;
            if (movie->GetVariable(&holder, kTopicHolder) && holder.IsDisplayObject()) {
                if (holder.GetMember("_visible", &vis) && vis.IsBool() && !vis.GetBool()) s.topicsVisible = false;
                if (holder.GetMember("_alpha", &alpha) && alpha.IsNumber() && alpha.GetNumber() < 50.0) s.topicsVisible = false;
            }
        }
        if (!diagnosed) {
            diagnosed = true;
            spdlog::info("dialogue: Skyrim's topic list {} ({}.entryList)", listOk ? "read" : "NOT readable", kTopicList);
            if (!listOk) {
                LogMembers(movie, "_root");
                LogMembers(movie, kMenuClip);
            }
        }
        s.takeover = listOk;
        movie->SetVariable((std::string(kMenuClip) + "._alpha").c_str(), RE::GFxValue(listOk ? 0.0 : 100.0));
    }
    SetHudSubtitleHidden(true);

    {
        std::lock_guard lock(g_mutex);
        if (s.openNs == 0) s.openNs = g_snap.openNs;
        s.lineSerial = serial;
        s.line = lastLine.empty() ? std::wstring{} : (serial == g_snap.lineSerial ? g_snap.line : Widen(lastLine.c_str()));
        s.lineStartNs = serial == g_snap.lineSerial ? g_snap.lineStartNs : NowNs();
        g_snap = std::move(s);
    }
    g_dialogueWanted = true;
}

// ---- render thread ----
struct Gpu {
    bool tried = false, failed = false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlas;
    std::unique_ptr<DirectX::SpriteFont> text, name;
    std::unique_ptr<DirectX::SpriteFont> body;  // Clarimo Regular: the talk window's lines and name tag (null: text)
} r;

struct Rect {
    float x, y, w, h;
};
constexpr RECT kWindow{0, 0, 1467, 400}, kButton{0, 400, 533, 533}, kButtonSel{533, 400, 1066, 533},
    kGlow{1066, 400, 1599, 533}, kNameTag{0, 533, 220, 613}, kArrow{220, 533, 348, 661};
constexpr float kTextPx = 64.0f, kNamePx = 56.0f;  // the sprite fonts' sizes (tools/make_dialogue_ui.py)

void Sprite(DirectX::SpriteBatch& b, const RECT& src, const Rect& dst, float alpha = 1.0f) {
    const RECT d{static_cast<LONG>(dst.x), static_cast<LONG>(dst.y), static_cast<LONG>(dst.x + dst.w),
                 static_cast<LONG>(dst.y + dst.h)};
    const DirectX::XMVECTORF32 c{{{alpha, alpha, alpha, alpha}}};  // premultiplied
    b.Draw(r.atlas.Get(), d, &src, c);
}

float Measure(const DirectX::SpriteFont& f, const std::wstring& s) {
    return DirectX::XMVectorGetX(f.MeasureString(s.c_str(), false));
}

void Text(DirectX::SpriteBatch& b, const DirectX::SpriteFont& f, const std::wstring& s, float x, float y, float scale,
          DirectX::XMFLOAT4 color, float alpha) {
    if (s.empty()) return;
    const DirectX::XMVECTORF32 shadow{{{0.0f, 0.0f, 0.0f, 0.6f * alpha}}};
    const DirectX::XMVECTORF32 c{{{color.x * alpha, color.y * alpha, color.z * alpha, alpha}}};
    const float off = std::max(1.0f, 2.0f * scale);
    f.DrawString(&b, s.c_str(), DirectX::XMFLOAT2{x + off, y + off}, shadow, 0.0f, DirectX::XMFLOAT2{0, 0}, scale);
    f.DrawString(&b, s.c_str(), DirectX::XMFLOAT2{x, y}, c, 0.0f, DirectX::XMFLOAT2{0, 0}, scale);
}

std::vector<std::wstring> Wrap(const DirectX::SpriteFont& f, const std::wstring& text, float maxW) {
    std::vector<std::wstring> lines;
    std::wstring cur;
    size_t i = 0;
    while (i <= text.size()) {
        const size_t j = std::min(text.find_first_of(L" \n", i), text.size());
        const std::wstring word = text.substr(i, j - i);
        const std::wstring tryLine = cur.empty() ? word : cur + L" " + word;
        if (cur.empty() || Measure(f, tryLine) <= maxW) {
            cur = tryLine;
        } else {
            lines.push_back(cur);
            cur = word;
        }
        if (j < text.size() && text[j] == L'\n') {
            lines.push_back(cur);
            cur.clear();
        }
        i = j + 1;
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

std::wstring Fit(const DirectX::SpriteFont& f, std::wstring s, float maxW) {
    if (Measure(f, s) <= maxW) return s;
    while (!s.empty() && Measure(f, s + L"...") > maxW) s.pop_back();
    while (!s.empty() && s.back() == L' ') s.pop_back();
    return s + L"...";
}

bool Load(ID3D11Device* device) {
    r.tried = true;
    if (FAILED(DirectX::CreateDDSTextureFromFile(device, L"Data\\textures\\oot\\ui\\dialogue.dds", nullptr, &r.atlas))) {
        spdlog::warn("dialogue: textures\\oot\\ui\\dialogue.dds not loaded; OoT dialogue window off");
        return false;
    }
    try {
        r.text = std::make_unique<DirectX::SpriteFont>(device, L"Data\\textures\\oot\\ui\\dialogue_text.spritefont");
        r.name = std::make_unique<DirectX::SpriteFont>(device, L"Data\\textures\\oot\\ui\\dialogue_name.spritefont");
        r.text->SetDefaultCharacter(L'?');
        r.name->SetDefaultCharacter(L'?');
        try {  // newer art (2026-11-29); without it the lines stay in the DemiBold
            r.body = std::make_unique<DirectX::SpriteFont>(device, L"Data\\textures\\oot\\ui\\dialogue_body.spritefont");
            r.body->SetDefaultCharacter(L'?');
        } catch (const std::exception&) {
            r.body.reset();
        }
    } catch (const std::exception& e) {
        spdlog::warn("dialogue: fonts not loaded ({}); OoT dialogue window off", e.what());
        return false;
    }
    spdlog::info("dialogue: window art and fonts loaded");
    return true;
}

// The art and fonts, loaded on first use (also by the OoT HUD, src/oot_hud.inl, for its text). Render thread.
bool EnsureLoaded(ID3D11Device* device) {
    if (!r.tried && !Load(device)) r.failed = true;
    return !r.failed;
}

void Draw(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    if (!EnsureLoaded(device)) return;
    Snapshot s;
    {
        std::lock_guard lock(g_mutex);
        if (!g_snap.open) return;
        s = g_snap;
    }
    const std::int64_t now = NowNs();
    const float sinceOpen = static_cast<float>(now - s.openNs) / 1e9f;
    const float fade = std::clamp(sinceOpen / 0.15f, 0.0f, 1.0f);
    const float t = std::chrono::duration<float>(Clock::now() - g_start).count();
    const auto& tf = *r.text;
    // the talk window's lines and name tag in the remake's regular weight (2026-11-29, against the user's screenshot
    // of the remake: "i need them to be exactly like that in skyrim"); the choices keep the DemiBold
    const auto& bf = r.body ? *r.body : *r.text;

    // the talk window, bottom centre
    const float winH = 0.25f * H, winW = winH * 1467.0f / 400.0f;
    const Rect win{(W - winW) * 0.5f, H * 0.965f - winH, winW, winH};
    const bool hasLine = !s.line.empty();
    if (hasLine || !s.speaker.empty()) {
        const float rise = (1.0f - fade) * 0.02f * H;
        Sprite(b, kWindow, {win.x, win.y + rise, win.w, win.h}, fade);
        // name tag: the remake's soft tan tag on the window's top edge, the name near-white in the text face
        if (!s.speaker.empty()) {
            const float nh = 0.06f * H, ns = 0.03f * H / kTextPx;
            const float textW = Measure(bf, s.speaker) * ns;
            const float nw = std::max(nh * 220.0f / 80.0f, textW + nh * 1.4f);
            const Rect tag{win.x + win.w * 0.1f, win.y + rise - nh * 0.42f, nw, nh};
            Sprite(b, kNameTag, tag, fade);
            Text(b, bf, s.speaker, tag.x + (nw - textW) * 0.5f, tag.y + (nh - bf.GetLineSpacing() * ns) * 0.5f, ns,
                 {0.96f, 0.94f, 0.9f, 1.0f}, fade);
        }
        // the line, typed out a page at a time
        if (hasLine) {
            // the remake's size and spacing: big, white, left aligned under the name tag
            const float scale = 0.037f * H / kTextPx;
            const float tw = win.w * 0.79f;
            const auto lines = Wrap(bf, s.line, tw / scale);
            const float lineH = bf.GetLineSpacing() * scale * 1.42f;
            constexpr int kPerPage = 3;
            const int pages = std::max(1, static_cast<int>((lines.size() + kPerPage - 1) / kPerPage));
            const float cps = std::max(5.0f, g_settings.dialogueTextSpeed);
            float local = static_cast<float>(now - s.lineStartNs) / 1e9f;
            int page = 0;
            for (; page < pages - 1; ++page) {
                size_t chars = 0;
                for (int k = page * kPerPage; k < std::min<int>(static_cast<int>(lines.size()), (page + 1) * kPerPage); ++k)
                    chars += lines[k].size();
                const float dur = chars / cps + std::max(1.6f, chars * 0.055f);  // typed, then read
                if (local < dur) break;
                local -= dur;
            }
            size_t shown = static_cast<size_t>(std::max(0.0f, local) * cps);
            const int first = page * kPerPage, last = std::min<int>(static_cast<int>(lines.size()), first + kPerPage);
            const int count = last - first;
            const float ty = win.y + win.h * 0.48f - lineH * count * 0.5f + (lineH - bf.GetLineSpacing() * scale) * 0.5f;
            bool done = true;
            for (int k = first; k < last; ++k) {
                std::wstring part = lines[k];
                if (shown < part.size()) {
                    part.resize(shown);
                    done = false;
                }
                shown -= std::min(shown, lines[k].size());
                Text(b, bf, part, win.x + win.w * 0.105f, ty + (k - first) * lineH, scale, {1, 1, 1, 1}, fade);
            }
            // "more" arrow: a page waits, or the line is done and the choices are up
            if (done && (page < pages - 1 || (s.takeover && s.topicsVisible && !s.topics.empty()))) {
                // the remake's white "next" arrow, on the window's bottom edge
                const float ah = 0.055f * H;
                const float bob = std::abs(std::sin(t * 4.0f)) * 0.006f * H;
                Sprite(b, kArrow, {win.x + win.w * 0.5f - ah * 0.5f, win.y + win.h - ah * 0.62f + bob, ah, ah}, fade);
            }
        }
    }

    // the choices, right side, the remake's buttons
    if (s.takeover && s.topicsVisible && !s.topics.empty()) {
        const int n = static_cast<int>(s.topics.size());
        constexpr int kMaxShown = 7;
        const int shownN = std::min(n, kMaxShown);
        const int sel = std::clamp(s.selected, -1, n - 1);
        const int top = std::clamp(sel - kMaxShown / 2, 0, std::max(0, n - kMaxShown));
        const float bh = 0.064f * H, bw = 0.24f * W, step = bh * 0.92f;
        const float bx = W * 0.965f - bw;
        const float by = win.y - 0.035f * H - shownN * step;
        const float cs = 0.024f * H / kTextPx;
        for (int i = 0; i < shownN; ++i) {
            const int idx = top + i;
            const bool on = idx == sel;
            const float slide = (1.0f - fade) * 0.05f * W;
            const Rect btn{bx + slide + (on ? -0.008f * W : 0.0f), by + i * step, bw, bh};
            Sprite(b, on ? kButtonSel : kButton, btn, fade);
            if (on) Sprite(b, kGlow, btn, fade * (0.45f + 0.25f * std::sin(t * 5.0f)));
            const std::wstring label = Fit(tf, s.topics[idx], (bw * 0.8f) / cs);
            const DirectX::XMFLOAT4 col = on ? DirectX::XMFLOAT4{1.0f, 0.9f, 0.59f, 1} : DirectX::XMFLOAT4{0.92f, 0.92f, 0.92f, 1};
            Text(b, tf, label, btn.x + bw * 0.1f, btn.y + (bh - tf.GetLineSpacing() * cs) * 0.5f, cs, col, fade);
        }
        // more above / below: small arrows
        const float ah = 0.03f * H;
        if (top > 0) {
            b.Draw(r.atlas.Get(), DirectX::XMFLOAT2{bx + bw * 0.5f, by - ah * 0.4f}, &kArrow,
                   DirectX::XMVECTORF32{{{fade, fade, fade, fade}}}, 3.14159265f, DirectX::XMFLOAT2{64, 64}, ah / 128.0f);
        }
        if (top + shownN < n) {
            b.Draw(r.atlas.Get(), DirectX::XMFLOAT2{bx + bw * 0.5f, by + shownN * step + ah * 0.4f}, &kArrow,
                   DirectX::XMVECTORF32{{{fade, fade, fade, fade}}}, 0.0f, DirectX::XMFLOAT2{64, 64}, ah / 128.0f);
        }
    }
}

void DrawCallback(DirectX::SpriteBatch& b, ID3D11Device* device, float W, float H) {
    try {
        Draw(b, device, W, H);
    } catch (...) {
        r.failed = true;
        spdlog::error("dialogue: drawing threw; OoT dialogue window off for this session");
    }
}

}  // namespace ootdialogue
