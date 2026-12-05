#!/usr/bin/env python3
"""Offline structural check of the two shipped squad GLB motion bindings."""
import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LEGS = tuple((f"thigh_{side}", f"calf_{side}", f"foot_{side}") for side in ("l", "r"))
ARMS = tuple((f"upperarm_{side}", f"lowerarm_{side}", f"hand_{side}") for side in ("l", "r"))
RIGS = {
    "Gaelic_Football_3d/assets/models/gaelic_player.glb": ("pelvis", "head", "spine_01", "spine_03", "ball_l", "ball_r", *LEGS, *ARMS),
    "aussies_rules_3d/public/assets/gaelic_player.glb": LEGS,
}


def read_glb_json(path):
    with path.open("rb") as stream:
        magic, version, size, length, kind = struct.unpack("<4sIIII", stream.read(20))
        if magic != b"glTF" or version != 2 or size != path.stat().st_size or kind != 0x4E4F534A or length > size - 20:
            raise ValueError("invalid GLB JSON header")
        return json.loads(stream.read(length))


def verify_rig(model, bindings, expected_count):
    nodes = model["nodes"]
    skins = model["skins"]
    if len(skins) != 1:
        raise ValueError("expected one squad skin")
    skin = skins[0]
    joints = skin["joints"]
    if (len(joints) != expected_count or any(type(j) is not int or not 0 <= j < len(nodes) for j in joints)
            or len(set(joints)) != len(joints)):
        raise ValueError("invalid, duplicate or unexpected joint indices")
    names = [nodes[j].get("name") for j in joints]
    if any(not isinstance(name, str) or not name for name in names) or len(set(names)) != len(names):
        raise ValueError("joint names must be nonempty and unique")
    indices = dict(zip(names, joints))
    for binding in bindings:
        chain = (binding,) if isinstance(binding, str) else binding
        for name in chain:
            if name not in indices:
                raise ValueError(f"missing required joint {name}")
        for parent, child in zip(chain, chain[1:]):
            if indices[child] not in nodes[indices[parent]].get("children", []):
                raise ValueError(f"invalid joint chain {parent} -> {child}")
    for j in joints:
        for field, width in (("matrix", 16), ("translation", 3), ("rotation", 4), ("scale", 3)):
            if field in nodes[j]:
                values = nodes[j][field]
                if not isinstance(values, list) or len(values) != width or any(
                    type(value) not in (int, float) or not math.isfinite(value) for value in values
                ):
                    raise ValueError(f"invalid {field} on joint {nodes[j]['name']}")
    accessor = model["accessors"][skin["inverseBindMatrices"]]
    if accessor.get("type") != "MAT4" or accessor.get("componentType") != 5126 or accessor.get("count") != len(joints):
        raise ValueError("inverse bind accessor does not match the joint list")
    return len(joints)


if __name__ == "__main__":
    for relative, binding in RIGS.items():
        try:
            count = verify_rig(read_glb_json(ROOT / relative), binding, expected_count=52)
        except (ValueError, KeyError, IndexError, OSError, struct.error) as error:
            raise SystemExit(f"{relative}: {error}") from error
        print(f"{relative}: {count} joints; required bindings verified")
