#!/usr/bin/env python3
"""Tests for the three-stage Gaelic kick lean audit (#646)."""

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Gaelic_Football_3d/tools"))
from kick_lean_audit import run_audit  # noqa: E402


class KickLeanAuditTests(unittest.TestCase):
    def test_reexported_high_kick_eliminates_backward_amplification(self):
        rep = run_audit(ROOT)
        hi = {row["t"]: row for row in rep["clips"]["high_kick_pass"]}
        # Raw BVH starts nearly upright; Chest (+17.7 deg) compensates Hips/Spine/Spine2.
        self.assertLess(hi[0.0]["bvh_tilt_deg"], 5.0)
        self.assertGreater(hi[0.0]["bvh_chest_xrot_deg"], 15.0)
        # With upperchest chain accumulation in retarget.py, re-exported high_kick_pass
        # keeps Stage 1 -> 2 bounded and Stage 3 (GLB) within 3 deg of raw BVH.
        for t in (0.0, 1.067, 1.2, 1.45, 1.65, 1.9):
            self.assertLessEqual(abs(hi[t]["stage1_to_2_delta_deg"]), 5.5)
            self.assertLessEqual(abs(hi[t]["glb_tilt_deg"] - hi[t]["bvh_tilt_deg"]), 3.2)

    def test_reexported_low_kick_eliminates_backward_amplification(self):
        rep = run_audit(ROOT)
        lo = {row["t"]: row for row in rep["clips"]["low_kick_pass"]}
        self.assertGreaterEqual(len(lo), 6)
        for t in (0.0, 1.067, 1.2, 1.45, 1.65, 1.9):
            self.assertLessEqual(abs(lo[t]["stage1_to_2_delta_deg"]), 5.5)
            self.assertLessEqual(abs(lo[t]["glb_tilt_deg"] - lo[t]["bvh_tilt_deg"]), 3.2)
        self.assertGreaterEqual(len(rep["clips"]["legacy_kick_run"]), 5)


if __name__ == "__main__":
    unittest.main()
