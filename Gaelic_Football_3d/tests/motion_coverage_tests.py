#!/usr/bin/env python3
"""Metadata inventory: enumerate unknowns rather than infer contact."""
import importlib.util
import json
import struct
import tempfile
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("motion_coverage", GAME / "tools/motion_coverage.py")
coverage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(coverage)


class MotionCoverage(unittest.TestCase):
    def test_mapping_sources_missing_and_duplicate_matches(self):
        manifest = {"clips": [
            {"clip_id": "mz_gaelic_kick", "root_motion": "authored_planar",
             "root_trajectory": {"samples": [1, 2]}, "events": {"ball_contact_frac": 0.5}},
            {"clip_id": "mz_kick", "root_motion": "in_place", "events": {"ball_contact_frac": -1}},
            {"clip_id": "walk", "events": {}},
        ]}
        result = coverage.inventory(["mz_kick", "unlisted"], manifest,
                                    {"clips": {"mz_kick": {"contact_frac": 0.6}}})
        kick, other = result["clips"]
        self.assertEqual(kick["glb_clip"], "mz_kick")
        self.assertEqual(len(kick["manifest"]), 2)
        self.assertEqual(kick["manifest"][0]["trajectory_samples"], 2)
        self.assertEqual(kick["manifest"][0]["ball_contact_frac"], 0.5)
        self.assertIsNone(kick["manifest"][1]["ball_contact_frac"])
        self.assertEqual(kick["meshy_contact_frac"], 0.6)
        self.assertFalse(other["meshy_record"])
        self.assertEqual(result["manifest_clip_ids_not_in_glb"], ["walk"])
        self.assertEqual(coverage.glb_name("mz_aussie_sprint"), "mz_sprint")

    def test_invalid_contacts_are_not_treated_as_values(self):
        for value in (None, -1, 1.1, float("nan"), True, "0.5"):
            self.assertIsNone(coverage.contact(value))
        self.assertEqual(coverage.contact(0), 0)
        self.assertEqual(coverage.contact(1), 1)

    def test_glb_header_and_duplicate_names(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "model.glb"
            def put(names):
                data = json.dumps({"animations": [{"name": x} for x in names]}).encode()
                path.write_bytes(struct.pack("<4sIIII", b"glTF", 2, 20 + len(data), len(data), 0x4E4F534A) + data)
            put(["run", "kick"])
            self.assertEqual(coverage.glb_animations(path), ["run", "kick"])
            put(["run", "run"])
            with self.assertRaises(ValueError):
                coverage.glb_animations(path)
            path.write_bytes(b"bad")
            with self.assertRaises(ValueError):
                coverage.glb_animations(path)

    def test_shipped_glb_is_fully_listed(self):
        names = coverage.glb_animations(GAME / "assets/models/gaelic_player.glb")
        man = json.loads((GAME.parent / "shared/arena_motion/manifests/gaelic.manifest.json").read_text(encoding="utf-8"))
        meshy = json.loads((GAME / "assets/models/meshy_clips.json").read_text(encoding="utf-8"))
        report = coverage.inventory(names, man, meshy)
        self.assertEqual(report["glb_count"], len(report["clips"]))
        self.assertEqual(set(names), {c["glb_clip"] for c in report["clips"]})


if __name__ == "__main__":
    unittest.main(verbosity=2)
