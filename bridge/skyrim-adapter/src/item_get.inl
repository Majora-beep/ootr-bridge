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
//
// New ingredients too (user, 2026-11-29: "make link do his discover animation and play the song like its configured for
// key items the first time link picks up a new ingredient"): an ingredient (INGR) Link has never had before gets the
// same item get as a key (pose, held over his head, BGM_ItemGet_Medium) - by any way into the inventory while
// following (a cut plant's crop pickup, harvesting by hand, looting). "Never had" = not in this save's list of found
// ingredients (co-save record 'INGS', written through epona_horse.inl's callbacks, the plugin's one co-save). A save
// made before this feature has no list: it starts from what Link already has or knows - ingredients in the inventory
// and ingredients with an effect learned (eaten, or used at an alchemy lab). Several new ones at once (a chest, a
// satchel) play one item get (the first) and the rest are just counted as found.

namespace ootdrops {
void StripCollision(RE::NiAVObject* o, int depth);  // oot_drops.inl (included later)
}
namespace itemget {

constexpr float kSeconds = 4.0f;  // the fanfare's length
struct Get {
    RE::FormID item = 0;
    bool key = false;
    bool ingredient = false;  // a new ingredient (already marked found)
    Clock::time_point at{};  // checked a moment later: the event may come before the item is in the inventory
};
std::mutex g_mutex;
std::deque<Get> g_queue;
std::atomic<bool> g_active{false};
Clock::time_point g_start{};
RE::FormID g_item = 0;
RE::BSSoundHandle g_sound;

// ---- ingredients found in this save ----
constexpr std::uint32_t kSeenRecord = 'INGS';
std::mutex g_seenMutex;
std::unordered_set<RE::FormID> g_seen;
bool g_seenFromSave = false;  // the co-save had the list (else it is seeded from the inventory / known effects)
bool g_seeded = false;

void SaveSeen(SKSE::SerializationInterface* s) {
    std::lock_guard lock(g_seenMutex);
    const auto n = static_cast<std::uint32_t>(g_seen.size());
    if (!s->OpenRecord(kSeenRecord, 1)) return;
    s->WriteRecordData(&n, sizeof(n));
    for (RE::FormID id : g_seen) s->WriteRecordData(&id, sizeof(id));
}
void LoadSeen(SKSE::SerializationInterface* s, std::uint32_t version) {
    if (version != 1) return;
    std::uint32_t n = 0;
    if (!s->ReadRecordData(&n, sizeof(n))) return;
    std::lock_guard lock(g_seenMutex);
    for (std::uint32_t i = 0; i < n && i < 100000; ++i) {
        RE::FormID old = 0, now = 0;
        if (!s->ReadRecordData(&old, sizeof(old))) break;
        if (s->ResolveFormID(old, now)) g_seen.insert(now);  // a plugin taken out of the load order drops its own
    }
    g_seenFromSave = true;
    spdlog::info("item get: {} ingredient(s) found so far in this save", g_seen.size());
}
void RevertSeen() {
    std::lock_guard lock(g_seenMutex);
    g_seen.clear();
    g_seenFromSave = false;
    g_seeded = false;
}
// A save without the list: what Link already has or knows counts as found (main thread, once loaded).
void SeedSeen(RE::PlayerCharacter* p) {
    std::lock_guard lock(g_seenMutex);
    g_seeded = true;
    if (g_seenFromSave) return;
    const std::size_t before = g_seen.size();
    if (p) {
        auto inv = p->GetInventory([](RE::TESBoundObject& o) { return o.Is(RE::FormType::Ingredient); });
        for (auto& [obj, data] : inv) {
            if (data.first > 0) g_seen.insert(obj->GetFormID());
        }
    }
    if (auto* dh = RE::TESDataHandler::GetSingleton()) {
        for (auto* ing : dh->GetFormArray<RE::IngredientItem>()) {
            if (ing && ing->gamedata.knownEffectFlags != 0) g_seen.insert(ing->GetFormID());
        }
    }
    spdlog::info("item get: no found-ingredients list in this save; started from {} Link has or knows", g_seen.size() - before);
}
// The ingredient is new: true once (it is marked found now).
bool MarkSeen(RE::FormID id) {
    std::lock_guard lock(g_seenMutex);
    if (!g_seeded) return false;  // not loaded yet: nothing counts as new
    return g_seen.insert(id).second;
}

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
        const bool ingredient = base->Is(RE::FormType::Ingredient);
        if (ingredient && !MarkSeen(e->baseObj)) return RE::BSEventNotifyControl::kContinue;  // had it before
        std::lock_guard lock(g_mutex);
        if (g_queue.size() < 32) g_queue.push_back({e->baseObj, base->Is(RE::FormType::KeyMaster), ingredient, Clock::now()});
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
            ootdialogue::HideSystemLine();
            spdlog::info("item get: done");
        }
        return;
    }
    if (loaded && player && !g_seeded) SeedSeen(player);
    if (!g_engaged || !loaded || !player || SkyrimMenuWantsPad()) return;  // waits for a chest / barter menu to close
    Get next;
    {
        std::lock_guard lock(g_mutex);
        if (g_queue.empty() || Clock::now() - g_queue.front().at < std::chrono::milliseconds(250)) return;
        next = g_queue.front();
        g_queue.pop_front();
        if (next.ingredient) {  // other new ingredients from the same haul: found, no item get of their own
            int more = 0;
            for (auto it = g_queue.begin(); it != g_queue.end();) {
                if (it->ingredient && it->at - next.at < std::chrono::milliseconds(1500)) {
                    it = g_queue.erase(it);
                    ++more;
                } else {
                    ++it;
                }
            }
            if (more > 0) spdlog::info("item get: {} more new ingredient(s) in the same haul (no item get of their own)", more);
        }
    }
    auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(next.item);
    if (!obj) return;
    const bool quest = IsQuestItem(player, obj);
    if (!next.key && !quest && !next.ingredient) return;  // an ordinary item
    g_item = next.item;
    g_start = Clock::now();
    g_active = true;
    PlayFanfare(player, quest);
    // OoT's line under it (2026-11-29: "the camera doesnt pan infront of him with text say 'you found x'")
    const char* name = obj->GetName();
    ootdialogue::ShowSystemLine(L"You found " + ootdialogue::Widen(name && *name ? name : "something") + L"!");
    spdlog::info("item get: {} ({}{})", obj->GetName(), quest ? "quest item" : next.key ? "key" : "new ingredient",
                 g_linkChild ? ", child Link" : "");
}

// Playing (the plugin's gear goes on Link's back meanwhile: "he also doesnt sheathe his weapons", 2026-11-29).
bool Active() { return g_active.load(); }
// How far the camera has swung round to Link's front (FollowCamera): in over 0.6 s, back over the last 0.5 s.
float FrontBlend() {
    if (!g_active.load()) return 0.0f;
    const float t = Elapsed();
    const float w = std::clamp(std::min(t / 0.6f, (kSeconds - t) / 0.5f), 0.0f, 1.0f);
    return w * w * (3.0f - 2.0f * w);
}

// After the live pose (itemmodels::PoseOverlay): the remake's Evt_Get, held at its last frame, in and out softly.
// Child Link his own (Child_Evt_Get, since 2026-11-29: "the animation when link finds something new isnt playing
// correctly" - he had no pose at all).
void PoseOverlay() {
    if (!g_active.load() || !LoadMantleAnims()) return;
    // the remake's item-get cutscene: Demo_Get_* raises the item over his head (2 s), Demo_Get_*_Loop holds it there
    // (2026-11-29: Evt_Get, used before, keeps his hands at his waist - "link doesnt hold the item above his head")
    static int raise[2] = {-2, -2}, hold[2] = {-2, -2};
    if (raise[0] == -2) {
        raise[0] = g_mantleAnims.Find("Demo_Get_Adult");
        hold[0] = g_mantleAnims.Find("Demo_Get_Adult_Loop");
        raise[1] = g_mantleAnims.Find("Child_Demo_Get_Child");
        hold[1] = g_mantleAnims.Find("Child_Demo_Get_Child_Loop");
        if (raise[0] < 0 || hold[0] < 0 || raise[1] < 0 || hold[1] < 0)
            spdlog::warn("item get: Demo_Get clips missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
    }
    const int a = g_linkChild ? 1 : 0;
    if (raise[a] < 0 || hold[a] < 0) return;
    const float t = Elapsed();
    const float up = g_mantleAnims.clips[raise[a]].Duration();
    const float loop = std::max(0.05f, g_mantleAnims.clips[hold[a]].Duration());
    const int clip = t < up ? raise[a] : hold[a];
    const float ct = t < up ? t : std::fmod(t - up, loop);
    const float w = std::clamp(std::min(t / 0.2f, (kSeconds - t) / 0.35f), 0.0f, 1.0f);
    swim::Overlay(clip, ct, w, true, false);  // the whole body, his root height his own
}

// The item over Link's head, between his raised hands (called after posing, with the other models).
RE::NiPointer<RE::NiNode> g_held;
RE::FormID g_heldItem = 0;
RE::NiPointer<RE::NiNode> g_heldHost;  // kept alive: the old root may go when the model is rebuilt (age switch)
float g_heldScale = 1.0f;               // the held item's world scale

void DropHeld() {
    if (g_held && g_heldHost) g_heldHost->DetachChild(g_held.get());
    g_held.reset();
    g_heldHost.reset();
}

void UpdateHeld() {
    const bool show = g_active.load() && Elapsed() > 0.35f;
    // 2026-11-30 ("link doesnt hold the item above his head", again - the log had it 16 u over his head, radius 16): a
    // Skyrim model copied with its fade root swapped for a plain node (LoadSkyrimModelCopy) is never drawn on Link (the
    // nocked arrow's four rounds, item_models.inl); Skyrim's weapons and shields, copied whole (MakeGearCopy) and hung
    // from his joints, are. The held item is now made and hung the same way: from his Head joint.
    auto* headJoint = LinkJoint("Head");
    if (g_heldHost.get() != headJoint || (g_held && (!show || g_heldItem != g_item))) {
        if (g_held && g_heldHost) g_heldHost->DetachChild(g_held.get());
        g_held.reset();
        g_heldHost.reset(headJoint);
    }
    if (!show || !g_heldHost) return;
    if (!g_held) {
        auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(g_item);
        auto* model = obj ? obj->As<RE::TESModel>() : nullptr;
        if (!model || !model->GetModel() || !*model->GetModel()) return;
        auto* m = MakeGearCopy(model->GetModel(), 4);  // whole, as Skyrim's gear on Link (kind 4: nothing hidden)
        if (!m) {
            spdlog::warn("item get: {} not loaded for Link's hands", model->GetModel());
            g_heldItem = g_item;
            return;
        }
        ootdrops::StripCollision(m, 0);  // a loose copy: no Havok of its own
        m->SetAppCulled(false);
        g_heldHost->AttachChild(m, true);
        g_held.reset(m);
        g_heldItem = g_item;
        RE::NiUpdateData u{};
        m->Update(u);
        const float r = m->worldBound.radius > 0.1f ? m->worldBound.radius / std::max(m->world.scale, 1e-4f) : 10.0f;
        g_heldScale = std::clamp(16.0f / r, 0.4f, 4.0f);  // its world size (applied below in the head's frame)
        m->local.scale = g_heldScale;
        // (2026-11-29: "the item doesnt float above his head" - logged so the next one shows where it went)
        spdlog::info("item get: {} in Link's hands (model radius {:.1f}, scale {:.2f}, Link's root scale {:.2f})",
                     model->GetModel(), r, m->local.scale, g_heldHost->world.scale);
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
    // into the head joint's frame: upright in the world, at mid, at the size chosen above
    const auto& hw = g_heldHost->world;
    const float hs = hw.scale > 1e-4f ? hw.scale : 1.0f;
    g_held->local.translate = (hw.rotate.Transpose() * (mid - hw.translate)) / hs;
    g_held->local.rotate = hw.rotate.Transpose();  // world upright
    g_held->local.scale = g_heldScale / hs;
    RE::NiUpdateData u{};
    g_held->Update(u);
    static RE::FormID logged = 0;
    if (logged != g_item && Elapsed() > 2.2f) {  // once the raise is done
        logged = g_item;
        auto* head = LinkJoint("Head");
        spdlog::info("item get: held at ({:.0f}, {:.0f}, {:.0f}), {:.0f} above Link's head, drawn radius {:.1f}{}",
                     g_held->world.translate.x, g_held->world.translate.y, g_held->world.translate.z,
                     head ? g_held->world.translate.z - head->world.translate.z : 0.0f, g_held->worldBound.radius,
                     g_held->GetAppCulled() ? " (culled)" : "");
        itemmodels::LogModelState("item get: the held item", g_held.get(), mid);
    }
}

}  // namespace itemget
