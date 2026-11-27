# Blender 5.0: close-up renders around one bone (e.g. a hand) from several directions.
# usage: blender --background --python render_closeup.py -- <in.blend> <armature> <bone> <ortho_scale> <out_prefix>
import bpy, sys, math
from mathutils import Vector

argv = sys.argv[sys.argv.index('--') + 1:]
blend, arm_name, bone, scale, prefix = argv
bpy.ops.wm.open_mainfile(filepath=blend)
arm = bpy.data.objects[arm_name]
for o in list(bpy.data.objects):
    if o.type == 'MESH' and o.parent != arm:
        bpy.data.objects.remove(o)
c = arm.matrix_world @ arm.data.bones[bone].head_local
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 600, 600
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = float(scale)
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam
views = {'front': (Vector((0, 300, 0)), (math.radians(90), 0, math.radians(180))),
         'side': (Vector((300 if c.x >= 0 else -300, 0, 0)), (math.radians(90), 0, math.radians(90 if c.x >= 0 else -90))),
         'below': (Vector((0, 0, -300)), (math.radians(180), 0, 0))}
for name, (off, rot) in views.items():
    cam.location = c + off; cam.rotation_euler = rot
    scene.render.filepath = f'{prefix}_{name}.png'
    bpy.ops.render.render(write_still=True)
print('CLOSEUP_OK')
