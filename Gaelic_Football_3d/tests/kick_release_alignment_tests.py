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
)

TOL = GROUND_TOLERANCE_M


class KickReleaseAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rep = run_audit(ROOT)
        cls.rows = {r["action"]: r for r in cls.rep["actions"]}
        cls.shipped = run_brief(ROOT)

    def test_clip_generator_is_valid_python(self):
        path = ROOT / "Gaelic_Football_3d/tools/add_meshy_clips.py"
        compile(path.read_bytes(), str(path), "exec")

    def test_every_kick_take_keeps_the_support_foot_planted(self):
        for action, r in self.rows.items():
            with self.subTest(action=action):
                self.assertLessEqual(r["support_foot_m_at_release"], 0.20)

    def test_takes_that_strike_at_the_canonical_release(self):
        # These windows put the kicking foot near the ball when the simulation
        # releases it, and must keep doing so.
        for action in ("GAME_ACT_KICK", "GAME_ACT_FREE_KICK", "GAME_ACT_KICKOUT"):
            r = self.rows[action]
            with self.subTest(action=action):
                self.assertLessEqual(r["kick_foot_m_at_release"], TOL)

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

    def test_meshy_kick_has_rotating_but_parked_hips(self):
        # The Meshy takes are retargeted in place: the hips rotate through the strike, but the
        # clip itself has no travel over the plant foot. The game drives the body forward, and
        # the strike has to be anchored on the boot passing ball height (see the window above).
        r = self.rows["GAME_ACT_KICK"]
        self.assertLess(r["pelvis_travel_m"], BRIEF["pelvis_travel_m"])
        self.assertGreaterEqual(r["yaw_sweep_deg"], BRIEF["yaw_sweep_deg"])

    def test_clip_sampling_says_the_running_kick_strikes_early(self):
        # Clip-domain geometry only: sampling the raw kick_run clip at the clip
        # time the shipped window *should* reach at release (start + release*rate)
        # puts the kicking foot 0.88 m up, i.e. this model says the strike happens
        # 0.083 s of clip earlier. The in-engine log disagrees -- the kicked pose
        # reaches the release frame with the boot at ~0.22 m (KICK_REVIEW strike
        # foot_y=...), because the played pose is blended and does not advance
        # clip time the way this sampling assumes. Keep the numbers documented,
        # but do not retime the shipped window on them: the capture showed the
        # shift changing the boot height by 2 mm.
        r = self.shipped["metrics"]
        self.assertGreater(r["kick_foot_m_at_release"], TOL)
        self.assertLess(r["kick_foot_m_at_release"], 1.10)
        self.assertEqual(self.shipped["notes"]["clip_domain_kick_foot_m_at_release"],
                         r["kick_foot_m_at_release"])

if __name__ == "__main__":
    unittest.main()
