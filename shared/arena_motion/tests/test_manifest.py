#!/usr/bin/env python3
"""Tests for shared/arena_motion/manifest.py (#407)."""
from __future__ import annotations

import copy
import json
from tempfile import TemporaryDirectory
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "shared" / "arena_motion"))

import manifest as M  # noqa: E402


def test_import_all_four_sports() -> None:
    expected_min = {"gaelic": 30, "hurling": 18, "aussie_rules": 18, "rugby": 20}
    for sport, min_clips in expected_min.items():
        man = M.build_sport_manifest(sport, repo_root=REPO_ROOT)
        M.validate_manifest(man, strict_provenance=True)
        assert man["format"] == M.MANIFEST_FORMAT
        assert man["version"] == M.MANIFEST_VERSION
        assert man["sport"] == sport
        assert len(man["clips"]) >= min_clips
        owned = [c for c in man["clips"] if "motion_library_owned" in c["clip_path"]]
        assert len(owned) >= 15, f"{sport} expected >=15 owned Meshy clips, got {len(owned)}"
        for c in owned:
            assert c["provenance"]["licence_spdx"] == "LicenseRef-Owned-Meshy"
            assert c["provenance"]["redistribution"] == "yes"

        rows = M.to_arena_motion_rows(man)
        assert len(rows) == len(man["clips"])
        # Contact actions must have seconds_until_contact < sentinel (1.5), idle must equal 1.5
        idle = next(r for r in rows if r["id"] == "idle")
        assert idle["seconds_until_contact"] == M.NO_CONTACT_SENTINEL_S


def test_rejects_missing_provenance_or_licence() -> None:
    man = M.build_sport_manifest("gaelic", repo_root=REPO_ROOT)

    no_prov = copy.deepcopy(man)
    del no_prov["clips"][0]["provenance"]
    try:
        M.validate_manifest(no_prov, strict_provenance=True)
        raise AssertionError("Expected missing provenance to fail validation")
    except M.ManifestValidationError:
        pass

    blank_spdx = copy.deepcopy(man)
    blank_spdx["clips"][0]["provenance"]["licence_spdx"] = ""
    try:
        M.validate_manifest(blank_spdx, strict_provenance=True)
        raise AssertionError("Expected blank licence_spdx to fail validation")
    except M.ManifestValidationError:
        pass

    no_redist = copy.deepcopy(man)
    no_redist["clips"][0]["provenance"]["redistribution"] = "no"
    try:
        M.validate_manifest(no_redist, strict_provenance=True)
        raise AssertionError("Expected redistribution='no' to fail validation")
    except M.ManifestValidationError:
        pass


def test_owned_clip_cannot_inherit_starter_licence() -> None:
    with TemporaryDirectory() as directory:
        root = Path(directory)
        sf = root / "sprite_forge"
        for name in ("game_packs", "motion_library", "motion_library_owned"):
            (sf / name).mkdir(parents=True)
        (sf / "game_packs/gaelic.json").write_text(json.dumps({"moves": [{"name": "idle"}]}))
        (sf / "motion_library/licence.json").write_text(json.dumps({"spdx": "CC0-1.0", "redistribution": "yes"}))
        owned = sf / "motion_library_owned/mz_gaelic_idle.json"
        owned.write_text(json.dumps({"duration": 1}))
        try:
            M.build_sport_manifest("gaelic", repo_root=root)
        except M.ManifestValidationError as exc:
            assert "mz_gaelic_idle" in str(exc) and "explicit licence" in str(exc)
        else:
            raise AssertionError("Owned asset inherited unrelated starter licence")
        owned.write_text(json.dumps({"duration": 1, "licence": {"spdx": "LicenseRef-Example", "redistribution": "unknown"}}))
        try:
            M.validate_manifest(M.build_sport_manifest("gaelic", repo_root=root))
        except M.ManifestValidationError as exc:
            assert "redistribution='unknown'" in str(exc)
        else:
            raise AssertionError("Unknown redistribution was treated as permission")
        owned.write_text(json.dumps({"duration": 1, "licence": {"spdx": "LicenseRef-Example", "redistribution": "yes"}}))
        pinned = M.build_sport_manifest("gaelic", repo_root=root)
        M.validate_manifest(pinned, repo_root=root)
        owned.write_text(owned.read_text() + "\n")
        try:
            M.validate_manifest(pinned, repo_root=root)
        except M.ManifestValidationError as exc:
            assert "SHA-256 mismatch" in str(exc)
        else:
            raise AssertionError("Modified clip matched the pinned source digest")
        owned.unlink()
        fallback = M.build_sport_manifest("gaelic", repo_root=root)
        M.validate_manifest(fallback)
        assert fallback["clips"][0]["clip_path"] == ""
        assert fallback["clips"][0]["provenance"]["licence_spdx"] == "CC0-1.0"


def test_root_motion_is_never_fabricated() -> None:
    man = M.build_sport_manifest("gaelic", repo_root=REPO_ROOT)
    for clip in man["clips"]:
        if clip["root_displacement_m"] < 0.05:
            assert clip["root_motion"] == "in_place"
        else:
            assert clip["root_motion"] == "authored_planar"


if __name__ == "__main__":
    test_import_all_four_sports()
    test_rejects_missing_provenance_or_licence()
    test_owned_clip_cannot_inherit_starter_licence()
    test_root_motion_is_never_fabricated()
    print("Shared arena_motion manifest tests passed.")
