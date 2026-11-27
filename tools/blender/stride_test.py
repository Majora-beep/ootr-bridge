# Blender 5.0: render a walking/running stride (one leg forward, one back) from front and side.
# usage: blender --background --python stride_test.py -- <in.blend> <out_prefix>
import bpy, sys, math
from mathutils import Euler

argv = sys.argv[sys.argv.index('--') + 1:]
blend, prefix = argv
bpy.ops.wm.open_mainfile(filepath=blend)
sky = bpy.data.objects['SkyrimSkeleton']
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 1000, 900
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 150
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
pb = sky.pose.bones
def rot(name, x=0, y=0, z=0):
    b = pb[name]; b.rotation_mode = 'XYZ'
    b.rotation_euler = Euler((math.radians(x), math.radians(y), math.radians(z)))
rot('NPC Thigh.L', -50, 0, 0); rot('NPC Calf.L', 45, 0, 0)
rot('NPC Thigh.R', 30, 0, 0);  rot('NPC Calf.R', 35, 0, 0)
bpy.context.view_layer.update()
for name, loc, r in [('front', (0, 400, 70), (math.radians(90), 0, math.radians(180))),
                     ('side', (400, 0, 70), (math.radians(90), 0, math.radians(90)))]:
    cam.location = loc; cam.rotation_euler = r
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('STRIDE_OK')
