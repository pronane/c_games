#!/usr/bin/env python3
"""Synthetic people (v11.49): the squad spread, prompts that can't ask for a real person, provenance. No GPU."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import synthpeople as SP  # noqa: E402

fails = 0


def rec(name, ok, info=""):
    global fails
    fails += not ok
    print("%s  %s %s" % ("PASS" if ok else "FAIL", name, info))


people = SP.sample(24, seed=7)
rec("24 invented adults, every skin tone, heights 1.70-1.95 m, ages 20-35",
    len(people) == 24 and {p["skin"] for p in people} == set(SP.SKIN)
    and all(1.70 <= p["height_m"] <= 1.95 and 20 <= p["age"] <= 35 for p in people))
rec("sampling is repeatable", SP.sample(24, seed=7) == people and SP.sample(24, seed=8) != people)
pr = SP.prompts(people[0])
rec("a portrait and a full-body prompt, adult, front view, plain backdrop",
    set(pr) == {"portrait", "body"} and "year old man" in pr["portrait"] and "front view" in pr["portrait"]
    and "full body" in pr["body"] and "background" in pr["body"])
bad = 0
for p in ("portrait of a man who looks like a famous striker", "a Real Madrid player", "resembling Messi",
          "a man in a Nike shirt", "FIFA cover star"):
    try:
        SP.check_prompt(p)
    except ValueError:
        bad += 1
rec("prompts naming a real person, team or brand are refused", bad == 5, bad)
rec("every generated prompt passes the check", all(SP.check_prompt(v) for p in people for v in SP.prompts(p).values()))
rec("the negative prompt keeps out children and text", "child" in SP.NEGATIVE and "text" in SP.NEGATIVE)
r = SP.provenance(people[0], "portrait", pr["portrait"], 896, 1152, 40, 6.0, "ab")
rec("provenance: synthetic, the model and its licence, seed, prompt, commercial / training / redistribution yes",
    r["source"] == "synthetic" and r["generator"] == SP.MODEL and r["generator_licence"] == SP.MODEL_LICENCE
    and r["seed"] == people[0]["seed"] and r["ml_training"] == "yes" and r["redistribution"] == "yes"
    and r["likeness"].startswith("none"))
# v11.53 athletic bodies: head kept, height clamped, the rest within BODY_CAP of the template
import numpy as np  # noqa: E402
rng = np.random.default_rng(1)
Vt = np.c_[rng.uniform(-.2, .2, 400), np.linspace(0, 1.76, 400), rng.uniform(-.1, .1, 400)]
J = np.zeros((400, 4), int); W = np.zeros((400, 4)); W[:, 0] = 1
J[Vt[:, 1] > 1.5, 0] = 1                                   # joint 1 = head
disp = np.zeros_like(Vt); disp[:, 2] += .08 * (Vt[:, 1] < 1.2)   # a belly 8 cm deep below the chest
disp[Vt[:, 1] > 1.5, 0] += .01                              # the person's face
disp[:, 1] += Vt[:, 1] * .15                                # a 2.02 m person
d2 = SP.athletic_disp(Vt, disp, J, W, ["pelvis", "head"])
V2 = Vt + d2
body = Vt[:, 1] < 1.5
base = Vt * (SP.ATHLETE_HEIGHT[1] / 1.76)
rec("athletic body: height clamped to the squad range, belly capped, the head the person's own",
    np.abs(V2[body] - base[body]).max() <= SP.BODY_CAP + 1e-6 and np.allclose(V2[~body], (Vt + disp)[~body], atol=1e-5)
    and np.abs(disp[body] - (base[body] - Vt[body])).max() > .05,
    "body off template %.3f m" % np.abs(V2[body] - base[body]).max())
print("%d failed" % fails)
sys.exit(1 if fails else 0)
