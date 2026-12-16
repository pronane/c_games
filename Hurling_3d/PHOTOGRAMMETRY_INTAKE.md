# Hurling scan / photogrammetry intake gate

See [`REVIEW_TRACKER.md`](REVIEW_TRACKER.md) for the live status of all human review and acceptance gates.

## Current state

There is no rights-cleared scan package in this checkout. The checked-in Hurling visuals are generated assets, not scans. The squad GLB now has 84 mesh primitives, including 12 dedicated `skin` primitives with non-overlapping per-look cells in a documented 4x3 `TEXCOORD_0` bake atlas (head, neck and exposed limb islands; the umpire has no bare-shin islands). The general `body` material still contains equipment and other non-skin surfaces; scan data must target only the new `skin` material and must not replace `body`.

This is a procedural UV/material target only: it has no scan base-color image, no photogrammetry-derived geometry, and no scan baked into it. Existing procedural vertex colors/materials remain the fallback. The runtime does not auto-load or apply a scan. See [`evidence/skin_uv_target_layout.png`](evidence/skin_uv_target_layout.png) for a schematic of the generated UV cells; it is not a texture map or 3D render. The browser kit viewer is a supplemental visual aid and does not provide a scan bake or Raylib acceptance.

## Package preparation

Keep consent/permission documents in the approved private records store, **not in this repository**. Use a non-identifying `asset_ref` and reviewer reference in the package. A rights evidence digest is an audit pointer only; the script cannot confirm that the document exists, is authentic, or grants the required rights. Do not add a real person's name, face metadata, or private contact details to the manifest.

A candidate package directory should contain:

- `manifest.json` (schema version 1; example below)
- `source.glb` with its original scan geometry and embedded base-color texture, or a local `base_color_image` if the model has no embedded base-color texture
- Any private rights evidence retained separately, referenced by SHA-256 digest only

The checker currently accepts local glTF 2.0 **GLB** source models only. It does not download remote resources. Every source primitive must contain position data and `TEXCOORD_0`; the source must expose a base-color image. A loose texture is only acceptable when its intended target bake is documented.

Example manifest (replace all values with real, reviewed evidence; these values are documentation placeholders, not a usable clearance):

```json
{
  "schema_version": 1,
  "asset_ref": "internal-anonymous-reference",
  "capture_method": "photogrammetry",
  "source_model": "source.glb",
  "source_model_sha256": "<64-hex SHA-256 of source.glb>",
  "base_color_image": "albedo.png",
  "base_color_sha256": "<64-hex SHA-256 of albedo.png>",
  "integration": {
    "mapping_mode": "baked_to_target_skin_uv"
  },
  "rights": {
    "status": "cleared",
    "license_or_permission": "internal rights-record reference",
    "permission_evidence_sha256": "<64-hex digest of private permission evidence>",
    "consent_evidence_sha256": "<64-hex digest of private subject-consent evidence>",
    "reviewer_ref": "non-identifying-reviewer-reference",
    "reviewed_utc": "YYYY-MM-DDTHH:MM:SSZ"
  }
}
```

`base_color_image` and its hash are optional when a valid base-color image is embedded in a material of `source.glb`; `source_model_sha256` is always required. For an embedded image, the GLB hash covers the image bytes. The example's digest placeholders intentionally fail validation and must never be treated as clearance.

## Preflight

From `Hurling_3d/`:

```sh
python3 tools/photogrammetry_preflight.py
python3 tools/photogrammetry_preflight.py --package /path/to/private-scan-package --target assets/hurler_squad.glb --json
```

The default command is read-only and inspects the current Hurling target. With a package, the script checks local file paths, GLB structure, hashes, position/UV attributes, base-color image format/dimensions, required rights-review declarations, and the target's skin-only material/UV gate. A technically passing package is only `READY_FOR_HUMAN_REVIEW`; the script never modifies assets or marks visual/legal acceptance.

## Required work before any application

1. Obtain a documented, rights-cleared, consented, non-identifying scan package and have a human reviewer verify the private source records.
2. Review the generated `skin` UV target and confirm the chosen scan retopology/bake source actually matches its head/neck/limb projection. The atlas isolates all 12 looks, but it is not proof that an arbitrary scan can be registered or baked without distortion.
3. Once alignment is verified, bake only to the matching per-look cell and `skin` material using a documented, reproducible process. Preserve the current procedural vertex-color fallback and all clothing, helmet, hair, boots, eyes, and Hurling equipment materials.
4. Run the preflight, provenance/hash audits, model/UV checks, and existing Hurling test suites. Compare the candidate with the existing look in the actual game renderer and obtain human likeness/visual approval before switching any runtime asset.

Until those conditions are met, no scan should be applied and no Hurling model should be described as photogrammetry-derived or scan-validated.
