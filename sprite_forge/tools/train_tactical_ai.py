#!/usr/bin/env python3
"""Train the shared tactical intent scorer (#831 ML tactical AI programme).

tactical_v1 is an equivalence baseline: a small MLP (12->12->7, ReLU6 hidden)
trained to reproduce the utilities of the shipped rule scorer
(shared/sports_core/ai_intent.c) on seeded synthetic player states. All
training data is generated here (no proprietary/reference footage); labels
come from our own rule scorer, so provenance is clean.

Outputs:
  shared/sports_core/models/tactical_v1.aai          (quantised, C-loadable)
  shared/sports_core/tests/data/tactical_report.json (seed, loss, agreement)

The quantised model is what the C engine loads; the C A/B harness
(shared/sports_core/tests/ai_intent_ml_ab.c) measures the real agreement of
the fixed-point inference against the C rule scorer — that measured number is
the only claim made in AI_INTENT_ML.md.
"""
import hashlib
import json
import os
import struct
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
MODEL_PATH = os.path.join(ROOT, "shared", "sports_core", "models", "tactical_v1.aai")
REPORT_PATH = os.path.join(ROOT, "shared", "sports_core", "tests", "data", "tactical_report.json")

SEED = 20261129
N_STATES = 40000
EPOCHS = 240
LR = 0.02
IN_DIMS, HIDDEN, OUT_DIMS = 12, 16, 7

ROLES = ["forward", "mid", "back", "ruck", "keeper"]


def clamp01(v):
    return max(0.0, min(1.0, v))


def rule_utilities(stamina, dist_ball, nearest_team, role, poss, dx, dz):
    """Python port of ai_score_intents' utility formulas (labels only)."""
    role_score = [0.30] * 7
    if role == 0:  # forward
        role_score[4], role_score[6], role_score[2] = 1.0, 0.90, 0.60
    elif role == 1:  # mid
        role_score[2], role_score[3], role_score[1] = 1.0, 0.95, 0.80
    elif role == 2:  # back
        role_score[5], role_score[0], role_score[3] = 1.0, 0.85, 0.60
    elif role == 3:  # ruck
        role_score[1], role_score[2] = 1.0, 0.70
    elif role == 4:  # keeper
        role_score[0], role_score[5] = 1.0, 0.80

    out = np.zeros(7, dtype=np.float64)
    for k in range(7):
        u_space = clamp01(nearest_team / 8.0)
        u_pressure = clamp01(1.0 - dist_ball / 50.0)
        if k == 1:      # contest
            u_pressure = clamp01(1.0 - dist_ball / 20.0)
        elif k in (5, 3):  # cover, outlet
            u_pressure = clamp01(dist_ball / 30.0)
        elif k == 4:    # lead
            u_pressure = clamp01(0.50 + (dist_ball - 15.0) / 30.0)
        elif k == 0:    # shape
            u_pressure = 0.50
        u_role = clamp01(role_score[k])
        u_fatigue = stamina
        out[k] = clamp01(0.30 * u_space + 0.35 * u_pressure + 0.25 * u_role + 0.10 * u_fatigue)
    return out


def make_features(stamina, dist_ball, nearest_team, role, poss, dx, dz):
    x = np.zeros(IN_DIMS, dtype=np.float64)
    x[0] = clamp01(stamina)
    x[1] = clamp01(dist_ball / 50.0)
    x[2] = clamp01(nearest_team / 8.0)
    x[3 + role] = 1.0
    x[8] = 1.0 if poss >= 0 else 0.0
    x[9] = 1.0 if poss == -1 else 0.0
    x[10] = max(-1.0, min(1.0, dx / 50.0))
    x[11] = max(-1.0, min(1.0, dz / 50.0))
    return x


def generate(rng, n):
    xs = np.zeros((n, IN_DIMS), dtype=np.float64)
    ys = np.zeros((n, OUT_DIMS), dtype=np.float64)
    for i in range(n):
        stamina = rng.random()
        dist_ball = rng.random() * 60.0
        nearest = rng.random() * 12.0
        role = int(rng.integers(0, 5))
        poss = int(rng.integers(-1, 2))
        dx = (rng.random() * 2.0 - 1.0) * 50.0
        dz = (rng.random() * 2.0 - 1.0) * 50.0
        xs[i] = make_features(stamina, dist_ball, nearest, role, poss, dx, dz)
        ys[i] = rule_utilities(stamina, dist_ball, nearest, role, poss, dx, dz)
    return xs, ys


def relu6(z):
    return np.minimum(np.maximum(z, 0.0), 6.0)


def forward(params, x):
    w1, b1, w2, b2 = params
    h = relu6(x @ w1.T + b1)
    return np.clip(h @ w2.T + b2, 0.0, 1.0)


def round_half_away(a):
    return np.where(a >= 0, np.floor(a + 0.5), -np.floor(-a + 0.5))


def quantise(params):
    w1, b1, w2, b2 = params
    q = (
        np.clip(round_half_away(w1 * 32768.0), -2**30, 2**30).astype(np.int64),
        np.clip(round_half_away(b1 * (2**30)), -2**31 + 1, 2**31 - 1).astype(np.int64),
        np.clip(round_half_away(w2 * 32768.0), -2**30, 2**30).astype(np.int64),
        np.clip(round_half_away(b2 * (2**30)), -2**31 + 1, 2**31 - 1).astype(np.int64),
    )
    return q


def quantised_forward(q, x_q15):
    """Mirror ai_ml_infer exactly (integer maths) for pre-export checks."""
    w1, b1, w2, b2 = q
    z = (x_q15 @ w1.T) + b1  # Q30
    h = np.where(z < 0, 0, z) >> 15
    h = np.minimum(h, 6 * 32768).astype(np.int64)
    z2 = (h @ w2.T) + b2
    u = np.where(z2 < 0, 0, z2) >> 15
    return np.minimum(u, 32768)


def main():
    global LR
    rng = np.random.default_rng(SEED)
    xs, ys = generate(rng, N_STATES)
    held = np.arange(N_STATES) % 5 == 0
    train_x, train_y = xs[~held], ys[~held]
    test_x, test_y = xs[held], ys[held]

    # Adam on MSE
    scale = 1.0 / np.sqrt(IN_DIMS)
    params = [
        rng.normal(0.0, scale, (HIDDEN, IN_DIMS)),
        np.zeros(HIDDEN),
        rng.normal(0.0, scale, (OUT_DIMS, HIDDEN)),
        np.zeros(OUT_DIMS),
    ]
    m = [np.zeros_like(p) for p in params]
    v = [np.zeros_like(p) for p in params]
    t = 0
    for epoch in range(EPOCHS):
        w1, b1, w2, b2 = params
        h = relu6(train_x @ w1.T + b1)
        out = np.clip(h @ w2.T + b2, 0.0, 1.0)
        loss = float(np.mean((out - train_y) ** 2))
        # subgradients (ignore the clip/kink boundaries)
        g_out = 2.0 * (out - train_y) / out.shape[0]
        g_out = np.where((out <= 0) | (out >= 1), 0.0, g_out)
        gw2 = g_out.T @ h
        gb2 = g_out.sum(axis=0)
        g_h = g_out @ w2
        g_h = np.where((h <= 0) | (h >= 6), 0.0, g_h)
        gw1 = g_h.T @ train_x
        gb1 = g_h.sum(axis=0)
        grads = [gw1, gb1, gw2, gb2]
        t += 1
        for i in range(4):
            m[i] = 0.9 * m[i] + 0.1 * grads[i]
            v[i] = 0.999 * v[i] + 0.001 * grads[i] ** 2
            mh = m[i] / (1 - 0.9**t)
            vh = v[i] / (1 - 0.999**t)
            params[i] = params[i] - LR * mh / (np.sqrt(vh) + 1e-8)
        if (epoch + 1) % 80 == 0:
            LR *= 0.5
        if (epoch + 1) % 40 == 0:
            print(f"epoch {epoch+1}: train mse {loss:.6f}")

    pred = forward(params, test_x)
    mse = float(np.mean((pred - test_y) ** 2))
    agree = float(np.mean(np.argmax(pred, axis=1) == np.argmax(test_y, axis=1)))
    print(f"held-out mse {mse:.6f}  winner agreement {agree*100:.2f}%")

    # quantise + integer-forward check on Q15 features
    q = quantise(params)
    x_q15 = np.clip(round_half_away(xs * 32767.0), -32768, 32768).astype(np.int64)
    u_q15 = quantised_forward(q, x_q15)
    q_agree = float(np.mean(np.argmax(u_q15[held], axis=1) == np.argmax(test_y, axis=1)))
    q_mae = float(np.mean(np.abs(u_q15[held] / 32768.0 - test_y)))
    print(f"quantised: winner agreement {q_agree*100:.2f}%  mae {q_mae:.5f}")

    # export .aai
    w1, b1, w2, b2 = q
    body = b"".join(
        struct.pack("<i", int(x)) for x in w1.reshape(-1)
    ) + b"".join(struct.pack("<i", int(x)) for x in b1) + b"".join(
        struct.pack("<i", int(x)) for x in w2.reshape(-1)
    ) + b"".join(struct.pack("<i", int(x)) for x in b2)
    def field(data, width):
        data = data if isinstance(data, bytes) else data.encode("utf-8")
        assert len(data) <= width, f"provenance field too long: {len(data)} > {width}"
        return data.ljust(width, b"\0")

    prov = (
        hashlib.sha256(body).digest()
        + field("sprite_forge/tools/train_tactical_ai.py", 64)
        + field("synthetic seeded player states (seed 20261129) labelled by shared/sports_core/ai_intent.c rule scorer", 256)
        + field("CLEARED: synthetic data from this trainer; rule labels from our own scorer; no proprietary or reference footage", 128)
        + field("2026-11-29T00:00:00Z", 32)
    )
    head = struct.pack("<4I", 0x31494141, 1, IN_DIMS, HIDDEN)
    blob = head + body + prov
    os.makedirs(os.path.dirname(MODEL_PATH), exist_ok=True)
    with open(MODEL_PATH, "wb") as f:
        f.write(blob)
    print(f"wrote {MODEL_PATH} ({len(blob)} bytes, sha256 {hashlib.sha256(blob).hexdigest()})")

    report = {
        "model": "shared/sports_core/models/tactical_v1.aai",
        "model_sha256": hashlib.sha256(blob).hexdigest(),
        "weights_sha256": hashlib.sha256(body).hexdigest(),
        "trainer": "sprite_forge/tools/train_tactical_ai.py",
        "seed": SEED,
        "states": N_STATES,
        "held_out": int(held.sum()),
        "epochs": EPOCHS,
        "architecture": "12-16-7 ReLU6, Q15/Q30 int quantisation",
        "training_data": "synthetic seeded player states labelled by shared/sports_core/ai_intent.c",
        "training_licence": "CLEARED: synthetic data; rule labels from our own scorer; no proprietary/reference footage",
        "float_held_out_mse": mse,
        "float_winner_agreement": agree,
        "quantised_winner_agreement": q_agree,
        "quantised_utility_mae": q_mae,
        "claims": (
            "Equivalence baseline only: reproduces the rule scorer's utilities. "
            "No tactical quality claim is made; outcome-trained successors need "
            "measured match-metrics A/B evidence first (AI_INTENT_ML.md)."
        ),
    }
    os.makedirs(os.path.dirname(REPORT_PATH), exist_ok=True)
    with open(REPORT_PATH, "w") as f:
        json.dump(report, f, indent=2)
        f.write("\n")
    print(f"wrote {REPORT_PATH}")


if __name__ == "__main__":
    main()
