#!/usr/bin/env python3
"""strike_moves.h is what the recipes in Sprite Forge say, and a broken recipe is refused with a reason."""
import copy
import json
import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import build_strike_moves as build  # noqa: E402


class StrikeMoves(unittest.TestCase):
    def setUp(self):
        self.doc = json.loads((build.RECIPES / "gaelic_strikes.json").read_text(encoding="utf-8"))

    def test_header_is_up_to_date(self):
        r = subprocess.run([sys.executable, str(HERE / "build_strike_moves.py"), "--check"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_recipe_is_good(self):
        self.assertEqual(build.problems("x", self.doc), [])

    def test_broken_recipes_are_refused(self):
        for change, says in ((lambda k: k.reverse(), "time order"), (lambda k: k[0].pop(), "four numbers"),
                             (lambda k: k.__delitem__(slice(1, None)), "two keys"), (lambda k: k[1].__setitem__(2, float("nan")), "four numbers")):
            doc = copy.deepcopy(self.doc)
            change(doc["tracks"]["free_foot"]["keys"])
            self.assertTrue(any(says in p for p in build.problems("x", doc)), says)


if __name__ == "__main__":
    unittest.main()
