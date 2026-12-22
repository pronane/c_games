#!/usr/bin/env python3
"""Repeatable three-sport tactical telemetry matrix (#1007).

This orchestrator runs exporters and the shared analyzer as separate processes,
preserves their exit statuses, and writes diagnostic artifacts even on failure.
It is a tactical screening matrix, not an overall gameplay/authenticity verdict.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import filecmp
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from typing import Any, Iterable

from . import native_cflags
from .telemetry import load_trace


ROOT = Path(__file__).resolve().parents[2]
COMMIT_RE = re.compile(r"[0-9a-f]{40}")
NATIVE = {
    "gaelic": ("Gaelic_Football_3d", "SPORT_GAELIC", "libgaelic_sim.a"),
    "hurling": ("Hurling_3d", "SPORT_HURLING", "libhurling_sim.a"),
}
MISSING_OVERALL_REQUIREMENTS = [
    "continuous_video", "motion_contact", "ball_physics", "camera_readability",
    "target_device_performance", "human_review",
]


@dataclass(frozen=True)
class RunSpec:
    sport: str
    scenario: str
    seed: int

    @property
    def id(self) -> str:
        scenario = re.sub(r"[^A-Za-z0-9_.-]+", "-", self.scenario)
        return f"{self.sport}-{scenario}-seed-{self.seed}"


def parse_seed(text: str) -> int:
    try:
        value = int(text, 0)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"invalid seed: {text}") from exc
    if value < 0 or value > 0xFFFFFFFF:
        raise argparse.ArgumentTypeError("seed must be an unsigned 32-bit integer")
    return value


def default_specs(sports: Iterable[str], seeds: list[int] | None = None,
                  scenario: str | None = None, include_human: bool = True) -> list[RunSpec]:
    specs: list[RunSpec] = []
    for sport in sports:
        selected = seeds or ([11, 42, 123, 0x5EED5EED] if sport == "aussie" else [11, 42, 123])
        for seed in selected:
            specs.append(RunSpec(sport, scenario or "open-play", seed))
        if include_human and scenario is None and selected:
            human_scenario = "human-open-play" if sport == "aussie" else "scripted-human"
            specs.append(RunSpec(sport, human_scenario, selected[0]))
    return specs


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def _command(command: list[str], cwd: Path, log: Path, env: dict[str, str] | None = None,
             timeout: int = 1800) -> int:
    """Run without a shell and retain the complete combined log."""
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open("w", encoding="utf-8") as stream:
        stream.write("$ " + " ".join(command) + "\n")
        stream.flush()
        try:
            completed = subprocess.run(command, cwd=cwd, env=env, stdout=stream,
                                       stderr=subprocess.STDOUT, timeout=timeout, check=False)
            return completed.returncode
        except subprocess.TimeoutExpired:
            stream.write(f"\nTIMEOUT after {timeout} seconds\n")
            return 124
        except OSError as exc:
            stream.write(f"\nOS ERROR: {exc}\n")
            return 127


def _git_head() -> str:
    result = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, check=False,
                            capture_output=True, text=True)
    return result.stdout.strip() if result.returncode == 0 else ""


def _worktree_dirty() -> bool:
    result = subprocess.run(["git", "status", "--porcelain=v1", "--untracked-files=all"],
                            cwd=ROOT, check=False, capture_output=True, text=True)
    return result.returncode != 0 or bool(result.stdout)


def _environment() -> dict[str, str]:
    env = os.environ.copy()
    env["PYTHONPATH"] = str(ROOT) + (os.pathsep + env["PYTHONPATH"] if env.get("PYTHONPATH") else "")
    env["ELECTRON_SKIP_BINARY_DOWNLOAD"] = "1"
    return env


def _build_native(sport: str, out: Path, commit: str, allow_dirty: bool,
                  skip_build: bool) -> tuple[Path | None, list[dict[str, Any]]]:
    directory, macro, library = NATIVE[sport]
    source_dir = ROOT / directory
    binary = out / "bin" / f"{sport}-telemetry-runner"
    records: list[dict[str, Any]] = []
    if skip_build:
        if binary.is_file():
            return binary, records
        return None, [{"stage": "build", "sport": sport, "returncode": 127,
                       "error": f"skip-build requested but {binary} is absent"}]
    binary.parent.mkdir(parents=True, exist_ok=True)
    query_command = native_cflags.flag_command(source_dir)
    try:
        cflags = native_cflags.strict_sim_cflags(source_dir)
    except RuntimeError as exc:
        return None, [{"stage": "build-flags", "sport": sport, "returncode": 127,
                       "command": query_command, "error": str(exc)}]
    records.append({"stage": "build-flags", "sport": sport, "returncode": 0,
                    "command": query_command, "sim_cflags": cflags})
    commands = [
        ["make", "-B", "-C", str(source_dir), "CC=gcc",
         native_cflags.sim_cflags_assignment(cflags), "sim-lib"],
        ["gcc", *cflags, f"-D{macro}", f"-I{source_dir / 'src'}",
         f"-I{ROOT / 'shared/gaa'}", f"-I{ROOT / 'shared/sports_core'}",
         f"-I{ROOT / 'shared/arena_motion'}", f"-I{ROOT / 'shared/netplay/c'}",
         str(ROOT / "shared/gameplay_acceptance/c_telemetry_runner.c"),
         str(source_dir / "build" / library), "-lm", "-o", str(binary)],
    ]
    for index, command in enumerate(commands):
        log = out / "logs" / f"{sport}-build-{index}.log"
        returncode = _command(command, ROOT, log, _environment())
        records.append({"stage": "build", "sport": sport, "returncode": returncode,
                        "command": command, "log": str(log)})
        if returncode != 0:
            return None, records
    return binary, records


def _analyze(spec: RunSpec, trace: Path, report: Path, out: Path, commit: str,
             baseline: Path | None) -> tuple[int, dict[str, Any] | None, str | None]:
    try:
        report.unlink(missing_ok=True)
    except OSError as exc:
        return 127, None, f"cannot remove stale analyzer report: {exc}"
    command = [sys.executable, "-m", "shared.gameplay_acceptance.cli", str(trace),
               "--commit", commit, "--out", str(report)]
    if baseline is not None:
        command.extend(["--baseline", str(baseline)])
    log = out / "logs" / f"{spec.id}-analyzer.log"
    returncode = _command(command, ROOT, log, _environment(), timeout=300)
    if not report.is_file():
        return returncode, None, f"analyzer produced no report (exit {returncode}); see {log}"
    try:
        value = json.loads(report.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return returncode, None, f"analyzer report is invalid JSON: {exc}"
    if not isinstance(value, dict) or not isinstance(value.get("tactical_gate"), dict):
        return returncode, None, "analyzer report lacks tactical_gate"
    tactical = value["tactical_gate"].get("status")
    if tactical not in ("pass", "incomplete", "fail"):
        return returncode, None, f"analyzer report has invalid tactical status {tactical!r}"
    comparison = value.get("baseline_comparison")
    comparison_pass = isinstance(comparison, dict) and comparison.get("status") == "pass"
    expected = 0 if tactical == "pass" and (baseline is None or comparison_pass) else 2
    if returncode not in (0, 2) or returncode != expected:
        return returncode, value, (f"analyzer exit {returncode} disagrees with report "
                                   f"tactical={tactical}, baseline={baseline is not None}; see {log}")
    return returncode, value, None


def _repeatability_record(spec: RunSpec, out: Path, first: Path, second: Path,
                          first_hashes: Path | None = None, second_hashes: Path | None = None,
                          disabled_hashes: Path | None = None,
                          disabled_trace: Path | None = None,
                          aussie_metadata: dict[str, Any] | None = None) -> tuple[dict[str, Any], list[str]]:
    errors: list[str] = []
    result: dict[str, Any] = {"captured_runs": 2}
    if not first.is_file() or not second.is_file():
        errors.append("one or both captured traces are missing")
        result["captured_traces_identical"] = False
    else:
        identical = filecmp.cmp(first, second, shallow=False)
        result["captured_traces_identical"] = identical
        result["captured_trace_sha256"] = sha256_file(first)
        result["second_trace_sha256"] = sha256_file(second)
        if not identical:
            errors.append("captured traces are not byte-identical")
    if first_hashes is not None or second_hashes is not None:
        if first_hashes is None or second_hashes is None or not first_hashes.is_file() or not second_hashes.is_file():
            errors.append("native per-tick hash streams are missing")
            result["per_tick_state_hashes_equal"] = False
        else:
            equal = filecmp.cmp(first_hashes, second_hashes, shallow=False)
            result["per_tick_state_hashes_equal"] = equal
            with first_hashes.open(encoding="utf-8") as hash_stream:
                result["compared_hash_count"] = sum(1 for _ in hash_stream)
            if not equal:
                errors.append("repeated native per-tick state hashes differ")
    if disabled_hashes is not None or disabled_trace is not None:
        if (first_hashes is None or disabled_hashes is None or disabled_trace is None
                or not first_hashes.is_file() or not disabled_hashes.is_file()
                or not disabled_trace.is_file()):
            errors.append("observation-disabled native hash stream or trace is missing")
            result["observation_disabled_hashes_equal"] = False
            result["observation_disabled_configuration_verified"] = False
        else:
            equal = filecmp.cmp(first_hashes, disabled_hashes, shallow=False)
            result["observation_disabled_hashes_equal"] = equal
            if not equal:
                errors.append("observation-enabled/disabled native state hashes differ")
            try:
                disabled = load_trace(disabled_trace)
                header = disabled.header
                configuration = header.get("configuration", {})
                audit = header.get("ownership_audit", {})
                disabled_ok = (not disabled.errors
                               and configuration.get("observations_enabled") is False
                               and audit.get("coverage") == "observations_disabled"
                               and audit.get("decision_multiplicity_status") == "not_measured"
                               and all(audit.get(field, 0) == 0 for field in (
                                   "early_return_owner_samples", "pending_observation_samples",
                                   "invalid_observation_status_samples")))
                for frame in disabled.frames:
                    for player in frame.get("players", []):
                        if not player.get("active"):
                            continue
                        if (player.get("movement_owners") or player.get("physics_owners")
                                or player.get("decision_count") != 0
                                or player.get("duplicate_decision_observations") != 0
                                or player.get("intent") != "unknown"
                                or player.get("target_status") != "missing"
                                or player.get("movement_observation_status") != "disabled"
                                or player.get("movement_observation_reason") !=
                                "tactical observations disabled"):
                            disabled_ok = False
                result["observation_disabled_configuration_verified"] = disabled_ok
                if disabled.errors:
                    errors.append("observation-disabled trace schema validation failed: "
                                  + "; ".join(error["message"] for error in disabled.errors[:5]))
                elif not disabled_ok:
                    errors.append("observation-disabled trace contains enabled or stale observations")
            except (OSError, ValueError, IndexError, AttributeError, TypeError) as exc:
                result["observation_disabled_configuration_verified"] = False
                errors.append(f"observation-disabled trace is invalid: {exc}")
    if aussie_metadata is not None:
        repeat = aussie_metadata.get("repeatability")
        result["aussie_exporter"] = repeat
        if not isinstance(repeat, dict):
            errors.append("Aussie exporter metadata lacks repeatability")
        else:
            for field in ("captured_traces_identical", "per_tick_state_hashes_equal_to_uncaptured",
                          "final_state_exactly_equal_to_uncaptured"):
                result[field] = repeat.get(field) is True
                if repeat.get(field) is not True:
                    errors.append(f"Aussie repeatability check failed: {field}")
    result["state_hash_note"] = ("native game_state_hash is the existing fixed-step diagnostic hash; "
                                 "Aussie uses hashMatchState over authoritative MatchState JSON")
    return result, [f"{spec.id}: {error}" for error in errors]


def _run_native(spec: RunSpec, binary: Path, out: Path, commit: str, allow_dirty: bool,
                ticks: int, sample_every: int, baseline_dir: Path | None) -> dict[str, Any]:
    first = out / f"{spec.id}.jsonl"
    second = out / f"{spec.id}.repeat.jsonl"
    disabled = out / f"{spec.id}.observations-disabled.jsonl"
    first_hashes = out / f"{spec.id}.hashes"
    second_hashes = out / f"{spec.id}.repeat.hashes"
    disabled_hashes = out / f"{spec.id}.observations-disabled.hashes"
    base = [str(binary), "--seed", str(spec.seed), "--ticks", str(ticks), "--hz", "30",
            "--sample-every", str(sample_every), "--scenario", spec.scenario,
            "--commit", commit]
    if allow_dirty:
        base.append("--allow-dirty-diagnostic")
    record: dict[str, Any] = {"id": spec.id, "sport": spec.sport, "scenario": spec.scenario,
                              "seed": spec.seed, "trace": str(first), "report": str(out / f"{spec.id}.report.json"),
                              "exporter_returncodes": [], "infrastructure_errors": []}
    commands = [(base + ["--out", str(first), "--hash-out", str(first_hashes)],
                 out / "logs" / f"{spec.id}-export-1.log"),
                (base + ["--out", str(second), "--hash-out", str(second_hashes)],
                 out / "logs" / f"{spec.id}-export-2.log"),
                (base + ["--out", str(disabled), "--hash-out", str(disabled_hashes),
                         "--disable-observations"], out / "logs" / f"{spec.id}-export-disabled.log")]
    for command, log in commands:
        returncode = _command(command, ROOT, log, _environment(), timeout=600)
        record["exporter_returncodes"].append(returncode)
        if returncode != 0:
            record["infrastructure_errors"].append(f"exporter exit {returncode}; see {log}")
            break
    repeat, repeat_errors = _repeatability_record(spec, out, first, second, first_hashes,
                                                  second_hashes, disabled_hashes, disabled)
    record["repeatability"] = repeat
    record["infrastructure_errors"].extend(repeat_errors)
    baseline = baseline_dir / f"{spec.id}.report.json" if baseline_dir else None
    if baseline_dir and not baseline.is_file():
        record["infrastructure_errors"].append(f"pinned baseline report is missing: {baseline}")
        baseline = None
    if record["exporter_returncodes"][:1] != [0]:
        record["infrastructure_errors"].append("first exporter did not complete")
    if first.is_file() and record["exporter_returncodes"][:1] == [0]:
        analyzer_exit, report, error = _analyze(spec, first, Path(record["report"]), out, commit, baseline)
        record["analyzer_returncode"] = analyzer_exit
        record["report_data"] = report
        if error:
            record["infrastructure_errors"].append(error)
    return record


def _run_aussie(spec: RunSpec, out: Path, commit: str, allow_dirty: bool,
                ticks: int, sample_every: int, baseline_dir: Path | None) -> dict[str, Any]:
    app = ROOT / "aussies_rules_3d"
    first = out / f"{spec.id}.jsonl"
    second = out / f"{spec.id}.repeat.jsonl"
    first_meta = out / f"{spec.id}.meta.json"
    second_meta = out / f"{spec.id}.repeat.meta.json"
    base = ["node", "tools/tactical_telemetry.mjs", "--seed", str(spec.seed),
            "--ticks", str(ticks), "--sample-every", str(sample_every),
            "--scenario", spec.scenario, "--commit", commit]
    if allow_dirty:
        base.append("--allow-dirty-diagnostic")
    record: dict[str, Any] = {"id": spec.id, "sport": spec.sport, "scenario": spec.scenario,
                              "seed": spec.seed, "trace": str(first), "report": str(out / f"{spec.id}.report.json"),
                              "exporter_returncodes": [], "infrastructure_errors": []}
    metadata: dict[str, Any] | None = None
    for index, (trace, meta) in enumerate(((first, first_meta), (second, second_meta)), start=1):
        command = base + ["--out", str(trace), "--meta-out", str(meta)]
        log = out / "logs" / f"{spec.id}-export-{index}.log"
        returncode = _command(command, app, log, _environment(), timeout=1200)
        record["exporter_returncodes"].append(returncode)
        if returncode != 0:
            record["infrastructure_errors"].append(f"exporter exit {returncode}; see {log}")
            break
        if index == 1:
            try:
                metadata = json.loads(meta.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError) as exc:
                record["infrastructure_errors"].append(f"Aussie metadata is invalid: {exc}")
    repeat, repeat_errors = _repeatability_record(spec, out, first, second,
                                                  aussie_metadata=metadata)
    record["repeatability"] = repeat
    record["infrastructure_errors"].extend(repeat_errors)
    baseline = baseline_dir / f"{spec.id}.report.json" if baseline_dir else None
    if baseline_dir and not baseline.is_file():
        record["infrastructure_errors"].append(f"pinned baseline report is missing: {baseline}")
        baseline = None
    if first.is_file() and record["exporter_returncodes"][:1] == [0]:
        analyzer_exit, report, error = _analyze(spec, first, Path(record["report"]), out, commit, baseline)
        record["analyzer_returncode"] = analyzer_exit
        record["report_data"] = report
        if error:
            record["infrastructure_errors"].append(error)
    return record


def summarize(runs: list[dict[str, Any]], baseline_required: bool) -> dict[str, Any]:
    """Pure aggregation, separately reporting tactical and overall layers."""
    public_runs: list[dict[str, Any]] = []
    infrastructure: list[str] = []
    repeatability: list[str] = []
    baseline_failures: list[str] = []
    tactical_statuses: list[str] = []
    for run in runs:
        public = {key: value for key, value in run.items() if key != "report_data"}
        report = run.get("report_data")
        tactical = report.get("tactical_gate", {}).get("status") if isinstance(report, dict) else None
        overall = report.get("overall_acceptance", {}) if isinstance(report, dict) else {}
        comparison = report.get("baseline_comparison") if isinstance(report, dict) else None
        errors = list(run.get("infrastructure_errors", []))
        infrastructure.extend(f"{run['id']}: {error}" for error in errors)
        repeat = run.get("repeatability", {})
        repeat_bad = any(value is False for key, value in repeat.items()
                         if key.endswith("identical") or key.endswith("equal") or key.endswith("equal_to_uncaptured"))
        if repeat_bad:
            repeatability.append(run["id"])
        if baseline_required and (not isinstance(comparison, dict) or comparison.get("status") != "pass"):
            baseline_failures.append(run["id"])
        if errors or repeat_bad or tactical == "fail":
            run_status = "fail"
        elif tactical == "pass" and (not baseline_required or
                                      (isinstance(comparison, dict) and comparison.get("status") == "pass")):
            run_status = "pass"
        else:
            run_status = "incomplete"
        public["tactical_status"] = tactical or "unmeasurable"
        public["run_status"] = run_status
        public["overall_acceptance_status"] = overall.get("status", "unmeasurable") if isinstance(overall, dict) else "unmeasurable"
        public["baseline_comparison_status"] = comparison.get("status") if isinstance(comparison, dict) else "not_run"
        tactical_statuses.append(tactical or "unmeasurable")
        public_runs.append(public)
    if not runs:
        infrastructure.append("matrix contained no runs")
    if infrastructure or repeatability or baseline_failures or "fail" in tactical_statuses or not runs:
        screening = "fail"
    elif any(status != "pass" for status in tactical_statuses):
        screening = "incomplete"
    else:
        screening = "pass"
    # Even an all-pass tactical matrix cannot supply video/device/human layers.
    overall_status = "failed" if screening == "fail" else "incomplete"
    missing = list(MISSING_OVERALL_REQUIREMENTS)
    if not baseline_required:
        missing.append("pinned_baseline_comparison")
    return {
        "schema": "arena-tactical-matrix-v1",
        "scope": "deterministic_tactical_screening_only_not_overall_acceptance",
        "status": screening,
        "exit_meaning": "process status covers tactical screening/infrastructure only; overall acceptance is reported separately",
        "tactical_screening": {
            "status": screening,
            "run_count": len(runs),
            "statuses": tactical_statuses,
            "infrastructure_failures": infrastructure,
            "repeatability_failures": repeatability,
            "baseline_failures": baseline_failures,
        },
        "overall_acceptance": {
            "status": overall_status,
            "accepted": False,
            "missing_requirements": missing,
            "note": "No video, motion/contact, physics, camera, named-device, or human evidence is supplied by this matrix.",
        },
        "runs": public_runs,
    }


def _write_json(path: Path, value: Any) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, indent=2, sort_keys=True, allow_nan=False) + "\n", encoding="utf-8")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="Artifact directory (prefer outside the worktree)")
    parser.add_argument("--commit", default=None, help="Exact 40-character source SHA; defaults to HEAD")
    parser.add_argument("--allow-dirty-diagnostic", action="store_true")
    parser.add_argument("--sports", nargs="+", choices=("gaelic", "hurling", "aussie"),
                        default=["gaelic", "hurling", "aussie"])
    parser.add_argument("--seeds", nargs="+", type=parse_seed)
    parser.add_argument("--scenario", help="Run one scenario instead of the default open-play plus human case")
    parser.add_argument("--no-human", action="store_true", help="Omit the default scripted-human case")
    parser.add_argument("--ticks", type=int, default=1350, help="Native ticks per run")
    parser.add_argument("--sample-every", type=int, default=15)
    parser.add_argument("--aussie-ticks", type=int, default=3600)
    parser.add_argument("--aussie-sample-every", type=int, default=30)
    parser.add_argument("--baseline-dir", type=Path, help="Directory of pinned <run-id>.report.json files")
    parser.add_argument("--skip-build", action="store_true", help="Reuse binaries already in OUT/bin")
    args = parser.parse_args(argv)
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    commit = args.commit or _git_head()
    runs: list[dict[str, Any]] = []
    build_records: list[dict[str, Any]] = []
    early_errors: list[str] = []
    if not COMMIT_RE.fullmatch(commit):
        early_errors.append("--commit must be an exact lowercase 40-character SHA")
    elif commit != _git_head():
        early_errors.append(f"--commit {commit} does not match HEAD {_git_head()}")
    if _worktree_dirty() and not args.allow_dirty_diagnostic:
        early_errors.append("worktree is dirty; use --allow-dirty-diagnostic for non-acceptance diagnostics")
    if args.ticks <= 0 or args.sample_every <= 0 or args.sample_every > args.ticks:
        early_errors.append("native ticks/sample-every must be positive and sample-every <= ticks")
    if args.aussie_ticks <= 0 or args.aussie_sample_every <= 0 or args.aussie_sample_every > args.aussie_ticks:
        early_errors.append("Aussie ticks/sample-every must be positive and sample-every <= ticks")
    specs = default_specs(args.sports, args.seeds, args.scenario, not args.no_human)
    binaries: dict[str, Path] = {}
    if not early_errors:
        for sport in ("gaelic", "hurling"):
            if sport not in args.sports:
                continue
            binary, records = _build_native(sport, out, commit, args.allow_dirty_diagnostic, args.skip_build)
            build_records.extend(records)
            if binary is not None:
                binaries[sport] = binary
            else:
                early_errors.append(f"{sport} native build failed")
        for spec in specs:
            if spec.sport in NATIVE:
                binary = binaries.get(spec.sport)
                if binary is None:
                    runs.append({"id": spec.id, "sport": spec.sport, "scenario": spec.scenario,
                                 "seed": spec.seed, "infrastructure_errors": ["native runner unavailable"],
                                 "exporter_returncodes": [], "repeatability": {}})
                    continue
                runs.append(_run_native(spec, binary, out, commit, args.allow_dirty_diagnostic,
                                        args.ticks, args.sample_every, args.baseline_dir))
            else:
                runs.append(_run_aussie(spec, out, commit, args.allow_dirty_diagnostic,
                                        args.aussie_ticks, args.aussie_sample_every, args.baseline_dir))
    else:
        for spec in specs:
            runs.append({"id": spec.id, "sport": spec.sport, "scenario": spec.scenario,
                         "seed": spec.seed, "infrastructure_errors": early_errors,
                         "exporter_returncodes": [], "repeatability": {}})
    summary = summarize(runs, args.baseline_dir is not None)
    summary["source"] = {"commit": commit, "head": _git_head(), "worktree_dirty": _worktree_dirty(),
                         "diagnostic_only": args.allow_dirty_diagnostic and _worktree_dirty()}
    summary["configuration"] = {"sports": args.sports, "seeds": args.seeds,
                                "scenario": args.scenario, "include_human": not args.no_human,
                                "native_ticks": args.ticks, "native_sample_every": args.sample_every,
                                "aussie_ticks": args.aussie_ticks,
                                "aussie_sample_every": args.aussie_sample_every,
                                "baseline_dir": str(args.baseline_dir) if args.baseline_dir else None}
    summary["builds"] = build_records
    if early_errors:
        summary["status"] = "fail"
        summary["tactical_screening"]["status"] = "fail"
        summary["tactical_screening"]["infrastructure_failures"].extend(early_errors)
        summary["overall_acceptance"]["status"] = "failed"
    matrix_path = out / "matrix.json"
    _write_json(matrix_path, summary)
    artifacts = []
    for path in sorted(out.rglob("*")):
        if path.is_file() and path.name not in ("matrix.json", "artifact-manifest.json"):
            artifacts.append({"path": str(path.relative_to(out)), "bytes": path.stat().st_size,
                              "sha256": sha256_file(path)})
    manifest = {"schema": "arena-tactical-artifact-manifest-v1", "source_commit": commit,
                "artifacts": artifacts, "matrix": {"path": "matrix.json", "sha256": sha256_file(matrix_path),
                                                    "bytes": matrix_path.stat().st_size}}
    _write_json(out / "artifact-manifest.json", manifest)
    print(json.dumps({"status": summary["status"], "overall_acceptance": summary["overall_acceptance"]["status"],
                      "runs": len(runs), "out": str(out), "matrix": str(matrix_path)}, sort_keys=True))
    # Exit status is for the tactical/infrastructure matrix only.  Missing
    # video/device/human layers keep overall_acceptance incomplete, not a
    # fabricated tactical failure or a fabricated overall pass.
    return 0 if summary["status"] == "pass" else 2


if __name__ == "__main__":
    sys.exit(main())
