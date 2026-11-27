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
RE::NiPointer<RE::NiNode> g_bombHost;  // kept alive: the old root may go when the model is rebuilt (age switch)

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

// After the live pose: Link holds the remake's Pose_Hook while the hookshot pulls him (no pull clip in the remake).
void PoseOverlay() {
    const float w = itemtools::PullPoseWeight();
    if (w <= 0.0f || g_linkChild || !LoadMantleAnims()) return;
    // 2026-11-26 test: Pose_Hook alone stood Link upright ("hookshot pull animation link still stands still"): the
    // remake's Jump in mid-air (legs drawn up) for the body, Pose_Hook's raised hookshot arm over it
    static int clip = -2, jump = -2;
    if (clip == -2) {
        clip = g_mantleAnims.Find("Pose_Hook");
        jump = g_mantleAnims.Find("Jump");
        if (clip < 0 || jump < 0) spdlog::warn("item models: Pose_Hook/Jump missing from OoTBridgeLinkAnims.bin (re-run tools/bake_link_anims.py)");
    }
    swim::Overlay(jump, 0.6f, w, false, false);
    swim::Overlay(clip, 0.5f, w, false, true);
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

// every pose overlay of the item code, after the live pose
void PoseOverlays() {
    HammerHoldOverlay();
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

void AimHammer() {
    auto it = g_table.find("hammer");
    if (it == g_table.end()) return;
    auto* l = LinkJoint("Weapon_L");
    for (auto& p : it->second) {
        if (!p.node || !l) continue;
        p.node->local.rotate = p.rot;  // the joint's frame (the model notes)
        const RE::NiPoint3 handle{l->world.rotate.entry[0][2], l->world.rotate.entry[1][2], l->world.rotate.entry[2][2]};
        // the right hand's place: 0.35 m up the handle from the left hand (the user's OoT reference screenshot,
        // 2026-11-27: left hand by the pommel in front, right hand mid-handle by the hip, the head low behind him)
        const RE::NiPoint3 grip2 = l->world.translate + handle * (0.35f * kModelUnits * l->world.scale);
        auto* player = RE::PlayerCharacter::GetSingleton();
        const float h = player ? player->GetAngleZ() : 0.0f;
        RE::NiPoint3 pole{std::cos(h) * 0.6f, -std::sin(h) * 0.6f, -1.0f};  // down, and out to Link's right
        pole.Unitize();
        static bool logged = false;
        // 2026-11-27: the right-arm IK onto this point made the grip worse in game ("hammer position is even worse
        // now"): off until OoT's own standing hold is known (a reference screenshot of the remake)
        const bool ok = g_settings.hammerTwoHand && ReachRightHand(grip2, pole);
        if (!logged) {
            logged = true;
            spdlog::info("item models: hammer two-handed: right hand {} onto the handle", ok ? "bent" : "NOT bent (arm joints missing)");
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
RE::NiNode* LoadSkyrimModelCopy(const char* path) {
    auto* m = MakeGearCopy(path, 4);
    if (!m || !m->AsFadeNode()) return m;
    auto* plain = RE::NiNode::Create(static_cast<std::uint16_t>(m->GetChildren().size()));
    if (!plain) return m;
    plain->name = m->name;
    plain->local = m->local;
    RE::NiPointer<RE::NiNode> hold(m);  // the old root goes when the last child has moved
    for (std::uint32_t i = 0; i < m->GetChildren().size(); ++i) {
        RE::NiPointer<RE::NiAVObject> ch;
        m->DetachChildAt(i, ch);
        if (ch) plain->AttachChild(ch.get(), true);
    }
    return plain;
}
RE::NiPointer<RE::NiNode> g_nockHost;  // kept alive: the old root may go when the model is rebuilt (age switch)

void UpdateNockedArrow(RE::PlayerCharacter* player, bool adult) {
    const char* model = adult ? itemtools::NockedArrowModel(player) : nullptr;
    if (g_nockHost.get() != g_link.root.get() || (g_nockNode && (!model || g_nockModel != model))) {
        if (g_nockNode && g_nockHost) g_nockHost->DetachChild(g_nockNode.get());
        g_nockNode.reset();
        g_nockHost = g_link.root;
    }
    auto* l = LinkJoint("Weapon_L");
    auto* r = LinkJoint("Weapon_R");
    if (!model || !g_nockHost || !l || !r) return;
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
        spdlog::info("item models: nocked arrow from {} ({} quiver branch hidden)", model, hidden);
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
    g_nockNode->local.translate = WorldToRoot(l->world.translate);
    g_nockNode->local.rotate = g_link.root->world.rotate.Transpose() * w;
    g_nockNode->local.scale = 1.0f / (g_link.root->world.scale > 1e-4f ? g_link.root->world.scale : 1.0f);  // Skyrim size
    RE::NiUpdateData u{};
    g_nockNode->Update(u);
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

void ShowWorld(WorldPool& pool, const char* table, const std::vector<std::pair<RE::NiPoint3, RE::NiMatrix3>>& at) {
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
        n->local.scale = 1.0f;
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
    ShowWorld(g_seedPool, "dekuseed", seeds);
}

void Update(RE::PlayerCharacter* player) {
    if (!g_tried) LoadTable();
    if (g_table.empty() || !g_link.root || !player) return;
    const bool adult = !g_linkChild;
    const int hook = adult ? itemtools::HookShown() : 0;
    ShowSet("hammer", adult && itemtools::HammerActive());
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
    UpdateChildFlight();
    itemget::UpdateHeld();
}

}  // namespace itemmodels
