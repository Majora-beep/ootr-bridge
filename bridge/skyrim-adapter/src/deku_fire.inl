// The lit Deku Stick, as in OoT (user, 2026-12-01, after adding True Light and Light Placer: "do both"): hold the stick
// to a burning torch, candle, brazier or campfire and its tip catches fire. It lights the way (a flickering firelight,
// inverse-square like True Light's own torches), sets alight what it touches through Object Impact Framework (hay, books,
// a dead campfire relit by Fires Off) and burns down: after DekuStickBurnSeconds the flame reaches Link's hand and the
// stick is spent, as OoT's does. Water puts it out; so does putting the stick away, and it breaks on a hit as before.
// Included by plugin.cpp after oif_hits.inl (needs itemtools::, itemmodels::, bombfx::, oifhits::, swim::, g_link).
//
// What burns (where the stick catches): a reference whose model is a fire. True Light's Light Placer configs list every
// torch, candle, ember, chandelier and lantern model it lights (Data\LightPlacer\...\*Torches*, *Candles*, *Embers*,
// *Chandeliers*, *Lanterns*.json, "models"), read once; plus any model whose path names a fire (fire, torch, brazier,
// campfire, candle, sconce, firepit, fireplace, embers, forge, smelter, hearth, flame) - OIF's burning hay (FXFire01a)
// included - and not one that is out (unlit, _off, ash).
// The flame: meshes\oot\fx\stick_fire.nif (tools/export_stick_fire.py: the remake's own Fire_DekuStick_Loop flipbook,
// three sprites), at the stick's tip (the end of the stick model's bound away from Link's hand), turned to the camera,
// one frame of its 12 shown per sprite at 20 frames/s. Sound: the remake's fire-arrow whoosh as it catches.
// INI [Tools] DekuStickFire=1, DekuStickBurnSeconds=10, DekuStickBurnUp=1 (0: the flame goes out, the stick is kept).
namespace dekufire {

using Clock = std::chrono::steady_clock;

struct Config {
    bool on = true, burnUp = true;
    float burnSeconds = 10.0f;
    bool loaded = false;
} g_cfg;

constexpr const char* kFlameNif = "oot\\fx\\stick_fire.nif";
constexpr RE::FormID kFirebolt = 0x12FD0;

std::unordered_set<std::string> g_fireModels;  // lower case, relative to meshes\ (Light Placer's lists)
std::unordered_map<RE::FormID, bool> g_baseIsFire;

std::string LowerPath(std::string v) {
    for (auto& ch : v) ch = static_cast<char>(ch == '/' ? '\\' : std::tolower(static_cast<unsigned char>(ch)));
    if (v.rfind("meshes\\", 0) == 0) v = v.substr(7);
    return v;
}

void LoadSettings() {
    g_cfg.loaded = true;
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
            if (key == "DekuStickFire") g_cfg.on = std::stoi(value) != 0;
            else if (key == "DekuStickBurnSeconds") g_cfg.burnSeconds = std::clamp(std::stof(value), 2.0f, 120.0f);
            else if (key == "DekuStickBurnUp") g_cfg.burnUp = std::stoi(value) != 0;
        } catch (...) {
        }
    }
    // Light Placer's fire lists (True Light's): the model paths of the entries in its torch / candle / ember /
    // chandelier / lantern files
    int files = 0;
    try {
        const std::filesystem::path dir("Data\\LightPlacer");
        if (std::filesystem::exists(dir))
            for (const auto& ent : std::filesystem::recursive_directory_iterator(dir)) {
                if (!ent.is_regular_file() || ent.path().extension() != ".json") continue;
                const std::string fname = LowerPath(ent.path().filename().string());
                bool fire = false;
                for (const char* w : {"torch", "candle", "ember", "chandelier", "lantern", "fire", "brazier"})
                    if (fname.find(w) != std::string::npos) fire = true;
                if (!fire) continue;
                std::ifstream jf(ent.path());
                nlohmann::json j;
                try {
                    jf >> j;
                } catch (...) {
                    continue;
                }
                if (!j.is_array()) continue;
                ++files;
                for (const auto& e : j)
                    if (e.is_object() && e.contains("models") && e["models"].is_array())
                        for (const auto& m : e["models"])
                            if (m.is_string()) g_fireModels.insert(LowerPath(m.get<std::string>()));
            }
    } catch (...) {
    }
    spdlog::info("deku fire: DekuStickFire={} burn {:.0f} s (burns up {}); {} fire models from {} Light Placer file(s)",
                 g_cfg.on, g_cfg.burnSeconds, g_cfg.burnUp, g_fireModels.size(), files);
}

bool IsFireBase(RE::TESBoundObject* base) {
    if (!base) return false;
    if (auto it = g_baseIsFire.find(base->GetFormID()); it != g_baseIsFire.end()) return it->second;
    bool fire = false;
    auto* m = base->As<RE::TESModel>();
    if (m && m->GetModel() && *m->GetModel()) {
        const std::string p = LowerPath(m->GetModel());
        fire = g_fireModels.contains(p);
        if (!fire) {
            const auto slash = p.find_last_of('\\');
            const std::string name = slash == std::string::npos ? p : p.substr(slash + 1);
            for (const char* w : {"fire", "torch", "brazier", "campfire", "candle", "sconce", "firepit", "fireplace", "embers",
                                  "forge", "smelter", "hearth", "flame"})
                if (name.find(w) != std::string::npos) fire = true;
            for (const char* w : {"unlit", "_off", "off.nif", "offact", "ash", "extinguish", "cold"})
                if (name.find(w) != std::string::npos) fire = false;
        }
    }
    g_baseIsFire.emplace(base->GetFormID(), fire);
    return fire;
}

// ---- state ----
struct State {
    bool lit = false;
    Clock::time_point litAt{}, nextScan{}, nextHit{};
    RE::NiPointer<RE::NiNode> flame, host;  // the flame model, under the stick model
    RE::NiPointer<RE::NiPointLight> light;
    RE::ShadowSceneNode* scene = nullptr;
    float t = 0.0f;
} g;

void RemoveFlame() {
    if (g.light && g.scene) g.scene->RemoveLight(g.light.get());
    g.scene = nullptr;
    g.light.reset();
    if (g.flame && g.host) g.host->DetachChild(g.flame.get());
    g.flame.reset();
    g.host.reset();
}

void PutOut(const char* why) {
    if (!g.lit) return;
    g.lit = false;
    RemoveFlame();
    spdlog::info("deku fire: the stick's flame is out ({})", why);
}

// The tip: the end of the stick model's bound away from the hand it hangs on.
bool Tip(RE::NiNode* stick, RE::NiPoint3& tip) {
    if (!stick || stick->worldBound.radius < 1.0f || !stick->parent) return false;
    const auto c = stick->worldBound.center, hand = stick->parent->world.translate;
    RE::NiPoint3 d = c - hand;
    if (d.Length() < 0.5f) return false;
    d.Unitize();
    tip = c + d * (stick->worldBound.radius * 0.92f);
    return true;
}

bool InWater(RE::PlayerCharacter* player, const RE::NiPoint3& tip) {
    if (swim::Active() || swim::g_bed) return true;
    float surface = 0.0f;
    return swim::WaterAt(player, tip, surface) && tip.z < surface && surface - tip.z < 400.0f;
}

// A fire within reach of the tip (the fire's 3D bound: its flame is in it).
RE::TESObjectREFR* FireAt(RE::PlayerCharacter* player, const RE::NiPoint3& tip) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return nullptr;
    RE::TESObjectREFR* found = nullptr;
    tes->ForEachReferenceInRange(player, 450.0f, [&](RE::TESObjectREFR* ref) {
        if (!ref || ref == player || ref->IsDisabled() || ref->IsDeleted() || ref->As<RE::Actor>())
            return RE::BSContainer::ForEachResult::kContinue;
        auto* base = ref->GetBaseObject();
        if (!IsFireBase(base)) return RE::BSContainer::ForEachResult::kContinue;
        auto* obj = ref->Get3D();
        if (!obj || obj->GetAppCulled()) return RE::BSContainer::ForEachResult::kContinue;
        const auto& b = obj->worldBound;
        const float reach = std::min(b.radius, 90.0f) * 0.75f + 28.0f;
        if (b.radius > 0.1f && b.center.GetDistance(tip) < reach) {
            found = ref;
            return RE::BSContainer::ForEachResult::kStop;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return found;
}

void FaceCamera(RE::NiNode* node) {
    auto* cam = RE::PlayerCamera::GetSingleton();
    if (!node || !node->parent || !cam || !cam->cameraRoot) return;
    RE::NiPoint3 z = cam->cameraRoot->world.translate - node->world.translate;
    z.z = 0.0f;  // upright: turned about the vertical only
    if (z.Length() < 1.0f) return;
    z.Unitize();
    const RE::NiPoint3 y{0.0f, 0.0f, 1.0f};
    const RE::NiPoint3 x = y.Cross(z);
    RE::NiMatrix3 bw;
    for (int q = 0; q < 3; ++q) {
        bw.entry[q][0] = (&x.x)[q];
        bw.entry[q][1] = (&y.x)[q];
        bw.entry[q][2] = (&z.x)[q];
    }
    node->local.rotate = node->parent->world.rotate.Transpose() * bw;
}

void Ignite(RE::NiNode* stick, const RE::NiPoint3& tip, RE::TESObjectREFR* from) {
    g.lit = true;
    g.litAt = Clock::now();
    g.t = 0.0f;
    auto* base = from ? from->GetBaseObject() : nullptr;
    auto* m = base ? base->As<RE::TESModel>() : nullptr;
    spdlog::info("deku fire: the stick catches fire at {:08X} ({})", from ? from->GetFormID() : 0,
                 m && m->GetModel() ? m->GetModel() : "?");
    itemtools::ToolSound("SE_Weapon_FireArrow_Shoot00");
    (void)stick;
    (void)tip;
}

// Main thread, every frame, after Link's model and its tools are placed.
void Frame(RE::PlayerCharacter* player, float dt) {
    if (!g_cfg.loaded) LoadSettings();
    auto* stick = itemmodels::SetNode("dekustick");
    if (!g_cfg.on || !player || !g_engaged || !itemtools::StickHeld() || !stick) {
        PutOut(!itemtools::StickHeld() ? "stick put away or broken" : "follow off");
        return;
    }
    RE::NiPoint3 tip;
    if (!Tip(stick, tip)) return;
    const auto now = Clock::now();
    if (InWater(player, tip)) {
        PutOut("water");
        return;
    }
    if (!g.lit) {
        if (now < g.nextScan) return;
        g.nextScan = now + std::chrono::milliseconds(100);
        if (auto* fire = FireAt(player, tip)) Ignite(stick, tip, fire);
        if (!g.lit) return;
    }
    // burnt down: the flame reaches his hand - the stick is spent (OoT), or just goes out
    const float burnt = std::chrono::duration<float>(now - g.litAt).count();
    if (burnt >= g_cfg.burnSeconds) {
        PutOut("burnt down");
        if (g_cfg.burnUp) {
            spdlog::info("deku fire: the stick burnt up");
            itemtools::PutStickAway("burnt up");
            if (!itemmenu::RequestAddCount("DekuStick", -1)) spdlog::info("deku fire: Deku Stick count not changed (reader busy)");
        }
        return;
    }
    // the flame at the tip
    if (!g.flame || g.host.get() != stick) {
        RemoveFlame();
        auto* f = LoadModelCopy(kFlameNif);
        if (!f) {
            static bool warned = false;
            if (!warned) spdlog::warn("deku fire: meshes\\{} not loaded (tools/export_stick_fire.py)", kFlameNif);
            warned = true;
        } else {
            stick->AttachChild(f, true);
            g.flame.reset(f);
            g.host.reset(stick);
        }
    }
    g.t += dt;
    const auto& w = stick->world;
    const float s = w.scale > 1e-4f ? w.scale : 1.0f;
    RE::NiNode* flameNode = nullptr;
    if (g.flame) {
        auto* fl = g.flame->GetObjectByName("OoTFlame");
        flameNode = fl ? fl->AsNode() : g.flame.get();
        g.flame->local.translate = (w.rotate.Transpose() * (tip - w.translate)) / s;
        g.flame->local.rotate = RE::NiMatrix3{};
        g.flame->local.scale = 1.0f / s;  // its sprites in world units
        // dying down over its last seconds
        const float left = g_cfg.burnSeconds - burnt;
        const float k = left < 2.0f ? 0.55f + 0.45f * (left / 2.0f) : 1.0f;
        int i = 0;
        for (auto& ch : flameNode->GetChildren()) {
            auto* n = ch ? ch->AsNode() : nullptr;
            if (!n || std::string_view(n->name.c_str()).rfind("Puff", 0) != 0) continue;
            auto& frames = n->GetChildren();
            const int count = static_cast<int>(frames.size());
            if (count > 0) {
                const int cur = static_cast<int>(std::floor(g.t * 20.0f + static_cast<float>(i) * 4.3f)) % count;
                for (int fr = 0; fr < count; ++fr)
                    if (auto& o = frames[fr]) {
                        if (fr == cur) o->GetFlags().reset(RE::NiAVObject::Flag::kHidden);
                        else o->GetFlags().set(RE::NiAVObject::Flag::kHidden);
                    }
            }
            n->local.scale = k * (1.0f + 0.07f * std::sin(g.t * (5.0f + static_cast<float>(i)) + static_cast<float>(i)));
            ++i;
        }
        FaceCamera(flameNode);
        RE::NiUpdateData u{};
        g.flame->Update(u);
    }
    // its light: a torch's warm flicker
    if (auto* host = flameNode ? flameNode : stick) {
        if (!g.light) {
            if (auto* l = bombfx::MakeLight(host, "OoTBridgeDekuStickFire")) g.light.reset(l);
        }
        if (g.light) {
            const float flicker = 0.85f + 0.09f * std::sin(g.t * 13.0f) + 0.06f * std::sin(g.t * 31.0f + 1.1f);
            const float left = g_cfg.burnSeconds - burnt;
            const float k = left < 2.0f ? 0.4f + 0.6f * (left / 2.0f) : 1.0f;
            bombfx::SetLight(g.light.get(), 1.0f, 0.55f, 0.2f, 260.0f, 1.4f * flicker * k);
            if (!g.scene) g.scene = bombfx::AddLight(g.light.get());
        }
    }
    // what the burning tip touches takes a fire hit (OIF: hay, books, a dead campfire relit by Fires Off)
    if (now >= g.nextHit) {
        g.nextHit = now + std::chrono::milliseconds(300);
        if (oifhits::g_cfg.on)
            for (auto* r : oifhits::Gather(player, tip, 45.0f, true, 6, 60.0f, 60.0f)) oifhits::SendHit(player, r, kFirebolt);
    }
}

bool Lit() { return g.lit; }

}  // namespace dekufire
