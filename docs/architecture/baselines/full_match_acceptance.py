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
) -> dict[str, object]:
    return {
        "schema": "arena-full-match-acceptance-v1",
        "commit": commit,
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
        "checklist": {pillar: "pending_human_review" for pillar in CHECKLIST_PILLARS},
    }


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

    report = build_report(commit, gaelic_hashes, aussie_summary, budget_summary)
    text = json.dumps(report, indent=2)
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
