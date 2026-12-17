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


def load_outcome_records(paths):
    """Load {f[12] Q15, k exec-intent, v realised value} JSONL records."""
    fs, ks, vs, ds = [], [], [], []
    for p in paths:
        with open(p) as fh:
            data = fh.read()
        ds.append((os.path.basename(p), hashlib.sha256(data.encode()).hexdigest(), data.count("\n")))
        for line in data.splitlines():
            if not line.strip():
                continue
            r = json.loads(line)
            fs.append(r["f"])
            ks.append(int(r["k"]))
            vs.append(float(r["v"]))
    x = np.asarray(fs, dtype=np.float64) / 32767.0
    return x, np.asarray(ks, dtype=np.int64), np.asarray(vs, dtype=np.float64), ds


def rule_prior_from_features(x):
    """Invert Q15 features to the rule scorer's inputs and evaluate the prior."""
    n = x.shape[0]
    ys = np.zeros((n, OUT_DIMS), dtype=np.float64)
    for i in range(n):
        stamina = clamp01(x[i, 0])
        dist = clamp01(x[i, 1]) * 50.0
        nearest = clamp01(x[i, 2]) * 8.0
        role = int(np.argmax(x[i, 3:8]))
        if x[i, 3 + role] <= 0.0:
            role = 1
        dx = x[i, 10] * 50.0
        dz = x[i, 11] * 50.0
        ys[i] = rule_utilities(stamina, dist, nearest, role, 0, dx, dz)
    return ys


def main_outcome(data_paths):
    """--objective outcome: fit utilities to realised match outcomes with a
    rule prior on non-executed intents. Data = rule-mode CPU matches from the
    per-sport collectors (see AI_INTENT_ML.md). No quality claim here — the
    match-metrics gate evidence per sport is what accepts or rejects this
    variant."""
    global LR
    rng = np.random.default_rng(SEED)
    x_all, k_all, v_all, dataset_info = load_outcome_records(data_paths)
    rule_all = rule_prior_from_features(x_all)
    held = np.arange(x_all.shape[0]) % 5 == 0
    tr, te = ~held, held

    scale = 1.0 / np.sqrt(IN_DIMS)
    params = [
        rng.normal(0.0, scale, (HIDDEN, IN_DIMS)),
        np.zeros(HIDDEN),
        rng.normal(0.0, scale, (OUT_DIMS, HIDDEN)),
        np.zeros(OUT_DIMS),
    ]
    m = [np.zeros_like(p) for p in params]
    vv = [np.zeros_like(p) for p in params]
    t = 0
    prior_w = 0.25
    train_x, train_k, train_v, train_r = x_all[tr], k_all[tr], v_all[tr], rule_all[tr]
    n = train_x.shape[0]
    for epoch in range(EPOCHS):
        w1, b1, w2, b2 = params
        h = relu6(train_x @ w1.T + b1)
        out = np.clip(h @ w2.T + b2, 0.0, 1.0)
        val_err = out[np.arange(n), train_k] - train_v
        loss = float(np.mean(val_err**2) + prior_w * np.mean((out - train_r) ** 2))
        # subgradients (ignore clip/kink boundaries)
        g_out = prior_w * 2.0 * (out - train_r) / n
        g_out[np.arange(n), train_k] += 2.0 * val_err / n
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
            vv[i] = 0.999 * vv[i] + 0.001 * grads[i] ** 2
            mh = m[i] / (1 - 0.9**t)
            vh = vv[i] / (1 - 0.999**t)
            params[i] = params[i] - LR * mh / (np.sqrt(vh) + 1e-8)
        if (epoch + 1) % 80 == 0:
            LR *= 0.5
        if (epoch + 1) % 40 == 0:
            print(f"epoch {epoch+1}: train loss {loss:.6f}")

    pred = forward(params, x_all[te])
    te_k, te_v = k_all[te], v_all[te]
    val_mse = float(np.mean((pred[np.arange(te.sum()), te_k] - te_v) ** 2))
    prior_mse = float(np.mean((pred - rule_all[te]) ** 2))
    print(f"held-out value mse {val_mse:.6f}  rule-prior mse {prior_mse:.6f}")

    q = quantise(params)
    x_q15 = np.clip(round_half_away(x_all * 32767.0), -32768, 32768).astype(np.int64)
    u_q15 = quantised_forward(q, x_q15)
    q_val_mse = float(np.mean((u_q15[te, te_k] / 32768.0 - te_v) ** 2))
    q_val_mae = float(np.mean(np.abs(u_q15[te, te_k] / 32768.0 - te_v)))
    print(f"quantised: value mse {q_val_mse:.6f}  value mae {q_val_mae:.5f}")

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

    data_sha = hashlib.sha256(
        "".join(f"{nme}:{sha}" for nme, sha, _ in dataset_info).encode()
    ).hexdigest()
    prov = (
        hashlib.sha256(body).digest()
        + field("sprite_forge/tools/train_tactical_ai.py", 64)
        + field(
            "CPU-vs-CPU rule-mode matches (seed family 3822) from per-sport "
            f"ai_outcome collectors; dataset-sha {data_sha}; labels = realised 15 s value",
            256,
        )
        + field(
            "CLEARED: data generated by our own simulations and rule AI; "
            "no proprietary or reference footage",
            128,
        )
        + field("2026-11-29T00:00:00Z", 32)
    )
    head = struct.pack("<4I", 0x31494141, 1, IN_DIMS, HIDDEN)
    blob = head + body + prov
    model_path = os.path.join(ROOT, "shared", "sports_core", "models", "tactical_outcome_v1.aai")
    os.makedirs(os.path.dirname(model_path), exist_ok=True)
    with open(model_path, "wb") as f:
        f.write(blob)
    print(f"wrote {model_path} ({len(blob)} bytes, sha256 {hashlib.sha256(blob).hexdigest()})")

    report = {
        "model": "shared/sports_core/models/tactical_outcome_v1.aai",
        "model_sha256": hashlib.sha256(blob).hexdigest(),
        "weights_sha256": hashlib.sha256(body).hexdigest(),
        "trainer": "sprite_forge/tools/train_tactical_ai.py",
        "objective": "outcome",
        "seed": SEED,
        "records": int(x_all.shape[0]),
        "held_out": int(te.sum()),
        "epochs": EPOCHS,
        "architecture": "12-16-7 ReLU6, Q15/Q30 int quantisation",
        "datasets": [{"name": nme, "sha256": sha, "records": rec} for nme, sha, rec in dataset_info],
        "training_data": (
            "rule-mode CPU-vs-CPU matches (seed family 3822) from per-sport collectors; "
            "executed-intent proxy mapping; realised value = 0.6*clip(score_delta/2,0,1) "
            "+ 0.4*possession-fraction over 15 s"
        ),
        "training_licence": (
            "CLEARED: data generated by our own simulations and rule AI; "
            "no proprietary/reference footage"
        ),
        "float_held_out_value_mse": val_mse,
        "float_rule_prior_mse": prior_mse,
        "quantised_value_mse": q_val_mse,
        "quantised_value_mae": q_val_mae,
        "claims": (
            "Outcome-trained variant candidate. No quality claim is made here: the "
            "per-sport match-metrics gate (AI_INTENT_ML.md) accepts or rejects this "
            "model on measured seeded-match evidence against the rule baseline."
        ),
    }
    report_path = os.path.join(ROOT, "shared", "sports_core", "tests", "data", "tactical_outcome_report.json")
    os.makedirs(os.path.dirname(report_path), exist_ok=True)
    with open(report_path, "w") as f:
        json.dump(report, f, indent=2)
        f.write("\n")
    print(f"wrote {report_path}")


if __name__ == "__main__":
    import sys

    args = sys.argv[1:]
    if args and args[0] == "--objective" and len(args) > 1 and args[1] == "outcome":
        rest = args[2:]
        if "--data" not in rest:
            print("usage: train_tactical_ai.py --objective outcome --data <f.jsonl> [...]")
            sys.exit(2)
        i = rest.index("--data")
        paths = []
        j = i + 1
        while j < len(rest) and not rest[j].startswith("--"):
            paths.append(rest[j])
            j += 1
        main_outcome(paths)
    else:
        main()
