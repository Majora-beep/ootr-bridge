# Blender 5.0 + PyNifly: give the fitted Link Skyrim materials, split him into a body NIF and race
# head-part NIFs (face, eyes, brows, lashes, teeth, hair), and export each.
# usage: blender --background --python export_parts.py -- <fitted.blend> <template.nif> <textures dir> <tex prefix> <out dir> <name prefix>
# Never saves user preferences.
import bpy, sys, os, json

argv = sys.argv[sys.argv.index('--') + 1:]
blend, template_nif, tex_dir, tex_prefix, out_dir, prefix = argv[:6]
morph_npz = argv[6] if len(argv) > 6 else None   # optional: baked expression morphs (mesh|Morph -> offsets)
info = json.load(open(os.path.join(tex_dir, 'materials.json')))
MATS, SKIP = info['materials'], set(info['skip'])

# head part -> (source mesh names, material for the joined shape, dynamic/morphable)
HEAD_PARTS = {
    'head':   (['Face_low', 'Upper_Eyelid_low', 'Lower_Eyelid_low'], 'Mt_Face', True),
    'eyes':   (['Eye_Inner_low'], 'Mt_Eye_Inner', True),
    'brows':  (['Eyebrow_A_low'], 'Mt_Eyebrow', True),
    'lashes': (['Eyelashe_low'], 'Mt_Eyelashes', True),
    'teeth':  (['Teeth_Under_low'], 'Mt_Teeth', True),
    'hair':   (['Hairbase_Back'], 'Mt_Hairs', True),   # vanilla hair is BSDynamicTriShape too
}

bpy.ops.wm.open_mainfile(filepath=blend)
sky = bpy.data.objects['SkyrimSkeleton']
for pb in sky.pose.bones:
    for c in list(pb.constraints): pb.constraints.remove(c)
link_meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == sky]

before = set(bpy.data.objects)
bpy.ops.import_scene.pynifly(filepath=template_nif)
imported = set(bpy.data.objects) - before
template = next(o for o in imported if o.type == 'MESH' and o.name.startswith('Cuirass')).data.materials[0]
for o in imported: bpy.data.objects.remove(o)

def image(path):
    img = bpy.data.images.load(path, check_existing=True)
    img.colorspace_settings.name = 'Non-Color' if path.endswith('_n.dds') else 'sRGB'
    return img

mat_cache = {}
def skyrim_material(mat_name):
    if mat_name in mat_cache: return mat_cache[mat_name]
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
    mat_cache[mat_name] = m
    return m

def prepare(ob, mat_name):
    for attr in list(ob.data.color_attributes):
        ob.data.color_attributes.remove(attr)
    ob.data.materials.clear(); ob.data.materials.append(skyrim_material(mat_name))
    while len(ob.data.uv_layers) > 1:
        ob.data.uv_layers.remove(ob.data.uv_layers[-1])
    for v in ob.data.vertices:   # keep the 4 strongest bone weights, renormalized
        gs = sorted(((g.group, g.weight) for g in v.groups
                     if g.weight > 0 and not ob.vertex_groups[g.group].name.startswith('SBP_')), key=lambda t: -t[1])
        keep, drop = gs[:4], gs[4:]
        for gi, _ in drop: ob.vertex_groups[gi].remove([v.index])
        tot = sum(w for _, w in keep)
        if tot > 0:
            for gi, w in keep: ob.vertex_groups[gi].add([v.index], w / tot, 'REPLACE')

by_source = {o.name.split('__')[0]: o for o in link_meshes}

# Expression morphs become shape keys on the source meshes (joined parts merge keys by name);
# PyNifly writes them to <part>.tri next to the NIF.
if morph_npz:
    import numpy as np
    from mathutils import Vector
    data = np.load(morph_npz)
    added = 0
    # '_RestBasis' entries change the base mesh itself (e.g. calmer resting eyelids); apply them first.
    for key in [k for k in data.files if k.endswith('|_RestBasis')]:
        ob = by_source.get(key.split('|')[0])
        if ob is None: continue
        co = np.empty(len(ob.data.vertices) * 3); ob.data.vertices.foreach_get('co', co)
        ob.data.vertices.foreach_set('co', (co.reshape(-1, 3) + data[key]).ravel()); ob.data.update()
    for key in [k for k in data.files if not k.endswith('|_RestBasis')]:
        mesh, morph = key.split('|')
        ob = by_source.get(mesh)
        if ob is None: continue
        if ob.data.shape_keys is None: ob.shape_key_add(name='Basis', from_mix=False)
        sk = ob.shape_key_add(name=morph, from_mix=False)
        inv = ob.matrix_world.to_3x3().inverted()
        d = data[key]
        co = np.empty(len(ob.data.vertices) * 3); ob.data.vertices.foreach_get('co', co); co = co.reshape(-1, 3)
        local_d = np.array([inv @ Vector(x) for x in d]) if not ob.matrix_world.to_3x3().is_identity else d
        sk.data.foreach_set('co', (co + local_d).ravel())
        added += 1
    print('MORPHS_ADDED', added)
groups = {}
used = set()
for part, (sources, mat_name, dynamic) in HEAD_PARTS.items():
    objs = [by_source[s] for s in sources if s in by_source]
    if not objs: print('missing head part sources', part); continue
    for o in objs: used.add(o)
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs: o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    if len(objs) > 1: bpy.ops.object.join()
    ob = bpy.context.view_layer.objects.active
    ob.name = f'{prefix}_{part}'
    prepare(ob, mat_name)
    vg = ob.vertex_groups.new(name='SBP_230_HEAD')
    vg.add(list(range(len(ob.data.vertices))), 1.0, 'REPLACE')
    if dynamic: ob['pynBlockName'] = 'BSDynamicTriShape'
    groups[f'{prefix}_{part}'] = [ob]

body = []
head_objs = {o.name for objs in groups.values() for o in objs}
for ob in [o for o in bpy.data.objects if o.type == 'MESH' and o.parent == sky and o.name not in head_objs]:
    mat_name = ob.name.split('__')[-1]
    if mat_name in SKIP or mat_name not in MATS:
        print('skipping', ob.name); bpy.data.objects.remove(ob); continue
    prepare(ob, mat_name)
    vg = ob.vertex_groups.new(name='SBP_32_BODY')   # body slot partition (BSDismemberSkinInstance)
    vg.add(list(range(len(ob.data.vertices))), 1.0, 'REPLACE')
    ob.name = mat_name.replace('Mt_', 'Link_') + '_' + ob.name.split('__')[0].replace('_low', '')
    body.append(ob)
groups[f'{prefix}_body'] = body

# The imported Skyrim skeleton is flagged as a nif root, which makes PyNifly export everything under it
# whenever one shape is selected. Clear the flag so each part exports on its own.
for o in bpy.data.objects:
    if 'pynRoot' in o: del o['pynRoot']
# Vanilla armor/head NIFs have shapes and bone nodes directly under the root. Our scene still holds the
# imported skeleton's root empty (skeleton.nif:ROOT) and its extra-data empties; with shapes nested under
# that node the game can't rebind the bones to the actor's skeleton (shapes tear off to the cell origin).
for o in list(bpy.data.objects):
    if o.parent is not None and o.parent.type == 'EMPTY':
        mw = o.matrix_world.copy(); o.parent = None; o.matrix_world = mw
for o in list(bpy.data.objects):
    if o.type == 'EMPTY':
        bpy.data.objects.remove(o)
# Skyrim SE's own skeleton.nif is in LE format, and PyNifly takes the target game from the armature.
# Mark it Skyrim SE so the meshes are written as SE (BSTriShape, BS version 100).
sky['PYN_GAME'] = 'SKYRIMSE'
os.makedirs(out_dir, exist_ok=True)
props = [p.identifier for p in bpy.ops.export_scene.pynifly.get_rna_type().properties]
for name, objs in groups.items():
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs: o.select_set(True)
    # (the skeleton is found through each mesh's armature modifier; selecting it would export all its children)
    bpy.context.view_layer.objects.active = objs[0]
    kw = {'filepath': os.path.join(out_dir, name + '.nif')}
    if 'target_game' in props: kw['target_game'] = 'SKYRIMSE'
    # The remake's vertex colours are data masks (black/red/blue), not colours; Skyrim would multiply
    # the textures by them and draw Link nearly black. Don't export them.
    if 'export_colors' in props: kw['export_colors'] = False
    bpy.ops.export_scene.pynifly(**kw)
    print('EXPORTED', name, len(objs), 'shapes', sum(len(o.data.vertices) for o in objs), 'verts')
print('EXPORT_PARTS_OK')
