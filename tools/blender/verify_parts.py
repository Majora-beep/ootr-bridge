# Blender 5.0 + PyNifly: import several NIFs into one scene (body + head parts), report per shape
# (block type, verts, bones, partitions, textures), and render the assembled face and full body.
# usage: blender --background --python verify_parts.py -- <mod root> <out_prefix> <nif> [nif ...]
import bpy, sys, os, math, json

argv = sys.argv[sys.argv.index('--') + 1:]
mod_root, prefix, nifs = argv[0], argv[1], argv[2:]
bpy.ops.wm.read_homefile(use_empty=True)
report = []
for nif in nifs:
    before = set(bpy.data.objects)
    bpy.ops.import_scene.pynifly(filepath=nif)
    for ob in set(bpy.data.objects) - before:
        if ob.type != 'MESH': continue
        m = ob.data.materials[0] if ob.data.materials else None
        groups = [g.name for g in ob.vertex_groups]
        report.append(dict(file=os.path.basename(nif), shape=ob.name, block=ob.get('pynBlockName', ''),
                           verts=len(ob.data.vertices),
                           bones=len([g for g in groups if not g.startswith('SBP_')]),
                           partitions=[g for g in groups if g.startswith('SBP_')],
                           diffuse=m.get('BSShaderTextureSet_Diffuse') if m else None,
                           tex_ok=bool(m and m.get('BSShaderTextureSet_Diffuse') and os.path.exists(os.path.join(mod_root, m['BSShaderTextureSet_Diffuse'])))))
        if m and m.use_nodes:
            for n in m.node_tree.nodes:
                key = {'Diffuse_Texture': 'BSShaderTextureSet_Diffuse', 'Normal_Texture': 'BSShaderTextureSet_Normal'}.get(n.name)
                if key and m.get(key) and os.path.exists(os.path.join(mod_root, m[key])):
                    n.image = bpy.data.images.load(os.path.join(mod_root, m[key]), check_existing=True)
json.dump(report, open(prefix + '_report.json', 'w'), indent=1)
for r in report:
    print('PART %-22s %-40s %-18s %6d v %3d bones %s tex=%s' % (r['file'], r['shape'][:40], r['block'], r['verts'], r['bones'], r['partitions'], r['tex_ok']))

scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 800, 900
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
head_z = 128
for name, loc, r, sc in [('face', (0, 150, head_z), (math.radians(90), 0, math.radians(180)), 32),
                         ('face34', (60, 140, head_z), (math.radians(90), 0, math.radians(180 - 25)), 36),
                         ('body', (0, 500, 72), (math.radians(90), 0, math.radians(180)), 160)]:
    cam.location = loc; cam.rotation_euler = r; cam_data.ortho_scale = sc
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('VERIFY_PARTS_OK')
