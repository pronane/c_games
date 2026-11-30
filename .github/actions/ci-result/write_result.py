"""Writes $RUNNER_TEMP/ci-result/<check>.json for the ci-result action (standard library only)."""
import glob
import json
import os
import time

env = os.environ
check = env["CHECK"]
status = env.get("STATUS", "")
result = {
    "schema": 1,
    "check": check,
    "workflow": env.get("WORKFLOW", ""),
    "job": env.get("JOB", ""),
    "status": status,
    "pass": status == "success",
    "sha": env.get("SHA", ""),
    "ref": env.get("REF", ""),
    "event": env.get("EVENT", ""),
    "run_id": int(env.get("RUN_ID", "0") or 0),
    "run_attempt": int(env.get("RUN_ATTEMPT", "1") or 1),
    "run_url": f"{env.get('GITHUB_SERVER_URL', 'https://github.com')}/{env.get('GITHUB_REPOSITORY', '')}/actions/runs/{env.get('RUN_ID', '')}",
    "finished_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
    "metrics": {},
    "metrics_files": [],
    "evidence_artifacts": env.get("EVIDENCE", "").split(),
}


def flatten(prefix, value, out, depth=0):
    """Numbers, booleans and short strings, two levels deep: enough to read a result at a glance."""
    if isinstance(value, bool) or isinstance(value, (int, float)):
        out[prefix] = value
    elif isinstance(value, str) and len(value) <= 80:
        out[prefix] = value
    elif isinstance(value, dict) and depth < 2:
        for k, v in value.items():
            flatten(f"{prefix}.{k}" if prefix else str(k), v, out, depth + 1)


for pattern in env.get("METRICS", "").split():
    for path in sorted(glob.glob(pattern)):
        try:
            with open(path) as f:
                data = json.load(f)
        except (OSError, ValueError) as e:
            result["metrics_files"].append({"path": path, "error": str(e)[:200]})
            continue
        result["metrics_files"].append({"path": path})
        stem = os.path.splitext(os.path.basename(path))[0]
        flat = {}
        flatten("", data, flat)
        for k, v in list(flat.items())[:60]:
            result["metrics"][f"{stem}.{k}"] = v
    if not glob.glob(pattern):
        result["metrics_files"].append({"path": pattern, "error": "missing"})

log = env.get("LOG", "")
if log:
    try:
        with open(log, errors="replace") as f:
            result["log_tail"] = [line.rstrip("\n")[:300] for line in f.readlines()[-40:]]
    except OSError as e:
        result["log_tail"] = [f"(log {log} unreadable: {e})"]

out_dir = os.path.join(env.get("RUNNER_TEMP", "/tmp"), "ci-result")
os.makedirs(out_dir, exist_ok=True)
with open(os.path.join(out_dir, f"{check}.json"), "w") as f:
    json.dump(result, f, indent=1)
print(f"ci-result {check}: {status} ({len(result['metrics'])} metrics)")
