// The remake's own tool models on Link (user, 2026-11-26: "dont forget the require models"). Included by plugin.cpp
// after item_tools.inl, inside the anonymous namespace; Update() runs at the end of UpdateLinkGear (Link posed).
// Models: tools/export_item_nifs.py -> meshes\oot\items\*.nif, table SKSE\Plugins\OoTBridgeItemModels.json:
// {"items": {name: [{"nif", "joint", "attach": "joint"|"lift", "hide_link_materials"}]}}. The NIFs are rigid, in their
// joint's frame in Link's NIF units, so a joint piece hangs on its joint with an identity transform. "lift" pieces
// (bomb, bombchu held over the head) sit at the midpoint of Weapon_L and Weapon_R, upright in Link's frame (the remake
// keeps a lifted object level between the hands). Thrown bombs and running bombchus are drawn where item_tools.inl
// has them. Boots hide Link's own boot shapes (Link_Boots_*). Child Link uses none of these (adult items).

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
};
std::vector<BombVisual> g_bombVisuals;
RE::NiNode* g_bombHost = nullptr;

void DropBombVisual(BombVisual& v) {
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
    if (!v.chu && !g_bombFlashNif.empty()) {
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
    if (g_bombHost != g_link.root.get()) {
        for (auto& v : g_bombVisuals) DropBombVisual(v);
        g_bombVisuals.clear();
        g_bombHost = g_link.root.get();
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
        RE::NiUpdateData u{};
        it->node->Update(u);
    }
}

// ---- the hookshot's claw and chain in flight: claw and strips under Link's root, placed in the world each frame
Piece g_hookFired[2];
RE::NiPointer<RE::NiNode> g_hookTip[2];
std::vector<RE::NiPointer<RE::NiNode>> g_chainNodes;
RE::NiNode* g_hookHost = nullptr;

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
    if (g_hookHost != g_link.root.get()) {
        DropHookNodes();
        g_hookHost = g_link.root.get();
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

// After the live pose: Link holds the remake's Pose_Hook while the hookshot pulls him (no pull clip in the remake).
void PoseOverlay() {
    const float w = itemtools::PullPoseWeight();
    if (w <= 0.0f || g_linkChild || !LoadMantleAnims()) return;
    static int clip = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Pose_Hook");
        if (clip < 0) spdlog::warn("item models: Pose_Hook missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
    }
    swim::Overlay(clip, 0.5f, w);
}

void Update(RE::PlayerCharacter* player) {
    if (!g_tried) LoadTable();
    if (g_table.empty() || !g_link.root || !player) return;
    const bool adult = !g_linkChild;
    const int hook = adult ? itemtools::HookShown() : 0;
    ShowSet("hammer", adult && itemtools::HammerActive());
    const bool flying = UpdateHook(adult);  // claw out: the held model without its claw
    ShowSet("hookshot", hook == 1 && !flying);
    ShowSet("longshot", hook == 2 && !flying);
    const int boots = adult ? itemtools::Boots() : 0;
    ShowSet("ironboots", boots == 1);
    ShowSet("hoverboots", boots == 2);
    HideLinkBoots(boots != 0 && g_table.count(boots == 1 ? "ironboots" : "hoverboots"));
    UpdateBombs(player, adult);
}

}  // namespace itemmodels
