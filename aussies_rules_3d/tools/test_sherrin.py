"""The Sherrin mesh is the ball the profile describes, and the file on disk is that mesh."""

from __future__ import annotations

import importlib.util
import json
import math
import struct
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
GLB = ROOT / "aussies_rules_3d/public/assets/ball.glb"

spec = importlib.util.spec_from_file_location("build_sherrin", HERE / "build_sherrin.py")
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


def load(data: bytes):
    json_len = struct.unpack_from("<I", data, 12)[0]
    return json.loads(data[20:20 + json_len])


class SherrinMeshTests(unittest.TestCase):
    def test_disk_matches_the_builder(self):
        radius, axis_ratio = builder.read_profile()
        self.assertEqual(GLB.read_bytes(), builder.build(radius, axis_ratio))

    def test_proportions_are_the_law_band(self):
        radius, axis_ratio = builder.read_profile()
        short_mm = 2 * math.pi * radius * 1000
        long_mm = builder.ellipse_circumference(radius * axis_ratio, radius) * 1000
        self.assertGreaterEqual(short_mm, 545)
        self.assertLessEqual(short_mm, 555)
        self.assertGreaterEqual(long_mm, 720)
        self.assertLessEqual(long_mm, 730)
        self.assertAlmostEqual(axis_ratio, 1.6, places=5)

    def test_four_seams_one_lace_and_a_cheap_mesh(self):
        doc = load(GLB.read_bytes())
        names = [m["name"] for m in doc["materials"]]
        self.assertEqual(names[0], "leather")
        self.assertEqual(names.count("seam"), 4)
        self.assertEqual(names.count("lace"), 1)
        tris = 0
        for prim in doc["meshes"][0]["primitives"]:
            tris += doc["accessors"][prim["indices"]]["count"] // 3
        self.assertLess(tris, builder.TRI_BUDGET)
        self.assertGreater(tris, 1000)
        leather = doc["accessors"][doc["meshes"][0]["primitives"][0]["attributes"]["POSITION"]]
        span = [leather["max"][i] - leather["min"][i] for i in range(3)]
        self.assertAlmostEqual(span[0], 0.28, places=4)
        self.assertAlmostEqual(span[1], 0.175, places=4)
        self.assertAlmostEqual(span[2], 0.175, places=4)
        # No texture maps: the seams are geometry, which is the Shield budget.
        self.assertNotIn("textures", doc)
        self.assertNotIn("images", doc)


if __name__ == "__main__":
    unittest.main()
