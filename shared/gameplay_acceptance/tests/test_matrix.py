"""Tests for matrix aggregation; these do not claim gameplay evidence."""
from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from shared.gameplay_acceptance import matrix, native_cflags
from shared.gameplay_acceptance.tests import generate_fixtures


def fake_run(status: str = "pass", *, comparison: str | None = None,
             errors: list[str] | None = None, repeatable: bool = True) -> dict:
    report = {
        "tactical_gate": {"status": status},
        "overall_acceptance": {"status": "failed" if status == "fail" else "incomplete"},
    }
    if comparison is not None:
        report["baseline_comparison"] = {"status": comparison}
    return {
        "id": "gaelic-open-play-seed-11", "sport": "gaelic", "scenario": "open-play", "seed": 11,
        "report_data": report, "infrastructure_errors": errors or [],
        "repeatability": {"captured_traces_identical": repeatable},
        "exporter_returncodes": [0], "analyzer_returncode": 0 if status == "pass" else 2,
    }


class MatrixTests(unittest.TestCase):
    def test_default_matrix_has_three_sports_multi_seed_and_human_cases(self) -> None:
        specs = matrix.default_specs(["gaelic", "hurling", "aussie"])
        self.assertEqual(len([s for s in specs if s.scenario == "open-play"]), 10)
        self.assertEqual(len([s for s in specs if s.scenario != "open-play"]), 3)
        self.assertIn(0x5EED5EED, [s.seed for s in specs if s.sport == "aussie"])
        self.assertEqual(matrix.parse_seed("0x5eed5eed"), 1592614637)

    def test_tactical_pass_does_not_fabricate_overall_acceptance(self) -> None:
        result = matrix.summarize([fake_run()], baseline_required=False)
        self.assertEqual(result["status"], "pass")
        self.assertEqual(result["overall_acceptance"]["status"], "incomplete")
        self.assertFalse(result["overall_acceptance"]["accepted"])
        self.assertIn("human_review", result["overall_acceptance"]["missing_requirements"])

    def test_nonpass_infrastructure_and_repeatability_fail_closed(self) -> None:
        self.assertEqual(matrix.summarize([fake_run("incomplete")], False)["status"], "incomplete")
        self.assertEqual(matrix.summarize([fake_run("fail")], False)["status"], "fail")
        self.assertEqual(matrix.summarize([fake_run(errors=["exporter failed"])], False)["status"], "fail")
        self.assertEqual(matrix.summarize([fake_run(repeatable=False)], False)["status"], "fail")
        self.assertEqual(matrix.summarize([], False)["status"], "fail")

    def test_required_baseline_must_compare_cleanly(self) -> None:
        passing = matrix.summarize([fake_run(comparison="pass")], True)
        self.assertEqual(passing["status"], "pass")
        self.assertEqual(passing["overall_acceptance"]["status"], "incomplete")
        for comparison in (None, "fail"):
            with self.subTest(comparison=comparison):
                result = matrix.summarize([fake_run(comparison=comparison)], True)
                self.assertEqual(result["status"], "fail")
                self.assertEqual(result["overall_acceptance"]["status"], "failed")

    def test_disabled_observation_audit_is_validated_during_repeatability_check(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tactical-disabled-matrix-test-") as temporary:
            root = Path(temporary)
            old_root = generate_fixtures.ROOT
            try:
                generate_fixtures.ROOT = root
                generate_fixtures.main()
            finally:
                generate_fixtures.ROOT = old_root
            first = root / "positive/synthetic-valid.jsonl"
            second = root / "second.jsonl"
            second.write_bytes(first.read_bytes())
            hashes = []
            for name in ("first.hashes", "second.hashes", "disabled.hashes"):
                path = root / name
                path.write_text("1 00000000\n", encoding="utf-8")
                hashes.append(path)
            disabled = root / "negative/disabled-observations.jsonl"
            spec = matrix.RunSpec("gaelic", "synthetic-positive", 1)

            def check() -> tuple[dict, list[str]]:
                return matrix._repeatability_record(
                    spec, root, first, second, hashes[0], hashes[1], hashes[2], disabled)

            result, errors = check()
            self.assertEqual(errors, [])
            self.assertTrue(result["observation_disabled_configuration_verified"])
            records = [json.loads(line) for line in disabled.read_text(encoding="utf-8").splitlines()]
            records[0]["ownership_audit"]["ticks_evaluated"] = records[0]["ticks"]
            disabled.write_text("".join(json.dumps(record) + "\n" for record in records),
                                encoding="utf-8")
            result, errors = check()
            self.assertFalse(result["observation_disabled_configuration_verified"])
            self.assertTrue(any("schema validation failed" in error for error in errors))

    def test_strict_native_flags_preserve_makefile_arithmetic_policy(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tactical-cflags-test-") as temporary:
            source = Path(temporary)
            (source / "Makefile").write_text(
                "SIM_CFLAGS := -std=c99 -O2 -ffp-contract=off\n", encoding="utf-8")
            flags = native_cflags.strict_sim_cflags(source)
            self.assertEqual(flags, [
                "-std=c99", "-O2", "-ffp-contract=off", "-Werror", "-pedantic",
            ])
            self.assertEqual(native_cflags.sim_cflags_assignment(flags),
                             "SIM_CFLAGS=-std=c99 -O2 -ffp-contract=off -Werror -pedantic")

    def test_native_matrix_build_uses_preserved_flags_and_forces_rebuild(self) -> None:
        flags = ["-std=c99", "-O2", "-ffp-contract=off", "-Werror", "-pedantic"]
        with tempfile.TemporaryDirectory(prefix="tactical-build-command-test-") as temporary:
            with mock.patch.object(matrix.native_cflags, "strict_sim_cflags", return_value=flags), \
                    mock.patch.object(matrix, "_command", return_value=0) as command:
                binary, records = matrix._build_native(
                    "gaelic", Path(temporary), "0" * 40, False, False)
            self.assertIsNotNone(binary)
            self.assertEqual(records[0]["sim_cflags"], flags)
            make_command = command.call_args_list[0].args[0]
            gcc_command = command.call_args_list[1].args[0]
            self.assertIn("-B", make_command)
            assignment = next(value for value in make_command if value.startswith("SIM_CFLAGS="))
            for flag in flags:
                self.assertIn(flag, assignment)
                self.assertIn(flag, gcc_command)

    def test_early_failure_still_writes_machine_readable_artifacts(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tactical-matrix-test-") as temporary:
            out = Path(temporary)
            result = matrix.main(["--out", str(out), "--commit", "0" * 40,
                                  "--allow-dirty-diagnostic", "--sports", "gaelic", "--no-human",
                                  "--ticks", "1", "--sample-every", "1"])
            self.assertEqual(result, 2)
            report = json.loads((out / "matrix.json").read_text(encoding="utf-8"))
            self.assertEqual(report["status"], "fail")
            self.assertFalse(report["overall_acceptance"]["accepted"])
            self.assertTrue((out / "artifact-manifest.json").is_file())


if __name__ == "__main__":
    unittest.main()
