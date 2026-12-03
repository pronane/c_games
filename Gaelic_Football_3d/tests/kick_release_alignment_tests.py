#!/usr/bin/env python3
"""Tests for the Meshy kick release-alignment audit (#646)."""

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Gaelic_Football_3d/tools"))
from kick_release_audit import GROUND_TOLERANCE_M, run_audit  # noqa: E402

TOL = GROUND_TOLERANCE_M


class KickReleaseAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rep = run_audit(ROOT)
        cls.rows = {r["action"]: r for r in cls.rep["actions"]}

    def test_every_kick_take_keeps_the_support_foot_planted(self):
        for action, r in self.rows.items():
            with self.subTest(action=action):
                self.assertLessEqual(r["support_foot_m_at_release"], 0.20)

    def test_takes_that_strike_at_the_canonical_release(self):
        # These windows put the kicking foot near the ball when the simulation
        # releases it, and must keep doing so.
        for action in ("GAME_ACT_FREE_KICK", "GAME_ACT_KICKOUT"):
            r = self.rows[action]
            with self.subTest(action=action):
                self.assertLessEqual(r["kick_foot_m_at_release"], TOL)

    def test_ordinary_kick_deviation_is_bounded_and_visible(self):
        # #646: mz_high_kick_pass has the foot about half a metre up at the
        # 0.360 s release, i.e. the ball leaves during the follow-through. The
        # strike-timed review window (GF_KICK_REVIEW_SHIFT) exists to fix this.
        # Once that lands, this assertion should be flipped to the invariant
        # above, not deleted.
        r = self.rows["GAME_ACT_KICK"]
        self.assertGreater(r["kick_foot_m_at_release"], TOL)
        self.assertLess(r["kick_foot_m_at_release"], 0.80)


if __name__ == "__main__":
    unittest.main()
