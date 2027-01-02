"""Summarize sport-owned per-match statistics without inventing target bands."""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import re
import statistics
import sys
from typing import Any


_COMMIT = re.compile(r"[0-9a-f]{40}")
_SPORTS = {"aussie", "gaelic", "hurling"}
_SCHEMA = "arena-sport-match-stats-v1"
_BROADCAST_QUESTIONS = {
    "aussie": [
        ("What is the score and how are shots converting?",
         ["goals", "behinds", "shots", "goal_share_of_scores", "mean_shot_distance_m"]),
        ("How are teams moving the ball and winning contests?",
         ["kicks", "handballs", "marks", "tackles", "free_kicks"]),
        ("Are forward entries turning into scores?",
         ["inside_50_entries", "goals_per_inside_50"]),
    ],
    "gaelic": [
        ("What kind of scores are being made, and from which possession origins?",
         ["goals", "two_pointers", "one_point_scores", "shot_conversion", "score_origin_share.turnover"]),
        ("Who is winning kick-outs, and how are they distributed?",
         ["kickout_retention", "kickout_share.short", "kickout_share.medium", "kickout_share.long"]),
        ("How much build-up precedes a shot, and how often are frees awarded?",
         ["passes_per_possession", "possession_duration_seconds_mean", "frees_per_possession"]),
    ],
    "hurling": [
        ("What are the score outcomes, wides, and shot conversions?",
         ["goals", "points", "wides", "shot_conversion", "shot_conversion_by_distance_zone.under_25m"]),
        ("Who wins puck-outs, and where do scores originate?",
         ["puckout_retention", "puckout_share.short", "puckout_share.long", "scores_from_puckout_share"]),
        ("How is the ball being moved, and how often are frees awarded?",
         ["passes_per_possession", "hurley_pass_share", "free_awards_per_possession"]),
    ],
}


def _metric_leaves(value: Any, prefix: str = "") -> dict[str, float | None]:
    result: dict[str, float | None] = {}
    if isinstance(value, dict):
        for key, child in value.items():
            path = f"{prefix}.{key}" if prefix else str(key)
            result.update(_metric_leaves(child, path))
    elif isinstance(value, list):
        for index, child in enumerate(value):
            result.update(_metric_leaves(child, f"{prefix}[{index}]"))
    elif value is None:
        result[prefix] = None
    elif type(value) in (int, float) and math.isfinite(value):
        result[prefix] = float(value)
    return result


def _invalid_metric_value(value: Any) -> bool:
    if isinstance(value, dict):
        return any(_invalid_metric_value(child) for child in value.values())
    if isinstance(value, list):
        return any(_invalid_metric_value(child) for child in value)
    if value is None:
        return False
    return type(value) not in (int, float) or not math.isfinite(value)


def _percentile(sorted_values: list[float], fraction: float) -> float:
    position = (len(sorted_values) - 1) * fraction
    low = math.floor(position)
    high = math.ceil(position)
    if low == high:
        return sorted_values[low]
    return sorted_values[low] + (sorted_values[high] - sorted_values[low]) * (position - low)


def _validate_input(document: Any, sport: str, commit: str) -> list[str]:
    errors: list[str] = []
    if not isinstance(document, dict) or document.get("schema") != _SCHEMA:
        return [f"input schema must be {_SCHEMA}"]
    if document.get("sport") != sport:
        errors.append("input sport does not match --sport")
    if document.get("source_commit") != commit or not _COMMIT.fullmatch(commit):
        errors.append("input source_commit must match the exact lowercase --commit SHA")
    if not isinstance(document.get("ruleset"), str) or not document["ruleset"]:
        errors.append("input ruleset is required")
    if not isinstance(document.get("configuration"), dict):
        errors.append("input configuration must be an object")
    if not isinstance(document.get("tool"), dict) or not document["tool"].get("version"):
        errors.append("input tool.version is required")
    matches = document.get("matches")
    if not isinstance(matches, list) or not matches:
        errors.append("input matches must be a non-empty array")
    else:
        seeds: set[int] = set()
        for index, match in enumerate(matches):
            if not isinstance(match, dict):
                errors.append(f"matches[{index}] must be an object")
                continue
            seed = match.get("seed")
            if type(seed) is not int or seed < 0:
                errors.append(f"matches[{index}].seed must be a non-negative integer")
            elif seed in seeds:
                errors.append(f"matches[{index}].seed is duplicated")
            else:
                seeds.add(seed)
            if type(match.get("seconds")) not in (int, float) or match["seconds"] <= 0:
                errors.append(f"matches[{index}].seconds must be positive")
            if not isinstance(match.get("values"), dict):
                errors.append(f"matches[{index}].values must be an object")
            elif _invalid_metric_value(match["values"]):
                errors.append(f"matches[{index}].values contains an invalid or non-finite value")
    missing = document.get("unmeasured_metrics")
    if not isinstance(missing, list) or not all(isinstance(item, str) and item for item in missing):
        errors.append("unmeasured_metrics must explicitly list unavailable scorecard metrics")
    return errors


def summarize(document: dict[str, Any], sport: str, commit: str) -> dict[str, Any]:
    """Create a descriptive distribution report; no numeric value is a pass/fail target."""
    errors = _validate_input(document, sport, commit)
    if errors:
        raise ValueError("; ".join(errors))

    matches = document["matches"]
    per_match = []
    observations: dict[str, list[float | None]] = {}
    row_values = []
    for match in matches:
        values = _metric_leaves(match["values"])
        row_values.append(values)
        per_match.append({
            "seed": match["seed"],
            "seconds": match["seconds"],
            "values": match["values"],
        })
        for name in values:
            observations.setdefault(name, [])
    for name in observations:
        observations[name] = [row.get(name) for row in row_values]

    metrics: dict[str, Any] = {}
    for name, observed in sorted(observations.items()):
        values = sorted(value for value in observed if value is not None)
        count = len(values)
        mean = statistics.fmean(values) if count else None
        sample_sd = statistics.stdev(values) if count > 1 else None
        interval = None
        if sample_sd is not None:
            half_width = 1.959963984540054 * sample_sd / math.sqrt(count)
            interval = [mean - half_width, mean + half_width]
        metrics[name] = {
            "n": count,
            "missing_matches": len(matches) - count,
            "mean": mean,
            "sample_standard_deviation": sample_sd,
            "percentiles": ({"p05": _percentile(values, 0.05),
                             "p50": _percentile(values, 0.50),
                             "p95": _percentile(values, 0.95)} if count else None),
            "mean_95pct_normal_approximation": interval,
            "status": "descriptive" if count > 1 else "insufficient_matches" if count else "unmeasurable",
        }

    broadcast_context = []
    for question, paths in _BROADCAST_QUESTIONS[sport]:
        broadcast_context.append({
            "question": question,
            "measured_metric_paths": [path for path in paths if path in metrics and metrics[path]["n"] > 0],
            "missing_or_unmeasurable_metric_paths": [
                path for path in paths if path not in metrics or metrics[path]["n"] == 0
            ],
        })

    return {
        "schema": "arena-sport-scorecard-report-v1",
        "status": "exploratory",
        "benchmark_status": "not_calibrated",
        "diagnostic_only": True,
        "scope": "seeded_ai_vs_ai_match_statistics",
        "sport": sport,
        "ruleset": document["ruleset"],
        "source_commit": commit,
        "working_tree_status": "not_verified_by_match_runner",
        "configuration": document["configuration"],
        "tool": document["tool"],
        "sample_size": len(matches),
        "seed_list": [match["seed"] for match in matches],
        "per_match": per_match,
        "metrics": metrics,
        "broadcast_context": {
            "basis": "sport-specific viewer-facing questions; not a broadcast-feed audit",
            "questions": broadcast_context,
        },
        "unmeasured_metrics": document["unmeasured_metrics"],
        "statistics_note": (
            "Intervals are normal-approximate seed-sample intervals for the mean, "
            "not uncertainty intervals for real-match populations or calibrated targets. "
            "Reports are diagnostic-only because match runners do not verify worktree cleanliness."
        ),
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--sport", required=True, choices=sorted(_SPORTS))
    parser.add_argument("--commit", required=True)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        document = json.loads(args.input.read_text(encoding="utf-8"))
        report = summarize(document, args.sport, args.commit)
        args.out.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    except (OSError, json.JSONDecodeError, ValueError) as exc:
        print(f"scorecard: {exc}", file=sys.stderr)
        return 2
    print(f"{report['sport']} scorecard: {report['sample_size']} matches; exploratory (not calibrated)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
