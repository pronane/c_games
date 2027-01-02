#!/usr/bin/env python3
"""The hurling game's own moves, swing recipe, helmet and hurley in Sprite Forge. No GPU, no game files.

    python tools/test_hurling_moves.py

  1 every BVH in motion_library_owned/src/hurling_game has its clip, licensed, and passes check_motion
  2 the technique is there: hurley up, then down on to the ball at knee height; the lift is off the hurley; a hand pass is struck
  3 the hurling packs play them first
  4 the recipe is whole, the helmet has no peak and hides what is under it, and the bas is within the rule (13 cm)
  5 the fifteen men are there, and `wear` puts back a sleeve the picture left out"""
from __future__ import annotations

import json
import os
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
from sforge import herofit as HF, hurling_gear as HG, hurling_swing as HS, rig  # noqa: E402
from sforge.library import validate_licence  # noqa: E402

OWNED = os.path.join(ROOT, "motion_library_owned")
SRC = os.path.join(OWNED, "src", "hurling_game")
MOVES = sorted(f[:-4] for f in os.listdir(SRC) if f.endswith(".bvh"))
failed = 0


def check(what, ok, more=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + (f"  ({more})" if more else ""))
    failed += not ok


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


REC = {m: load(os.path.join(OWNED, f"hg_{m}.json")) for m in MOVES}
check("eight moves", len(MOVES) == 8, ", ".join(MOVES))
for m in MOVES:
    bad = validate_licence(REC[m]["licence"])
    check(f"hg_{m} has its licence", not bad and (m == "hand_pass" or "mocap.cs.cmu.edu" in REC[m]["licence"]["attribution"]), str(bad or ""))
r = subprocess.run([sys.executable, os.path.join(HERE, "check_motion.py")] + [os.path.join(OWNED, f"hg_{m}.json") for m in MOVES],
                   capture_output=True, text=True)
check("all pass check_motion", r.returncode == 0, r.stdout.strip().splitlines()[-1])

for m in ("strike", "strike_run", "puckout", "free"):
    rec = REC[m]
    hit = rec["events"]["ball_contact"] * rec["duration"]
    stick = np.array(rec["hurley_track"])
    ball = np.array(rec["ball_track"])
    at = stick[np.argmin(abs(stick[:, 0] - hit))]
    met = float(np.linalg.norm(ball[-1, 1:] - at[4:]))
    top = stick[stick[:, 0] < hit][:, 5].max()
    before = stick[(stick[:, 0] < hit - 0.05) & (stick[:, 0] > hit - 0.12)][:, 5].min()
    check(f"hg_{m}: struck at knee height", 0.35 < at[5] < 0.62, f"{at[5]:.2f} m up")
    check(f"hg_{m}: the hurley goes up, then comes down on to it", top > 1.6 and before > at[5] + 0.15, f"up to {top:.2f} m")
    check(f"hg_{m}: the hurley meets the ball", met < 0.20, f"{met:.2f} m, one frame before")
rec = REC["lift"]
stick, ball = np.array(rec["hurley_track"]), np.array(rec["ball_track"])
n = min(len(stick), len(ball))
rise = np.argmax(ball[:n, 2] > 0.12)
off = float(np.linalg.norm(ball[rise, 1:] - stick[rise, 4:]))
check("hg_lift: it leaves the ground off the hurley, not in the hand", off < 0.25, f"{off:.2f} m from the bas as it rises")
rec = REC["hand_pass"]
hit = rec["events"]["throw_release"] * rec["duration"]
gap = max(float(np.linalg.norm(rig.evaluate(min(rec["keys"], key=lambda k: abs(k[0] * rec["duration"] - b[0]))[1]).world["hand_L"][:3, 3] - b[1:]))
          for b in np.array(rec["ball_track"]) if hit - 0.2 < b[0] < hit)
check("hg_hand_pass: the ball is out of the hand before it is struck", gap > 0.25, f"{gap:.2f} m clear")

for pack in ("hurling", "hurling_full"):
    moves = {m["name"]: m for m in load(os.path.join(ROOT, "game_packs", pack + ".json"))["moves"]}
    first = {k: moves[k]["prefer"][0] for k in ("strike", "ground_strike", "puckout", "free", "lift", "hand_pass")}
    check(f"{pack} plays them first", all(v == "hg_" + k for k, v in first.items()), str(first))

spec = HS.recipe()
for name, c in spec["strikes"].items():
    keys = np.array(c["keys"])
    check(f"recipe {name}: in order, and the ground strike's contact lands on this one's",
          bool((np.diff(keys[:, 0]) > 0).all()) and abs(np.interp(c["contact_s"], keys[:, 0], keys[:, 1]) - spec["ground_strike"]["contact_s"]) < 1e-6)

    late = keys[keys[:, 0] > c["contact_s"]]
    check(f"recipe {name}: he does not hold the finish, the hurley comes back down", late[:, 1].max() - late[-1, 1] > 0.05,
          f"{late[:, 1].max() - late[-1, 1]:.3f} s of the downswing")

tb = HF.Tubes()
HG.hurley(tb, (0, 1, 0), (0, -1, 0), (0.8, 0.64, 0.39), (0.1, 0.1, 0.1))
V = tb.arrays()[0]
wide = 2 * np.abs(V[V[:, 1] < 0.45][:, 0] - V[V[:, 1] < 0.45][:, 0].mean()).max()
check("hurley: a broad bas, within 13 cm", 0.11 < wide < 0.135, f"{wide * 100:.1f} cm")
u, v = np.meshgrid(np.linspace(0, 2 * np.pi, 60), np.linspace(-np.pi / 2, np.pi / 2, 30))      # a head: an egg with big hair at the back
head = np.stack([0.080 * np.cos(v) * np.sin(u), 1.68 + 0.125 * np.sin(v), (0.10 + 0.03 * (np.cos(u) < -0.3)) * np.cos(v) * np.cos(u)], -1).reshape(-1, 3)
shell, cage, tuck = HG.helmet(head, (0.1, 0.2, 0.6), (0.7, 0.7, 0.7), floor=1.55)
S, C = shell.arrays()[0], cage.arrays()[0]
face = head[(head[:, 1] < 1.72) & (head[:, 1] > 1.60)]
check("helmet: no peak past the brow", S[:, 2].max() < face[:, 2].max() + 0.035, f"{(S[:, 2].max() - face[:, 2].max()) * 100:.1f} cm")
check("helmet: the cage stands off the face and comes down past the chin", C[:, 2].max() > face[:, 2].max() + 0.015 and C[:, 1].min() < 1.60)
P, hidden = tuck(head)
check("helmet: the crown is under it and the face is not", bool(hidden[head[:, 1] > 1.78].all()) and not hidden[(head[:, 1] < 1.66) & (head[:, 2] > 0.06)].any())
heroes = os.path.join(ROOT, "library_owned", "src", "meshy", "hero", "hurling")
men = load(os.path.join(ROOT, "game_packs", "meshy", "hero_hurling.json"))["identities"]
check("fifteen men, each with his model, prompts and record",
      len(men) == 15 and all(os.path.isfile(os.path.join(heroes, v, n)) for v in men for n in ("rigged.glb", "prompts.json", "provenance.json")))
check("what each man wears is the same in the pack and beside his model",
      all(load(os.path.join(heroes, v, "prompts.json"))["identity"].get("wear") == men[v].get("wear") for v in men))


def sleeve(v, wear):          # how much of the upper arm above the hem is jersey
    h = HF.load_hero(os.path.join(heroes, v, "rigged.glb"))
    st = HF.split_regions(h, wear)
    mid = st["V"][st["F"]].mean(1)
    a, e = h.heads["LeftArm"], h.heads["LeftForeArm"]
    t = (mid - a) @ (e - a) / ((e - a) @ (e - a))
    on = (mid[:, 0] > a[0]) & (t > 0.05) & (t < 0.5) & (np.linalg.norm(mid - a - t[:, None] * (e - a), axis=1) < 0.10)
    return float((st["L"][on] == HF.JERSEY).mean())


was, now = sleeve("v6", None), sleeve("v6", men["v6"]["wear"])
check("wear: a sleeve the picture left bare is cut as jersey", was < 0.5 and now > 0.95, f"{was:.0%} of it, then {now:.0%}")
print("all passed" if not failed else f"{failed} failed")
sys.exit(1 if failed else 0)
