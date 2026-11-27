# Blender 5.0 + PyNifly: import the head-part NIFs (PyNifly loads the matching .tri files as shape
# keys), then render a face close-up for each expression morph.
# usage: blender --background --python render_expressions.py -- <mod root> <out_prefix> <nif> [nif ...]
import bpy, sys, os, math

argv = sys.argv[sys.argv.index('--') + 1:]
mod_root, prefix, nifs = argv[0], argv[1], argv[2:]
bpy.ops.wm.read_homefile(use_empty=True)
for nif in nifs:
    bpy.ops.import_scene.pynifly(filepath=nif)
objs = [o for o in bpy.data.objects if o.type == 'MESH']
keys = set()
for o in objs:
    m = o.data.materials[0] if o.data.materials else None
    if m and m.use_nodes:
        for n in m.node_tree.nodes:
            k = {'Diffuse_Texture': 'BSShaderTextureSet_Diffuse', 'Normal_Texture': 'BSShaderTextureSet_Normal'}.get(n.name)
            if k and m.get(k) and os.path.exists(os.path.join(mod_root, m[k])):
                n.image = bpy.data.images.load(os.path.join(mod_root, m[k]), check_existing=True)
    if o.data.shape_keys:
        keys |= {k.name for k in o.data.shape_keys.key_blocks if k.name != 'Basis'}
print('SHAPE_KEYS', len(keys), sorted(keys))

scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'FLAT' if os.environ.get('FLAT') else 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 420, 460
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 22
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
cam.location = (0, 150, 125); cam.rotation_euler = (math.radians(90), 0, math.radians(180))

def setkey(name):
    for o in objs:
        if not o.data.shape_keys: continue
        for k in o.data.shape_keys.key_blocks:
            if k.name != 'Basis':
                k.value = 1.0 if k.name in name else 0.0

shots = [('neutral', []), ('blink', ['Blink.L', 'Blink.R', 'BlinkLeft', 'BlinkRight']),
         ('combat_anger', ['CombatAnger']), ('combat_shout', ['CombatShout']), ('pain', ['DialogueFear']),
         ('happy', ['MoodHappy']), ('surprise', ['MoodSurprise']), ('sad', ['MoodSad']),
         ('aah', ['Aah']), ('oohq', ['OohQ']), ('look_left', ['Look.L', 'LookLeft']), ('brows_up', ['BrowUp.L', 'BrowUp.R', 'BrowUpLeft', 'BrowUpRight'])]
for tag, names in shots:
    setkey(names)
    bpy.context.view_layer.update()
    scene.render.filepath = f'{prefix}_{tag}.png'
    bpy.ops.render.render(write_still=True)
print('EXPR_OK', [s[0] for s in shots])
