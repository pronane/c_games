#!/usr/bin/env python3
"""Learned Motion Matching (#385), step 3: A/B against database motion matching.

    python3 Tools/lmm/ab_eval.py --weights Data/models/lmm_v2.bin [--data /tmp/lmm_data.npz] [--out report.json]

Both sides get the same scripted stream of movement requests (desired speed and turn rate changing
every 1-3 s: standing, walking, jogging, running, sprinting, curving), the same query (built like
MotionQuery.BuildFeatures: current feet + current root velocity + the desired trajectory), the same
query interval (0.1 s, MotionEngine.LocomotionQueryInterval) and the same pose smoothing on a jump
(offset decay, half-life 0.1 s).

  database  nearest row in the weighted feature table, then plays that clip forward frame by frame
  lmm       projector -> stepper each frame -> decompressor (numpy re-implementation of the exported
            networks, so this also checks the LMM1 file independently of PyTorch)

Metrics: foot slide (cm/s of a planted foot, world space), pose pops (p99 joint jump between frames,
cm), how closely root velocity follows the request (m/s), jumps per second, and memory.
"""
from __future__ import annotations

import argparse
import json
import struct

import numpy as np

FPS = 30
QUERY_EVERY = 3            # frames: 0.1 s
HALF_LIFE = 0.1
SWITCH_GAIN, SWITCH_MARGIN = .9, .05   # a new match must cost < 90% of carrying on, minus a margin
TIMES = (0.2, 0.4, 0.6)


def load_lmm(path):
    b = open(path, "rb").read()
    assert b[:4] == b"LMM1", "not an LMM1 file"
    hl = struct.unpack("<I", b[4:8])[0]
    h = json.loads(b[8:8 + hl])
    w = np.frombuffer(b[8 + hl:], "<f4")
    nets = {}
    for n in h["networks"]:
        layers = [(w[l["w"]:l["w"] + l["in"] * l["out"]].reshape(l["out"], l["in"]), w[l["b"]:l["b"] + l["out"]])
                  for l in n["layers"]]
        ni, no = n["in"], n["out"]
        nets[n["name"]] = (layers, w[n["in_mean"]:n["in_mean"] + ni], w[n["in_std"]:n["in_std"] + ni],
                           w[n["out_mean"]:n["out_mean"] + no], w[n["out_std"]:n["out_std"] + no])
    return h, nets


def run(net, x):
    layers, im, isd, om, osd = net
    a = (x - im) / isd
    for k, (W, B) in enumerate(layers):
        a = W @ a + B
        if k < len(layers) - 1:
            a = np.maximum(a, 0)
    return a * osd + om


def sixd_to_mat(r6):
    a, b = r6[..., 0:3], r6[..., 3:6]
    c0 = a / np.linalg.norm(a, axis=-1, keepdims=True)
    b = b - (c0 * b).sum(-1, keepdims=True) * c0
    c1 = b / np.linalg.norm(b, axis=-1, keepdims=True)
    return np.stack([c0, c1, np.cross(c0, c1)], -1)


def fk(y, parents, offsets):
    nb = len(parents)
    R = sixd_to_mat(y[:nb * 6].reshape(nb, 6))
    wr, wp = [None] * nb, [None] * nb
    for i, p in enumerate(parents):
        if p < 0:
            wr[i], wp[i] = R[i], y[nb * 6:nb * 6 + 3].copy()
        else:
            wr[i] = wr[p] @ R[i]
            wp[i] = wp[p] + wr[p] @ offsets[i]
    return np.array(wp)


def requests(seed, seconds):
    rng = np.random.default_rng(seed)
    out, t = [], 0
    while len(out) < seconds * FPS:
        speed = rng.choice([0.0, 1.4, 3.2, 5.5, 7.5])
        turn = rng.choice([0.0, 0.0, 1.2, -1.2, 2.5, -2.5]) if speed > 0 else 0.0
        out += [(speed, turn)] * int(rng.uniform(1, 3) * FPS)
    return out[:seconds * FPS]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--weights", default="Data/models/lmm_v2.bin")
    ap.add_argument("--data", default="/tmp/lmm_data.npz")
    ap.add_argument("--seeds", type=int, default=8)
    ap.add_argument("--seconds", type=int, default=60)
    ap.add_argument("--out", default=None)
    a = ap.parse_args()
    D = np.load(a.data)
    X, Y = D["X"], D["Y"]
    starts, lengths, loops = D["starts"], D["lengths"], D["loops"]
    parents, offsets = [int(p) for p in D["parents"]], D["offsets"]
    mean, std, sw = D["feat_mean"], D["feat_std"], D["feat_w"]
    h, nets = load_lmm(a.weights)
    nx, nz = h["features"], h["latent"]
    names = list(D["bone_names"])
    feet = [names.index("LFoot"), names.index("RFoot")]
    clip_of = np.zeros(len(X), int)
    for c, (s, n) in enumerate(zip(starts, lengths)):
        clip_of[s:s + n] = c

    def raw(xn):
        return xn / sw * std + mean

    def query(cur_raw, speed, turn):
        q = np.array(cur_raw, np.float32)
        q[11:23] = 0
        rvx, rvz = cur_raw[8], cur_raw[9]
        for i, t in enumerate(TIMES):
            g = (1 - np.exp(-4 * t)) * .25
            q[11 + 2 * i] = 0 * t + (rvx - 0) * g
            q[12 + 2 * i] = speed * t + (rvz - speed) * g
            q[17 + 2 * i], q[18 + 2 * i] = np.sin(turn * t), np.cos(turn * t)
        q[10] = cur_raw[10]
        q[23] = 1.5
        return (q - mean) / std * sw

    def next_frame(i):
        c = clip_of[i]; s, n = starts[c], lengths[c]
        k = i - s + 1
        if k < n:
            return i + 1
        return s if loops[c] else i            # one-shots hold their last frame until the next query

    decay = np.exp(-np.log(2) / HALF_LIFE / FPS)
    results = {}
    for method in ("database", "lmm"):
        slides, pops, track, jumps, frames = [], [], [], 0, 0
        for seed in range(a.seeds):
            reqs = requests(1000 + seed, a.seconds)
            i = int(starts[0]); xz = None; off = np.zeros(Y.shape[1], np.float32)
            root = np.zeros(3); yaw = 0.0; prev_feet = None; prev_pos = None; prev_y = None
            for f, (speed, turn) in enumerate(reqs):
                if method == "database":
                    cur = X[i]
                else:
                    cur = xz[:nx] if xz is not None else X[i]
                jumped = False
                if f % QUERY_EVERY == 0:
                    q = query(raw(cur), speed, turn)
                    # same rule both sides: switch only when the match is clearly better than carrying on
                    cur_cost = float(((cur - q) ** 2).sum())
                    if method == "database":
                        d = ((X - q) ** 2).sum(1)
                        best = int(d.argmin())
                        same = clip_of[best] == clip_of[i] and abs(best - i) <= max(1, int(.15 * lengths[clip_of[i]]))
                        if not same and d[best] < SWITCH_GAIN * cur_cost - SWITCH_MARGIN:
                            i = best; jumped = True
                    else:
                        new = run(nets["projector"], q)
                        if xz is None or float(((new[:nx] - q) ** 2).sum()) < SWITCH_GAIN * cur_cost - SWITCH_MARGIN:
                            xz = new.astype(np.float32); jumped = True
                if method == "database":
                    y = Y[i]
                else:
                    y = run(nets["decompressor"], xz)
                if jumped and prev_y is not None:
                    off = (prev_y + off) - y
                    jumps += 1
                off *= decay
                yd = y + off
                # integrate root motion (facing space velocity, yaw rate) into world
                vx, vz, yr = yd[-3], yd[-2], yd[-1]
                yaw += yr / FPS
                c, s = np.cos(yaw), np.sin(yaw)
                root += np.array([vx * c + vz * s, 0, -vx * s + vz * c]) / FPS
                p = fk(yd, parents, offsets)
                Ryaw = np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])
                wpos = (Ryaw @ p.T).T + root
                if prev_pos is not None:
                    pops.append(np.linalg.norm(wpos - prev_pos, axis=1).max() * 100
                                - np.linalg.norm(root - prev_root) * 100)
                    for k in feet:
                        if wpos[k][1] < np.min(p[:, 1]) + .04:          # foot near the lowest point: planted
                            slides.append(np.linalg.norm((wpos[k] - prev_pos[k])[[0, 2]]) * FPS * 100)
                track.append(abs(np.hypot(vx, vz) - speed))
                prev_pos, prev_root, prev_y = wpos, root.copy(), y
                frames += 1
                # advance
                if method == "database":
                    i = next_frame(i)
                else:
                    xz = xz + run(nets["stepper"], xz)
        results[method] = {
            "foot_slide_cm_s_mean": float(np.mean(slides)) if slides else None,
            "foot_slide_cm_s_p90": float(np.percentile(slides, 90)) if slides else None,
            "pose_pop_cm_p99": float(np.percentile(pops, 99)),
            "speed_tracking_err_mps": float(np.mean(track)),
            "jumps_per_s": jumps / (frames / FPS),
        }
    import os
    results["memory_bytes"] = {"database": int((X.size + Y.size) * 4), "lmm": os.path.getsize(a.weights)}
    results["setup"] = {"seeds": a.seeds, "seconds": a.seconds, "query_every_s": QUERY_EVERY / FPS,
                        "smoothing_half_life_s": HALF_LIFE}
    print(json.dumps(results, indent=1))
    if a.out:
        json.dump(results, open(a.out, "w"), indent=1)


if __name__ == "__main__":
    main()
