#!/usr/bin/env python3
"""Bring the Gaelic game's own moves into the motion library (v11.54).

    (in the game folder) python3 tools/export_moves.py OUT, with OUT the src/gaelic_game folder below
    python tools/import_gaelic_moves.py

Reads motion_library_owned/src/gaelic_game/*.bvh and moves.json, and writes motion_library_owned/gf_<move>.json. Each
clip keeps the fraction of its length at which the ball is struck (`events.ball_contact`, `throw_release` for a
hand-pass) and the ball's place until then (`ball_track`: metres, z towards the target)."""
from __future__ import annotations

import json
import math
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from sforge import motionlib, rig  # noqa: E402

OWNED = os.path.join(ROOT, "motion_library_owned")
SRC = os.path.join(OWNED, "src", "gaelic_game")
MOVES = {
    "hand_pass_right": ("Passing", "Gaelic hand-pass: the ball still on the left palm, the right hand back past the hip and through it from underneath."),
    "hand_pass_left": ("Passing", "Gaelic hand-pass struck with the left hand."),
    "punt_right": ("Kicking", "Kick from the hands on the run: dropped from the right hand on to the right instep, toe pointed, leg through."),
    "punt_left": ("Kicking", "Kick from the hands on the run, left foot."),
    "free_right": ("Set piece", "Free from the hands, right foot: a low run-up from the left, the arm out, a low drop, boot up across him, head down."),
    "free_left": ("Set piece", "Free from the hands, left foot, from the right."),
    "free_ground_right": ("Set piece", "Free off the ground, right foot: waits bent forward, a longer low run, arm thrown high, folds down over the ball."),
    "free_ground_left": ("Set piece", "Free off the ground, left foot."),
    "low_shot_right": ("Kicking", "Low shot for goal, right foot: bent over it, a late low drop, the boot no higher than the knee."),
    "low_shot_left": ("Kicking", "Low shot for goal, left foot."),
    "kickout_grass": ("Goalkeeper", "Kick-out off the grass: far arm thrown up, foot planted beside the ball, body leaning away, leg across him."),
    "kickout_tee": ("Goalkeeper", "Kick-out off a tee: the same strike with a much higher follow-through."),
    "keeper_set": ("Goalkeeper", "Goalkeeper set for a shot: tall, feet narrow, on his toes, hands at the waist, head forward."),
    "save_catch": ("Goalkeeper", "Catch at head height: a step, both hands out in front of him, then into the chest."),
    "save_high": ("Goalkeeper", "High catch: pushes off and takes it at the top, then into the chest."),
    "save_low": ("Goalkeeper", "Low save: down behind the ball on one knee, both hands to it, and up with it."),
    "block_kick": ("Defending", "Blocks a kick: down beside the line of it, both arms out straight and parallel, the ball met on the palms out in front of him."),
    "dive_low_left": ("Goalkeeper", "Full-length dive along the ground to his left, both hands to the ball, and up again."),
    "dive_low_right": ("Goalkeeper", "Full-length dive along the ground to his right."),
    "dive_high_left": ("Goalkeeper", "Full-length dive to his left at chest height, and up again."),
    "dive_high_right": ("Goalkeeper", "Full-length dive to his right at chest height."),
    "palm_goal": ("Attacking", "Up at the far post on the run: one open palm over and behind a high ball from his right, and down through it at goal."),
    "punch_goal": ("Attacking", "The same with a closed fist: cocked at the ear and driven through it, knuckles to the ball."),
    "wrestle_under": ("Ground, kneeling", "Down on his knees curled round the ball, which is in his arms and off the grass, rocking and twisting. Goes round; plays with wrestle_over."),
    "wrestle_over": ("Ground, kneeling", "On one knee against the side of him, an arm over his back and a hand in at the ball. Goes round; plays with wrestle_under, same clock."),
    "shield_ball": ("Ground, standing", "Bent over a ball on the grass with his back to the man behind him, feet wide, hands off it, shifting from foot to foot. Goes round; plays with shield_behind."),
    "shield_behind": ("Defending", "The man at his back: leaning on him, a forearm on his back and the other hand going round him. Goes round; plays with shield_ball, same clock."),
    "toe_lift": ("Ground, standing", "Bent over the ball, he gets his toe under it and flicks it up into his hands, then straightens with it at his chest."),
    "gather_bounce": ("Ground, standing", "On the run: bends to a ball bouncing at his shins, takes it in both hands and brings it to his chest."),
    "chip_up_run": ("Ground, standing", "At a run, upright and never breaking stride: a short sharp dig of the toe under a ball on the grass and it pops up to his waist, into both hands."),
    "sideline_right": ("Set piece", "Sideline kick or a short free, right foot: stands with it, then a step or two and a punt out of the hands. No run-up."),
    "sideline_left": ("Set piece", "Sideline kick or a short free from standing, left foot."),
    "shoulder_in": ("Defending", "Shoulder to shoulder on the run: he leans in to the man on his left, that arm tucked in against his ribs, then runs on upright."),
    "shoulder_taken": ("Defending", "The man who comes off worse: met on his right shoulder at a run, he is knocked off his line to the left, throws that arm out and rights himself."),
    "stop_turn": ("Attacking", "Loses a man at his shoulder: brakes hard off a planted foot, hips nearly to a squat, turns back to his left with the ball low in both hands and runs out of it."),
    "push_off": ("Attacking", "On the run with the ball in his right arm, the open left hand out to the chest of a man beside him, and back in."),
    "punch_high": ("Contesting", "Up in a crowd with no room to catch it: one fist to a high ball from his right, and on ahead of him with it."),
    "palm_down": ("Contesting", "The same with an open palm: down to a man in front of him."),
    "bowled_over": ("Ground, standing", "Bent over the ball and hit from his left: driven a step to his right still doubled over, both hands out low after it, then up again."),
    "call_for_ball": ("Attacking", "He has given it and gone: runs on with one open hand straight up for the return pass, then down again."),
    "lands_on_back": ("Contesting", "Up for a high ball in a crowd and turned over in the air: comes down flat on his back with his arms out to break it, lies with his knees up, then rolls over and gets up."),
    "arms_up": ("Defending", "In the line of a free, the full distance back: on his feet with both arms straight up and apart, swaying a little. Goes round."),
}
LICENCE = {
    "spdx": "LicenseRef-Owned-Meshy", "custom_text": "", "author": "c_games, Gaelic Football 3D",
    "source_url": "https://github.com/pronane/c_games (Gaelic_Football_3d/tools/export_moves.py)",
    "redistribution": "yes", "attribution": "", "ml_training": "unknown",
    "notes": "Worked out in code from the GAA skill cards and from watching coaching videos; nobody was captured. The "
             "run-up and the stance underneath come from the owner's Meshy clips, so it carries their licence.",
}


def man(move, rec, t):
    """His hips `t` seconds in, as the game had them and as the import has them, and how far his hands then are from them."""
    text = open(os.path.join(SRC, move + ".bvh"), encoding="utf-8").read()
    rows = text.split("Frame Time:")[1].splitlines()[1:]
    was = [float(v) / 100 for v in rows[min(round(t * 30), len(rows) - 1)].split()[:3]]
    world = rig.evaluate(min(rec["keys"], key=lambda k: abs(k[0] * rec["duration"] - t))[1]).world
    hips, left, right = ([float(world[n][k, 3]) for k in range(3)] for n in ("hips", "hand_L", "hand_R"))
    return was, hips, math.dist(hips, [(a + b) / 2 for a, b in zip(left, right)])


PALM = 0.13         # metres from between his wrists to the middle of the ball on his palms


def with_him(move, rec, note):
    """The import slides a man back over the middle and has him on another body: the ball goes with him."""
    ball, hit = rec["ball_track"], note["contact_s"]
    if move.startswith("dive"):                     # as far out as this man gets his hands, and the same way
        was, now, reach = man(move, rec, hit)
        met = min(ball, key=lambda b: abs(b[0] - hit))[1:]
        arm = (reach + PALM) / math.dist(met, was)
        by = [now[k] + (met[k] - was[k]) * arm - met[k] for k in range(3)]
        for b in ball:
            u = min(max((b[0] - hit + 0.35) / 0.35, 0.0), 1.0)
            b[1:] = [round(b[1] + by[0], 4), round(b[2] + by[1] * u * u * (3 - 2 * u), 4), round(b[3] + by[2], 4)]
    elif move.startswith(("free_", "sideline", "kickout")):     # in his hands it stays there; on the grass it stays where his boot meets it
        for b in ball:
            was, now, _ = man(move, rec, b[0] if move in ("free_left", "free_right", "sideline_left", "sideline_right") else hit)
            b[1], b[3] = round(b[1] + now[0] - was[0], 4), round(b[3] + now[2] - was[2], 4)


def main():
    notes = json.load(open(os.path.join(SRC, "moves.json"), encoding="utf-8"))
    for move, (category, desc) in MOVES.items():
        name = "gf_" + move
        motionlib.import_file(os.path.join(SRC, move + ".bvh"), name=name, library=OWNED, licence=LICENCE,
                              loop=move in ("keeper_set", "arms_up") or move.startswith(("wrestle", "shield")), category=category, cycle=False, legs=move in ("lands_on_back",))
        path = os.path.join(OWNED, name + ".json")
        rec, note = json.load(open(path, encoding="utf-8")), notes[move]
        rec["desc"], rec["category"] = desc, category
        if note["contact_s"] is not None:
            at = round(note["contact_s"] / rec["duration"], 4)
            rec["events"] = {"throw_release" if "hand_pass" in move else "ball_contact": at}
            rec["ball_track"] = [[round(i / note["fps"], 4)] + b for i, b in enumerate(note["ball_m"]) if b]
            with_him(move, rec, note)
        with open(path, "w", encoding="utf-8") as f:
            json.dump(rec, f, indent=1)
            f.write("\n")
        print(name, rec["duration"], rec.get("events"))


if __name__ == "__main__":
    main()
