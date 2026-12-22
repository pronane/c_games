#!/usr/bin/env python3
"""Analyze one shared telemetry trace: python3 -m shared.gameplay_acceptance.cli."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import sys

from . import MOTION_EVIDENCE_SCHEMA
from .baseline import compare_reports
from .metrics import analyze_trace, finalize_acceptance
from .telemetry import TelemetryError, load_trace


DEFAULT_THRESHOLDS = Path(__file__).with_name("thresholds.json")


def load_thresholds(path: str | Path = DEFAULT_THRESHOLDS) -> tuple[dict, str]:
    raw = Path(path).read_bytes()
    value = json.loads(raw)
    if not isinstance(value, dict):
        raise ValueError("thresholds must be a JSON object")
    return value, hashlib.sha256(raw).hexdigest()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--out", type=Path, help="Write the full JSON report here")
    parser.add_argument("--thresholds", type=Path, default=DEFAULT_THRESHOLDS)
    parser.add_argument("--baseline", type=Path, help="Previous report for like-for-like comparison")
    parser.add_argument("--motion-evidence", type=Path,
                        help="Linked arena-motion-contact-evidence-v1 report to attach")
    parser.add_argument("--commit", help="Exact source SHA to record (the matrix runner supplies this)")
    args = parser.parse_args(argv)
    try:
        if args.baseline and args.out and args.baseline.resolve() == args.out.resolve():
            raise ValueError("--baseline and --out must be different files; never overwrite a pinned baseline")
        if (args.motion_evidence and args.out
                and args.motion_evidence.resolve() == args.out.resolve()):
            raise ValueError("--motion-evidence and --out must be different files")
        trace = load_trace(args.trace)
        thresholds, thresholds_hash = load_thresholds(args.thresholds)
        report = analyze_trace(trace, thresholds, thresholds_sha256=thresholds_hash)
        if args.commit and report["source"].get("commit") != args.commit:
            raise ValueError("--commit does not match the trace's authenticated source_commit")
        if args.baseline:
            baseline = json.loads(args.baseline.read_text(encoding="utf-8"))
            if not isinstance(baseline, dict):
                raise ValueError("baseline report must be a JSON object")
            report["baseline_comparison"] = compare_reports(report, baseline)
        if args.motion_evidence:
            motion = json.loads(args.motion_evidence.read_text(encoding="utf-8"))
            if not isinstance(motion, dict) or motion.get("schema") != MOTION_EVIDENCE_SCHEMA:
                raise ValueError("motion evidence must use arena-motion-contact-evidence-v1")
            if motion.get("sport") != report.get("sport"):
                raise ValueError("motion evidence sport does not match the tactical report")
            if motion.get("source_commit") != report.get("source", {}).get("commit"):
                raise ValueError("motion evidence commit does not match the tactical report")
            evidence = dict(report.get("evidence", {}))
            evidence["motion_contact"] = motion
            report["evidence"] = evidence
            report = finalize_acceptance(report)
        text = json.dumps(report, indent=2, sort_keys=True, allow_nan=False) + "\n"
        if args.out:
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_text(text, encoding="utf-8")
    except (OSError, ValueError, TypeError, AttributeError, TelemetryError, json.JSONDecodeError) as exc:
        print(f"tactical-acceptance: FAIL: {exc}", file=sys.stderr)
        return 2
    gate = report["tactical_gate"]
    overall = report["overall_acceptance"]
    print(f"{report['sport']} seed={report['seed']} tactical={gate['status']} "
          f"overall={overall['status']} failed_gates={gate['failed_gates']} "
          f"provisional_failures={gate['provisional_family_failures_not_gating']}")
    if args.out:
        print(f"report={args.out}")
    comparison = report.get("baseline_comparison", {})
    supplied_motion_failed = bool(args.motion_evidence and
                                  report.get("evidence", {}).get("motion_contact", {}).get("status") == "fail")
    return (0 if gate["status"] == "pass" and comparison.get("status", "pass") == "pass"
            and not supplied_motion_failed else 2)


if __name__ == "__main__":
    sys.exit(main())
