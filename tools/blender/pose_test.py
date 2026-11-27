# Blender 5.0: render the fitted Link in rest pose and a test pose driven by Skyrim's skeleton.
# usage: blender --background --python pose_test.py -- <adult_link_fitted.blend> <out_dir>
import bpy, sys, os, math
from mathutils import Euler

argv = sys.argv[sys.argv.index('--') + 1:]
blend, out_dir = argv
bpy.ops.wm.open_mainfile(filepath=blend)
sky = bpy.data.objects['SkyrimSkeleton']
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'TEXTURE'
scene.render.resolution_x, scene.render.resolution_y = 1400, 900
cam_data = bpy.data.cameras.new('cam'); cam_data.type = 'ORTHO'; cam_data.ortho_scale = 230
cam = bpy.data.objects.new('cam', cam_data); scene.collection.objects.link(cam); scene.camera = cam

def shoot(tag):
    for name, loc, rot in [('front', (0, 400, 70), (math.radians(90), 0, math.radians(180))),
                           ('side', (400, 0, 70), (math.radians(90), 0, math.radians(90)))]:
        cam.location = loc; cam.rotation_euler = rot
        scene.render.filepath = os.path.join(out_dir, f'pose_{tag}_{name}.png')
        bpy.ops.render.render(write_still=True)

shoot('rest')
pb = sky.pose.bones
def rot(name, x=0, y=0, z=0):
    b = pb[name]; b.rotation_mode = 'XYZ'
    b.rotation_euler = Euler((math.radians(x), math.radians(y), math.radians(z)))
# A walking/fighting-ish test pose: one arm raised, other forward, knee bent, head turned, torso twist.
rot('NPC UpperArm.R', 0, 0, 70)
rot('NPC Forearm.R', 0, 0, 45)
rot('NPC UpperArm.L', 0, 50, 0)
rot('NPC Thigh.L', -40, 0, 0)
rot('NPC Calf.L', 60, 0, 0)
rot('NPC Head', 0, 25, 0)
rot('NPC Spine1', 0, 15, 0)
bpy.context.view_layer.update()
shoot('posed')
print('POSE_TEST_OK')
