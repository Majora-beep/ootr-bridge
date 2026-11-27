"""Write tools/nif_template.nif: the shader template the bridge NIF exporters copy their settings from, without the
race body NIF (mod/meshes/oot/link/adult/linkadult_body.nif, made by the Blender race pipeline that the bridge itself
doesn't need).

The exporters (export_oot_skeleton_nif.py, and through it export_navi_nif.py / export_item_nifs.py) only read three
shapes' BSLightingShaderProperty fields and one NiAlphaProperty from that body NIF: Link_Angin_Hood_B (cloth),
Link_Hand_Hand (skin) and Link_Feather_Feather (cut-out alpha). This copies exactly those settings onto three
one-triangle shapes, so the template holds no model geometry at all and can ship with the repo.

    python -I tools/make_nif_template.py [source body nif]      (default: the race body NIF above)
out: tools/nif_template.nif
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "work" / "pyn_all" / "io_scene_nifly"))
from pyn import pynifly  # noqa: E402

SRC = ROOT / "mod" / "meshes" / "oot" / "link" / "adult" / "linkadult_body.nif"
OUT = ROOT / "tools" / "nif_template.nif"
SHAPES = ["Link_Angin_Hood_B", "Link_Hand_Hand", "Link_Feather_Feather"]


def main() -> None:
    src = pynifly.NifFile(str(Path(sys.argv[1]) if len(sys.argv) > 1 else SRC))
    by = {s.name: s for s in src.shapes}
    nif = pynifly.NifFile()
    nif.initialize("SKYRIMSE", str(OUT))
    verts = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    for name in SHAPES:
        t = by[name]
        sh = nif.createShapeFromData(name, verts, [(0, 1, 2)], [(0.0, 0.0), (1.0, 0.0), (0.0, 1.0)],
                                     [(0.0, 0.0, 1.0)] * 3)
        for f, _ in type(t.shader.properties)._fields_:
            setattr(sh.shader.properties, f, getattr(t.shader.properties, f))
        sh.shader.name = name
        sh.save_shader_attributes()
        if t.has_alpha_property:
            sh.has_alpha_property = True
            sh.alpha_property.properties.flags = t.alpha_property.properties.flags
            sh.alpha_property.properties.threshold = t.alpha_property.properties.threshold
            sh.save_alpha_property()
    nif.save()
    print("wrote", OUT)


if __name__ == "__main__":
    main()
