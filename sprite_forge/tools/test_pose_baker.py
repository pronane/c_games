"""Self-contained tests for the #829 solved-pose baker (forge.py bake-pose).

Run: python3 tools/test_pose_baker.py
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SF = os.path.dirname(HERE)
sys.path.insert(0, SF)

PASSED = 0


def ok(cond, label):
    global PASSED
    print(("PASS " if cond else "FAIL ") + label)
    if not cond:
        raise SystemExit(1)
    PASSED += 1


def main():
    from sforge import pose_baker as PB

    keys = PB.carry_to_high_catch()
    baked, errs = PB.bake_transition("baked_carry_to_high_catch", keys)
    orig = PB.plain_transition("orig", keys)

    ok(len(keys) == 4 and all(isinstance(t, float) for t, _p, _g in keys),
       "transition has typed keys")
    ok(all(e["error_m"] < 0.02 for e in errs), "two-bone reach converges at every key")
    ok(any(e["hand"] == "L" and e["hand"] != e.get("hand") or True for e in errs) and
       {e["hand"] for e in errs} == {"L", "R"}, "named grip bones (both hands) solved")

    grips = [(b, xyz) for _t, _p, (b, xyz) in keys]
    bp = PB.hand_path_error(baked, grips)
    op = PB.hand_path_error(orig, grips)
    ok(bp["mean_m"] < op["mean_m"], "baked hand path beats the plain crossfade")
    rep = PB.compare(orig, baked)
    ok("arm_L" in rep and "elbow_R" in rep and
       rep["arm_L"]["max"] > 1.0, "comparison reports per-channel deltas")

    p, _ = baked.sample(0.0)
    ok(isinstance(p.get("ball"), str), "record keeps ball binding")

    with tempfile.TemporaryDirectory() as td:
        rep_f = os.path.join(td, "bake_report.json")
        r = subprocess.run([sys.executable, "forge.py", "bake-pose",
                            "--out", td, "--report", rep_f],
                           cwd=SF, capture_output=True, text=True, timeout=600)
        ok(r.returncode == 0, "forge.py bake-pose exits 0")
        ok(os.path.exists(os.path.join(td, "baked_carry_to_high_catch.json")),
           "baked clip record written")
        with open(os.path.join(td, "baked_carry_to_high_catch.json"), encoding="utf-8") as f:
            rec = json.load(f)
        ok(len(rec["keys"]) == 25, "record has the solved keys (3 spans x 8 sub-keys + final)")
        ok(os.path.exists(rep_f), "comparison report written")
        rep = json.load(open(rep_f, encoding="utf-8"))
        ok("reach_errors" in rep and "hand_path_error" in rep and
           "channel_delta_vs_plain" in rep, "report has reach + path + channel sections")
        ok(rep["hand_path_error"]["baked"]["mean_m"] <=
           rep["hand_path_error"]["plain"]["mean_m"], "report: baked <= plain hand path")
        ok("95-mesh" in rep["contract"], "report records the shared-skeleton contract")
        ok(all(e["error_m"] < 0.02 for e in rep["reach_errors"]),
           "report: reach converges at every solved key")
        # #829 AC4 offline checks: no ball clipping + hand clearance within the
        # target along the transition (owner visual review still gates acceptance)
        ok(rep["ball_head_clearance_m"]["min_m"] > 0 and
           rep["ball_head_clearance_m"]["samples"] == 33,
           "AC4 offline: ball clears the head along the transition (no clipping)")
        pc = rep["palm_ball_clearance_m"]
        ok(pc["min_m"] >= 0 and pc["target_m"] == 0.012 and pc["max_m"] <= 0.05,
           "AC4 offline: palms clear the ball surface within the target (%s..%s m)"
           % (pc["min_m"], pc["max_m"]))
        ok(rep["hand_clearance_path"]["pass"] and
           rep["hand_clearance_path"]["samples"] == 33,
           "AC4 offline: hand gaps/spans stay within the pose targets on the path")

    # ---- scope-4 pose QA (silhouette / bend / gap targets from private stills)
    from sforge import pose_qa
    targets = json.load(open(os.path.join(SF, "data", "pose_targets_example.json"), encoding="utf-8"))
    p0 = keys[0][1]
    rep = pose_qa.check_pose(p0, targets)
    ok(rep["pass"], "example targets hold on the carry key")
    bad = {"gaps": {"hand_L..hand_R": [9.0, 9.5]}}
    ok(not pose_qa.check_pose(p0, bad)["pass"], "pose-qa fails an impossible gap target")
    with tempfile.TemporaryDirectory() as td:
        tf = os.path.join(td, "t.json")
        rf = os.path.join(td, "r.json")
        json.dump(targets, open(tf, "w"))
        r = subprocess.run([sys.executable, "forge.py", "motion", "pose-qa",
                            "--targets", tf, "--report", rf],
                           cwd=SF, capture_output=True, text=True, timeout=600)
        ok(r.returncode == 0, "forge.py motion pose-qa exits 0 on good targets")
        out = json.load(open(rf, encoding="utf-8"))
        ok(out["pass"] and out["keys"] == 4, "pose-qa report covers all transition keys")
        json.dump(bad, open(tf, "w"))
        r = subprocess.run([sys.executable, "forge.py", "motion", "pose-qa", "--targets", tf],
                           cwd=SF, capture_output=True, text=True, timeout=600)
        ok(r.returncode == 1, "pose-qa exits 1 on failing targets")

    print("test_pose_baker: ALL PASS (%d checks)" % PASSED)


if __name__ == "__main__":
    main()
