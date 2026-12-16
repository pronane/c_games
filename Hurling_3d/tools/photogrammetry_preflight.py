#!/usr/bin/env python3
"""Read-only Hurling scan-package and target-UV preflight.

This tool never modifies a model, texture, provenance record, or game asset.
It checks a local GLB package and explicit human-entered rights evidence refs,
then reports whether a scan is technically ready for human review. It does not
validate the truth of a license/consent declaration or grant acceptance.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import json
import re
import struct
import sys
from pathlib import Path
from typing import Any

GLB_MAGIC = b"glTF"
JSON_CHUNK = 0x4E4F534A
BIN_CHUNK = 0x004E4942
SHA256_RE = re.compile(r"^[0-9a-fA-F]{64}$")
SKIN_ROLES = {"skin", "human_skin", "skin_basecolor", "skin_albedo"}


class PreflightError(Exception):
    pass


def parse_glb(path: Path) -> tuple[dict[str, Any], bytes]:
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise PreflightError(f"cannot read model {path}: {exc}") from exc
    if len(raw) < 20:
        raise PreflightError(f"{path}: truncated GLB")
    magic, version, declared_length = struct.unpack_from("<4sII", raw, 0)
    if magic != GLB_MAGIC or version != 2 or declared_length != len(raw):
        raise PreflightError(f"{path}: expected a complete glTF 2.0 binary GLB")
    offset = 12
    json_chunk = None
    binary_chunk = b""
    while offset + 8 <= len(raw):
        chunk_length, chunk_type = struct.unpack_from("<II", raw, offset)
        offset += 8
        if chunk_length > len(raw) - offset:
            raise PreflightError(f"{path}: chunk exceeds declared GLB length")
        chunk = raw[offset : offset + chunk_length]
        offset += chunk_length
        if chunk_type == JSON_CHUNK:
            json_chunk = chunk
        elif chunk_type == BIN_CHUNK:
            binary_chunk = chunk
    if json_chunk is None:
        raise PreflightError(f"{path}: missing JSON chunk")
    try:
        document = json.loads(json_chunk.decode("utf-8").rstrip(" \t\r\n\0"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise PreflightError(f"{path}: invalid GLB JSON chunk: {exc}") from exc
    if document.get("asset", {}).get("version") != "2.0":
        raise PreflightError(f"{path}: glTF asset version is not 2.0")
    return document, binary_chunk


def safe_local_path(root: Path, relative: str) -> Path:
    if not isinstance(relative, str) or not relative.strip():
        raise PreflightError("manifest path must be a non-empty relative path")
    candidate = (root / relative).resolve()
    try:
        candidate.relative_to(root.resolve())
    except ValueError as exc:
        raise PreflightError(f"manifest path escapes package root: {relative}") from exc
    return candidate


def image_dimensions(data: bytes, label: str) -> tuple[int, int, str]:
    if len(data) >= 24 and data[:8] == b"\x89PNG\r\n\x1a\n":
        width, height = struct.unpack_from(">II", data, 16)
        if width and height:
            return width, height, "PNG"
    if data[:2] == b"\xff\xd8":
        i = 2
        while i + 4 <= len(data):
            if data[i] != 0xFF:
                i += 1
                continue
            while i < len(data) and data[i] == 0xFF:
                i += 1
            if i >= len(data):
                break
            marker = data[i]
            i += 1
            if marker in (0xD8, 0xD9) or 0xD0 <= marker <= 0xD7:
                continue
            if i + 2 > len(data):
                break
            segment_length = struct.unpack_from(">H", data, i)[0]
            if segment_length < 2 or i + segment_length > len(data):
                break
            if marker in {0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF}:
                if segment_length < 7:
                    break
                height, width = struct.unpack_from(">HH", data, i + 3)
                return width, height, "JPEG"
            i += segment_length
    raise PreflightError(f"{label}: base-color image must be a readable PNG or JPEG")


def glb_image_bytes(
    document: dict[str, Any], binary: bytes, image_index: int, model_path: Path, package_root: Path
) -> tuple[bytes, str]:
    images = document.get("images", [])
    if image_index < 0 or image_index >= len(images):
        raise PreflightError("base-color texture references a missing image")
    image = images[image_index]
    if "bufferView" in image:
        views = document.get("bufferViews", [])
        view_index = image["bufferView"]
        if not isinstance(view_index, int) or view_index < 0 or view_index >= len(views):
            raise PreflightError("embedded image references an invalid bufferView")
        view = views[view_index]
        offset = int(view.get("byteOffset", 0))
        length = int(view.get("byteLength", 0))
        data = binary[offset : offset + length]
        if len(data) != length or not data:
            raise PreflightError("embedded base-color image data is truncated")
        return data, f"{model_path.name} embedded image {image_index}"
    uri = image.get("uri", "")
    if uri.startswith("data:"):
        try:
            header, payload = uri.split(",", 1)
            if ";base64" not in header:
                raise ValueError("non-base64 data URI")
            return base64.b64decode(payload, validate=True), f"{model_path.name} embedded data URI"
        except (ValueError, base64.binascii.Error) as exc:
            raise PreflightError(f"invalid embedded image URI: {exc}") from exc
    if not uri or "://" in uri:
        raise PreflightError("external or remote image URI is not permitted in scan packages")
    image_path = safe_local_path(package_root, str((model_path.parent / uri).relative_to(package_root)))
    try:
        return image_path.read_bytes(), str(image_path.relative_to(package_root))
    except OSError as exc:
        raise PreflightError(f"cannot read image {image_path}: {exc}") from exc


def inspect_materials(document: dict[str, Any]) -> dict[str, Any]:
    materials = document.get("materials", [])
    textures = document.get("textures", [])
    images = document.get("images", [])
    base_color_refs: list[dict[str, Any]] = []
    for index, material in enumerate(materials):
        pbr = material.get("pbrMetallicRoughness", {})
        texture_info = pbr.get("baseColorTexture")
        if not texture_info:
            continue
        tex_index = texture_info.get("index", -1)
        if not isinstance(tex_index, int) or not 0 <= tex_index < len(textures):
            continue
        image_index = textures[tex_index].get("source", -1)
        if isinstance(image_index, int) and 0 <= image_index < len(images):
            base_color_refs.append({
                "material_index": index,
                "material_name": material.get("name", f"material_{index}"),
                "texture_index": tex_index,
                "image_index": image_index,
            })
    return {"materials": materials, "base_color_refs": base_color_refs}


def inspect_mesh_uvs(document: dict[str, Any]) -> dict[str, Any]:
    materials = document.get("materials", [])
    primitives = []
    skin_primitives = []
    uv0_count = 0
    for mesh_index, mesh in enumerate(document.get("meshes", [])):
        mesh_name = mesh.get("name", f"mesh_{mesh_index}")
        for primitive_index, primitive in enumerate(mesh.get("primitives", [])):
            attrs = primitive.get("attributes", {})
            mat_index = primitive.get("material", -1)
            material = materials[mat_index] if isinstance(mat_index, int) and 0 <= mat_index < len(materials) else {}
            material_name = str(material.get("name", ""))
            extras_role = str(material.get("extras", {}).get("role", ""))
            role = extras_role.strip().lower() or material_name.strip().lower()
            has_uv0 = "TEXCOORD_0" in attrs
            item = {
                "mesh": mesh_name,
                "mesh_index": mesh_index,
                "primitive_index": primitive_index,
                "material": material_name,
                "has_position": "POSITION" in attrs,
                "has_uv0": has_uv0,
                "role": role,
            }
            primitives.append(item)
            if has_uv0:
                uv0_count += 1
            if role in SKIN_ROLES:
                skin_primitives.append(item)
    return {
        "mesh_count": len(document.get("meshes", [])),
        "primitive_count": len(primitives),
        "uv0_primitive_count": uv0_count,
        "primitives": primitives,
        "skin_primitives": skin_primitives,
    }


def inspect_target(path: Path) -> dict[str, Any]:
    document, _ = parse_glb(path)
    mesh_report = inspect_mesh_uvs(document)
    materials = document.get("materials", [])
    return {
        "path": str(path),
        "mesh_count": mesh_report["mesh_count"],
        "primitive_count": mesh_report["primitive_count"],
        "uv0_primitive_count": mesh_report["uv0_primitive_count"],
        "material_names": [str(material.get("name", "")) for material in materials],
        "dedicated_skin_material_count": len(mesh_report["skin_primitives"]),
        "skin_materials_have_uv0": bool(mesh_report["skin_primitives"])
        and all(primitive["has_uv0"] for primitive in mesh_report["skin_primitives"]),
        "skin_primitives": mesh_report["skin_primitives"],
    }


def check_rights(manifest: dict[str, Any]) -> list[str]:
    problems: list[str] = []
    rights = manifest.get("rights", {})
    if rights.get("status") != "cleared":
        problems.append("rights.status must be 'cleared' after documented human review")
    for key, label in (
        ("license_or_permission", "license/permission reference"),
        ("permission_evidence_sha256", "permission evidence SHA-256"),
        ("consent_evidence_sha256", "subject-consent evidence SHA-256"),
        ("reviewer_ref", "non-identifying reviewer reference"),
        ("reviewed_utc", "rights review date/time in UTC"),
    ):
        value = rights.get(key)
        if not isinstance(value, str) or not value.strip():
            problems.append(f"rights.{key} is required ({label})")
    for key in ("permission_evidence_sha256", "consent_evidence_sha256"):
        value = rights.get(key)
        if isinstance(value, str) and not SHA256_RE.fullmatch(value.strip()):
            problems.append(f"rights.{key} must be a 64-character SHA-256 digest")
    return problems


def validate_package(package: Path, target_report: dict[str, Any] | None) -> dict[str, Any]:
    manifest_path = package / "manifest.json"
    if not manifest_path.is_file():
        raise PreflightError(f"scan package is missing {manifest_path}")
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise PreflightError(f"cannot parse {manifest_path}: {exc}") from exc
    if manifest.get("schema_version") != 1:
        raise PreflightError("manifest.schema_version must be 1")
    problems = check_rights(manifest)

    capture_method = manifest.get("capture_method")
    if not isinstance(capture_method, str) or not capture_method.strip():
        problems.append("manifest.capture_method is required")

    model_rel = manifest.get("source_model")
    model_path = safe_local_path(package, model_rel)
    if model_path.suffix.lower() != ".glb":
        problems.append("source_model must be a local .glb; other formats need an explicit supported importer")
    if not model_path.is_file():
        problems.append(f"source_model does not exist: {model_rel}")
        document = {}
        binary = b""
    else:
        expected_hash = manifest.get("source_model_sha256", "")
        actual_hash = hashlib.sha256(model_path.read_bytes()).hexdigest()
        if not isinstance(expected_hash, str) or not SHA256_RE.fullmatch(expected_hash.strip()):
            problems.append("manifest.source_model_sha256 must be a 64-character SHA-256 digest")
        elif actual_hash.lower() != expected_hash.strip().lower():
            problems.append("manifest.source_model_sha256 does not match source_model bytes")
        document, binary = parse_glb(model_path)

    source_uvs = inspect_mesh_uvs(document) if document else {
        "mesh_count": 0, "primitive_count": 0, "uv0_primitive_count": 0, "primitives": []
    }
    if source_uvs["primitive_count"] == 0:
        problems.append("source scan contains no mesh primitives")
    if source_uvs["uv0_primitive_count"] != source_uvs["primitive_count"]:
        problems.append("every source scan primitive must have POSITION and TEXCOORD_0 UVs")
    if any(not primitive["has_position"] for primitive in source_uvs["primitives"]):
        problems.append("every source scan primitive must have POSITION data")

    materials = inspect_materials(document) if document else {"materials": [], "base_color_refs": []}
    image_result = None
    if materials["base_color_refs"]:
        ref = materials["base_color_refs"][0]
        image_bytes, image_label = glb_image_bytes(document, binary, ref["image_index"], model_path, package)
        width, height, image_format = image_dimensions(image_bytes, image_label)
        image_result = {"path": image_label, "width": width, "height": height, "format": image_format,
                        "material": ref["material_name"]}
    else:
        albedo_rel = manifest.get("base_color_image")
        if not albedo_rel:
            problems.append("source GLB has no material baseColorTexture and manifest.base_color_image is missing")
        else:
            albedo_path = safe_local_path(package, albedo_rel)
            if not albedo_path.is_file():
                problems.append(f"base_color_image does not exist: {albedo_rel}")
            else:
                image_bytes = albedo_path.read_bytes()
                expected_albedo_hash = manifest.get("base_color_sha256", "")
                actual_albedo_hash = hashlib.sha256(image_bytes).hexdigest()
                if not isinstance(expected_albedo_hash, str) or not SHA256_RE.fullmatch(expected_albedo_hash.strip()):
                    problems.append("manifest.base_color_sha256 must be a 64-character SHA-256 digest")
                elif actual_albedo_hash.lower() != expected_albedo_hash.strip().lower():
                    problems.append("manifest.base_color_sha256 does not match base_color_image bytes")
                width, height, image_format = image_dimensions(image_bytes, str(albedo_path))
                image_result = {"path": str(albedo_path.relative_to(package)), "width": width,
                                "height": height, "format": image_format, "material": "external manifest image"}

    integration = manifest.get("integration", {})
    if integration.get("mapping_mode") != "baked_to_target_skin_uv":
        problems.append("integration.mapping_mode must document a reviewed bake to the target skin UVs")
    if not target_report:
        problems.append("--target is required before scan integration can be cleared")
    elif target_report["dedicated_skin_material_count"] == 0:
        problems.append("target GLB has no dedicated skin material/primitive; baking onto the combined body material is unsafe")
    elif not target_report["skin_materials_have_uv0"]:
        problems.append("target dedicated skin primitive is missing TEXCOORD_0 UVs")

    return {
        "package": str(package),
        "asset_ref": manifest.get("asset_ref", "not provided"),
        "capture_method": capture_method,
        "source_model": str(model_path),
        "source_geometry": {
            "mesh_count": source_uvs["mesh_count"],
            "primitive_count": source_uvs["primitive_count"],
            "uv0_primitive_count": source_uvs["uv0_primitive_count"],
        },
        "base_color": image_result,
        "rights_claims": manifest.get("rights", {}),
        "target": target_report,
        "problems": problems,
        "status": "READY_FOR_HUMAN_REVIEW" if not problems else "BLOCKED",
        "automatic_application": False,
        "human_approval_required": True,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", type=Path, help="local scan-package directory containing manifest.json")
    parser.add_argument("--target", type=Path, default=Path("assets/hurler_squad.glb"),
                        help="Hurling target GLB to inspect (default: assets/hurler_squad.glb)")
    parser.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = parser.parse_args()

    try:
        target = inspect_target(args.target.resolve())
        if args.package:
            report = validate_package(args.package.resolve(), target)
        else:
            report = {
                "status": "BLOCKED_NO_SCAN_PACKAGE",
                "message": "No scan package supplied; preflight only inspected the current Hurling target.",
                "target": target,
                "automatic_application": False,
                "human_approval_required": True,
            }
    except PreflightError as exc:
        report = {"status": "BLOCKED", "problems": [str(exc)], "automatic_application": False,
                  "human_approval_required": True}
    except (OSError, ValueError, KeyError, TypeError, struct.error) as exc:
        report = {"status": "BLOCKED", "problems": [f"malformed input: {exc}"], "automatic_application": False,
                  "human_approval_required": True}

    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        print(f"photogrammetry_preflight: {report['status']}")
        if "target" in report:
            target = report["target"]
            print(f"target: {target.get('path', 'Hurling GLB')} meshes={target['mesh_count']} "
                  f"primitives={target['primitive_count']} UV0={target['uv0_primitive_count']} "
                  f"dedicated_skin_materials={target['dedicated_skin_material_count']}")
            if target["dedicated_skin_material_count"] == 0:
                print("target_gate: blocked — body material is not a skin-only UV/material region")
        for problem in report.get("problems", []):
            print(f"blocker: {problem}")
        if report.get("message"):
            print(report["message"])
        print("automatic_application: disabled; human rights and visual review remain required")
    return 0 if report["status"] == "BLOCKED_NO_SCAN_PACKAGE" else (0 if report["status"] == "READY_FOR_HUMAN_REVIEW" else 2)


if __name__ == "__main__":
    sys.exit(main())
