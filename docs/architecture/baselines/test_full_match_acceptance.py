"""Unit tests for the unified full-match acceptance runner (#698)."""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import full_match_acceptance as fma  # noqa: E402


class FullMatchAcceptanceTests(unittest.TestCase):
    def test_parse_gaelic_trace_output(self) -> None:
        sample = (
            "commit=abc123\n"
            "kickout: 10 identical traces, " + "a" * 64 + "\n"
            "open-play: 10 identical traces, " + "b" * 64 + "\n"
        )
        parsed = fma.parse_gaelic_trace_output(sample)
        self.assertEqual(parsed["kickout"], "a" * 64)
        self.assertEqual(parsed["open-play"], "b" * 64)

    def test_build_report_defaults_to_ci_proxy_and_pending_human_signoff(self) -> None:
        report = fma.build_report(
            "0" * 40,
            {"kickout": "a" * 64},
            {"status": "passed"},
            {"clients": {}},
            {"status": "pass"},
        )
        self.assertEqual(report["schema"], "arena-full-match-acceptance-v1")
        self.assertEqual(report["acceptance_scope"], "ci_proxy_verified")
        self.assertEqual(report["automation_status"], "pass")
        self.assertEqual(report["status"], "incomplete")
        self.assertTrue(report["human_signoff_required"])
        self.assertFalse(report["human_gpu_signoff"]["approved"])
        self.assertFalse(report["overall_acceptance"]["accepted"])
        self.assertIn("continuous_video", report["overall_acceptance"]["missing_requirements"])
        self.assertIn("human_review", report["overall_acceptance"]["missing_requirements"])
        self.assertEqual(len(report["checklist"]), 6)
        self.assertTrue(all(v == "pending_human_review" for v in report["checklist"].values()))

    def test_build_report_preserves_skipped_and_failed_automation(self) -> None:
        skipped = fma.build_report(
            "0" * 40, {}, {"skipped": True}, {}, {"status": "pass"},
        )
        self.assertEqual(skipped["automation_status"], "incomplete")
        self.assertEqual(skipped["skipped_checks"], ["aussie_rules_checks"])
        self.assertIn("aussie_rules_checks", skipped["automation_incomplete"])
        self.assertEqual(fma.report_exit_status(skipped), 2)

        failed = fma.build_report(
            "0" * 40,
            {},
            {"status": "failed"},
            {},
            {"status": "fail"},
        )
        self.assertEqual(failed["automation_status"], "fail")
        self.assertEqual(failed["status"], "failed")
        self.assertEqual(
            failed["overall_acceptance"]["failed_requirements"],
            ["aussie_rules_checks", "ame_parity"],
        )
        self.assertEqual(fma.report_exit_status(failed), 1)
        self.assertEqual(fma.report_exit_status({"status": "incomplete"}), 1)

    def test_cli_runs_gaelic_and_budgets(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "report.json"
            rc = fma.main(["--skip-aussie", "--out", str(out)])
            self.assertEqual(rc, 2)
            payload = json.loads(out.read_text(encoding="utf-8"))
            self.assertEqual(len(payload["gaelic_traces"]), 5)
            self.assertIn("gaelic", payload["asset_budgets"]["clients"])
            self.assertEqual(payload["automation_incomplete"], ["aussie_rules_checks"])
            self.assertFalse(payload["overall_acceptance"]["accepted"])


if __name__ == "__main__":
    unittest.main()
