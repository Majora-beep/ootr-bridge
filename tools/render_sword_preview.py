"""Blender preview of a sword from tools/make_hylian_swords.py --preview (work/sword_preview/<key>/<key>.obj).

    blender -b -P tools/render_sword_preview.py -- <obj> <out_dir> [guard_z,guard_width]

Renders <out_dir>/front.png (sword and scabbard side by side, flat of the blade to the camera), hilt.png (a three-
quarter close-up of the hilt) and sheathed.png (the sword in its scabbard, three-quarter). The OBJ is Skyrim's frame
(blade +Y, flat facing Z); Blender's OBJ import turns that Y-up into its Z-up, so the blade stands upright and the
flat faces -Y.
"""
import math
import sys
from pathlib import Path

import bpy
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:]
obj_path, out_dir = Path(argv[0]).resolve(), Path(argv[1]).resolve()
# optional third argument "z,width": where the guard close-up looks and how wide it frames (units)
GUARD_Z, GUARD_W = (float(v) for v in (argv[2] if len(argv) > 2 else "8,22").split(","))
out_dir.mkdir(parents=True, exist_ok=True)

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.wm.obj_import(filepath=str(obj_path))
objs = [o for o in bpy.context.scene.objects if o.type == "MESH"]
scene = bpy.context.scene

# materials: metal-ish for the blade and bezel, self-lit gem, additive glow
for o in objs:
    for slot in o.material_slots:
        m = slot.material
        if m is None:
            continue
        m.use_nodes = True
        nt = m.node_tree
        bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        name = o.name.lower()
        if "glow" in name:
            nt.nodes.clear()
            out = nt.nodes.new("ShaderNodeOutputMaterial")
            em = nt.nodes.new("ShaderNodeEmission")
            em.inputs["Color"].default_value = (0.45, 0.95, 0.9, 1)
            em.inputs["Strength"].default_value = 0.12
            tr = nt.nodes.new("ShaderNodeBsdfTransparent")
            add = nt.nodes.new("ShaderNodeAddShader")
            nt.links.new(em.outputs[0], add.inputs[0])
            nt.links.new(tr.outputs[0], add.inputs[1])
            nt.links.new(add.outputs[0], out.inputs[0])
            try:
                m.surface_render_method = "BLENDED"
            except Exception:
                pass
            continue
        if bsdf is None:
            continue
        metal = 0.0
        rough = 0.45
        if "blade" in name:
            metal, rough = 0.55, 0.22
        elif "gold" in name:
            metal, rough = 0.9, 0.3
        elif "gem" in name:
            rough = 0.08
            bsdf.inputs["Emission Strength"].default_value = 0.6
            tex = next((n for n in nt.nodes if n.type == "TEX_IMAGE"), None)
            if tex:
                nt.links.new(tex.outputs["Color"], bsdf.inputs["Emission Color"])
        elif "scb" in name:
            metal, rough = 0.35, 0.35
        else:
            metal, rough = 0.35, 0.4
        bsdf.inputs["Metallic"].default_value = metal
        bsdf.inputs["Roughness"].default_value = rough
        # a normal map, where the shape has one next to its colour map
        tex = next((n for n in nt.nodes if n.type == "TEX_IMAGE"), None)
        if tex and tex.image:
            npath = obj_path.resolve().parent / Path(tex.image.filepath).name.replace("_d.png", "_n.png")
            if npath.exists() and ("scb" in name or "blade" in name):
                ni = nt.nodes.new("ShaderNodeTexImage")
                ni.image = bpy.data.images.load(str(npath))
                ni.image.colorspace_settings.name = "Non-Color"
                nm = nt.nodes.new("ShaderNodeNormalMap")
                # the generator writes DirectX normal maps (green = down the image); Blender reads OpenGL: flip green
                sep = nt.nodes.new("ShaderNodeSeparateColor")
                inv = nt.nodes.new("ShaderNodeMath")
                inv.operation = "SUBTRACT"
                inv.inputs[0].default_value = 1.0
                comb = nt.nodes.new("ShaderNodeCombineColor")
                nt.links.new(ni.outputs["Color"], sep.inputs["Color"])
                nt.links.new(sep.outputs["Red"], comb.inputs["Red"])
                nt.links.new(sep.outputs["Green"], inv.inputs[1])
                nt.links.new(inv.outputs[0], comb.inputs["Green"])
                nt.links.new(sep.outputs["Blue"], comb.inputs["Blue"])
                nt.links.new(comb.outputs["Color"], nm.inputs["Color"])
                nt.links.new(nm.outputs["Normal"], bsdf.inputs["Normal"])

scb = next(o for o in objs if o.name.lower().startswith("scb"))
sword = [o for o in objs if o is not scb]

# world and lights
world = bpy.data.worlds.new("w")
scene.world = world
world.use_nodes = True
bg = world.node_tree.nodes["Background"]
bg.inputs["Color"].default_value = (0.42, 0.47, 0.52, 1)
bg.inputs["Strength"].default_value = 0.9


def light(kind, loc, energy, rot=None, size=None):
    d = bpy.data.lights.new(kind + str(len(bpy.data.lights)), kind)
    d.energy = energy
    if size and kind == "AREA":
        d.size = size
    o = bpy.data.objects.new(d.name, d)
    o.location = loc
    if rot:
        o.rotation_euler = rot
    scene.collection.objects.link(o)
    return o


light("SUN", (0, 0, 0), 3.0, rot=(math.radians(50), math.radians(-25), math.radians(-30)))
light("AREA", (-40, -60, 60), 40000, rot=(math.radians(60), 0, math.radians(-30)), size=60)
light("AREA", (50, 40, 40), 15000, rot=(math.radians(-60), 0, math.radians(140)), size=60)

cam_d = bpy.data.cameras.new("cam")
cam_d.type = "ORTHO"
cam = bpy.data.objects.new("cam", cam_d)
scene.collection.objects.link(cam)
scene.camera = cam

try:
    scene.render.engine = "BLENDER_EEVEE"
except Exception:
    scene.render.engine = "BLENDER_EEVEE_NEXT"
scene.render.film_transparent = False
scene.view_settings.view_transform = "Standard"


def look(target, direction, dist=300):
    d = Vector(direction).normalized()
    cam.location = Vector(target) - d * dist
    cam.rotation_euler = d.to_track_quat("-Z", "Z").to_euler()


def render(path, w, h, scale):
    scene.render.resolution_x, scene.render.resolution_y = w, h
    cam_d.ortho_scale = scale
    scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)


# 1: front - sword at x 0, the scabbard beside it
scb_loc = scb.location.copy()
scb_rot = scb.rotation_euler.copy()
scb.rotation_euler.y += math.pi          # mouth up, as the art shows it
zs = [(scb.matrix_world @ v.co).z for v in scb.data.vertices]
scb.location = scb_loc + Vector((-15, 0, min(zs) + max(zs)))
look((-7.5, 0, 30), (0, 1, 0))
render(out_dir / "front.png", 900, 1400, 105)

# 2: hilt close-up, three-quarter
scb.hide_render = True
look((0, 0, GUARD_Z), (0, 1, 0))
render(out_dir / "guard_front.png", 1080, 680, GUARD_W)
look((0, 0, 4), (-0.45, 0.8, 0.4))
render(out_dir / "guard_34.png", 1000, 1000, 36)
look((0, 0, 4), (0.55, 0.75, -0.25))
render(out_dir / "hilt.png", 1000, 1000, 34)

# blade close-up (the inlay at the base), three-quarter
look((0, 0, 18), (0.35, 0.85, -0.35))
render(out_dir / "blade_close.png", 1000, 1000, 16)

# 3: sheathed, three-quarter
scb.hide_render = False
scb.location = scb_loc
scb.rotation_euler = scb_rot
for o in sword:
    if "glow" in o.name.lower():
        o.hide_render = True
look((0, 0, 30), (0.5, 0.85, -0.1))
render(out_dir / "sheathed.png", 900, 1400, 105)
print("rendered", out_dir)
