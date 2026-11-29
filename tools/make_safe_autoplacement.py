"""OoTBridge Safe Field: stop the scene-level enemy auto-placement (Stalchildren, Guay flocks) in Hyrule Field.

2026-11-29, user: "child link enemies are still appearing in the safe field, specifically skull enemies".
make_safe_field.py strips every placed actor, including the StalchildAutoPlacementArea / GuaySpawnPosAnchor volumes,
but the remake spawns those enemies from a per-scene manager too: romfs/Banc/GameBancParam/
HyruleField_<Age>.game__banc__GameBancParam.bgyml lists EnemyAutoPlacementParams (child: Enemy_Stalchild; adult:
Enemy_Stalchild_Adult, Enemy_Stalchild_Big_Adult, Enemy_Guey_HyruleField_Adult, Enemy_Guey_LakeHylia_Adult), and the
manager places them around Link wherever no ForbidAutoPlacementArea* volume says otherwise (those were stripped too).
This writes both ages' GameBancParam with that list empty. The adult file inherits from the child one ($parent), so
both get an explicit empty list (and the child, which has no parent, could not pass anything on anyway).
Nothing global changes: the AutoPlacementMgrParam files themselves stay vanilla, so other scenes keep their enemies.

    python -I tools/make_safe_autoplacement.py [out mod dir]
"""
from __future__ import annotations

import sys
from pathlib import Path

import oead

HERE = Path(__file__).resolve().parent
import importlib.util as _ilu  # noqa: E402
_pspec = _ilu.spec_from_file_location("ootr_paths", HERE / "ootr_paths.py")
_ootr_paths = _ilu.module_from_spec(_pspec)
_pspec.loader.exec_module(_ootr_paths)
SRC = _ootr_paths.game() / "romfs" / "Banc" / "GameBancParam"
KEY = "EnemyAutoPlacementParams"


def read(path: Path):
    raw = bytearray(path.read_bytes())
    version = raw[2]
    raw[2] = min(version, 4)  # BYML v7; oead reads it as v4 (no v5+ nodes here, round trip checked below)
    return oead.byml.from_binary(bytes(raw)), bytes(raw), version


def write(doc, version: int) -> bytes:
    raw = bytearray(oead.byml.to_binary(doc, big_endian=False, version=4))
    raw[2] = version
    return bytes(raw)


def main():
    out_mod = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE.parent / "mod" / "longshot" / "OoTBridge Safe Field"
    out_dir = out_mod / "romfs" / "Banc" / "GameBancParam"
    out_dir.mkdir(parents=True, exist_ok=True)
    for age in ("Child", "Adult"):
        name = f"HyruleField_{age}.game__banc__GameBancParam.bgyml"
        doc, raw4, version = read(SRC / name)
        # untouched round trip must be lossless before anything is changed
        again = oead.byml.from_binary(oead.byml.to_binary(doc, big_endian=False, version=4))
        assert again == doc, f"{name}: BYML round trip differs"
        before = [str(p).rsplit("/", 1)[-1] for p in doc.get(KEY, [])]
        doc[KEY] = oead.byml.Array()
        data = write(doc, version)
        (out_dir / name).write_bytes(data)
        check, _, _ = read(out_dir / name)
        assert len(check[KEY]) == 0
        others = {k for k in check.keys()} ^ {k for k in again.keys()}
        assert not others, others
        print(f"{name}: {KEY} {before} -> [] ({len(raw4)} -> {len(data)} bytes)")


if __name__ == "__main__":
    main()
