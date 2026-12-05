#!/usr/bin/env python3
"""Unit and end-to-end smoke tests for shared/arena_motion/capture_runner.py (#622)."""
from __future__ import annotations

import json
import os
from contextlib import nullcontext
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "shared" / "arena_motion"))

import capture_runner  # noqa: E402
import trace_validator  # noqa: E402


def test_capture_runner_mock_job_and_summary() -> None:
    with TemporaryDirectory() as tmp:
        art = Path(tmp) / "art"
        trace = Path(tmp) / "trace.json"
        summary = Path(tmp) / "capture_summary.json"
        script = (
            "import json, os, sys; "
            "os.makedirs(sys.argv[1], exist_ok=True); "
            "open(os.path.join(sys.argv[1], 'capture_manifest.json'), 'w').write(json.dumps({'acceptance_passed': True})); "
            "open(sys.argv[2], 'w').write('{}')"
        )
        res = capture_runner.run_capture_job(
            client="mock_client",
            scenario="demo",
            mode="default",
            cmd=[sys.executable, "-c", script, str(art), str(trace)],
            artifact_dir=str(art),
            trace_path=str(trace),
        )
        assert res["passed"] is True
        assert res["manifest"]["acceptance_passed"] is True
        assert Path(res["log_path"]).is_file()
        assert res["trace_path"] == str(trace)
        out = capture_runner.write_capture_summary(str(summary), [res])
        assert out["schema_version"] == "am-capture-summary-v1"
        assert out["all_passed"] is True


def test_end_to_end_gaelic_and_hurling_smoke() -> None:
    gf_bin = REPO_ROOT / "Gaelic_Football_3d" / "motion_headless"
    hur_bin = REPO_ROOT / "Hurling_3d" / "motion_headless"
    if not gf_bin.is_file() or not hur_bin.is_file():
        if os.environ.get("AM_CAPTURE_REQUIRE_LIVE") == "1":
            raise AssertionError("Live capture smoke requires both motion_headless binaries")
        print("Skipping live C smoke (motion_headless binaries not built yet)")
        return

    jobs = [
        ("gaelic_football", "moving_bounce", "default", REPO_ROOT / "Gaelic_Football_3d",
         ["./motion_headless", "--capture-harness", "--model", "assets/models/gaelic_player.glb",
          "--scenario", "moving_bounce", "--mode", "default"]),
        ("gaelic_football", "moving_bounce", "fallback", REPO_ROOT / "Gaelic_Football_3d",
         ["./motion_headless", "--capture-harness", "--model", "assets/models/gaelic_player.glb",
          "--scenario", "moving_bounce", "--mode", "fallback"]),
        ("hurling", "solo_carry", "default", REPO_ROOT / "Hurling_3d",
         ["./motion_headless", "--capture-harness", "--model", "assets/hurler_squad.glb",
          "--scenario", "solo_carry", "--mode", "default"]),
        ("hurling", "solo_carry", "fallback", REPO_ROOT / "Hurling_3d",
         ["./motion_headless", "--capture-harness", "--model", "assets/hurler_home.glb",
          "--scenario", "solo_carry", "--mode", "fallback"]),
    ]

    output = os.environ.get("AM_CAPTURE_TEST_OUTPUT")
    if output:
        Path(output).mkdir(parents=True, exist_ok=True)
        if any(Path(output).iterdir()):
            raise AssertionError("Capture smoke output directory must be fresh")
    with (nullcontext(output) if output else TemporaryDirectory()) as tmp:
        runs = []
        for client, scenario, mode, cwd, base_cmd in jobs:
            art = Path(tmp) / f"{client}_{scenario}_{mode}"
            trace = Path(tmp) / f"{client}_{scenario}_{mode}.json"
            cmd = base_cmd + ["--trace", str(trace), "--artifacts", str(art)]
            res = capture_runner.run_capture_job(
                client=client, scenario=scenario, mode=mode, cmd=cmd,
                artifact_dir=str(art), trace_path=str(trace), cwd=str(cwd),
            )
            assert res["passed"] is True, f"{client}/{scenario}/{mode} failed: {res}"
            rep = trace_validator.validate_file(str(trace), str(Path(tmp) / f"report_{client}_{mode}.json"))
            assert rep["valid"] is True, f"Trace invalid for {client}/{mode}: {rep['errors']}"
            assert rep["mode"] == mode
            runs.append(res)

        summary = capture_runner.write_capture_summary(str(Path(tmp) / "capture_summary.json"), runs)
        assert summary["all_passed"] is True
        assert len(summary["runs"]) == 4


if __name__ == "__main__":
    test_capture_runner_mock_job_and_summary()
    test_end_to_end_gaelic_and_hurling_smoke()
    print("Shared capture_harness tests passed.")
