#!/usr/bin/env python3
"""Unified deterministic full-match / long-passage acceptance runner (#698)."""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CHECKLIST_PILLARS = (
    "purposeful_positioning_and_spacing",
    "contest_and_rule_readability",
    "ball_fidelity",
    "motion_coherence",
    "broadcast_presentation",
    "real_device_performance",
)


def parse_gaelic_trace_output(stdout: str) -> dict[str, str]:
    hashes: dict[str, str] = {}
    for line in stdout.splitlines():
        m = re.match(r"^([a-z0-9-]+): 10 identical traces, ([0-9a-f]{64})$", line.strip())
        if m:
            hashes[m.group(1)] = m.group(2)
    return hashes


def build_report(
    commit: str,
    gaelic_hashes: dict[str, str],
    aussie_summary: dict[str, object],
    budget_summary: dict[str, object],
    ame_parity: dict[str, object],
) -> dict[str, object]:
    """Build a proxy report without promoting it to full acceptance.

    The caller has already established Gaelic trace and budget command success.
    Aussie and AME summaries carry their own statuses, so explicit skips and
    failures remain visible instead of being converted into a successful run.
    """
    automation_failures: list[str] = []
    automation_incomplete: list[str] = []
    skipped_checks: list[str] = []

    if aussie_summary.get("skipped") is True:
        automation_incomplete.append("aussie_rules_checks")
        skipped_checks.append("aussie_rules_checks")
    elif aussie_summary.get("status") in ("fail", "failed"):
        automation_failures.append("aussie_rules_checks")
    elif aussie_summary.get("status") != "passed":
        automation_incomplete.append("aussie_rules_checks")

    ame_status = ame_parity.get("status")
    if ame_status == "fail":
        automation_failures.append("ame_parity")
    elif ame_status != "pass":
        automation_incomplete.append("ame_parity")

    automation_status = ("fail" if automation_failures else
                         "incomplete" if automation_incomplete else "pass")
    unmeasured_checks = {
        "continuous_video": "this deterministic runner does not capture continuous footage",
        "camera_readability": "no pinned-camera visual analysis is attached by this runner",
        "named_device_performance": "no named-hardware frame-time/memory evidence is attached",
        "pinned_baseline_comparison": "no pinned before/after report is supplied by this invocation",
        "human_review": "sport-specific human review and GPU sign-off remain pending",
    }
    missing_requirements = automation_incomplete + list(unmeasured_checks)
    overall_status = "failed" if automation_failures else "incomplete"
    return {
        "schema": "arena-full-match-acceptance-v1",
        "commit": commit,
        # Top-level status can never claim full acceptance from this proxy runner.
        "status": overall_status,
        "automation_status": automation_status,
        "automation_failures": automation_failures,
        "automation_incomplete": automation_incomplete,
        "acceptance_scope": "ci_proxy_verified",
        "human_signoff_required": True,
        "human_gpu_signoff": {
            "approved": False,
            "device": None,
            "notes": "Pending continuous gameplay footage & real-device GPU percentile review.",
        },
        "gaelic_traces": gaelic_hashes,
        "aussie_checks": aussie_summary,
        "asset_budgets": budget_summary,
        "ame_parity": ame_parity,
        "skipped_checks": skipped_checks,
        "unmeasured_checks": unmeasured_checks,
        "overall_acceptance": {
            "accepted": False,
            "status": overall_status,
            "failed_requirements": automation_failures,
            "missing_requirements": missing_requirements,
        },
        "checklist": {pillar: "pending_human_review" for pillar in CHECKLIST_PILLARS},
    }


def report_exit_status(report: dict[str, object]) -> int:
    """Return nonzero for observed failures and for incomplete evidence."""
    failures = report.get("automation_failures")
    overall = report.get("overall_acceptance")
    if not isinstance(failures, list) or not isinstance(overall, dict):
        return 1
    if failures:
        return 1
    missing = overall.get("missing_requirements")
    if not isinstance(missing, list):
        return 1
    return 2 if missing else 0


def run_cmd(cmd: list[str], cwd: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, cwd=str(cwd), capture_output=True, text=True, check=True)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, help="Write JSON acceptance report to this path.")
    parser.add_argument("--skip-aussie", action="store_true", help="Skip Vitest execution.")
    args = parser.parse_args(argv)

    commit = run_cmd(["git", "rev-parse", "HEAD"], ROOT).stdout.strip()

    gaelic_proc = run_cmd(["bash", "docs/architecture/baselines/gaelic_trace.sh"], ROOT)
    gaelic_hashes = parse_gaelic_trace_output(gaelic_proc.stdout)
    if len(gaelic_hashes) < 5:
        raise RuntimeError(f"Expected >= 5 Gaelic trace hashes, got {gaelic_hashes}")

    budget_proc = run_cmd(["python3", "shared/arena_motion/budget_audit.py", "--json"], ROOT)
    budget_summary = json.loads(budget_proc.stdout)

    # Headless AME parity (#698 req 7, #777): C vectors + Python parity must agree.
    ame_parity: dict[str, object] = {"c_vectors": "pending", "python_parity": "pending", "status": "pending"}
    try:
        run_cmd(["python3", "shared/arena_motion/tests/test_parity_vectors.py"], ROOT)
        ame_parity["c_vectors"] = "pass"
    except subprocess.CalledProcessError as e:
        ame_parity["c_vectors"] = f"fail: {(e.stderr[:400] if e.stderr else e.stdout[:400]) if (e.stderr or e.stdout) else 'unknown'}"
    try:
        run_cmd(["python3", "shared/arena_motion/tests/test_python_parity.py"], ROOT)
        ame_parity["python_parity"] = "pass"
    except subprocess.CalledProcessError as e:
        ame_parity["python_parity"] = f"fail: {(e.stderr[:400] if e.stderr else e.stdout[:400]) if (e.stderr or e.stdout) else 'unknown'}"
    ame_parity["status"] = "pass" if ame_parity["c_vectors"] == "pass" and ame_parity["python_parity"] == "pass" else "fail"

    if args.skip_aussie:
        aussie_summary: dict[str, object] = {"skipped": True}
    else:
        vitest_cmd = [
            "npx",
            "vitest",
            "run",
            "tests/deterministicBaseline.spec.ts",
            "tests/teamSpacing.spec.ts",
            "tests/ballFidelity.spec.ts",
            "tests/locomotionDirection.spec.ts",
            "tests/lawsBoundary.spec.ts",
        ]
        env = os.environ.copy()
        run_cmd(vitest_cmd, ROOT / "aussies_rules_3d")
        aussie_summary = {
            "skipped": False,
            "suites": [
                "tests/deterministicBaseline.spec.ts",
                "tests/teamSpacing.spec.ts",
                "tests/ballFidelity.spec.ts",
                "tests/locomotionDirection.spec.ts",
                "tests/lawsBoundary.spec.ts",
            ],
            "status": "passed",
        }

    report = build_report(commit, gaelic_hashes, aussie_summary, budget_summary, ame_parity)
    text = json.dumps(report, indent=2)
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(text + "\n", encoding="utf-8")
    print(text)
    return report_exit_status(report)


if __name__ == "__main__":
    sys.exit(main())
