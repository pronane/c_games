#!/usr/bin/env python3
"""Deliberately-failing fixtures for the Arena FC quality-gate tools (#339).

Each gate is fed a known-bad input and must (a) exit non-zero and (b) print an ``::error``
annotation naming the measure, the value, the base and the commit.  Each is also fed a
known-good input and must exit 0 with no annotation.  A gate that silently passes bad input
is the failure this test exists to catch.  Stdlib only; runs anywhere with Python 3.

    python3 arena-fc/Tools/test_gate_tools.py
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ENV = dict(os.environ, GITHUB_ACTIONS="true", GATE_SHA="fixture0sha00")
results = []


def run(args):
    p = subprocess.run([sys.executable, "-I"] + args, capture_output=True, text=True, env=ENV, cwd=HERE)
    return p.returncode, p.stdout + p.stderr


def expect(name, code, out, should_fail, needles=()):
    errors = [l for l in out.splitlines() if l.startswith("::error")]
    ok = (code != 0) == should_fail and bool(errors) == should_fail
    ok = ok and all(any(n in e for e in errors) for n in needles)
    results.append(ok)
    print("%s  %s  (exit %d, %d annotation(s))" % ("PASS" if ok else "FAIL", name, code, len(errors)))
    if not ok:
        print("    " + "\n    ".join(out.splitlines()[-15:]))


def write(d, name, obj):
    p = os.path.join(d, name)
    json.dump(obj, open(p, "w"))
    return p


def gameplay(goals, finished=1, contact=0.02):
    return {"matches": 64, "per_match_mean": {"goals": goals, "finished": finished},
            "motion_first_minute": {"contact_frame_error": contact}}


def main():
    d = tempfile.mkdtemp(prefix="gatefx_")
    cb = os.path.join(HERE, "compare_benchmarks.py")
    base = write(d, "base.json", gameplay(2.6))
    perf_b = write(d, "pb.json", {"sim_us_per_tick": 100.0})

    # benchmarks: goals collapse far below the FC 25 band (2-5) beyond tolerance 0.64
    code, out = run([cb, "--base-gameplay", base, "--head-gameplay", write(d, "h1.json", gameplay(0.1))])
    expect("benchmarks: gameplay regression is caught", code, out, True,
           ["gameplay fc25: goals", "value=0.1", "base=2.6", "sha=fixture0sha0"])
    # benchmarks: the real-football profile is gated against its own band (2.0-3.5, tolerance 1.8)
    real_b = write(d, "rb.json", dict(gameplay(2.6), profile="real"))
    code, out = run([cb, "--base-gameplay", base, "--head-gameplay", base,
                     "--base-gameplay-real", real_b, "--head-gameplay-real", write(d, "rh.json", dict(gameplay(6.0), profile="real"))])
    expect("benchmarks: real-pace regression is caught", code, out, True,
           ["gameplay real: goals", "value=6", "base=2.6"])
    # benchmarks: must-rule (matches never finish)
    code, out = run([cb, "--base-gameplay", base, "--head-gameplay", write(d, "h2.json", gameplay(2.6, finished=0))])
    expect("benchmarks: must-rule failure is caught", code, out, True, ["every match reaches full time"])
    # benchmarks: 50% slower simulation (limit +10%)
    code, out = run([cb, "--base-perf", perf_b, "--head-perf", write(d, "ph.json", {"sim_us_per_tick": 150.0}),
                     "--base-gameplay", base, "--head-gameplay", base])
    expect("benchmarks: performance slowdown is caught", code, out, True, ["match simulation", "+50.0%"])
    # benchmarks: one slow process on either side is the machine, not the change
    slow = lambda n, *v: [write(d, "%s%d.json" % (n, i), {"motion_us_per_frame_22_players": x}) for i, x in enumerate(v)]
    code, out = run([cb, "--base-perf", *slow("mb", 367, 368, 371), "--head-perf", *slow("mh", 377, 448, 446),
                     "--base-gameplay", base, "--head-gameplay", base])
    expect("benchmarks: slow processes alone pass", code, out, False)
    # benchmarks: 12% slower in every process does not
    code, out = run([cb, "--base-perf", *slow("mb", 367, 448, 371), "--head-perf", *slow("mh", 412, 502, 415),
                     "--base-gameplay", base, "--head-gameplay", base])
    expect("benchmarks: a slowdown in every process is caught", code, out, True, ["motion matching", "+12.3%"])
    # benchmarks: over the 60 fps budget although within 10% of the base
    code, out = run([cb, "--base-perf", *slow("mb", 590, 600, 600), "--head-perf", *slow("mh", 630, 640, 640),
                     "--base-gameplay", base, "--head-gameplay", base])
    expect("benchmarks: going over the 60 fps budget is caught", code, out, True, ["motion matching", "budget"])
    # benchmarks: identical head and base passes
    code, out = run([cb, "--base-gameplay", base, "--head-gameplay", base])
    expect("benchmarks: unchanged head passes", code, out, False)

    # graphics: player triangles halve (tolerance 2%)
    gb = os.path.join(HERE, "graphics_benchmark.py")
    gbase = write(d, "gb.json", {"model": {"player_tris_lod0_median": 44000, "skeleton_joints": 18}})
    code, out = run([gb, "compare", "--base", gbase, "--head",
                     write(d, "gh.json", {"model": {"player_tris_lod0_median": 22000, "skeleton_joints": 18}})])
    expect("graphics: model regression is caught", code, out, True, ["triangles per player", "value=22000", "base=44000"])
    code, out = run([gb, "compare", "--base", gbase, "--head", gbase])
    expect("graphics: unchanged head passes", code, out, False)
    # graphics budgets (#557) fail whatever the base: uncompressed textures blow the GPU memory budget
    over = {"model": {"player_tris_lod0_median": 44000, "texture_gpu_mb": 2090.2, "textures_vram_compressed": 0.0}}
    code, out = run([gb, "compare", "--base", write(d, "gbo.json", over), "--head", write(d, "gho.json", over)])
    expect("graphics: an exceeded budget is caught even when the base exceeds it too", code, out, True,
           ["player texture GPU memory, desktop (MB) budget", "value=2090.2"])
    # desktop room (owner, 14 Dec): more faces may grow the desktop totals up to their max ...
    def faces(n, gpu_each, file_each):
        return {"model": {"player_tris_lod0_median": 44000, "textures_vram_compressed": 1.0, "distinct_faces": n,
                          "texture_gpu_mb": round(n * gpu_each, 1), "texture_gpu_mb_per_face": gpu_each,
                          "models_and_textures_mb": round(n * file_each, 1), "models_and_textures_mb_per_face": file_each}}
    fbase = write(d, "gf15.json", faces(15, 17.4, 6.9))
    code, out = run([gb, "compare", "--base", fbase, "--head", write(d, "gf50.json", faces(50, 17.4, 6.9))])
    expect("graphics: 15 -> 50 faces at the same cost per face passes (desktop totals are capacity)", code, out, False)
    # ... but what one face costs may not creep (+15%), and the totals still have a hard max
    code, out = run([gb, "compare", "--base", fbase, "--head", write(d, "gfbig.json", faces(15, 23.0, 6.9))])
    expect("graphics: a costlier face is caught", code, out, True, ["texture GPU memory per face", "value=23"])
    code, out = run([gb, "compare", "--base", fbase, "--head", write(d, "gf95.json", faces(95, 17.4, 6.9))])
    expect("graphics: desktop GPU texture memory over 1536 MB is caught", code, out, True,
           ["player texture GPU memory, desktop (MB) budget", "value=1653"])
    # web texture memory (owner, 14 Dec): up to +5% per change, never past 64 MB
    wb = write(d, "gw0.json", {"model_web": {"texture_gpu_mb": 6.8}})
    code, out = run([gb, "compare", "--base", wb, "--head", write(d, "gw1.json", {"model_web": {"texture_gpu_mb": 7.0}})])
    expect("graphics: web texture memory +3% (hair shells) passes", code, out, False)
    code, out = run([gb, "compare", "--base", wb, "--head", write(d, "gw2.json", {"model_web": {"texture_gpu_mb": 7.6}})])
    expect("graphics: web texture memory +12% is caught", code, out, True, ["texture GPU memory, web"])
    code, out = run([gb, "compare", "--base", fbase, "--head", write(d, "gf160.json", faces(160, 9.0, 6.9))])
    expect("graphics: desktop player file over 1024 MB is caught", code, out, True,
           ["desktop player file without animation (MB) budget", "value=1104"])

    # asset contracts: an empty project root has no manifest
    empty = os.path.join(d, "emptyroot")
    os.makedirs(empty)
    code, out = run([os.path.join(HERE, "ci_validate_assets.py"), "--root", empty])
    expect("asset contracts: missing manifest is caught", code, out, True, ["asset contracts", "missing clip manifest"])

    n_ok = sum(results)
    print("RESULT: %d passed, %d failed" % (n_ok, len(results) - n_ok))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
