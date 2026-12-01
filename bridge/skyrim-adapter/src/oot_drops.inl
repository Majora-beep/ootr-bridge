// OoT-style drops from broken things, and no health regeneration (user, 2026-11-28: "ive added the mod destructible
// skyrim, i was thinking you can add oot style item drops depending on what is destroyed, so i can also find stuff
// like ammo, hearts and magic bottles, i also want to remove the health regen in skyrim"; then: "remember the ammo
// tables should change slightly depending on if you're adult or child link"). Included by plugin.cpp inside its
// anonymous namespace after oot_magic.inl (needs itemmenu::, itemmodels::, ootshop::, ootmagic::, g_link, g_hearts).
//
// Breaking: Destructible Skyrim (and vanilla destructibles) break through the engine's destruction stages; its
// objects have one stage, so the destruction-stage event that goes from 0 to 1 (the base's stage count) is the break.
// What broke is read from the base object's model path (pot / urn, barrel, chair / table / shelf, firewood, candle /
// lantern, anything else), so any mod's destructibles get a table. Within kNear of the player, once per object per 5 s.
// A container that had something in it (counted in the event, before Destructible Skyrim's script empties it) drops its
// own contents, not a table roll (2026-11-29). OoT Link's swings break things through smash.inl.
//
// The tables (designed after OoT's: pots give the most, furniture little; "flexible" is OoT's ITEM00_FLEXIBLE rule from
// Item_DropCollectibleRandom - what Link needs most: a heart at 5 hearts or fewer, magic when the meter is low, ammo
// he is short of (under 6), a red rupee when he has under 11, else nothing). "Ammo" depends on Link's age, as OoT's
// does: child Link finds Deku Seeds (with the slingshot), Deku Nuts, Deku Sticks and bombs; adult Link arrows (with the
// bow), Deku Nuts and bombs - only what he owns (the reader's item block), else a green rupee.
//
// The pickups are the remake's own models (tools/export_drop_nifs.py: drop_*.nif), popped up from the break, landing,
// spinning (rupees and ammo), blinking for their last 3 s of 15, collected by walking into them, with the remake's
// sounds (tools/make_drop_sounds.py). Hung under Link's root like the hookshot's parts (placed in the world each frame),
// so they show while following - drops only come then.
//   rupees: Skyrim gold (green 1, blue 5, red 20; the HUD's rupee counter is the gold)
//   recovery heart: one heart of Skyrim health (max health / OoT heart containers, as the hearts HUD draws it)
//   magic jars: small 24, large 48 OoT magic units (OoT's ITEM_MAGIC_SMALL / _LARGE; 48 = 100 magicka, oot_magic.inl)
//   ammo: OoT's counts through the reader (itemmenu::RequestAddCount, one request at a time, clamped to Link's bag
//         there): arrows 5 (also 5 Skyrim arrows, the ones used while following), seeds 5, nuts 5, bombs 5, stick 1
//
// Defeated enemies (2026-11-29) drop from their own tables, one per Link's age. All drops (breaks, grass, enemies) are
// weighted by what Link needs: a pickup he has all of (full health, full magic, a full bag, ammo he doesn't own or
// can't use) never drops, and the less he needs, the fewer drops (Need).
//
// No health regeneration while following (like the magic meter, oot_magic.inl RegenTick): each frame, an increase no
// bigger than Skyrim's own regen for that frame (max x HealRate% x HealRateMult%, x1.5) is taken back. Hearts, potions,
// healing spells and resting give more at once and stay.

namespace ootdrops {

// RE::TESDestructionStageChangedEvent is only declared in CommonLib; its fields (as the game sends them).
struct DestructionEvent {
    RE::TESObjectREFR* target;
    std::uint32_t oldStage;
    std::uint32_t newStage;
};

// kItem: a Skyrim item (a cut plant's crop, grass_cut.inl) shown with its own model - SpawnItem
// kScrubSeed: the Business Scrub's seed (user, 2026-11-29: "are business scrub seeds in the loot table? i cant seem to
// find any" -> "Yes, add them"): rare, only once Link owns the seed item in OoT (its count is what summons the shop),
// +1 to OoT's count through the reader (stock ScrubBusinessSeed, cap 99), the remake's own model
enum Kind { kGreen, kBlue, kRed, kHeart, kMagicSmall, kMagicLarge, kArrows, kSeeds, kNuts, kStick, kBombs, kScrubSeed, kItem, kKinds };
struct KindInfo {
    const char* nif;
    const char* name;
    const char* stock;  // itemmenu::RequestAddCount name ("" none)
    int count;          // rupees / ammo given
    bool spin;
    float hover;        // above the ground when landed, units
};
const KindInfo kInfo[kKinds] = {
    {"oot\\items\\drop_rupee_green.nif", "green rupee", "", 1, true, 6.0f},
    {"oot\\items\\drop_rupee_blue.nif", "blue rupee", "", 5, true, 6.0f},
    {"oot\\items\\drop_rupee_red.nif", "red rupee", "", 20, true, 6.0f},
    {"oot\\items\\drop_heart.nif", "recovery heart", "", 0, true, 10.0f},
    {"oot\\items\\drop_magic_small.nif", "small magic jar", "", 24, false, 1.0f},
    {"oot\\items\\drop_magic_large.nif", "large magic jar", "", 48, false, 1.0f},
    {"oot\\items\\drop_arrows.nif", "arrows", "Arrow", 5, true, 4.0f},
    {"oot\\items\\drop_seeds.nif", "Deku Seeds", "DekuSeed", 5, true, 4.0f},
    {"oot\\items\\drop_nut.nif", "Deku Nuts", "DekuNut", 5, true, 2.0f},
    {"oot\\items\\drop_stick.nif", "Deku Stick", "DekuStick", 1, true, 3.0f},
    {"oot\\items\\drop_bomb.nif", "bombs", "Bomb", 5, false, 1.0f},
    {"oot\\items\\drop_scrub_seed.nif", "Business Scrub seed", "ScrubBusinessSeed", 1, true, 2.0f},
    {"", "item", "", 1, true, 3.0f},  // model, name, count and hover per drop (SpawnItem)
};

constexpr float kNear = 1500.0f;      // breaks this close to the player drop something
// No time limit (user, 2026-11-29: "pickups should not have an expiry time if not picked up, only despawn a pickup if
// the player leaves the area"): a pickup stays until it is collected or Link leaves its area - another interior cell,
// another worldspace, or kLeaveDistance away - or another game is loaded. Follow off, death or Link's model being
// rebuilt (an age switch) only hide it: its node comes back with the model (EnsureNode). Was: 15 s (crops 30 s), the
// last 3 s blinking.
constexpr float kLeaveDistance = 6000.0f;  // units (~85 m)
constexpr float kReach = 60.0f;       // collected within this (horizontal), units
constexpr float kGravity = 900.0f;    // units/s^2
constexpr float kPop = 220.0f;        // up out of the break, units/s

// ---- the break, from the event (game thread) to Tick ----
struct Broken {
    RE::NiPoint3 pos;
    std::string model;
    RE::FormID ref = 0, base = 0;
    std::uint32_t oldStage = 0, newStage = 0;
    int stages = -1;
    int contents = 0;  // a container's items when it broke (2026-11-29: those drop instead of a table roll)
};
std::mutex g_mutex;
std::deque<Broken> g_broken;

class Sink : public RE::BSTEventSink<RE::TESDestructionStageChangedEvent> {
public:
    static Sink* Get() {
        static Sink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDestructionStageChangedEvent* ev,
                                          RE::BSTEventSource<RE::TESDestructionStageChangedEvent>*) override {
        const auto* e = reinterpret_cast<const DestructionEvent*>(ev);
        if (!e || !e->target) return RE::BSEventNotifyControl::kContinue;
        Broken b;
        auto* ref = e->target;
        b.pos = ref->GetPosition();
        b.ref = ref->GetFormID();
        b.oldStage = e->oldStage;
        b.newStage = e->newStage;
        if (auto* base = ref->GetBaseObject()) {
            b.base = base->GetFormID();
            if (auto* m = base->As<RE::TESModel>(); m && m->GetModel()) b.model = m->GetModel();
            if (auto* d = base->As<RE::BGSDestructibleObjectForm>(); d && d->data) b.stages = d->data->numStages;
            // a container's contents, counted now: the event comes before Destructible Skyrim's script empties it
            // (its OnDestructionStageChanged runs later in Papyrus and spills them on the ground)
            if (base->Is(RE::FormType::Container)) {
                for (const auto& [obj, n] : ref->GetInventoryCounts()) {
                    if (obj && n > 0) b.contents += n;
                }
            }
        }
        std::lock_guard lock(g_mutex);
        if (g_broken.size() < 32) g_broken.push_back(std::move(b));
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- what broke, and what it drops ----
// kGrass / kLandGrass: grass cut by the sword (grass_cut.inl), not breaks
enum Source { kPot, kBarrel, kFurniture, kFirewood, kCandle, kOther, kGrass, kLandGrass };
const char* SourceName(Source s) {
    static const char* n[] = {"pot", "barrel", "furniture", "firewood", "candle", "other", "grass", "land grass"};
    return n[s];
}
Source Classify(std::string model) {
    std::transform(model.begin(), model.end(), model.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto has = [&](const char* w) { return model.find(w) != std::string::npos; };
    if (has("pot") || has("urn") || has("vase") || has("jug")) return kPot;
    if (has("barrel") || has("crate") || has("sack") || has("basket")) return kBarrel;
    if (has("firewood") || has("woodpile") || has("log")) return kFirewood;
    if (has("candle") || has("lantern")) return kCandle;
    if (has("chair") || has("stool") || has("bench") || has("table") || has("shelf") || has("nightstand") ||
        has("door"))
        return kFurniture;
    return kOther;
}

enum Pick { pNothing, pFlexible, pGreen, pBlue, pRed, pHeart, pMagicSmall, pAmmo, pWood, pScrubSeed };
struct Entry {
    Pick pick;
    int weight;
};
const std::vector<Entry>& Table(Source s) {
    // pScrubSeed: the Business Scrub's seed, ~2% of pots, ~1% of barrels / crates / sacks and of cut plants
    static const std::vector<Entry> pot{{pNothing, 30}, {pFlexible, 25}, {pGreen, 20}, {pBlue, 8}, {pHeart, 7}, {pAmmo, 8}, {pMagicSmall, 2}, {pScrubSeed, 2}};
    static const std::vector<Entry> barrel{{pNothing, 40}, {pFlexible, 20}, {pGreen, 20}, {pBlue, 8}, {pAmmo, 8}, {pHeart, 4}, {pScrubSeed, 1}};
    static const std::vector<Entry> furniture{{pNothing, 65}, {pFlexible, 15}, {pGreen, 12}, {pAmmo, 5}, {pBlue, 3}};
    static const std::vector<Entry> firewood{{pNothing, 50}, {pWood, 25}, {pFlexible, 15}, {pGreen, 10}};
    static const std::vector<Entry> candle{{pNothing, 75}, {pGreen, 15}, {pFlexible, 10}};
    static const std::vector<Entry> other{{pNothing, 60}, {pFlexible, 20}, {pGreen, 15}, {pAmmo, 5}};
    // grass (user, 2026-11-29: "cut grass ... chance to uncover pickups like hearts"): a placed plant cut is OoT's bush
    // (about one in two gives something, hearts among the most common); the ground's own grass, cut 2 m at a time
    // anywhere in Skyrim's fields, rarely
    static const std::vector<Entry> grass{{pNothing, 50}, {pFlexible, 18}, {pGreen, 17}, {pHeart, 8}, {pAmmo, 4}, {pBlue, 3}, {pScrubSeed, 1}};
    static const std::vector<Entry> landGrass{{pNothing, 84}, {pFlexible, 7}, {pGreen, 6}, {pHeart, 3}};
    switch (s) {
        case kPot: return pot;
        case kBarrel: return barrel;
        case kFurniture: return furniture;
        case kFirewood: return firewood;
        case kCandle: return candle;
        case kGrass: return grass;
        case kLandGrass: return landGrass;
        default: return other;
    }
}

std::mt19937& Rng() {
    static std::mt19937 r{std::random_device{}()};
    return r;
}
int Roll(int total) { return std::uniform_int_distribution<int>(0, total - 1)(Rng()); }

// Link's items as the reader publishes them (owned, count); valid=false when OoT isn't running.
struct Have {
    bool valid = false, slingshot = false, bow = false, bombs = false, nuts = false, sticks = false;
    int seedCount = 0, arrowCount = 0, bombCount = 0, nutCount = 0, stickCount = 0;
    // bag capacities (ItemSlot.capacity; 0 = unknown: a reader from before 2026-11-29)
    int seedCap = 0, arrowCap = 0, bombCap = 0, nutCap = 0, stickCap = 0;
    int skyArrows = 0;  // Skyrim arrows of the pickup's type (RestoreArrow) carried: they top out at kMaxArrows
    bool scrubSeed = false;  // the Business Scrub's seed owned (IsGet), and how many
    int scrubSeedCount = 0;
};

// ---- the arrows a pickup gives (user, 2026-11-29: "max arrows should be 50 and when you pick up arrows it should
// restored whatever your last equipped arrow was, if assuming you dont find a magical type arrow") ----
// The last plain arrow the player had equipped (watched every frame in Tick); a magical one (its projectile explodes:
// fire / ice / shock / Auriel's arrows and the like), a bolt or a non-playable one is never what a pickup gives, so
// the last plain arrow before it stays. None seen yet: the equipped one if plain, else Iron Arrows.
constexpr int kMaxArrows = 50;
RE::FormID g_lastArrow = 0;
bool PlainArrow(RE::TESAmmo* a) {
    if (!a || a->IsBolt()) return false;
    const auto& d = a->GetRuntimeData().data;
    if (d.flags.any(RE::AMMO_DATA::Flag::kNonPlayable)) return false;
    return !(d.projectile && d.projectile->data.explosionType);
}
void WatchArrow(RE::PlayerCharacter* p) {
    auto* cur = p ? p->GetCurrentAmmo() : nullptr;
    if (!PlainArrow(cur) || cur->GetFormID() == g_lastArrow) return;
    g_lastArrow = cur->GetFormID();
    spdlog::info("drops: arrow pickups now give {} ({:08X})", cur->GetName(), g_lastArrow);
}
RE::TESAmmo* RestoreArrow(RE::PlayerCharacter* p) {
    if (auto* a = g_lastArrow ? RE::TESForm::LookupByID<RE::TESAmmo>(g_lastArrow) : nullptr; PlainArrow(a)) return a;
    if (auto* cur = p->GetCurrentAmmo(); PlainArrow(cur)) return cur;
    return RE::TESForm::LookupByID<RE::TESAmmo>(0x1397D);  // Iron Arrow
}
Have ReadHave(RE::PlayerCharacter* p) {
    Have h;
    if (auto* a = p ? RestoreArrow(p) : nullptr) h.skyArrows = itemtools::InvCount(p, a);
    static ootbridge::ItemsBlock snap{};
    if (!itemmenu::Snapshot(snap)) return h;
    h.valid = true;
    for (std::uint32_t i = 0; i < snap.slotCount && i < ootbridge::kMaxItemSlots; ++i) {
        const auto& s = snap.slots[i];
        const std::string_view v(s.value, strnlen(s.value, sizeof(s.value)));
        const bool owned = s.owned != 0;
        if (v == "SlingShot") { h.slingshot = owned; h.seedCount = s.count; h.seedCap = s.capacity; }
        else if (v == "Bow") { h.bow = owned; h.arrowCount = s.count; h.arrowCap = s.capacity; }
        else if (v == "Bomb") { h.bombs = owned; h.bombCount = s.count; h.bombCap = s.capacity; }
        else if (v == "DekuNut") { h.nuts = owned; h.nutCount = s.count; h.nutCap = s.capacity; }
        else if (v == "DekuStick") { h.sticks = owned; h.stickCount = s.count; h.stickCap = s.capacity; }
        else if (v == "ScrubBusinessSeed") { h.scrubSeed = owned; h.scrubSeedCount = s.count; }
    }
    return h;
}

// How much Link needs a pickup (all drops: breaks, grass, enemies; user, 2026-11-29): 0 = not at all (it never drops), ~0.3-0.4 = a little, 2 = he is (nearly) out.
float Need(RE::PlayerCharacter* p, const Have& h, bool child, int kind) {
    auto* av = p->AsActorValueOwner();
    auto missing = [](float cur, float max) { return max > 0.0f ? std::clamp(1.0f - cur / max, 0.0f, 1.0f) : 0.0f; };
    // ammo: owned (OoT's data), usable at this age, and the bag not full (capacity from the reader, else OoT's
    // smallest bag)
    auto ammo = [&](bool owned, int count, int cap, int smallest) {
        if (!owned) return 0.0f;
        if (cap <= 0) cap = smallest;
        const float need = missing(static_cast<float>(count), static_cast<float>(cap));
        return need <= 0.0f ? 0.0f : 0.3f + 1.7f * need;
    };
    switch (kind) {
        case kGreen:
        case kBlue:
        case kRed: return 1.0f;
        case kHeart: {
            const float need = missing(av->GetActorValue(RE::ActorValue::kHealth), p->GetActorValueMax(RE::ActorValue::kHealth));
            return need < 0.01f ? 0.0f : 0.4f + 1.6f * need;
        }
        case kMagicSmall:
        case kMagicLarge: {
            const float need = missing(av->GetActorValue(RE::ActorValue::kMagicka), p->GetActorValueMax(RE::ActorValue::kMagicka));
            if (need < 0.01f || (kind == kMagicLarge && need < 0.25f)) return 0.0f;  // a large jar only for a low meter
            return 0.4f + 1.6f * need;
        }
        case kArrows:  // Skyrim's arrows (the ones shot while following; OoT's count is kept up by the reader) vs 50
            if (child) return 0.0f;
            return ammo(!h.valid || h.bow, h.skyArrows, kMaxArrows, kMaxArrows);
        case kSeeds: return child && h.valid ? ammo(h.slingshot, h.seedCount, h.seedCap, 30) : 0.0f;
        case kStick: return child && h.valid ? ammo(h.sticks, h.stickCount, h.stickCap, 10) : 0.0f;
        case kNuts: return h.valid ? ammo(h.nuts, h.nutCount, h.nutCap, 20) : 0.0f;
        case kBombs: return h.valid ? ammo(h.bombs, h.bombCount, h.bombCap, 20) : 0.0f;
        case kScrubSeed: {  // a rare treat, not a refill: the same chance however many he has, none once at 99
            static bool told = false;
            if (h.valid && !h.scrubSeed && !told) {
                told = true;
                spdlog::info("drops: no Business Scrub seeds yet - Link doesn't have the seed item in OoT");
            }
            return h.valid && h.scrubSeed && h.scrubSeedCount < 99 ? 1.0f : 0.0f;
        }
        default: return 0.0f;
    }
}

// Ammo by Link's age (user, 2026-11-28): only what he owns, weighted by how empty each bag is (2026-11-29). Owns none
// for his age: a green rupee, as before; all his bags full: nothing.
int AmmoFor(RE::PlayerCharacter* p, const Have& h, bool child) {
    struct Opt {
        int kind;
        bool owned;
        float weight;
    };
    std::vector<Opt> opts;
    if (child) {
        opts = {{kSeeds, h.valid && h.slingshot, 40}, {kNuts, h.valid && h.nuts, 25}, {kStick, h.valid && h.sticks, 20},
                {kBombs, h.valid && h.bombs, 15}};
    } else {
        opts = {{kArrows, !h.valid || h.bow, 50}, {kNuts, h.valid && h.nuts, 20}, {kBombs, h.valid && h.bombs, 30}};
    }
    bool any = false;
    float total = 0.0f;
    for (auto& o : opts) {
        any = any || o.owned;
        o.weight = o.owned ? o.weight * Need(p, h, child, o.kind) : 0.0f;
        total += o.weight;
    }
    if (!any) return kGreen;
    if (total <= 0.0f) return -1;
    float r = std::uniform_real_distribution<float>(0.0f, total)(Rng());
    for (auto& o : opts) {
        if (r < o.weight) return o.kind;
        r -= o.weight;
    }
    return -1;
}

float HealthPerHeart(RE::PlayerCharacter* p) {
    const float max = p->GetActorValueMax(RE::ActorValue::kHealth);
    int hearts = g_hearts.containers.load();
    if (hearts <= 0) hearts = 3;
    return max / static_cast<float>(hearts);
}

// OoT's ITEM00_FLEXIBLE (Item_DropCollectibleRandom): what Link needs most, or nothing.
int Flexible(RE::PlayerCharacter* p, const Have& h, bool child) {
    auto* av = p->AsActorValueOwner();
    const float hp = av->GetActorValue(RE::ActorValue::kHealth);
    if (hp <= 5.0f * HealthPerHeart(p) && hp < p->GetActorValueMax(RE::ActorValue::kHealth) * 0.99f) return kHeart;
    const float mp = av->GetActorValue(RE::ActorValue::kMagicka);
    const float mpMax = p->GetActorValueMax(RE::ActorValue::kMagicka);
    if (mpMax > 0.0f && mp < mpMax * 0.25f) return kMagicLarge;
    if (mpMax > 0.0f && mp < mpMax * 0.5f) return kMagicSmall;
    if (h.valid) {
        if (child && h.slingshot && h.seedCount < 6) return kSeeds;
        if (!child && h.bow && h.skyArrows < 6) return kArrows;
        if (h.bombs && h.bombCount < 6) return kBombs;
    }
    if (p->GetGoldAmount() < 11) return kRed;
    return -1;
}

int Choose(RE::PlayerCharacter* p, Source src) {
    const bool child = g_linkChild;
    const Have h = ReadHave(p);
    const auto& t = Table(src);
    // weighted by need (2026-11-29, as the enemy drops): hearts / magic / firewood's ammo x Need (0 when full, up to 2
    // when nearly out); "nothing" keeps its weight, so the less Link needs, the fewer drops. Flexible already gives only
    // what he needs; ammo is weighted per bag in AmmoFor.
    auto weight = [&](const Entry& e) {
        float w = static_cast<float>(e.weight);
        switch (e.pick) {
            case pHeart: return w * Need(p, h, child, kHeart);
            case pMagicSmall: return w * Need(p, h, child, kMagicSmall);
            case pScrubSeed: return w * Need(p, h, child, kScrubSeed);
            case pWood:
                if (child) return h.valid && h.sticks ? w * Need(p, h, child, kStick) : w;  // no sticks: a green rupee
                return (!h.valid || h.bow) ? w * Need(p, h, child, kArrows) : w;  // no bow: a green rupee
            default: return w;
        }
    };
    float total = 0.0f;
    for (auto& e : t) total += weight(e);
    float r = std::uniform_real_distribution<float>(0.0f, std::max(total, 1e-3f))(Rng());
    Pick pick = pNothing;
    for (auto& e : t) {
        const float w = weight(e);
        if (r < w) { pick = e.pick; break; }
        r -= w;
    }
    switch (pick) {
        case pFlexible: return Flexible(p, h, child);
        case pGreen: return kGreen;
        case pBlue: return kBlue;
        case pRed: return kRed;
        case pHeart: return kHeart;
        case pMagicSmall: return kMagicSmall;
        case pScrubSeed: return kScrubSeed;
        case pAmmo: return AmmoFor(p, h, child);  // unlimited: the reader puts it on Link's real count (its ledger)
        case pWood:  // firewood: Deku Sticks for child Link, arrows for adult Link (if he can use them)
            if (child) return (h.valid && h.sticks) ? kStick : kGreen;
            return (!h.valid || h.bow) ? kArrows : kGreen;
        default: return -1;
    }
}

// ---- defeated enemies (user, 2026-11-29: "a defeated enemy has a chance to drop an oot based pickups, the drop chance
// should be weighted by your inventory (hearts wont drop if you have full hearts, magic bottles wont drop if you have
// full magic ect.)"; then: "the tables should also be slightly different for adult link and child link") ----
// One table per age; each pickup's weight is its base weight times how much Link needs it (Need): 0 when he has
// all he can carry (full health, full magic, a full bag, ammo he doesn't own or can't use at his age), up to about
// twice the base when he is nearly out. "Nothing" keeps its weight, so the less Link needs, the fewer drops (rupees
// always can: Skyrim's gold has no wallet limit). Child Link: Deku Seeds, Sticks and Nuts, a few more hearts and green
// rupees; adult Link: arrows and bombs, more blue / red rupees and magic. Tougher enemies (Skyrim level at or above the
// player's) drop more often; a dragon always drops three.
struct EnemyCfg {
    bool on = true;
    float rate = 1.0f;     // EnemyDropRate: x the chance of a drop (1 = about one kill in two at average need)
    float range = 4096.0f; // EnemyDropRange: kills this close to the player drop (units; a bow reaches far)
    bool loaded = false;
} g_enemy;

void LoadEnemySettings() {
    g_enemy.loaded = true;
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
            if (key == "EnemyDrops") g_enemy.on = std::stoi(value) != 0;
            if (key == "EnemyDropRate") g_enemy.rate = std::clamp(std::stof(value), 0.0f, 10.0f);
            if (key == "EnemyDropRange") g_enemy.range = std::clamp(std::stof(value), 200.0f, 20000.0f);
        } catch (...) {
        }
    }
    spdlog::info("drops: EnemyDrops={} rate {:.2f} range {:.0f}", g_enemy.on, g_enemy.rate, g_enemy.range);
}

struct EnemyEntry {
    int kind;
    int child, adult;  // base weights by Link's age
};
const EnemyEntry kEnemyTable[] = {
    {kGreen, 30, 24},     {kBlue, 8, 12},      {kRed, 1, 3},     {kHeart, 24, 20}, {kMagicSmall, 6, 9},
    {kMagicLarge, 2, 4},  {kArrows, 0, 18},    {kSeeds, 14, 0},  {kNuts, 10, 5},   {kStick, 8, 0},
    {kBombs, 4, 10},      {kScrubSeed, 2, 2},  // ~1% of kills
};
constexpr float kEnemyNothing = 90.0f;  // vs ~105 of pickups at their base weights

// One pick from the age's table (-1 nothing). nothingScale: x the "nothing" weight (0 = always something).
int ChooseEnemy(RE::PlayerCharacter* p, float nothingScale) {
    const bool child = g_linkChild;
    const Have h = ReadHave(p);
    float w[kKinds] = {};
    float total = 0.0f;
    for (const auto& e : kEnemyTable) {
        const float base = static_cast<float>(child ? e.child : e.adult);
        w[e.kind] = base > 0.0f ? base * Need(p, h, child, e.kind) : 0.0f;
        total += w[e.kind];
    }
    const float nothing = g_enemy.rate > 0.0f ? kEnemyNothing * nothingScale / g_enemy.rate : 0.0f;
    if (g_enemy.rate <= 0.0f || total + nothing <= 0.0f) return -1;
    float r = std::uniform_real_distribution<float>(0.0f, total + nothing)(Rng());
    for (int k = 0; k < kKinds; ++k) {
        if (r < w[k]) return k;
        r -= w[k];
    }
    return -1;
}

// ---- the kill, from the event to Tick ----
struct Killed {
    RE::NiPoint3 pos;
    RE::FormID ref = 0;
    std::string name;
    bool dragon = false, tough = false;
};
std::deque<Killed> g_killed;

class DeathSink : public RE::BSTEventSink<RE::TESDeathEvent> {
public:
    static DeathSink* Get() {
        static DeathSink s;
        return &s;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* ev, RE::BSTEventSource<RE::TESDeathEvent>*) override {
        if (!ev || !ev->actorDying) return RE::BSEventNotifyControl::kContinue;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* dying = ev->actorDying->As<RE::Actor>();
        if (!player || !dying || dying == player || dying->IsPlayerTeammate() || dying->IsSummoned())
            return RE::BSEventNotifyControl::kContinue;
        // defeated: by the player or his side (followers, summons), or an enemy of his killed by anything
        auto* killer = ev->actorKiller ? ev->actorKiller->As<RE::Actor>() : nullptr;
        const bool bySide = killer && (killer == player || killer->IsPlayerTeammate() || killer->IsCommandedActor());
        if (!bySide && !dying->IsHostileToActor(player)) return RE::BSEventNotifyControl::kContinue;
        Killed k;
        k.pos = dying->GetPosition();
        k.ref = dying->GetFormID();
        if (const char* n = dying->GetDisplayFullName()) k.name = n;
        k.dragon = dying->HasKeywordString("ActorTypeDragon");
        k.tough = dying->GetLevel() >= player->GetLevel();
        std::lock_guard lock(g_mutex);
        if (g_killed.size() < 32) g_killed.push_back(std::move(k));
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- sounds (the remake's, mod/sound/oot/drops) ----
RE::BSSoundHandle g_sound;
void Sound(const char* name) {
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!audio) return;
    for (const char* fmt : {"Sound\\oot\\drops\\{}.wav", "oot\\drops\\{}.wav", "Data\\Sound\\oot\\drops\\{}.wav"}) {
        const std::string f = std::vformat(fmt, std::make_format_args(name));
        RE::BSResource::ID id;
        id.GenerateFromPath(f.c_str());
        RE::BSSoundHandle h;
        audio->GetSoundHandleByFile(h, id, 0x1A, 128);
        if (!h.IsValid()) continue;
        if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Get3D()) h.SetObjectToFollow(p->Get3D());
        if (h.Play()) {
            g_sound = h;
            return;
        }
    }
    static int warned = 0;
    if (warned++ < 3) spdlog::warn("drops: sound {} not found under Sound\\oot\\drops", name);
}

// ---- the pickups ----
struct Drop {
    int kind = 0;
    RE::NiPointer<RE::NiNode> node;
    RE::NiPoint3 pos{};
    float vz = 0.0f, groundZ = 0.0f, yaw = 0.0f;
    bool landed = false;
    Clock::time_point start{};
    // kItem only: the Skyrim item, how many, its owner (picked up as stolen), its size in the world (x its model) and
    // how high its origin floats when landed
    RE::TESBoundObject* item = nullptr;
    int count = 1;
    RE::TESForm* owner = nullptr;
    float worldScale = 1.0f, hover = 0.0f;
    RE::TESWorldSpace* world = nullptr;  // the area it lies in (its worldspace outdoors, its cell indoors)
    RE::TESObjectCELL* interior = nullptr;
    int carrier = 0;  // on the hookshot's claw (1) or the boomerang (2): item_tools.inl moves it, Deliver collects it
    Clock::time_point carriedAt{};
    // a heart's own faint light (user, 2026-12-01: "is it also a light source? if not make it one but a really weak one,
    // the glow should have no radius to it"): a small, weak red point light at its centre, no halo (bomb_fx.inl helpers)
    RE::NiPointer<RE::NiPointLight> light;
    RE::ShadowSceneNode* lightScene = nullptr;
};
constexpr int kMaxHeartLights = 6;                       // lights are not free: the first hearts out get one
constexpr float kHeartLightRadius = 90.0f, kHeartLightStrength = 0.5f;
std::vector<Drop> g_drops;
RE::NiPointer<RE::NiNode> g_host;  // Link's root the pickups hang under (kept alive: the model may be rebuilt)

void Place(Drop& d, float t);  // below

void Remove(Drop& d) {
    if (d.light && d.lightScene) d.lightScene->RemoveLight(d.light.get());
    d.light.reset();
    d.lightScene = nullptr;
    if (d.node && g_host) g_host->DetachChild(d.node.get());
    d.node.reset();
}
void RemoveAll(const char* why) {
    if (g_drops.empty()) return;
    for (auto& d : g_drops) Remove(d);
    spdlog::info("drops: {} pickup(s) gone ({})", g_drops.size(), why);
    g_drops.clear();
}
// Hidden, kept (follow off, Link's model rebuilt): the nodes go, the pickups stay.
void HideAll() {
    for (auto& d : g_drops) Remove(d);
}
// Another game loaded (the co-save's revert, epona_horse.inl): forgotten at the next Tick.
std::atomic<bool> g_forget{false};
void ForgetAll() { g_forget = true; }

void StripCollision(RE::NiAVObject* o, int depth = 0);  // below
// A copy safe to draw as an ordinary object: every shape a plain lit / effect shape - no grass shader (BSGrassShader*),
// no instanced (BSInstanceTriShape) or skinned geometry, which the batch renderer can't draw outside their own systems.
bool DrawSafe(RE::NiAVObject* o, std::string& why, int depth = 0) {
    if (!o || depth > 32) return true;
    if (auto* geo = o->AsGeometry()) {
        const char* type = geo->GetRTTI() ? geo->GetRTTI()->GetName() : "";
        if (std::string_view(type).find("Instance") != std::string_view::npos) {
            why = type;
            return false;
        }
        const auto& rd = geo->GetGeometryRuntimeData();
        if (rd.skinInstance) {
            why = "skinned";
            return false;
        }
        auto* sp = rd.shaderProperty.get();
        const char* st = sp && sp->GetRTTI() ? sp->GetRTTI()->GetName() : "";
        if (std::string_view(st).find("Grass") != std::string_view::npos) {
            why = st;
            return false;
        }
        return true;
    }
    if (auto* n = o->AsNode()) {
        for (auto& ch : n->GetChildren()) {
            if (!DrawSafe(ch.get(), why, depth + 1)) return false;
        }
    }
    return true;
}

// Link's root as the pickups' host; a new root (age switch) takes them over (their nodes are made again).
bool EnsureHost() {
    if (!g_link.root) return false;
    if (g_host.get() != g_link.root.get()) {
        HideAll();
        g_host = g_link.root;
    }
    return true;
}
// The pickup's model under Link's root (made when it spawns, and again after it was hidden).
bool EnsureNode(Drop& d) {
    if (d.node) return true;
    if (!g_host) return false;
    RE::NiNode* m = nullptr;
    if (d.kind == kItem) {
        auto* model = d.item ? d.item->As<RE::TESModel>() : nullptr;
        if (model && model->GetModel() && *model->GetModel()) {
            m = itemmodels::LoadSkyrimModelCopy(model->GetModel());  // fade root -> plain node (else invisible on Link)
            if (std::string why; m && !DrawSafe(m, why)) {  // (grass_cut.inl's renderer crash, 2026-11-29)
                spdlog::warn("drops: {}'s model {} not drawn ({}); given straight away", d.item->GetName(), model->GetModel(), why);
                RE::NiPointer<RE::NiNode> drop(m);  // freed here, never attached
                return false;
            }
            if (m) StripCollision(m);
        }
    } else {
        m = LoadModelCopy(kInfo[d.kind].nif);
    }
    if (!m) return false;
    g_host->AttachChild(m, true);
    d.node.reset(m);
    if (d.kind == kHeart &&
        std::count_if(g_drops.begin(), g_drops.end(), [](const Drop& o) { return o.light.get() != nullptr; }) < kMaxHeartLights) {
        if (auto* l = bombfx::MakeLight(m, "OoTBridgeHeartLight")) {
            l->local.translate = {0.0f, 0.0f, 0.13f * kModelUnits};   // the heart's middle (0.27 m tall, Z up)
            d.light.reset(l);
            d.lightScene = bombfx::AddLight(l);
        }
    }
    return true;
}
void SetArea(Drop& d, RE::PlayerCharacter* p) {
    auto* cell = p ? p->GetParentCell() : nullptr;
    d.interior = cell && cell->IsInteriorCell() ? cell : nullptr;
    d.world = p ? p->GetWorldspace() : nullptr;
}
bool LeftArea(const Drop& d, RE::PlayerCharacter* p) {
    auto* cell = p->GetParentCell();
    if (d.interior) return cell != d.interior;
    if (!cell || cell->IsInteriorCell() || p->GetWorldspace() != d.world) return true;
    const auto pp = p->GetPosition();
    return std::hypot(pp.x - d.pos.x, pp.y - d.pos.y) > kLeaveDistance;
}

// Where a pickup comes to rest under at (2026-11-30: "pickups sometimes fall through the bottom of map" - the spawn
// point's own height was taken as the ground, and an actor's or a grass patch's point can sit under the drawn surface):
// the first solid surface down from 120 units over it (actors passed), the point's own height if there is none.
float RestGroundZ(const RE::NiPoint3& at) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return at.z;
    return itemtools::GroundZOr(player, at.x, at.y, at.z - 30.0f, at.z);
}

void Spawn(int kind, const RE::NiPoint3& at) {
    if (!EnsureHost()) return;
    Drop d;
    d.kind = kind;
    if (!EnsureNode(d)) {
        spdlog::warn("drops: {} not loaded (re-run tools/export_drop_nifs.py and deploy meshes\\oot\\items)", kInfo[kind].nif);
        return;
    }
    SetArea(d, RE::PlayerCharacter::GetSingleton());
    d.groundZ = RestGroundZ(at);
    d.pos = {at.x, at.y, std::max(at.z, d.groundZ) + 30.0f};
    d.vz = kPop;
    d.yaw = std::uniform_real_distribution<float>(0.0f, 6.2832f)(Rng());
    d.start = Clock::now();
    Place(d, 0.0f);  // not at the root's origin until LinkModelFrame places it
    g_drops.push_back(std::move(d));
    Sound(kind <= kRed ? "SE_Obj_Rupee_Appear00" : "SE_Obj_DropStart00");
}

// A cut plant's crop as a pickup (user, 2026-11-29: "make it so you get the crop pickup, but make a model for it like
// the rupees, hearts, magic bottles"): the item's own Skyrim model (snowberries look like snowberries), its collision
// taken off (it hangs under Link's root like the other pickups, never in Havok's world), grown so its longest side is
// ~kItemSize (OoT's pickups are big and easy to see; Skyrim's ingredients are a few cm), popping up and spinning like
// a rupee, standing on its own bounds' bottom. Walked into: added to the inventory (stolen when it has an owner -
// ExtraOwnership, as Skyrim marks taken things) with Skyrim's "added" notification. Stays until Link leaves the area.
constexpr float kItemSize = 26.0f;      // units, the longest side when shown
void StripCollision(RE::NiAVObject* o, int depth) {
    if (!o || depth > 32) return;
    o->collisionObject.reset();
    if (auto* n = o->AsNode()) for (auto& ch : n->GetChildren()) StripCollision(ch.get(), depth + 1);
}
bool SpawnItem(RE::TESBoundObject* item, int count, RE::TESForm* owner, const RE::NiPoint3& at) {
    if (!item || !EnsureHost()) return false;
    Drop d;
    d.kind = kItem;
    d.item = item;
    if (!EnsureNode(d)) {
        auto* model = item->As<RE::TESModel>();
        spdlog::info("drops: {}'s model ({}) not shown; given straight away", item->GetName(),
                     model && model->GetModel() ? model->GetModel() : "none");
        return false;
    }
    SetArea(d, RE::PlayerCharacter::GetSingleton());
    const auto& bd = item->boundData;
    const float sx = static_cast<float>(bd.boundMax.x - bd.boundMin.x), sy = static_cast<float>(bd.boundMax.y - bd.boundMin.y),
                sz = static_cast<float>(bd.boundMax.z - bd.boundMin.z);
    const float longest = std::max({sx, sy, sz, 1.0f});
    d.count = std::max(1, count);
    d.owner = owner;
    d.worldScale = std::clamp(kItemSize / longest, 0.8f, 4.0f);
    d.hover = std::max(0.0f, -static_cast<float>(bd.boundMin.z)) * d.worldScale + 3.0f;
    d.groundZ = RestGroundZ(at);
    d.pos = {at.x, at.y, std::max(at.z, d.groundZ) + 30.0f};
    d.vz = kPop;
    d.yaw = std::uniform_real_distribution<float>(0.0f, 6.2832f)(Rng());
    d.start = Clock::now();
    Place(d, 0.0f);  // not at the root's origin until LinkModelFrame places it
    g_drops.push_back(std::move(d));
    Sound("SE_Obj_DropStart00");
    return true;
}
// The item given without a pickup (no model, or follow off): straight into the inventory.
void GiveItem(RE::PlayerCharacter* p, RE::TESBoundObject* item, int count, RE::TESForm* owner) {
    if (!p || !item) return;
    RE::ExtraDataList* xl = nullptr;
    if (owner) {
        xl = new RE::ExtraDataList();  // game heap (TES_HEAP_REDEFINE_NEW); the inventory keeps it
        xl->SetOwner(owner);
    }
    p->AddObjectToContainer(item, xl, std::max(1, count), nullptr);
    const std::string note = count > 1 ? std::format("{} ({}) added", item->GetName(), count) : std::format("{} added", item->GetName());
    RE::SendHUDMessage::ShowHUDMessage(note.c_str(), nullptr, false);
}

// ---- the reader's count adds, one at a time ----
struct CountAdd {
    const char* stock;
    int delta;
};
std::deque<CountAdd> g_adds;
bool g_addSent = false;
void CountTick() {
    if (g_addSent) {
        int now = 0;
        const int r = itemmenu::AddCountAck(now);
        if (r == 2) return;
        g_addSent = false;
        if (r == 1) spdlog::info("drops: OoT's {} count is now {}", g_adds.front().stock, now);
        else spdlog::info("drops: {} +{} not added ({})", g_adds.front().stock, g_adds.front().delta,
                          r == 0 ? "bag full or no bag" : "no answer from the reader");
        g_adds.pop_front();
        return;
    }
    if (g_adds.empty() || ootshop::g_open.load()) return;  // the shop waits on its own requests
    if (itemmenu::RequestAddCount(g_adds.front().stock, g_adds.front().delta)) g_addSent = true;
}

void Collect(RE::PlayerCharacter* p, const Drop& d) {
    const auto& k = kInfo[d.kind];
    auto* av = p->AsActorValueOwner();
    if (d.kind == kItem) {
        GiveItem(p, d.item, d.count, d.owner);
        Sound("SE_UI_PickUp_Item00");
        spdlog::info("drops: picked up {} x{}{}", d.item ? d.item->GetName() : "?", d.count, d.owner ? " (stolen)" : "");
        return;
    }
    if (d.kind <= kRed) {
        if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF)) p->AddObjectToContainer(gold, nullptr, k.count, nullptr);
        Sound("SE_UI_PickUp_Rupee00");
    } else if (d.kind == kHeart) {
        av->RestoreActorValue(RE::ActorValue::kHealth, HealthPerHeart(p));
        Sound("SE_Sys_HeartRecover00");
    } else if (d.kind == kMagicSmall || d.kind == kMagicLarge) {
        av->RestoreActorValue(RE::ActorValue::kMagicka, static_cast<float>(k.count) * ootmagic::kMagickaPerUnit);
        Sound("SE_Sys_MagicRecover00");
    } else {
        if (d.kind == kArrows) {  // also Skyrim's arrows: the ones shot while following
            if (auto* ammo = RestoreArrow(p)) {  // the last plain arrow equipped, up to 50 of it
                const int have = itemtools::InvCount(p, ammo), add = std::min(k.count, kMaxArrows - have);
                if (add > 0) p->AddObjectToContainer(ammo, nullptr, add, nullptr);
                if (!p->GetCurrentAmmo()) {  // ran out: these go back on (not the strongest the bow would pick)
                    if (auto* em = RE::ActorEquipManager::GetSingleton())
                        em->EquipObject(p, ammo, nullptr, static_cast<std::uint32_t>(std::max(1, have + std::max(add, 0))),
                                        nullptr, false, false, false, true);
                }
                spdlog::info("drops: {} +{} (now {}, max {})", ammo->GetName(), std::max(add, 0), have + std::max(add, 0),
                             kMaxArrows);
            }
        }
        if (g_adds.size() < 16) g_adds.push_back({k.stock, k.count});
        Sound("SE_UI_PickUp_Item00");
    }
    spdlog::info("drops: picked up {}{}", k.count > 1 ? std::to_string(k.count) + " " : "", k.name);
}

// ---- the hookshot's claw and the boomerang (item_tools.inl; user, 2026-11-29: "the hookshot and boomerang should be
// able to grab these drops") ----
int GrabNear(const RE::NiPoint3& at, float radius, int carrier) {
    int n = 0;
    const auto now = Clock::now();
    for (auto& d : g_drops) {
        if (d.carrier || !d.node) continue;
        RE::NiPoint3 mid = d.pos;  // the pickup's middle (it rests a little above the ground)
        mid.z += 10.0f;
        if ((mid - at).Length() > radius) continue;
        d.carrier = carrier;
        d.carriedAt = now;
        d.landed = true;
        d.start = now;
        ++n;
    }
    return n;
}
float NearestOnLine(const RE::NiPoint3& from, const RE::NiPoint3& dir, float maxAlong, float radius) {
    float best = -1.0f;
    for (const auto& d : g_drops) {
        if (d.carrier || !d.node) continue;
        const RE::NiPoint3 rel = d.pos - from;
        const float along = rel.Dot(dir);
        if (along < 40.0f || along > maxAlong || (best > 0.0f && along > best)) continue;
        if ((rel - dir * along).Length() < radius) best = along;
    }
    return best;
}
void CarryTo(int carrier, const RE::NiPoint3& at) {
    const auto now = Clock::now();
    for (auto& d : g_drops) {
        if (d.carrier != carrier) continue;
        d.pos = at;
        d.pos.z -= 10.0f;
        d.carriedAt = now;
    }
}
int Deliver(int carrier) {
    auto* p = RE::PlayerCharacter::GetSingleton();
    int n = 0;
    for (auto it = g_drops.begin(); it != g_drops.end();) {
        if (it->carrier != carrier) {
            ++it;
            continue;
        }
        if (p) Collect(p, *it);
        Remove(*it);
        it = g_drops.erase(it);
        ++n;
    }
    return n;
}

// Placement runs in LinkModelFrame (right after the player updates, with Link's root already where it is drawn this
// frame), not in Tick: from Tick the root's transform was last frame's, so every pickup was carried along by Link's
// own step and turn that frame (user, 2026-11-29: "when link moves around the pickups seem to follow the same angle as
// link is facing").
void Place(Drop& d, float t) {
    const auto& rw = g_link.root->world;
    const float yaw = d.yaw + (kInfo[d.kind].spin ? t * 2.5f : 0.0f);
    RE::NiMatrix3 rz;
    rz.entry[0][0] = std::cos(yaw); rz.entry[0][1] = -std::sin(yaw); rz.entry[0][2] = 0.0f;
    rz.entry[1][0] = std::sin(yaw); rz.entry[1][1] = std::cos(yaw); rz.entry[1][2] = 0.0f;
    rz.entry[2][0] = 0.0f; rz.entry[2][1] = 0.0f; rz.entry[2][2] = 1.0f;
    auto* n = d.node.get();
    n->local.translate = itemmodels::WorldToRoot(d.pos);
    n->local.rotate = rw.rotate.Transpose() * rz;
    // the NIFs are in Link's units (70 per metre): the root's scale applies, as to Link; a Skyrim item's model is in
    // world units, so the root's scale is taken back out
    n->local.scale = d.kind == kItem ? d.worldScale / (rw.scale > 1e-4f ? rw.scale : 1.0f) : 1.0f;
    RE::NiUpdateData u{};
    n->Update(u);
    if (d.light) bombfx::SetLight(d.light.get(), 1.0f, 0.16f, 0.14f, kHeartLightRadius, kHeartLightStrength);
}

// ---- no health regeneration while following ----
float g_lastHealth = -1.0f;
void HealthRegenTick(RE::PlayerCharacter* p, bool loaded, float dt) {
    if (!p || !loaded || !g_engaged || p->IsDead()) {
        g_lastHealth = -1.0f;
        return;
    }
    auto* av = p->AsActorValueOwner();
    float cur = av->GetActorValue(RE::ActorValue::kHealth);
    if (ootmagic::g_nayru) {  // Nayru's Love gives back what was lost (oot_magic.inl): its small give-backs stay
        g_lastHealth = cur;
        return;
    }
    const float max = p->GetActorValueMax(RE::ActorValue::kHealth);
    const float rate = std::max(0.0f, av->GetActorValue(RE::ActorValue::kHealRate)) / 100.0f *
                       std::max(0.0f, av->GetActorValue(RE::ActorValue::kHealRateMult)) / 100.0f;
    if (g_lastHealth >= 0.0f && cur > g_lastHealth) {
        const float up = cur - g_lastHealth;
        const float regen = max * rate * std::max(dt, 1.0f / 240.0f) * 1.5f + 0.02f;
        if (up <= regen) {
            av->DamageActorValue(RE::ActorValue::kHealth, up);
            cur = g_lastHealth;
        }
    }
    g_lastHealth = cur;
}

// Main thread, every frame.
void Tick(RE::PlayerCharacter* player, bool loaded) {
    static bool registered = false;
    if (!registered) {
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESDestructionStageChangedEvent>(Sink::Get());
            events->AddEventSink<RE::TESDeathEvent>(DeathSink::Get());
            registered = true;
            spdlog::info("drops: watching destruction stages (Destructible Skyrim) and deaths for OoT-style drops");
        }
    }
    if (!g_enemy.loaded) LoadEnemySettings();
    static auto last = Clock::now();
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    HealthRegenTick(player, loaded, dt);
    CountTick();
    WatchArrow(player);

    std::deque<Broken> broken;
    std::deque<Killed> killed;
    {
        std::lock_guard lock(g_mutex);
        broken.swap(g_broken);
        killed.swap(g_killed);
    }
    if (g_forget.exchange(false)) RemoveAll("another game loaded");
    if (player && loaded) {  // pickups whose area Link has left (also while hidden)
        const std::size_t before = g_drops.size();
        for (auto it = g_drops.begin(); it != g_drops.end();) {
            if (!it->carrier && LeftArea(*it, player)) {
                Remove(*it);
                it = g_drops.erase(it);
            } else {
                ++it;
            }
        }
        if (g_drops.size() != before) spdlog::info("drops: {} pickup(s) left behind (Link left their area)", before - g_drops.size());
    }
    const bool on = player && loaded && g_engaged && g_link.root && !player->IsDead();
    if (!on) {
        HideAll();  // back with Link's model
        return;
    }
    if (EnsureHost()) {
        for (auto& d : g_drops) EnsureNode(d);
    }
    static std::unordered_map<RE::FormID, Clock::time_point> recent;
    static int logged = 0;
    for (const auto& b : broken) {
        const bool destroyed = b.newStage > b.oldStage && (b.stages <= 0 || static_cast<int>(b.newStage) >= b.stages);
        if (logged < 40) {
            ++logged;
            spdlog::info("drops: destruction {:08X} ({}) stage {} -> {} of {}{}", b.ref, b.model, b.oldStage, b.newStage,
                         b.stages, destroyed ? ": broken" : "");
        }
        if (!destroyed) continue;
        if (auto it = recent.find(b.ref); it != recent.end() && now - it->second < std::chrono::seconds(5)) continue;
        recent[b.ref] = now;
        if (b.pos.GetDistance(player->GetPosition()) > kNear) continue;
        const Source src = Classify(b.model);
        // (user, 2026-11-29: "apply our custom loot tables to them if they dont have anything inside them to drop
        // already"): a barrel / urn with something in it drops that (Destructible Skyrim spills it), no OoT roll
        if (b.contents > 0) {
            spdlog::info("drops: {} broke ({}): its own {} item(s) drop, no OoT roll", SourceName(src), b.model, b.contents);
            continue;
        }
        const int kind = Choose(player, src);
        spdlog::info("drops: {} broke ({}): {}", SourceName(src), b.model, kind < 0 ? "nothing" : kInfo[kind].name);
        if (kind >= 0) Spawn(kind, b.pos);
    }
    if (recent.size() > 256) recent.clear();

    // defeated enemies (the death event comes twice, dying then dead: the first one drops)
    static std::unordered_map<RE::FormID, Clock::time_point> slain;
    for (const auto& k : killed) {
        if (!g_enemy.on) break;
        if (auto it = slain.find(k.ref); it != slain.end() && now - it->second < std::chrono::seconds(60)) continue;
        slain[k.ref] = now;
        if (k.pos.GetDistance(player->GetPosition()) > g_enemy.range) continue;
        const int picks = k.dragon ? 3 : 1;
        const float nothingScale = k.dragon ? 0.0f : k.tough ? 0.6f : 1.0f;
        std::string got;
        for (int i = 0; i < picks; ++i) {
            const int kind = ChooseEnemy(player, nothingScale);
            if (kind < 0) continue;
            RE::NiPoint3 at = k.pos;
            if (picks > 1) {  // a dragon's spread around it
                const float a = std::uniform_real_distribution<float>(0.0f, 6.2832f)(Rng());
                at.x += std::cos(a) * 80.0f;
                at.y += std::sin(a) * 80.0f;
            }
            Spawn(kind, at);
            got += std::format("{}{}", got.empty() ? "" : ", ", kInfo[kind].name);
        }
        spdlog::info("drops: {} defeated ({}{}, {}): {}", k.name.empty() ? "enemy" : k.name,
                     g_linkChild ? "child" : "adult", k.dragon ? ", dragon" : k.tough ? ", tough" : "",
                     std::format("{:08X}", k.ref), got.empty() ? "nothing" : got);
    }
    if (slain.size() > 256) slain.clear();

    const auto pp = player->GetPosition();
    for (auto it = g_drops.begin(); it != g_drops.end();) {
        auto& d = *it;
        const float t = std::chrono::duration<float>(now - d.start).count();
        if (d.carrier) {
            if (now - d.carriedAt < std::chrono::milliseconds(500)) {
                if (d.node) Place(d, t);
                ++it;
                continue;
            }
            // the claw / boomerang went away without bringing it back (follow off, cancelled): it falls where it is
            d.carrier = 0;
            d.landed = false;
            d.vz = 0.0f;
            d.groundZ = itemtools::GroundZ(player, d.pos.x, d.pos.y, d.pos.z + 20.0f);
            d.start = now;
        }
        if (!d.landed) {
            d.vz -= kGravity * dt;
            d.pos.z += d.vz * dt;
            const float rest = d.groundZ + (d.kind == kItem ? d.hover : kInfo[d.kind].hover);
            if (d.vz < 0.0f && d.pos.z <= rest) {
                d.pos.z = rest;
                d.landed = true;
                if (d.kind <= kRed) Sound("SE_Obj_Rupee_Land00");
            }
        }
        const float dx = pp.x - d.pos.x, dy = pp.y - d.pos.y, dz = d.pos.z - pp.z;
        if (t > 0.3f && dx * dx + dy * dy <= kReach * kReach && dz > -60.0f && dz < 160.0f) {
            Collect(player, d);
            Remove(d);
            it = g_drops.erase(it);
            continue;
        }
        ++it;  // placed by PlaceAll (LinkModelFrame)
    }
}

void PlaceAll() {
    if (!g_link.root || g_host.get() != g_link.root.get()) return;
    const auto now = Clock::now();
    for (auto& d : g_drops) {
        if (d.node) Place(d, std::chrono::duration<float>(now - d.start).count());
    }
}

}  // namespace ootdrops
