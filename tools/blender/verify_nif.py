# Blender 5.0 + PyNifly: re-import an exported NIF into an empty scene, check shapes, skinning,
# shader paths and alpha, then render it with its DDS textures (resolved from the mod folder).
# usage: blender --background --python verify_nif.py -- <in.nif> <mod root> <out_prefix>
import bpy, sys, os, math, json

argv = sys.argv[sys.argv.index('--') + 1:]
nif, mod_root, prefix = argv
bpy.ops.wm.read_homefile(use_empty=True)
bpy.ops.import_scene.pynifly(filepath=nif)

report = []
for ob in bpy.data.objects:
    if ob.type != 'MESH':
        continue
    m = ob.data.materials[0] if ob.data.materials else None
    maxw = max((len([g for g in v.groups if g.weight > 0]) for v in ob.data.vertices), default=0)
    entry = dict(name=ob.name, verts=len(ob.data.vertices), groups=len(ob.vertex_groups), max_weights=maxw,
                 diffuse=m.get('BSShaderTextureSet_Diffuse') if m else None,
                 normal=m.get('BSShaderTextureSet_Normal') if m else None,
                 alpha=m.get('NiAlphaProperty_flags') if m else None,
                 armature=any(md.type == 'ARMATURE' and md.object for md in ob.modifiers))
    report.append(entry)
    # point textures at the mod folder for the preview
    if m and m.use_nodes:
        for n in m.node_tree.nodes:
            key = {'Diffuse_Texture': 'BSShaderTextureSet_Diffuse', 'Normal_Texture': 'BSShaderTextureSet_Normal'}.get(n.name)
            if key and m.get(key):
                p = os.path.join(mod_root, m[key])
                if os.path.exists(p):
                    n.image = bpy.data.images.load(p, check_existing=True)
json.dump(report, open(prefix + '_report.json', 'w'), indent=1)
print('SHAPES', len(report), 'missing_tex', [r['name'] for r in report if not (r['diffuse'] and os.path.exists(os.path.join(mod_root, r['diffuse'])))],
      'over4', [r['name'] for r in report if r['max_weights'] > 4], 'unskinned', [r['name'] for r in report if not r['armature']])

scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 900, 1000
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 150
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
for name, loc, r in [('front', (0, 400, 68), (math.radians(90), 0, math.radians(180))),
                     ('back', (0, -400, 68), (math.radians(90), 0, 0)),
                     ('face', (0, 120, 122), (math.radians(90), 0, math.radians(180)))]:
    cam.location = loc; cam.rotation_euler = r
    cam_data.ortho_scale = 30 if name == 'face' else 150
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('VERIFY_OK')
