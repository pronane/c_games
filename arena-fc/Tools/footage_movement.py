#!/usr/bin/env python3
"""Stage 3 (movement): how players move in FC 25 / eFootball footage, measured from the in-game radar.

Both games draw every player as a dot on a top-down radar at the bottom of the screen. A dot's position on the
radar is its position on the pitch, so tracking the dots gives pitch-space paths with no camera perspective to
undo. From those paths: speed, distance per minute, time in speed bands, acceleration and deceleration, turning
(lateral acceleration and heading rate by speed band) and the time a burst takes from under 2 to over 6 m/s.

Footage is reference only (#732): it is never committed or trained on, and only these aggregate numbers are kept.
No player identity is read; dots are anonymous.

The same tracker is run on Arena FC's own engine positions drawn as a radar (`--arena probe.json`, written by
Tools/MovementProbe), so the comparison is like for like and the tracker's own bias is known against truth.

    python3 Tools/footage_movement.py clip.mp4 [clip2.mp4 ...] --out ref.json
    python3 Tools/footage_movement.py --arena probe.json --out arena.json
"""
from __future__ import annotations
import argparse, json, sys
import numpy as np

HZ = 25.0
# Radar layouts, from the owner's clips (1280 px wide): pitch box size in px and centre-circle radius in px.
# eFootball 27: a dark rectangle with the full pitch markings. FC 25: corner brackets.
LAYOUTS = {
    "efootball": dict(half_w=91.75, half_h=55.75, circle_r=15.0),
    "fc25": dict(half_w=101.25, half_h=53.75, circle_r=18.25),
}
DARK_THR, LITE_THR, RING_THR = 15.0, 35.0, 8.0
WHITE_S, WHITE_V = 70, 165


def _cv():
    import cv2
    return cv2


# ---------------------------------------------------------------- radar location
def radar_median(path, samples=80):
    cv2 = _cv()
    cap = cv2.VideoCapture(path)
    n = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
    crops = []
    for k in range(samples):
        cap.set(cv2.CAP_PROP_POS_FRAMES, int(n * (k + .5) / samples))
        ok, im = cap.read()
        if not ok:
            continue
        H, W = im.shape[:2]
        y0, x0 = int(H * .75), int(W * .35)
        crops.append(im[y0:, x0:int(W * .65)])
    med = np.median(np.stack(crops), axis=0).astype(np.uint8)
    return med, x0, y0


def find_radar(med, layout):
    """Centre of the radar from its centre circle + halfway line (template match on the line image)."""
    cv2 = _cv()
    g = cv2.cvtColor(med, cv2.COLOR_BGR2GRAY).astype(np.float32)
    line = np.clip(g - cv2.blur(g, (9, 9)), 0, None)
    best = None
    for r in np.arange(layout["circle_r"] - 1.5, layout["circle_r"] + 1.6, .5):
        s = int(r * 2 + 13)
        T = np.zeros((s, s), np.float32)
        c = s // 2
        cv2.circle(T, (c, c), int(round(r)), 1.0, 1)
        cv2.line(T, (c, 0), (c, s - 1), 1.0, 1)
        res = cv2.matchTemplate(line, T, cv2.TM_CCOEFF_NORMED)
        _, mx, _, loc = cv2.minMaxLoc(res)
        if best is None or mx > best[0]:
            best = (mx, loc[0] + c, loc[1] + c)
    return best


# ---------------------------------------------------------------- dots
def detect(c, bg, bgG, sx, sy, X0, Y0, x0, y0):
    """Dots in one radar crop -> [(x_m, y_m, team, is_ball)]. Team 1 = dark-centred dots, team 0 = white
    discs (eFootball) or white triangles (FC 25)."""
    cv2 = _cv()
    g = cv2.cvtColor(c, cv2.COLOR_BGR2GRAY).astype(np.float32)
    hsv = cv2.cvtColor(c, cv2.COLOR_BGR2HSV)
    dark = cv2.GaussianBlur(bgG - g, (0, 0), .6)   # a dot's dark centre is ~1 px: barely blur
    lite = cv2.GaussianBlur(g - bgG, (0, 0), 1.4)
    P = 4
    gpad, bgpad = np.pad(g, P, mode="edge"), np.pad(bgG, P, mode="edge")
    yy, xx = np.mgrid[-3:4, -3:4]
    ringm = ((yy ** 2 + xx ** 2) >= 4) & ((yy ** 2 + xx ** 2) <= 9)
    found, pts = [], []
    for D, thr, team in ((dark, DARK_THR, 1), (lite, LITE_THR, 0)):
        pk = (D >= cv2.dilate(D, np.ones((5, 5), np.uint8))) & (D > thr)
        for py, px in zip(*np.nonzero(pk)):
            if team == 0:
                if any((px - qx) ** 2 + (py - qy) ** 2 <= 25 for qx, qy in found):
                    continue                                  # the light ring of a dark dot
                pa = hsv[max(0, py - 1):py + 2, max(0, px - 1):px + 2].reshape(-1, 3)
                if np.median(pa[:, 1]) > WHITE_S or np.median(pa[:, 2]) < WHITE_V:
                    continue                                  # not white: bright grass behind a see-through radar
            else:
                ann = gpad[py:py + 7, px:px + 7][ringm] - bgpad[py:py + 7, px:px + 7][ringm]
                if np.median(ann) < RING_THR:
                    continue                                  # a dark dot has a light ring; dark grass doesn't
            ya, yb = max(0, py - 2), min(D.shape[0], py + 3)
            xa, xb = max(0, px - 2), min(D.shape[1], px + 3)
            w = np.clip(D[ya:yb, xa:xb], 0, None) + 1e-3
            gy, gx = np.mgrid[ya:yb, xa:xb]
            cx, cy = (w * gx).sum() / w.sum(), (w * gy).sum() / w.sum()
            found.append((px, py))
            h, s_, v = [float(np.median(hsv[ya:yb, xa:xb, k])) for k in range(3)]
            ball = 15 <= h <= 35 and s_ > 120 and v > 150
            mx, my = (cx + X0 - x0) * sx, (cy + Y0 - y0) * sy
            if -1 <= mx <= 106 and -1 <= my <= 69:
                pts.append((mx, my, team, ball))
    return pts


def extract(path, layout_name, log=print):
    cv2 = _cv()
    L = LAYOUTS[layout_name]
    med, ox, oy = radar_median(path)
    score, ccx, ccy = find_radar(med, L)
    x0, x1 = ccx + ox - L["half_w"], ccx + ox + L["half_w"]
    y0, y1 = ccy + oy - L["half_h"], ccy + oy + L["half_h"]
    M = 4
    X0, Y0, X1, Y1 = int(x0) - M, int(y0) - M, int(np.ceil(x1)) + M, int(np.ceil(y1)) + M
    bg = med[Y0 - oy:Y1 - oy, X0 - ox:X1 - ox].astype(np.int16)
    bgE = cv2.Canny(bg.astype(np.uint8), 40, 100) > 0
    bgG = cv2.cvtColor(bg.astype(np.uint8), cv2.COLOR_BGR2GRAY).astype(np.float32)
    sx, sy = 105.0 / (x1 - x0), 68.0 / (y1 - y0)
    log(f"  radar match {score:.2f}, box x {x0:.1f}-{x1:.1f} y {y0:.1f}-{y1:.1f}, {sx:.3f} x {sy:.3f} m/px")
    cap = cv2.VideoCapture(path)
    frames, prev = [], None
    while True:
        ok, im = cap.read()
        if not ok:
            break
        t = cap.get(cv2.CAP_PROP_POS_MSEC) / 1000
        c = im[Y0:Y1, X0:X1]
        if c.shape[:2] != bg.shape[:2]:
            break
        vis = (cv2.Canny(c, 40, 100) > 0)[bgE].mean() if bgE.any() else 0
        if vis < .12:                                         # clearly no radar: replay / cut-scene
            frames.append((t, None, False, vis))
            prev = None
            continue
        same = prev is not None and np.abs(c.astype(np.int16) - prev).mean() < .6
        prev = c.astype(np.int16)
        frames.append((t, detect(c, bg, bgG, sx, sy, X0, Y0, x0, y0), same, vis))
    # how much of the radar's line work is on screen splits into two groups (radar shown / not); the cut-off
    # between them differs per clip (scene behind a see-through radar, compression), so take it from the clip
    vs = np.array([f[3] for f in frames])
    cut = otsu(vs) if len(vs) else .3
    frames = [(t, p if v >= cut else None, d) for t, p, d, v in frames]
    return frames, dict(radar_match=round(float(score), 3), m_per_px=[round(sx, 4), round(sy, 4)],
                        radar_cut=round(float(cut), 3))


def otsu(v, bins=50):
    h, e = np.histogram(v, bins=bins, range=(0, 1))
    c = (e[:-1] + e[1:]) / 2
    scores = []
    for k in range(1, bins):
        w0, w1 = h[:k].sum(), h[k:].sum()
        if w0 == 0 or w1 == 0:
            scores.append(-1.0)
            continue
        m0, m1 = (h[:k] * c[:k]).sum() / w0, (h[k:] * c[k:]).sum() / w1
        scores.append(w0 * w1 * (m0 - m1) ** 2)
    scores = np.array(scores)
    if scores.max() <= 0:
        return .3
    best = np.nonzero(scores >= scores.max() * .999)[0]       # empty bins between the groups tie: take the middle
    return max(float(e[1 + best].mean()), .12)


# ---------------------------------------------------------------- tracking + measures
def static_spots(frames, cell=.75, share=.15):
    cnt, n = {}, 0
    for t, p, d in frames:
        if p is None or d:
            continue
        n += 1
        for x, y, team, b in p:
            k = (round(x / cell), round(y / cell), team)
            cnt[k] = cnt.get(k, 0) + 1
    return {k for k, v in cnt.items() if n and v / n > share}


def tracks(frames, vmax=11.0, gap=.32, min_len=2.0):
    from scipy.optimize import linear_sum_assignment
    bad = static_spots(frames)
    live, done = [], []
    for t, p, d in frames:
        if p is None or d:                                    # no radar, or it did not redraw: a gap
            continue
        if False:
            continue                                          # radar did not redraw: no new information
        pts = [(x, y, tm) for x, y, tm, b in p if not b and (round(x / .75), round(y / .75), tm) not in bad]
        for tr in live[:]:
            if t - tr["t"][-1] > gap:
                live.remove(tr)
                done.append(tr)
        if live and pts:
            C = np.full((len(live), len(pts)), 1e6)
            for i, tr in enumerate(live):
                lim = vmax * (t - tr["t"][-1]) + .45
                for j, (x, y, tm) in enumerate(pts):
                    if tm == tr["team"]:
                        dd = np.hypot(x - tr["x"][-1], y - tr["y"][-1])
                        if dd <= lim:
                            C[i, j] = dd
            r, c = linear_sum_assignment(C)
            used = set()
            for i, j in zip(r, c):
                if C[i, j] < 1e5:
                    live[i]["t"].append(t); live[i]["x"].append(pts[j][0]); live[i]["y"].append(pts[j][1])
                    used.add(j)
            pts = [q for j, q in enumerate(pts) if j not in used]
        for x, y, tm in pts:
            live.append(dict(t=[t], x=[x], y=[y], team=tm))
    done += live
    return [tr for tr in done if tr["t"][-1] - tr["t"][0] >= min_len]


def kinematics(tr, win=.6):
    from scipy.signal import savgol_filter
    t, x, y = np.array(tr["t"]), np.array(tr["x"]), np.array(tr["y"])
    tg = np.arange(t[0], t[-1], 1 / HZ)
    if len(tg) < int(win * HZ) + 3:
        return None
    xg, yg = np.interp(tg, t, x), np.interp(tg, t, y)
    w, w2 = int(win * HZ) | 1, int(1.0 * HZ) | 1
    vx = savgol_filter(xg, w, 2, deriv=1, delta=1 / HZ)
    vy = savgol_filter(yg, w, 2, deriv=1, delta=1 / HZ)
    ax = savgol_filter(xg, w2, 2, deriv=2, delta=1 / HZ)
    ay = savgol_filter(yg, w2, 2, deriv=2, delta=1 / HZ)
    sp = np.hypot(vx, vy)
    at = (ax * vx + ay * vy) / np.maximum(sp, 1e-6)          # along the run
    an = (vx * ay - vy * ax) / np.maximum(sp, 1e-6)          # across it (turning)
    return dict(sp=sp, at=at, an=an)


def metrics(ks):
    sp = np.concatenate([k["sp"] for k in ks]); at = np.concatenate([k["at"] for k in ks])
    an = np.concatenate([k["an"] for k in ks])
    m = {"track_s": len(sp) / HZ, "tracks": len(ks)}
    for q in (50, 90, 99):
        m[f"speed_p{q}"] = np.percentile(sp, q)
    m["m_per_min"] = sp.mean() * 60
    for lo, hi, name in ((0, 2, "walk"), (2, 4, "jog"), (4, 5.5, "run"), (5.5, 7, "fast"), (7, 99, "sprint")):
        m[f"share_{name}"] = ((sp >= lo) & (sp < hi)).mean()
    mv = sp > 2.0
    m["accel_p95"] = np.percentile(at[mv], 95)
    m["decel_p95"] = -np.percentile(at[mv], 5)
    for lo, hi, name in ((2, 4, "jog"), (4, 6, "run"), (6, 99, "sprint")):
        sel = (sp >= lo) & (sp < hi)
        if sel.sum() > 20:
            m[f"lat_acc_p90_{name}"] = np.percentile(np.abs(an[sel]), 90)
            m[f"turn_deg_s_p90_{name}"] = np.degrees(np.percentile(np.abs(an[sel]) / sp[sel], 90))
    bt = []
    for k in ks:
        s, i = k["sp"], 0
        while i < len(s):
            if s[i] < 2:
                j = i
                while j < len(s) and s[j] < 6 and j - i < 4 * HZ:
                    j += 1
                if j < len(s) and s[j] >= 6:
                    k0 = max(q for q in range(i, j) if s[q] < 2)
                    bt.append((j - k0) / HZ)
                    i = j
            i += 1
    m["burst_2to6_s_median"] = float(np.median(bt)) if bt else float("nan")
    m["bursts"] = len(bt)
    return {k: (round(float(v), 3) if isinstance(v, (float, np.floating)) else v) for k, v in m.items()}


def measure(frames):
    ks = [k for k in (kinematics(t) for t in tracks(frames)) if k is not None]
    return metrics(ks) if ks else {}


# ---------------------------------------------------------------- Arena via a drawn radar
def draw_radar(frames, W=184, H=112, quality=60):
    """Engine positions drawn as an eFootball-style radar (same px scale, dot styles, blur, JPEG loss)."""
    cv2 = _cv()
    sx, sy, M = 105.0 / W, 68.0 / H, 4
    base = np.zeros((H + 2 * M, W + 2 * M, 3), np.uint8)
    base[:] = (40, 78, 58)
    line = (70, 110, 85)
    cv2.rectangle(base, (M, M), (M + W, M + H), line, 1)
    cv2.line(base, (M + W // 2, M), (M + W // 2, M + H), line, 1)
    cv2.circle(base, (M + W // 2, M + H // 2), 15, line, 1)
    bg = base.astype(np.int16)
    bgG = cv2.cvtColor(base, cv2.COLOR_BGR2GRAY).astype(np.float32)
    out = []
    for t, pts, _ in frames:
        im = base.copy()
        for x, y, team, b in pts:
            cx, cy = int(round((x / sx + M) * 16)), int(round((y / sy + M) * 16))
            if team == 0:
                cv2.circle(im, (cx, cy), int(2.6 * 16), (225, 230, 228), -1, cv2.LINE_AA, 4)
            else:
                cv2.circle(im, (cx, cy), int(2.8 * 16), (150, 160, 200), -1, cv2.LINE_AA, 4)
                cv2.circle(im, (cx, cy), int(1.4 * 16), (20, 20, 24), -1, cv2.LINE_AA, 4)   # ~50 grey levels under the grass, as on the real radar
        im = cv2.GaussianBlur(im, (0, 0), .6)
        im = cv2.imdecode(cv2.imencode(".jpg", im, [cv2.IMWRITE_JPEG_QUALITY, quality])[1], 1)
        out.append((t, detect(im, bg, bgG, sx, sy, 0, 0, M, M), False))
    return out


def measure_arena(probe):
    truth, radar = [], []
    for run in probe["runs"]:
        fr = [(f[0], [tuple(p) for p in f[1]], False) for f in run["frames"]]
        for i in range(len(fr[0][1])):
            k = kinematics(dict(t=[f[0] for f in fr], x=[f[1][i][0] for f in fr], y=[f[1][i][1] for f in fr]))
            if k is not None:
                # restarts put players back in position in one tick; that is not running
                keep = k["sp"] < 12
                truth.append({q: v[keep] for q, v in k.items()})
        radar += [k for k in (kinematics(t) for t in tracks(draw_radar(fr))) if k is not None]
    return {"truth": metrics(truth), "via_radar": metrics(radar)}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("clips", nargs="*")
    ap.add_argument("--layout", choices=list(LAYOUTS), help="radar style (default: from the file name)")
    ap.add_argument("--arena", help="MovementProbe output to measure instead of footage")
    ap.add_argument("--out", required=True)
    a = ap.parse_args(argv)
    result = {}
    if a.arena:
        result = measure_arena(json.load(open(a.arena)))
    for clip in a.clips:
        layout = a.layout or ("fc25" if "fifa" in clip.lower() or "fc25" in clip.lower() else "efootball")
        print(f"{clip} ({layout})")
        frames, meta = extract(clip, layout)
        shown = sum(1 for f in frames if f[1] is not None)
        meta.update(frames=len(frames), radar_frames=shown, layout=layout)
        result[clip.rsplit("/", 1)[-1]] = dict(meta=meta, movement=measure(frames))
    json.dump(result, open(a.out, "w"), indent=1)
    for k, v in result.items():
        print(k, json.dumps(v.get("movement", v)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
