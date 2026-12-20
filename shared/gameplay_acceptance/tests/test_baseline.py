"""Contract tests for like-for-like, fail-closed report comparison."""
from __future__ import annotations

from copy import deepcopy
import unittest

from shared.gameplay_acceptance.baseline import compare_reports


COMMIT = "5e7b212a437e1cfecda91e5a2889b8a044e989c5"


def make_report() -> dict:
    return {
        "schema": "arena-tactical-acceptance-report-v1",
        "scope": "deterministic_tactical_telemetry_only",
        "sport": "gaelic",
        "scenario": "open-play",
        "seed": 11,
        "ruleset": "GAA_2025_26",
        "diagnostic_only": False,
        "source": {"commit": COMMIT, "telemetry_sha256": "a" * 64},
        "configuration": {
            "scenario_preset": "open-play",
            "sample_every_ticks": 15,
            "platform": {"os": "linux", "arch": "x86_64"},
            "provenance": {
                "source_commit": COMMIT,
                "worktree_dirty": False,
                "worktree_verified_clean": True,
                "diagnostic_only": False,
            },
        },
        "thresholds": {
            "version": "test-calibrated",
            "sha256": "b" * 64,
            "calibration_review": {"approved": True, "status": "approved"},
        },
        "metrics": {
            "movement_ownership": {
                "status": "pass", "gate": True, "failure_count": 0,
                "values": {"missing": 0, "nested": {"ticks": 100}},
            },
            "support": {
                "status": "pass", "gate": False, "failure_count": 0,
                "values": {"episodes": 4},
            },
        },
    }


class BaselineComparisonTests(unittest.TestCase):
    def test_clean_like_for_like_comparison_allows_trace_hash_change_and_reports_deltas(self) -> None:
        baseline = make_report()
        current = deepcopy(baseline)
        current["source"]["telemetry_sha256"] = "c" * 64
        current["artifacts"] = {"tool_hashes": {"exporter": "new"}}
        current["metrics"]["movement_ownership"]["values"]["nested"]["ticks"] = 90
        result = compare_reports(current, baseline)
        self.assertEqual(result["status"], "pass")
        self.assertTrue(result["trace_hash_changed"])
        self.assertTrue(result["artifact_or_tool_hashes_changed"])
        self.assertEqual(result["families"]["movement_ownership"]["metric_deltas_current_minus_baseline"]["nested.ticks"], -10)

    def test_dirty_or_missing_provenance_cannot_pass_on_either_side(self) -> None:
        for side in ("current", "baseline"):
            for mutation in ("dirty", "missing", "unverified", "diagnostic"):
                with self.subTest(side=side, mutation=mutation):
                    baseline = make_report()
                    current = make_report()
                    target = current if side == "current" else baseline
                    provenance = target["configuration"]["provenance"]
                    if mutation == "dirty":
                        provenance["worktree_dirty"] = True
                        provenance["worktree_verified_clean"] = False
                    elif mutation == "missing":
                        del target["configuration"]["provenance"]
                    elif mutation == "unverified":
                        provenance["worktree_verified_clean"] = False
                    else:
                        target["diagnostic_only"] = True
                    self.assertEqual(compare_reports(current, baseline)["status"], "fail")

    def test_configuration_threshold_and_metadata_changes_fail_closed(self) -> None:
        for field in ("configuration", "thresholds", "seed"):
            with self.subTest(field=field):
                baseline = make_report()
                current = deepcopy(baseline)
                if field == "configuration":
                    current["configuration"]["sample_every_ticks"] = 30
                elif field == "thresholds":
                    current["thresholds"]["sha256"] = "d" * 64
                else:
                    current["seed"] = 42
                self.assertEqual(compare_reports(current, baseline)["status"], "fail")

    def test_provisional_thresholds_are_not_a_passing_baseline(self) -> None:
        baseline = make_report()
        current = deepcopy(baseline)
        current["thresholds"]["calibration_review"] = {"approved": False, "status": "pending_human"}
        result = compare_reports(current, baseline)
        self.assertEqual(result["status"], "fail")
        self.assertFalse(result["thresholds_calibrated_and_approved"])

    def test_gated_and_structural_regressions_fail_but_provisional_regression_is_explained(self) -> None:
        baseline = make_report()
        current = deepcopy(baseline)
        current["metrics"]["support"]["status"] = "fail"
        result = compare_reports(current, baseline)
        self.assertEqual(result["status"], "pass")
        self.assertEqual(result["provisional_regressions_not_gating"], ["support"])
        current["metrics"]["movement_ownership"]["status"] = "skipped"
        self.assertEqual(compare_reports(current, baseline)["status"], "fail")
        del current["metrics"]["support"]
        self.assertEqual(compare_reports(current, baseline)["status"], "fail")


if __name__ == "__main__":
    unittest.main()
