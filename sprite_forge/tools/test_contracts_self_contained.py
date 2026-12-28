#!/usr/bin/env python3
"""Pure-stdlib verification of #413, #414, #415, #450, and #557."""
from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

SF_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = SF_ROOT.parent
sys.path.insert(0, str(SF_ROOT / "tools"))

import check_asset_budgets as CB  # noqa: E402
import check_self_contained as CSC  # noqa: E402
import validate_schemas as VS  # noqa: E402


def test_standin_moves_replaced_450() -> None:
    expected_non_standin = {
        "gaelic.json": {"tackle": "mz_gaelic_tackle", "hold": "mz_gaelic_hold", "injured_idle": "mz_gaelic_injured_idle"},
        "tennis.json": {"backhand": "backhand", "volley": "volley"},
        "wrestling.json": {"grapple": "grapple", "slam": "slam", "pin": "pin"},
        "shooter.json": {"aim": "aim"},
        "beat_em_up.json": {"pickup": "pickup"},
        "rugby.json": {"scrum": "rugby_scrum"},
    }
    for pack_file, mapping in expected_non_standin.items():
        data = json.loads((SF_ROOT / "game_packs" / pack_file).read_text(encoding="utf-8"))
        by_name = {m["name"]: m for m in data["moves"]}
        for move_name, expected_clip in mapping.items():
            m = by_name[move_name]
            if pack_file == "gaelic.json":
                assert expected_clip in (m.get("prefer") or [])
                assert (SF_ROOT / "motion_library_owned" / f"{expected_clip}.json").is_file()
            elif pack_file == "rugby.json":
                assert m.get("library") == expected_clip, f"{pack_file}:{move_name} -> {m.get('library')}"
                assert expected_clip in (m.get("own") or []), f"{pack_file}:{move_name} missing own {expected_clip}"
            else:
                assert m.get("library") == expected_clip, f"{pack_file}:{move_name} -> {m.get('library')}"
                assert (SF_ROOT / "motion_library" / f"{expected_clip}.json").is_file()


def test_schemas_and_self_contained_413_414_415() -> None:
    assert VS.main() == 0
    assert CSC.main() == 0


def test_asset_budgets_557() -> None:
    import struct, tempfile
    # Self-contained synthetic GLB budget verification (no sibling folder paths).
    gltf = {
        "asset": {"version": "2.0"},
        "buffers": [{"byteLength": 48}],
        "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 12}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"},
        ],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "mode": 4}]}],
    }
    jb = json.dumps(gltf).encode("utf-8")
    jb += b" " * ((4 - len(jb) % 4) % 4)
    bin_b = b"\x00" * 48
    total = 12 + 8 + len(jb) + 8 + len(bin_b)
    glb = struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(jb), 0x4E4F534A) + jb + struct.pack("<II", len(bin_b), 0x004E4942) + bin_b
    with tempfile.TemporaryDirectory() as tmp:
        p = Path(tmp) / "player_test.glb"
        p.write_bytes(glb)
        info, fails = CB.check_glb_budget(p, tier="web")
        assert not fails, f"Budget failure: {fails}"
        assert info["triangles"] == 1
        assert info["models_and_textures_mb"] <= 20.0
        # one squad file may have its own limit, and only that file
        budgets = json.loads(CB.BUDGETS_PATH.read_text(encoding="utf-8"))
        budgets["scene"]["broadcast_25_people_triangles_max"] = 0
        assert CB.check_glb_budget(p, budgets=budgets, squad_variant=True)[1]
        budgets["scene"]["squad_file_triangles_max"] = {p.name: 1}
        assert not CB.check_glb_budget(p, budgets=budgets, squad_variant=True)[1]


if __name__ == "__main__":
    test_standin_moves_replaced_450()
    test_schemas_and_self_contained_413_414_415()
    test_asset_budgets_557()
    import test_sport_profile_resolution
    suite = unittest.defaultTestLoader.loadTestsFromModule(test_sport_profile_resolution)
    if not unittest.TextTestRunner().run(suite).wasSuccessful():
        sys.exit(1)
    print("Sprite Forge contracts, self-containment, #450, and #557 budget tests passed.")
