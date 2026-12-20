#!/usr/bin/env python3
"""Train the shared learned motion-matching metric (#831).

Self-supervised contrastive training on the shipped, licence-clean clip set
(gaelic_player.glb + hurler_home.glb — generated in Sprite Forge; see
shared/arena_motion/runtime_inventory.json). For each sampled time t the query
carries the near-future intent (desired velocity/facing at t+0.25 s); the true
continuation row at t+0.2 s is the positive; other bank rows are negatives.

Features follow shared/arena_motion am_build_features semantics, evaluated in
a facing-root XZ basis (root = hips/pelvis; facing = pelvis->head XZ, falling
back to travel direction). Emits:

  shared/arena_motion/models/gait_v1.amlm      versioned model + provenance
  shared/arena_motion/tests/data/mm_scenarios.amsc   held-out A/B scenarios
  shared/arena_motion/tests/data/training_report.json

Only the model file is committed; scenarios are regenerable with a fixed seed.
"""
from __future__ import annotations

import hashlib
import json
import os
import struct
import sys
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
SF_ROOT = os.path.dirname(HERE)
REPO = os.path.dirname(SF_ROOT)
sys.path.insert(0, SF_ROOT)

from sforge import motion_sidecar as ms  # noqa: E402

GLBS = [
    os.path.join(REPO, "Gaelic_Football_3d", "assets", "models", "gaelic_player.glb"),
    os.path.join(REPO, "Hurling_3d", "assets", "hurler_home.glb"),
]
GRID_HZ = 30.0   # internal sampling; the bank keeps every 2nd row (15 Hz) so
                 # queries (odd rows) never coincide with a bank row and the
                 # bank fits AM_MAX_ROWS (4096) in the shared core
INTENT_S = 0.25
POSITIVE_S = 0.20
NEGATIVES = 32
SEED = 20261129
DIMS = 24

MODEL_PATH = os.path.join(REPO, "shared", "arena_motion", "models", "gait_v1.amlm")
SCEN_PATH = os.path.join(REPO, "shared", "arena_motion", "tests", "data", "mm_scenarios.amsc")
REPORT_PATH = os.path.join(REPO, "shared", "arena_motion", "tests", "data", "training_report.json")


# ---------------------------------------------------------------- sampling

def build_features(foot8, vx, vz, yaw_rate, dvx, dvz, dyaw, ttc):
    """numpy mirror of am_build_features (semantic parity; the A/B harness
    re-evaluates features through the real C path)."""
    out = np.zeros(DIMS, dtype=np.float64)
    out[:8] = foot8
    out[8], out[9], out[10] = vx, vz, yaw_rate
    for i, t in enumerate((0.2, 0.4, 0.6)):
        gain = (1.0 - np.exp(-4.0 * t)) * 0.25
        yaw = dyaw * t
        out[11 + i * 2] = dvx * t + (vx - dvx) * gain
        out[12 + i * 2] = dvz * t + (vz - dvz) * gain
        out[17 + i * 2] = np.sin(yaw)
        out[18 + i * 2] = np.cos(yaw)
    out[23] = min(ttc, 1.5)
    return out


def sample_clip(sampler, node_of):
    """-> list of (t, feature) rows for one clip at GRID_HZ, or []. Sampled by
    hijacking the sampler's time grid and reusing its FK world evaluation."""
    dur = sampler.duration
    if not np.isfinite(dur) or dur <= POSITIVE_S + INTENT_S + 0.05:
        return []
    grid = np.arange(0.0, dur + 1e-6, 1.0 / GRID_HZ)
    if len(grid) < 8:
        return []
    saved = sampler.times
    sampler.times = grid
    sampler.n = len(grid)
    try:
        worlds = sampler.worlds()
    finally:
        sampler.times, sampler.n = saved, len(saved)

    def pick(*names):
        for nm in names:
            if nm in worlds:
                return worlds[nm]
        return None

    pelvis = pick("pelvis", "hips")
    foot_l = pick("foot_l", "L_foot")
    foot_r = pick("foot_r", "R_foot")
    head = pick("head")
    if pelvis is None or foot_l is None or foot_r is None or head is None:
        return []
    n = len(grid)
    dt = 1.0 / GRID_HZ

    # facing: pelvis->head XZ, fallback to travel direction, hold last valid
    facing = np.zeros((n, 2))
    last = np.array([0.0, 1.0])
    for k in range(n):
        d = head[k, [0, 2]] - pelvis[k, [0, 2]]
        norm = np.hypot(d[0], d[1])
        if norm > 0.05:
            last = d / norm
        facing[k] = last
    for k in range(n):
        if np.hypot(*(head[k, [0, 2]] - pelvis[k, [0, 2]])) <= 0.05:
            v = pelvis[min(k + 1, n - 1), [0, 2]] - pelvis[max(k - 1, 0), [0, 2]]
            if np.hypot(v[0], v[1]) > 1e-4:
                facing[k] = v / np.hypot(v[0], v[1])

    def root_frame(pos, k):
        """world XZ -> facing-root XZ at frame k."""
        f = facing[k]
        r = np.array([-f[1], f[0]])  # right = rotate facing by +90deg
        rel = pos[[0, 2]] - pelvis[k, [0, 2]]
        return np.array([rel @ r, rel @ f])  # (right, forward)

    yaw = np.unwrap(np.arctan2(facing[:, 0], facing[:, 1]))
    rows = []
    for k in range(n):
        t = grid[k]
        if t + POSITIVE_S + INTENT_S > dur:
            break
        k3 = min(k + 1, n - 1)

        def root_vel(kk):
            v = (pelvis[kk, [0, 2]] - pelvis[max(kk - 1, 0), [0, 2]]) / dt
            f = facing[kk]
            r = np.array([-f[1], f[0]])
            return np.array([v @ r, v @ f])

        def foot_state(pos, vel):
            p = root_frame(pos, k)
            f = facing[k]
            r = np.array([-f[1], f[0]])
            vg = vel
            return np.array([p[0], p[1], vg @ r, vg @ f])

        fl_vel = (foot_l[k3, [0, 2]] - foot_l[max(k - 1, 0), [0, 2]]) / dt
        fr_vel = (foot_r[k3, [0, 2]] - foot_r[max(k - 1, 0), [0, 2]]) / dt
        foot8 = np.concatenate([foot_state(foot_l[k], fl_vel), foot_state(foot_r[k], fr_vel)])
        rv = root_vel(k3)
        yaw_rate = (yaw[k3] - yaw[max(k - 1, 0)]) / dt

        ki = min(k + int(round(INTENT_S * GRID_HZ)), n - 1)
        iv = root_vel(ki)
        iyaw = (yaw[ki] - yaw[k]) / max(grid[ki] - grid[k], dt)
        feat = build_features(foot8, rv[0], rv[1], yaw_rate, iv[0], iv[1], iyaw, 1.5)
        if not np.all(np.isfinite(feat)):
            continue
        rows.append((float(t), feat))
    return rows


def sample_all():
    """-> bank rows [(clip_id, t, feat)] + clip names, per clip."""
    bank = []          # (clip_id, t, feat24)
    names = []
    per_clip = {}      # clip_id -> [(t, feat)]
    for glb in GLBS:
        if not os.path.exists(glb):
            print("skip missing %s" % glb, file=sys.stderr)
            continue
        doc, buf = ms._read_glb(glb)
        _, _, jidx = ms._finger_map(doc)
        tag = os.path.basename(glb).replace(".glb", "")
        for anim in doc.get("animations", []):
            cname = "%s:%s" % (tag, anim.get("name") or "unnamed")
            sampler = ms._ClipSampler(doc, buf, anim)
            rows = sample_clip(sampler, jidx)
            if len(rows) < 8:
                continue
            cid = len(names)
            names.append(cname)
            per_clip[cid] = rows
            for t, f in rows:
                bank.append((cid, t, f))
    return bank, names, per_clip


# ---------------------------------------------------------------- training

def main():
    rng = np.random.default_rng(SEED)
    t0 = time.time()
    bank, clip_names, per_clip = sample_all()
    if len(per_clip) < 6:
        print("not enough clips sampled (%d)" % len(per_clip), file=sys.stderr)
        return 1
    if (len(bank) + 1) // 2 > 4096:
        print("bank %d rows exceeds AM_MAX_ROWS 4096 — lower GRID_HZ" % (len(bank) // 2), file=sys.stderr)
        return 1
    feats = np.stack([f for _, _, f in bank]).astype(np.float64)   # (N,24)
    clip_of = np.array([c for c, _, _ in bank], dtype=np.int64)
    times = np.array([t for _, t, _ in bank])
    n_rows = feats.shape[0]

    # held-out eval split: every 5th clip (by sorted name) never appears in
    # training pairs but its rows stay searchable in the bank.
    order = sorted(range(len(clip_names)), key=lambda i: clip_names[i])
    held = {cid for rank, cid in enumerate(order) if rank % 5 == 0}
    train_cids = [cid for cid in range(len(clip_names)) if cid not in held]

    # quantization multipliers from p99 |pairwise diff| on training clips
    diffs = []
    for cid in train_cids:
        idx = np.flatnonzero(clip_of == cid)
        if len(idx) >= 4:
            a = feats[idx[::2]]
            b = feats[idx[1::2]]
            n2 = min(len(a), len(b))
            diffs.append(np.abs(a[:n2] - b[:n2]))
    diffs = np.concatenate(diffs) if diffs else np.abs(feats[:64] - feats[64:128])
    p99 = np.percentile(diffs, 99, axis=0)
    m = np.clip((2.0 ** 14) / np.maximum(p99, 1e-3), 1.0, 16384.0)

    # index spaces: `feats` holds every 30 Hz sample (full); the exported
    # database keeps only even samples (bank, 15 Hz). clip_offsets are FULL ids
    # so queries (odd samples) never coincide with a bank row.
    clip_offsets = {}
    base = 0
    for cid in sorted(per_clip):
        clip_offsets[cid] = base
        base += len(per_clip[cid])

    even_full = np.array([clip_offsets[cid] + j
                          for cid in sorted(per_clip)
                          for j in range(0, len(per_clip[cid]), 2)], dtype=np.int64)
    export_of_full = {int(fi): e for e, fi in enumerate(even_full)}

    def bank_index_at(cid, want_t):
        rows = per_clip[cid]
        best, bd = None, 1e9
        for j in range(0, len(rows), 2):        # even samples = bank
            d = abs(rows[j][0] - want_t)
            if d < bd:
                bd, best = d, j
        return best

    trips = []
    for cid in train_cids:
        rows = per_clip[cid]
        for j in range(1, len(rows), 2):        # odd samples = queries
            t = rows[j][0]
            j_pos = bank_index_at(cid, t + POSITIVE_S)
            if j_pos is None:
                continue
            negs = rng.choice(even_full, size=NEGATIVES)
            trips.append((clip_offsets[cid] + j, clip_offsets[cid] + j_pos, negs))
    if not trips:
        print("no triplets", file=sys.stderr)
        return 1
    q_idx = np.array([t[0] for t in trips], dtype=np.int64)
    p_idx = np.array([t[1] for t in trips], dtype=np.int64)
    n_idx = np.stack([t[2] for t in trips]).astype(np.int64)

    # features in quantized "d units"
    xd = feats * m[None, :]

    L = np.zeros((DIMS, DIMS))
    for i in range(DIMS):
        L[i, i] = 256.0                   # Q15-ish start

    def cost_and_grad(L, d):
        """c = ||L d / 2^16||^2 per row; returns c (B,) and grad contrib."""
        z = d @ L.T / 65536.0             # (B,24) z_i = sum_k L_ik d_k / 2^16
        c = np.sum(z * z, axis=1)
        return c, z

    margin = 1.0
    lr = 0.08
    B = 512
    n_trip = len(q_idx)
    history = []
    for epoch in range(40):
        perm = rng.permutation(n_trip)
        total = 0.0
        active = 0
        for s in range(0, n_trip, B):
            sl = perm[s:s + B]
            qa = xd[q_idx[sl]]                      # (b,24)
            dp = qa - xd[p_idx[sl]]                 # positive diffs
            dn = qa[:, None, :] - xd[n_idx[sl]]     # (b,32,24)
            c_pos, z_pos = cost_and_grad(L, dp)
            c_negs = np.empty((len(sl), NEGATIVES))
            z_negs = np.empty((len(sl), NEGATIVES, DIMS))
            for j in range(NEGATIVES):
                c_negs[:, j], z_negs[:, j] = cost_and_grad(L, dn[:, j, :])
            worst = np.argmax(c_negs, axis=1)
            c_neg = c_negs[np.arange(len(sl)), worst]
            loss = np.maximum(0.0, margin + c_pos - c_neg)
            act = loss > 0
            active += int(np.sum(act))
            total += float(np.sum(loss))
            if not np.any(act):
                continue
            # grad: 2 z d / 2^16 on positive for active; minus on worst negative
            g = np.zeros((DIMS, DIMS))
            b = act.astype(np.float64)
            g += (z_pos * b[:, None]).T @ dp / 65536.0 * 2.0
            dwn = dn[np.arange(len(sl)), worst]
            g -= (z_negs[np.arange(len(sl)), worst] * b[:, None]).T @ dwn / 65536.0 * 2.0
            L -= lr * g
            L = np.tril(L)
        lr *= 0.94
        history.append({"epoch": epoch, "loss": round(total / max(1, n_trip), 6),
                        "active_frac": round(active / max(1, n_trip), 4)})
        if epoch % 5 == 0 or epoch == 39:
            print("epoch %d loss %.4f active %.3f" % (epoch, history[-1]["loss"], history[-1]["active_frac"]))

    # export model (Q15 ints)
    L_q = np.clip(np.round(L), -32767, 32767).astype(np.int64)
    in_scale_q16 = np.clip(np.round(m * 65536.0), 1, 2 ** 30).astype(np.int64)

    shas = []
    for glb in GLBS:
        if os.path.exists(glb):
            shas.append("%s sha256:%s" % (os.path.basename(glb),
                                          hashlib.sha256(open(glb, "rb").read()).hexdigest()[:16]))
    created = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    trainer = "sprite_forge train_learned_match.py v1 (seed %d)" % SEED
    training_data = "; ".join(shas) + " (shipped Sprite Forge clips, %d rows)" % n_rows
    licence = "CLEARED: shipped sprite_forge-generated clips; provenance in shared/arena_motion/runtime_inventory.json"

    os.makedirs(os.path.dirname(MODEL_PATH), exist_ok=True)
    with open(MODEL_PATH, "wb") as f:
        f.write(struct.pack("<IIII", 0x314D4C41, 1, DIMS, 0))
        f.write(struct.pack("<%di" % DIMS, *[int(v) for v in in_scale_q16]))
        f.write(struct.pack("<%di" % (DIMS * DIMS), *[int(v) for v in L_q.reshape(-1)]))
        body = b"".join([
            struct.pack("<%di" % DIMS, *[int(v) for v in in_scale_q16]),
            struct.pack("<%di" % (DIMS * DIMS), *[int(v) for v in L_q.reshape(-1)]),
        ])
        f.write(hashlib.sha256(body).digest())
        f.write(trainer.encode()[:63].ljust(64, b"\0"))
        f.write(training_data.encode()[:255].ljust(256, b"\0"))
        f.write(licence.encode()[:127].ljust(128, b"\0"))
        f.write(created.encode()[:31].ljust(32, b"\0"))

    # scenarios: held-out queries (odd samples) + bank (even samples)
    os.makedirs(os.path.dirname(SCEN_PATH), exist_ok=True)
    held_cids = sorted(held)
    queries = []
    for cid in held_cids:
        rows = per_clip[cid]
        for j in range(1, len(rows), 2):
            t = rows[j][0]
            j_pos = bank_index_at(cid, t + POSITIVE_S)
            if j_pos is None:
                continue
            # query = state at t (intent toward t+0.25); truth = bank row at t+0.2
            queries.append((clip_offsets[cid] + j_pos, rows[j][1]))
    with open(SCEN_PATH, "wb") as f:
        f.write(struct.pack("<IIIIII", 0x43534D41, 1, DIMS,
                            len(even_full), len(queries), len(clip_names)))
        for name in clip_names:
            b = name.encode()[:255]
            pad = (4 - ((len(b) + 1) % 4)) % 4
            f.write(struct.pack("<B", len(b)) + b + b"\0" * pad)
        for fi in even_full:
            cid = int(clip_of[fi])
            f.write(struct.pack("<iiiif", cid, 0, 0, 0, float(times[fi])))
            f.write(struct.pack("<%df" % DIMS, *[float(v) for v in feats[fi]]))
        for (truth_full, qf) in queries:
            f.write(struct.pack("<%df" % DIMS, *[float(v) for v in qf]))
            f.write(struct.pack("<iiii", export_of_full[int(truth_full)], 0, 0, 0))

    report = {
        "trainer": trainer,
        "created_utc": created,
        "training_data": training_data,
        "licence": licence,
        "rows_full_hz": n_rows,
        "rows_bank": int(len(even_full)),
        "clips": len(clip_names),
        "held_out_clips": [clip_names[c] for c in held_cids],
        "queries": len(queries),
        "negatives_per_query": NEGATIVES,
        "quant_m": [round(float(v), 3) for v in m],
        "history": history,
        "model": os.path.relpath(MODEL_PATH, REPO),
        "model_sha256": hashlib.sha256(open(MODEL_PATH, "rb").read()).hexdigest(),
        "scenarios": os.path.relpath(SCEN_PATH, REPO),
        "seconds": round(time.time() - t0, 1),
    }
    with open(REPORT_PATH, "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1, sort_keys=True)
        f.write("\n")
    print("model  %s (%s)" % (MODEL_PATH, report["model_sha256"][:16]))
    print("scenarios %s (%d bank rows, %d queries)" % (SCEN_PATH, len(even_full), len(queries)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
