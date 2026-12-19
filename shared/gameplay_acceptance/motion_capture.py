#!/usr/bin/env python3
"""Run and provenance native Arena Motion smoke captures (#1007).

This records short scripted headless captures; it does not create continuous
full-match video or approve motion/contact acceptance. Build the selected
``motion_headless`` binary first, then use the ``run-native`` subcommand.
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import platform
import subprocess
import sys
from typing import Any, Iterable

from . import MOTION_PROVENANCE_SCHEMA


ROOT = Path(__file__).resolve().parents[2]
SPORT_DIRECTORIES = {"gaelic": "Gaelic_Football_3d", "hurling": "Hurling_3d"}


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def _git(root: Path, *args: str) -> str:
    result = subprocess.run(["git", *args], cwd=root, check=False,
                            capture_output=True, text=True)
    if result.returncode != 0:
        raise ValueError(f"git {' '.join(args)} failed: {result.stderr.strip()}")
    return result.stdout.strip()


def source_state(root: Path, commit: str) -> dict[str, Any]:
    head = _git(root, "rev-parse", "HEAD")
    if head != commit:
        raise ValueError(f"source commit {commit} does not match HEAD {head}")
    status = _git(root, "status", "--porcelain=v1", "--untracked-files=all")
    return {"head": head, "dirty": bool(status), "status": status}


def _hash_artifacts(paths: Iterable[tuple[str, Path]]) -> tuple[dict[str, str], list[dict[str, str]]]:
    hashes: dict[str, str] = {}
    artifacts: list[dict[str, str]] = []
    for role, path in paths:
        digest = sha256_file(path)
        hashes[role] = digest
        artifacts.append({"role": role, "path": str(path), "sha256": digest})
    return hashes, artifacts


def _derived_assets(models: list[Path]) -> tuple[list[tuple[str, Path]], list[dict[str, Any]]]:
    """Hash available model siblings without assuming they were applied."""
    paths: list[tuple[str, Path]] = []
    records: list[dict[str, Any]] = []
    for index, model in enumerate(models):
        for suffix, family in ((".motion.json", "sidecar"), (".grip", "grip"), (".parts", "parts")):
            path = model.with_suffix(suffix)
            present = path.is_file()
            role = f"{family}:{index}:{path.name}"
            records.append({"role": role, "path": str(path), "present": present,
                            "application_verified": False})
            if present:
                paths.append((role, path))
    return paths, records


def run_native_capture(*, sport: str, scenario: str, mode: str, binary: Path,
                       models: list[Path], artifact_dir: Path, trace_path: Path,
                       provenance_path: Path, commit: str, allow_dirty_diagnostic: bool,
                       root: Path = ROOT, timeout: int = 180) -> dict[str, Any]:
    """Execute one fresh native capture and write its linked provenance manifest."""
    if sport not in SPORT_DIRECTORIES:
        raise ValueError("run-native supports gaelic or hurling; Aussie uses its browser capture adapter")
    if mode not in ("default", "fallback", "legacy"):
        raise ValueError("mode must be default, fallback or legacy")
    if not scenario or not scenario.strip():
        raise ValueError("scenario must be non-empty")
    if len(commit) != 40 or any(c not in "0123456789abcdef" for c in commit):
        raise ValueError("commit must be an exact lowercase 40-character SHA")
    binary = binary.resolve()
    models = [path.resolve() for path in models]
    artifact_dir = artifact_dir.resolve()
    trace_path = trace_path.resolve()
    provenance_path = provenance_path.resolve()
    if not binary.is_file():
        raise ValueError(f"capture binary is missing: {binary}; build motion_headless first")
    if not models:
        raise ValueError("at least one exact model asset is required")
    for model in models:
        if not model.is_file():
            raise ValueError(f"model asset is missing: {model}")
    if trace_path.parent != artifact_dir or provenance_path.parent != artifact_dir:
        raise ValueError("trace and provenance must be inside artifact_dir for a portable bundle")
    artifact_dir.mkdir(parents=True, exist_ok=True)
    capture_manifest_path = artifact_dir / "capture_manifest.json"
    log_path = artifact_dir / "capture.log"
    outputs = (trace_path, provenance_path, capture_manifest_path, log_path)
    stale = [str(path) for path in outputs if path.exists()]
    if stale:
        raise ValueError("capture artifacts must be fresh; existing paths: " + ", ".join(stale))

    # Create every output before checking cleanliness so an in-worktree artifact
    # cannot accidentally omit itself from the dirty-state result.
    for path in outputs:
        path.touch()
    before = source_state(root, commit)
    if before["dirty"] and not allow_dirty_diagnostic:
        raise ValueError("worktree is dirty; use --allow-dirty-diagnostic for non-acceptance diagnostics")

    derived_paths, derived_records = _derived_assets(models)
    input_paths = ([("binary", binary)]
                   + [(f"model:{index}:{path.name}", path) for index, path in enumerate(models)]
                   + derived_paths)
    input_hashes_before, input_artifacts = _hash_artifacts(input_paths)
    command = [str(binary), "--capture-harness"]
    for model in models:
        command.extend(["--model", str(model)])
    command.extend(["--scenario", scenario, "--mode", mode,
                    "--trace", str(trace_path), "--artifacts", str(artifact_dir)])
    errors: list[str] = []
    returncode = 127
    with log_path.open("w", encoding="utf-8") as log:
        log.write("$ " + " ".join(command) + "\n")
        log.write(f"source_commit={commit} worktree_dirty_before={str(before['dirty']).lower()}\n")
        log.flush()
        try:
            completed = subprocess.run(command, cwd=root / SPORT_DIRECTORIES[sport],
                                       stdout=log, stderr=subprocess.STDOUT,
                                       timeout=timeout, check=False)
            returncode = completed.returncode
        except subprocess.TimeoutExpired:
            returncode = 124
            errors.append(f"capture timed out after {timeout}s")
        except OSError as exc:
            errors.append(f"capture could not start: {exc}")
    if returncode != 0 and not errors:
        errors.append(f"capture exited {returncode}")

    try:
        after = source_state(root, commit)
    except ValueError as exc:
        after = {"head": "", "dirty": True, "status": ""}
        errors.append(str(exc))
    if after["head"] != before["head"]:
        errors.append("HEAD changed during capture")
    input_hashes_after, _ = _hash_artifacts(input_paths)
    for role, digest in input_hashes_before.items():
        if input_hashes_after.get(role) != digest:
            errors.append(f"input artifact changed during capture: {role}")

    capture_manifest: dict[str, Any] | None = None
    try:
        value = json.loads(capture_manifest_path.read_text(encoding="utf-8"))
        if isinstance(value, dict):
            capture_manifest = value
        else:
            errors.append("capture manifest must be an object")
    except (OSError, json.JSONDecodeError) as exc:
        errors.append(f"capture manifest is missing or invalid: {exc}")
    if not isinstance(capture_manifest, dict) or capture_manifest.get("acceptance_passed") is not True:
        errors.append("capture manifest did not explicitly pass its client-owned smoke checks")
    try:
        trace_value = json.loads(trace_path.read_text(encoding="utf-8"))
        if not isinstance(trace_value, dict) or trace_value.get("schema_version") != "am-sync-trace-v1":
            errors.append("capture trace is not am-sync-trace-v1")
    except (OSError, json.JSONDecodeError) as exc:
        errors.append(f"capture trace is missing or invalid: {exc}")

    artifact_paths = [("trace", trace_path), ("capture_log", log_path)]
    if capture_manifest_path.stat().st_size:
        artifact_paths.append(("capture_manifest", capture_manifest_path))
    artifact_hashes, artifact_records = _hash_artifacts(artifact_paths)
    artifact_hashes.update(input_hashes_after)
    artifact_records.extend(input_artifacts)
    diagnostic = bool(before["dirty"] or after["dirty"])
    if diagnostic and not allow_dirty_diagnostic:
        errors.append("worktree became dirty during capture without diagnostic approval")
    capture_status = "pass" if not errors else "fail"
    manifest: dict[str, Any] = {
        "schema": MOTION_PROVENANCE_SCHEMA,
        "capture_status": capture_status,
        "sport": sport,
        "scenario": scenario,
        "mode": mode,
        "source_commit": commit,
        "head_before": before["head"],
        "head_after": after["head"],
        "worktree_dirty_before": before["dirty"],
        "worktree_dirty_after": after["dirty"],
        "worktree_verified_clean": not diagnostic,
        "diagnostic_only": diagnostic,
        "acceptance_scope": "scripted_headless_smoke",
        "trace_file": trace_path.name,
        "capture_manifest_file": capture_manifest_path.name,
        "capture_manifest": capture_manifest,
        "command": command,
        "errors": errors,
        "artifact_hashes": artifact_hashes,
        "artifacts": artifact_records,
        "derived_assets": derived_records,
        "provenance_gap_codes": ["exact_seed", "reproducible_build_recipe", "applied_sidecar_identity"],
        "provenance_gap_reasons": {
            "exact_seed": "the native capture adapter does not export its simulation seed",
            "reproducible_build_recipe": "compiler command and build flags were not recorded by this capture runner",
            "applied_sidecar_identity": "derived sidecar files are hashed when present, but the adapter does not export which sidecar or fallback was applied",
        },
        "platform": {
            "system": platform.system(), "release": platform.release(),
            "machine": platform.machine(), "python": platform.python_version(),
        },
        "limitations": [
            "short scripted headless capture, not a continuous full match",
            "no continuous unedited video is created by this runner",
            "client acceptance_passed covers only client-owned smoke checks",
            "motion/contact acceptance requires separate analysis and reviewed thresholds",
        ],
    }
    provenance_path.write_text(json.dumps(manifest, indent=2, sort_keys=True, allow_nan=False) + "\n",
                               encoding="utf-8")
    return manifest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    run = subparsers.add_parser("run-native", help="run one fresh native scripted capture")
    run.add_argument("--sport", required=True, choices=sorted(SPORT_DIRECTORIES))
    run.add_argument("--scenario", required=True)
    run.add_argument("--mode", default="default", choices=("default", "fallback", "legacy"))
    run.add_argument("--binary", required=True, type=Path)
    run.add_argument("--model", required=True, action="append", type=Path)
    run.add_argument("--artifact-dir", required=True, type=Path)
    run.add_argument("--trace", type=Path)
    run.add_argument("--provenance", type=Path)
    run.add_argument("--commit", required=True)
    run.add_argument("--allow-dirty-diagnostic", action="store_true")
    run.add_argument("--timeout", type=int, default=180)
    args = parser.parse_args(argv)
    try:
        artifact_dir = args.artifact_dir.resolve()
        trace = args.trace or artifact_dir / f"sync-trace-{args.scenario}-{args.mode}.json"
        provenance = args.provenance or artifact_dir / f"motion-provenance-{args.scenario}-{args.mode}.json"
        manifest = run_native_capture(
            sport=args.sport, scenario=args.scenario, mode=args.mode,
            binary=args.binary, models=args.model, artifact_dir=artifact_dir,
            trace_path=trace, provenance_path=provenance, commit=args.commit,
            allow_dirty_diagnostic=args.allow_dirty_diagnostic, timeout=args.timeout,
        )
    except (OSError, ValueError, TypeError, json.JSONDecodeError) as exc:
        print(f"motion-capture: FAIL: {exc}", file=sys.stderr)
        return 2
    print(json.dumps({"capture_status": manifest["capture_status"],
                      "diagnostic_only": manifest["diagnostic_only"],
                      "sport": manifest["sport"], "scenario": manifest["scenario"],
                      "mode": manifest["mode"], "provenance": str(provenance),
                      "errors": manifest["errors"]}, sort_keys=True))
    return 0 if manifest["capture_status"] == "pass" else 2


if __name__ == "__main__":
    sys.exit(main())
