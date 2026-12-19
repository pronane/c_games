"""Fail-closed before/after comparison for tactical acceptance reports.

The comparator is deliberately narrower than overall acceptance.  It compares
like-for-like tactical evidence and never turns a dirty, provisional, or
missing-evidence report into a passing baseline.
"""

from __future__ import annotations

from copy import deepcopy
import math
import re
from typing import Any


_SHA256 = re.compile(r"[0-9a-f]{64}")
_COMMIT = re.compile(r"[0-9a-f]{40}")


def _numeric_leaves(value: Any, prefix: str = "") -> dict[str, float | int]:
    out: dict[str, float | int] = {}
    if isinstance(value, dict):
        for key, child in value.items():
            path = f"{prefix}.{key}" if prefix else str(key)
            out.update(_numeric_leaves(child, path))
    elif type(value) in (int, float) and math.isfinite(value):
        out[prefix] = value
    return out


def _stable_configuration(report: dict[str, Any]) -> Any:
    """Ignore run identity/provenance, not inputs, platform, tools, or settings."""
    configuration = deepcopy(report.get("configuration"))
    if isinstance(configuration, dict):
        configuration.pop("provenance", None)
    return configuration


def _provenance(report: dict[str, Any]) -> dict[str, Any]:
    configuration = report.get("configuration")
    provenance = configuration.get("provenance") if isinstance(configuration, dict) else None
    return provenance if isinstance(provenance, dict) else {}


def _provenance_errors(report: dict[str, Any], side: str) -> list[str]:
    errors: list[str] = []
    provenance = _provenance(report)
    source = report.get("source")
    source = source if isinstance(source, dict) else {}
    commit = source.get("commit")
    telemetry_hash = source.get("telemetry_sha256")
    if not isinstance(commit, str) or not _COMMIT.fullmatch(commit):
        errors.append(f"{side}.source.commit is not an exact lowercase commit SHA")
    if not isinstance(telemetry_hash, str) or not _SHA256.fullmatch(telemetry_hash):
        errors.append(f"{side}.source.telemetry_sha256 is not a SHA-256")
    if report.get("diagnostic_only") is not False:
        errors.append(f"{side}.diagnostic_only must be explicitly false")
    if provenance.get("worktree_dirty") is not False:
        errors.append(f"{side} worktree_dirty must be explicitly false")
    if provenance.get("worktree_verified_clean") is not True:
        errors.append(f"{side} worktree_verified_clean must be explicitly true")
    if provenance.get("diagnostic_only") is not False:
        errors.append(f"{side} provenance.diagnostic_only must be explicitly false")
    if provenance.get("source_commit") != commit:
        errors.append(f"{side} provenance source_commit differs from source.commit")
    return errors


def _diagnostic(report: dict[str, Any]) -> bool:
    """Whether this report is diagnostic rather than baseline-eligible."""
    return bool(_provenance_errors(report, "report"))


def _thresholds_approved(report: dict[str, Any]) -> bool:
    thresholds = report.get("thresholds")
    if not isinstance(thresholds, dict):
        return False
    review = thresholds.get("calibration_review")
    return (isinstance(review, dict) and review.get("approved") is True
            and review.get("status") == "approved")


def compare_reports(current: dict[str, Any], baseline: dict[str, Any]) -> dict[str, Any]:
    """Compare two reports without treating trace-hash changes as regressions.

    A result of ``pass`` means only that the two clean, calibrated, like-for-like
    tactical reports have no gated regression.  It is not overall gameplay
    acceptance.  Numeric deltas remain available for diagnostic comparisons,
    which are explicitly marked as unable to pass.
    """
    metadata_fields = ("schema", "scope", "sport", "scenario", "seed", "ruleset")
    mismatches = [field for field in metadata_fields if current.get(field) != baseline.get(field)]
    if _stable_configuration(current) != _stable_configuration(baseline):
        mismatches.append("configuration")
    provenance_errors = (_provenance_errors(current, "current")
                         + _provenance_errors(baseline, "baseline"))
    current_thresholds = current.get("thresholds")
    baseline_thresholds = baseline.get("thresholds")
    current_thresholds = current_thresholds if isinstance(current_thresholds, dict) else {}
    baseline_thresholds = baseline_thresholds if isinstance(baseline_thresholds, dict) else {}
    threshold_hash_changed = current_thresholds.get("sha256") != baseline_thresholds.get("sha256")
    threshold_version_changed = current_thresholds.get("version") != baseline_thresholds.get("version")
    thresholds_calibrated = _thresholds_approved(current) and _thresholds_approved(baseline)
    if not thresholds_calibrated:
        mismatches.append("thresholds_calibration_not_approved")

    families: dict[str, Any] = {}
    family_errors: list[str] = []
    gated_regressions: list[str] = []
    provisional_regressions: list[str] = []
    current_metrics = current.get("metrics")
    baseline_metrics = baseline.get("metrics")
    current_metrics = current_metrics if isinstance(current_metrics, dict) else {}
    baseline_metrics = baseline_metrics if isinstance(baseline_metrics, dict) else {}
    if not isinstance(current.get("metrics"), dict) or not isinstance(baseline.get("metrics"), dict):
        family_errors.append("metrics must be an object in both reports")
    # Higher means worse.  In particular, skipped/unmeasurable is not equal to pass.
    severity = {"pass": 0, "skipped": 1, "unmeasurable": 2, "fail": 3}
    for name in sorted(set(current_metrics) | set(baseline_metrics)):
        now = current_metrics.get(name)
        before = baseline_metrics.get(name)
        if not isinstance(now, dict) or not isinstance(before, dict):
            family_errors.append(name)
            families[name] = {"status": "fail", "message": "family missing or invalid in one report"}
            continue
        now_values = _numeric_leaves(now.get("values", {}))
        before_values = _numeric_leaves(before.get("values", {}))
        deltas = {key: now_values[key] - before_values[key]
                  for key in sorted(set(now_values) & set(before_values))}
        now_status = now.get("status")
        before_status = before.get("status")
        if now_status not in severity or before_status not in severity:
            family_errors.append(name)
            families[name] = {"status": "fail", "message": "unknown family status"}
            continue
        regression = severity[now_status] > severity[before_status]
        if regression:
            if now.get("gate") is True or before.get("gate") is True:
                gated_regressions.append(name)
            else:
                provisional_regressions.append(name)
        failure_delta = None
        if type(now.get("failure_count")) in (int, float) and type(before.get("failure_count")) in (int, float):
            failure_delta = now["failure_count"] - before["failure_count"]
        families[name] = {
            "status": "regression" if regression else "compared",
            "gate": now.get("gate"),
            "baseline_status": before_status,
            "current_status": now_status,
            "failure_count_delta_current_minus_baseline": failure_delta,
            "metric_deltas_current_minus_baseline": deltas,
            "numeric_fields_only_in_current": sorted(set(now_values) - set(before_values)),
            "numeric_fields_only_in_baseline": sorted(set(before_values) - set(now_values)),
        }
    current_source = current.get("source") if isinstance(current.get("source"), dict) else {}
    baseline_source = baseline.get("source") if isinstance(baseline.get("source"), dict) else {}
    current_artifacts = current.get("artifacts") if isinstance(current.get("artifacts"), dict) else {}
    baseline_artifacts = baseline.get("artifacts") if isinstance(baseline.get("artifacts"), dict) else {}
    diagnostic_comparison = bool(provenance_errors)
    failed = bool(mismatches or family_errors or gated_regressions or threshold_hash_changed
                  or threshold_version_changed or diagnostic_comparison)
    return {
        "status": "fail" if failed else "pass",
        "comparison_scope": "like-for-like tactical metrics; stable configuration excludes only run provenance",
        "acceptance_meaning": "comparison only; never overall gameplay/authenticity acceptance",
        "baseline_source": baseline_source,
        "current_source": current_source,
        "trace_hash_changed": current_source.get("telemetry_sha256") != baseline_source.get("telemetry_sha256"),
        "trace_hash_change_is_not_a_failure_by_itself": True,
        "artifact_or_tool_hashes_changed": current_artifacts != baseline_artifacts,
        "artifact_or_tool_hash_change_is_review_information_not_a_regression_by_itself": True,
        "baseline_artifacts": baseline_artifacts,
        "current_artifacts": current_artifacts,
        "metadata_mismatches": mismatches,
        "provenance_errors": provenance_errors,
        "family_errors": sorted(set(family_errors)),
        "threshold_version_changed": threshold_version_changed,
        "threshold_hash_changed": threshold_hash_changed,
        "thresholds_calibrated_and_approved": thresholds_calibrated,
        "baseline_threshold_version": baseline_thresholds.get("version"),
        "current_threshold_version": current_thresholds.get("version"),
        "baseline_diagnostic": _diagnostic(baseline),
        "current_diagnostic": _diagnostic(current),
        "diagnostic_comparison_cannot_pass": diagnostic_comparison,
        "gated_regressions": sorted(set(gated_regressions)),
        "provisional_regressions_not_gating": sorted(set(provisional_regressions)),
        "families": families,
    }
