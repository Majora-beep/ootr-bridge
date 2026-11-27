# Blender 5.0: render Link's meshes from one .blend with a fixed front + side camera.
# usage: blender --background --python render_front.py -- <in.blend> <armature name> <out_prefix>
import bpy, sys, math

argv = sys.argv[sys.argv.index('--') + 1:]
blend, arm_name, prefix = argv
bpy.ops.wm.open_mainfile(filepath=blend)
arm = bpy.data.objects[arm_name]
for o in list(bpy.data.objects):
    if o.type == 'MESH' and o.parent != arm:
        bpy.data.objects.remove(o)
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 700, 1000
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 150
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
for name, loc, r in [('front', (0, 500, 70), (math.radians(90), 0, math.radians(180))),
                     ('side', (500, 0, 70), (math.radians(90), 0, math.radians(90)))]:
    cam.location = loc; cam.rotation_euler = r
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('RENDER_OK')
