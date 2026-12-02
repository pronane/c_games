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
        owned.write_text(json.dumps({"duration": 1, "keys": [[0.0, {"hips": [0.0, 0.0, 0.0]}]]}))
        try:
            M.build_sport_manifest("gaelic", repo_root=root)
        except M.ManifestValidationError as exc:
            assert "mz_gaelic_idle" in str(exc) and "explicit licence" in str(exc)
        else:
            raise AssertionError("Owned asset inherited unrelated starter licence")
        owned.write_text(json.dumps({"duration": 1, "keys": [[0.0, {"hips": [0.0, 0.0, 0.0]}]], "licence": {"spdx": "LicenseRef-Example", "redistribution": "unknown"}}))
        try:
            M.validate_manifest(M.build_sport_manifest("gaelic", repo_root=root))
        except M.ManifestValidationError as exc:
            assert "redistribution='unknown'" in str(exc)
        else:
            raise AssertionError("Unknown redistribution was treated as permission")
        owned.write_text(json.dumps({"duration": 1, "keys": [[0.0, {"hips": [0.0, 0.0, 0.0]}]], "licence": {"spdx": "LicenseRef-Example", "redistribution": "yes"}}))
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


def test_quality_gates_reject_corrupt_clips_and_timing() -> None:
    man = M.build_sport_manifest("gaelic", repo_root=REPO_ROOT)

    bad_contact = copy.deepcopy(man)
    bad_contact["clips"][0]["events"]["ball_contact_frac"] = 1.25
    try:
        M.validate_manifest(bad_contact)
        raise AssertionError("Expected out-of-bounds ball_contact_frac to fail")
    except M.ManifestValidationError:
        pass

    bad_hit = copy.deepcopy(man)
    bad_hit["clips"][0]["events"]["hit_start_frac"] = 0.7
    bad_hit["clips"][0]["events"]["hit_end_frac"] = 0.4
    try:
        M.validate_manifest(bad_hit)
        raise AssertionError("Expected inverted hit window to fail")
    except M.ManifestValidationError:
        pass

    bad_inplace = copy.deepcopy(man)
    bad_inplace["clips"][0]["root_motion"] = "in_place"
    bad_inplace["clips"][0]["root_displacement_m"] = 0.08
    try:
        M.validate_manifest(bad_inplace)
        raise AssertionError("Expected fabricated in_place displacement to fail")
    except M.ManifestValidationError:
        pass

    with TemporaryDirectory() as directory:
        root = Path(directory)
        sf = root / "sprite_forge"
        for name in ("game_packs", "motion_library", "motion_library_owned"):
            (sf / name).mkdir(parents=True)
        (sf / "game_packs/gaelic.json").write_text(json.dumps({"moves": [{"name": "idle"}]}))
        (sf / "motion_library/licence.json").write_text(json.dumps({"spdx": "CC0-1.0", "redistribution": "yes"}))
        owned = sf / "motion_library_owned/mz_gaelic_idle.json"
        owned.write_text(json.dumps({
            "duration": 1.0,
            "keys": [],
            "licence": {"spdx": "LicenseRef-Example", "redistribution": "yes"},
        }))
        built = M.build_sport_manifest("gaelic", repo_root=root)
        try:
            M.validate_manifest(built, repo_root=root)
            raise AssertionError("Expected empty keys clip to fail")
        except M.ManifestValidationError as exc:
            assert "empty or missing 'keys'" in str(exc)

        owned.write_text(json.dumps({
            "duration": 1.0,
            "keys": [[0.0, {"hips": [0.0, float("nan"), 0.0]}]],
            "licence": {"spdx": "LicenseRef-Example", "redistribution": "yes"},
        }, allow_nan=True))
        built_nan = M.build_sport_manifest("gaelic", repo_root=root)
        try:
            M.validate_manifest(built_nan, repo_root=root)
            raise AssertionError("Expected NaN bone transform to fail")
        except M.ManifestValidationError as exc:
            assert "non-finite bone transform" in str(exc)


def test_root_motion_is_never_fabricated() -> None:
    man = M.build_sport_manifest("gaelic", repo_root=REPO_ROOT)
    for clip in man["clips"]:
        rt = clip["root_trajectory"]
        assert rt["space"] == "facing_root_xz"
        assert rt["times_s"] == [0.2, 0.4, 0.6]
        if clip["root_displacement_m"] < 0.05:
            assert clip["root_motion"] == "in_place"
            for smp in rt["samples"]:
                assert smp["offsets_xz"] == [[0.0, 0.0], [0.0, 0.0], [0.0, 0.0]]
        else:
            assert clip["root_motion"] == "authored_planar"
            assert any(abs(o[0]) > 1e-4 or abs(o[1]) > 1e-4 for smp in rt["samples"] for o in smp["offsets_xz"])

    bad_in_place = json.loads(json.dumps(man))
    ip = next(c for c in bad_in_place["clips"] if c["root_motion"] == "in_place")
    ip["root_trajectory"]["samples"][0]["offsets_xz"][0] = [0.2, 0.0]
    try:
        M.validate_manifest(bad_in_place, repo_root=REPO_ROOT)
        raise AssertionError("Expected fabricated in_place trajectory offset to fail")
    except M.ManifestValidationError as exc:
        assert "fabricated planar offset" in str(exc)

    bad_facing = json.loads(json.dumps(man))
    bad_facing["clips"][0]["root_trajectory"]["samples"][0]["facings_xz"][0] = [0.0, 0.0]
    try:
        M.validate_manifest(bad_facing, repo_root=REPO_ROOT)
        raise AssertionError("Expected non-unit trajectory facing to fail")
    except M.ManifestValidationError as exc:
        assert "non-unit trajectory facing" in str(exc)


if __name__ == "__main__":
    test_import_all_four_sports()
    test_rejects_missing_provenance_or_licence()
    test_owned_clip_cannot_inherit_starter_licence()
    test_quality_gates_reject_corrupt_clips_and_timing()
    test_root_motion_is_never_fabricated()
    print("Shared arena_motion manifest tests passed.")
