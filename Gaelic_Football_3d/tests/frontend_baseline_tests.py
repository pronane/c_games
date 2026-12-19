#!/usr/bin/env python3
"""Tests for the Gaelic frontend baseline extractor and the workflow that drives it."""

import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "docs/architecture/baselines"))
from gaelic_frontend import extract  # noqa: E402

WORKFLOW = ROOT / ".github/workflows/gaelic-frontend-baseline.yml"
FRAMES = 200


def synthetic_log(frames=FRAMES, transitions=((1, 0), (2, 0), (2, 1)), drop=0):
    """A BENCH_EVIDENCE log of `frames` samples that enters each half/full-time state in order.

    The bench skips the intro, so the first recorded state is already in the first half.
    """
    state, samples, match = [], [], []
    half, full = transitions[0]
    # Spread the remaining transitions evenly through the match, as a 61-minute clock does.
    steps = len(transitions) - 1
    switch_at = {int(frames * (i + 1) / (steps + 1)): t for i, t in enumerate(transitions[1:])}
    for frame in range(1, frames + 61):
        if frame - 1 in switch_at:
            half, full = switch_at[frame - 1]
        state.append(f"{frame},{half},{full},12.5,0,1,0,0,0,-1,-1,70.6,42.0,0.28")
        if frame > 60:
            samples.append(f"{frame},0.400,0.100,0.900,0.050,1.500")
            match.append(f"{frame},0.037")
    if drop:
        state = state[:-drop]
    return "\n".join(f"BENCH_STATE {row}" for row in state) + "\n" + \
        "\n".join(f"BENCH_SAMPLE {row}" for row in samples) + "\n" + \
        "\n".join(f"BENCH_MATCH {row}" for row in match) + "\n"


class ExtractorTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.out = Path(self._tmp.name)

    def test_full_match_transitions_are_accepted(self):
        summary = extract(synthetic_log(), self.out, FRAMES, True)
        self.assertEqual([entry[1:] for entry in summary["transitions"]],
                         [(1, 0), (2, 0), (2, 1)])
        self.assertEqual(summary["samples"], FRAMES)

    def test_default_run_is_marked_as_drawn(self):
        self.assertTrue(extract(synthetic_log(), self.out, FRAMES, False)["draw"])

    def test_no_draw_run_says_so(self):
        # The clock case no longer draws; its timings must not be readable as a render baseline.
        summary = extract(synthetic_log(), self.out, FRAMES, True, draw=False)
        self.assertFalse(summary["draw"])

    def test_matcher_cost_is_separated_from_frame_time(self):
        # A motion regression has to be readable without a rendering change (#778 S4).
        summary = extract(synthetic_log(), self.out, FRAMES, True)
        self.assertIn("match", summary["ms"])
        self.assertAlmostEqual(summary["ms"]["match"]["median"], 0.037)
        self.assertTrue((self.out / "match.csv").exists())

    def test_partial_matcher_column_is_rejected(self):
        log = synthetic_log()
        drop = "BENCH_MATCH {},0.037\n".format(FRAMES + 60)
        self.assertTrue(log.rstrip("\n").endswith(drop.rstrip("\n")))
        with self.assertRaises(ValueError):
            extract(log.replace(drop, ""), self.out, FRAMES, True)

    def test_log_without_matcher_column_still_extracts(self):
        # Older captures predate BENCH_MATCH; they must stay readable.
        log = "\n".join(line for line in synthetic_log().splitlines()
                        if not line.startswith("BENCH_MATCH ")) + "\n"
        self.assertNotIn("match", extract(log, self.out, FRAMES, True)["ms"])

    def test_truncated_log_is_rejected(self):
        with self.assertRaises(ValueError):
            extract(synthetic_log(drop=5), self.out, FRAMES, True)

    def test_out_of_order_transitions_are_rejected(self):
        with self.assertRaises(ValueError):
            extract(synthetic_log(transitions=((1, 0), (2, 1))), self.out, FRAMES, True)


class WorkflowTests(unittest.TestCase):
    """The workflow and the extractor have to agree about which case draws."""

    def setUp(self):
        self.text = WORKFLOW.read_text(encoding="utf-8")

    def test_clock_case_does_not_draw(self):
        clock = self.text.split("if [[ $case == clock ]]", 1)[1].split("else", 1)[0]
        self.assertIn("--bench-nodraw", clock)
        self.assertIn("--no-draw", clock)

    def test_render_case_keeps_the_full_draw(self):
        render = self.text.split("else", 1)[1].split("fi", 1)[0]
        self.assertNotIn("--bench-nodraw", render)
        self.assertIn("frames=600", render)

    def test_each_case_has_its_own_timeout(self):
        self.assertIn('timeout "$limit"', self.text)
        self.assertIn("limit=600", self.text)
        self.assertIn("limit=900", self.text)


if __name__ == "__main__":
    unittest.main(verbosity=2)
