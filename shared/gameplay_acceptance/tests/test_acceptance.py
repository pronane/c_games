"""Contract tests for fail-closed tactical telemetry analysis.

The generated traces are synthetic arithmetic/schema fixtures. They are not
reviewed positive/negative gameplay examples and cannot calibrate authenticity.
"""
from __future__ import annotations

from collections.abc import Callable
from contextlib import redirect_stderr, redirect_stdout
from copy import deepcopy
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest

from shared.gameplay_acceptance import cli
from shared.gameplay_acceptance.metrics import _lane_option, analyze_trace, finalize_acceptance
from shared.gameplay_acceptance.telemetry import load_trace, validate_player
from shared.gameplay_acceptance.tests import generate_fixtures


def owner_status_mutation(status: str, kind: str, count_field: str) -> Callable[[list[dict]], None]:
    """Mutate one synthetic owner record and its all-tick audit consistently."""
    def mutate(records: list[dict]) -> None:
        frame = records[3]
        player = frame["players"][0]
        reason = f"synthetic {status}; not gameplay evidence"
        player.update({
            "movement_owners": [], "decision_count": 0,
            "duplicate_decision_observations": 0,
            "movement_observation_status": status,
            "movement_observation_reason": reason,
            "decision_tick": 31, "decision_age_ticks": frame["tick"] - 31,
        })
        audit = records[0]["ownership_audit"]
        audit.update({
            "early_return_owner_samples": 0,
            "pending_observation_samples": 0,
            "invalid_observation_status_samples": 0,
            count_field: 1,
            "violations": [{
                "tick": frame["tick"], "player_id": player["id"], "kind": kind,
                "owners": [], "decision_count": 0,
                "observation_status": status, "observation_reason": reason,
            }],
            "violation_examples_truncated": False,
        })
    return mutate


class AcceptanceFixtureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.temporary = tempfile.TemporaryDirectory(prefix="tactical-fixtures-")
        cls.root = Path(cls.temporary.name)
        cls.old_root = generate_fixtures.ROOT
        generate_fixtures.ROOT = cls.root
        generate_fixtures.main()
        thresholds_path = Path(cli.DEFAULT_THRESHOLDS)
        cls.thresholds_bytes = thresholds_path.read_bytes()
        cls.thresholds = json.loads(cls.thresholds_bytes)
        cls.thresholds_hash = hashlib.sha256(cls.thresholds_bytes).hexdigest()

    @classmethod
    def tearDownClass(cls) -> None:
        generate_fixtures.ROOT = cls.old_root
        cls.temporary.cleanup()

    def path(self, name: str) -> Path:
        group = "positive" if name == "synthetic-valid" else "negative"
        return self.root / group / f"{name}.jsonl"

    def analyze(self, name: str, *, sport_config: dict | None = None) -> dict:
        trace = load_trace(self.path(name))
        report = analyze_trace(trace, self.thresholds, sport_config=sport_config,
                               thresholds_sha256=self.thresholds_hash)
        # Every result, including malformed-input failures, must be serializable.
        json.dumps(report, allow_nan=False)
        return report

    def analyze_positive_mutation(
            self, name: str, mutation: Callable[[list[dict]], None]) -> dict:
        records = generate_fixtures.make_records()
        mutation(records)
        generate_fixtures.write(f"negative/{name}.jsonl", records)
        return self.analyze(name)

    def test_positive_fixture_is_internally_valid_but_not_accepted(self) -> None:
        report = self.analyze("synthetic-valid")
        self.assertEqual(report["metrics"]["telemetry"]["status"], "pass")
        self.assertEqual(report["metrics"]["movement_ownership"]["status"], "pass")
        self.assertEqual(report["metrics"]["contest_disposal"]["status"], "pass")
        self.assertEqual(report["metrics"]["support"]["values"]["off_ball_run_episodes"], 3)
        self.assertEqual(report["tactical_gate"]["failed_gates"], [])
        self.assertEqual(report["tactical_gate"]["status"], "incomplete")
        self.assertEqual(report["overall_acceptance"]["status"], "incomplete")
        self.assertFalse(report["overall_acceptance"]["accepted"])

    def test_sampled_and_between_sample_ownership_conflicts_fail(self) -> None:
        for name in ("multiple-owners", "physics-only-owner", "between-sample-owner-conflict",
                     "between-sample-decision-conflict"):
            with self.subTest(name=name):
                report = self.analyze(name)
                self.assertEqual(report["metrics"]["movement_ownership"]["status"], "fail")
                self.assertIn("movement_ownership", report["tactical_gate"]["failed_gates"])
                self.assertEqual(report["overall_acceptance"]["status"], "failed")
        between = self.analyze("between-sample-owner-conflict")
        values = between["metrics"]["movement_ownership"]["values"]
        self.assertEqual(values["sampled_multiple_owner_conflicts"], 0)
        self.assertEqual(values["all_tick_audit"]["multiple_owner_samples"], 1)

    def test_unmeasured_decision_multiplicity_is_not_a_pass(self) -> None:
        report = self.analyze("unmeasured-decision-multiplicity")
        ownership = report["metrics"]["movement_ownership"]
        self.assertEqual(ownership["status"], "unmeasurable")
        self.assertTrue(ownership["gate"])
        self.assertIn("movement_ownership", report["tactical_gate"]["incomplete_gates"])
        self.assertFalse(report["overall_acceptance"]["accepted"])

    def test_early_return_is_unmeasurable_but_full_tick_missing_owner_fails(self) -> None:
        early = self.analyze_positive_mutation(
            "early-return-owner-gap",
            owner_status_mutation(
                "not_reached_early_return", "owner_unmeasurable_early_return",
                "early_return_owner_samples",
            ),
        )
        self.assertEqual(early["metrics"]["telemetry"]["status"], "pass")
        ownership = early["metrics"]["movement_ownership"]
        self.assertEqual(ownership["status"], "unmeasurable")
        self.assertEqual(ownership["failure_count"], 0)
        self.assertEqual(ownership["values"]["sampled_early_return_owner_samples"], 1)
        self.assertEqual(ownership["values"]["sampled_missing_owner_samples"], 0)
        self.assertIn("movement_ownership", early["tactical_gate"]["incomplete_gates"])
        self.assertFalse(early["overall_acceptance"]["accepted"])

        missing = self.analyze_positive_mutation(
            "full-tick-missing-owner",
            owner_status_mutation(
                "missing_after_full_tick", "missing_owner", "missing_owner_samples",
            ),
        )
        self.assertEqual(missing["metrics"]["telemetry"]["status"], "pass")
        self.assertEqual(missing["metrics"]["movement_ownership"]["status"], "fail")
        self.assertEqual(
            missing["metrics"]["movement_ownership"]["values"]["sampled_missing_owner_samples"], 1,
        )
        self.assertEqual(missing["overall_acceptance"]["status"], "failed")

    def test_pending_observation_status_is_a_hard_failure(self) -> None:
        report = self.analyze_positive_mutation(
            "pending-observation-status",
            owner_status_mutation(
                "pending", "pending_observation_status", "pending_observation_samples",
            ),
        )
        self.assertEqual(report["metrics"]["telemetry"]["status"], "pass")
        ownership = report["metrics"]["movement_ownership"]
        self.assertEqual(ownership["status"], "fail")
        self.assertEqual(ownership["values"]["sampled_pending_observation_status_samples"], 1)
        self.assertEqual(report["overall_acceptance"]["status"], "failed")

    def test_early_return_count_lie_and_status_contradiction_fail_closed(self) -> None:
        def count_lie(records: list[dict]) -> None:
            owner_status_mutation(
                "not_reached_early_return", "owner_unmeasurable_early_return",
                "early_return_owner_samples",
            )(records)
            records[0]["ownership_audit"].update({
                "early_return_owner_samples": 0, "violations": [],
            })

        lied = self.analyze_positive_mutation("early-return-count-lie", count_lie)
        self.assertEqual(lied["metrics"]["telemetry"]["status"], "pass")
        self.assertEqual(lied["metrics"]["movement_ownership"]["status"], "fail")
        self.assertEqual(lied["overall_acceptance"]["status"], "failed")

        def contradiction(records: list[dict]) -> None:
            player = records[3]["players"][0]
            player.update({
                "movement_owners": [], "decision_count": 0,
                "movement_observation_status": "recorded",
                "movement_observation_reason": "synthetic contradictory status",
            })

        inconsistent = self.analyze_positive_mutation("observation-status-contradiction", contradiction)
        self.assertEqual(inconsistent["metrics"]["telemetry"]["status"], "fail")
        self.assertEqual(inconsistent["overall_acceptance"]["status"], "failed")
        self.assertFalse(inconsistent["overall_acceptance"]["accepted"])

    def test_disabled_observations_are_explicitly_unmeasurable(self) -> None:
        report = self.analyze("disabled-observations")
        self.assertEqual(report["metrics"]["telemetry"]["status"], "pass")
        ownership = report["metrics"]["movement_ownership"]
        self.assertEqual(ownership["status"], "unmeasurable")
        self.assertFalse(ownership["values"]["evaluated"])
        self.assertEqual(report["tactical_gate"]["failed_gates"], [])
        self.assertIn("movement_ownership", report["tactical_gate"]["incomplete_gates"])
        self.assertEqual(report["tactical_gate"]["status"], "incomplete")
        self.assertFalse(report["overall_acceptance"]["accepted"])
        output = self.root / "disabled-observations-report.json"
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            result = cli.main([str(self.path("disabled-observations")), "--out", str(output)])
        self.assertEqual(result, 2)
        self.assertTrue(output.is_file())

    def test_disabled_observation_contradictions_fail_closed(self) -> None:
        for name in ("disabled-audit-count-lie", "disabled-config-lie", "disabled-stale-player"):
            with self.subTest(name=name):
                report = self.analyze(name)
                self.assertEqual(report["metrics"]["telemetry"]["status"], "fail")
                self.assertIn("telemetry", report["tactical_gate"]["failed_gates"])
                self.assertEqual(report["overall_acceptance"]["status"], "failed")
                self.assertFalse(report["overall_acceptance"]["accepted"])

    def test_schema_and_sequence_failures_are_readable_and_skip_derived_metrics(self) -> None:
        names = ("missing-ownership-audit", "missing-target", "malformed-reference",
                 "insufficient-samples", "invalid-value")
        for name in names:
            with self.subTest(name=name):
                report = self.analyze(name)
                self.assertEqual(report["metrics"]["telemetry"]["status"], "fail")
                self.assertIn("telemetry", report["tactical_gate"]["failed_gates"])
                self.assertEqual(report["metrics"]["spacing"]["status"], "unmeasurable")
                self.assertFalse(report["metrics"]["spacing"]["values"]["evaluated"])
                self.assertEqual(report["overall_acceptance"]["status"], "failed")

    def test_derived_geometry_corruption_fails_independent_recomputation(self) -> None:
        report = self.analyze("broken-geometry")
        telemetry = report["metrics"]["telemetry"]
        self.assertEqual(telemetry["status"], "fail")
        self.assertTrue(any("geometric minimum" in failure["message"]
                            for failure in telemetry["failures"]))

    def test_commit_preset_and_provenance_mismatches_fail(self) -> None:
        self.assertEqual(self.analyze("wrong-commit")["metrics"]["telemetry"]["status"], "fail")
        self.assertEqual(self.analyze("inconsistent-provenance")["metrics"]["telemetry"]["status"], "fail")
        config = deepcopy(self.thresholds["sports"]["gaelic"])
        config["required_configuration"] = {"scenario_preset": "synthetic-positive"}
        report = self.analyze("wrong-preset", sport_config=config)
        self.assertEqual(report["metrics"]["telemetry"]["status"], "fail")
        self.assertTrue(any(failure.get("field") == "scenario_preset"
                            for failure in report["metrics"]["telemetry"]["failures"]))

    def test_cli_rejects_wrong_exact_commit_without_a_report(self) -> None:
        output = self.root / "wrong-commit-report.json"
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            result = cli.main([str(self.path("wrong-commit")), "--commit", generate_fixtures.COMMIT,
                               "--out", str(output)])
        self.assertEqual(result, 2)
        self.assertFalse(output.exists())

    def test_cli_attaches_only_matching_motion_evidence(self) -> None:
        motion = {
            "schema": cli.MOTION_EVIDENCE_SCHEMA,
            "status": "incomplete",
            "required": True,
            "sport": "gaelic",
            "source_commit": generate_fixtures.COMMIT,
            "diagnostic_only": True,
            "acceptance_scope": "scripted_headless_smoke",
            "artifact_hashes": {"trace.json": "a" * 64},
        }
        source = self.root / "motion-evidence.json"
        output = self.root / "combined-report.json"
        source.write_text(json.dumps(motion), encoding="utf-8")
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            result = cli.main([str(self.path("synthetic-valid")), "--motion-evidence", str(source),
                               "--out", str(output)])
        self.assertEqual(result, 2)
        combined = json.loads(output.read_text())
        self.assertEqual(combined["evidence"]["motion_contact"]["status"], "incomplete")
        self.assertFalse(combined["overall_acceptance"]["requirements"]["motion_contact"])

        for field, value in (("sport", "hurling"), ("source_commit", "b" * 40)):
            with self.subTest(field=field):
                invalid = deepcopy(motion)
                invalid[field] = value
                source.write_text(json.dumps(invalid), encoding="utf-8")
                output.unlink(missing_ok=True)
                with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
                    result = cli.main([str(self.path("synthetic-valid")), "--motion-evidence", str(source),
                                       "--out", str(output)])
                self.assertEqual(result, 2)
                self.assertFalse(output.exists())

        motion["status"] = "fail"
        source.write_text(json.dumps(motion), encoding="utf-8")
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            result = cli.main([str(self.path("synthetic-valid")), "--motion-evidence", str(source),
                               "--out", str(output)])
        self.assertEqual(result, 2)
        combined = json.loads(output.read_text())
        self.assertIn("motion_contact", combined["overall_acceptance"]["failed_requirements"])
        self.assertEqual(combined["overall_acceptance"]["status"], "failed")

    def test_cli_rejects_malformed_baseline_and_preserves_pinned_files(self) -> None:
        baseline = self.root / "malformed-baseline.json"
        output = self.root / "malformed-baseline-report.json"
        baseline.write_text("[]\\n", encoding="utf-8")
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            result = cli.main([str(self.path("synthetic-valid")), "--baseline", str(baseline),
                               "--out", str(output)])
        self.assertEqual(result, 2)
        self.assertFalse(output.exists())
        baseline.write_text("pinned\\n", encoding="utf-8")
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            result = cli.main([str(self.path("synthetic-valid")), "--baseline", str(baseline),
                               "--out", str(baseline)])
        self.assertEqual(result, 2)
        self.assertEqual(baseline.read_text(encoding="utf-8"), "pinned\\n")

    def test_no_contest_evidence_is_unmeasurable(self) -> None:
        report = self.analyze("no-contest-evidence")
        self.assertEqual(report["metrics"]["contest_disposal"]["status"], "unmeasurable")
        self.assertEqual(report["tactical_gate"]["status"], "incomplete")
        self.assertFalse(report["overall_acceptance"]["accepted"])

    def test_human_approval_flag_without_review_evidence_is_not_acceptance(self) -> None:
        report = {
            "tactical_gate": {"status": "pass"},
            "evidence": {
                "continuous_video": {"status": "pass"},
                "motion_contact": {"status": "pass"},
                "ball_physics": {"status": "pass"},
                "camera_readability": {"status": "pass"},
                "target_device_performance": {"status": "pass"},
                "human_review": {"status": "approved", "approved": True},
            },
        }
        result = finalize_acceptance(report)
        self.assertFalse(result["overall_acceptance"]["accepted"])
        self.assertEqual(result["overall_acceptance"]["status"], "incomplete")
        self.assertIn("reviewer", result["overall_acceptance"]["human_review_missing_fields"])
        self.assertIn("linked_evidence", result["overall_acceptance"]["human_review_missing_fields"])
        malformed = finalize_acceptance({"tactical_gate": {"status": "pass"}, "evidence": []})
        self.assertFalse(malformed["overall_acceptance"]["accepted"])
        self.assertTrue(malformed["overall_acceptance"]["evidence_errors"])

    def test_automated_pass_evidence_requires_exact_full_scope_provenance(self) -> None:
        names = ("continuous_video", "motion_contact", "ball_physics",
                 "camera_readability", "target_device_performance")
        commit = generate_fixtures.COMMIT
        valid = {
            "schema": "synthetic-automated-evidence-v1",
            "status": "pass",
            "required": True,
            "sport": "gaelic",
            "source_commit": commit,
            "diagnostic_only": False,
            "acceptance_scope": "full_acceptance",
            "artifact_hashes": {"trace.json": "a" * 64},
        }
        report = {
            "sport": "gaelic",
            "source": {"commit": commit},
            "tactical_gate": {"status": "pass"},
            "evidence": {name: deepcopy(valid) for name in names},
        }
        result = finalize_acceptance(report)
        for name in names:
            self.assertTrue(result["overall_acceptance"]["requirements"][name], name)
        self.assertFalse(result["overall_acceptance"]["accepted"])  # human review is still absent
        diagnostic = deepcopy(report)
        diagnostic["diagnostic_only"] = True
        diagnostic["tactical_gate"]["status"] = "pass"
        result = finalize_acceptance(diagnostic)
        self.assertFalse(result["overall_acceptance"]["requirements"]["tactical_gate"])

        mutations = (
            ("schema", None), ("required", False), ("sport", "hurling"),
            ("source_commit", "0" * 40), ("diagnostic_only", True),
            ("acceptance_scope", "short_scripted_smoke"), ("artifact_hashes", {}),
        )
        for field, value in mutations:
            with self.subTest(field=field):
                candidate = deepcopy(report)
                candidate["evidence"]["motion_contact"][field] = value
                result = finalize_acceptance(candidate)
                self.assertFalse(result["overall_acceptance"]["requirements"]["motion_contact"])
                self.assertTrue(any("motion_contact" in error
                                    for error in result["overall_acceptance"]["evidence_errors"]))

        failed = deepcopy(report)
        failed["evidence"]["motion_contact"] = {"status": "fail"}
        result = finalize_acceptance(failed)
        self.assertIn("motion_contact", result["overall_acceptance"]["failed_requirements"])
        self.assertEqual(result["overall_acceptance"]["status"], "failed")

    def test_unopposed_support_geometry_is_explicit_missing_data(self) -> None:
        cfg = self.thresholds["sports"]["gaelic"]["support"]
        carrier = {"id": "0-0", "team": 0, "x": 0.0, "z": 0.0}
        mate = {"id": "0-1", "team": 0, "x": 10.0, "z": 0.0}
        derived = _lane_option(carrier, mate["x"], mate["z"], [carrier, mate], cfg)
        self.assertEqual(derived, {"distance_m": 10.0, "lane_clearance_m": None,
                                   "receiver_space_m": None, "unopposed": True, "useful": False})
        records = generate_fixtures.make_records()
        carrier = next(player for player in records[1]["players"] if player["has_possession"])
        option = carrier["support_options"][0]
        option["lane_clearance_m"] = None
        option["receiver_space_m"] = None
        option["unopposed"] = True
        option["useful"] = False
        errors: list[dict] = []
        validate_player(carrier, errors, records[1]["tick"])
        self.assertEqual(errors, [])
        option["unopposed"] = False
        validate_player(carrier, errors, records[1]["tick"])
        self.assertTrue(any("lane_clearance_m" in error.get("field", "") for error in errors))
        errors.clear()
        option["unopposed"] = True
        option["useful"] = True
        validate_player(carrier, errors, records[1]["tick"])
        self.assertTrue(any("cannot be marked useful" in error.get("message", "") for error in errors))
        errors.clear()
        option["useful"] = False
        option["lane_clearance_m"] = 1e9
        validate_player(carrier, errors, records[1]["tick"])
        self.assertTrue(any("lane_clearance_m" in error.get("field", "") for error in errors))

    def test_windup_is_not_counted_as_a_disposal_decision(self) -> None:
        records = generate_fixtures.make_records()
        for frame in records[1:]:
            for player in frame["players"]:
                if player["intent"] == "handpass":
                    player["intent"] = "disposal_windup"
                    player["reason"] = "synthetic wind-up, not a completed disposal"
        generate_fixtures.write("negative/synthetic-windups.jsonl", records)
        config = deepcopy(self.thresholds["sports"]["gaelic"])
        config["participation"]["disposal_windup_intents"] = ["disposal_windup"]
        config["participation"]["disposal_intents"] = [
            intent for intent in config["participation"]["disposal_intents"] if intent != "handpass"
        ]
        report = self.analyze("synthetic-windups", sport_config=config)
        values = report["metrics"]["contest_disposal"]["values"]
        self.assertEqual(values["disposal_windup_samples"], 3)
        self.assertEqual(values["disposal_samples"], 0)
        self.assertEqual(report["metrics"]["contest_disposal"]["status"], "unmeasurable")


if __name__ == "__main__":
    unittest.main()
