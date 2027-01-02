#!/usr/bin/env python3
"""Learn what each pass is worth from our own matches, and write src/pass_choice_weights.h (#831). Needs numpy.

    make pass-choice-lab
    build/pass_choice_lab collect 10000 2500 a.bin      # about ten minutes each; run a few side by side
    python3 tools/train_pass_choice.py a.bin b.bin
    build/pass_choice_lab duel 2000 400                 # judge it on matches it has not seen

Two small networks, one for hand passes and one for struck ones: 12 facts about a pass in, points better off 20 seconds later
out.  A tenth of the passes are kept back to check it with."""
import os
import sys

import numpy as np

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src", "pass_choice_weights.h")
FEATURES, HIDDEN, EPOCHS, BATCH = 12, 24, 12, 2048


def answer(net, x):
    return np.maximum(x @ net[0].T + net[1], 0) @ net[2] + net[3]


def fit(x, y, rng):
    net = [rng.normal(0, .4, (HIDDEN, FEATURES)), rng.normal(0, .3, HIDDEN), rng.normal(0, .1, HIDDEN), np.array([y.mean()])]
    m, v, step = [np.zeros_like(a) for a in net], [np.zeros_like(a) for a in net], 0
    for epoch in range(EPOCHS):
        rate = 3e-3 * .6 ** epoch
        for i in range(0, len(x), BATCH):
            f, t = x[i:i + BATCH], y[i:i + BATCH]
            a = f @ net[0].T + net[1]
            z = np.maximum(a, 0)
            e = z @ net[2] + net[3] - t
            back = e[:, None] * net[2] * (a > 0)
            grad = [back.T @ f / len(f) + 1e-5 * net[0], back.mean(0), z.T @ e / len(f) + 1e-5 * net[2], np.array([e.mean()])]
            step += 1
            for j, g in enumerate(grad):
                m[j] = .9 * m[j] + .1 * g
                v[j] = .999 * v[j] + .001 * g ** 2
                net[j] -= rate * (m[j] / (1 - .9 ** step)) / (np.sqrt(v[j] / (1 - .999 ** step)) + 1e-8)
    return net


def row(values):
    return "{ " + ", ".join("%.5ff" % v for v in values) + " }"


def main(paths):
    data = np.concatenate([np.fromfile(p, "<f4").reshape(-1, 2 + FEATURES) for p in paths])
    rng = np.random.default_rng(1)
    data = data[rng.permutation(len(data))]
    nets = []
    for kind, name in enumerate(("hand passes", "struck passes")):
        d = data[data[:, 0] == kind]
        x, y, cut = d[:, 2:], d[:, 1] / 3, len(d) * 9 // 10
        nets.append(fit(x[:cut], y[:cut], rng))
        order = np.argsort(answer(nets[-1], x[cut:]))
        print("%s: %d; kept back, worst to best fifth by its own reckoning: %s points" % (
            name, len(d), ", ".join("%.2f" % (3 * y[cut:][i].mean()) for i in np.array_split(order, 5))))
    text = "/* Made by tools/train_pass_choice.py from our own simulated matches. Do not edit by hand. */\n"
    text += "static const float PASS_IN[2][PASS_HIDDEN][PASS_FEATURES] = {\n" + ",\n".join(
        "  {\n" + ",\n".join("    " + row(r) for r in n[0]) + "\n  }" for n in nets) + "\n};\n"
    text += "static const float PASS_IN_BIAS[2][PASS_HIDDEN] = {\n" + ",\n".join("  " + row(n[1]) for n in nets) + "\n};\n"
    text += "static const float PASS_OUT[2][PASS_HIDDEN] = {\n" + ",\n".join("  " + row(n[2]) for n in nets) + "\n};\n"
    text += "static const float PASS_OUT_BIAS[2] = " + row([n[3][0] for n in nets]) + ";\n"
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    print("wrote", OUT)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main(sys.argv[1:])
