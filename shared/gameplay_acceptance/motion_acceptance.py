#!/usr/bin/env python3
"""Analyze linked Arena Motion captures without inventing missing evidence.

The current schema reports provisional client-declared contact windows and
fail-closed coverage for root/plant/pose/full-match gates. It deliberately
cannot turn short scripted smoke captures into overall acceptance.
"""

from __future__ import annotations

import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import re
import sys
from typing import Any

from shared.arena_motion.trace_validator import validate_trace

from . import MOTION_EVIDENCE_SCHEMA, MOTION_PROVENANCE_SCHEMA


CLIENT_SPORTS = {
    "gaelic_football": "gaelic",
    "hurling": "hurling",
    "aussie_rules": "aussie",
}
COMMIT_RE = re.compile(r"[0-9a-f]{40}")
SHA256_RE = re.compile(r"[0-9a-f]{64}")
DEFAULT_PROVENANCE_GAPS = {
    "exact_seed": "the native capture adapter does not export its simulation seed",
    "reproducible_build_recipe": "compiler command and build flags were not recorded by this capture runner",
    "applied_sidecar_identity": "derived sidecar files may be hashed, but the adapter does not export which sidecar or fallback was applied",
}


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def _family(status: str, gate: bool, values: dict[str, Any], *,
            reasons: list[str] | None = None, failures: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    return {
        "status": status,
        "gate": gate,
        "values": values,
        "unmeasurable_reasons": reasons or [],
        "failures": failures or [],
    }


def _failure(message: str, **located: Any) -> dict[str, Any]:
    return {"message": message, **located}


def _load_bundle(manifest_path: Path, sport: str, commit: str) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    """Load one provenance-linked trace and return located integrity failures."""
    failures: list[dict[str, Any]] = []
    bundle: dict[str, Any] = {"manifest_path": str(manifest_path), "trace": None, "validation": None,
                              "input_failures": [], "external_inputs": []}
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return bundle, [_failure("provenance manifest is missing or invalid", manifest=str(manifest_path),
                                 observed=str(exc))]
    if not isinstance(manifest, dict):
        return bundle, [_failure("provenance manifest must be an object", manifest=str(manifest_path))]
    bundle["manifest"] = manifest
    bundle["manifest_sha256"] = sha256_file(manifest_path)
    if manifest.get("schema") != MOTION_PROVENANCE_SCHEMA:
        failures.append(_failure("unsupported provenance schema", manifest=str(manifest_path),
                                 observed=manifest.get("schema")))
    if manifest.get("sport") != sport:
        failures.append(_failure("provenance sport mismatch", manifest=str(manifest_path),
                                 observed=manifest.get("sport"), expected=sport))
    if manifest.get("source_commit") != commit or not COMMIT_RE.fullmatch(commit):
        failures.append(_failure("provenance commit mismatch", manifest=str(manifest_path),
                                 observed=manifest.get("source_commit"), expected=commit))
    if manifest.get("capture_status") != "pass":
        failures.append(_failure("capture did not pass its client-owned smoke checks",
                                 manifest=str(manifest_path), observed=manifest.get("capture_status"),
                                 errors=manifest.get("errors")))
    trace_file = manifest.get("trace_file")
    if not isinstance(trace_file, str) or not trace_file or Path(trace_file).name != trace_file:
        failures.append(_failure("trace_file must be a portable basename", manifest=str(manifest_path),
                                 observed=trace_file))
        return bundle, failures
    trace_path = manifest_path.parent / trace_file
    bundle["trace_path"] = str(trace_path)
    hashes = manifest.get("artifact_hashes")
    if not isinstance(hashes, dict):
        failures.append(_failure("artifact_hashes is required", manifest=str(manifest_path)))
        hashes = {}
    try:
        trace_sha = sha256_file(trace_path)
        bundle["trace_sha256"] = trace_sha
        if hashes.get("trace") != trace_sha or not SHA256_RE.fullmatch(trace_sha):
            failures.append(_failure("trace hash does not match provenance", manifest=str(manifest_path),
                                     trace=str(trace_path), observed=trace_sha,
                                     expected=hashes.get("trace")))
        trace = json.loads(trace_path.read_text(encoding="utf-8"))
        bundle["trace"] = trace
        validation = validate_trace(trace)
        bundle["validation"] = validation
        if not validation.get("valid"):
            failures.append(_failure("synchronized trace validation failed", trace=str(trace_path),
                                     errors=validation.get("errors")))
    except (OSError, ValueError, TypeError, AttributeError, json.JSONDecodeError) as exc:
        failures.append(_failure("trace cannot be loaded and validated", trace=str(trace_path),
                                 observed=str(exc)))
        return bundle, failures

    if not isinstance(trace, dict):
        return bundle, failures
    expected_client = next((client for client, value in CLIENT_SPORTS.items() if value == sport), None)
    if trace.get("client") != expected_client:
        failures.append(_failure("trace client does not match requested sport", trace=str(trace_path),
                                 observed=trace.get("client"), expected=expected_client))
    for field in ("scenario", "mode"):
        if trace.get(field) != manifest.get(field):
            failures.append(_failure(f"trace {field} does not match provenance", trace=str(trace_path),
                                     observed=trace.get(field), expected=manifest.get(field)))

    capture_file = manifest.get("capture_manifest_file")
    if not isinstance(capture_file, str) or not capture_file or Path(capture_file).name != capture_file:
        failures.append(_failure("capture_manifest_file must be a portable basename",
                                 manifest=str(manifest_path), observed=capture_file))
        return bundle, failures
    capture_path = manifest_path.parent / capture_file
    bundle["capture_manifest_path"] = str(capture_path)
    try:
        capture_sha = sha256_file(capture_path)
        capture = json.loads(capture_path.read_text(encoding="utf-8"))
        bundle["capture_manifest"] = capture
        if hashes.get("capture_manifest") != capture_sha:
            failures.append(_failure("capture manifest hash does not match provenance",
                                     manifest=str(manifest_path), observed=capture_sha,
                                     expected=hashes.get("capture_manifest")))
        if capture != manifest.get("capture_manifest"):
            failures.append(_failure("capture manifest content differs from provenance",
                                     manifest=str(manifest_path), capture=str(capture_path)))
        if not isinstance(capture, dict):
            failures.append(_failure("capture manifest must be an object", capture=str(capture_path)))
            return bundle, failures
        samples = trace.get("render_samples")
        events = trace.get("client_events")
        sample_count = len(samples) if isinstance(samples, list) else -1
        event_count = len(events) if isinstance(events, list) else -1
        expected_counts = {
            "frames_executed": sample_count,
            "total_frames": sample_count,
            "pose_samples": sample_count,
            "client_events_logged": event_count,
        }
        for field, expected in expected_counts.items():
            if capture.get(field) != expected:
                failures.append(_failure(f"capture manifest {field} disagrees with trace",
                                         capture=str(capture_path), field=field,
                                         observed=capture.get(field), expected=expected))
        if capture.get("acceptance_passed") is not True:
            failures.append(_failure("capture manifest acceptance_passed is not true",
                                     capture=str(capture_path)))
        if capture.get("schema_version") != "am-capture-manifest-v1":
            failures.append(_failure("capture manifest schema is unsupported", capture=str(capture_path),
                                     observed=capture.get("schema_version")))
        if capture.get("client") != trace.get("client"):
            failures.append(_failure("capture manifest client disagrees with trace",
                                     capture=str(capture_path), observed=capture.get("client"),
                                     expected=trace.get("client")))
        for field in ("scenario", "mode"):
            if capture.get(field) != trace.get(field):
                failures.append(_failure(f"capture manifest {field} disagrees with trace",
                                         capture=str(capture_path), observed=capture.get(field),
                                         expected=trace.get(field)))
    except (OSError, ValueError, TypeError, json.JSONDecodeError) as exc:
        failures.append(_failure("capture manifest cannot be verified", capture=str(capture_path),
                                 observed=str(exc)))

    # Re-hash external inputs when they are available. Relocated evidence with
    # absent binary/model/log files remains explicitly unverified, never pass.
    records = manifest.get("artifacts")
    if not isinstance(records, list):
        bundle["input_failures"].append(_failure("artifacts list is required for input verification",
                                                 manifest=str(manifest_path)))
        records = []
    external_roles: set[str] = set()
    for record in records:
        if not isinstance(record, dict):
            bundle["input_failures"].append(_failure("artifact record must be an object",
                                                     manifest=str(manifest_path)))
            continue
        role = record.get("role")
        if role in ("trace", "capture_manifest"):
            continue  # verified above through portable bundle-relative names
        path_value = record.get("path")
        expected = record.get("sha256")
        external: dict[str, Any] = {"role": role, "path": path_value, "expected_sha256": expected}
        if not isinstance(role, str) or not isinstance(path_value, str) or not path_value:
            bundle["input_failures"].append(_failure("artifact record lacks role/path",
                                                     manifest=str(manifest_path), observed=record))
            continue
        external_roles.add(role)
        path = Path(path_value)
        if not path.is_absolute():
            path = manifest_path.parent / path
        external["resolved_path"] = str(path)
        if not path.is_file():
            external["verified"] = False
            external["reason"] = "artifact is unavailable at the recorded path"
            bundle["external_inputs"].append(external)
            continue
        try:
            observed = sha256_file(path)
            external["observed_sha256"] = observed
            external["verified"] = observed == expected and hashes.get(role) == observed
            if not external["verified"]:
                bundle["input_failures"].append(_failure("external input hash mismatch",
                                                         manifest=str(manifest_path), role=role,
                                                         path=str(path), observed=observed,
                                                         expected=expected))
        except OSError as exc:
            external["verified"] = False
            external["reason"] = str(exc)
        bundle["external_inputs"].append(external)
    if not external_roles:
        bundle["input_failures"].append(_failure("no external binary/model/log inputs were declared",
                                                 manifest=str(manifest_path)))
    return bundle, failures


def analyze_bundles(manifest_paths: list[Path], *, sport: str, commit: str) -> dict[str, Any]:
    """Analyze provenance-linked captures; incomplete evidence never passes."""
    if sport not in ("gaelic", "hurling", "aussie"):
        raise ValueError("sport must be gaelic, hurling or aussie")
    if not COMMIT_RE.fullmatch(commit):
        raise ValueError("commit must be an exact lowercase 40-character SHA")
    if not manifest_paths:
        raise ValueError("at least one provenance manifest is required")
    bundles: list[dict[str, Any]] = []
    integrity_failures: list[dict[str, Any]] = []
    input_failures: list[dict[str, Any]] = []
    external_inputs: list[dict[str, Any]] = []
    for path in manifest_paths:
        bundle, failures = _load_bundle(path, sport, commit)
        bundles.append(bundle)
        integrity_failures.extend(failures)
        input_failures.extend(bundle.get("input_failures", []))
        external_inputs.extend(bundle.get("external_inputs", []))

    trace_records: list[dict[str, Any]] = []
    coordinate_failures: list[dict[str, Any]] = []
    coordinate_unmeasurable: list[str] = []
    contact_windows: list[dict[str, Any]] = []
    contact_failures: list[dict[str, Any]] = []
    diagnostic_contact_failures: list[dict[str, Any]] = []
    artifact_hashes: dict[str, str] = {}
    provenance_gap_codes = set(DEFAULT_PROVENANCE_GAPS)
    provenance_gap_reasons = dict(DEFAULT_PROVENANCE_GAPS)
    derived_assets: list[dict[str, Any]] = []
    diagnostic = False
    for index, bundle in enumerate(bundles):
        manifest = bundle.get("manifest")
        trace = bundle.get("trace")
        validation = bundle.get("validation")
        prefix = f"bundle:{index}"
        if isinstance(manifest, dict):
            diagnostic = diagnostic or manifest.get("diagnostic_only") is True
            if isinstance(bundle.get("manifest_sha256"), str):
                artifact_hashes[f"{prefix}:provenance"] = bundle["manifest_sha256"]
            hashes = manifest.get("artifact_hashes")
            if isinstance(hashes, dict):
                for role, digest in hashes.items():
                    if isinstance(role, str) and isinstance(digest, str) and SHA256_RE.fullmatch(digest):
                        artifact_hashes[f"{prefix}:{role}"] = digest
            codes = manifest.get("provenance_gap_codes", [])
            if isinstance(codes, list):
                provenance_gap_codes.update(code for code in codes if isinstance(code, str) and code)
            reasons = manifest.get("provenance_gap_reasons", {})
            if isinstance(reasons, dict):
                for code, reason in reasons.items():
                    if isinstance(code, str) and isinstance(reason, str) and reason:
                        provenance_gap_reasons[code] = reason
                        provenance_gap_codes.add(code)
            assets = manifest.get("derived_assets", [])
            if isinstance(assets, list):
                for asset in assets:
                    if isinstance(asset, dict):
                        derived_assets.append({"bundle": index, **deepcopy(asset)})
        if not isinstance(trace, dict) or not isinstance(validation, dict):
            continue
        geometry = validation.get("metrics", {}).get("geometry", {})
        status = geometry.get("coordinate_status")
        record = {
            "manifest": bundle.get("manifest_path"),
            "trace": bundle.get("trace_path"),
            "trace_sha256": bundle.get("trace_sha256"),
            "client": trace.get("client"), "scenario": trace.get("scenario"),
            "mode": trace.get("mode"), "coordinate_status": status,
            "shared_frame": geometry.get("shared_frame"),
            "position_roles": geometry.get("roles", {}),
            "contact_geometry_eligible": geometry.get("contact_geometry_eligible") is True,
            "contact_geometry_ineligible_reasons": geometry.get("contact_geometry_ineligible_reasons", []),
            "joint_sample_counts": geometry.get("joint_sample_counts", {}),
            "render_sample_count": validation.get("metrics", {}).get("render_sample_count"),
            "client_event_count": validation.get("metrics", {}).get("client_event_count"),
            "validation_errors": validation.get("errors", []),
        }
        trace_records.append(record)
        if status == "invalid":
            coordinate_failures.append(_failure("declared coordinate metadata is invalid",
                                                trace=bundle.get("trace_path")))
        elif status != "declared_shared_frame":
            coordinate_unmeasurable.append(str(bundle.get("trace_path")))
        eligible = geometry.get("contact_geometry_eligible") is True
        for window in validation.get("metrics", {}).get("contact_windows", []):
            observed = {"trace": bundle.get("trace_path"), "scenario": trace.get("scenario"),
                        "mode": trace.get("mode"), "contact_geometry_eligible": eligible,
                        "contact_acceptance_eligible": False,
                        "position_roles": geometry.get("roles", {}),
                        "geometry_ineligible_reasons": geometry.get("contact_geometry_ineligible_reasons", []),
                        "threshold_source": "client_supplied_provisional", **deepcopy(window)}
            contact_windows.append(observed)
            if window.get("passed") is not True:
                failure = _failure("observed contact violates the client-declared window",
                                   trace=bundle.get("trace_path"), window=window,
                                   contact_geometry_eligible=eligible,
                                   contact_acceptance_eligible=False)
                if eligible:
                    contact_failures.append(failure)
                elif status == "declared_shared_frame" and window.get("passed") is False:
                    # Same-frame arithmetic can still reveal a diagnostic
                    # failure when mixed roles withhold acceptance eligibility.
                    # Keep it distinct from an unmeasurable/missing observation.
                    diagnostic_contact_failures.append({
                        **failure,
                        "message": "observed same-frame diagnostic contact failure; position roles are ineligible for acceptance",
                        "diagnostic_only": True,
                    })

    if integrity_failures:
        integrity = _family("fail", True, {"bundle_count": len(bundles)}, failures=integrity_failures)
    else:
        integrity = _family("pass", True, {"bundle_count": len(bundles), "all_hashes_and_counts_verified": True})
    unverified_inputs = [record for record in external_inputs if record.get("verified") is not True]
    if input_failures:
        input_provenance = _family("fail", True, {"external_inputs": external_inputs},
                                   failures=input_failures)
    elif unverified_inputs:
        input_provenance = _family("unmeasurable", True, {"external_inputs": external_inputs},
                                   reasons=["one or more binary/model/log inputs are unavailable for re-hashing"])
    else:
        input_provenance = _family("pass", True, {"external_inputs": external_inputs,
                                                  "all_available_inputs_rehashed": True})
    if coordinate_failures:
        coordinates = _family("fail", True, {"traces": trace_records}, failures=coordinate_failures)
    elif coordinate_unmeasurable:
        coordinates = _family("unmeasurable", True, {"traces": trace_records},
                              reasons=["one or more traces lack a declared shared coordinate frame and valid position roles",
                                       "legacy contact arithmetic is diagnostic only"])
    else:
        coordinates = _family("pass", True, {"traces": trace_records})

    if contact_failures or diagnostic_contact_failures:
        contact_status = "fail"
        contact_reasons: list[str] = []
        if diagnostic_contact_failures:
            contact_reasons.append("observed same-frame diagnostic contact failure; role-ineligible evidence still cannot satisfy acceptance")
    elif not contact_windows:
        contact_status = "unmeasurable"
        contact_reasons = ["no authoritative client event/contact windows were captured"]
    elif any(not window["contact_geometry_eligible"] for window in contact_windows):
        contact_status = "unmeasurable"
        reasons = sorted({reason for window in contact_windows
                          for reason in window["geometry_ineligible_reasons"]})
        contact_reasons = ["some contact windows have ineligible position roles or geometry"]
        contact_reasons.extend(reasons or ["no eligible joint geometry or declared shared frame"])
    else:
        contact_status = "pass"
        contact_reasons = []
    contact = _family(contact_status, False, {
        "threshold_source": "client_supplied_provisional_not_independent_calibration",
        "window_count": len(contact_windows), "windows": contact_windows,
        "diagnostic_failure_count": len(diagnostic_contact_failures),
        "interpretation": "role-labelled observed client-window geometric screening only; contact_acceptance_eligible is false because visual/rules semantics and thresholds are not calibrated, and this provisional family cannot satisfy overall acceptance",
    }, reasons=contact_reasons, failures=contact_failures + diagnostic_contact_failures)

    unmeasured = {
        "threshold_calibration": "no independently reviewed and versioned motion/contact threshold set was supplied",
        "root_trajectory": "no trace pairs simulation_root and rendered_root observations; one declared root role cannot measure rendered-versus-simulation error",
        "foot_plant": "authoritative plant intervals, ground contact and foot channels are not captured",
        "pose_integrity": "ground/joint-limit/rig data and sufficient knee/body channels are not captured",
        "action_contact_timing": "authoritative event time is not linked to a hashed sidecar contact-frame expectation",
        "coverage": "short scripted captures do not establish continuous full-match or reviewed sport-action coverage",
    }
    families = {
        "trace_integrity": integrity,
        "input_provenance": input_provenance,
        "coordinate_frames": coordinates,
        "threshold_calibration": _family("unmeasurable", True, {"approved": False},
                                           reasons=[unmeasured["threshold_calibration"]]),
        "socket_contact": contact,
        "root_trajectory": _family("unmeasurable", True, {"evaluated": False},
                                    reasons=[unmeasured["root_trajectory"]]),
        "foot_plant": _family("unmeasurable", True, {"evaluated": False},
                               reasons=[unmeasured["foot_plant"]]),
        "pose_integrity": _family("unmeasurable", True, {"evaluated": False},
                                   reasons=[unmeasured["pose_integrity"]]),
        "action_contact_timing": _family("unmeasurable", True, {"evaluated": False},
                                          reasons=[unmeasured["action_contact_timing"]]),
        "coverage": _family("unmeasurable", True, {
            "evaluated": False, "acceptance_scope": "scripted_headless_smoke",
            "observed_scenarios": sorted({str(record["scenario"]) for record in trace_records}),
            "observed_actions": sorted({str(event.get("action")) for bundle in bundles
                                        for event in ((bundle.get("trace") or {}).get("client_events", []))
                                        if isinstance(event, dict)}),
            "continuous_video": False,
        }, reasons=[unmeasured["coverage"]]),
    }
    failed = [name for name, family in families.items() if family["status"] == "fail"]
    missing = [name for name, family in families.items()
               if family["status"] != "pass" or not family["gate"]]
    if diagnostic:
        missing.append("non-diagnostic provenance")
    missing.append("full_acceptance scope")
    missing.extend(sorted(provenance_gap_codes))
    status = "fail" if failed else "incomplete"
    return {
        "schema": MOTION_EVIDENCE_SCHEMA,
        "status": status,
        "required": True,
        "sport": sport,
        "source_commit": commit,
        "diagnostic_only": diagnostic,
        "acceptance_scope": "scripted_headless_smoke",
        "artifact_hashes": artifact_hashes,
        "scope": "observed_short_scripted_headless_capture_only_not_full_match_acceptance",
        "metrics": families,
        "traces": trace_records,
        "derived_assets": derived_assets,
        "provenance_gaps": [{"code": code, "reason": provenance_gap_reasons.get(
            code, "the capture does not resolve this provenance requirement")}
            for code in sorted(provenance_gap_codes)],
        "failed_requirements": failed,
        "missing_requirements": missing,
        "limitations": [
            "Client-supplied contact thresholds are provisional and are not independent calibration; declared position roles do not prove visual-contact semantics.",
            "No paired rendered-versus-simulation root, foot-plant, knee/ground, joint-limit or full-action coverage pass is claimed.",
            "No continuous video, named-device performance or human authenticity approval is created here.",
            "Exact seed, reproducible compiler/build recipe and applied-sidecar/fallback identity remain explicit provenance gaps.",
            "This evidence item cannot satisfy full_acceptance scope, even when every observed client window passes.",
        ],
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifests", nargs="+", type=Path)
    parser.add_argument("--sport", required=True, choices=("gaelic", "hurling", "aussie"))
    parser.add_argument("--commit", required=True)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        report = analyze_bundles(args.manifests, sport=args.sport, commit=args.commit)
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(report, indent=2, sort_keys=True, allow_nan=False) + "\n",
                            encoding="utf-8")
    except (OSError, ValueError, TypeError, AttributeError, json.JSONDecodeError) as exc:
        print(f"motion-acceptance: FAIL: {exc}", file=sys.stderr)
        return 2
    print(f"motion_contact={report['status']} sport={report['sport']} "
          f"diagnostic_only={report['diagnostic_only']} failed={report['failed_requirements']} "
          f"missing={report['missing_requirements']}")
    print(f"report={args.out}")
    return 0 if report["status"] == "pass" else 2


if __name__ == "__main__":
    sys.exit(main())
