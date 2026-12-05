#!/usr/bin/env python3
"""Offline export-alignment gate between Sprite Forge, Meshy sources, GLB, and shared manifest (#645)."""
from __future__ import annotations

import hashlib
import json
import struct
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "shared" / "arena_motion"))

import manifest as M  # noqa: E402


def _sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def test_gaelic_sprite_forge_export_alignment() -> None:
    meshy_pack = json.loads((REPO_ROOT / "sprite_forge/game_packs/meshy/gaelic.json").read_text(encoding="utf-8"))
    meshy_ledger = json.loads((REPO_ROOT / "Gaelic_Football_3d/assets/models/meshy_clips.json").read_text(encoding="utf-8"))
    gaelic_manifest = json.loads((REPO_ROOT / "shared/arena_motion/manifests/gaelic.manifest.json").read_text(encoding="utf-8"))

    raw = (REPO_ROOT / "Gaelic_Football_3d/assets/models/gaelic_player.glb").read_bytes()
    clen = struct.unpack_from("<I", raw, 12)[0]
    gltf = json.loads(raw[20 : 20 + clen].decode("utf-8"))
    glb_anims = {a["name"]: a for a in gltf.get("animations", [])}

    assert meshy_ledger.get("licence") == "LicenseRef-Owned-Meshy"
    clips = meshy_ledger["clips"]
    assert len(clips) == 65

    # 1) Every shipped Meshy clip ledger entry matches its Sprite Forge source JSON sha256 and exists in the GLB.
    for clip_name, entry in clips.items():
        assert clip_name in glb_anims, f"Missing exported GLB clip {clip_name!r}"
        src_path = (REPO_ROOT / entry["source"]).resolve()
        assert src_path.is_file(), f"Missing Sprite Forge source {entry['source']!r}"
        assert _sha256(src_path) == entry["sha256"], f"SHA-256 mismatch for {clip_name!r}"
        src_data = json.loads(src_path.read_text(encoding="utf-8"))
        assert src_data["licence"]["spdx"] == "LicenseRef-Owned-Meshy"
        assert src_data["licence"]["redistribution"] == "yes"
        assert abs(float(src_data["duration"]) - float(entry["seconds"])) <= 0.06, (
            f"Duration drift for {clip_name!r}: source={src_data['duration']} vs ledger={entry['seconds']}"
        )

    # 2) Core Gaelic Meshy pack moves are aligned with both the shipped ledger and shared manifest.
    manifest_by_id = {c["id"]: c for c in gaelic_manifest["clips"]}
    M.validate_manifest(gaelic_manifest, strict_provenance=True, repo_root=REPO_ROOT)
    for move_name in meshy_pack["moves"]:
        glb_clip = f"mz_{move_name}"
        assert glb_clip in clips, f"Meshy pack move {move_name!r} missing from meshy_clips.json"
        if move_name in manifest_by_id:
            mentry = manifest_by_id[move_name]
            assert mentry["provenance"]["licence_spdx"] == "LicenseRef-Owned-Meshy"
            assert mentry["clip_sha256"] == clips[glb_clip]["sha256"]
            assert mentry["root_trajectory"]["space"] == "facing_root_xz"


if __name__ == "__main__":
    test_gaelic_sprite_forge_export_alignment()
    print("Sprite Forge export alignment tests passed.")
