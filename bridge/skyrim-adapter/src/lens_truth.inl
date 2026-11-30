// The Lens of Truth in Skyrim (user, 2026-11-29: "can you work on getting the lens of truth working in game, i was
// thinking it could reveal enemies that are using an invisibilty potion or spell (not some type of aura around them just
// remove the invisibility effect while in the lens overlay like how it works in oot) and also let you know what
// characters are secretly vampires or werewolves"; then "when hitting up on the dpad to activate the lens the model
// should appear on link on the skyrim side"). Included by plugin.cpp after oot_magic.inl (inside the anonymous
// namespace); declarations in plugin.cpp's forward block (namespace lenstruth), read by item_models.inl (the goggles on
// Link) and by the HUD, whose Lens overlay the UI work draws from Active() / Blend() / Marks().
//
// On: OoT's own d-pad up. The reader reads GameData Bool PlayerStatus.IsActiveGlassTruth and sets guest status
// kLensActive; while following, the Skyrim side is "in the Lens" with it.
// Never switched from inside a menu (user, 2026-11-29: "make sure the lens of truth wont activate in the middle of
// something like the menus or a dialogue window so i dont accidentally trigger it"): OoT's input is held while Skyrim's
// menus and our windows have the pad, but the hold starts and ends a few frames after them, and Navi's hint window
// doesn't hold it. So a Lens change that arrives while a menu / window is up, or within kQuietSeconds of one closing, is
// not taken: the Skyrim side keeps the Lens as it was and asks the reader ("lens on|off") to press d-pad up again so
// OoT matches.
// Magic: the remake's rate, measured live 2026-11-29 (PlayerStatus.MP, remake units x10, sampled every 0.25 s with the
// Lens on through the control pipe): 0.2 units the moment it goes on, then 0.2 units every ~1.0 s (474, 472 @1.15 s,
// 470 @2.25 s ... 456 @9.19 s), i.e. one unit per ~5 s; taken from the one meter (Skyrim's magicka, ootmagic's units).
// With the meter empty the Lens shows nothing here (OoT's own magic is kept full while following, so OoT can't end it).
// Invisible actors: each Invisibility-archetype effect on them is suspended the way the engine suspends an effect whose
// conditions fail (Finish(), flag kInactive) and started again (flag cleared, Start()) when the Lens goes off, on saving
// and on loading. So they really are visible, and the invisibility comes back after, for whatever time it had left.
// Secret vampires / werewolves (forms read from Skyrim.esm / Dawnguard.esm, 2026-11-29): vampires by the keyword
// Vampire (0xA82BB: on hidden ones like Alva the NPC carries it over a plain Nord race) or VampireFaction (0x27242),
// DA03VampireFaction (0x46281), Dawnguard's DLC1VampireFaction (0x3376) and DLC1SeranaFaction (0x183A5); werewolves by
// CompanionsCircle (0xFF234), CompanionsCirclePlusKodlak (0x109C71), WerewolfFaction (0x43594) and Sinding's
// dunBloatedMan_SindingFaction (0x955E5). Actors already in beast form (WerewolfBeastRace 0xCDD84, Dawnguard's
// DLC1VampireBeastRace 0x283A) aren't secrets. Each one is told once per game session in a HUD line; Marks() holds them
// for the overlay while the Lens is on.

namespace lenstruth {

constexpr float kRange = 4000.0f;          // Skyrim units (~57 m) the Lens sees
constexpr float kDrainSeconds = 1.0f;      // the remake takes kDrainUnits this often while the Lens is on
constexpr float kDrainUnits = 0.2f;        // ...and once as it goes on
constexpr float kFadeSeconds = 0.25f;
constexpr float kQuietSeconds = 0.6f;      // after a menu / window closes, still no Lens changes (the reader's flag can lag ~0.3 s)

bool g_ootRaw = false;   // OoT's Lens flag as the reader last reported it (guest status kLensActive)
bool g_ootSeen = false;  // ...as last handled
bool g_oot = false;      // the Lens as taken (a change during a menu / window isn't)
struct Undo {
    bool on = false;      // putting OoT's Lens back to g_oot
    int sent = 0;         // requests sent
    Clock::time_point at{};
    std::string why;
} g_undo;
Clock::time_point g_quietUntil{};
bool g_active = false;   // ...and the Skyrim side shows it (following, loaded, magic left)
bool g_empty = false;    // on in OoT but the meter is empty
float g_blend = 0.0f;
float g_drain = 0.0f;    // seconds toward the next unit
float g_scanIn = 0.0f;   // seconds to the next actor scan
std::vector<Mark> g_marks;
std::vector<RE::ActorHandle> g_markActors;  // parallel to g_marks
std::set<RE::FormID> g_told;                // secrets already told this session (actor ref form IDs)

struct Suspended {
    RE::ActorHandle actor;
    RE::ActiveEffect* effect;  // compared against the actor's list before use, never dereferenced blindly
    std::uint16_t id;
    std::string name;
};
std::vector<Suspended> g_suspended;

void SetOoTLens(bool on) {
    if (on != g_ootRaw) spdlog::info("lens: OoT's Lens of Truth {}", on ? "on" : "off");
    g_ootRaw = on;
}

// What's up that a d-pad press belongs to (nullptr: nothing, the press was meant for OoT).
const char* Busy() {
    auto* ui = RE::UI::GetSingleton();
    if (ui && ui->GameIsPaused()) return "a Skyrim menu";
    if (SkyrimMenuWantsPad()) return "a Skyrim menu or dialogue";
    if (itemmenu::WantsPad()) return "the item menu";
    if (ootshop::WantsPad()) return "the Business Scrub's shop";
    if (itemget::WantsPad()) return "an item get";
    if (ootocarina::WantsPad()) return "the ocarina";
    if (ootmagic::WantsPad()) return "Farore's Wind's menu";
    if (navihints::Talking()) return "Navi's hint";
    return nullptr;
}

// OoT's Lens flag against the Lens as taken: changes during a menu / window are put back.
void Guard() {
    const auto now = Clock::now();
    static const char* lastBusy = nullptr;
    const char* busy = Busy();
    if (busy) {
        g_quietUntil = now + std::chrono::milliseconds(static_cast<int>(kQuietSeconds * 1000));
        lastBusy = busy;
    }
    const bool guarded = g_engaged && (busy || now < g_quietUntil);
    if (g_ootRaw != g_ootSeen) {
        g_ootSeen = g_ootRaw;
        if (g_ootRaw == g_oot) {
            if (g_undo.on) spdlog::info("lens: OoT's Lens is back {}", g_oot ? "on" : "off");
            g_undo = {};
        } else if (guarded) {
            g_undo = {true, 0, now, busy ? busy : lastBusy ? lastBusy : "a menu"};
            spdlog::info("lens: d-pad up reached OoT during {}: not taken, OoT's Lens goes back {}", g_undo.why,
                         g_oot ? "on" : "off");
        } else {
            g_oot = g_ootRaw;
            g_undo = {};
        }
    }
    if (!g_undo.on) return;
    if (g_undo.sent < 2 && (g_undo.sent == 0 || now - g_undo.at > std::chrono::seconds(3))) {
        if (itemmenu::RequestLens(g_oot)) {  // the request channel is one at a time: tried again next frame
            ++g_undo.sent;
            g_undo.at = now;
        }
    } else if (g_undo.sent >= 2 && now - g_undo.at > std::chrono::seconds(3) && !guarded) {
        // OoT wouldn't switch back: follow it rather than show the Lens differently from OoT for good
        spdlog::info("lens: OoT's Lens stayed {}; taken as it is", g_ootRaw ? "on" : "off");
        g_oot = g_ootRaw;
        g_undo = {};
    }
}
bool Active() { return g_active; }
float Blend() { return g_blend; }
const std::vector<Mark>& Marks() { return g_marks; }

// ---- the forms ----
struct Forms {
    bool tried = false;
    RE::BGSKeyword* vampireKw = nullptr;
    std::vector<RE::TESFaction*> vampire, werewolf;
    std::vector<RE::TESRace*> beast;
};
Forms g_forms;

const Forms& GetForms() {
    auto& f = g_forms;
    if (f.tried) return f;
    f.tried = true;
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto fac = [&](std::vector<RE::TESFaction*>& out, RE::FormID id, const char* file) {
        RE::TESFaction* x = nullptr;
        if (file) {
            if (dh) x = dh->LookupForm<RE::TESFaction>(id, file);
        } else {
            x = RE::TESForm::LookupByID<RE::TESFaction>(id);
        }
        if (x) out.push_back(x);
    };
    f.vampireKw = RE::TESForm::LookupByID<RE::BGSKeyword>(0xA82BB);
    fac(f.vampire, 0x27242, nullptr);        // VampireFaction
    fac(f.vampire, 0x46281, nullptr);        // DA03VampireFaction
    fac(f.vampire, 0x3376, "Dawnguard.esm");  // DLC1VampireFaction
    fac(f.vampire, 0x183A5, "Dawnguard.esm"); // DLC1SeranaFaction
    fac(f.werewolf, 0xFF234, nullptr);       // CompanionsCircle
    fac(f.werewolf, 0x109C71, nullptr);      // CompanionsCirclePlusKodlak
    fac(f.werewolf, 0x43594, nullptr);       // WerewolfFaction
    fac(f.werewolf, 0x955E5, nullptr);       // dunBloatedMan_SindingFaction
    if (auto* r = RE::TESForm::LookupByID<RE::TESRace>(0xCDD84)) f.beast.push_back(r);  // WerewolfBeastRace
    if (dh) {
        if (auto* r = dh->LookupForm<RE::TESRace>(0x283A, "Dawnguard.esm")) f.beast.push_back(r);  // DLC1VampireBeastRace
    }
    spdlog::info("lens: vampire keyword {}, {} vampire / {} werewolf factions, {} beast races", f.vampireKw ? "found" : "MISSING",
                 f.vampire.size(), f.werewolf.size(), f.beast.size());
    return f;
}

// 1 vampire, 2 werewolf, 0 neither (or plainly one: in beast form)
int SecretKind(RE::Actor* a) {
    const auto& f = GetForms();
    auto* race = a->GetRace();
    for (auto* b : f.beast) {
        if (race == b) return 0;
    }
    if (f.vampireKw) {
        auto* base = a->GetActorBase();
        if ((base && base->HasKeyword(f.vampireKw)) || (race && race->HasKeyword(f.vampireKw))) return 1;
    }
    for (auto* x : f.vampire) {
        if (a->IsInFaction(x)) return 1;
    }
    for (auto* x : f.werewolf) {
        if (a->IsInFaction(x)) return 2;
    }
    return 0;
}

// ---- invisibility ----
bool IsInvisibility(RE::ActiveEffect* e) {
    auto* b = e ? e->GetBaseObject() : nullptr;
    return b && b->GetArchetype() == RE::EffectArchetypes::ArchetypeID::kInvisibility;
}

bool Tracked(RE::ActiveEffect* e) {
    for (auto& s : g_suspended) {
        if (s.effect == e) return true;
    }
    return false;
}

// Suspends the actor's running invisibility effects; returns how many.
int Reveal(RE::Actor* a) {
    auto* mt = a->AsMagicTarget();
    auto* list = mt ? mt->GetActiveEffectList() : nullptr;
    if (!list) return 0;
    int n = 0;
    for (auto* e : *list) {
        if (!IsInvisibility(e) || Tracked(e)) continue;
        if (e->flags.any(RE::ActiveEffect::Flag::kInactive, RE::ActiveEffect::Flag::kDispelled)) continue;
        e->Finish();
        e->flags.set(RE::ActiveEffect::Flag::kInactive);
        g_suspended.push_back({a->GetHandle(), e, e->usUniqueID, a->GetName()});
        ++n;
    }
    if (n) spdlog::info("lens: {} ({:08X}) seen through the Lens: invisibility off ({} effect{})", a->GetName(),
                        a->GetFormID(), n, n == 1 ? "" : "s");
    return n;
}

// Puts every suspended invisibility back (the Lens went off, saving, loading).
void Restore(const char* why) {
    if (g_suspended.empty()) return;
    int back = 0, gone = 0;
    for (auto& s : g_suspended) {
        auto ptr = s.actor.get();
        auto* a = ptr.get();
        auto* mt = a ? a->AsMagicTarget() : nullptr;
        auto* list = mt ? mt->GetActiveEffectList() : nullptr;
        RE::ActiveEffect* found = nullptr;
        if (list) {
            for (auto* e : *list) {
                if (e == s.effect && e->usUniqueID == s.id) {
                    found = e;
                    break;
                }
            }
        }
        // still ours to start again: in the list, still inactive (the engine didn't restart it) and not dispelled
        if (found && found->flags.all(RE::ActiveEffect::Flag::kInactive) &&
            !found->flags.all(RE::ActiveEffect::Flag::kDispelled)) {
            found->flags.reset(RE::ActiveEffect::Flag::kInactive);
            found->Start();
            ++back;
        } else {
            ++gone;
        }
    }
    spdlog::info("lens: {}: invisibility back on {} effect{} ({} ended meanwhile)", why, back, back == 1 ? "" : "s", gone);
    g_suspended.clear();
}

// ---- the scan ----
RE::NiPoint3 HeadPoint(RE::Actor* a) {
    if (auto* root = a->Get3D()) {
        if (auto* head = root->GetObjectByName("NPC Head [Head]")) {
            return head->world.translate + RE::NiPoint3{0.0f, 0.0f, 22.0f};
        }
    }
    return a->GetPosition() + RE::NiPoint3{0.0f, 0.0f, 125.0f * a->GetScale()};
}

void Scan(RE::PlayerCharacter* player) {
    auto* lists = RE::ProcessLists::GetSingleton();
    g_marks.clear();
    g_markActors.clear();
    if (!lists) return;
    const auto me = player->GetPosition();
    struct Secret { float d; RE::Actor* a; int kind; };
    std::vector<Secret> secrets;
    for (auto& handle : lists->highActorHandles) {
        auto ptr = handle.get();
        auto* a = ptr.get();
        if (!a || a == player || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded()) continue;
        const float d = a->GetPosition().GetDistance(me);
        if (d > kRange) continue;
        Reveal(a);
        const int kind = SecretKind(a);
        if (!kind) continue;
        secrets.push_back({d, a, kind});
        if (g_told.insert(a->GetFormID()).second) {
            const auto text = std::format("The Lens of Truth: {} is a {}!", a->GetName(), kind == 1 ? "vampire" : "werewolf");
            RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, false);
            spdlog::info("lens: {} ({:08X}) is a {} ({:.0f} u away)", a->GetName(), a->GetFormID(),
                         kind == 1 ? "vampire" : "werewolf", d);
        }
    }
    std::sort(secrets.begin(), secrets.end(), [](const Secret& x, const Secret& y) { return x.d < y.d; });
    for (auto& s : secrets) {
        g_marks.push_back({HeadPoint(s.a), s.kind});
        g_markActors.push_back(s.a->GetHandle());
    }
}

// Every frame between scans: the marks follow their actors' heads; gone ones drop out.
void FollowMarks() {
    for (std::size_t i = 0; i < g_marks.size();) {
        auto ptr = g_markActors[i].get();
        auto* a = ptr.get();
        if (!a || a->IsDead() || !a->Is3DLoaded()) {
            g_marks.erase(g_marks.begin() + static_cast<std::ptrdiff_t>(i));
            g_markActors.erase(g_markActors.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        g_marks[i].head = HeadPoint(a);
        ++i;
    }
}

void TurnOff(const char* why) {
    if (!g_active) return;
    g_active = false;
    Restore(why);
    g_marks.clear();
    g_markActors.clear();
    spdlog::info("lens: off on the Skyrim side ({})", why);
}

// SKSE messages: never saved with an effect suspended; a load drops the old world's effects.
void OnSaveOrLoad(const char* why) {
    Restore(why);
    g_marks.clear();
    g_markActors.clear();
    g_scanIn = 0.0f;  // the next frame scans (and suspends) again if the Lens is still on
    if (std::string_view(why) == "loading") {
        g_told.clear();
        g_active = false;
    }
}

void Drain(RE::PlayerCharacter* player) {
    auto* av = player->AsActorValueOwner();
    av->DamageActorValue(RE::ActorValue::kMagicka, std::min(kDrainUnits * ootmagic::kMagickaPerUnit,
                                                            av->GetActorValue(RE::ActorValue::kMagicka)));
    ootmagic::g_lastMagicka = av->GetActorValue(RE::ActorValue::kMagicka);
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    static auto last = Clock::now();
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;

    Guard();
    bool want = g_oot && g_engaged && loaded && player && !player->IsDead();
    if (!g_oot) g_empty = false;
    if (want) {
        auto* av = player->AsActorValueOwner();
        if (av->GetActorValue(RE::ActorValue::kMagicka) < 0.5f) {
            if (!g_empty) {
                g_empty = true;
                spdlog::info("lens: no magic left; the Lens shows nothing until the meter is refilled");
                ootmagic::Refuse("Not enough magic");
            }
            want = false;
        } else {
            g_empty = false;
        }
    }

    if (want && !g_active) {
        g_active = true;
        g_drain = 0.0f;
        g_scanIn = 0.0f;
        Drain(player);
        spdlog::info("lens: on on the Skyrim side");
    } else if (!want && g_active) {
        TurnOff(!g_oot ? "OoT put it away" : !g_engaged ? "not following" : g_empty ? "out of magic" : "not in game");
    }
    g_blend = std::clamp(g_blend + (g_active ? dt : -dt) / kFadeSeconds, 0.0f, 1.0f);
    if (!g_active) return;

    // the remake's drain
    g_drain += dt;
    if (g_drain >= kDrainSeconds) {
        g_drain -= kDrainSeconds;
        Drain(player);
    }

    g_scanIn -= dt;
    if (g_scanIn <= 0.0f) {
        g_scanIn = 0.2f;
        Scan(player);
    } else {
        FollowMarks();
    }
}

}  // namespace lenstruth
