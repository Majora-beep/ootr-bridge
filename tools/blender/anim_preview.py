# Blender 5.0 + PyNifly: pose Link's exported NIFs with a real Skyrim animation (.hkx) and render it.
# Bone translations from the animation are dropped (except root/COM) to mimic the race skeleton's offset
# nodes, which keep Link's own bone lengths; rotations come from the animation as in game.
# usage: blender --background --python anim_preview.py -- <anim.hkx> <skeleton.hkx> <out_prefix> <frame> <nif> [nif ...]
import bpy, sys, os, math

argv = sys.argv[sys.argv.index('--') + 1:]
anim, skel_hkx, prefix, frame, nifs = argv[0], argv[1], argv[2], int(argv[3]), argv[4:]
bpy.ops.wm.read_homefile(use_empty=True)
mod_root = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(nifs[0])))), '')
arma = None
for i, nif in enumerate(nifs):
    if arma is not None:
        bpy.ops.object.select_all(action='DESELECT'); arma.select_set(True); bpy.context.view_layer.objects.active = arma
    bpy.ops.import_scene.pynifly(filepath=nif)
    if arma is None:
        arma = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
arms = [o for o in bpy.data.objects if o.type == 'ARMATURE']
print('ARMATURES', [(a.name, len(a.data.bones)) for a in arms])
# textures from the mod folder
mod = os.path.normpath(os.path.join(os.path.dirname(nifs[0]), '..', '..', '..', '..'))
for o in bpy.data.objects:
    if o.type != 'MESH' or not o.data.materials: continue
    m = o.data.materials[0]
    if not m or not m.use_nodes: continue
    for n in m.node_tree.nodes:
        k = {'Diffuse_Texture': 'BSShaderTextureSet_Diffuse'}.get(n.name)
        if k and m.get(k) and os.path.exists(os.path.join(mod, m[k])):
            n.image = bpy.data.images.load(os.path.join(mod, m[k]), check_existing=True)

for a in arms:
    bpy.ops.object.select_all(action='DESELECT'); a.select_set(True); bpy.context.view_layer.objects.active = a
    props = [p.identifier for p in bpy.ops.import_scene.pynifly_hkx.get_rna_type().properties]
    kw = {'filepath': anim}
    if 'reference_skel' in props: kw['reference_skel'] = skel_hkx
    r = bpy.ops.import_scene.pynifly_hkx(**kw)
    print('HKX_IMPORT', a.name, r, 'action', a.animation_data.action.name if a.animation_data and a.animation_data.action else None)
    act = a.animation_data.action if a.animation_data else None
    if act:
        removed = 0
        def curves(action):
            if hasattr(action, 'fcurves') and len(action.fcurves): return action.fcurves
            out = []
            for layer in getattr(action, 'layers', []):
                for strip in layer.strips:
                    for bag in strip.channelbags: out += list(bag.fcurves)
            return out
        fcs = curves(act)
        for fc in list(fcs):
            if fc.data_path.endswith('.location') and not any(k in fc.data_path for k in ('NPC Root', 'NPC COM', 'NPC')) is False:
                pass
        # drop per-bone translations except the root/COM chain
        for fc in list(fcs):
            if fc.data_path.endswith('.location') and 'COM' not in fc.data_path and 'Root' not in fc.data_path:
                try:
                    fc.mute = True; removed += 1
                except Exception: pass
        print('MUTED_LOCATION_CURVES', removed, 'of', len(fcs))
bpy.context.scene.frame_set(frame)

scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'FLAT'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 700, 1000
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 150
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
for name, loc, rot in [('front', (0, 500, 70), (math.radians(90), 0, math.radians(180))),
                       ('side', (500, 0, 70), (math.radians(90), 0, math.radians(90))),
                       ('back', (0, -500, 70), (math.radians(90), 0, 0))]:
    cam.location = loc; cam.rotation_euler = rot
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('ANIM_PREVIEW_OK')
