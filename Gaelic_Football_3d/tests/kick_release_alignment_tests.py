#!/usr/bin/env python3
"""Tests for the Meshy kick release-alignment audit (#646)."""

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Gaelic_Football_3d/tools"))
from kick_release_audit import (  # noqa: E402
    BRIEF,
    DEFAULT_KICK,
    GROUND_TOLERANCE_M,
    run_audit,
    run_brief,
    strike_window,
)

TOL = GROUND_TOLERANCE_M


class KickReleaseAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rep = run_audit(ROOT)
        cls.rows = {r["action"]: r for r in cls.rep["actions"]}
        cls.shipped = run_brief(ROOT)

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

    # #646 weight shift: the kick has to be played through the ball. The image
    # references show the whole body travelling over the plant foot and the hips
    # rotating through the strike, so a take with parked hips and only the leg
    # swinging is rejected however upright (or however well leaned) the torso is.
    def test_running_kick_travels_and_rotates_through_the_strike(self):
        m = self.shipped["metrics"]
        self.assertEqual(self.shipped["clip"], DEFAULT_KICK["clip"])
        self.assertGreaterEqual(m["pelvis_travel_m"], BRIEF["pelvis_travel_m"])
        self.assertGreaterEqual(m["yaw_sweep_deg"], BRIEF["yaw_sweep_deg"])
        self.assertLessEqual(m["support_foot_min_m"], BRIEF["support_foot_m"])
        self.assertTrue(self.shipped["checks"]["body_travels_over_the_plant_foot"])
        self.assertTrue(self.shipped["checks"]["hips_rotate_through_the_strike"])

    def test_standing_high_kick_has_rotating_but_parked_hips(self):
        # Why mz_high_kick_pass is review-only: the hips rotate, but the body
        # never travels over the plant foot, so it reads as kicking out at the
        # ball rather than through it.
        r = self.rows["GAME_ACT_KICK"]
        self.assertLess(r["pelvis_travel_m"], BRIEF["pelvis_travel_m"])
        self.assertGreaterEqual(r["yaw_sweep_deg"], BRIEF["yaw_sweep_deg"])

    def test_shipped_running_kick_releases_as_the_foot_rises(self):
        # #646 contact gap in the shipped default: at the 0.360 s canonical
        # release the kicking foot is already ~0.88 m up, i.e. the ball leaves
        # mid follow-through rather than off the boot. The strike itself happens
        # ~65 ms earlier in this window. When a strike-aligned window lands, flip
        # this to the on-ground invariant above rather than deleting it.
        r = self.shipped["metrics"]
        self.assertGreater(r["kick_foot_m_at_release"], TOL)
        self.assertLess(r["kick_foot_m_at_release"], 1.10)
        self.assertFalse(self.shipped["checks"]["kick_foot_on_ground_at_release"])

    def test_strike_aligned_window_puts_the_strike_on_the_release(self):
        # The GF_KICK_REVIEW_STRIKE window played 0.083 s earlier: the same take,
        # same rate and span, but the boot meets the ball when the simulation
        # releases it. This is the candidate to accept or reject on the capture.
        spec = strike_window()
        rep = run_brief(ROOT, spec["clip"], spec["start"], spec["end"], spec["rate"])
        self.assertTrue(rep["pass"], rep)
        self.assertLessEqual(rep["metrics"]["kick_foot_m_at_release"], TOL)
        self.assertGreaterEqual(rep["metrics"]["pelvis_travel_m"], BRIEF["pelvis_travel_m"])
        self.assertGreaterEqual(rep["metrics"]["yaw_sweep_deg"], BRIEF["yaw_sweep_deg"])


if __name__ == "__main__":
    unittest.main()
