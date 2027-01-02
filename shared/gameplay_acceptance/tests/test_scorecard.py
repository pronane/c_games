from __future__ import annotations

from copy import deepcopy
import unittest

from shared.gameplay_acceptance.scorecard import summarize


COMMIT = "5e7b212a437e1cfecda91e5a2889b8a044e989c5"


def make_input() -> dict:
    return {
        "schema": "arena-sport-match-stats-v1",
        "sport": "hurling",
        "source_commit": COMMIT,
        "ruleset": "GAA_2026",
        "configuration": {"seconds_per_match": 600, "mode": "ai-vs-ai"},
        "tool": {"name": "match_stats", "version": "0.1.0"},
        "matches": [
            {"seed": 11, "seconds": 600, "values": {"scores": 10, "puckouts": {"long": 4}}},
            {"seed": 42, "seconds": 600, "values": {"scores": 14, "puckouts": {"long": 8}}},
            {"seed": 123, "seconds": 600, "values": {"scores": 12, "puckouts": {"long": 6}}},
        ],
        "unmeasured_metrics": ["role_occupancy", "support_runs"],
    }


class SportScorecardTests(unittest.TestCase):
    def test_summarizes_seed_distribution_and_preserves_match_rows(self) -> None:
        report = summarize(make_input(), "hurling", COMMIT)
        self.assertEqual(report["schema"], "arena-sport-scorecard-report-v1")
        self.assertEqual(report["status"], "exploratory")
        self.assertEqual(report["benchmark_status"], "not_calibrated")
        self.assertTrue(report["diagnostic_only"])
        self.assertEqual(report["working_tree_status"], "not_verified_by_match_runner")
        self.assertEqual(report["sample_size"], 3)
        self.assertEqual(report["seed_list"], [11, 42, 123])
        self.assertEqual(report["metrics"]["scores"]["mean"], 12.0)
        self.assertEqual(report["metrics"]["puckouts.long"]["percentiles"]["p50"], 6.0)
        self.assertIsNotNone(report["metrics"]["scores"]["mean_95pct_normal_approximation"])
        self.assertEqual(report["per_match"][1]["values"]["puckouts"]["long"], 8)
        self.assertEqual(report["unmeasured_metrics"], ["role_occupancy", "support_runs"])
        self.assertIn("puckout_retention", report["broadcast_context"]["questions"][1]["missing_or_unmeasurable_metric_paths"])
        self.assertIn("not a broadcast-feed audit", report["broadcast_context"]["basis"])

    def test_rejects_mismatched_provenance_duplicate_seeds_and_missing_metrics_list(self) -> None:
        mutations = []
        wrong_commit = make_input()
        wrong_commit["source_commit"] = "a" * 40
        mutations.append(wrong_commit)
        duplicate_seed = make_input()
        duplicate_seed["matches"][1]["seed"] = 11
        mutations.append(duplicate_seed)
        no_missing_declaration = make_input()
        del no_missing_declaration["unmeasured_metrics"]
        mutations.append(no_missing_declaration)
        for document in mutations:
            with self.subTest(document=document):
                with self.assertRaises(ValueError):
                    summarize(document, "hurling", COMMIT)

    def test_one_match_has_no_confidence_interval(self) -> None:
        document = make_input()
        document["matches"] = document["matches"][:1]
        report = summarize(document, "hurling", COMMIT)
        self.assertEqual(report["metrics"]["scores"]["status"], "insufficient_matches")
        self.assertIsNone(report["metrics"]["scores"]["mean_95pct_normal_approximation"])

    def test_null_rate_denominators_are_reported_as_missing(self) -> None:
        document = make_input()
        document["matches"][0]["values"]["conversion"] = None
        document["matches"][1]["values"]["conversion"] = 0.5
        document["matches"][2]["values"]["conversion"] = 0.75
        document["matches"][0]["values"]["all_missing"] = None
        document["matches"][1]["values"]["all_missing"] = None
        document["matches"][2]["values"]["all_missing"] = None
        report = summarize(document, "hurling", COMMIT)
        self.assertEqual(report["metrics"]["conversion"]["n"], 2)
        self.assertEqual(report["metrics"]["conversion"]["missing_matches"], 1)
        self.assertEqual(report["metrics"]["all_missing"]["status"], "unmeasurable")
        self.assertEqual(report["metrics"]["all_missing"]["missing_matches"], 3)


if __name__ == "__main__":
    unittest.main()
