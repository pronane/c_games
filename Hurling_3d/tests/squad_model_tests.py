#!/usr/bin/env python3
"""Validate Hurling 3D multi-look squad GLB, .parts manifest, textures, and stadium shader."""
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = os.path.join(ROOT, "assets")
GLB_PATH = os.path.join(ASSETS, "hurler_squad.glb")
PARTS_PATH = os.path.join(ASSETS, "hurler_squad.parts")
TEX_DIR = os.path.join(ASSETS, "textures")
STADIUM_C = os.path.join(ROOT, "src", "stadium.c")


def check_png(path, min_w=64, min_h=64):
    assert os.path.isfile(path), f"Missing PNG: {path}"
    with open(path, "rb") as f:
        assert f.read(8) == b"\x89PNG\r\n\x1a\n", f"Bad PNG sig: {path}"
        ln, ct = struct.unpack(">I4s", f.read(8))
        assert ct == b"IHDR"
        w, h, bd, col, _, _, _ = struct.unpack(">IIBBBBB", f.read(ln))
        assert w >= min_w and h >= min_h and bd == 8 and col in (2, 6), (path, w, h, bd, col)


def main():
    assert os.path.isfile(GLB_PATH), f"Missing {GLB_PATH}"
    assert os.path.isfile(PARTS_PATH), f"Missing {PARTS_PATH}"

    with open(GLB_PATH, "rb") as f:
        magic, ver, _ = struct.unpack("<III", f.read(12))
        assert magic == 0x46546C67 and ver == 2
        jl, _ = struct.unpack("<II", f.read(8))
        doc = json.loads(f.read(jl))
        bl, _ = struct.unpack("<II", f.read(8))
        glb_bin = f.read(bl)

    meshes = doc["meshes"]
    assert len(meshes) == 72, f"Expected 72 meshes (12 looks * 6 parts), got {len(meshes)}"
    assert len(doc["skins"]) == 1 and len(doc["skins"][0]["joints"]) == 18
    assert len(doc["animations"]) == 16

    for mi, m in enumerate(meshes):
        attrs = m["primitives"][0]["attributes"]
        for k in ("POSITION", "NORMAL", "TEXCOORD_0", "COLOR_0", "JOINTS_0", "WEIGHTS_0"):
            assert k in attrs, f"Mesh {mi} missing {k}"

    # Verify .parts aligns 1:1 with 12 variants (0..8 squad, 9 GK, 10 referee, 11 umpire)
    variants = {}
    valid_roles = {"body", "kit", "hair", "brows", "lashes", "eyes"}
    with open(PARTS_PATH) as f:
        for line in f:
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            parts = s.split()
            assert len(parts) == 3
            mi, vi, role = int(parts[0]), int(parts[1]), parts[2]
            assert 0 <= mi < len(meshes)
            assert role in valid_roles
            variants.setdefault(vi, {})[role] = mi

    assert len(variants) == 12, f"Expected 12 variants, got {len(variants)}"
    for v in range(12):
        assert set(variants[v].keys()) == valid_roles, f"Variant {v} roles: {variants[v]}"

    # Check joint 17 (hurley) presence: present in players/GK (0..9), absent in ref/umpire (10..11)
    def has_hurley_verts(mesh_idx):
        acc = doc["accessors"][meshes[mesh_idx]["primitives"][0]["attributes"]["JOINTS_0"]]
        bv = doc["bufferViews"][acc["bufferView"]]
        off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
        for i in range(acc["count"]):
            j0 = struct.unpack_from("<BBBB", glb_bin, off + i * 4)
            if 17 in j0:
                return True
        return False

    for v in range(10):
        assert has_hurley_verts(variants[v]["body"]), f"Player/GK variant {v} missing hurley"
    for v in (10, 11):
        assert not has_hurley_verts(variants[v]["body"]), f"Official variant {v} should not carry hurley"

    for name in ("kit_home.png", "kit_away.png", "kit_gk_home.png", "kit_gk_away.png",
                 "kit_referee.png", "kit_umpire.png", "kit_normal.png", "kit_rough_ao.png", "turf_normal.png"):
        check_png(os.path.join(TEX_DIR, name), 256, 256)

    with open(STADIUM_C) as f:
        st = f.read()
    assert "off.0" not in st, "GLSL syntax typo off.0 still present in Hurling_3d/src/stadium.c"
    for u in ("uNormalMap", "uRoughAoMap", "uHasNormalMap", "uHasRoughAoMap", "uCountyId", "uShirtNum"):
        assert u in st, f"Missing uniform {u} in Hurling_3d/src/stadium.c"

    print("Hurling squad model + PBR shader checks passed (12 looks, 72 meshes, 18 joints, 16 clips).")


if __name__ == "__main__":
    main()
