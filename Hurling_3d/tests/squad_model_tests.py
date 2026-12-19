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


def read_float_accessor(doc, binary, accessor_index, component_count):
    accessor = doc["accessors"][accessor_index]
    view = doc["bufferViews"][accessor["bufferView"]]
    offset = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    stride = view.get("byteStride", component_count * 4)
    values = []
    for index in range(accessor["count"]):
        values.append(struct.unpack_from("<" + "f" * component_count, binary, offset + index * stride))
    return values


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
    assert len(meshes) == 84, f"Expected 84 meshes (12 looks * 7 parts), got {len(meshes)}"
    assert len(doc["skins"]) == 1 and len(doc["skins"][0]["joints"]) == 18
    skin_materials = [m for m in doc["materials"] if m.get("extras", {}).get("role") == "skin"]
    assert len(skin_materials) == 1 and skin_materials[0]["extras"].get("scan_target_only") is True
    assert skin_materials[0]["extras"].get("uv_layout") == "hurling-skin-4x3-v1"
    assert len(doc["animations"]) == 16

    for mi, m in enumerate(meshes):
        attrs = m["primitives"][0]["attributes"]
        for k in ("POSITION", "NORMAL", "TEXCOORD_0", "COLOR_0", "JOINTS_0", "WEIGHTS_0"):
            assert k in attrs, f"Mesh {mi} missing {k}"

    # Guard the added procedural close-up detail from being silently stripped.
    v0_counts = {}
    for mi, m in enumerate(meshes[:7]):
        role = m["name"][3:]
        pos = doc["accessors"][m["primitives"][0]["attributes"]["POSITION"]]
        v0_counts[role] = pos["count"]
    assert v0_counts["body"] >= 1000, f"Player body detail regressed: {v0_counts}"
    assert v0_counts["skin"] >= 300, f"Skin scan-target geometry regressed: {v0_counts}"
    assert v0_counts["kit"] >= 300, f"Kit seam geometry regressed: {v0_counts}"
    assert v0_counts["hair"] >= 280, f"Helmet/faceguard detail regressed: {v0_counts}"

    # Each skin target's UVs occupy six disjoint islands inside its own 4x3 look cell.
    skin_colors = [
        (0.92, 0.74, 0.62), (0.86, 0.66, 0.54), (0.80, 0.58, 0.44),
        (0.72, 0.50, 0.36), (0.56, 0.36, 0.25), (0.38, 0.24, 0.16),
        (0.89, 0.70, 0.58), (0.83, 0.62, 0.48), (0.65, 0.44, 0.31),
    ]
    for variant in range(12):
        mesh = next(m for m in meshes if m["name"] == f"v{variant}_skin")
        attrs = mesh["primitives"][0]["attributes"]
        uv_accessor = doc["accessors"][attrs["TEXCOORD_0"]]
        col, row = variant % 4, variant // 4
        u0, v0 = col / 4.0, row / 3.0
        cell_u, cell_v = 0.25, 1.0 / 3.0
        assert uv_accessor["min"][0] >= u0 - 1e-6
        assert uv_accessor["max"][0] <= u0 + cell_u + 1e-6
        assert uv_accessor["min"][1] >= v0 - 1e-6
        assert uv_accessor["max"][1] <= v0 + cell_v + 1e-6
        assert uv_accessor["max"][0] > uv_accessor["min"][0]
        assert uv_accessor["max"][1] > uv_accessor["min"][1]

        regions = {"head": 0, "neck": 0, "arm_l": 0, "arm_r": 0, "shin_l": 0, "shin_r": 0}
        for u, v in read_float_accessor(doc, glb_bin, attrs["TEXCOORD_0"], 2):
            lu, lv = (u - u0) / cell_u, (v - v0) / cell_v
            if 0.04 - 1e-6 <= lu <= 0.96 + 1e-6 and 0.52 - 1e-6 <= lv <= 0.96 + 1e-6:
                regions["head"] += 1
                continue
            found = False
            for slot, name in enumerate(("neck", "arm_l", "arm_r", "shin_l", "shin_r")):
                ix, iy = slot % 3, slot // 3
                left, bottom = 0.04 + ix * 0.31, 0.04 + iy * 0.21
                if left - 1e-6 <= lu <= left + 0.29 + 1e-6 and bottom - 1e-6 <= lv <= bottom + 0.18 + 1e-6:
                    regions[name] += 1
                    found = True
                    break
            assert found, f"look {variant} skin UV lies outside its six documented islands: {(lu, lv)}"
        required_regions = set(regions)
        if variant == 11:  # the umpire's trousers cover the lower legs
            required_regions.difference_update({"shin_l", "shin_r"})
        assert all(regions[name] > 0 for name in required_regions), (variant, regions)
        assert all(regions[name] == 0 for name in set(regions) - required_regions), (variant, regions)

        # Future scan bakes must not erase the existing per-look procedural skin tone.
        expected_color = skin_colors[variant % len(skin_colors)] + (1.0,)
        colors = read_float_accessor(doc, glb_bin, attrs["COLOR_0"], 4)
        assert colors and all(all(abs(got - want) < 1e-6 for got, want in zip(color, expected_color))
                              for color in colors), f"look {variant} lost its vertex-color fallback"

    # The sliotar seam and leather surface use a finer tessellation than the legacy low-poly ball.
    ball_path = os.path.join(ASSETS, "sliotar.glb")
    with open(ball_path, "rb") as f:
        magic, version, _ = struct.unpack("<III", f.read(12))
        assert magic == 0x46546C67 and version == 2
        jl, _ = struct.unpack("<II", f.read(8))
        ball_doc = json.loads(f.read(jl))
        bl, _ = struct.unpack("<II", f.read(8))
        ball_bin = f.read(bl)
    ball_prim = ball_doc["meshes"][0]["primitives"][0]
    ball_pos = ball_doc["accessors"][ball_prim["attributes"]["POSITION"]]
    ball_idx = ball_doc["accessors"][ball_prim["indices"]]
    assert ball_pos["count"] >= 1500, f"Sliotar surface detail regressed: {ball_pos['count']} vertices"
    assert ball_idx["count"] >= 9000, f"Sliotar seam tessellation regressed: {ball_idx['count']} indices"
    assert len(ball_bin) > 0

    # Verify .parts aligns 1:1 with 12 variants (0..8 squad, 9 GK, 10 referee, 11 umpire)
    variants = {}
    valid_roles = {"body", "skin", "kit", "hair", "brows", "lashes", "eyes"}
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

    print("Hurling squad model + PBR shader checks passed (12 looks, 84 meshes, 18 joints, 16 clips; 12 isolated skin UV cells).")


if __name__ == "__main__":
    main()
