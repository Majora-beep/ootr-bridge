# Blender 5.0 + PyNifly: give the fitted Link Skyrim materials and export a Skyrim SE NIF.
# usage: blender --background --python export_nif.py -- <fitted.blend> <template.nif> <textures dir> <tex prefix> <out.nif>
#   tex prefix: path written into the NIF, e.g. textures\oot\link\adult
# Never saves user preferences.
import bpy, sys, os, json

argv = sys.argv[sys.argv.index('--') + 1:]
blend, template_nif, tex_dir, tex_prefix, out_nif = argv
info = json.load(open(os.path.join(tex_dir, 'materials.json')))
MATS, SKIP = info['materials'], set(info['skip'])

bpy.ops.wm.open_mainfile(filepath=blend)
sky = bpy.data.objects['SkyrimSkeleton']
link_meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == sky]
# The skeleton's collision capsules were removed in the fit step; drop the bone constraints that pointed at them.
for pb in sky.pose.bones:
    for c in list(pb.constraints):
        pb.constraints.remove(c)

# Template material from a vanilla armor NIF (Skyrim default lighting shader + alpha test node).
before = set(bpy.data.objects)
bpy.ops.import_scene.pynifly(filepath=template_nif)
imported = set(bpy.data.objects) - before
template = next(o for o in imported if o.type == 'MESH' and o.name.startswith('Cuirass')).data.materials[0]
for o in imported:
    bpy.data.objects.remove(o)

def image(path):
    img = bpy.data.images.load(path, check_existing=True)
    img.colorspace_settings.name = 'Non-Color' if path.endswith('_n.dds') else 'sRGB'
    return img

exported = []
for ob in link_meshes:
    mat_name = ob.name.split('__')[-1]
    if mat_name in SKIP or mat_name not in MATS:
        print('skipping', ob.name); bpy.data.objects.remove(ob); continue
    spec = MATS[mat_name]
    m = template.copy(); m.name = 'Link_' + mat_name
    nodes = m.node_tree.nodes
    nodes['Diffuse_Texture'].image = image(os.path.join(tex_dir, spec['diffuse']))
    nodes['Normal_Texture'].image = image(os.path.join(tex_dir, spec['normal']))
    m['BSShaderTextureSet_Diffuse'] = tex_prefix + '\\' + spec['diffuse']
    m['BSShaderTextureSet_Normal'] = tex_prefix + '\\' + spec['normal']
    sh = nodes['SkyrimShader:Default']
    sh.inputs['Glossiness'].default_value = 40.0 if spec['metal'] else 12.0
    sh.inputs['Specular Str'].default_value = 1.0
    if spec['cutout']:
        nodes['AlphaProperty'].inputs['Alpha Threshold'].default_value = 128
    else:
        nodes.remove(nodes['AlphaProperty'])
        for k in ('NiAlphaProperty_flags', 'NiAlphaProperty_threshold'):
            if k in m: del m[k]
    ob.data.materials.clear(); ob.data.materials.append(m)

    # Skyrim SE: one UV set, max 4 bone weights per vertex.
    while len(ob.data.uv_layers) > 1:
        ob.data.uv_layers.remove(ob.data.uv_layers[-1])
    # Keep each vertex's 4 strongest weights and renormalize (the Blender operators don't apply headless).
    for v in ob.data.vertices:
        gs = sorted(((g.group, g.weight) for g in v.groups if g.weight > 0), key=lambda t: -t[1])
        keep, drop = gs[:4], gs[4:]
        for gi, _ in drop:
            ob.vertex_groups[gi].remove([v.index])
        total = sum(w for _, w in keep)
        if total > 0:
            for gi, w in keep:
                ob.vertex_groups[gi].add([v.index], w / total, 'REPLACE')
    ob.name = mat_name.replace('Mt_', 'Link_') + '_' + ob.name.split('__')[0].replace('_low', '')
    exported.append(ob)

os.makedirs(os.path.dirname(out_nif), exist_ok=True)
bpy.ops.object.select_all(action='DESELECT')
for ob in exported:
    ob.select_set(True)
sky.select_set(True)
bpy.context.view_layer.objects.active = exported[0]
props = [p.identifier for p in bpy.ops.export_scene.pynifly.get_rna_type().properties]
print('EXPORT_PROPS', props)
kw = {'filepath': out_nif}
if 'target_game' in props: kw['target_game'] = 'SKYRIMSE'
bpy.ops.export_scene.pynifly(**kw)
print('EXPORT_OK', len(exported), 'shapes ->', out_nif)
