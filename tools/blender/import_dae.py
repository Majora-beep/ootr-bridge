# Blender 3.6 (has the Collada importer): import one exported DAE and save it as .blend.
# usage: blender --background --factory-startup --python import_dae.py -- <in.dae> <out.blend> <report.json>
# Never saves user preferences.
import bpy, sys, json, os

argv = sys.argv[sys.argv.index('--') + 1:]
dae, out_blend, report_path = argv[0], argv[1], argv[2]

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.wm.collada_import(filepath=dae, fix_orientation=False, auto_connect=False,
                          find_chains=False, import_units=False, keep_bind_info=True)

report = {'meshes': [], 'armatures': [], 'images': []}
for ob in bpy.data.objects:
    if ob.type == 'ARMATURE':
        bones = ob.data.bones
        report['armatures'].append({
            'name': ob.name, 'bone_count': len(bones),
            'roots': [b.name for b in bones if b.parent is None],
            'bones': [[b.name, b.parent.name if b.parent else None,
                       [round(v, 4) for v in b.head_local]] for b in bones],
        })
    elif ob.type == 'MESH':
        me = ob.data
        report['meshes'].append({
            'name': ob.name, 'verts': len(me.vertices), 'faces': len(me.polygons),
            'groups': len(ob.vertex_groups), 'uv_layers': len(me.uv_layers),
            'materials': [m.name for m in me.materials if m],
            'parent': ob.parent.name if ob.parent else None,
            'dims': [round(v, 4) for v in ob.dimensions],
        })
for img in bpy.data.images:
    report['images'].append([img.name, os.path.basename(img.filepath), list(img.size)])

os.makedirs(os.path.dirname(out_blend), exist_ok=True)
bpy.ops.wm.save_as_mainfile(filepath=out_blend)
with open(report_path, 'w', encoding='utf-8') as f:
    json.dump(report, f, indent=1)
print('IMPORT_OK', len(report['meshes']), 'meshes', [a['bone_count'] for a in report['armatures']], 'bones')
