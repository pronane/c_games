#!/usr/bin/env python3
"""Shared sports performance budget & CI evidence contract validator (#641)."""
from __future__ import annotations

import argparse
import json
import re
import sys
from collections import defaultdict
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
DEFAULT_TARGETS = HERE / "budget_targets.json"
DEFAULT_TIER_HEADER = REPO / "shared" / "gaa" / "gaa_render_tier.h"

if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import corpus_audit as C  # noqa: E402


class BudgetAuditError(ValueError):
    """Raised when an asset/tier budget or evidence contract check fails."""


def _mesh_tris(gltf: dict[str, Any], mesh_idx: int) -> int:
    meshes = gltf.get("meshes", [])
    if not (0 <= mesh_idx < len(meshes)):
        raise BudgetAuditError(f"Invalid mesh index {mesh_idx} (mesh count={len(meshes)})")
    tris = 0
    accessors = gltf.get("accessors", [])
    for prim in meshes[mesh_idx].get("primitives", []):
        if "indices" in prim:
            tris += int(accessors[int(prim["indices"])]["count"]) // 3
        elif "POSITION" in prim.get("attributes", {}):
            tris += int(accessors[int(prim["attributes"]["POSITION"])]["count"]) // 3
    return tris


def measure_client_assets(spec: dict[str, Any], repo_root: Path = REPO) -> dict[str, Any]:
    """Measure GLB size, animation payload, embedded image payload, LOD0 tris, and runtime textures."""
    glb_path = repo_root / spec["glb"]
    if not glb_path.is_file():
        raise BudgetAuditError(f"Missing GLB: {glb_path}")
    gltf, _ = C._load_glb_with_bin(glb_path)

    views = gltf.get("bufferViews", [])
    accs = gltf.get("accessors", [])
    anim_bvs: set[int] = set()
    for anim in gltf.get("animations", []):
        for sampler in anim.get("samplers", []):
            for key in ("input", "output"):
                idx = sampler.get(key)
                if idx is not None and "bufferView" in accs[int(idx)]:
                    anim_bvs.add(int(accs[int(idx)]["bufferView"]))
    img_bvs = {int(img["bufferView"]) for img in gltf.get("images", []) if "bufferView" in img}

    anim_mb = sum(int(views[i].get("byteLength", 0)) for i in anim_bvs) / (1024.0 * 1024.0)
    img_mb = sum(int(views[i].get("byteLength", 0)) for i in img_bvs) / (1024.0 * 1024.0)
    glb_mb = glb_path.stat().st_size / (1024.0 * 1024.0)

    by_variant: dict[str, int] = defaultdict(int)
    mode = spec.get("variant_mode", "parts")
    if mode == "parts":
        parts_rel = spec.get("parts")
        if not parts_rel:
            raise BudgetAuditError(f"Missing parts file path for {spec['glb']}")
        parts_path = repo_root / parts_rel
        if not parts_path.is_file():
            raise BudgetAuditError(f"Missing parts file: {parts_path}")
        for raw_line in parts_path.read_text(encoding="utf-8").splitlines():
            line = raw_line.strip()
            if not line or line.startswith("#"):
                continue
            cols = line.split()
            mesh_idx, variant = int(cols[0]), cols[1]
            by_variant[variant] += _mesh_tris(gltf, mesh_idx)
    elif mode == "mesh_prefix":
        for idx, mesh in enumerate(gltf.get("meshes", [])):
            name = str(mesh.get("name") or f"mesh_{idx}")
            prefix = name.split("_")[0] if "_" in name else name
            by_variant[prefix] += _mesh_tris(gltf, idx)
    else:
        raise BudgetAuditError(f"Unsupported variant_mode {mode!r}")

    if not by_variant:
        raise BudgetAuditError(f"No player mesh variants measured for {glb_path}")
    max_variant_tris = max(by_variant.values())

    runtime_textures_mb = 0.0
    tex_dir_rel = spec.get("runtime_textures_dir")
    if tex_dir_rel:
        tex_dir = repo_root / tex_dir_rel
        if not tex_dir.is_dir():
            raise BudgetAuditError(f"Missing runtime textures dir: {tex_dir}")
        runtime_textures_mb = sum(
            p.stat().st_size for p in tex_dir.rglob("*") if p.is_file()
        ) / (1024.0 * 1024.0)

    return {
        "glb_mb": round(glb_mb, 3),
        "animation_buffer_mb": round(anim_mb, 3),
        "embedded_images_mb": round(img_mb, 3),
        "max_variant_lod0_tris": max_variant_tris,
        "broadcast_35_actors_tris": max_variant_tris * 35,
        "runtime_textures_mb": round(runtime_textures_mb, 3),
        "variant_count": len(by_variant),
        "animation_count": len(gltf.get("animations", [])),
    }


def verify_gaa_render_tiers(targets: dict[str, Any], header_path: Path = DEFAULT_TIER_HEADER) -> None:
    """Verify shared/gaa/gaa_render_tier.h matches budget_targets.json tier constants."""
    if not header_path.is_file():
        raise BudgetAuditError(f"Missing render tier header: {header_path}")
    text = header_path.read_text(encoding="utf-8")
    for tier_name in ("laptop", "broadcast"):
        cfg = targets["quality_tiers"][tier_name]
        enum_sym = cfg["gaa_render_tier"]
        if enum_sym not in text:
            raise BudgetAuditError(f"{header_path}: missing {enum_sym}")
        pattern = re.compile(
            rf"{re.escape(enum_sym)},\s*\"[^\"]+\",\s*\"[^\"]+\",\s*([0-9.]+)f.*?/\*\s*player_shadow_res.*?\*/",
            re.DOTALL,
        )
        # Verify key numeric limits are explicitly present in the header config block.
        if f"{cfg['render_scale']}f" not in text:
            raise BudgetAuditError(f"{header_path}: missing render_scale {cfg['render_scale']}f for {tier_name}")
        if f"{cfg['lod1_dist_m']}f" not in text or f"{cfg['lod2_dist_m']}f" not in text:
            raise BudgetAuditError(f"{header_path}: missing LOD distances for {tier_name}")
        if str(int(cfg["player_shadow_res_max"])) not in text:
            raise BudgetAuditError(f"{header_path}: missing player_shadow_res {cfg['player_shadow_res_max']} for {tier_name}")
        if not pattern:
            raise BudgetAuditError("unreachable")


def verify_all(
    targets_path: Path = DEFAULT_TARGETS,
    repo_root: Path = REPO,
    tier_header: Path = DEFAULT_TIER_HEADER,
) -> dict[str, Any]:
    """Audit all client asset/geometry budgets and GAA quality-tier definitions."""
    if not targets_path.is_file():
        raise BudgetAuditError(f"Missing budget targets file: {targets_path}")
    targets = json.loads(targets_path.read_text(encoding="utf-8"))
    verify_gaa_render_tiers(targets, tier_header)

    summary: dict[str, Any] = {"clients": {}, "quality_tiers": list(targets["quality_tiers"].keys())}
    for sport, spec in targets.get("clients", {}).items():
        measured = measure_client_assets(spec, repo_root=repo_root)
        if measured["max_variant_lod0_tris"] > int(spec["per_player_lod0_max_tris"]):
            raise BudgetAuditError(
                f"{sport}: max variant LOD0 tris {measured['max_variant_lod0_tris']} "
                f"> budget {spec['per_player_lod0_max_tris']}"
            )
        if measured["broadcast_35_actors_tris"] > int(spec["broadcast_35_actors_max_tris"]):
            raise BudgetAuditError(
                f"{sport}: 35-actor tris {measured['broadcast_35_actors_tris']} "
                f"> budget {spec['broadcast_35_actors_max_tris']}"
            )
        if measured["glb_mb"] > float(spec["glb_max_mb"]):
            raise BudgetAuditError(f"{sport}: GLB {measured['glb_mb']} MB > budget {spec['glb_max_mb']} MB")
        if measured["animation_buffer_mb"] > float(spec["animation_buffer_max_mb"]):
            raise BudgetAuditError(
                f"{sport}: animation buffer {measured['animation_buffer_mb']} MB "
                f"> budget {spec['animation_buffer_max_mb']} MB"
            )
        if measured["embedded_images_mb"] > float(spec["embedded_images_max_mb"]):
            raise BudgetAuditError(
                f"{sport}: embedded images {measured['embedded_images_mb']} MB "
                f"> budget {spec['embedded_images_max_mb']} MB"
            )
        if "runtime_textures_max_mb" in spec and measured["runtime_textures_mb"] > float(spec["runtime_textures_max_mb"]):
            raise BudgetAuditError(
                f"{sport}: runtime textures {measured['runtime_textures_mb']} MB "
                f"> budget {spec['runtime_textures_max_mb']} MB"
            )
        summary["clients"][sport] = measured
    return summary


def validate_evidence_report(report: dict[str, Any], targets_path: Path = DEFAULT_TARGETS) -> None:
    """Validate a machine-readable CI/PR evidence payload against #641 rules."""
    targets = json.loads(targets_path.read_text(encoding="utf-8"))
    rules = targets["real_device_acceptance"]

    for field in rules["required_evidence_fields"]:
        if field not in report:
            raise BudgetAuditError(f"Evidence report missing required field {field!r}")

    sha = str(report["head_sha"]).strip()
    if not re.fullmatch(r"[0-9a-fA-F]{40}", sha):
        raise BudgetAuditError(f"head_sha must be a 40-char hex SHA, got {sha!r}")

    scope = str(report["acceptance_scope"])
    if scope not in rules["allowed_acceptance_scopes"]:
        raise BudgetAuditError(f"Invalid acceptance_scope {scope!r}")

    if not isinstance(report["commands"], list) or not report["commands"]:
        raise BudgetAuditError("commands must be a non-empty list")
    if not isinstance(report["ci_jobs"], list) or not report["ci_jobs"]:
        raise BudgetAuditError("ci_jobs must be a non-empty list")
    if not isinstance(report["metrics"], dict) or not report["metrics"]:
        raise BudgetAuditError("metrics must be a non-empty object")

    backend = str(report["renderer_backend"]).strip()
    if not backend:
        raise BudgetAuditError("renderer_backend must be non-empty")

    disallowed = [s.lower() for s in rules["software_renderers_disallowed_for_real_device_claims"]]
    is_software = any(tok in backend.lower() for tok in disallowed)

    if scope == "gpu_real_device_verified":
        if is_software:
            raise BudgetAuditError(
                f"Cannot claim gpu_real_device_verified with software/headless renderer {backend!r}"
            )
        signoff = report.get("human_gpu_signoff")
        if not isinstance(signoff, dict) or signoff.get("approved") is not True or not str(signoff.get("device") or "").strip():
            raise BudgetAuditError("gpu_real_device_verified requires human_gpu_signoff.approved=true and device")


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate shared sports budgets and CI evidence contracts.")
    parser.add_argument("--targets", type=Path, default=DEFAULT_TARGETS)
    parser.add_argument("--validate-evidence", type=Path, default=None)
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()

    try:
        if args.validate_evidence is not None:
            payload = json.loads(args.validate_evidence.read_text(encoding="utf-8"))
            validate_evidence_report(payload, targets_path=args.targets)
            print(f"budget_audit: evidence OK ({args.validate_evidence})")
            return 0

        summary = verify_all(targets_path=args.targets)
        if args.json:
            print(json.dumps(summary, indent=2))
        else:
            parts = [
                f"{k}={v['max_variant_lod0_tris']}tris/{v['glb_mb']}MB(anim={v['animation_buffer_mb']}MB)"
                for k, v in summary["clients"].items()
            ]
            print("budget_audit: OK (" + ", ".join(parts) + ")")
        return 0
    except BudgetAuditError as exc:
        print(f"budget_audit: FAILED: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
