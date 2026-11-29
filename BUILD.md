# Building OoT Link (adult) — current pipeline

> **For the bridge, use the one-click build:** `python tools/build_assets.py --game <Longshot game folder>`
> (see the README's Building section and the script's own help). It builds everything the bridge mod needs, from your
> own romfs, without Blender or xEdit. Its steps (`--list`): prereqs (Switch Toolbox, PyNifly, helper tools), extract,
> models, ui, anims, skeleton, link, navi, items, cloth, sounds, sprites, weapons, plugin, safe_field, install.
>
> The rest of this file is the older, manual pipeline for the **race** version of Link ("OoT Link (test)": a Skyrim
> race with Link's body on Skyrim's skeleton, via Blender). The bridge doesn't use it. Section 8 (child Link) is part
> of the one-click build.

All paths relative to `X:\OoTLinkSkyrim`. Blender = `C:\Program Files\Blender Foundation\Blender 5.0\blender.exe`
(3.6 only for the Collada import). Never save Blender preferences from these headless runs.

## 1. Game data → models
1. `tools/bfres2dae/run.ps1 Model/<file>.bfres ...` — decompressed bfres → `exported/<name>/<name>.dae` + PNG textures
   (needs `extracted/Shader/ExternalBinaryString.bfres` and `extracted/Pack/ZsDic.pack.zs`).
2. Blender 3.6: `tools/blender/import_dae.py` → `work/adult_link_raw.blend`.
3. Blender 5.0: `fit_measure.py` (axes/scale) → `fit_rigid.py` (rotation-only fit, Link-proportioned skeleton)
   → `skirt_weights.py` → `arm_weights.py` (arms/shoulders get Skyrim's vanilla body weights from
   `work/vanilla_on_link.npz`, made by `vanilla_weights_npz.py`; gauntlets get no upper-arm weight; no garment follows the clavicle
   (Skyrim's idle rolls the right clavicle ~14 deg, which tilted Link's shoulder; `CLAV_RULE=0` off); the sleeveless vest
   keeps only 35% of its arm weight, `VEST_ARM`; tunic and shirt sleeves and their hem trim follow only the arm bones below the
   shoulder joint; the seam above it hangs from the clavicle with no chest weight (`SLEEVE_CMAX=1`; Skyrim's tight
   clothes use ~50% clavicle + chest, but on Link's loose sleeve any chest weight webbed the armpit when the combat
   stance swings the arm back). `SLEEVE_CYL=1` tries a per-point copy of Skyrim's arm surface weights instead (not better).
   `skin_eval.py` env `EVAL_LEFT=1` renders Link's left side. Every sleeve layer uses Skyrim's own UpperArm/Twist split at
   that spot along the arm (`SLEEVE_PROFILE`), so layers turn together in twisting poses. arm_slim.py also snugs the
   flared short sleeves toward the shirt sleeve under them (gap to the measured shirt surface only, shirt untouched,
   `SLEEVE_SNUG=0.55`, 1 = off): without cloth physics they open into a stiff bell.
   Vanilla clothes for comparison: `python -I tools/bsa_extract.py "<Data>/Skyrim - Meshes0.bsa" skyrim_ref clothes\...` → `arm_slim.py` (pulls everything around the forearm toward the bone by one factor,
   env `ARM_SLIM`, default 0.8; the remake gauntlets read as bulky in Skyrim) → `work/fit/adult_rigid_skirt.blend`.
   `work/eval/build.sh <out dir>` runs fit → weights → export → offsets → race skeleton in one go.

## Checking deformation without the game
`tools/blender/skin_eval.py` poses the exported NIFs exactly like the engine (race skeleton.nif incl. CME
nodes, hkx tracks replace node locals, linear blend skinning) and renders them. It reproduces the vanilla
bind pose to 0.0001 units and matched the user's in-game screenshots. Wrapper: `work/eval/run.sh <anim|REF>
<frame> <name>` (env `M` = mesh dir, `T` = target bone, `S` = zoom, `EVAL_SHAPES` = shape filter).
Do NOT use `anim_preview.py` (Blender armature + PyNifly hkx import): it deforms even the vanilla body wrongly.

## 2. Textures and morphs
- `python -I tools/convert_textures.py exported/Player_Adult.Player_Adult mod/textures/oot/link/adult`
- Face animations: `tools/dl-switchtoolbox/SwitchToolbox/AnimSample.exe` → `work/face_anims_adult.json`
  (rotation channels are Euler XYZ = Rz·Ry·Rx, radians).
- `bake_morphs.py` → `work/morphs_adult.npz` (46 Skyrim expression morphs + calmer resting lids).

## 3. NIFs
- `export_parts.py <fitted.blend> <iron cuirass template> <tex dir> <tex prefix> mod/meshes/oot/link/adult linkadult work/morphs_adult.npz`
  → body + head parts (+ .tri). Important details, all handled in the script:
  - skeleton marked `PYN_GAME=SKYRIMSE` (vanilla skeleton.nif is LE format)
  - no vertex colours (remake colours are data masks; Skyrim would draw Link black)
  - no leftover `skeleton.nif:ROOT` node (shapes must sit directly under the root or bones don't rebind)
  - head parts are BSDynamicTriShape with SBP_230; body has SBP_32
- Check against vanilla with `nif_inspect.py`, `nif_skin_inspect.py`, `work/nif_nodes.py` — not by
  re-importing into Blender (PyNifly reads its own quirks back fine).

## 4. Plugin
1. xEdit (`SSEEdit.exe -IKnowWhatImDoing -autoexit -script:"...\tools\xedit\build_oot_link.pas"`): user clicks OK at
   module selection, then closes xEdit (saves automatically) → `Data\OoTLink.esp`.
2. `python -I tools/esp_patch_oot.py <raw.esp> <out.esp> 05 oot\link\adult\linkadult_body.nif`
   (preset head parts, skin addon models, any stray load-order references).
3. `python -I tools/esp_add_ability.py <Skyrim.esm> <in.esp> <out.esp>` (Hylian Proportions ability).
4. Remove `OoTLink.esp` from the game's real Data folder.

## 5. Link's proportions (race skeleton)
- `compute_offsets.py <skeleton.nif> work/adult_offsets_nif.json <body.nif> <head.nif>` with env
  `BONE_HEADS=work/fit/bone_heads.json` (written by arm_slim.py): bones no mesh is weighted to (the clavicles) still get
  Link's joint positions instead of vanilla's.
- `python -I tools/nif_cme.py <vanilla skeleton.nif> work/adult_offsets_nif.json mod/meshes/oot/link/adult/skeleton.nif`
  inserts an "OoTLink CME <bone>" node above each offset bone (XPMSSE-style). Optional 4th/5th/6th arguments:
  shoulder abduction (deg), shoulder widening (units), elbow counter-tilt (deg). build.sh defaults `ABDUCT=13 WIDEN=0
  ELBOW=13`: the upper arm angles out and the forearm turns back to its original direction, so the shoulders keep Link's
  narrow width, the forearms hang straight like vanilla's idle, and the gauntlets clear the waist. (User feedback: a plain
  8 deg abduction looked like an A pose; widening 5 made the shoulders too broad.) NiOverride/RaceMenu position
  overrides do NOT work for this: animations overwrite animated bones' positions every frame.
- `python -I tools/esp_patch_race.py <in.esp> <out.esp> oot\link\adult\skeleton.nif` (race ANAM + teeth as face extra part).
- Script `OoTLink_BoneOffsets` (race ability) only assigns Link's head parts if the actor has none:
  Skyrim assigns no head parts when switching to the Hylian race (root cause not found yet).

## 6. Install for testing
Copy `mod/OoTLink.esp`, `mod/meshes`, `mod/textures`, `mod/scripts` to a mod folder of your own in Mod Organizer 2's `mods` folder.

## 7. Link's own animations (OAR)
1. Sample: `cd extracted && ../tools/dl-switchtoolbox/SwitchToolbox/AnimSample.exe . ../work/anim_oot/wait.json "^(Wait|Wait_Sword)$" Model/Player_Adult_0*_Animation.anim.bfres ...`
   (adult anims are in Player_Adult_01..04 / Cba; keep the regex tight, all idles together are 755 MB of JSON).
   Despite the "QUATERNION" label most bones hold Euler XYZ radians (Rz*Ry*Rx) with w = 1; the clavicle curves are
   misread (one quaternion component swings past +-1.5), so retarget_oot.py holds them at frame 0.
2. `retarget_oot.py <anim.json> <name> exported/Player_Adult.Player_Adult/Player_Adult.dae work/fit/adult_link_scaled.blend
   work/fit/adult_fit_rot.json <race skeleton.nif> <skeleton.hkx> <linkadult_body.nif> <out.hkx>`: world rotation per
   Skyrim bone = remake delta * fit rotation^-1 * Link's bind (fit_rigid.py writes adult_fit_rot.json), converted to
   locals against the race skeleton incl. CME nodes, written as SE hkx by PyNifly. Check with `work/eval/run.sh`.
3. OAR: `mod/meshes/actors/character/animations/OpenAnimationReplacer/OoTLink/AdultIdle/` (condition IsRace
   OoTLink.esp 0x800). The player's standing idle is `male\mt_idle.hkx` plus the `male\mt_idle_a_*` fidgets
   (from defaultmale.hkx). Needs Open Animation Replacer installed.

## 8. Child Link for the bridge (vanilla or the "1998 - Link" mod)
Child Link has the same OoT skeleton in both sources (identical joint lists), so the plugin, reader and pose stream
work with either. Vanilla is the default and needs nothing beyond your own romfs.

```powershell
powershell -File tools/bfres2dae/run.ps1 Model/Player_Child.Player_Child.bfres
python -I tools/convert_textures.py exported/Player_Child.Player_Child mod/textures/oot/link/child
python -I tools/export_child_nif.py --source vanilla
```

Outputs: `mod/meshes/oot/link/bridge/linkchild_oot.nif`, `mod/SKSE/Plugins/OoTBridgeJointsChild.txt` and the textures.
With `--out <dir>` the NIF and joint list go to another mod root (convert the textures into the same root first),
which is handy for a separate MO2 mod that overrides the other variant. `--source 1998` builds from the "1998 - Link"
Longshot mod instead (see the script's docstring for its extra texture step).
