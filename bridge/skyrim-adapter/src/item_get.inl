// ---- OoT's item get: Link holds a key or quest item up over his head, with the fanfare ---------------------------
// User, 2026-11-27: "can we do the link discovery animation and song, whenever finding a key item? the one where he
// holds it up above his head" - "key or quest item". Included by plugin.cpp after thuum_menu.inl (anonymous namespace).
//
// A TESContainerChangedEvent that puts a key (KEYM) or a quest item (the player's inventory entry is a quest object)
// into the player's inventory, while following, queues an item get. It plays once no Skyrim menu is open (a chest's or
// a barter menu closed): the remake's Evt_Get clip on Link's model (held at its last frame to the end), the item's own
// Skyrim model over his head between his hands, and the remake's fanfare (BGM_ItemGet_Large for quest items, _Medium
// for keys; tools/make_item_get_sounds.py). OoT's input is held meanwhile (kWantsPad), so Link stands still as in OoT.
// Child Link: the fanfare and the item, no pose (the baked clips are adult Link's).

namespace itemget {

constexpr float kSeconds = 4.0f;  // the fanfare's length
struct Get {
    RE::FormID item = 0;
    bool key = false;
    Clock::time_point at{};  // checked a moment later: the event may come before the item is in the inventory
};
std::mutex g_mutex;
std::deque<Get> g_queue;
std::atomic<bool> g_active{false};
Clock::time_point g_start{};
RE::FormID g_item = 0;
RE::BSSoundHandle g_sound;

class Sink : public RE::BSTEventSink<RE::TESContainerChangedEvent> {
public:
    static Sink* Get() {
        static Sink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e,
                                          RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (!e || e->newContainer != 0x14 || e->itemCount <= 0 || !g_engaged) return RE::BSEventNotifyControl::kContinue;
        auto* base = RE::TESForm::LookupByID(e->baseObj);
        if (!base) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(g_mutex);
        if (g_queue.size() < 8) g_queue.push_back({e->baseObj, base->Is(RE::FormType::KeyMaster), Clock::now()});
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool IsQuestItem(RE::PlayerCharacter* p, RE::TESBoundObject* obj) {
    auto inv = p->GetInventory([obj](RE::TESBoundObject& o) { return &o == obj; });
    auto it = inv.find(obj);
    return it != inv.end() && it->second.second && it->second.second->IsQuestObject();
}

void PlayFanfare(RE::PlayerCharacter* p, bool big) {
    const char* file = big ? "itemget_large" : "itemget_medium";
    const std::string forms[3] = {std::format("Sound\\oot\\fanfare\\{}.wav", file), std::format("oot\\fanfare\\{}.wav", file),
                                  std::format("Data\\Sound\\oot\\fanfare\\{}.wav", file)};
    if (auto* audio = RE::BSAudioManager::GetSingleton()) {
        for (const auto& f : forms) {
            RE::BSResource::ID id;
            id.GenerateFromPath(f.c_str());
            RE::BSSoundHandle h;
            audio->GetSoundHandleByFile(h, id, 0x1A, 128);
            if (!h.IsValid()) continue;
            if (auto* node = p ? p->Get3D() : nullptr) h.SetObjectToFollow(node);
            if (h.Play()) {
                g_sound = h;
                return;
            }
        }
    }
    const std::string f = forms[2];
    ::PlaySoundW(std::wstring(f.begin(), f.end()).c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
}

bool WantsPad() { return g_active.load(); }

float Elapsed() { return std::chrono::duration<float>(Clock::now() - g_start).count(); }

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    static bool registered = false;
    if (!registered) {
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESContainerChangedEvent>(Sink::Get());
            registered = true;
            spdlog::info("item get: watching the player's new items (keys, quest items)");
        }
    }
    if (g_active.load()) {
        if (Elapsed() > kSeconds || !g_engaged || !player || player->IsDead()) {
            g_active = false;
            spdlog::info("item get: done");
        }
        return;
    }
    if (!g_engaged || !loaded || !player || SkyrimMenuWantsPad()) return;  // waits for a chest / barter menu to close
    Get next;
    {
        std::lock_guard lock(g_mutex);
        if (g_queue.empty() || Clock::now() - g_queue.front().at < std::chrono::milliseconds(250)) return;
        next = g_queue.front();
        g_queue.pop_front();
    }
    auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(next.item);
    if (!obj) return;
    const bool quest = IsQuestItem(player, obj);
    if (!next.key && !quest) return;  // an ordinary item
    g_item = next.item;
    g_start = Clock::now();
    g_active = true;
    PlayFanfare(player, quest);
    spdlog::info("item get: {} ({}{})", obj->GetName(), quest ? "quest item" : "key", g_linkChild ? ", child Link: no pose" : "");
}

// After the live pose (itemmodels::PoseOverlay): the remake's Evt_Get, held at its last frame, in and out softly.
void PoseOverlay() {
    if (!g_active.load() || g_linkChild || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Evt_Get");
        if (clip < 0) spdlog::warn("item get: Evt_Get missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
    }
    if (clip < 0) return;
    const float t = Elapsed();
    const float dur = g_mantleAnims.clips[clip].Duration();
    const float w = std::clamp(std::min(t / 0.2f, (kSeconds - t) / 0.35f), 0.0f, 1.0f);
    swim::Overlay(clip, std::min(t, dur - 0.01f), w, false, false);
}

// The item over Link's head, between his raised hands (called after posing, with the other models).
RE::NiPointer<RE::NiNode> g_held;
RE::FormID g_heldItem = 0;
RE::NiPointer<RE::NiNode> g_heldHost;  // kept alive: the old root may go when the model is rebuilt (age switch)

void DropHeld() {
    if (g_held && g_heldHost) g_heldHost->DetachChild(g_held.get());
    g_held.reset();
    g_heldHost.reset();
}

void UpdateHeld() {
    const bool show = g_active.load() && Elapsed() > 0.35f;
    if (g_heldHost.get() != g_link.root.get() || (g_held && (!show || g_heldItem != g_item))) {
        if (g_held && g_heldHost) g_heldHost->DetachChild(g_held.get());
        g_held.reset();
        g_heldHost = g_link.root;
    }
    if (!show || !g_heldHost) return;
    if (!g_held) {
        auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(g_item);
        auto* model = obj ? obj->As<RE::TESModel>() : nullptr;
        if (!model || !model->GetModel() || !*model->GetModel()) return;
        auto* m = itemmodels::LoadSkyrimModelCopy(model->GetModel());  // fade root -> plain (else invisible)
        if (!m) return;
        g_heldHost->AttachChild(m, true);
        g_held.reset(m);
        g_heldItem = g_item;
        RE::NiUpdateData u{};
        m->Update(u);
        const float r = m->worldBound.radius > 0.1f ? m->worldBound.radius : 10.0f;
        m->local.scale = std::clamp(16.0f / r, 0.4f, 4.0f);  // about OoT's held-item size, whatever the item
    }
    RE::NiPoint3 mid;
    auto* l = LinkJoint("Weapon_L");
    auto* rj = LinkJoint("Weapon_R");
    if (l && rj) {
        mid = (l->world.translate + rj->world.translate) * 0.5f;
    } else if (auto* head = LinkJoint("Head")) {
        mid = head->world.translate;
    } else {
        return;
    }
    mid.z += 14.0f;
    const RE::NiMatrix3 face{};  // upright, as the item stands in the world
    g_held->local.translate = itemmodels::WorldToRoot(mid);
    g_held->local.rotate = g_link.root->world.rotate.Transpose() * face;
    RE::NiUpdateData u{};
    g_held->Update(u);
}

}  // namespace itemget
