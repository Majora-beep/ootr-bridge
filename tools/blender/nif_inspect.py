# Blender 5.0 (for PyNifly's library): print the low-level structure of NIF shapes so a working
# vanilla NIF can be compared with ours: block type, shader type/flags/alpha, vertex colours,
# skinning, bounds, partitions.
# usage: blender --background --python nif_inspect.py -- <nif> [nif ...]
import sys, addon_utils
addon_utils.enable('io_scene_nifly')
from io_scene_nifly.pyn.blocks.niffile import NifFile

for path in sys.argv[sys.argv.index('--') + 1:]:
    nif = NifFile(path)
    print(f'=== {path.split(chr(92))[-1]}  game={nif.game}  root={nif.rootName}')
    for s in nif.shapes[:6]:
        sh = s.shader
        p = sh.properties
        def g(obj, *names):
            for n in names:
                if hasattr(obj, n):
                    v = getattr(obj, n)
                    return v
            return None
        fields = {}
        for n in ('Shader_Type', 'Shader_Flags_1', 'Shader_Flags_2', 'Alpha', 'Glossiness', 'Spec_Str',
                  'Emissive_Mult', 'UV_Scale_U', 'UV_Scale_V'):
            v = g(p, n)
            if v is not None: fields[n] = (hex(v) if isinstance(v, int) else round(v, 3))
        try:
            fl1 = sh.properties.Shader_Flags_1; fl2 = sh.properties.Shader_Flags_2
            from io_scene_nifly.pyn.nifdefs import ShaderFlags1, ShaderFlags2
            fields['flags1'] = ShaderFlags1(fl1).fullname
            fields['flags2'] = ShaderFlags2(fl2).fullname
        except Exception as e:
            fields['flagerr'] = str(e)
        try: colors = s.colors; ncol = len(colors) if colors else 0
        except Exception: colors, ncol = None, 'n/a'
        col_sample = [tuple(round(c, 2) for c in colors[i]) for i in range(min(3, ncol))] if ncol and ncol != 'n/a' else []
        min_alpha = round(min(c[3] for c in colors), 2) if ncol and ncol != 'n/a' else None
        try: bones = s.bone_names
        except Exception: bones = []
        try: alpha = s.has_alpha_property and s.alpha_property.properties
        except Exception: alpha = None
        print(f'  - {s.name}  block={s.blockname}  verts={len(s.verts)}  bones={len(bones)}  colors={ncol} min_alpha={min_alpha} sample={col_sample}')
        print(f'      shader={sh.blockname} {fields}')
        if alpha: print(f'      alpha flags={alpha.flags} threshold={alpha.threshold}')
        try:
            print(f'      textures: {sh.textures}')
        except Exception: pass
