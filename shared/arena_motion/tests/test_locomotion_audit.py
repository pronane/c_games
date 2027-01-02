#!/usr/bin/env python3
"""Regression tests for the #1045 locomotion coverage audit.

Asserts (tolerances are deliberate — FK sampling is deterministic for a given
GLB, so these mainly guard against silent asset/runtime-model drift):
- authored speeds of the shipped gaits stay in their measured bands;
- post-fix runtime slip has no backward skating at low speed in any game;
- Hurling (measured on the squad that plays, not the spare hurler_home model)
  covers the ground up to 6 m/s; the gap left at a full sprint stays visible;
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
        self.assertGreater(self.clip("hurling", "run")["authored_speed_mps"], 5.5)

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
        for v in (1.0, 2.0, 3.0, 4.0, 5.0, 6.0):
            self.assertLessEqual(abs(self.slip("hurling", v)), 0.35, f"hurling v{v}")
            if v > 1.0:
                self.assertLessEqual(abs(self.slip("hurling", v, True)), 0.35, f"hurling v{v} on the ball")
        self.assertLess(self.slip("hurling", 9.0), 2.0)
        self.assertGreater(self.slip("hurling", 9.0), 1.0)   # honest gap: the captured run is 5.7 m/s

    def test_gaelic_sprint_slip_is_asset_bound(self):
        # No shipped Gaelic clip authors above ~2.9 m/s; sprint slip remains.
        # This asserts the honest gap stays visible instead of being tuned away:
        # if a future faster clip lands, update locoCycleDist + this band together.
        self.assertGreater(self.slip("gaelic", 9.0), 3.0)

    def test_gaelic_referee_replay_uses_shared_cadence(self):
        source = (Path(__file__).resolve().parents[3] /
                  "Gaelic_Football_3d" / "src" / "main.c").read_text(encoding="utf-8")
        referee = source[source.index("rs->speed > 0.6f"):
                         source.index("t = fmodf(rs->runPhase, clipLen(clip));",
                                      source.index("rs->speed > 0.6f"))]
        self.assertIn("locomotionRate(rs, clip)", referee)
        self.assertNotIn("1.02f", referee)
        self.assertNotIn("1.58f", referee)

    def test_gaelic_authored_backpedal_is_explicit(self):
        source = (Path(__file__).resolve().parents[3] /
                  "Gaelic_Football_3d" / "src" / "main.c").read_text(encoding="utf-8")
        self.assertIn('CLIP_NAMES[k] = "mz_backpedal"', source)
        self.assertIn("C_MZ_BACKPEDAL", source)
        self.assertIn("s->localVz < -1.0f", source)

    def test_hurling_does_not_fabricate_backpedal(self):
        source = (Path(__file__).resolve().parents[3] /
                  "Hurling_3d" / "src" / "main.c").read_text(encoding="utf-8")
        self.assertNotIn("mz_backpedal", source)


if __name__ == "__main__":
    unittest.main(verbosity=2)
