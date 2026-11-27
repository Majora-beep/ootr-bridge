# Blender 5.0: render the original (scaled, unfitted) Link next to the fitted one, front and side,
# same camera, so the fit's distortions are easy to see.
# usage: blender --background --python compare_fit.py -- <scaled.blend> <fitted.blend> <out_prefix>
import bpy, sys, math

argv = sys.argv[sys.argv.index('--') + 1:]
scaled, fitted, prefix = argv
bpy.ops.wm.open_mainfile(filepath=scaled)
# keep only Link's meshes + armature from the scaled file
for o in list(bpy.data.objects):
    if o.type == 'MESH' and (o.parent is None or o.parent.name != 'LinkArmature'):
        bpy.data.objects.remove(o)
for o in bpy.data.objects:
    if o.parent and o.parent.name == 'LinkArmature' or o.name == 'LinkArmature':
        o.location.x -= 45
with bpy.data.libraries.load(fitted) as (src, dst):
    dst.objects = [n for n in src.objects]
for o in dst.objects:
    if o is None: continue
    if (o.type == 'MESH' and o.parent and o.parent.name == 'SkyrimSkeleton') or o.name == 'SkyrimSkeleton':
        bpy.context.scene.collection.objects.link(o)
        if o.type == 'ARMATURE':
            o.location.x += 45
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 1400, 1000
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 190
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
for name, loc, r in [('front', (0, 500, 68), (math.radians(90), 0, math.radians(180)))]:
    cam.location = loc; cam.rotation_euler = r
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('COMPARE_OK')
