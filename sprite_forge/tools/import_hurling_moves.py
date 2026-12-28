#!/usr/bin/env python3
"""Bring the hurling game's own moves into the motion library.

    (in the game folder) python3 tools/export_moves.py OUT, with OUT the src/hurling_game folder below
    python tools/import_hurling_moves.py

Reads motion_library_owned/src/hurling_game/*.bvh and moves.json, and writes motion_library_owned/hg_<move>.json. Each clip
keeps the fraction of its length at which the ball is struck (`events`), the ball's place until then (`ball_track`: seconds,
then metres, z the way he faces) and the hurley (`hurley_track`: seconds, the hand's end, then the middle of the bas)."""
from __future__ import annotations

import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from sforge import motionlib, rig  # noqa: E402

OWNED = os.path.join(ROOT, "motion_library_owned")
SRC = os.path.join(OWNED, "src", "hurling_game")
CMU = "The data used in this project was obtained from mocap.cs.cmu.edu. The database was created with funding from NSF EIA-0196217."
MOVES = {
    "strike": ("Striking", True, "Strike from the hand, standing: hurley up as the ball is thrown, swung down to meet it at knee height, and through."),
    "strike_run": ("Striking", True, "The same strike on the run, the body opened half as far."),
    "puckout": ("Goalkeeper", True, "Puck-out: ball held out, thrown up high, a full swing down through it at the knee."),
    "free": ("Set piece", True, "Free: the ball lifted with the hurley, thrown up off it and struck as it drops."),
    "ground_strike": ("Striking", True, "First-time pull on a ball on the ground."),
    "lift": ("Ball handling", True, "Roll lift in his stride: both hands down on the hurley, the ball scooped up off the bas into the free hand."),
    "hand_pass": ("Passing", False, "Hand pass: the ball thrown up off the free hand and slapped with the open palm. Never carried through, which is a throw."),
    "solo": ("Ball handling", True, "Ball from the hand on to the hurley at a run, hopping on the bas out in front."),
}


def licence(captured):
    return {
        "spdx": "LicenseRef-Owned-Meshy", "custom_text": "", "author": "c_games, Hurling 3D",
        "source_url": "https://github.com/pronane/c_games (Hurling_3d/tools/export_moves.py)",
        "redistribution": "yes", "attribution": CMU if captured else "", "ml_training": "unknown",
        "notes": "The hands, the hurley, the ball and the swing are worked out in code from the GAA Learning coaching cards. "
                 "The stance underneath comes from the owner's Meshy clips" +
                 (", and the legs and trunk from clips fitted to Carnegie Mellon motion capture (free for research and "
                  "commercial use, with the credit given here). The takes themselves are not in this repository." if captured else "."),
    }


def stand(rec, ankle=0.10):
    """The library man's legs are a little shorter than the game's, which leaves him off the floor by as much: put him down."""
    over = min(float(rig.evaluate(k[1]).world[f][1, 3]) for k in rec["keys"] for f in ("foot_L", "foot_R")) - ankle
    for k in rec["keys"]:
        k[1]["lift"] = k[1].get("lift", 0.0) - over
    return over


def main():
    with open(os.path.join(SRC, "moves.json"), encoding="utf-8") as f:
        notes = json.load(f)
    for move, (category, captured, desc) in MOVES.items():
        name, note = "hg_" + move, notes[move]
        motionlib.import_file(os.path.join(SRC, move + ".bvh"), name=name, library=OWNED, licence=licence(captured),
                              loop=False, category=category, cycle=False)
        path = os.path.join(OWNED, name + ".json")
        with open(path, encoding="utf-8") as f:
            rec = json.load(f)
        rec["desc"], rec["category"] = desc, category
        stand(rec)
        if note["contact_s"] is not None:
            rec["events"] = {"throw_release" if move == "hand_pass" else "ball_contact": round(note["contact_s"] / rec["duration"], 4)}
        rec["ball_track"] = [[round(i / note["fps"], 4)] + b for i, b in enumerate(note["ball_m"]) if b]
        rec["hurley_track"] = [[round(i / note["fps"], 4)] + h for i, h in enumerate(note["hurley_m"])]
        with open(path, "w", encoding="utf-8") as f:
            json.dump(rec, f, indent=1)
            f.write("\n")
        print(name, rec["duration"], rec.get("events"))


if __name__ == "__main__":
    main()
