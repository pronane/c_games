#!/usr/bin/env python3
"""Static GLB asset budget checker for #557 (file size, animation bytes, VRAM estimate, triangles)."""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path
from typing import Any

SF_ROOT = Path(__file__).resolve().parents[1]
BUDGETS_PATH = SF_ROOT / "schemas" / "asset_budgets.json"
COMPONENT_BYTES = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}
TYPE_COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT2": 4, "MAT3": 9, "MAT4": 16}


def inspect_glb(path: Path) -> dict[str, Any]:
    raw = path.read_bytes()
    if len(raw) < 20 or raw[:4] != b"glTF":
        raise ValueError(f"Not a valid GLB file: {path}")
    json_len, chunk_type = struct.unpack_from("<II", raw, 12)
    if chunk_type != 0x4E4F534A:
        raise ValueError(f"Missing JSON chunk in {path}")
    gltf = json.loads(raw[20 : 20 + json_len].decode("utf-8"))

    accessors = gltf.get("accessors") or []
    buffer_views = gltf.get("bufferViews") or []

    # Animation buffer footprint
    anim_bv_indices: set[int] = set()
    for anim in gltf.get("animations") or []:
        for samp in anim.get("samplers") or []:
            for key in ("input", "output"):
                acc_i = samp.get(key)
                if acc_i is not None and 0 <= acc_i < len(accessors):
                    bv_i = accessors[acc_i].get("bufferView")
                    if bv_i is not None:
                        anim_bv_indices.add(int(bv_i))
    anim_bytes = sum(int(buffer_views[i].get("byteLength", 0)) for i in anim_bv_indices if i < len(buffer_views))

    # Embedded image footprint + rough compressed/uncompressed VRAM estimate
    image_bv_indices: set[int] = set()
    for img in gltf.get("images") or []:
        bv_i = img.get("bufferView")
        if bv_i is not None:
            image_bv_indices.add(int(bv_i))
    image_bytes = sum(int(buffer_views[i].get("byteLength", 0)) for i in image_bv_indices if i < len(buffer_views))

    # Mesh triangles
    triangles = 0
    for mesh in gltf.get("meshes") or []:
        for prim in mesh.get("primitives") or []:
            mode = prim.get("mode", 4)
            if mode != 4:
                continue
            if "indices" in prim:
                acc = accessors[prim["indices"]]
                triangles += int(acc.get("count", 0)) // 3
            elif "POSITION" in (prim.get("attributes") or {}):
                acc = accessors[prim["attributes"]["POSITION"]]
                triangles += int(acc.get("count", 0)) // 3

    total_mb = len(raw) / (1024.0 * 1024.0)
    anim_mb = anim_bytes / (1024.0 * 1024.0)
    models_tex_mb = max(0.0, (len(raw) - anim_bytes) / (1024.0 * 1024.0))
    # PNG embedded -> roughly 4x compressed VRAM size at 4:1 BC7/ASTC (~4 bytes/px / 4 = 1 byte/px, PNG ~0.6 bpp)
    vram_compressed_est_mb = (image_bytes * 1.6) / (1024.0 * 1024.0)

    return {
        "file": str(path),
        "total_mb": round(total_mb, 3),
        "models_and_textures_mb": round(models_tex_mb, 3),
        "animation_mb": round(anim_mb, 3),
        "image_payload_mb": round(image_bytes / (1024.0 * 1024.0), 3),
        "vram_compressed_est_mb": round(vram_compressed_est_mb, 3),
        "triangles": triangles,
        "animation_count": len(gltf.get("animations") or []),
    }


OPTIONAL_LAYERS = ("sleeves", "gloves", "trousers")      # keeper / staff layers, hidden on outfield players


def identity_triangles(path: Path) -> dict[str, int]:
    """LOD0 triangles per identity of a squad GLB (mesh nodes "v0_body", "v0_jersey" ...; _lod1/_lod2 nodes and
    the optional keeper / staff layers left out): what one player on screen costs up close."""
    raw = path.read_bytes()
    json_len = struct.unpack_from("<I", raw, 12)[0]
    g = json.loads(raw[20:20 + json_len].decode("utf-8"))
    acc = g.get("accessors") or []
    out: dict[str, int] = {}
    for nd in g.get("nodes") or []:
        name = nd.get("name", "")
        if "mesh" not in nd or "_lod" in name or "_" not in name:
            continue
        pre, part = name.split("_", 1)
        if not (pre[:1] == "v" and pre[1:].isdigit()) or part in OPTIONAL_LAYERS:
            continue
        n = sum(int(acc[p["indices"]]["count"]) // 3 for p in g["meshes"][nd["mesh"]].get("primitives", [])
                if p.get("mode", 4) == 4 and "indices" in p)
        out[pre] = out.get(pre, 0) + n
    return out


def check_glb_budget(path: Path, tier: str = "desktop", budgets: dict[str, Any] | None = None,
                     squad_variant: bool = False, per_identity: bool = False) -> tuple[dict[str, Any], list[str]]:
    if budgets is None:
        budgets = json.loads(BUDGETS_PATH.read_text(encoding="utf-8"))
    info = inspect_glb(path)
    tcfg = budgets["tiers"][tier]
    scfg = budgets["scene"]
    failures: list[str] = []
    if info["models_and_textures_mb"] > float(tcfg["models_and_textures_max_mb"]):
        failures.append(f"{path.name}: models+textures {info['models_and_textures_mb']} MB > {tcfg['models_and_textures_max_mb']} MB")
    if info["animation_mb"] > float(tcfg["animation_library_max_mb"]):
        failures.append(f"{path.name}: animation {info['animation_mb']} MB > {tcfg['animation_library_max_mb']} MB")
    if info["vram_compressed_est_mb"] > float(tcfg["vram_textures_max_mb"]):
        failures.append(f"{path.name}: est VRAM {info['vram_compressed_est_mb']} MB > {tcfg['vram_textures_max_mb']} MB")
    if per_identity:
        # a squad file holds every identity at every LOD: the cap is per identity at LOD0 (the scene-wide caps are
        # measured on the rendered frames, not on files)
        ids = identity_triangles(path)
        info["lod0_triangles_per_identity"] = ids
        cap = int(scfg["per_player_triangles_max"])
        failures += [f"{path.name}: {k} LOD0 triangles {v} > {cap}" for k, v in sorted(ids.items()) if v > cap]
    else:
        tri_cap = int(scfg["broadcast_25_people_triangles_max"]) if squad_variant else int(scfg["per_player_triangles_max"])
        if squad_variant:       # a squad file the owner has given its own limit
            tri_cap = int(scfg.get("squad_file_triangles_max", {}).get(path.name, tri_cap))
        if info["triangles"] > tri_cap:
            failures.append(f"{path.name}: triangles {info['triangles']} > {tri_cap}")
    return info, failures


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Check GLB assets against #557 budgets.")
    ap.add_argument("glbs", nargs="+", help="GLB paths to inspect")
    ap.add_argument("--tier", choices=("web", "desktop", "mobile"), default="desktop")
    ap.add_argument("--squad-variant", action="store_true", help="Allow modular multi-part squad variant GLBs under scene broadcast cap")
    ap.add_argument("--per-identity", action="store_true",
                    help="a squad file with identities (v0_, v1_ ...) and LODs: cap LOD0 triangles per identity")
    args = ap.parse_args(argv)

    budgets = json.loads(BUDGETS_PATH.read_text(encoding="utf-8"))
    all_failures: list[str] = []
    for g in args.glbs:
        p = Path(g)
        info, fails = check_glb_budget(p, tier=args.tier, budgets=budgets, squad_variant=args.squad_variant,
                                       per_identity=args.per_identity)
        print(json.dumps(info))
        all_failures.extend(fails)
    if all_failures:
        for f in all_failures:
            print(f"BUDGET FAIL: {f}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
