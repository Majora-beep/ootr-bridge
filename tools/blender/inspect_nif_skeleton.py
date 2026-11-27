# Blender 5.0 + PyNifly: import a NIF and dump its bones (name, parent, armature-space head) to JSON.
# usage: blender --background --python inspect_nif_skeleton.py -- <in.nif> <report.json>
# Never saves user preferences.
import bpy, sys, json

argv = sys.argv[sys.argv.index('--') + 1:]
nif, report_path = argv[0], argv[1]
bpy.ops.wm.read_homefile(use_empty=True)
bpy.ops.import_scene.pynifly(filepath=nif)
out = []
for ob in bpy.data.objects:
    if ob.type == 'ARMATURE':
        for b in ob.data.bones:
            out.append([b.name, b.parent.name if b.parent else None, [round(v, 3) for v in b.head_local]])
    else:
        print('OBJECT', ob.type, ob.name)
json.dump(out, open(report_path, 'w'), indent=0)
print('BONES', len(out))
