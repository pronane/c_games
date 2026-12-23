#!/usr/bin/env python3
"""Regression tests for the #1045 locomotion coverage audit.

Asserts (tolerances are deliberate — FK sampling is deterministic for a given
GLB, so these mainly guard against silent asset/runtime-model drift):
- authored speeds of the shipped gaits stay in their measured bands;
- post-fix runtime slip has no backward skating at low speed in any game;
- Hurling slip stays near zero across the speed range (its sprint clip
  authors fast; cadence is capped at authored ground speed);
- no shipped gait clip authors beyond a 45-degree foot excursion.
"""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from locomotion_audit import run_audit  # noqa: E402


class LocomotionAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rep = run_audit()

    def clip(self, game, role):
        c = self.rep["games"][game]["clips"][role]
        self.assertNotIn("missing", c, f"{game}/{role} missing from GLB")
        return c

    def slip(self, game, speed, carrying=False):
        for c in self.rep["games"][game]["coverage"]:
            if c["speed_mps"] == speed and c["carrying"] == carrying:
                return c["slip_mps"]
        self.fail(f"no coverage row {game} v{speed} carrying={carrying}")

    def test_gaelic_authored_bands(self):
        self.assertAlmostEqual(self.clip("gaelic", "jog")["authored_speed_mps"], 1.92, delta=0.25)
        self.assertAlmostEqual(self.clip("gaelic", "run")["authored_speed_mps"], 2.94, delta=0.35)
        self.assertAlmostEqual(self.clip("gaelic", "run_ball")["authored_speed_mps"], 2.08, delta=0.25)

    def test_hurling_sprint_authors_fast(self):
        self.assertGreater(self.clip("hurling", "run")["authored_speed_mps"], 6.0)

    def test_no_authored_split(self):
        for game in ("gaelic", "hurling", "aussie"):
            for role, m in self.rep["games"][game]["clips"].items():
                if m.get("missing"):
                    continue
                self.assertLessEqual(m["max_excursion_deg"], 45.0, f"{game}/{role} authors a split")

    def test_no_backward_skating_low_speed(self):
        for game in ("gaelic", "hurling"):
            for v in (1.0, 2.0, 3.0):
                self.assertGreaterEqual(self.slip(game, v), -0.05, f"{game} v{v} backward skating")

    def test_hurling_slip_near_zero(self):
        for v in (1.0, 2.0, 3.0, 5.0, 6.0, 7.0, 8.0, 9.0):
            self.assertLessEqual(abs(self.slip("hurling", v)), 0.35, f"hurling v{v}")

    def test_gaelic_sprint_slip_is_asset_bound(self):
        # No shipped Gaelic clip authors above ~2.9 m/s; sprint slip remains.
        # This asserts the honest gap stays visible instead of being tuned away:
        # if a future faster clip lands, update locoCycleDist + this band together.
        self.assertGreater(self.slip("gaelic", 9.0), 3.0)


if __name__ == "__main__":
    unittest.main(verbosity=2)
