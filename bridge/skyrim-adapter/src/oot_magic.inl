// OoT's magic in Skyrim (user, 2026-11-28: "magic meter is not being drained when using spells in game, could you also
// make the power function like how they do in oot exactly"; then chose: OoT's magic spells, and an OoT-style meter that
// never refills by itself). Included by plugin.cpp after ocarina.inl (inside the anonymous namespace); item_tools.inl
// calls in through itemtools::g_magic (set here on the first Tick).
//
// One meter: Skyrim's magicka, which the OoT HUD draws as OoT's magic meter. OoT's normal meter (MAGIC_NORMAL_METER,
// 48 units) is 100 magicka, so more magicka is like OoT's double magic: the same costs, more casts.
//   costs (zeldaret/oot z_player.c): sMagicSpellCosts Farore's Wind 12, Nayru's Love 24, Din's Fire 24 (table order =
//   sMagicSpellActorIds: Magic_Wind, Magic_Dark, Magic_Fire); sMagicArrowCosts fire 4, ice 4, light 8.
//   Not enough magic: the spell isn't cast (a magic arrow flies as a plain arrow, as in OoT), OoT's error sound.
//   No regeneration while following: whatever Skyrim's regen gives back each frame is taken away again; potions, the
//   scrub shop, resting (one big jump) still refill it.
//   Nayru's Love: Link takes no damage for 1200 OoT frames (z_magic_dark.c; 20 game frames/s = 60 s), inside the
//   remake's crystal (below); health lost meanwhile is given straight back.
//   Farore's Wind: dungeons only (Skyrim: an interior cell whose location is a dungeon / clearable). First use sets the
//   warp point (12 magic); later uses (free, as in OoT's Player_UseItem) ask "Return to the Warp Point / Dispel the
//   Warp Point / Exit" in the dialogue window. Return fades out, moves the player there, fades in. The point lasts this
//   game session.

namespace ootmagic {

constexpr float kMagickaPerUnit = 100.0f / 48.0f;
constexpr float kNayruSeconds = 60.0f;

int CostUnits(std::string_view rt) {
    if (rt == "FaroreWind") return 12;
    if (rt == "NayruLove" || rt == "DinFire") return 24;
    if (rt == "FireArrow" || rt == "IceArrow") return 4;
    if (rt == "LightArrow") return 8;
    return 0;
}

const char* SpellName(std::string_view rt) {
    if (rt == "FaroreWind") return "Farore's Wind";
    if (rt == "NayruLove") return "Nayru's Love";
    if (rt == "DinFire") return "Din's Fire";
    if (rt == "FireArrow") return "fire arrow";
    if (rt == "IceArrow") return "ice arrow";
    if (rt == "LightArrow") return "light arrow";
    return "?";
}

float g_lastMagicka = -1.0f;  // the regen block's reference (-1: not following)

void Refuse(const char* text) {
    ootocarina::Sound("ui_error", false);  // the remake's error sound
    RE::SendHUDMessage::ShowHUDMessage(text, nullptr, false);
}

// item_tools.inl, before an OoT spell or magic arrow takes effect: pays its cost, or refuses.
bool TrySpend(std::string_view rt) {
    auto* p = RE::PlayerCharacter::GetSingleton();
    const int units = CostUnits(rt);
    if (!p || units <= 0) return true;
    auto* av = p->AsActorValueOwner();
    const float cost = units * kMagickaPerUnit, have = av->GetActorValue(RE::ActorValue::kMagicka);
    if (have + 0.01f < cost) {
        Refuse("Not enough magic");
        spdlog::info("magic: {} refused ({:.0f} magicka, needs {:.0f} = {} OoT units)", SpellName(rt), have, cost, units);
        return false;
    }
    av->DamageActorValue(RE::ActorValue::kMagicka, cost);
    g_lastMagicka = av->GetActorValue(RE::ActorValue::kMagicka);
    spdlog::info("magic: {} for {} OoT units ({:.0f} magicka; {:.0f} left)", SpellName(rt), units, cost, g_lastMagicka);
    return true;
}

// ---- Din's Fire scales with Destruction (user, 2026-11-28: "din's fire should also scale with the destruction skill")
// x1 at the starting skill (15), x2 at 100, on with fortified skill past it; Skyrim's Augmented Flames perks add their
// fire bonus (+25% / +50%) on top, since Din's Fire is fire.
float DinScale(RE::PlayerCharacter* p) {
    if (!p) return 1.0f;
    const float skill = p->AsActorValueOwner()->GetActorValue(RE::ActorValue::kDestruction);
    float mult = std::max(0.5f, 1.0f + (skill - 15.0f) / 85.0f);
    float perk = 0.0f;
    for (const auto& [id, bonus] : {std::pair<RE::FormID, float>{0x581E7, 0.25f}, {0x10FCF8, 0.5f}}) {  // Augmented Flames 1/2
        auto* f = RE::TESForm::LookupByID<RE::BGSPerk>(id);
        if (f && f->GetName() && std::string_view(f->GetName()).find("Flames") != std::string_view::npos && p->HasPerk(f))
            perk = std::max(perk, bonus);
    }
    mult *= 1.0f + perk;
    spdlog::info("magic: Din's Fire x{:.2f} (Destruction {:.0f}{})", mult, skill,
                 perk > 0.0f ? std::format(", Augmented Flames +{:.0f}%", perk * 100.0f) : std::string());
    return mult;
}

// ---- Nayru's Love ----
// The look (user, 2026-11-28: "i dont want dragonhides look i want you to make an effect that looks like nayru's love"):
// the remake's crystal, an octahedron with its iridescent Nayru noise (meshes\oot\fx\nayru_love.nif,
// tools/export_nayru_nif.py), hung on Link's model root round his waist. It grows in, turns slowly with its noise
// drifting, and at the end does what OoT's Magic_Dark does: from frame 1100 of 1200 it pulses, from 1180 it flashes
// and fades.
Clock::time_point g_nayruStart{}, g_nayruUntil{};
float g_nayruHealth = -1.0f;
bool g_nayru = false;
RE::NiPointer<RE::NiNode> g_crystal;          // our node (the model under it)
RE::BSEffectShaderMaterial* g_crystalMat = nullptr;          // the edges (NayruLove_Crystal, additive)
RE::BSLightingShaderMaterialBase* g_glassMat = nullptr;      // the glass body (NayruLove_Glass, 2026-12-01)
bool g_crystalTried = false;

void DropCrystal() {
    if (g_crystal && g_crystal->parent) g_crystal->parent->DetachChild(g_crystal.get());
}

bool EnsureCrystal() {
    if (g_crystal) return true;
    if (g_crystalTried) return false;
    g_crystalTried = true;
    auto* model = LoadModelCopy("oot\\fx\\nayru_love.nif");
    if (!model) {
        spdlog::warn("magic: meshes\\oot\\fx\\nayru_love.nif not loaded; Nayru's Love has no look");
        return false;
    }
    auto* node = RE::NiNode::Create(1);
    node->name = "OoTNayruLove";
    node->AttachChild(model, true);
    g_crystal.reset(node);
    if (auto* obj = model->GetObjectByName("NayruLove_Crystal")) {
        if (auto* geo = obj->AsGeometry()) {
            if (auto* fx = netimmerse_cast<RE::BSEffectShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get())) {
                g_crystalMat = static_cast<RE::BSEffectShaderMaterial*>(fx->GetBaseMaterial());
            }
        }
    }
    if (auto* obj = model->GetObjectByName("NayruLove_Glass")) {
        if (auto* geo = obj->AsGeometry()) {
            if (auto* ls = netimmerse_cast<RE::BSLightingShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get())) {
                g_glassMat = static_cast<RE::BSLightingShaderMaterialBase*>(ls->material);
            }
        }
    }
    spdlog::info("magic: Nayru's Love crystal loaded (edges {}, glass {})", g_crystalMat ? "found" : "NOT found",
                 g_glassMat ? "found" : "NOT found");
    return true;
}

// Where it is and how it looks, t seconds in.
void PlaceCrystal(float t) {
    auto* root = g_link.root.get();
    if (!root || !g_crystal) {
        DropCrystal();
        return;
    }
    if (g_crystal->parent != root) {  // the first frame, or a new Link model (age switch)
        DropCrystal();
        root->AttachChild(g_crystal.get(), true);
    }
    // 2026-12-01 (user's photo of the remake: young Link in a diamond wider than he is tall, its top well over his head;
    // "it is a diamond"): built for the adult (tools/export_nayru_nif.py), a little smaller round young Link
    const float total = kNayruSeconds, k = g_linkChild ? 0.82f : 1.0f;
    const float grow = std::clamp(t / 0.35f, 0.0f, 1.0f);
    const float ease = 1.0f - (1.0f - grow) * (1.0f - grow);
    // OoT's Magic_Dark: 1100/1200 on it pulses, 1180/1200 on it flashes and fades
    float alpha = ease;
    const float u = t / total;
    if (u >= 1180.0f / 1200.0f) {
        const float f = (u - 1180.0f / 1200.0f) / (20.0f / 1200.0f);
        alpha = (std::fmod(t * 20.0f, 2.0f) < 1.0f ? 1.0f : 0.35f) * std::max(0.0f, 1.0f - f);
    } else if (u >= 1100.0f / 1200.0f) {
        alpha = 0.6f + 0.4f * (0.5f + 0.5f * std::cos(t * 6.2831853f * 3.0f));
    }
    const float spin = t * 0.9f;  // radians: a slow turn about Link's up axis (model Y)
    auto& l = g_crystal->local;
    const float c = std::cos(spin), sn = std::sin(spin);
    l.rotate.entry[0][0] = c;   l.rotate.entry[0][1] = 0.0f; l.rotate.entry[0][2] = sn;
    l.rotate.entry[1][0] = 0.0f; l.rotate.entry[1][1] = 1.0f; l.rotate.entry[1][2] = 0.0f;
    l.rotate.entry[2][0] = -sn; l.rotate.entry[2][1] = 0.0f; l.rotate.entry[2][2] = c;
    l.translate = {0.0f, (g_linkChild ? 0.65f : 0.95f) * kModelUnits, 0.0f};  // round his waist (model Y is up)
    l.scale = k * (0.35f + 0.65f * ease);
    if (g_crystalMat) {
        g_crystalMat->baseColor.alpha = alpha;
        // the edges are in their texture (export_nayru_nif.py, 2026-12-01): no scrolling
    }
    if (g_glassMat) {  // the glass fades with the edges; the remake's Nayru noise drifts over it
        g_glassMat->materialAlpha = alpha;
        g_glassMat->texCoordOffset[0].x = std::fmod(t * 0.04f, 1.0f);
        g_glassMat->texCoordOffset[0].y = std::fmod(t * 0.09f, 1.0f);
    }
    RE::NiUpdateData update{};
    g_crystal->Update(update);
}

void StartNayru(RE::PlayerCharacter* p) {
    const auto now = Clock::now();
    g_nayru = true;
    g_nayruStart = now;
    g_nayruUntil = now + std::chrono::milliseconds(static_cast<int>(kNayruSeconds * 1000.0f));
    g_nayruHealth = p->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    EnsureCrystal();
    PlaceCrystal(0.0f);
    spdlog::info("magic: Nayru's Love on for {:.0f} s (no damage)", kNayruSeconds);
}

void NayruTick(RE::PlayerCharacter* p) {
    if (!g_nayru) return;
    const auto now = Clock::now();
    auto* av = p->AsActorValueOwner();
    const float hp = av->GetActorValue(RE::ActorValue::kHealth);
    if (now >= g_nayruUntil || !g_engaged || p->IsDead()) {
        g_nayru = false;
        DropCrystal();
        spdlog::info("magic: Nayru's Love ended");
        return;
    }
    if (hp < g_nayruHealth) {
        av->RestoreActorValue(RE::ActorValue::kHealth, g_nayruHealth - hp);
        static int logged = 0;
        if (logged++ < 20) spdlog::info("magic: Nayru's Love took a hit of {:.1f} health", g_nayruHealth - hp);
    } else {
        g_nayruHealth = hp;  // healed meanwhile
    }
    PlaceCrystal(std::chrono::duration<float>(now - g_nayruStart).count());
}

// ---- Farore's Wind ----
// A persistent heading marker (XMarkerHeading) left where the warp point was set: the return is a MoveTo to it.
constexpr RE::FormID kXMarkerHeading = 0x34;
struct WarpPoint {
    bool set = false;
    RE::FormID cell = 0;
    RE::ObjectRefHandle marker;
    std::string where;
} g_warp;

void DropWarpPoint() {
    if (auto m = g_warp.marker.get()) {
        m->Disable();
        m->SetDelete(true);
    }
    g_warp = {};
}

std::atomic<bool> g_menuOpen{false};
std::atomic<int> g_nav{0}, g_picks{0}, g_backs{0};
std::atomic<float> g_stickY{0.0f};
int g_selected = 0;
bool g_stickHeld = false;
enum class Warp { kNone, kFadeOut, kMoved, kFadeIn } g_warpPhase = Warp::kNone;
Clock::time_point g_warpAt{};

bool DungeonCell(RE::TESObjectCELL* c) {
    if (!c || !c->IsInteriorCell()) return false;
    auto* loc = c->GetLocation();
    for (int depth = 0; loc && depth < 4; ++depth, loc = loc->parentLoc) {
        if (loc->HasKeywordString("LocTypeDungeon") || loc->HasKeywordString("LocTypeClearable")) return true;
    }
    return false;
}

void PublishMenu() {
    std::lock_guard lock(ootdialogue::g_mutex);
    auto& d = ootdialogue::g_snap;
    d.open = true;
    d.takeover = true;
    d.speaker.clear();
    if (d.lineSerial != 2000000) {  // own serial range (the shop uses 1000000+)
        d.lineSerial = 2000000;
        d.line = L"Farore's Wind";
        d.lineStartNs = NowNs();
    }
    d.topics = {L"Return to the Warp Point", L"Dispel the Warp Point", L"Exit"};
    d.selected = g_selected;
    d.topicsVisible = true;
    if (d.openNs == 0) d.openNs = NowNs();
}

void CloseMenu(const char* why) {
    if (!g_menuOpen.exchange(false)) return;
    {
        std::lock_guard lock(ootdialogue::g_mutex);
        ootdialogue::g_snap = {};
    }
    g_dialogueWanted = false;
    spdlog::info("magic: Farore's Wind menu closed ({})", why);
}

// item_tools.inl, RT with Farore's Wind on it.
void Farore(RE::PlayerCharacter* p) {
    if (!p || g_menuOpen.load() || g_warpPhase != Warp::kNone) return;
    auto* cell = p->GetParentCell();
    if (!DungeonCell(cell)) {
        Refuse("Farore's Wind can only be used in dungeons");
        spdlog::info("magic: Farore's Wind refused: {} isn't a dungeon", cell && cell->GetName() ? cell->GetName() : "here");
        return;
    }
    if (!g_warp.set) {
        auto* base = RE::TESForm::LookupByID<RE::TESBoundObject>(kXMarkerHeading);
        if (!base) {
            spdlog::warn("magic: Farore's Wind: no XMarkerHeading (0x34)");
            return;
        }
        if (!TrySpend("FaroreWind")) return;
        auto marker = p->PlaceObjectAtMe(base, true);
        if (!marker) {
            spdlog::warn("magic: Farore's Wind: the warp marker couldn't be placed");
            return;
        }
        g_warp.set = true;
        g_warp.cell = cell->GetFormID();
        g_warp.marker = marker->GetHandle();
        g_warp.where = cell->GetName() ? cell->GetName() : "";
        RE::SendHUDMessage::ShowHUDMessage("Warp Point set", nullptr, false);
        const auto at = p->GetPosition();
        spdlog::info("magic: Farore's Wind warp point set in {} ({:.0f}, {:.0f}, {:.0f})", g_warp.where, at.x, at.y, at.z);
        return;
    }
    if (ootdialogue::g_snap.open) return;  // a dialogue or the shop has the window
    g_selected = 0;
    g_nav = g_picks = g_backs = 0;
    g_stickHeld = false;
    g_menuOpen = true;
    g_dialogueWanted = true;
    PublishMenu();
    spdlog::info("magic: Farore's Wind menu (warp point in {})", g_warp.where);
}

bool WantsPad() { return g_menuOpen.load() || g_warpPhase != Warp::kNone; }

// From InputSink: every pad event while the menu is up is the menu's.
bool OnInput(RE::InputEvent* e) {
    if (!g_menuOpen.load() || e->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
    if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick) {
        auto* t = static_cast<RE::ThumbstickEvent*>(e);
        if (t->IsLeft()) g_stickY = t->yValue;
        return true;
    }
    if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) return true;
    const auto* b = e->AsButtonEvent();
    if (!b || !b->IsDown()) return true;
    switch (b->GetIDCode()) {
        case 0x1: --g_nav; break;        // d-pad up
        case 0x2: ++g_nav; break;        // down
        case 0x1000: ++g_picks; break;   // A
        case 0x2000: ++g_backs; break;   // B
        default: break;
    }
    return true;
}

void MenuTick(RE::PlayerCharacter* p, bool loaded) {
    if (!g_menuOpen.load()) return;
    if (!p || !loaded || !g_engaged || SkyrimMenuWantsPad()) {
        CloseMenu(!g_engaged ? "follow off" : "game paused / menu");
        return;
    }
    const float sy = g_stickY.load();
    if (std::abs(sy) > 0.6f) {
        if (!g_stickHeld) g_nav += sy > 0 ? -1 : 1;
        g_stickHeld = true;
    } else if (std::abs(sy) < 0.3f) {
        g_stickHeld = false;
    }
    if (const int dn = g_nav.exchange(0)) g_selected = ((g_selected + dn) % 3 + 3) % 3;
    if (g_backs.exchange(0) > 0) {
        CloseMenu("exit");
        return;
    }
    if (g_picks.exchange(0) > 0) {
        if (g_selected == 0) {
            CloseMenu("return");
            if (g_ageSwap.stage == 0) {
                g_warpPhase = Warp::kFadeOut;
                g_warpAt = Clock::now();
                spdlog::info("magic: Farore's Wind: returning to the warp point in {}", g_warp.where);
            }
        } else if (g_selected == 1) {
            DropWarpPoint();
            CloseMenu("dispel");
            RE::SendHUDMessage::ShowHUDMessage("Warp Point dispelled", nullptr, false);
        } else {
            CloseMenu("exit");
        }
        return;
    }
    PublishMenu();
    g_dialogueWanted = true;  // every frame, as the shop does (ootdialogue::Tick drops it when Skyrim has no dialogue)
}

// The return: 0.4 s fade out, the move, black until the player is there (0.6 s at least), 0.4 s fade in.
void WarpTick(RE::PlayerCharacter* p) {
    if (g_warpPhase == Warp::kNone) return;
    const float t = std::chrono::duration<float>(Clock::now() - g_warpAt).count();
    if (g_ageSwap.stage != 0) return;  // the age switch owns the black meanwhile
    if (g_warpPhase == Warp::kFadeOut) {
        g_screenBlack = std::clamp(t / 0.4f, 0.0f, 1.0f);
        if (t < 0.4f) return;
        auto marker = g_warp.marker.get();
        if (!p || !marker) {
            spdlog::warn("magic: Farore's Wind: the warp marker is gone");
            g_warp = {};
        } else {
            p->MoveTo(marker.get());
        }
        g_warpPhase = Warp::kMoved;
        g_warpAt = Clock::now();
        return;
    }
    if (g_warpPhase == Warp::kMoved) {
        g_screenBlack = 1.0f;
        const bool there = p && p->Get3D(false) && p->GetParentCell() && p->GetParentCell()->GetFormID() == g_warp.cell;
        if ((t < 0.6f || !there) && t < 5.0f) return;
        g_warpPhase = Warp::kFadeIn;
        g_warpAt = Clock::now();
        spdlog::info("magic: Farore's Wind: arrived{}", there ? "" : " (not seen in the cell after 5 s)");
        return;
    }
    g_screenBlack = 1.0f - std::clamp(t / 0.4f, 0.0f, 1.0f);
    if (t >= 0.4f) {
        g_screenBlack = 0.0f;
        g_warpPhase = Warp::kNone;
    }
}

// ---- the meter: no regeneration while following ----
void RegenTick(RE::PlayerCharacter* p, bool loaded, float dt) {
    if (!p || !loaded || !g_engaged || p->IsDead()) {
        g_lastMagicka = -1.0f;
        return;
    }
    auto* av = p->AsActorValueOwner();
    float cur = av->GetActorValue(RE::ActorValue::kMagicka);
    const float max = p->GetActorValueMax(RE::ActorValue::kMagicka);
    if (g_lastMagicka >= 0.0f && cur > g_lastMagicka) {
        const float up = cur - g_lastMagicka;
        // Skyrim's regen is a few percent of the max per second (3% base, more with gear/perks); a potion, the shop
        // or a rest gives much more at once and is let through
        const float regenCap = max * 0.15f * std::max(dt, 1.0f / 240.0f) + 0.05f;
        if (up <= regenCap) {
            av->DamageActorValue(RE::ActorValue::kMagicka, up);
            cur = g_lastMagicka;
        } else {
            spdlog::info("magic: meter refilled by {:.0f} (potion / shop / rest)", up);
        }
    }
    g_lastMagicka = cur;
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    if (!itemtools::g_magic.trySpend) {
        itemtools::g_magic.trySpend = [](std::string_view rt) { return TrySpend(rt); };
        itemtools::g_magic.nayru = [](RE::PlayerCharacter* p) { StartNayru(p); };
        itemtools::g_magic.farore = [](RE::PlayerCharacter* p) { Farore(p); };
        itemtools::g_magic.dinScale = [](RE::PlayerCharacter* p) { return DinScale(p); };
    }
    static auto last = Clock::now();
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    RegenTick(player, loaded, dt);
    if (player && loaded) NayruTick(player);
    MenuTick(player, loaded);
    WarpTick(player);
}

}  // namespace ootmagic
