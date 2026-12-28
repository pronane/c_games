#!/usr/bin/env python3
"""Validate Hurling 3D multi-look squad GLB, .parts manifest, textures, and stadium shader."""
import json
import os
import re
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


DIGITS = {    # how each shirt digit must read, top row first
    0: "### #.# #.# #.# ###", 1: ".#. ##. .#. .#. ###", 2: "### ..# ### #.. ###", 3: "### ..# ### ..# ###",
    4: "#.# #.# ### ..# ..#", 5: "### #.. ### ..# ###", 6: "### #.. ### #.# ###", 7: "### ..# ..# ..# ..#",
    8: "### #.# ### #.# ###", 9: "### #.# ### ..# ###"}


def check_shirt_digits(src):
    """The shirt shader's own digit table and bit order must draw every number upright (a 2 once showed as a 5)."""
    bits = {int(d): int(v) for d, v in re.findall(r"if \(d == (\d)\) return (\d+);", src)}
    expr = re.search(r"int bit = ([^;]+);", src).group(1)
    assert re.fullmatch(r"[\dcxy+*() -]+", expr), expr
    for d, want in DIGITS.items():
        # g.y grows up the shirt, so the top row is cy = 4
        got = " ".join("".join("#" if bits[d] >> eval(expr, {"cx": cx, "cy": cy}) & 1 else "." for cx in range(3))
                       for cy in range(4, -1, -1))
        assert got == want, f"shirt digit {d} draws as {got}, want {want}"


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
    assert len(meshes) == 66, f"Expected 66 meshes (15 looks * 4 parts + 2 officials * 3), got {len(meshes)}"
    assert len(doc["skins"]) == 1 and len(doc["skins"][0]["joints"]) == 62
    names = [doc["nodes"][j]["name"] for j in doc["skins"][0]["joints"]]
    assert names[:5] == ["hips", "spine", "chest", "neck", "head"] and names[17] == "hurley"
    for side in "LR":    # joints the shared motion engine drives
        for stem in ("clav", "elbow", "knee", "glute", "arm_tw", "fore_tw", "toe"):
            assert f"{side}_{stem}" in names
        assert sum(n.startswith(f"{side}_f") and n[3].isdigit() for n in names) == 15, "three joints in each of five fingers"
    assert len(doc["animations"]) == 16
    assert doc["asset"]["extras"]["no_real_likeness"] is True

    # Fifteen generated men, each with its own skin texture.  PNG only: raylib 6.x is built without JPEG by default,
    # and a texture it cannot read is silently drawn white (#1049).
    skin_materials = [m for m in doc["materials"] if m.get("extras", {}).get("role") == "skin"]
    assert len(skin_materials) == 15
    assert len(doc["images"]) == 15 and all(i["mimeType"] == "image/png" for i in doc["images"])
    for im in doc["images"]:
        bv = doc["bufferViews"][im["bufferView"]]
        head = glb_bin[bv.get("byteOffset", 0):][:24]
        assert head[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", head[16:24]) == (1024, 1024), im["name"]

    def bytes4(accessor_index):
        acc = doc["accessors"][accessor_index]
        assert acc["componentType"] == 5121 and acc["type"] == "VEC4"
        off = doc["bufferViews"][acc["bufferView"]].get("byteOffset", 0) + acc.get("byteOffset", 0)
        return [struct.unpack_from("<4B", glb_bin, off + i * 4) for i in range(acc["count"])]

    for mi, m in enumerate(meshes):
        prim = m["primitives"][0]
        attrs = prim["attributes"]
        for k in ("POSITION", "NORMAL", "TEXCOORD_0", "COLOR_0", "JOINTS_0", "WEIGHTS_0"):
            assert k in attrs, f"Mesh {mi} missing {k}"
        assert all(sum(w) == 255 for w in bytes4(attrs["WEIGHTS_0"])), f"{m['name']}: skin weights do not sum to 1"
        assert all(max(j) < 62 for j in bytes4(attrs["JOINTS_0"])), f"{m['name']}: joint out of range"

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

    # Verify .parts aligns 1:1 with 17 variants (0..13 outfield, 14 GK, 15 referee, 16 umpire)
    variants = {}
    valid_roles = {"body", "skin", "kit", "hair"}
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

    assert len(variants) == 17, f"Expected 17 variants, got {len(variants)}"
    for v in range(17):
        want = valid_roles if v < 15 else valid_roles - {"hair"}    # officials wear no helmet or faceguard
        assert set(variants[v].keys()) == want, f"Variant {v} roles: {variants[v]}"

    # Whole players at a believable size, on the turf, and detailed enough to read as people up close.
    for v in range(17):
        tris, lo, hi = 0, 9.0, -9.0
        for role, mi in variants[v].items():
            prim = meshes[mi]["primitives"][0]
            tris += doc["accessors"][prim["indices"]]["count"] // 3
            if role != "body":
                continue
            lo = doc["accessors"][prim["attributes"]["POSITION"]]["min"][1]
        hi = max(doc["accessors"][meshes[mi]["primitives"][0]["attributes"]["POSITION"]]["max"][1] for mi in variants[v].values())
        assert 24000 <= tris <= 30000, f"look {v}: {tris} triangles"
        assert -0.03 < lo < 0.03, f"look {v}: soles at {lo:.3f} m"
        assert 1.74 < hi < 1.90, f"look {v}: {hi:.3f} m tall"

    # Check joint 17 (hurley) presence: present in players/GK (0..14), absent in ref/umpire (15..16)
    def has_hurley_verts(mesh_idx):
        acc = doc["accessors"][meshes[mesh_idx]["primitives"][0]["attributes"]["JOINTS_0"]]
        bv = doc["bufferViews"][acc["bufferView"]]
        off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
        for i in range(acc["count"]):
            j0 = struct.unpack_from("<BBBB", glb_bin, off + i * 4)
            if 17 in j0:
                return True
        return False

    for v in range(15):
        assert has_hurley_verts(variants[v]["body"]), f"Player/GK variant {v} missing hurley"
    for v in (15, 16):
        assert not has_hurley_verts(variants[v]["body"]), f"Official variant {v} should not carry hurley"

    for name in ("kit_home.png", "kit_away.png", "kit_gk_home.png", "kit_gk_away.png",
                 "kit_referee.png", "kit_umpire.png", "kit_normal.png", "kit_rough_ao.png", "turf_normal.png"):
        check_png(os.path.join(TEX_DIR, name), 256, 256)

    with open(STADIUM_C) as f:
        st = f.read()
    check_shirt_digits(st)
    assert "off.0" not in st, "GLSL syntax typo off.0 still present in Hurling_3d/src/stadium.c"
    for u in ("uNormalMap", "uRoughAoMap", "uHasNormalMap", "uHasRoughAoMap", "uCountyId", "uShirtNum"):
        assert u in st, f"Missing uniform {u} in Hurling_3d/src/stadium.c"

    print("Hurling squad model + PBR shader checks passed (17 looks, 66 meshes, 15 textured men, 62 joints, 16 clips).")


if __name__ == "__main__":
    main()
