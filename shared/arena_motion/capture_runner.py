#!/usr/bin/env python3
"""Reusable opt-in real-input capture orchestrator for Arena Motion clients.

Runs a client adapter command across requested modes (e.g., default, fallback),
records deterministic logs and artifact manifests, and writes a capture summary JSON.
Scenario inputs and acceptance criteria remain strictly client-owned.
"""
import argparse
import json
import os
import subprocess
import sys
import time


def run_capture_job(client, scenario, mode, cmd, artifact_dir, trace_path=None, env_overrides=None, timeout=180, cwd=None):
    os.makedirs(artifact_dir, exist_ok=True)
    log_path = os.path.join(artifact_dir, f"{scenario}-{mode}.log")
    env = os.environ.copy()
    if env_overrides:
        env.update(env_overrides)
    t0 = time.monotonic()
    errors = []
    timed_out = False
    try:
        proc = subprocess.run(cmd, env=env, cwd=cwd, capture_output=True, text=True, timeout=timeout)
        returncode, stdout, stderr = proc.returncode, proc.stdout, proc.stderr
    except subprocess.TimeoutExpired as exc:
        timed_out = True
        returncode = 124
        def text(value):
            return value.decode("utf-8", errors="replace") if isinstance(value, bytes) else (value or "")
        stdout, stderr = text(exc.stdout), text(exc.stderr)
        errors.append(f"capture timed out after {timeout}s")
    except OSError as exc:
        returncode, stdout, stderr = 127, "", str(exc)
        errors.append(f"capture could not start: {exc}")
    elapsed_s = round(time.monotonic() - t0, 4)
    with open(log_path, "w") as lf:
        lf.write(stdout)
        if stderr:
            lf.write("\n--- STDERR ---\n")
            lf.write(stderr)

    manifest_path = os.path.join(artifact_dir, "capture_manifest.json")
    manifest = None
    if os.path.isfile(manifest_path):
        try:
            with open(manifest_path) as mf:
                manifest = json.load(mf)
            if not isinstance(manifest, dict) or manifest.get("acceptance_passed") is not True:
                errors.append("capture manifest did not explicitly pass acceptance")
        except (OSError, ValueError) as exc:
            errors.append(f"invalid capture manifest: {exc}")

    trace_exists = bool(trace_path and os.path.isfile(trace_path) and os.path.getsize(trace_path) > 0)
    if trace_path and not trace_exists:
        errors.append("requested trace missing or empty")
    return {
        "client": client,
        "scenario": scenario,
        "mode": mode,
        "returncode": returncode,
        "timed_out": timed_out,
        "errors": errors,
        "elapsed_s": elapsed_s,
        "log_path": log_path,
        "manifest_path": manifest_path if manifest is not None else "",
        "manifest": manifest,
        "trace_path": trace_path if trace_exists else "",
        "passed": returncode == 0 and not errors,
    }


def write_capture_summary(out_path, results):
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    summary = {
        "schema_version": "am-capture-summary-v1",
        "all_passed": all(r["passed"] for r in results),
        "runs": results,
    }
    with open(out_path, "w") as f:
        json.dump(summary, f, indent=2)
    return summary


def main():
    ap = argparse.ArgumentParser(description="Run opt-in Arena Motion real-input capture adapter.")
    ap.add_argument("--client", required=True)
    ap.add_argument("--scenario", required=True)
    ap.add_argument("--mode", default="default")
    ap.add_argument("--artifact-dir", required=True)
    ap.add_argument("--trace-path", default="")
    ap.add_argument("--summary-out", default="")
    ap.add_argument("--cwd", default="")
    ap.add_argument("cmd", nargs=argparse.REMAINDER)
    args = ap.parse_args()
    cmd = list(args.cmd)
    if cmd and cmd[0] == "--":
        cmd = cmd[1:]
    if not cmd:
        ap.error("Provide client adapter command after --")
    res = run_capture_job(args.client, args.scenario, args.mode, cmd, args.artifact_dir,
                          trace_path=args.trace_path or None, cwd=args.cwd or None)
    if args.summary_out:
        write_capture_summary(args.summary_out, [res])
    print(json.dumps({"client": res["client"], "scenario": res["scenario"], "mode": res["mode"],
                      "passed": res["passed"], "trace_path": res["trace_path"]}))
    sys.exit(0 if res["passed"] else 1)


if __name__ == "__main__":
    main()
