# Blender 5.0 + PyNifly. Stage 1 of the fit: put Link in Skyrim's axes and scale, import Skyrim's
# skeleton and male body, report joint mismatches, and render a front/side comparison.
# usage: blender --background --python fit_measure.py -- <link_raw.blend> <skeleton.nif> <malebody.nif> <out_dir>
# Never saves user preferences.
import bpy, sys, os, json, math
from mathutils import Matrix, Vector

sys.path.insert(0, os.path.dirname(__file__))
from bone_map import FIT_CHAINS

argv = sys.argv[sys.argv.index('--') + 1:]
raw_blend, skel_nif, body_nif, out_dir = argv
os.makedirs(out_dir, exist_ok=True)

bpy.ops.wm.open_mainfile(filepath=raw_blend)
link_arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
link_arm.name = 'LinkArmature'
link_meshes = [o for o in bpy.data.objects if o.type == 'MESH']

# Y-up, +Z forward, left = +X  ->  Z-up, +Y forward, left = -X, scaled so the Head joints match.
R = Matrix(((-1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
OOT_HEAD_Y = link_arm.data.bones['Head'].head_local.y

before = set(bpy.data.objects)
bpy.ops.import_scene.pynifly(filepath=skel_nif)
skel_objs = [o for o in bpy.data.objects if o not in before]
sky_arm = next(o for o in skel_objs if o.type == 'ARMATURE')
sky_arm.name = 'SkyrimSkeleton'
for o in skel_objs:
    if o.type == 'MESH':
        bpy.data.objects.remove(o)
sky = {b.name: sky_arm.matrix_world @ b.head_local for b in sky_arm.data.bones}
scale = sky['NPC Head'].z / OOT_HEAD_Y

link_arm.matrix_world = Matrix.Scale(scale, 4) @ R
bpy.ops.object.select_all(action='DESELECT')
for o in [link_arm] + link_meshes:
    o.select_set(True)
bpy.context.view_layer.objects.active = link_arm
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

link = {b.name: link_arm.matrix_world @ b.head_local for b in link_arm.data.bones}
report = {'scale': scale, 'joints': []}
for chain in FIT_CHAINS:
    for oot, sk in chain:
        d = (link[oot] - sky[sk])
        report['joints'].append([oot, sk, [round(v, 2) for v in link[oot]], [round(v, 2) for v in sky[sk]], round(d.length, 2)])
for chain in FIT_CHAINS:
    for (a, sa), (b, sb) in zip(chain, chain[1:]):
        report.setdefault('lengths', []).append([a + '->' + b, round((link[b] - link[a]).length, 2), round((sky[sb] - sky[sa]).length, 2)])

# Skyrim male body for comparison, moved to the side.
before = set(bpy.data.objects)
bpy.ops.import_scene.pynifly(filepath=body_nif)
for o in set(bpy.data.objects) - before:
    if o.type == 'MESH':
        o.location.x += 70
    elif o.type == 'ARMATURE':
        o.location.x += 70

# Render front and side views with Workbench (texture colours where the importer linked them).
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 1200, 1000
scene.render.film_transparent = False
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 170
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
for name, loc, rot in [('front', (35, -400, 65), (math.radians(90), 0, 0)),
                       ('side', (400, 0, 65), (math.radians(90), 0, math.radians(90)))]:
    cam.location = loc; cam.rotation_euler = rot
    scene.render.filepath = os.path.join(out_dir, f'compare_{name}.png')
    bpy.ops.render.render(write_still=True)

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out_dir, 'adult_link_scaled.blend'))
json.dump(report, open(os.path.join(out_dir, 'fit_report.json'), 'w'), indent=1)
print('FIT_MEASURE_OK scale', scale)
