#!/usr/bin/env python3
"""Guard the documented contact-source distinction; do not validate anatomy."""
import json
import sys
import unittest
from pathlib import Path

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parent
sys.path.insert(0, str(REPO / "shared/arena_motion"))
import manifest as M


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


class ContactProvenance(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pack = {m["name"]: m for m in load(REPO / "sprite_forge/game_packs/gaelic.json")["moves"]}
        cls.shared = load(REPO / "shared/arena_motion/manifests/gaelic.manifest.json")
        cls.clips = {c["id"]: c for c in cls.shared["clips"]}
        cls.meshy = load(GAME / "assets/models/meshy_clips.json")["clips"]

    def test_low_kick_pack_fraction_and_independent_meshy_estimate(self):
        move = self.pack["low_kick_pass"]
        clip = self.clips["low_kick_pass"]
        self.assertEqual(clip["clip_id"], "mz_gaelic_low_kick_pass")
        self.assertEqual(move["events"]["ball_contact"], 4)
        self.assertEqual(move["frames"], 8)
        ev, seconds = M._normalize_events(move, move["frames"], clip["duration_s"])
        self.assertEqual(ev, clip["events"])
        self.assertEqual(seconds, clip["seconds_until_contact"])
        self.assertEqual(ev["ball_contact_frac"], 0.5714)
        self.assertEqual(self.meshy["mz_low_kick_pass"]["contact_frac"], 0.689)
        rows = M.to_arena_motion_rows(self.shared)
        row = next(r for r in rows if r["id"] == "low_kick_pass")
        self.assertAlmostEqual(row["contact_time_s"], 1.4095, places=4)

    def test_throw_release_fallback_is_from_pack(self):
        for name in ("hand_pass", "fist_pass"):
            move = self.pack[name]
            self.assertEqual(move["events"]["ball_contact"], -1)
            self.assertEqual(move["events"]["throw_release"], 3)
            ev, _ = M._normalize_events(move, move["frames"], self.clips[name]["duration_s"])
            self.assertEqual(ev["ball_contact_frac"], 0.6)
            self.assertEqual(ev, self.clips[name]["events"])

    def test_audit_snapshot_has_nine_distinct_numeric_pairs(self):
        for name in ("hand_pass", "low_kick_pass", "high_kick_pass", "shoot_point", "shoot_goal",
                     "catch_ground", "catch_aerial", "fist_pass", "fist_shoot"):
            with self.subTest(name=name):
                clip = self.clips[name]
                move = self.pack[name]
                events, _ = M._normalize_events(move, move["frames"], clip["duration_s"])
                self.assertEqual(events, clip["events"])
                self.assertGreaterEqual(events["ball_contact_frac"], 0)
                mesh = self.meshy["mz_" + name]
                self.assertEqual(clip["clip_path"], mesh["source"])
                self.assertGreaterEqual(mesh["contact_frac"], 0)
                self.assertGreater(abs(events["ball_contact_frac"] - mesh["contact_frac"]), .05)


if __name__ == "__main__":
    unittest.main(verbosity=2)
