#!/usr/bin/env python3
"""#829 sport profiles: one fit machinery, per-sport sockets + QA.

The hurling profile fits onto the hurling rig (18 joints, idle/jog/strike
clips) and declares helmet / hurley / hurley_grip / ball_carry sockets. QA
acceptance: skin-to-bone distance ratio on the idle/run/strike clips stays
within the gaelic-fit thresholds (median ~1.00, p95 <= 1.05).

Runs from repo root or sprite_forge/: `python3 sprite_forge/tools/test_sport_profiles.py`.
"""
import json
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(HERE)
FIXTURE = os.path.join(HERE, "testdata", "gaelic_fit_humanoid.obj")
FORGE = os.path.join(HERE, "forge.py")
sys.path.insert(0, HERE)
from sforge.sport_profiles import PROFILES, QA_TARGET, resolve  # noqa: E402
from sforge.gaelic_fit import write_obj  # noqa: E402

FAILS = []


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("  FAIL", msg)
    else:
        print("  ok  ", msg)


def run(cwd, *args):
    p = subprocess.run([sys.executable, FORGE, "gaelic-fit", *args],
                       capture_output=True, text=True, cwd=cwd)
    return p.returncode, p.stdout + p.stderr


def smooth_humanoid(path):
    """The box fixture subdivided x2 and smoothed: a reasonable source mesh
    (the raw boxes are too coarse to measure deformation quality against)."""
    V, F = [], []
    for line in open(FIXTURE):
        p = line.split()
        if not p:
            continue
        if p[0] == "v":
            V.append([float(x) for x in p[1:4]])
        elif p[0] == "f":
            F.append([int(x.split("/")[0]) - 1 for x in p[1:4]])
    V = np.array(V)
    F = np.array(F)

    def subdiv(V, F):
        cache, verts = {}, [v for v in V]

        def mid(a, b):
            k = (min(a, b), max(a, b))
            if k not in cache:
                cache[k] = len(verts)
                verts.append(0.5 * (verts[a] + verts[b]))
            return cache[k]

        out = []
        for a, b, c in F:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            out += [[a, ab, ca], [ab, b, bc], [ca, bc, c], [ab, bc, ca]]
        return np.array(verts, float), np.array(out)

    def smooth(V, F, iters=12):
        acc = np.zeros_like(V)
        for _ in range(iters):
            acc[:] = 0
            cnt = np.zeros(len(V))
            for a, b, c in F:
                for x, y in ((a, b), (b, c), (c, a)):
                    acc[x] += V[y]
                    cnt[x] += 1
                    acc[y] += V[x]
                    cnt[y] += 1
            m = cnt > 0
            V[m] = 0.5 * V[m] + 0.5 * acc[m] / cnt[m, None]
        return V

    V, F = subdiv(V, F)
    V, F = subdiv(V, F)
    write_obj(path, smooth(V, F), F)


def qa_check(manifest, label, want_clips, lo=0.97, hi=1.03):
    deform = manifest["deform"]
    check(set(deform["clips"]) == set(want_clips), "%s: QA clips %s" % (label, sorted(deform["clips"])))
    med = [x["bone_dist_ratio_median"] for s in deform["clips"].values() for x in s]
    p95 = [x["bone_dist_ratio_p95"] for s in deform["clips"].values() for x in s]
    check(med and all(lo <= v <= hi for v in med),
          "%s: bone-dist ratio median ~1.00 (max %.3f)" % (label, max(med) if med else -1))
    check(p95 and all(v <= QA_TARGET["bone_dist_ratio_p95"] for v in p95),
          "%s: bone-dist ratio p95 <= %.2f (max %.3f)" % (label, QA_TARGET["bone_dist_ratio_p95"],
                                                          max(p95) if p95 else -1))
    check(not deform["flags"], "%s: no deform flags (%s)" % (label, deform["flags"][:2]))


def main():
    tmp = tempfile.mkdtemp(prefix="sf_profiles_")
    mesh = os.path.join(tmp, "humanoid.obj")
    smooth_humanoid(mesh)

    # 1. hurling profile: sockets + thresholds (acceptance)
    out_dir = os.path.join(tmp, "hz")
    rc, log = run(ROOT, mesh, "--profile", "hurling", "--out", out_dir)
    check(rc == 0, "hurling fit runs (%s)" % log.strip()[-80:])
    m = json.load(open(os.path.join(out_dir, "manifest.json")))
    check(m["profile"]["name"] == "hurling", "manifest records the profile")
    socks = {s["name"]: s for s in m["sockets"]}
    check(set(socks) == {"helmet", "hurley_grip", "hurley", "ball_carry"},
          "hurling sockets declared (%s)" % sorted(socks))
    check(socks["helmet"]["bone"] == "head" and socks["hurley_grip"]["bone"] == "R_hand"
          and socks["hurley"]["bone"] == "hurley" and socks["ball_carry"]["bone"] == "L_hand",
          "hurling sockets point at the right bones")
    check(all(s["bone_resolved"] for s in m["sockets"]) and not m["sockets_missing_bones"],
          "every socket bone resolves on the hurling rig")
    sj = json.load(open(os.path.join(out_dir, "fitted.sockets.json")))
    check(sj["profile"] == "hurling" and len(sj["sockets"]) == 4, "fitted.sockets.json written")
    check(m["joints"] == 18 and m["channels_match_template"], "hurling rig: 18 joints, channels match")
    qa_check(m, "hurling", ["idle", "jog", "strike_overhead"])     # idle / run / strike

    # 2. gaelic profile unchanged: default sockets + today's QA clips
    out_dir = os.path.join(tmp, "gf")
    rc, log = run(ROOT, mesh, "--out", out_dir)
    check(rc == 0, "gaelic fit runs (default profile)")
    m = json.load(open(os.path.join(out_dir, "manifest.json")))
    check(m["profile"]["name"] == "gaelic", "default profile is gaelic")
    check({s["name"] for s in m["sockets"]} == {"ball_carry", "ball_palm"},
          "gaelic sockets declared")
    qa_check(m, "gaelic", ["idle", "run", "kick_run", "catch", "solo"])
    check(m["joints"] == 52, "gaelic rig still 52 joints")

    # 3. aussie profile: oval-ball carry socket
    out_dir = os.path.join(tmp, "af")
    rc, log = run(ROOT, mesh, "--profile", "aussie", "--out", out_dir)
    check(rc == 0, "aussie fit runs")
    m = json.load(open(os.path.join(out_dir, "manifest.json")))
    check("oval_ball_carry" in [s["name"] for s in m["sockets"]], "aussie declares oval_ball_carry")

    # 4. refusal rules survive: never write into game asset dirs
    game_dir = os.path.join(ROOT, "Gaelic_Football_3d", "assets", "models")
    rc, log = run(ROOT, mesh, "--profile", "hurling", "--out", game_dir)
    check(rc != 0 and "assets/models" in log, "refuses to write into game assets on any profile")

    # 5. profile data integrity + runs from sprite_forge/ as well
    check(set(PROFILES) == {"gaelic", "hurling", "aussie"}, "three profiles")
    check(resolve("hurling")["template_path"].endswith("hurler_home.glb"), "hurling template default")
    out_dir = os.path.join(tmp, "sf")
    rc, log = run(HERE, os.path.relpath(mesh, HERE), "--profile", "hurling", "--out", out_dir)
    check(rc == 0 and os.path.exists(os.path.join(out_dir, "fitted.sockets.json")),
          "sprite_forge cwd: hurling fit runs")

    if FAILS:
        print("sport profile tests FAILED (%d)" % len(FAILS))
        return 1
    print("sport profile tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
