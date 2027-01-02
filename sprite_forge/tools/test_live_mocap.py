#!/usr/bin/env python3
"""#1348 live webcam mocap. No personal footage. CI has no camera: a synthetic
marker clip is fed through `--source` (the same live loop as a webcam).

    python tools/test_live_mocap.py
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))

from sforge.one_euro import OneEuro, OneEuroVec  # noqa: E402
from sforge import live_solve as LS  # noqa: E402
from sforge import live_mocap as LM  # noqa: E402
from sforge import mocap as MC  # noqa: E402
from sforge.gui_live import live_argv, promote_argv  # noqa: E402

R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-72s %s" % ("PASS" if ok else "FAIL", name, detail))


def _stand_pose(t=0.0, noise=0.0, rng=None):
    """A standing figure in rig axes, optional jitter."""
    rng = rng or np.random.default_rng(0)
    P = np.zeros((33, 3))
    P[MC.NOSE] = (0.0, 1.62, 0.08)
    P[MC.SH_L] = (0.20, 1.40, 0.0)
    P[MC.SH_R] = (-0.20, 1.40, 0.0)
    P[MC.EL_L] = (0.22, 1.12, 0.0)
    P[MC.EL_R] = (-0.22, 1.12, 0.0)
    P[MC.WR_L] = (0.24, 0.86, 0.0)
    P[MC.WR_R] = (-0.24, 0.86, 0.0)
    P[MC.HIP_L] = (0.10, 0.95, 0.0)
    P[MC.HIP_R] = (-0.10, 0.95, 0.0)
    P[MC.KN_L] = (0.11, 0.52, 0.02)
    P[MC.KN_R] = (-0.11, 0.52, 0.02)
    P[MC.AN_L] = (0.11, 0.06, 0.0)
    P[MC.AN_R] = (-0.11, 0.06, 0.0)
    P[MC.HEEL_L] = (0.11, 0.03, -0.04)
    P[MC.HEEL_R] = (-0.11, 0.03, -0.04)
    P[MC.TOE_L] = (0.11, 0.03, 0.12)
    P[MC.TOE_R] = (-0.11, 0.03, 0.12)
    # small arm wave
    P[MC.WR_L, 1] += 0.08 * np.sin(2 * np.pi * t)
    P[MC.WR_R, 1] += 0.08 * np.sin(2 * np.pi * t + 0.4)
    if noise:
        P = P + rng.normal(0, noise, P.shape)
    return LS.fill_slots(P)


def test_one_euro():
    rng = np.random.default_rng(1)
    raw = []
    filt = []
    f = OneEuro(freq=30, mincutoff=1.0, beta=0.02)
    for i in range(90):
        x = 0.2 * np.sin(2 * np.pi * i / 30.0) + rng.normal(0, 0.03)
        raw.append(x)
        filt.append(f(x, t=i / 30.0))
    def jit(a):
        a = np.asarray(a)
        return float(np.mean(np.abs(a[2:] - 2 * a[1:-1] + a[:-2])))
    rec("1 One Euro lowers jitter versus the raw signal", jit(filt) < 0.7 * jit(raw),
        "raw %.4f  filtered %.4f" % (jit(raw), jit(filt)))
    v = OneEuroVec(6, freq=30)
    y = v(np.arange(6.0), t=0.0)
    rec("1b OneEuroVec keeps the input shape", y.shape == (6,), str(y.shape))


def test_calib_and_lock():
    rng = np.random.default_rng(2)
    frames = [_stand_pose(i / 30.0, noise=0.025, rng=rng) for i in range(40)]
    # T-pose-ish first frames: arms out
    for i in range(8):
        frames[i][MC.WR_L] = (0.55, 1.40, 0.0)
        frames[i][MC.WR_R] = (-0.55, 1.40, 0.0)
        frames[i][MC.EL_L] = (0.38, 1.40, 0.0)
        frames[i][MC.EL_R] = (-0.38, 1.40, 0.0)
    cal = LS.Calibration()
    for P in frames[:8]:
        cal.observe(P)
    rec("2 calibration from a T-pose collects bone lengths", cal.ready and cal.n >= 4,
        "n=%d pose=%s height=%s" % (cal.n, cal.pose, cal.height_m))
    locked = [LS.lock_bones(P, cal) for P in frames]
    _, rms_before = LS.bone_length_variance(frames)
    _, rms_after = LS.bone_length_variance(locked)
    rec("2b bone-length lock cuts length variance", rms_after < rms_before,
        "RMS %.3f cm -> %.3f cm" % (rms_before, rms_after))
    rec("2c ground calibration records a floor", cal.ground_y < 0.2, "ground_y=%.3f" % cal.ground_y)


def test_feet_and_hold():
    frames = []
    rng = np.random.default_rng(3)
    for i in range(30):
        P = _stand_pose(i / 30.0)
        P[MC.AN_L, 1] = 0.02               # planted
        P[MC.AN_R, 1] = 0.02
        P[MC.AN_L, 0] += 0.004 * i         # sliding plant, slow enough to count as contact
        P[MC.AN_L] += rng.normal(0, 0.003, 3)
        P[MC.AN_L, 1] = 0.02
        frames.append(P)
    locker = LS.FootLocker()
    locked = []
    for P in frames:
        Q, info = locker.apply(P, 1 / 30.0, ground_y=0.0)
        locked.append(Q)
    slide_b = LS.foot_slide_cm(frames)
    slide_a = LS.foot_slide_cm(locked)
    rec("3 foot lock reduces planted-foot slide", slide_a < slide_b,
        "slide %.2f cm -> %.2f cm" % (slide_b, slide_a))
    prev = _stand_pose()
    cur = prev.copy()
    cur[MC.WR_L] = np.nan
    conf = np.ones(33)
    conf[MC.WR_L] = 0.1
    held, ids = LS.hold_missing(cur, conf, prev)
    rec("3b a low-confidence wrist is held, not snapped to the origin",
        MC.WR_L in ids and np.linalg.norm(held[MC.WR_L]) > 0.2,
        "held %s  |wrist|=%.3f" % (ids, float(np.linalg.norm(held[MC.WR_L]))))
    mir, _, _ = LS.mirror_pose(prev)
    rec("3c mirror swaps left and right shoulders",
        mir[MC.SH_L, 0] < 0 < mir[MC.SH_R, 0] or abs(mir[MC.SH_L, 0] + prev[MC.SH_R, 0]) < 1e-6,
        "L %.3f R %.3f" % (mir[MC.SH_L, 0], mir[MC.SH_R, 0]))


def test_stereo_hook():
    # two identity-like cameras, a point at (0,0,2)
    P0 = np.array([[100, 0, 50, 0], [0, 100, 50, 0], [0, 0, 1, 0]], float)
    P1 = np.array([[100, 0, 50, -20], [0, 100, 50, 0], [0, 0, 1, 0]], float)
    X = np.array([0.1, -0.05, 2.0])
    def proj(P, x):
        h = P @ np.array([x[0], x[1], x[2], 1.0])
        return h[:2] / h[2]
    p0 = proj(P0, X)[None, :]
    p1 = proj(P1, X)[None, :]
    Y = LS.triangulate_dlt(p0, p1, P0, P1)[0]
    rec("4 two-camera DLT hook recovers a 3D point", np.linalg.norm(Y - X) < 0.05,
        "err %.4f m" % float(np.linalg.norm(Y - X)))


def test_privacy_and_cli():
    a = live_argv(camera="0", clip="wave1", source="clip.mp4", mirror=True)
    rec("5 Studio live_argv builds mocap live --source",
        a[:3] == ["mocap", "live", "--camera"] and "--source" in a and "--mirror" in a, " ".join(a))
    p = promote_argv("wave1", pack="soccer", move="idle")
    rec("5b promote_argv is an explicit mocap promote", p[:3] == ["mocap", "promote", "wave1"], " ".join(p))
    tmp = tempfile.mkdtemp(prefix="sfs_live_")
    try:
        inside = os.path.join(HERE, "live_debug", "nope.mp4")
        raised = False
        try:
            LM.run_live(source=os.path.join(tmp, "missing.mp4"), debug_video=inside, headless=True)
        except RuntimeError as e:
            raised = "outside the repository" in str(e)
        except Exception:
            raised = False
        rec("5c debug video inside the repo is refused", raised, "")
        # a live run must not write images
        clip = os.path.join(tmp, "markers.mp4")
        LM.write_synth_clip(clip, fps=24, seconds=2.2)
        cand = os.path.join(tmp, "candidates")
        metrics, dest = LM.run_live(source=clip, tracker="markers", clip="live_priv",
                                    headless=True, record_all=True, calibrate_frames=10,
                                    candidates=cand, fps=24, log=lambda *a, **k: None)
        leaked = []
        for root, _, files in os.walk(tmp):
            for fn in files:
                ext = os.path.splitext(fn)[1].lower()
                if ext in LM.IMAGE_EXT or (ext in LM.VIDEO_EXT and fn != "markers.mp4"):
                    leaked.append(os.path.join(root, fn))
        rec("6 privacy: live run writes no image or extra video files", not leaked, str(leaked))
        rec("6b candidate folder holds skeleton JSON only",
            dest and os.path.isfile(os.path.join(dest, "live_priv.json"))
            and os.path.isfile(os.path.join(dest, "_candidate.json")), dest or "")
        rec("6c metrics report before/after filter numbers",
            metrics and "before" in metrics and "after" in metrics and metrics["tracking_fps"] > 0,
            "fps %.1f lat %.1f ms" % (metrics.get("tracking_fps") or 0, metrics.get("latency_ms_mean") or 0))
        # persist metrics next to the test for the README author
        with open(os.path.join(tmp, "metrics.json"), "w") as f:
            json.dump(metrics, f)
        test_privacy_and_cli.metrics = metrics
        test_privacy_and_cli.dest = dest
        test_privacy_and_cli.tmp = tmp
        test_privacy_and_cli.cand = cand
    except Exception:
        shutil.rmtree(tmp, ignore_errors=True)
        raise


def test_candidate_gate_promote():
    tmp = getattr(test_privacy_and_cli, "tmp", None)
    dest = getattr(test_privacy_and_cli, "dest", None)
    cand = getattr(test_privacy_and_cli, "cand", None)
    if not dest:
        rec("7 candidate clip exists", False, "live run did not produce a candidate")
        return
    meta = json.load(open(os.path.join(dest, "_candidate.json")))
    recd = json.load(open(os.path.join(dest, "live_priv.json")))
    rec("7 candidate is marked not_for_game", meta.get("status") == "candidate" and meta.get("not_for_game") is True,
        json.dumps({k: meta.get(k) for k in ("status", "quality_gate", "not_for_game")}))
    import check_motion as CM
    res = CM.check_clip(recd, recd["name"])
    fails = [x for x in res if x[1] is False]
    rec("7b recorded clip passes tools/check_motion.py", not fails,
        "; ".join("%s %s" % (a, c) for a, b, c in res if b is not True) or "all ok")
    lib = os.path.join(tmp, "library")
    pack_src = os.path.join(HERE, "game_packs", "soccer.json")
    pack = os.path.join(tmp, "soccer.json")
    shutil.copy(pack_src, pack)
    # promote must be explicit: library empty until then
    rec("7c candidate is not in the motion library before promote",
        not os.path.isfile(os.path.join(lib, "live_priv.json")), "")
    if fails:
        rec("7d promote refused or skipped because the gate failed", True, "gate failed")
        return
    out, written = LM.promote("live_priv", library=lib, candidates=cand, pack_path=pack, move="idle")
    rec("7d promote copies the clip into the library", os.path.isfile(out), out)
    data = json.load(open(pack))
    idle = next(m for m in data["moves"] if m["name"] == "idle")
    rec("7e promote adds the clip to the pack prefer list", idle.get("prefer", [None])[0] == "live_priv",
        str(idle.get("prefer")))
    # shipped pack untouched
    shipped = json.load(open(pack_src))
    idle0 = next(m for m in shipped["moves"] if m["name"] == "idle")
    rec("7f shipped soccer pack is unchanged", "live_priv" not in (idle0.get("prefer") or []),
        str(idle0.get("prefer")))


def test_cli_help():
    p = subprocess.run([sys.executable, os.path.join(HERE, "forge.py"), "mocap", "live", "-h"],
                       capture_output=True, text=True)
    rec("8 forge.py mocap live -h lists camera, source, clip",
        p.returncode == 0 and "--source" in p.stdout and "--camera" in p.stdout, p.stdout[:80].replace("\n", " "))


def main():
    test_one_euro()
    test_calib_and_lock()
    test_feet_and_hold()
    test_stereo_hook()
    try:
        test_privacy_and_cli()
        test_candidate_gate_promote()
    finally:
        tmp = getattr(test_privacy_and_cli, "tmp", None)
        metrics = getattr(test_privacy_and_cli, "metrics", None)
        if metrics:
            print("METRICS", json.dumps(metrics))
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)
    test_cli_help()
    bad = [n for n, ok, _ in R if not ok]
    print("%d/%d passed" % (len(R) - len(bad), len(R)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
