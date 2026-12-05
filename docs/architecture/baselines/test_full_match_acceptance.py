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
        )
        self.assertEqual(report["schema"], "arena-full-match-acceptance-v1")
        self.assertEqual(report["acceptance_scope"], "ci_proxy_verified")
        self.assertTrue(report["human_signoff_required"])
        self.assertFalse(report["human_gpu_signoff"]["approved"])
        self.assertEqual(len(report["checklist"]), 6)
        self.assertTrue(all(v == "pending_human_review" for v in report["checklist"].values()))

    def test_cli_runs_gaelic_and_budgets(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "report.json"
            rc = fma.main(["--skip-aussie", "--out", str(out)])
            self.assertEqual(rc, 0)
            payload = json.loads(out.read_text(encoding="utf-8"))
            self.assertEqual(len(payload["gaelic_traces"]), 5)
            self.assertIn("gaelic", payload["asset_budgets"]["clients"])


if __name__ == "__main__":
    unittest.main()
