#!/usr/bin/env python3
"""Tests for the generated presentation root path (src/gaelic_action_path.h, #692)."""

import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "Gaelic_Football_3d"
HEADER = GAME / "src/gaelic_action_path.h"
CLIPS = GAME / "src/meshy_clips.h"

SAMPLES = 9
ROW = re.compile(
    r'\{\s*"([a-z0-9_]+)",\s*(\d+),\s*([0-9.]+)f,\s*([0-9.]+)f,\s*\{(.*?)\}\s*\},',
    re.S,
)
PAIR = re.compile(r"\{\s*(-?[0-9.]+)f,\s*(-?[0-9.]+)f\s*\}")


def load_paths():
    text = HEADER.read_text(encoding="utf-8")
    body = text.split("GAELIC_ACTION_PATHS[] = {", 1)[1].split("\n};", 1)[0]
    rows = {}
    for name, count, u_start, u_contact, pairs in ROW.findall(body):
        offs = [(float(x), float(z)) for x, z in PAIR.findall(pairs)]
        rows[name] = {
            "sample_count": int(count),
            "u_start": float(u_start),
            "u_contact": float(u_contact),
            "offs": offs,
        }
    return rows


def lerp_at(offs, u):
    """Linear sample of the table at progress u, matching actionPathSample()."""
    if u <= 0.0:
        return offs[0]
    if u >= 1.0:
        return offs[-1]
    i = int(round(u * (len(offs) - 1)))
    return offs[i]


def interp(offs, u):
    pos = u * (len(offs) - 1)
    i = min(int(pos), len(offs) - 2)
    t = pos - i
    (x0, z0), (x1, z1) = offs[i], offs[i + 1]
    return (x0 + (x1 - x0) * t, z0 + (z1 - z0) * t)


class ActionPathTable(unittest.TestCase):
    def setUp(self):
        self.paths = load_paths()
        self.clips = CLIPS.read_text(encoding="utf-8")

    def test_header_is_generated_for_every_mapped_clip(self):
        self.assertEqual(len(self.paths), 9)
        for name in self.paths:
            self.assertIn(f'"{name}"', self.clips, f"{name} is not a clip in meshy_clips.h")

    def test_kick_action_uses_the_shipped_take(self):
        # The shipped kick is mz_low_kick_pass (keep-the-meshy-kick decision); its path must exist.
        self.assertIn("mz_low_kick_pass", self.paths)

    def test_samples_and_contact_window(self):
        for name, row in self.paths.items():
            self.assertEqual(row["sample_count"], SAMPLES, name)
            self.assertEqual(len(row["offs"]), SAMPLES, name)
            self.assertEqual(row["u_start"], 0.0, name)
            self.assertGreaterEqual(row["u_contact"], 0.0, name)
            self.assertLessEqual(row["u_contact"], 1.0, name)

    def test_path_passes_through_the_contact_frame(self):
        # Offsets are relative to the root at contact, so the table must interpolate to ~0 there.
        for name, row in self.paths.items():
            x, z = interp(row["offs"], row["u_contact"])
            self.assertLess(abs(x), 0.02, f"{name} x at contact {x:+.3f}")
            self.assertLess(abs(z), 0.02, f"{name} z at contact {z:+.3f}")

    def test_kick_starts_behind_contact(self):
        low = self.paths["mz_low_kick_pass"]
        self.assertAlmostEqual(low["offs"][0][1], -0.238, delta=0.01)
        kickout = self.paths["mz_kickout_long"]
        self.assertAlmostEqual(kickout["offs"][0][1], -1.815, delta=0.01)

    def test_kickout_has_the_longest_run_up(self):
        travel = {
            name: max(abs(x) + abs(z) for x, z in row["offs"])
            for name, row in self.paths.items()
        }
        self.assertEqual(max(travel, key=travel.get), "mz_kickout_long")
        # The catch meets the ball where the player stands: it must not slide him anywhere.
        self.assertLess(travel["mz_catch_aerial"], 0.05)

    def test_fade_bounds_stay_inside_the_sample_grid(self):
        # main.c eases over the first and last 15% of the window; the table must cover both ends.
        offs = self.paths["mz_low_kick_pass"]["offs"]
        self.assertNotEqual(offs[0], offs[-1])
        self.assertNotEqual(lerp_at(offs, 0.0), lerp_at(offs, 0.15))


if __name__ == "__main__":
    unittest.main(verbosity=2)
