"""The Gaelic ball A/B harness has to be able to fail (#781 S2).

A comparison nobody checks is a screenshot with a caption. These tests run the
real trace harness against the real candidate files and assert the properties the
issue is asking the owner to judge, so that a candidate which stops being a
candidate - drag that does nothing, bounce that never bounces, a "shipped"
column that has quietly drifted - fails here rather than in a review.

S2 was decided on 2026-11-29: the shipped ball is Cd 0.20 with a bounce. The
vacuum ball it replaced is still a column, because it is the "before" half of the
capture, so the separability checks below still pair like with like.

    python3 docs/architecture/baselines/test_ball_ab.py
"""

import math
import os
import subprocess
import sys
import tempfile
import unittest

def find_root(start):
    probe = start
    while probe != os.path.dirname(probe):
        # .git is a directory in a normal checkout and a file in a linked
        # worktree — accept both so worktree runs resolve their own root.
        if os.path.exists(os.path.join(probe, ".git")):
            return probe
        probe = os.path.dirname(probe)
    raise RuntimeError("not inside a git checkout")


ROOT = find_root(os.path.dirname(os.path.abspath(__file__)))
PARAMS = os.path.join(ROOT, "shared", "sports_core", "params")
TRACE_SRC = os.path.join(ROOT, "docs", "architecture", "baselines", "gaelic_trace.c")

SHIPPED = os.path.join(PARAMS, "ball_gaelic.txt")
DRAG_25 = os.path.join(PARAMS, "ball_gaelic_drag.txt")
DRAG_20 = os.path.join(PARAMS, "ball_gaelic_drag_cd020.txt")
BOUNCE = os.path.join(PARAMS, "ball_gaelic_bounce.txt")
DRAG_BOUNCE = os.path.join(PARAMS, "ball_gaelic_drag_bounce.txt")
VACUUM = os.path.join(PARAMS, "ball_gaelic_vacuum.txt")

CANDIDATES = {
    "shipped": SHIPPED,
    "vacuum": VACUUM,
    "drag_cd025": DRAG_25,
    "drag_cd020": DRAG_20,
    "bounce": BOUNCE,
    "drag_bounce": DRAG_BOUNCE,
}


def build_trace(out_dir):
    binary = os.path.join(out_dir, "trace")
    sources = [
        TRACE_SRC,
        os.path.join(ROOT, "Gaelic_Football_3d", "src", "game.c"),
        os.path.join(ROOT, "Gaelic_Football_3d", "src", "ai_adapter.c"),
        os.path.join(ROOT, "shared", "gaa", "gaa_common.c"),
        os.path.join(ROOT, "shared", "gaa", "gaa_kernel.c"),
        os.path.join(ROOT, "shared", "gaa", "gaa_match_settings.c"),
        os.path.join(ROOT, "shared", "sports_core", "goal_defence.c"),
        os.path.join(ROOT, "shared", "sports_core", "gaelic_keeper.c"),
        os.path.join(ROOT, "shared", "sports_core", "sports_sim_adapter.c"),
        os.path.join(ROOT, "shared", "sports_core", "ball_physics.c"),
        os.path.join(ROOT, "shared", "sports_core", "contest_impulse.c"),
        os.path.join(ROOT, "shared", "sports_core", "ai_intent.c"),
        os.path.join(ROOT, "shared", "sports_core", "ai_intent_ml.c"),
    ]
    command = [os.environ.get("CC", "cc"), "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
               "-I" + os.path.join(ROOT, "Gaelic_Football_3d", "src"),
               "-I" + os.path.join(ROOT, "shared", "gaa"),
               "-I" + os.path.join(ROOT, "shared", "sports_core")]
    subprocess.run(command + sources + ["-lm", "-o", binary], check=True)
    return binary


def run_trace(binary, scenario="strike", params=None):
    command = [binary, scenario]
    if params:
        command += ["--ball-params", params]
    result = subprocess.run(command, check=True, capture_output=True, text=True)
    return result.stdout


def parse(stderr_output):
    """Return (params row, ticks) from a trace."""
    params = None
    ticks = []
    for line in stderr_output.splitlines():
        if line.startswith("ball-params,"):
            params = dict(part.split("=", 1) for part in line.split(",")[1:])
        elif line.startswith("tick,"):
            fields = line.split(",")
            ticks.append({
                "t": int(fields[1]),
                "in_flight": int(fields[20]),
                "x": float.fromhex(fields[14]),
                "z": float.fromhex(fields[15]),
                "h": float.fromhex(fields[16]),
                "vy": float.fromhex(fields[19]),
            })
    return params, ticks


def first_touch(ticks):
    """Distance at which the ball first comes back to the ground."""
    start = ticks[0]
    for previous, current in zip(ticks, ticks[1:]):
        if previous["in_flight"] and current["vy"] > 0.0 and previous["vy"] < 0.0:
            if current["h"] < 0.75:
                return math.hypot(previous["x"] - start["x"], previous["z"] - start["z"])
        if previous["in_flight"] and not current["in_flight"]:
            return math.hypot(previous["x"] - start["x"], previous["z"] - start["z"])
    return None


def bounces(ticks):
    count = 0
    for previous, current in zip(ticks, ticks[1:]):
        if previous["in_flight"] and current["in_flight"] and previous["vy"] < 0.0 <= current["vy"] \
                and current["h"] < 0.75:
            count += 1
    return count


def travelled(ticks):
    return sum(math.hypot(b["x"] - a["x"], b["z"] - a["z"]) for a, b in zip(ticks, ticks[1:]))


class BallABTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.binary = build_trace(cls.tmp.name)
        cls.traces = {name: parse(run_trace(cls.binary, "strike", path))
                      for name, path in CANDIDATES.items()}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_candidates_are_read_by_the_real_parser(self):
        for name, (params, _ticks) in self.traces.items():
            self.assertIsNotNone(params, name + " produced no ball-params row")
            self.assertIn("drag_quadratic", params, name)

    def test_shipped_file_is_the_shipped_behaviour(self):
        # The whole point of a candidate file is that it changes nothing until it
        # is chosen. ball_gaelic.txt must therefore reproduce the default trace
        # exactly, ball-params provenance row aside.
        default = run_trace(self.binary, "strike")
        explicit = run_trace(self.binary, "strike", SHIPPED)
        strip = lambda text: "\n".join(line for line in text.splitlines()
                                       if not line.startswith("ball-params,"))
        self.assertEqual(strip(default), strip(explicit))

    def test_drag_shortens_the_kick(self):
        # Measured against the vacuum ball, which is the no-drag baseline now that
        # the shipped ball is a dragged one.
        vacuum = first_touch(self.traces["vacuum"][1])
        drag_25 = first_touch(self.traces["drag_cd025"][1])
        drag_20 = first_touch(self.traces["drag_cd020"][1])
        self.assertLess(drag_25, vacuum * 0.80)
        self.assertLess(drag_20, vacuum * 0.85)
        # Less drag means a longer kick: the two coefficients must stay ordered,
        # or the "knob" is not a knob.
        self.assertLess(drag_25, drag_20)

    def test_bounce_bounces_and_runs_on(self):
        _params, ticks = self.traces["bounce"]
        self.assertGreaterEqual(bounces(ticks), 2)
        touch = first_touch(ticks)
        self.assertGreater(travelled(ticks), touch + 5.0)

    def test_bounce_does_not_change_where_the_kick_lands(self):
        # Bounce is a ground-contact knob. If it moves the point of first contact
        # it is doing something else, and the two decisions are not separable.
        # Compared without drag on either side (vacuum against bounce-only), which
        # is the only pair where "the same flight, different ground" is true.
        vacuum = first_touch(self.traces["vacuum"][1])
        bounce = first_touch(self.traces["bounce"][1])
        self.assertAlmostEqual(vacuum, bounce, delta=0.5)

    def test_every_candidate_is_deterministic(self):
        for name, path in CANDIDATES.items():
            first = run_trace(self.binary, "strike", path)
            second = run_trace(self.binary, "strike", path)
            self.assertEqual(first, second, name + " is not deterministic")

    def test_the_shipped_ball_is_the_chosen_candidate(self):
        # S2's decision: Cd 0.20 plus the calibrated bounce. The shipped file is the
        # one the engine loads unless asked otherwise, so this is the assertion that
        # says which ball the game actually plays with - and the one that fails if
        # the .txt and the C default ever drift apart (the C side pins the same
        # numbers in ball_physics_tests --params).
        params, _ticks = self.traces["shipped"]
        self.assertAlmostEqual(float.fromhex(params["drag_quadratic"]), 0.0105832, places=7)
        # Grass set again on 2026-12-29, from FIFA's rating of natural pitches.
        self.assertAlmostEqual(float.fromhex(params["restitution_grass"]), 0.62, places=6)
        self.assertAlmostEqual(float.fromhex(params["min_bounce_speed"]), 0.6, places=7)
        # The air half of the shipped ball is the Cd 0.20 column and nothing else.
        self.assertAlmostEqual(first_touch(self.traces["shipped"][1]),
                               first_touch(self.traces["drag_cd020"][1]), delta=0.5)


if __name__ == "__main__":
    unittest.main(verbosity=2)
