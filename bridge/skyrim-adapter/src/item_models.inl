// The remake's own tool models on Link (user, 2026-11-26: "dont forget the require models"). Included by plugin.cpp
// after item_tools.inl, inside the anonymous namespace; Update() runs at the end of UpdateLinkGear (Link posed).
// Models: tools/export_item_nifs.py -> meshes\oot\items\*.nif, table SKSE\Plugins\OoTBridgeItemModels.json:
// {"items": {name: [{"nif", "joint", "attach": "joint"|"lift", "hide_link_materials"}]}}. The NIFs are rigid, in their
// joint's frame in Link's NIF units, so a joint piece hangs on its joint with an identity transform. "lift" pieces
// (bomb, bombchu held over the head) sit at the midpoint of Weapon_L and Weapon_R, upright in Link's frame (the remake
// keeps a lifted object level between the hands). Thrown bombs and running bombchus are drawn where item_tools.inl
// has them. Boots hide Link's own boot shapes (Link_Boots_*). Child Link uses none of these (adult items).

namespace itemget {  // src/item_get.inl (included later): OoT's item get on key / quest item pickups
void PoseOverlay();
void UpdateHeld();
void DropHeld();
}
namespace bombfx {  // src/bomb_fx.inl (included later): the fuse's red glow and light, the blasts
void BombGlow(int id, RE::NiNode* node, float level, float centreUp);
RE::BSEffectShaderMaterial* EffectMaterial(RE::NiAVObject* obj);
void DropGlow(int id);
void Frame();
}

namespace itemmodels {

struct Piece {
    std::string nif, joint;
    bool lift = false;
    RE::NiMatrix3 rot{};  // "local_rotate" (rows), the model's turn on its joint (identity if absent)
    RE::NiPointer<RE::NiNode> node, host;
};
std::map<std::string, std::vector<Piece>> g_table;
bool g_tried = false;
std::string g_bombFlashNif;  // the bomb's self-lit red copy ("flash_nif"), swapped in on the fuse flashes
// The hookshot in flight (tools/export_hook_parts.py, "hook_parts"): the held body without its claw, the claw, chain strips
struct HookParts {
    std::string fired[2], tip[2], chain;  // [0] hookshot, [1] longshot
    float firePos[2] = {-0.335f, -0.496f};  // metres along the held frame's X
    float chainLen = 1.42f;                 // metres, one strip
    bool ok = false;
} g_hookParts;
std::string g_nockedArrowNif;  // the remake's arrow for the string ("nocked_arrow" in the table), "" = Skyrim's ammo model

void LoadTable() {
    g_tried = true;
    std::ifstream f("Data\\SKSE\\Plugins\\OoTBridgeItemModels.json");
    if (!f) {
        spdlog::info("item models: no OoTBridgeItemModels.json; stand-ins only");
        return;
    }
    try {
        const auto j = nlohmann::json::parse(f);
        for (auto& [name, list] : j.at("items").items()) {
            for (auto& e : list) {
                Piece p;
                p.nif = e.at("nif").get<std::string>();
                p.joint = e.value("joint", std::string());
                p.lift = e.value("attach", std::string()) == "lift";
                if (e.contains("local_rotate")) {
                    const auto& m = e.at("local_rotate");
                    for (int r = 0; r < 3; ++r) {
                        for (int c = 0; c < 3; ++c) p.rot.entry[r][c] = m.at(r).at(c).get<float>();
                    }
                }
                if (name == "bomb") g_bombFlashNif = e.value("flash_nif", std::string());
                g_table[name].push_back(std::move(p));
            }
        }
        if (j.contains("hook_parts")) {
            const auto& h = j.at("hook_parts");
            auto& hp = g_hookParts;
            hp.fired[0] = h.at("hookshot_fired").get<std::string>();
            hp.fired[1] = h.at("longshot_fired").get<std::string>();
            hp.tip[0] = h.at("hookshot_tip").get<std::string>();
            hp.tip[1] = h.at("longshot_tip").get<std::string>();
            hp.chain = h.at("chain").get<std::string>();
            hp.firePos[0] = h.at("fire_pos_m").at("hookshot").get<float>();
            hp.firePos[1] = h.at("fire_pos_m").at("longshot").get<float>();
            hp.chainLen = h.at("chain_length_m").get<float>();
            hp.ok = true;
        }
        g_nockedArrowNif = j.value("nocked_arrow", std::string());  // tools/export_drop_nifs.py
    } catch (const std::exception& ex) {
        spdlog::warn("item models: OoTBridgeItemModels.json: {}", ex.what());
        g_table.clear();
        return;
    }
    itemtools::g_useOotModels = g_table.count("hammer") != 0;
    spdlog::info("item models: {} tools in the table", g_table.size());
}

void Detach(Piece& p) {
    if (p.node && p.host) p.host->DetachChild(p.node.get());
    p.node.reset();
    p.host.reset();
}

// Attach (once) or keep; false if the model or the joint is missing.
bool Attach(Piece& p) {
    RE::NiNode* host = p.lift ? g_link.root.get() : LinkJoint(p.joint.c_str());
    if (!host) {
        Detach(p);
        return false;
    }
    if (p.node && p.host.get() == host) return true;
    Detach(p);
    auto* model = LoadModelCopy(p.nif.c_str());
    if (!model) {
        static std::set<std::string> warned;
        if (warned.insert(p.nif).second) spdlog::warn("item models: could not load meshes\\{}", p.nif);
        return false;
    }
    model->local = RE::NiTransform{};
    model->local.rotate = p.rot;
    host->AttachChild(model, true);
    p.node.reset(model);
    p.host.reset(host);
    RE::NiUpdateData u{};
    model->Update(u);
    return true;
}

void ShowSet(const char* name, bool on) {
    auto it = g_table.find(name);
    if (it == g_table.end()) return;
    for (auto& p : it->second) {
        if (on) {
            Attach(p);
        } else if (p.node) {
            Detach(p);
        }
    }
}

// The first drawn piece of a set (nullptr while hidden): deku_fire.inl finds the Deku Stick's tip on it.
RE::NiNode* SetNode(const char* name) {
    auto it = g_table.find(name);
    if (it == g_table.end()) return nullptr;
    for (auto& p : it->second)
        if (p.node) return p.node.get();
    return nullptr;
}

// A world point in Link's root frame (scale and turn undone).
RE::NiPoint3 WorldToRoot(const RE::NiPoint3& worldPos) {
    const auto& rw = g_link.root->world;
    const float s = rw.scale > 1e-4f ? rw.scale : 1.0f;
    return (rw.rotate.Transpose() * (worldPos - rw.translate)) / s;
}

// The midpoint of Link's hands, in his root's frame (a lifted bomb rests there).
bool HandsMidpoint(RE::NiPoint3& out) {
    auto* l = LinkJoint("Weapon_L");
    auto* r = LinkJoint("Weapon_R");
    if (!l || !r || !g_link.root) return false;
    const RE::NiPoint3 mid = (l->world.translate + r->world.translate) * 0.5f;
    const auto& rw = g_link.root->world;
    const float s = rw.scale > 1e-4f ? rw.scale : 1.0f;
    out = (rw.rotate.Transpose() * (mid - rw.translate)) / s;
    return true;
}

// Link's own boots shown or hidden (they are replaced while special boots are on)
void HideLinkBoots(bool hide) {
    static bool hidden = false;
    static RE::NiNode* root = nullptr;
    if (hide == hidden && root == g_link.root.get()) return;
    hidden = hide;
    root = g_link.root.get();
    if (!root) return;
    int n = 0;
    std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
        if (!o) return;
        if (o->AsGeometry() && std::string_view(o->name.c_str()).rfind("Link_Boots_", 0) == 0) {
            o->SetAppCulled(hide);
            ++n;
        }
        if (auto* nn = o->AsNode()) {
            for (auto& ch : nn->GetChildren()) walk(ch.get());
        }
    };
    walk(root);
    spdlog::info("item models: Link's own boots {} ({} shapes)", hide ? "hidden" : "shown", n);
}

// Every bomb and bombchu, in Link's hands or out in the world: one container node each under Link's root (so it
// draws with him), holding the plain model and, for bombs, the red flash copy; placed every frame.
struct BombVisual {
    int id = 0;
    bool chu = false;
    RE::NiPointer<RE::NiNode> node, plain, flash;
    std::vector<RE::BSLightingShaderProperty*> shaders;  // the plain model's lit shapes
    // its red: an additive layer over the model (meshes\oot\fx\bomb_red.nif / bombchu_red.nif, tools/export_bomb_fx.py
    // red_overlays - the remake's emissive map), faded with the fuse. 2026-12-01: driving the lit shapes' own emissive
    // showed nothing in game - Community Shaders multiplies it by the albedo, near black on the navy bomb.
    RE::NiPointer<RE::NiNode> red;
    std::vector<RE::BSEffectShaderMaterial*> redMats;
};
std::vector<BombVisual> g_bombVisuals;
RE::NiPointer<RE::NiNode> g_bombHost;  // kept alive: the old root may go when the model is rebuilt (age switch)

void DropBombVisual(BombVisual& v) {
    bombfx::DropGlow(v.id);
    if (v.node && g_bombHost) g_bombHost->DetachChild(v.node.get());
    v.node.reset();
}

bool MakeBombVisual(BombVisual& v) {
    const char* nif = v.chu ? "oot\\items\\bombchu.nif" : "oot\\items\\bomb.nif";
    auto* plain = LoadModelCopy(nif);
    if (!plain) {
        static bool warned = false;
        if (!warned) spdlog::warn("item models: could not load meshes\\{}", nif);
        warned = true;
        return false;
    }
    auto* node = RE::NiNode::Create(2);
    node->name = v.chu ? "OoTBridgeBombchu" : "OoTBridgeBomb";
    node->AttachChild(plain, true);
    v.plain.reset(plain);
    // 2026-12-01 (user, from a screenshot: "the bomb has a red glow around it but the bomb itself doesnt gradually turn
    // red like it should"): the ball's own emissive is driven every frame (UpdateBombs) instead of swapping to the red
    // copy on each flash
    std::function<void(RE::NiAVObject*)> walk = [&](RE::NiAVObject* o) {
        if (!o) return;
        if (auto* geo = o->AsGeometry()) {
            if (auto* lsp = netimmerse_cast<RE::BSLightingShaderProperty*>(geo->GetGeometryRuntimeData().shaderProperty.get()))
                v.shaders.push_back(lsp);
        }
        if (auto* nn = o->AsNode())
            for (auto& ch : nn->GetChildren()) walk(ch.get());
    };
    walk(plain);
    if (auto* red = LoadModelCopy(v.chu ? "oot\\fx\\bombchu_red.nif" : "oot\\fx\\bomb_red.nif")) {
        node->AttachChild(red, true);
        v.red.reset(red);
        red->SetAppCulled(true);
        std::function<void(RE::NiAVObject*)> mats = [&](RE::NiAVObject* o) {
            if (!o) return;
            if (auto* m = bombfx::EffectMaterial(o)) v.redMats.push_back(m);
            if (auto* nn = o->AsNode())
                for (auto& ch : nn->GetChildren()) mats(ch.get());
        };
        mats(red);
    }
    if (!v.chu && !g_bombFlashNif.empty() && !v.red) {   // the old red copy only when the red layer is missing
        if (auto* flash = LoadModelCopy(g_bombFlashNif.c_str())) {
            flash->SetAppCulled(true);
            node->AttachChild(flash, true);
            v.flash.reset(flash);
        }
    }
    g_bombHost->AttachChild(node, true);
    v.node.reset(node);
    return true;
}

void UpdateBombs(RE::PlayerCharacter* player, bool adult) {
    bombfx::Frame();  // the blasts play on whatever Link holds
    if (g_bombHost.get() != g_link.root.get()) {
        for (auto& v : g_bombVisuals) DropBombVisual(v);
        g_bombVisuals.clear();
        g_bombHost = g_link.root;
    }
    if (!g_bombHost) return;
    // visuals whose bomb is gone (exploded) go
    for (std::size_t i = 0; i < g_bombVisuals.size();) {
        const int id = g_bombVisuals[i].id;
        const bool alive = adult && std::any_of(itemtools::g_bombs.begin(), itemtools::g_bombs.end(),
                                                [id](const itemtools::BombState& b) { return b.id == id; });
        if (alive) {
            ++i;
            continue;
        }
        DropBombVisual(g_bombVisuals[i]);
        g_bombVisuals.erase(g_bombVisuals.begin() + static_cast<std::ptrdiff_t>(i));
    }
    if (!adult) return;
    RE::NiPoint3 hands;
    const bool haveHands = HandsMidpoint(hands);
    const float linkYaw = player->GetAngleZ();
    for (auto& b : itemtools::g_bombs) {
        auto it = std::find_if(g_bombVisuals.begin(), g_bombVisuals.end(), [&](const BombVisual& v) { return v.id == b.id; });
        if (it == g_bombVisuals.end()) {
            BombVisual v;
            v.id = b.id;
            v.chu = b.chu;
            if (!MakeBombVisual(v)) continue;
            g_bombVisuals.push_back(v);
            it = std::prev(g_bombVisuals.end());
        }
        RE::NiTransform t;
        if (!b.thrown) {
            // lifted between the hands, upright and facing along Link (the remake keeps it level)
            if (!haveHands) continue;
            t.translate = hands;
        } else {
            // heading in Link's model frame: Skyrim heading turns clockwise seen from above, OoT's Y-rotation the other way
            const float yaw = b.chu ? std::atan2(b.dir.x, b.dir.y) : linkYaw;
            t.translate = WorldToRoot(b.pos);
            t.rotate.SetEulerAnglesXYZ(0.0f, -(yaw - linkYaw), 0.0f);
        }
        it->node->local = t;
        if (it->flash) {
            it->flash->SetAppCulled(!b.flash);
            it->plain->SetAppCulled(b.flash);
        }
        {
            // OoT's bomb turns red and back, faster and redder as the fuse runs down: a smooth pulse on item_tools.inl's
            // flash phase (its period 1.2 s when lit, 0.1 s at the end; peak where its flash was), stronger with the
            // fuse, over a red that builds up through the last third. Bombchus too, on their own fuse (2026-12-01).
            const float fuse = std::max(1.0f, b.chu ? itemtools::g_tools.chuFuseMs : itemtools::g_tools.bombFuseMs);
            const float age = std::chrono::duration<float, std::milli>(decltype(b.lit)::clock::now() - b.lit).count();
            const float k = std::clamp(age / fuse, 0.0f, 1.0f);
            const float pulse = 0.5f - 0.5f * std::cos(6.2831853f * (b.flashPhase - 0.3f));
            const float base = std::clamp((k - 0.66f) / 0.34f, 0.0f, 1.0f);
            float red = std::clamp(std::pow(pulse, 1.4f) * (0.5f + 0.5f * k) + 0.35f * base * base, 0.0f, 1.0f);
            float er = 1.0f, eg = 0.08f, eb = 0.03f, mult = 1.3f * std::pow(red, 1.3f);   // a tint first, fully red at the end
            if (b.chu) {   // OoT's bombchu blink (item_tools.inl): its env colour (9, 9, 35) -> (218, 43, 0), linear
                red = b.chuBlink;
                er = 218.0f / 255.0f, eg = 43.0f / 255.0f, eb = 0.0f;
                mult = 1.2f * red;
            }
            (void)mult;
            if (it->red) {   // the red layer: additive, its alpha the red level
                it->red->SetAppCulled(red < 0.01f);
                for (auto* m : it->redMats) {
                    m->baseColor = {er, eg, eb, red};
                    m->baseColorScale = 1.6f;
                }
            }
            // the same red as a light source: a red point light and halo at the ball's centre (0.19 m above the NIF's
            // origin, the hands' midpoint)
            // (the bombchu NIF's origin is its hands' midpoint, about mid-body)
            bombfx::BombGlow(b.id, it->node.get(), red, (b.chu ? 0.04f : 0.19f) * kModelUnits);
        }
        RE::NiUpdateData u{};
        it->node->Update(u);
    }
}

// ---- the hookshot's claw and chain in flight: claw and strips under Link's root, placed in the world each frame
Piece g_hookFired[2];
RE::NiPointer<RE::NiNode> g_hookTip[2];
std::vector<RE::NiPointer<RE::NiNode>> g_chainNodes;
RE::NiPointer<RE::NiNode> g_hookHost;  // kept alive: the old root may go when the model is rebuilt (age switch)

void DropHookNodes() {
    for (auto& t : g_hookTip) {
        if (t && g_hookHost) g_hookHost->DetachChild(t.get());
        t.reset();
    }
    for (auto& n : g_chainNodes) {
        if (n && g_hookHost) g_hookHost->DetachChild(n.get());
    }
    g_chainNodes.clear();
}

// A world orientation whose -X runs along dir (the parts point -X), in Link's root frame.
RE::NiMatrix3 AlongDir(const RE::NiPoint3& dir) {
    RE::NiPoint3 x{-dir.x, -dir.y, -dir.z};
    RE::NiPoint3 up{0.0f, 0.0f, 1.0f};
    if (std::abs(x.z) > 0.95f) up = {0.0f, 1.0f, 0.0f};
    RE::NiPoint3 y = up.Cross(x);
    y.Unitize();
    const RE::NiPoint3 z = x.Cross(y);
    RE::NiMatrix3 w;
    w.entry[0][0] = x.x; w.entry[1][0] = x.y; w.entry[2][0] = x.z;
    w.entry[0][1] = y.x; w.entry[1][1] = y.y; w.entry[2][1] = y.z;
    w.entry[0][2] = z.x; w.entry[1][2] = z.y; w.entry[2][2] = z.z;
    return g_link.root->world.rotate.Transpose() * w;
}

void PlaceNode(RE::NiNode* n, const RE::NiPoint3& worldPos, const RE::NiMatrix3& rot) {
    n->local.translate = WorldToRoot(worldPos);
    n->local.rotate = rot;
    n->local.scale = 1.0f;
    n->SetAppCulled(false);
    RE::NiUpdateData u{};
    n->Update(u);
}

// Returns true while the claw is out (the held model then shows its body without the claw).
bool UpdateHook(bool adult) {
    auto& hp = g_hookParts;
    if (g_hookHost.get() != g_link.root.get()) {
        DropHookNodes();
        g_hookHost = g_link.root;
    }
    const int phase = adult && hp.ok ? itemtools::HookPhase() : 0;
    const int k = itemtools::HookLongshot() ? 1 : 0;
    for (int i = 0; i < 2; ++i) {
        g_hookFired[i].nif = hp.fired[i];
        g_hookFired[i].joint = "Weapon_L";
        if (phase != 0 && i == k) {
            Attach(g_hookFired[i]);
        } else if (g_hookFired[i].node) {
            Detach(g_hookFired[i]);
        }
    }
    auto* weapon = LinkJoint("Weapon_L");
    if (phase == 0 || !weapon || !g_hookHost) {
        for (auto& t : g_hookTip) {
            if (t) t->SetAppCulled(true);
        }
        for (auto& n : g_chainNodes) n->SetAppCulled(true);
        return false;
    }
    // the muzzle in the world: the held frame's -X end of the barrel
    const auto& ww = weapon->world;
    const RE::NiPoint3 muzzle = ww.translate + ww.rotate * (RE::NiPoint3{hp.firePos[k] * kModelUnits, 0.0f, 0.0f} * ww.scale);
    const RE::NiPoint3 tip = itemtools::HookTip(muzzle);
    RE::NiPoint3 dir = tip - muzzle;
    const float len = dir.Unitize();
    if (len < 0.5f) dir = RE::NiPoint3{ww.rotate.entry[0][0], ww.rotate.entry[1][0], ww.rotate.entry[2][0]} * -1.0f;
    const RE::NiMatrix3 rot = AlongDir(dir);
    for (int i = 0; i < 2; ++i) {
        if (i != k) {
            if (g_hookTip[i]) g_hookTip[i]->SetAppCulled(true);
            continue;
        }
        if (!g_hookTip[i]) {
            auto* m = LoadModelCopy(hp.tip[i].c_str());
            if (!m) continue;
            g_hookHost->AttachChild(m, true);
            g_hookTip[i].reset(m);
        }
        PlaceNode(g_hookTip[i].get(), tip, rot);
    }
    // chain strips from the muzzle to the claw, end to end; the last one ends at the claw (it may overlap the one
    // before, or start a little inside the barrel when the chain is shorter than a strip)
    const float strip = hp.chainLen * kModelUnits * (g_link.root->world.scale > 1e-4f ? g_link.root->world.scale : 1.0f);
    const int need = len > 1.0f ? static_cast<int>(std::ceil(len / strip)) : 0;
    while (static_cast<int>(g_chainNodes.size()) < need) {
        auto* m = LoadModelCopy(hp.chain.c_str());
        if (!m) break;
        g_hookHost->AttachChild(m, true);
        g_chainNodes.emplace_back(m);
    }
    for (int i = 0; i < static_cast<int>(g_chainNodes.size()); ++i) {
        auto* n = g_chainNodes[i].get();
        if (i >= need) {
            n->SetAppCulled(true);
            continue;
        }
        const float at = (i == need - 1) ? len - strip : strip * static_cast<float>(i);
        PlaceNode(n, muzzle + dir * at, rot);
    }
    return true;
}

// After the live pose: the remake's hookshot clips through the pull (itemtools::PullAnim: Wall_Hit_Hook flying in,
// hanging and dropping, Cliff_Climb_Ed_Hook up over a ledge). 2026-11-28: was the remake's Jump body under Pose_Hook's
// arm (2026-11-26), not a clip of the remake's own hookshot set.
// 2026-11-29 ("link only ever plays the forward animation when being moved by the hookshot ... going upward like the one
// in oot"): flying in is the remake's Hook_Move at the pull's slope (itemtools::PullPitch), the two nearest of its five
// angles blended; its landing Hook_Move_Ed the same way; over a wall's lip Hook_Move_Cliff_Ed_U90. The upward angles
// hang the body under the hookshot (Hook_Move_U90: the hookshot 0.70 m over the clip's origin, the toes 1.26 m under
// it), so the body is raised by kFlightLift at that angle: the hookshot at Link's hands, his feet near the player's.
void PoseOverlay() {
    float t = 0.0f, w = 0.0f;
    const int which = itemtools::PullAnim(t, w);
    static int lastWhich = 0;
    static float pitchS = 0.0f;
    static Clock::time_point lastAt{};
    const auto now = Clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - lastAt).count(), 0.0f, 0.1f);
    lastAt = now;
    if (which == itemtools::kPullClipNone) lastWhich = 0;
    if (which == itemtools::kPullClipNone || w <= 0.0f || g_linkChild || !LoadMantleAnims()) return;
    static int wallHit = -2, climb = -2, cliffUp = -2;
    static int move[5] = {-2, -2, -2, -2, -2}, moveEd[5] = {-2, -2, -2, -2, -2};  // D90 D45 level U45 U90
    static constexpr const char* kAngles[5] = {"_D90", "_D45", "", "_U45", "_U90"};
    static constexpr float kFlightLift[5] = {0.0f, 0.0f, 0.0f, 50.0f, itemtools::kPullLiftBody};  // Skyrim units
    if (wallHit == -2) {
        wallHit = g_mantleAnims.Find("Wall_Hit_Hook");
        climb = g_mantleAnims.Find("Cliff_Climb_Ed_Hook");
        cliffUp = g_mantleAnims.Find("Hook_Move_Cliff_Ed_U90");
        bool all = wallHit >= 0 && climb >= 0 && cliffUp >= 0;
        for (int i = 0; i < 5; ++i) {
            move[i] = g_mantleAnims.Find(std::string("Hook_Move") + kAngles[i]);
            moveEd[i] = g_mantleAnims.Find(std::string("Hook_Move_Ed") + kAngles[i]);
            all = all && move[i] >= 0 && moveEd[i] >= 0;
        }
        if (!all)
            spdlog::warn("item models: hookshot pull clips missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
        else
            spdlog::info("item models: hookshot pull clips ready (Hook_Move x5, Hook_Move_Ed x5, Hook_Move_Cliff_Ed_U90)");
    }
    // the slope eased (0.1 s), so the flight's angle turns rather than snaps (flying in, then up the wall)
    const float pitchTarget = std::clamp(itemtools::PullPitch(), -0.5f * ootmap::kPi, 0.5f * ootmap::kPi);
    if (lastWhich == 0) pitchS = pitchTarget;
    pitchS += (pitchTarget - pitchS) * std::min(1.0f, dt * 10.0f);
    const float idx = (pitchS / (0.25f * ootmap::kPi)) + 2.0f;  // 0 (D90) .. 4 (U90)
    const int i0 = std::clamp(static_cast<int>(std::floor(idx)), 0, 4), i1 = std::min(i0 + 1, 4);
    const float f = std::clamp(idx - static_cast<float>(i0), 0.0f, 1.0f);
    const char* name = "Wall_Hit_Hook";
    float lift = 0.0f;
    // the one-shot clips are held on their last frame (Overlay loops)
    auto hold = [](int ci, float tt) {
        if (ci < 0) return tt;
        const auto& c = g_mantleAnims.clips[ci];
        return std::min(tt, static_cast<float>(c.frames - 1) / c.fps);
    };
    switch (which) {
        case itemtools::kPullClipMove:
        case itemtools::kPullClipMoveEd: {
            const int* set = which == itemtools::kPullClipMove ? move : moveEd;
            const float tt = which == itemtools::kPullClipMove ? t : hold(set[i0], t);
            swim::Overlay(set[i0], tt, w, false, false);
            if (f > 0.01f) swim::Overlay(set[i1], tt, w * f, false, false);
            lift = kFlightLift[i0] + (kFlightLift[i1] - kFlightLift[i0]) * f;
            if (which == itemtools::kPullClipMoveEd) lift *= 1.0f - itemtools::PullTailProgress();  // down onto his feet
            name = which == itemtools::kPullClipMove ? "Hook_Move" : "Hook_Move_Ed";
            break;
        }
        case itemtools::kPullClipCliffUp:
            swim::Overlay(cliffUp, hold(cliffUp, t), w, false, false);
            name = "Hook_Move_Cliff_Ed_U90";
            break;
        case itemtools::kPullClipClimb:
            // the climb's Root rises 1.93 m in the clip: dropped (keepRootHeight false) - PullTick moves Link up the ledge
            swim::Overlay(climb, t, w, false, false);
            name = "Cliff_Climb_Ed_Hook";
            break;
        default:
            swim::Overlay(wallHit, t, w, false, false);
            break;
    }
    if (which != lastWhich) {
        spdlog::info("item models: hookshot pull clip {} from {:.2f} s (slope {:.0f} deg)", name, t, pitchS * 180.0f / ootmap::kPi);
        lastWhich = which;
    }
    // the raise on the clips' Root (OoT axes: y up), in the model's own units
    const int rb = g_mantleAnims.rootBone;
    if (lift > 0.0f && rb >= 0 && rb < static_cast<int>(swim::g_jointOf.size())) {
        const int ji = swim::g_jointOf[rb];
        auto* node = ji >= 0 ? g_link.joints[ji] : nullptr;
        const float scale = g_link.root && g_link.root->world.scale > 1e-4f ? g_link.root->world.scale : 1.0f;
        if (node) node->local.translate.y += lift * w / scale;
    }
}

// The Megaton Hammer held between swings: the remake's Wait_Hammer (frame 0) over the upper body (2026-11-27: the
// head pointed forward out of OoT's plain Wait; the remake's FK has it low behind Link, as the user's OoT reference).
void HammerHoldOverlay() {
    const float w = itemtools::HammerHoldWeight();
    if (w <= 0.0f || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Wait_Hammer");
        if (clip < 0) spdlog::warn("item models: Wait_Hammer missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
    }
    swim::Overlay(clip, 0.0f, w, false, true);
}

// Child Link behind his shield (user, 2026-11-28: "child link cannot raise shield"): with R held (OoT's shield flag)
// and a Skyrim shield equipped, the remake's child Guard_Crouch (baked as Child_Guard_Crouch) over his pose, blended in
// 0.12 s. OoT's own child crouches the same way when he has a shield in OoT; without one OoT shows nothing.
void ChildGuardOverlay() {
    static float w = 0.0f, t = 0.0f;
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f
                                                         : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    namespace af = ootbridge::guest_action_flags;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* left = player ? player->GetEquippedObject(true) : nullptr;
    const bool shield = left && left->IsArmor();
    const bool guard = (g_guest.status & ootbridge::guest_status::kAction) && (g_guest.actionFlags & af::kGuard);
    // 2026-11-28 ("child link does arm swinging around wildly whenever he uses his equipment"): the reader's R bit,
    // read from child Link's player block since this round, blips on for a moment while he uses his tools (log: "shield
    // up" during the slingshot shots), so the crouch flickered in and out over them. Now: R held for 0.15 s, and never
    // while a child tool is out or the boomerang is up.
    static float held = 0.0f;
    held = guard ? held + dt : 0.0f;
    const bool toolBusy = itemtools::ChildToolInHand() || itemtools::BoomerangInHand() ||
                          itemtools::BoomerangState().phase != 0 || itemtools::BoomerangAiming();
    const bool want = g_linkChild && shield && held >= 0.15f && !toolBusy;
    w = std::clamp(w + (want ? dt : -dt) / 0.12f, 0.0f, 1.0f);
    if (want) t += dt; else if (w <= 0.0f) t = 0.0f;
    if (w <= 0.0f || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        // standing with the shield up (2026-11-28: "young link still doing that crouch/duck thing instead of holding up
        // his shield"; OoT's young Link crouches behind the Deku Shield, the user wants him standing): the remake's
        // child LockOn_Wait_ShieldGuard, full body, over OoT's crouch
        clip = g_mantleAnims.Find("Child_LockOn_Wait_ShieldGuard");
        if (clip < 0) spdlog::warn("item models: Child_LockOn_Wait_ShieldGuard missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
        else spdlog::info("item models: child shield guard ready");
    }
    swim::Overlay(clip, t, w * w * (3.0f - 2.0f * w), true, true);  // upper body: OoT's legs move, jump, roll (2026-11-29)
}

// Child Link holding the boomerang ready while aiming it (the remake's Boomerang_Charge, upper body).
void BoomerangAimOverlay() {
    static float w = 0.0f, t = 0.0f;
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f
                                                         : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    const bool want = g_linkChild && itemtools::BoomerangAiming();
    w = std::clamp(w + (want ? dt : -dt) / 0.12f, 0.0f, 1.0f);
    t = want ? t + dt : 0.0f;
    if (w <= 0.0f || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) clip = g_mantleAnims.Find("Child_Boomerang_Charge");  // (the ShieldGuard one read as a bow draw)
    swim::Overlay(clip, t, w * w * (3.0f - 2.0f * w), true, true);
}

// Child Link standing while he readies the boomerang or slingshot (2026-11-29: "young link is doing a crouch before he
// throws his boomerang or shoots his slingshot"): OoT's own charge clips bend his knees and drop his hips; the remake's
// child Wait (frame 0) over his hips and legs only, so the arms keep the aim clips above. Not while he moves (OoT's
// walk stays his). In / out over 0.12 s.
void ChildAimStandOverlay() {
    static float w = 0.0f;
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f
                                                         : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    const bool want = itemtools::ChildAimStand() && g_linkSpeed < 0.3f;
    w = std::clamp(w + (want ? dt : -dt) / 0.12f, 0.0f, 1.0f);
    if (w <= 0.0f || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Child_Wait");
        if (clip < 0) spdlog::warn("item models: Child_Wait missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
        else spdlog::info("item models: child aim stance ready (Child_Wait under the arms)");
    }
    swim::Overlay(clip, 0.0f, w * w * (3.0f - 2.0f * w), true, false, false, true);
}

// Child Link's slingshot (2026-11-28: "child links slingshot has no animations"): the remake's own clips over his
// upper body - Sling_Attack_Charge_St raising it as RT goes down, Sling_Attack_Charge held while aiming, then
// Sling_Attack_Shoot as the seed leaves and Sling_Attack_Load (itemtools::SlingAnim). In 0.1 s, out with the reload.
void SlingOverlay() {
    static float w = 0.0f;
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f
                                                         : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    float t = 0.0f;
    const int phase = itemtools::SlingAnim(t);
    constexpr float kFps = 30.0f, kRaise = 16.0f / kFps, kShoot = 31.0f / kFps, kLoad = 12.0f / kFps;
    const bool want = phase == 1 || (phase == 2 && t < kShoot + kLoad);
    w = std::clamp(w + (want ? dt : -dt) / 0.1f, 0.0f, 1.0f);
    if (w <= 0.0f || phase == 0 || !LoadMantleAnims()) return;
    static int raise = -2, aim = -2, shoot = -2, load = -2;
    if (raise == -2) {
        raise = g_mantleAnims.Find("Child_Sling_Attack_Charge_St");
        aim = g_mantleAnims.Find("Child_Sling_Attack_Charge");
        shoot = g_mantleAnims.Find("Child_Sling_Attack_Shoot");
        load = g_mantleAnims.Find("Child_Sling_Attack_Load");
        if (raise < 0 || aim < 0 || shoot < 0 || load < 0)
            spdlog::warn("item models: child slingshot clips missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
        else
            spdlog::info("item models: child slingshot clips ready");
    }
    int clip;
    float ct;
    if (phase == 1) {
        clip = t < kRaise ? raise : aim;
        ct = t < kRaise ? t : t - kRaise;
    } else {
        clip = t < kShoot ? shoot : load;
        ct = t < kShoot ? t : std::min(t - kShoot, kLoad - 0.01f);
    }
    swim::Overlay(clip, ct, w * w * (3.0f - 2.0f * w), true, true);
}

// The Deku Stick held one-handed like the sword (user, 2026-11-28: "child link is still using the bow animation for
// the boomerang and deku stick", screenshot: the stick standing upright in both hands - the remake's own
// Pose_DekuStick, which OoT plays): the remake's child Pose_Sword over his upper body while the stick is out, except
// for 0.7 s after each OoT swing (his stick attacks are OoT's own). In / out over 0.15 s.
void StickHoldOverlay() {
    static float w = 0.0f, t = 0.0f;
    static Clock::time_point last{}, lastSwing{};
    static std::uint8_t seq = 0;
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f
                                                         : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    if ((g_guest.status & ootbridge::guest_status::kAction) && g_guest.actionSeq != seq) {
        seq = g_guest.actionSeq;
        lastSwing = now;
    }
    const bool want = g_linkChild && itemtools::StickHeld() && now - lastSwing > std::chrono::milliseconds(700);
    w = std::clamp(w + (want ? dt : -dt) / 0.15f, 0.0f, 1.0f);
    t = want ? t + dt : t;
    if (w <= 0.0f || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Child_Pose_Sword");
        if (clip < 0) spdlog::warn("item models: Child_Pose_Sword missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
        else spdlog::info("item models: Deku Stick held like the sword (Child_Pose_Sword)");
    }
    swim::Overlay(clip, t, w * w * (3.0f - 2.0f * w), true, true);
}

// The one-shot clips (itemtools::ChildShot): the boomerang's throw and catch, the Deku Nut thrown down. In over 0.06 s,
// out over the clip's last 0.15 s; upper body, so OoT's legs keep moving.
void ChildShotOverlay() {
    float t = 0.0f;
    const char* name = itemtools::ChildShot(t);
    if (!name || !g_linkChild || !LoadMantleAnims()) return;
    static std::unordered_map<std::string, int> clips;
    auto it = clips.find(name);
    if (it == clips.end()) {
        it = clips.emplace(name, g_mantleAnims.Find(name)).first;
        if (it->second < 0) spdlog::warn("item models: {} missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)", name);
        else spdlog::info("item models: one-shot clip {} ready", name);
    }
    if (it->second < 0) return;
    const float len = g_mantleAnims.clips[static_cast<std::size_t>(it->second)].Duration();
    if (t >= len) return;
    const float w = std::clamp(std::min(t / 0.06f, (len - t) / 0.15f), 0.0f, 1.0f);
    swim::Overlay(it->second, std::min(t, len - 0.01f), w * w * (3.0f - 2.0f * w), true, true);
}

// What young Link holds between the one-shots (itemtools::ChildHold): the bomb lifted overhead, the bombchu, the
// boomerang after the catch. In / out over 0.15 s; upper body.
void ChildHoldOverlay() {
    static float w = 0.0f, lastT = 0.0f;
    static int lastClip = -1;
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f
                                                         : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    float t = 0.0f;
    bool loop = false;
    const char* name = g_linkChild ? itemtools::ChildHold(t, loop) : nullptr;
    static std::unordered_map<std::string, int> clips;
    int clip = -1;
    if (name && LoadMantleAnims()) {
        auto it = clips.find(name);
        if (it == clips.end()) {
            it = clips.emplace(name, g_mantleAnims.Find(name)).first;
            if (it->second < 0) spdlog::warn("item models: {} missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)", name);
        }
        clip = it->second;
    }
    w = std::clamp(w + (clip >= 0 ? dt : -dt) / 0.15f, 0.0f, 1.0f);
    if (clip >= 0) {
        const float len = std::max(0.05f, g_mantleAnims.clips[static_cast<std::size_t>(clip)].Duration());
        lastT = loop ? std::fmod(t, len) : std::min(t, len - 0.01f);
        lastClip = clip;
    }
    if (w <= 0.0f || lastClip < 0) return;
    swim::Overlay(lastClip, lastT, w * w * (3.0f - 2.0f * w), true, true);
}

// The Biggoron Sword's look (itemtools::BigHold / BigShot): Pose_LSword over adult Link's upper body while OoT's
// sword is out with a Skyrim two-hander in hand, an LSword attack over it for each OoT swing (in 0.05 s, out over the
// clip's last 0.15 s).
void BiggoronOverlay() {
    static float hw = 0.0f, ht = 0.0f;
    static Clock::time_point last{};
    const auto now = Clock::now();
    const float dt = last.time_since_epoch().count() == 0 ? 0.0f
                                                         : std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    if (g_linkChild || !LoadMantleAnims()) return;
    static std::unordered_map<std::string, int> clips;
    auto find = [&](const char* name) {
        auto it = clips.find(name);
        if (it == clips.end()) {
            it = clips.emplace(name, g_mantleAnims.Find(name)).first;
            if (it->second < 0) spdlog::warn("item models: {} missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)", name);
            else spdlog::info("item models: Biggoron clip {} ready", name);
        }
        return it->second;
    };
    const bool hold = itemtools::BigHold();
    hw = std::clamp(hw + (hold ? dt : -dt) / 0.15f, 0.0f, 1.0f);
    ht += dt;
    if (hw > 0.0f) {
        const int pose = find("Pose_LSword");
        if (pose >= 0) {
            const float len = std::max(0.05f, g_mantleAnims.clips[static_cast<std::size_t>(pose)].Duration());
            swim::Overlay(pose, std::fmod(ht, len), hw * hw * (3.0f - 2.0f * hw), true, true);
        }
    }
    float t = 0.0f;
    if (const char* name = itemtools::BigShot(t)) {
        const int clip = find(name);
        if (clip < 0) return;
        const float len = g_mantleAnims.clips[static_cast<std::size_t>(clip)].Duration();
        if (t >= len) return;
        const float w = std::clamp(std::min(t / 0.05f, (len - t) / 0.15f), 0.0f, 1.0f);
        swim::Overlay(clip, std::min(t, len - 0.01f), w * w * (3.0f - 2.0f * w), true, true);
    }
}

// every pose overlay of the item code, after the live pose
void PoseOverlays() {
    HammerHoldOverlay();
    ChildGuardOverlay();
    // the boomerang aimed: the remake's plain Boomerang_Charge (2026-11-29: OoT's own aim stance, both arms out in
    // front, and the ShieldGuard charge both read as "the bow animation")
    BoomerangAimOverlay();
    StickHoldOverlay();
    SlingOverlay();
    ChildAimStandOverlay();  // his legs straight under the boomerang / slingshot aim
    ChildHoldOverlay();
    ChildShotOverlay();
    BiggoronOverlay();
    PoseOverlay();
    itemget::PoseOverlay();
}

// The hammer in both hands (user, 2026-11-26/27: "its not in both links hands"). The remake grips it in the left hand
// (Weapon_L = the model's origin, handle +Z) and moves the right hand onto the handle with its own hand IK (HandIK
// Player_GetUp_L_Hammer: Weapon_R 0.6 m up the handle), which the pose stream does not carry. Here: the hammer stays in
// the joint's frame and Link's right arm is bent onto that point - a two-bone IK on Arm_1_R / Arm_2_R (shoulder,
// elbow) keeping the arm's own bend plane. (Turning the handle toward the right hand instead, 2026-11-26 evening,
// pointed it wherever that idle hand hung.)
void RotateJointWorld(RE::NiAVObject* node, const RE::NiMatrix3& delta) {
    const RE::NiMatrix3 pw = node->parent ? node->parent->world.rotate : RE::NiMatrix3{};
    node->local.rotate = pw.Transpose() * (delta * node->world.rotate);
    RE::NiUpdateData u{};
    node->Update(u);
}

bool ReachRightHand(const RE::NiPoint3& target, const RE::NiPoint3& pole) {
    auto* sh = LinkJoint("Arm_1_R");
    auto* el = LinkJoint("Arm_2_R");
    auto* hand = LinkJoint("Weapon_R");
    if (!sh || !el || !hand) return false;
    const RE::NiPoint3 S = sh->world.translate, E = el->world.translate, W = hand->world.translate;
    const float a = (E - S).Length(), b = (W - E).Length();
    if (a < 1e-3f || b < 1e-3f) return false;
    RE::NiPoint3 st = target - S;
    const float d = std::clamp(st.Length(), std::abs(a - b) + 0.01f, a + b - 0.01f);
    st.Unitize();
    // the elbow's new place: toward `pole` (down and out, as a two-handed grip bends it), at the triangle's angle
    // from the shoulder-target line (2026-11-27: keeping the arm's own bend plane twisted it backwards in game)
    RE::NiPoint3 perp = pole - st * pole.Dot(st);
    if (perp.Unitize() < 1e-4f) {
        perp = (E - S) - st * (E - S).Dot(st);
        if (perp.Unitize() < 1e-4f) return false;
    }
    const float cosA = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
    const RE::NiPoint3 E2 = S + (st * cosA + perp * std::sqrt(1.0f - cosA * cosA)) * a;
    RE::NiPoint3 from = E - S, to = E2 - S;
    from.Unitize();
    to.Unitize();
    RotateJointWorld(sh, FromTo(from, to));
    // then the forearm (wrist and hand ride on it) onto the target
    RE::NiPoint3 f2 = hand->world.translate - el->world.translate, t2 = target - el->world.translate;
    if (f2.Unitize() > 1e-4f && t2.Unitize() > 1e-4f) RotateJointWorld(el, FromTo(f2, t2));
    return true;
}

// The two-handed grip (the pose stream lacks the remake's runtime hand IK). In Weapon_L's frame, metres: the remake's
// own right wrist and its turn (FK of Wait_Hammer / Pose_Hammer f0 and the LSword slashes the hammer swings with: the
// right hand at -Z of the left, 0.45-0.61 m, a little past the pommel end at -0.33) moved up the handle so the hand
// (Weapon_R, 0.06 m on from the wrist) grips it at -0.22, just above the pommel knob, beside the left hand. History:
// 2026-11-28 the wrist was pulled to +0.66 (toward the head, behind Link in the idle hold: the "arm twist"), then the
// model was turned half round to match (the swing then ran "backwards"); neither now. The elbow bends down and out.
constexpr float kGripWrist[3] = {0.0695f, -0.0664f, -0.1585f};
constexpr float kGripWristRot[3][3] = {{0.3326f, -0.0125f, 0.9430f}, {-0.9431f, -0.0104f, 0.3325f}, {0.0056f, -0.9999f, -0.0152f}};

bool GripRightHand(RE::NiAVObject* l) {
    auto* sh = LinkJoint("Arm_1_R");
    auto* el = LinkJoint("Arm_2_R");
    auto* wr = LinkJoint("Wrist_R");
    if (!sh || !el || !wr || !l) return false;
    const float u = kModelUnits * l->world.scale;
    auto at = [&](const float (&p)[3]) { return l->world.translate + l->world.rotate * (RE::NiPoint3{p[0], p[1], p[2]} * u); };
    const RE::NiPoint3 target = at(kGripWrist);
    const RE::NiPoint3 S = sh->world.translate, E = el->world.translate, W = wr->world.translate;
    const float a = (E - S).Length(), b = (W - E).Length();
    if (a < 1e-3f || b < 1e-3f) return false;
    RE::NiPoint3 st = target - S;
    const float d = std::clamp(st.Length(), std::abs(a - b) + 0.01f, a + b - 0.01f);
    st.Unitize();
    auto* player = RE::PlayerCharacter::GetSingleton();
    const float h = player ? player->GetAngleZ() : 0.0f;
    RE::NiPoint3 pole{std::cos(h) * 0.6f, -std::sin(h) * 0.6f, -1.0f};  // the elbow down, and out to Link's right
    RE::NiPoint3 perp = pole - st * pole.Dot(st);
    if (perp.Unitize() < 1e-4f) return false;
    const float cosA = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
    const RE::NiPoint3 E2 = S + (st * cosA + perp * std::sqrt(1.0f - cosA * cosA)) * a;
    RE::NiPoint3 from = E - S, to = E2 - S;
    from.Unitize();
    to.Unitize();
    RotateJointWorld(sh, FromTo(from, to));
    RE::NiPoint3 f2 = wr->world.translate - el->world.translate, t2 = target - el->world.translate;
    if (f2.Unitize() > 1e-4f && t2.Unitize() > 1e-4f) RotateJointWorld(el, FromTo(f2, t2));
    // the wrist turned as the remake holds it (the hand, Weapon_R, rides on it)
    RE::NiMatrix3 rel;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) rel.entry[r][c] = kGripWristRot[r][c];
    const RE::NiMatrix3 want = l->world.rotate * rel;
    const RE::NiMatrix3 pw = wr->parent ? wr->parent->world.rotate : RE::NiMatrix3{};
    wr->local.rotate = pw.Transpose() * want;
    RE::NiUpdateData up{};
    wr->Update(up);
    return true;
}

void AimHammer() {
    auto it = g_table.find("hammer");
    if (it == g_table.end()) return;
    auto* l = LinkJoint("Weapon_L");
    for (auto& p : it->second) {
        if (!p.node || !l) continue;
        p.node->local.rotate = p.rot;  // the joint's frame (the model notes; no local_rotate)
        // 2026-11-28 ("Hammer is back to twisting links arm"): no arm IK. Every remake pose puts the right hand at
        // z -0.61 of the left hand (Weapon_R), past the pommel end (-0.33): the hammer slides 0.36 m down the left
        // hand's grip so that hand sits 0.36 m up the handle and the right hand's own place is on it near the pommel
        // - both hands on the handle without bending the arm (the head stays forward: z 0.39-1.09 in the slam).
        p.node->local.translate = RE::NiPoint3{0.0f, 0.0f, -0.36f * kModelUnits};
        static bool logged = false;
        if (!logged) {
            logged = true;
            spdlog::info("item models: hammer: both hands on the handle (model slid 0.36 m down the grip; no arm IK)");
        }
        RE::NiUpdateData u{};
        p.node->Update(u);
    }
}

// The arrow on the string while aiming: the ammo NIF's single "Arrow" node (its quiver hidden), nock at the drawing
// hand (Weapon_L: Link draws with his left), shaft (+Y, 58 units) toward the bow hand and past it.
RE::NiPointer<RE::NiNode> g_nockNode;
std::string g_nockModel;

// A Skyrim model for attaching under Link: the gear's copy (MakeGearCopy: no collision, and the "skinned" shader flag
// cleared on unskinned pieces - vanilla ground models carry it and then draw nowhere; 2026-11-27: the nocked arrow
// was attached but "still invisible", while Skyrim's gear on Link, made this way, shows), its BSFadeNode root swapped
// for a plain NiNode as well.
// Leaf-animated models (2026-11-29: two renderer crashes, access violation reading -1 in BSBatchRenderer one frame
// after a grass cut, grass_cut.inl's clippings): Skyrim's plants (shrubs, flowers, flora, landscape grass) have a
// BSLeafAnimNode root and shapes with the Tree_Anim shader flag, which reads its wind from that node; with the root
// swapped for a plain node it reads garbage. Such a copy is made a deep copy (NiObject::CreateDeepCopy: its own shader
// properties, never the shared ones the world's plants draw with) and Tree_Anim is cleared on it: the copy is drawn
// still, as an ordinary lit shape.
bool HasTreeAnim(RE::NiAVObject* o, int depth = 0) {
    if (!o || depth > 32) return false;
    if (auto* geo = o->AsGeometry()) {
        auto* sp = geo->GetGeometryRuntimeData().shaderProperty.get();
        return sp && sp->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kTreeAnim);
    }
    if (auto* n = o->AsNode()) {
        for (auto& ch : n->GetChildren()) {
            if (HasTreeAnim(ch.get(), depth + 1)) return true;
        }
    }
    return false;
}
int ClearTreeAnim(RE::NiAVObject* o, int depth = 0) {
    if (!o || depth > 32) return 0;
    if (auto* geo = o->AsGeometry()) {
        auto* sp = geo->GetGeometryRuntimeData().shaderProperty.get();
        if (sp && sp->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kTreeAnim)) {
            sp->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kTreeAnim, false);
            return 1;
        }
        return 0;
    }
    int n = 0;
    if (auto* node = o->AsNode()) {
        for (auto& ch : node->GetChildren()) n += ClearTreeAnim(ch.get(), depth + 1);
    }
    return n;
}
RE::NiNode* LoadSkyrimModelCopy(const char* path) {
    auto* m = MakeGearCopy(path, 4);
    if (!m || !m->AsFadeNode()) return m;
    RE::NiPointer<RE::NiNode> shallow;  // the first copy, while the deep one is made from it
    RE::NiPointer<RE::NiObject> deep;   // kept alive until its children have moved to the plain root
    if (HasTreeAnim(m)) {
        shallow.reset(m);
        m->CreateDeepCopy(deep);
        auto* dn = deep ? netimmerse_cast<RE::NiNode*>(deep.get()) : nullptr;
        // a deep copy keeps its root's type (BSLeafAnimNode, a fade node): anything else is refused, not guessed at
        if (!dn || !dn->AsFadeNode() || !HasTreeAnim(dn)) {
            spdlog::warn("models: {} is leaf-animated and its deep copy failed; not shown", path);
            return nullptr;
        }
        const int cleared = ClearTreeAnim(dn);
        static int logged = 0;
        if (logged++ < 20) spdlog::info("models: {} leaf-animated: deep copy, Tree_Anim cleared on {} shape(s)", path, cleared);
        m = dn;  // its children move to the plain root below; `deep` keeps it alive until then
    }
    auto* plain = RE::NiNode::Create(static_cast<std::uint16_t>(m->GetChildren().size()));
    if (!plain) return deep ? nullptr : m;  // (a deep copy dies with `deep` on return)
    plain->name = m->name;
    plain->local = m->local;
    RE::NiPointer<RE::NiNode> hold(m);  // the old root goes when the last child has moved
    // every child first, then moved (2026-11-28: detaching by index while the child count shrank stopped after the
    // first one - SteelArrow.nif's single arrow "Arrow:0" stayed on the dropped root and only the hidden quiver came
    // along: "6 shapes (6 hidden)" in the log, the arrow never drawn)
    std::vector<RE::NiPointer<RE::NiAVObject>> kids;
    for (auto& ch : m->GetChildren()) {
        if (ch) kids.emplace_back(ch);
    }
    for (auto& ch : kids) {
        m->DetachChild(ch.get());
        plain->AttachChild(ch.get(), true);
    }
    return plain;
}
RE::NiPointer<RE::NiNode> g_nockHost;  // kept alive: the old root may go when the model is rebuilt (age switch)

// What a Skyrim model hung on Link looks like to the renderer: where it is, its size, how many pieces draw (logged
// once per build: the nocked arrow was attached and still unseen in game three times).
void LogModelState(const char* what, RE::NiAVObject* n, const RE::NiPoint3& expectAt) {
    int shapes = 0, culled = 0;
    float radius = 0.0f;
    std::function<void(RE::NiAVObject*, bool)> walk = [&](RE::NiAVObject* o, bool hidden) {
        if (!o) return;
        hidden = hidden || o->GetAppCulled();
        if (o->AsGeometry()) {
            ++shapes;
            if (hidden) ++culled;
            else radius = std::max(radius, o->worldBound.radius);
        }
        if (auto* nn = o->AsNode()) {
            for (auto& ch : nn->GetChildren()) walk(ch.get(), hidden);
        }
    };
    walk(n, false);
    spdlog::info("{}: at ({:.0f},{:.0f},{:.0f}), {:.1f} from its mount, world scale {:.3f}, {} shapes ({} hidden), drawn "
                 "radius {:.1f}, parent {}",
                 what, n->world.translate.x, n->world.translate.y, n->world.translate.z,
                 (n->world.translate - expectAt).Length(), n->world.scale, shapes, culled, radius,
                 n->parent ? n->parent->name.c_str() : "none");
}

void UpdateNockedArrow(RE::PlayerCharacter* player, bool adult) {
    const char* model = adult ? itemtools::NockedArrowModel(player) : nullptr;
    auto* l = LinkJoint("Weapon_L");  // the drawing hand: the nock rides it, as Skyrim's gear rides Link's joints
    auto* r = LinkJoint("Weapon_R");
    if (g_nockHost.get() != l || (g_nockNode && (!model || g_nockModel != model))) {
        if (g_nockNode && g_nockHost) g_nockHost->DetachChild(g_nockNode.get());
        g_nockNode.reset();
        g_nockHost.reset(l);
    }
    if (!model || !g_nockHost || !l || !r) return;
    bool fresh = false;
    // 2026-11-28: a copy of Skyrim's ammo NIF here was attached, counted as drawn (1 of 7 shapes) and still never
    // seen in game over four rounds; the remake's own arrow (nocked_arrow.nif, written like the tools that do show:
    // nock at the origin, tip along -Y, Link's units) is used when the table has it, Skyrim's ammo model otherwise
    const bool oot = !g_nockedArrowNif.empty();
    if (!g_nockNode && oot) {
        auto* m = LoadModelCopy(g_nockedArrowNif.c_str());
        if (!m) return;
        g_nockHost->AttachChild(m, true);
        g_nockNode.reset(m);
        g_nockModel = model;
        fresh = true;
        spdlog::info("item models: nocked arrow = the remake's ({}), on Weapon_L", g_nockedArrowNif);
    }
    if (!g_nockNode) {
        // only the arrow itself: Skyrim's ammo model's root is named "Arrow" (2026-11-27: looking it up found the
        // root, quiver and all); its single arrow is the shape "Arrow:0", the quiver of five is under "ArrowQuiver"
        auto* m = LoadSkyrimModelCopy(model);
        if (!m) return;
        int hidden = 0;
        for (auto& ch : m->GetChildren()) {
            if (ch && std::string_view(ch->name.c_str()).find("Quiver") != std::string_view::npos) {
                ch->SetAppCulled(true);
                ++hidden;
            }
        }
        g_nockHost->AttachChild(m, true);
        g_nockNode.reset(m);
        g_nockModel = model;
        fresh = true;
        spdlog::info("item models: nocked arrow from {} ({} quiver branch hidden), on Weapon_L", model, hidden);
    }
    // the arrow shape lies along -Y in the model (its node is turned half round): -Y toward the bow hand and past it
    RE::NiPoint3 y = l->world.translate - r->world.translate;
    if (y.Unitize() < 1.0f) return;
    RE::NiPoint3 up{0.0f, 0.0f, 1.0f};
    if (std::abs(y.z) > 0.95f) up = {1.0f, 0.0f, 0.0f};
    RE::NiPoint3 x = y.Cross(up);
    x.Unitize();
    const RE::NiPoint3 z = x.Cross(y);
    RE::NiMatrix3 w;
    w.entry[0][0] = x.x; w.entry[1][0] = x.y; w.entry[2][0] = x.z;
    w.entry[0][1] = y.x; w.entry[1][1] = y.y; w.entry[2][1] = y.z;
    w.entry[0][2] = z.x; w.entry[1][2] = z.y; w.entry[2][2] = z.z;
    const float hs = l->world.scale > 1e-4f ? l->world.scale : 1.0f;
    g_nockNode->local.translate = RE::NiPoint3{};  // the nock at the drawing hand
    g_nockNode->local.rotate = l->world.rotate.Transpose() * w;
    g_nockNode->local.scale = oot ? 1.0f : 1.0f / hs;  // the remake's arrow in Link's units; Skyrim's at its own size
    RE::NiUpdateData u{};
    g_nockNode->Update(u);
    if (fresh) {
        static int logged = 0;
        if (logged++ < 3) LogModelState("item models: nocked arrow", g_nockNode.get(), l->world.translate);
    }
}

// A copy of the ammo's model on each of our arrows in flight (itemtools::ArrowsInFlight), under Link's root like the
// bombs; tip along the flight. Copies are kept per model path and culled when unused.
struct FlightArrow {
    RE::NiPointer<RE::NiNode> node;
    std::string model;
};
std::vector<FlightArrow> g_flightArrows;
RE::NiPointer<RE::NiNode> g_flightHost;

void UpdateFlyingArrows() {
    if (g_flightHost.get() != g_link.root.get()) {
        for (auto& f : g_flightArrows) {
            if (f.node && g_flightHost) g_flightHost->DetachChild(f.node.get());
        }
        g_flightArrows.clear();
        g_flightHost = g_link.root;
    }
    if (!g_flightHost) return;
    const auto arrows = itemtools::ArrowsInFlight();
    std::vector<bool> used(g_flightArrows.size(), false);
    const float inv = 1.0f / (g_link.root->world.scale > 1e-4f ? g_link.root->world.scale : 1.0f);
    for (const auto& a : arrows) {
        int k = -1;
        for (std::size_t i = 0; i < g_flightArrows.size(); ++i) {
            if (!used[i] && g_flightArrows[i].model == a.model) {
                k = static_cast<int>(i);
                break;
            }
        }
        if (k < 0) {
            auto* m = LoadSkyrimModelCopy(a.model.c_str());
            if (!m) continue;
            for (auto& ch : m->GetChildren()) {
                if (ch && std::string_view(ch->name.c_str()).find("Quiver") != std::string_view::npos) ch->SetAppCulled(true);
            }
            g_flightHost->AttachChild(m, true);
            g_flightArrows.push_back({RE::NiPointer<RE::NiNode>(m), a.model});
            used.push_back(false);
            k = static_cast<int>(g_flightArrows.size()) - 1;
        }
        used[k] = true;
        // the model's shaft runs along -Y from its nock (see UpdateNockedArrow): +Y against the flight
        const RE::NiPoint3 y{-a.dir.x, -a.dir.y, -a.dir.z};
        RE::NiPoint3 up{0.0f, 0.0f, 1.0f};
        if (std::abs(y.z) > 0.95f) up = {1.0f, 0.0f, 0.0f};
        RE::NiPoint3 x = y.Cross(up);
        x.Unitize();
        const RE::NiPoint3 z = x.Cross(y);
        RE::NiMatrix3 w;
        w.entry[0][0] = x.x; w.entry[1][0] = x.y; w.entry[2][0] = x.z;
        w.entry[0][1] = y.x; w.entry[1][1] = y.y; w.entry[2][1] = y.z;
        w.entry[0][2] = z.x; w.entry[1][2] = z.y; w.entry[2][2] = z.z;
        auto* n = g_flightArrows[k].node.get();
        n->local.translate = WorldToRoot(a.pos);
        n->local.rotate = g_link.root->world.rotate.Transpose() * w;
        n->local.scale = inv;
        n->SetAppCulled(false);
        RE::NiUpdateData u{};
        n->Update(u);
        static int logged = 0;
        if (logged < 3) {
            ++logged;
            LogModelState("item models: arrow in flight", n, a.pos);
        }
    }
    for (std::size_t i = 0; i < g_flightArrows.size(); ++i) {
        if (!used[i] && g_flightArrows[i].node) g_flightArrows[i].node->SetAppCulled(true);
    }
}

// The Skyrim character is dead: Link's eyes closed (user, 2026-11-26: "when link is defated, his eyes should be
// closed"). The remake's Face_Blink at its shut frame (4 of 15), eyelids only, over whatever poses the body.
void ClosedEyes() {
    if (!LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Face_Blink");
        if (clip < 0) spdlog::warn("item models: Face_Blink missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
    }
    if (clip < 0) return;
    swim::Overlay(clip, 4.0f / 30.0f, 1.0f, false, false, true);
    RE::NiUpdateData u{};
    g_link.root->Update(u);
}

// Models placed in the world each frame (child Link's flying boomerang, slingshot seeds): a pool of copies of one NIF
// under Link's root, the unused ones culled.
struct WorldPool {
    std::vector<RE::NiPointer<RE::NiNode>> nodes;
    RE::NiPointer<RE::NiNode> host;  // kept alive (see g_bombHost)
};
WorldPool g_boomPool, g_seedPool;

void ShowWorld(WorldPool& pool, const char* table, const std::vector<std::pair<RE::NiPoint3, RE::NiMatrix3>>& at,
               float scale = 1.0f) {
    if (pool.host.get() != g_link.root.get()) {
        for (auto& n : pool.nodes) {
            if (n && pool.host) pool.host->DetachChild(n.get());
        }
        pool.nodes.clear();
        pool.host = g_link.root;
    }
    auto it = g_table.find(table);
    if (!pool.host || it == g_table.end() || it->second.empty()) return;
    while (pool.nodes.size() < at.size()) {
        auto* m = LoadModelCopy(it->second.front().nif.c_str());
        if (!m) return;
        pool.host->AttachChild(m, true);
        pool.nodes.emplace_back(m);
    }
    for (std::size_t i = 0; i < pool.nodes.size(); ++i) {
        auto* n = pool.nodes[i].get();
        if (i >= at.size()) {
            n->SetAppCulled(true);
            continue;
        }
        n->local.translate = WorldToRoot(at[i].first);
        n->local.rotate = g_link.root->world.rotate.Transpose() * at[i].second;
        n->local.scale = scale;
        n->SetAppCulled(false);
        RE::NiUpdateData u{};
        n->Update(u);
    }
}

void UpdateChildFlight() {
    std::vector<std::pair<RE::NiPoint3, RE::NiMatrix3>> boom, seeds;
    const auto& b = itemtools::BoomerangState();
    if (b.phase != 0) {
        // flat (its thin axis, model Y) to the world's up, spinning about it
        RE::NiMatrix3 flat;  // model Y -> world Z: a quarter turn about X
        flat.entry[0][0] = 1; flat.entry[0][1] = 0;  flat.entry[0][2] = 0;
        flat.entry[1][0] = 0; flat.entry[1][1] = 0;  flat.entry[1][2] = -1;
        flat.entry[2][0] = 0; flat.entry[2][1] = 1;  flat.entry[2][2] = 0;
        RE::NiMatrix3 spin;
        spin.SetEulerAnglesXYZ(0.0f, 0.0f, b.spin);
        boom.emplace_back(b.pos, spin * flat);
    }
    for (const auto& sd : itemtools::Seeds()) seeds.emplace_back(sd.pos, RE::NiMatrix3{});
    ShowWorld(g_boomPool, "boomerang", boom);
    ShowWorld(g_seedPool, "dekuseed", seeds, 1.2f);  // a little over the remake's 0.11 m (2.5x was "too big")
}

// The slingshot's band (user, 2026-11-28: "does the slingshots band get stretched when link pulls on it"): the model
// is skinned to the remake's band bones (tools/export_sling_nif.py, Sling_*). Every frame the bones go back to their
// rest pose; while child Link draws (itemtools::SlingAnim 1) the pouch (Sling_Ph_Belt) eases onto his drawing hand
// (Weapon_L) over the raise, each side's string bones (Ph_Belt_1 -> Ph_String_1/2/3) are spaced evenly from the
// pouch back to the fork tip (Ph_String_3's rest place), and the seed in the pouch shows. On the shot it snaps back.
struct SlingBones {
    RE::NiNode* model = nullptr;  // the attached copy these were found in
    bool ok = false;
    RE::NiAVObject* belt = nullptr;
    RE::NiAVObject* side[2][4]{};  // per side: Ph_Belt_1, Ph_String_1, _2, _3
    RE::NiAVObject* seedShape = nullptr;
    std::vector<std::pair<RE::NiAVObject*, RE::NiTransform>> rest;
} g_sling;

void SetWorldPos(RE::NiAVObject* o, const RE::NiPoint3& at) {
    auto* par = o->parent;
    if (!par) return;
    const float s = par->world.scale > 1e-4f ? par->world.scale : 1.0f;
    o->local.translate = (par->world.rotate.Transpose() * (at - par->world.translate)) / s;
    RE::NiUpdateData u{};
    o->Update(u);
}

void SlingBand() {
    auto it = g_table.find("slingshot");
    auto* model = (it != g_table.end() && !it->second.empty()) ? it->second.front().node.get() : nullptr;
    if (!model) {
        g_sling = {};
        return;
    }
    if (g_sling.model != model) {
        g_sling = {};
        g_sling.model = model;
        auto find = [&](const char* n) { return model->GetObjectByName(n); };
        g_sling.belt = find("Sling_Ph_Belt");
        const char* names[2][4] = {{"Sling_Ph_Belt_1_L", "Sling_Ph_String_1_L", "Sling_Ph_String_2_L", "Sling_Ph_String_3_L"},
                                   {"Sling_Ph_Belt_1_R", "Sling_Ph_String_1_R", "Sling_Ph_String_2_R", "Sling_Ph_String_3_R"}};
        bool all = g_sling.belt != nullptr;
        for (int s = 0; s < 2; ++s) {
            for (int k = 0; k < 4; ++k) {
                g_sling.side[s][k] = find(names[s][k]);
                all = all && g_sling.side[s][k];
            }
        }
        g_sling.seedShape = find("OoT_slingshot_DekuSeed_Bullet");
        g_sling.ok = all;
        if (all) {
            g_sling.rest.emplace_back(g_sling.belt, g_sling.belt->local);
            for (auto& sd : g_sling.side) {
                for (auto* b : sd) g_sling.rest.emplace_back(b, b->local);
            }
        }
        spdlog::info("item models: slingshot band {}", all ? "bones found" : "bones missing (the plain slingshot.nif?)");
    }
    if (!g_sling.ok) return;
    float t = 0.0f;
    const int phase = itemtools::SlingAnim(t);
    if (g_sling.seedShape) g_sling.seedShape->SetAppCulled(phase != 1);
    for (auto& [b, tr] : g_sling.rest) b->local = tr;
    RE::NiUpdateData u{};
    model->Update(u);
    auto* hand = LinkJoint("Weapon_L");
    if (phase != 1 || !hand) return;
    float k = std::clamp(t / 0.45f, 0.0f, 1.0f);  // pulled back over the raise (Sling_Attack_Charge_St, 16 frames)
    k = k * k * (3.0f - 2.0f * k);
    const RE::NiPoint3 beltRest = g_sling.belt->world.translate;
    RE::NiPoint3 tip[2], belt1Rest[2];
    for (int s = 0; s < 2; ++s) {
        tip[s] = g_sling.side[s][3]->world.translate;
        belt1Rest[s] = g_sling.side[s][0]->world.translate;
    }
    const RE::NiPoint3 delta = (hand->world.translate - beltRest) * k;
    SetWorldPos(g_sling.belt, beltRest + delta);
    for (int s = 0; s < 2; ++s) {
        const RE::NiPoint3 b1 = belt1Rest[s] + delta;
        SetWorldPos(g_sling.side[s][0], b1);
        for (int j = 1; j <= 3; ++j) SetWorldPos(g_sling.side[s][j], b1 + (tip[s] - b1) * (static_cast<float>(j) / 3.0f));
    }
}

// Everything the item code has attached to Link's model, detached and forgotten (the other session's age swap calls it
// before the old model goes, 2026-11-27). Each part re-attaches by itself to the new model on its next Update.
void DropAll() {
    g_sling = {};  // its bones go with the slingshot copy
    for (auto& [name, list] : g_table) {
        for (auto& p : list) Detach(p);
    }
    for (auto& v : g_bombVisuals) DropBombVisual(v);
    g_bombVisuals.clear();
    g_bombHost.reset();
    for (auto& f : g_hookFired) Detach(f);
    DropHookNodes();
    g_hookHost.reset();
    if (g_nockNode && g_nockHost) g_nockHost->DetachChild(g_nockNode.get());
    g_nockNode.reset();
    g_nockHost.reset();
    for (auto& f : g_flightArrows) {
        if (f.node && g_flightHost) g_flightHost->DetachChild(f.node.get());
    }
    g_flightArrows.clear();
    g_flightHost.reset();
    for (auto* pool : {&g_boomPool, &g_seedPool}) {
        for (auto& n : pool->nodes) {
            if (n && pool->host) pool->host->DetachChild(n.get());
        }
        pool->nodes.clear();
        pool->host.reset();
    }
    itemget::DropHeld();
    spdlog::info("item models: everything on Link's model dropped");
}

void Update(RE::PlayerCharacter* player) {
    if (!g_tried) LoadTable();
    if (g_table.empty() || !g_link.root || !player) return;
    const bool adult = !g_linkChild;
    const int hook = adult ? itemtools::HookShown() : 0;
    ShowSet("hammer", adult && itemtools::HammerActive());
    sneak::Crouch();  // the sneak crouch first: the hammer's arm IK and the held items then follow the lowered body
    AimHammer();
    UpdateNockedArrow(player, adult);
    UpdateFlyingArrows();
    const bool flying = UpdateHook(adult);  // claw out: the held model without its claw
    ShowSet("hookshot", hook == 1 && !flying);
    ShowSet("longshot", hook == 2 && !flying);
    const int boots = adult ? itemtools::Boots() : 0;
    ShowSet("ironboots", boots == 1);
    ShowSet("hoverboots", boots == 2);
    HideLinkBoots(boots != 0 && g_table.count(boots == 1 ? "ironboots" : "hoverboots"));
    UpdateBombs(player, true);  // both ages carry bombs and bombchus
    // child Link's tools (2026-11-27)
    const bool child = g_linkChild;
    ShowSet("slingshot", child && itemtools::SlingShown());
    ShowSet("boomerang", child && itemtools::BoomerangInHand());
    ShowSet("dekustick", child && itemtools::StickHeld());
    // the ocarina in his hands while it is out (user, 2026-11-29: "will the ocarina appear in links hands in skyrim when
    // i press the dpad button? last time it wasnt"): the Ocarina of Time once OoT's d-pad holds it, else the Fairy
    // Ocarina; OoT's own playing pose holds it up to his mouth
    const bool ocarina = ootocarina::InHands();
    const bool time = itemmenu::Ocarina() == 2;
    ShowSet("ocarina_time", ocarina && time);
    ShowSet("ocarina_fairy", ocarina && !time);
    // the Lens of Truth's goggles while it is on (user, 2026-11-29: "when hitting up on the dpad to activate the lens the
    // model should appear on link on the skyrim side"): the remake's armor for his age, on Head_2
    const bool lens = lenstruth::Active();
    ShowSet("glasstruth_adult", lens && adult);
    ShowSet("glasstruth_child", lens && child);
    // the mask Link wears (2026-12-01, the mask system: OoT's d-pad up, or a Relics of Hyrule mask put on in Skyrim):
    // the remake's model on Head_2. It is child Link's; on adult Link (Relics of Hyrule's only) drawn MaskAdultScale larger
    const int mask = lens ? -1 : masks::Worn();
    for (int k = 0; k < ootbridge::kMaskCount; ++k) {
        const std::string name = std::string("mask_") + ootbridge::kMaskKinds[k];
        ShowSet(name.c_str(), mask == k);
        if (mask != k) continue;
        if (auto it = g_table.find(name); it != g_table.end()) {
            for (auto& p : it->second) {
                if (p.node) p.node->local.scale = adult ? masks::AdultScale() : 1.0f;
            }
        }
    }
    SlingBand();
    UpdateChildFlight();
    itemget::UpdateHeld();
}

}  // namespace itemmodels
