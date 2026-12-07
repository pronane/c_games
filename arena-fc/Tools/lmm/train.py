#!/usr/bin/env python3
"""Learned Motion Matching (#385), step 2: train, evaluate and export.

    python3 Tools/lmm/train.py --data /tmp/lmm_data.npz --out Data/models/lmm_v1.bin [--iters 60000]

An original implementation of the method in Holden, Kanoun, Perepichka & Popa, "Learned Motion
Matching" (SIGGRAPH 2020): it makes no claim to reproduce any game's internals.

  compressor    pose (+ its forward-kinematics positions) -> latent Z (training only)
  decompressor  [X, Z] -> pose Y                    replaces the pose database at runtime
  stepper       [X, Z] -> [X, Z] one frame later    replaces playing a clip forward
  projector     query X -> nearest database [X, Z]  replaces the nearest-neighbour search

X is the game's own 24 matching features (weighted, z-scored: distances in X are MotionDatabase's
cost), Y the 18 local rotations (6D) + hips translation + root velocity (Tools/lmm/build_dataset.py).

Weights are exported as "LMM1": a little-endian header (magic, JSON length), a JSON description of
each network (layers, activations, input/output normalisation) and float32 weights, read by plain
C# (Scripts/Core/Animation/LearnedMotion.cs).  A small test vector (inputs and outputs of each net)
is written next to it for the C# parity test.  A report JSON gives the quality metrics.
"""
from __future__ import annotations

import argparse
import json
import math
import os
import struct
import time

import numpy as np
import torch
import torch.nn as nn

LATENT = 32
WINDOW = 20          # stepper rollout frames (30 fps)


def mlp(i, h, o, depth):
    layers, d = [], i
    for _ in range(depth):
        layers += [nn.Linear(d, h), nn.ReLU()]
        d = h
    layers.append(nn.Linear(d, o))
    return nn.Sequential(*layers)


class Norm(nn.Module):
    def __init__(self, x):
        super().__init__()
        x = torch.as_tensor(x, dtype=torch.float32)
        self.register_buffer("mean", x.mean(0))
        self.register_buffer("std", x.std(0).clamp_min(1e-3))


def sixd_to_mat(r6):
    a, b = r6[..., 0:3], r6[..., 3:6]
    c0 = a / a.norm(dim=-1, keepdim=True).clamp_min(1e-6)
    b = b - (c0 * b).sum(-1, keepdim=True) * c0
    c1 = b / b.norm(dim=-1, keepdim=True).clamp_min(1e-6)
    c2 = torch.cross(c0, c1, dim=-1)
    return torch.stack([c0, c1, c2], -1)                      # columns


def fk(Y, parents, offsets):
    """Y (..., 114) -> world positions (..., 18, 3), hips-relative (root at origin + hips translation)."""
    nb = len(parents)
    R = sixd_to_mat(Y[..., :nb * 6].reshape(*Y.shape[:-1], nb, 6))
    hips_t = Y[..., nb * 6: nb * 6 + 3]
    wr, wp = [None] * nb, [None] * nb
    for i, p in enumerate(parents):
        if p < 0:
            wr[i] = R[..., i, :, :]
            wp[i] = hips_t
        else:
            wr[i] = wr[p] @ R[..., i, :, :]
            wp[i] = wp[p] + (wr[p] @ offsets[i].unsqueeze(-1)).squeeze(-1)
    return torch.stack(wp, -2)


def pair_index(starts, lengths, loops, step):
    """(i, i+step) frame pairs that stay inside a clip (wrapping inside loops)."""
    a, b = [], []
    for s, n, lp in zip(starts, lengths, loops):
        for k in range(n):
            if lp:
                a.append(s + k); b.append(s + (k + step) % n)
            elif k + step < n:
                a.append(s + k); b.append(s + k + step)
    return np.array(a), np.array(b)


def windows(starts, lengths, loops, w):
    out = []
    for s, n, lp in zip(starts, lengths, loops):
        if lp:
            out += [[s + (k + j) % n for j in range(w)] for k in range(n)]
        else:
            out += [[s + k + j for j in range(w)] for k in range(n - w + 1)]
    return np.array(out)


def export(path, nets, meta):
    blob, desc = [], []
    off = 0
    for name, (seq, xin, xout, act) in nets.items():
        layers = []
        for m in seq:
            if isinstance(m, nn.Linear):
                W = m.weight.detach().cpu().numpy().astype("<f4")          # (out, in), row-major
                B = m.bias.detach().cpu().numpy().astype("<f4")
                layers.append({"in": W.shape[1], "out": W.shape[0], "w": off, "b": off + W.size})
                blob += [W.ravel(), B]
                off += W.size + B.size
        arrs = {}
        for k, v in (("in_mean", xin.mean), ("in_std", xin.std), ("out_mean", xout.mean), ("out_std", xout.std)):
            a = v.detach().cpu().numpy().astype("<f4")
            arrs[k] = off; blob.append(a); off += a.size
        desc.append({"name": name, "activation": act, "layers": layers, **arrs,
                     "in": layers[0]["in"], "out": layers[-1]["out"]})
    header = json.dumps({"format": "LMM1", "networks": desc, **meta}, separators=(",", ":")).encode()
    with open(path, "wb") as f:
        f.write(b"LMM1")
        f.write(struct.pack("<I", len(header)))
        f.write(header)
        f.write(np.concatenate(blob).astype("<f4").tobytes())
    return os.path.getsize(path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", default="/tmp/lmm_data.npz")
    ap.add_argument("--out", default="Data/models/lmm_v1.bin")
    ap.add_argument("--report", default=None)
    ap.add_argument("--iters", type=int, default=60000)
    ap.add_argument("--batch", type=int, default=64)
    ap.add_argument("--seed", type=int, default=385)
    args = ap.parse_args()
    torch.manual_seed(args.seed); np.random.seed(args.seed)
    dev = "cuda" if torch.cuda.is_available() else "cpu"
    D = np.load(args.data)
    X = torch.tensor(D["X"], device=dev); Y = torch.tensor(D["Y"], device=dev)
    parents = [int(p) for p in D["parents"]]; offsets = torch.tensor(D["offsets"], device=dev)
    starts, lengths, loops = D["starts"], D["lengths"], D["loops"]
    nb = len(parents); ny = Y.shape[1]; nx = X.shape[1]
    P = fk(Y, parents, offsets).reshape(len(Y), -1)
    t0 = time.time()
    log = lambda *a: print("[%5.0fs]" % (time.time() - t0), *a, flush=True)

    # ---- 1. compressor + decompressor --------------------------------------------------------
    nYP, nY, nX = Norm(torch.cat([Y, P], 1)).to(dev), Norm(Y).to(dev), Norm(X).to(dev)
    comp = mlp(ny + P.shape[1], 512, LATENT, 2).to(dev)
    dec = mlp(nx + LATENT, 512, ny, 2).to(dev)
    opt = torch.optim.AdamW(list(comp.parameters()) + list(dec.parameters()), lr=1e-3, weight_decay=1e-3)
    sched = torch.optim.lr_scheduler.ExponentialLR(opt, 0.99 ** (1000 / args.iters * 100 / 100))
    ia, ib = pair_index(starts, lengths, loops, 1)
    ia, ib = torch.tensor(ia, device=dev), torch.tensor(ib, device=dev)
    zs = Norm(torch.zeros(1, LATENT) + torch.randn(64, LATENT)).to(dev)     # placeholder, replaced below
    for it in range(args.iters):
        k = torch.randint(len(ia), (args.batch,), device=dev)
        i2 = torch.stack([ia[k], ib[k]], 1).reshape(-1)
        yp = torch.cat([Y[i2], P[i2]], 1)
        z = comp((yp - nYP.mean) / nYP.std)
        yh = dec(torch.cat([(X[i2] - nX.mean) / nX.std, z], 1)) * nY.std + nY.mean
        ph = fk(yh, parents, offsets)
        pt = P[i2].reshape(-1, nb, 3)
        loss = ((yh - Y[i2]).abs() / nY.std).mean() \
            + 3.0 * (ph - pt).abs().mean() / 0.05 * 0.1 \
            + 2.0 * ((ph[1::2] - ph[0::2]) - (pt[1::2] - pt[0::2])).abs().mean() / 0.01 * 0.1 \
            + 0.01 * z.pow(2).mean() + 0.1 * (z[1::2] - z[0::2]).pow(2).mean()
        opt.zero_grad(); loss.backward(); opt.step()
        if it % 1000 == 999:
            sched.step()
        if it % 5000 == 0:
            log("decompressor", it, float(loss))
    with torch.no_grad():
        Z = torch.cat([comp((torch.cat([Y[s:s + 4096], P[s:s + 4096]], 1) - nYP.mean) / nYP.std)
                       for s in range(0, len(Y), 4096)])
    XZ = torch.cat([X, Z], 1)
    nXZ = Norm(XZ).to(dev)
    # dec input normalisation must be [X normalised, raw Z]: fold into one Norm for export
    dec_in = Norm(XZ).to(dev)
    dec_in.mean[:nx] = nX.mean; dec_in.std[:nx] = nX.std; dec_in.mean[nx:] = 0; dec_in.std[nx:] = 1

    # ---- 2. stepper ----------------------------------------------------------------------------
    W = torch.tensor(windows(starts, lengths, loops, WINDOW), device=dev)
    dXZ = (XZ[ib] - XZ[ia])
    nD = Norm(dXZ).to(dev)
    step = mlp(nx + LATENT, 256, nx + LATENT, 2).to(dev)
    opt = torch.optim.AdamW(step.parameters(), lr=1e-3, weight_decay=1e-3)
    sched = torch.optim.lr_scheduler.ExponentialLR(opt, 0.99)
    for it in range(args.iters):
        w = W[torch.randint(len(W), (args.batch,), device=dev)]
        cur = XZ[w[:, 0]]
        pred = [cur]
        for j in range(1, WINDOW):
            cur = cur + step((cur - nXZ.mean) / nXZ.std) * nD.std + nD.mean
            pred.append(cur)
        pred = torch.stack(pred, 1); tgt = XZ[w]
        loss = ((pred - tgt).abs() / nXZ.std).mean() \
            + 2 * (((pred[:, 1:] - pred[:, :-1]) - (tgt[:, 1:] - tgt[:, :-1])).abs() / nXZ.std).mean()
        opt.zero_grad(); loss.backward(); opt.step()
        if it % 1000 == 999:
            sched.step()
        if it % 5000 == 0:
            log("stepper", it, float(loss))

    # ---- 3. projector ----------------------------------------------------------------------------
    proj = mlp(nx, 256, nx + LATENT, 4).to(dev)
    opt = torch.optim.AdamW(proj.parameters(), lr=1e-3, weight_decay=1e-3)
    sched = torch.optim.lr_scheduler.ExponentialLR(opt, 0.99)
    Xn2 = (X * X).sum(1)

    def nearest(q):
        d = (q * q).sum(1, keepdim=True) + Xn2[None] - 2 * q @ X.T
        return d.argmin(1)

    for it in range(args.iters):
        k = torch.randint(len(X), (args.batch,), device=dev)
        q = X[k] + torch.randn(args.batch, 1, device=dev).abs() * torch.randn_like(X[k]) * .5
        with torch.no_grad():
            tgt = XZ[nearest(q)]
        out = proj((q - nX.mean) / nX.std) * nXZ.std + nXZ.mean
        loss = ((out - tgt).abs() / nXZ.std).mean() + .3 * ((out[:, :nx] - q).norm(dim=1) - (tgt[:, :nx] - q).norm(dim=1)).abs().mean()
        opt.zero_grad(); loss.backward(); opt.step()
        if it % 1000 == 999:
            sched.step()
        if it % 5000 == 0:
            log("projector", it, float(loss))

    # ---- evaluation ----------------------------------------------------------------------------
    rep = {"frames": len(X), "clips": len(starts), "iters": args.iters, "device": dev}
    with torch.no_grad():
        yh = torch.cat([dec(torch.cat([(X[s:s + 4096] - nX.mean) / nX.std, Z[s:s + 4096]], 1)) * nY.std + nY.mean
                        for s in range(0, len(X), 4096)])
        Rt = sixd_to_mat(Y[:, :nb * 6].reshape(-1, nb, 6)); Rh = sixd_to_mat(yh[:, :nb * 6].reshape(-1, nb, 6))
        cosang = ((Rt.transpose(-1, -2) @ Rh).diagonal(dim1=-2, dim2=-1).sum(-1) - 1) / 2
        ang = torch.rad2deg(torch.arccos(cosang.clamp(-1, 1)))
        pe = (fk(yh, parents, offsets) - P.reshape(-1, nb, 3)).norm(dim=-1) * 100
        rep["decompressor_rot_err_deg"] = {"mean": float(ang.mean()), "p95": float(ang.flatten().quantile(.95)),
                                           "max": float(ang.max())}
        rep["decompressor_pos_err_cm"] = {"mean": float(pe.mean()), "p95": float(pe.flatten().quantile(.95))}
        # stepper drift: roll 20 and 60 frames from every window start, decompress, compare positions
        for horizon in (20, 60):
            Wh = torch.tensor(windows(starts, lengths, loops, horizon), device=dev)[::7]
            cur = XZ[Wh[:, 0]]
            for j in range(1, horizon):
                cur = cur + step((cur - nXZ.mean) / nXZ.std) * nD.std + nD.mean
            yr = dec(torch.cat([(cur[:, :nx] - nX.mean) / nX.std, cur[:, nx:]], 1)) * nY.std + nY.mean
            e = (fk(yr, parents, offsets) - P[Wh[:, -1]].reshape(-1, nb, 3)).norm(dim=-1).mean(-1) * 100
            rep["stepper_drift_cm_%df" % horizon] = {"mean": float(e.mean()), "p95": float(e.quantile(.95))}
        # projector: on database rows (exact) and on noisy queries
        for name, noise in (("exact", 0.0), ("noisy", .5)):
            q = X + torch.randn_like(X) * noise
            nn_i = nearest(q)
            out = proj((q - nX.mean) / nX.std) * nXZ.std + nXZ.mean
            same = (nearest(out[:, :nx]) == nn_i).float().mean()
            cost_gap = (out[:, :nx] - q).norm(dim=1) - (X[nn_i] - q).norm(dim=1)
            rep["projector_" + name] = {"same_row_pct": float(same) * 100, "extra_cost_mean": float(cost_gap.mean())}
    db_bytes = (Y.numel() + X.numel()) * 4
    nets = {"decompressor": (dec, dec_in, nY, "relu"), "stepper": (step, nXZ, nD, "relu"),
            "projector": (proj, nX, nXZ, "relu")}
    meta = {"latent": LATENT, "features": nx, "pose": ny, "bones": nb, "fps": 30,
            "pose_layout": "18 x rot6d (bone order of soccer_rig.json), hips translation xyz, root vel x/z, yaw rate",
            "feature_layout": "MotionFeatureLayout v2 (24), z-scored with motion_features.json and scaled by sqrt(weight)",
            "trained_on": sorted(set(str(s) for s in D["clip_sources"])), "trained_clips": int(len(starts)),
            "paper": "Holden et al. 2020, Learned Motion Matching (original implementation)", "issue": 385,
            "feature_norm": {"mean": D["feat_mean"].tolist(), "std": D["feat_std"].tolist(), "scale": D["feat_w"].tolist()}}
    size = export(args.out, nets, meta)
    rep["weights_bytes"] = size
    rep["database_bytes"] = int(db_bytes)
    # parity vectors for the C# test
    with torch.no_grad():
        k = torch.arange(0, len(X), max(1, len(X) // 8))[:8].to(dev)
        tv = {"decompressor_in": XZ[k], "stepper_in": XZ[k], "projector_in": X[k]}
        tv["decompressor_out"] = dec((tv["decompressor_in"] - dec_in.mean) / dec_in.std) * nY.std + nY.mean
        tv["stepper_out"] = step((tv["stepper_in"] - nXZ.mean) / nXZ.std) * nD.std + nD.mean
        tv["projector_out"] = proj((tv["projector_in"] - nX.mean) / nX.std) * nXZ.std + nXZ.mean
    json.dump({k: v.cpu().numpy().round(6).tolist() for k, v in tv.items()},
              open(os.path.splitext(args.out)[0] + "_testvectors.json", "w"), separators=(",", ":"))
    rp = args.report or os.path.splitext(args.out)[0] + "_report.json"
    json.dump(rep, open(rp, "w"), indent=1)
    log(json.dumps(rep, indent=1))


if __name__ == "__main__":
    main()
