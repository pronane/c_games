#!/usr/bin/env python3
"""Tests for the three-stage Gaelic kick lean audit (#646)."""

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Gaelic_Football_3d/tools"))
from kick_lean_audit import run_audit  # noqa: E402


class KickLeanAuditTests(unittest.TestCase):
    def test_stage_amplification_localized_to_bvh_to_json(self):
        rep = run_audit(ROOT)
        hi = {row["t"]: row for row in rep["clips"]["high_kick_pass"]}
        # Raw BVH starts nearly upright; Chest (+17.7 deg) compensates Hips/Spine/Spine2.
        self.assertLess(hi[0.0]["bvh_tilt_deg"], 5.0)
        self.assertGreater(hi[0.0]["bvh_chest_xrot_deg"], 15.0)
        # Stage 1 -> 2 introduces most of the backward amplification; Stage 2 -> 3 is minor.
        self.assertGreater(hi[1.45]["stage1_to_2_delta_deg"], 8.0)
        self.assertLess(abs(hi[1.45]["stage2_to_3_delta_deg"]), 3.0)
        self.assertGreater(hi[1.65]["stage1_to_2_delta_deg"], 10.0)
        self.assertLess(abs(hi[1.65]["stage2_to_3_delta_deg"]), 3.0)

    def test_low_kick_and_legacy_present(self):
        rep = run_audit(ROOT)
        self.assertGreaterEqual(len(rep["clips"]["low_kick_pass"]), 6)
        self.assertGreaterEqual(len(rep["clips"]["legacy_kick_run"]), 5)


if __name__ == "__main__":
    unittest.main()
