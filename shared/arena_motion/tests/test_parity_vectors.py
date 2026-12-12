#!/usr/bin/env python3
"""Check the C core against the recorded goldens in contracts/parity_vectors.json (#777).

The native C probe contains fixed input cases. This runner checks its results
against the corresponding recorded goldens; the ctypes suite separately runs
the fixture inputs through the C library. Neither substitutes for pose parity.

    python3 shared/arena_motion/tests/test_parity_vectors.py [path-to-contract-probe]

Without an argument the probe is compiled into a temporary directory with the system C compiler.
"""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
VECTORS = ROOT / "shared/arena_motion/contracts/parity_vectors.json"
PROBE_SOURCE = ROOT / "shared/arena_motion/tests/contract_probe.c"
CORE = ROOT / "shared/arena_motion/arena_motion.c"
EPSILON = 1e-5

_probe_path = None
_probe_output = None
CLI_PROBE = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith("-") else None


def probe_binary():
    """argv[1] if given, otherwise compile the probe once into a temp directory."""
    global _probe_path
    if CLI_PROBE:
        path = Path(CLI_PROBE)
        if not path.is_file():
            raise AssertionError(f"contract probe not found: {path}")
        return path
    if _probe_path is None:
        tmp = tempfile.TemporaryDirectory(prefix="am-contract-")
        out = Path(tmp.name) / "motion-contract"
        subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                        f"-I{ROOT / 'shared/arena_motion'}", str(PROBE_SOURCE), str(CORE),
                        "-lm", "-o", str(out)], check=True)
        _probe_path = (out, tmp)   # keep the temp dir alive with the binary
        return out
    return _probe_path[0]


def probe():
    global _probe_output
    if _probe_output is None:
        result = subprocess.run([str(probe_binary())], capture_output=True, text=True, check=True)
        _probe_output = json.loads(result.stdout)
    return _probe_output


class ParityVectors(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.vectors = json.loads(VECTORS.read_text())
        cls.probe = probe()

    def test_versions_match_the_recorded_contract(self):
        self.assertEqual(self.probe["api_version"], self.vectors["versions"]["c_api_version"])
        self.assertEqual(self.probe["feature_schema_version"],
                         self.vectors["versions"]["c_feature_schema_version"])
        self.assertEqual(self.probe["dimensions"], self.vectors["feature_layout"]["dimensions"])
        self.assertEqual(len(self.vectors["feature_layout"]["names"]), self.probe["dimensions"])
        self.assertAlmostEqual(self.probe["no_contact"],
                               self.vectors["feature_layout"]["no_contact_sentinel_s"], places=6)

    def test_query_cases_reproduce_the_recorded_goldens(self):
        # The probe answers query_cases 0, 1 and 2 with features, clamped_features and
        # zero_ttc_features in that order.
        for key, index in (("features", 0), ("clamped_features", 1), ("zero_ttc_features", 2)):
            case = self.vectors["query_cases"][index]
            expected = case["expected"]
            self.assertEqual(len(self.probe[key]), len(expected), key)
            worst = max(abs(got - want) for got, want in zip(self.probe[key], expected))
            self.assertLess(worst, EPSILON,
                            f"{key} ({case['id']}) differs from the recorded golden by {worst:.3g}")

    def test_search_case_reproduces_the_recorded_match_and_miss(self):
        case = self.vectors["search_case"]
        self.assertEqual(self.probe["match"], case["expected_match_index"])
        self.assertEqual(self.probe["miss"], case["c_miss_sentinel"])
        self.assertEqual(self.probe["selected_clip"], case["expected_clip_id"])
        self.assertAlmostEqual(self.probe["selected_entry"], case["expected_entry_time_s"], delta=EPSILON)
        self.assertAlmostEqual(self.probe["selected_clip_time"], case["expected_clip_time_s"], delta=EPSILON)

    def test_documented_negative_ttc_divergence_still_holds(self):
        # C rejects a negative time-to-contact instead of clamping it; the vectors record that
        # difference from the TypeScript port so neither side "fixes" it silently.
        divergence = self.vectors["negative_ttc_divergence"]
        self.assertEqual(divergence["c_returns_ok"], self.probe["neg_ttc_ok"])
        self.assertEqual(divergence["c_returns_ok"], 0)


if __name__ == "__main__":
    # unittest would read a probe path as a test-name filter; only argv[0] belongs to it.
    unittest.main(argv=[sys.argv[0]], verbosity=2)
