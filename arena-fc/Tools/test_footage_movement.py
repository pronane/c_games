#!/usr/bin/env python3
"""Tests for Tools/footage_movement.py on paths with known answers (no footage needed).

    python3 Tools/test_footage_movement.py      # exit 0 = all pass
"""
from __future__ import annotations
import math, sys, pathlib
import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import footage_movement as fm  # noqa: E402

HZ = fm.HZ
failures = []


def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name + (f"  ({detail})" if detail else ""))
    if not ok:
        failures.append(name)


def frames_from_paths(paths, dt=1 / HZ):
    """paths: list of (team, [(x, y), ...]) sampled every dt -> tracker frames."""
    n = len(paths[0][1])
    return [(i * dt, [(p[1][i][0], p[1][i][1], p[0], False) for p in paths], False) for i in range(n)]


# 1. constant speed in a straight line: speed reads true, nothing accelerates or turns
v = 5.0
straight = [(0, [(10 + v * i / HZ, 30.0) for i in range(int(8 * HZ))])]
m = fm.measure(frames_from_paths(straight))
check("straight run: median speed", abs(m["speed_p50"] - v) < .05, f"{m['speed_p50']}")
check("straight run: no acceleration", m["accel_p95"] < .05 and m["decel_p95"] < .05, f"{m['accel_p95']}/{m['decel_p95']}")
check("straight run: distance per minute", abs(m["m_per_min"] - v * 60) < 3, f"{m['m_per_min']}")

# 2. constant acceleration from rest: a = 4 m/s^2 -> 2 to 6 m/s takes 1.0 s
a = 4.0
pos, sp, x = [], 0.0, 5.0
for i in range(int(4 * HZ)):
    pos.append((x, 20.0)); sp = min(9.0, sp + a / HZ); x += sp / HZ
pos += [(pos[-1][0] + 9.0 * (k + 1) / HZ, 20.0) for k in range(int(2 * HZ))]
m = fm.measure(frames_from_paths([(1, pos)]))
check("burst 2->6 m/s at 4 m/s^2 takes ~1.0 s", abs(m["burst_2to6_s_median"] - 1.0) < .12, f"{m['burst_2to6_s_median']}")
check("acceleration p95 ~4 m/s^2", 3.4 < m["accel_p95"] < 4.6, f"{m['accel_p95']}")

# 3. circle at 6.5 m/s, radius 10 m: lateral acceleration v^2/r = 4.2, heading rate v/r = 37.2 deg/s
r, v = 10.0, 6.5
circ = [(1, [(50 + r * math.cos(v / r * i / HZ), 34 + r * math.sin(v / r * i / HZ)) for i in range(int(10 * HZ))])]
m = fm.measure(frames_from_paths(circ))
check("circle: lateral acceleration v^2/r", abs(m["lat_acc_p90_sprint"] - v * v / r) < .25, f"{m['lat_acc_p90_sprint']}")
check("circle: heading rate v/r", abs(m["turn_deg_s_p90_sprint"] - math.degrees(v / r)) < 2.5, f"{m['turn_deg_s_p90_sprint']}")

# 4. two players crossing: the tracker keeps them apart (no identity swap -> no speed spike)
A = [(20 + 4 * i / HZ, 30.0) for i in range(int(6 * HZ))]
B = [(44 - 4 * i / HZ, 30.6) for i in range(int(6 * HZ))]
m = fm.measure(frames_from_paths([(0, A), (0, B)]))
check("crossing players: two whole tracks", m["tracks"] == 2, f"{m['tracks']}")
check("crossing players: speed stays 4 m/s", m["speed_p99"] < 4.3, f"{m['speed_p99']}")

# 5. a radar marking detected in the same place in most frames is dropped; a still player for a while is not
fr = frames_from_paths([(0, [(50 + 3 * i / HZ, 20.0) for i in range(int(10 * HZ))])])
fr = [(t, p + [(0.5, 0.5, 0, False)], d) for t, p, d in fr]           # bracket in the corner, every frame
check("static radar marking removed", (round(.5 / .75), round(.5 / .75), 0) in fm.static_spots(fr))
m = fm.measure(fr)
check("static radar marking adds no track", m["tracks"] == 1, f"{m['tracks']}")

# 6. a frame with no radar (replay) is a gap, not the end of every track
fr = frames_from_paths([(0, [(30 + 5 * i / HZ, 40.0) for i in range(int(6 * HZ))])])
fr[60] = (fr[60][0], None, False)
check("one missing radar frame is bridged", fm.measure(fr)["tracks"] == 1)

# 7. the per-clip radar cut-off splits the two groups
vis = np.r_[np.random.default_rng(1).normal(.03, .02, 400), np.random.default_rng(2).normal(.38, .04, 300)]
cut = fm.otsu(np.clip(vis, 0, 1))
check("radar cut-off between the groups", .1 < cut < .3, f"{cut:.2f}")

# 8. Arena's drawn radar: dots come back where they were drawn
pts = [(20.0, 20.0, 0, False), (60.0, 40.0, 1, False), (90.0, 10.0, 0, False)]
det = fm.draw_radar([(0.0, pts, False)])[0][1]
err = max(min(math.hypot(x - dx, y - dy) for dx, dy, _, _ in det) for x, y, _, _ in pts)
check("drawn radar: three dots found", len(det) == 3, f"{len(det)}")
check("drawn radar: positions within 0.35 m", err < .35, f"{err:.2f} m")

# 9. ball flights: three 12 m/s passes of ~14 m among 4 m/s dribbling, with marker noise and one jump to another blob
rng = np.random.default_rng(5)
path, x, y, t = [], 30.0, 30.0, 0.0
def go(v, secs, dx):
    global x, t
    for _ in range(int(secs * HZ)):
        x += v * dx / HZ; t += 1 / HZ
        path.append((t, x + rng.normal(0, .12), y + rng.normal(0, .12)))
for k in range(3):
    go(4.0, 2.0, 1)       # dribble
    go(12.0, 1.2, 1 if k % 2 == 0 else -1)   # pass
go(4.0, 2.0, 1)
fr = [(tt, [(xx, yy, -1, True)], False) for tt, xx, yy in path]
fr[40] = (fr[40][0], [(90.0, 60.0, -1, True)], False)                # the marker jumps once
f = fm.flights(fr)
check("ball flights: three passes counted, dribbling and a marker jump not", f["flights"] == 3, f"{f}")
check("ball flights: pass length ~14 m", f["flight_m_median"] is not None and 12 <= f["flight_m_median"] <= 16, f"{f['flight_m_median']}")

# 10. the drawn radar shows the ball, and the detector finds it as the ball
det = fm.draw_radar([(0.0, [(30.0, 30.0, 0, False), (50.0, 34.0, -1, True)], False)])[0][1]
balls = [q for q in det if q[3]]
check("drawn radar: the ball is found", len(balls) == 1 and math.hypot(balls[0][0] - 50, balls[0][1] - 34) < .5, f"{balls}")

print(f"\n{len(failures)} failed" if failures else "\nall passed")
sys.exit(1 if failures else 0)
