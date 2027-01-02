#!/usr/bin/env python3
"""v11.54: the Gaelic game's own moves in the motion library. No GPU, no game files.

    python tools/test_gaelic_moves.py

  1 every BVH in motion_library_owned/src/gaelic_game has its clip, licensed, and passes check_motion
  2 the clip shows the technique it is there for: where the boot, the hands and the ball are when it is struck
  3 left and right versions mirror each other
  4 the full Gaelic pack plays them first"""
from __future__ import annotations

import json
import os
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
from sforge import motionlib            # noqa: E402
from sforge.library import validate_licence  # noqa: E402

OWNED = os.path.join(ROOT, "motion_library_owned")
SRC = os.path.join(OWNED, "src", "gaelic_game")
MOVES = sorted(f[:-4] for f in os.listdir(SRC) if f.endswith(".bvh"))
failed = 0


def check(what, ok, more=""):
    global failed
    print(("ok   " if ok else "FAIL ") + what + (f"  ({more})" if more else ""))
    failed += not ok


def record(move):
    return json.load(open(os.path.join(OWNED, f"gf_{move}.json"), encoding="utf-8"))


check("forty-two moves", len(MOVES) == 42, ", ".join(MOVES))
for m in MOVES:
    bad = validate_licence(record(m)["licence"])
    check(f"gf_{m} has its licence", not bad, str(bad) if bad else "")
r = subprocess.run([sys.executable, os.path.join(HERE, "check_motion.py")] + [os.path.join(OWNED, f"gf_{m}.json") for m in MOVES],
                   capture_output=True, text=True)
check("all pass check_motion", r.returncode == 0, r.stdout.strip().splitlines()[-1])

for m in MOVES:
    if m in ("keeper_set", "arms_up") or m.startswith(("wrestle", "shield", "shoulder")) or m in ("stop_turn", "push_off", "bowled_over", "lands_on_back", "call_for_ball"):
        continue
    if m in ("toe_lift", "gather_bounce", "chip_up_run"):      # it ends in both his hands, and not before his toe or the bounce has it up
        from sforge import rig
        rec = record(m)
        last = [b for b in rec["ball_track"] if b[0] < rec["duration"] * 0.86][-1]
        world = rig.evaluate(min(rec["keys"], key=lambda k: abs(k[0] * rec["duration"] - last[0]))[1]).world
        off = [float(np.linalg.norm(world[h][:3, 3] - np.array(last[1:]))) for h in ("hand_L", "hand_R")]
        check(f"gf_{m}: in both hands", max(off) < 0.36, f"wrists {off[0]:.2f} and {off[1]:.2f} m from it")
        continue
    rec = record(m)
    at = next(iter(rec["events"].values()))
    ball = rec["ball_track"]
    if m.startswith(("save", "dive", "block")):     # both hands get to the ball (a wrist is 0.2 m from its middle; the library man is built a little differently)
        from sforge import rig
        met = min(ball, key=lambda b: abs(b[0] - at * rec["duration"]))
        pose = min(rec["keys"], key=lambda k: abs(k[0] - at))[1]
        world = rig.evaluate(pose).world
        off = [float(np.linalg.norm(world[h][:3, 3] - np.array(met[1:]))) for h in ("hand_L", "hand_R")]
        check(f"gf_{m}: both hands on the ball", max(off) < 0.36, f"wrists {off[0]:.2f} and {off[1]:.2f} m from it")
    if m == "block_kick":
        continue
    if m.endswith("_goal") or m in ("punch_high", "palm_down"):     # one hand to it, up in the air, and the other well away
        from sforge import rig
        met = ball[-1]
        world = rig.evaluate(min(rec["keys"], key=lambda k: abs(k[0] - at))[1]).world
        left, right = (float(np.linalg.norm(world[h][:3, 3] - np.array(met[1:]))) for h in ("hand_L", "hand_R"))
        check(f"gf_{m}: his right hand meets it and the other does not", right < 0.36 and left > 0.7, f"wrists {right:.2f} and {left:.2f} m from it")
        check(f"gf_{m}: above his head, off the ground", met[2] > float(world["head"][1, 3]) and min(world[f][1, 3] for f in ("foot_L", "foot_R")) > 0.25,
              f"ball {met[2]:.2f} m up")
        check(f"gf_{m}: the ball comes across to him", abs(ball[0][1]) > 3 and abs(met[1]) < 0.6, f"from {abs(ball[0][1]):.1f} m to the side")
        continue
    if m.startswith(("save", "dive")):
        close = min(ball, key=lambda b: abs(b[0] - at * rec["duration"]))
        held = "dive" not in m
        check(f"gf_{m}: the ball comes from in front of him and gets there", ball[0][3] > 6 and abs(close[3]) < 1.0,
              f"{ball[0][3]:.0f} m out, then {close[3]:.1f} m")
        check(f"gf_{m}: {'held' if held else 'turned away'}", (ball[-1][0] > at * rec["duration"] + 0.5) == held)
        if not held:
            check(f"gf_{m}: goes to his {'left' if 'left' in m else 'right'}", close[1] > 2 if "left" in m else close[1] < -2,
                  f"{abs(close[1]):.1f} m across")
        continue
    check(f"gf_{m}: the ball is tracked until it is struck", 0.2 < at < 0.8 and abs(ball[-1][0] - at * rec["duration"]) < 0.08,
          f"struck at {at:.2f} of the clip")
    if m.startswith(("punt", "free", "sideline")) and "ground" not in m:
        check(f"gf_{m}: dropped from the hands to shin height", ball[0][2] > 0.8 and 0.2 < ball[-1][2] < 0.65,
              f"{ball[0][2]:.2f} m down to {ball[-1][2]:.2f} m")
    if m.startswith("low"):
        check(f"gf_{m}: let go low and struck close to the grass", ball[0][2] > ball[-1][2] + 0.3 and ball[-1][2] < 0.45,
              f"{ball[0][2]:.2f} m down to {ball[-1][2]:.2f} m")
    if m.startswith("kickout") or "ground" in m:
        still = np.ptp(np.array(ball)[:, 1:], axis=0).max()
        check(f"gf_{m}: the ball stays put", still < 0.01 and ball[0][2] < 0.2, f"moves {still * 100:.1f} cm")
grass, tee = record("kickout_grass")["ball_track"][0][2], record("kickout_tee")["ball_track"][0][2]
check("the tee lifts it", 0.02 < tee - grass < 0.08, f"{(tee - grass) * 100:.1f} cm")


def swing(rec, limb):
    """Degrees the limb turns, at the shoulder or hip and at the elbow or knee, in the tenth of a second before the ball is struck."""
    at, span = next(iter(rec["events"].values())), 0.11 / rec["duration"]       # key times are fractions of the clip
    joint = ("elbow_" if limb.startswith("arm") else "knee_") + limb[-1]
    got = [list(k[1].get(limb, [0, 0, 0])) + [k[1].get(joint, 0)] for k in rec["keys"] if at - span <= k[0] <= at + 0.01]
    return float(np.linalg.norm(np.array(got[-1]) - np.array(got[0])))


for left, right in (("free_left", "free_right"), ("sideline_left", "sideline_right"), ("free_ground_left", "free_ground_right"), ("low_shot_left", "low_shot_right"), ("punt_left", "punt_right"), ("hand_pass_left", "hand_pass_right")):
    a, b = record(left), record(right)
    limb = "arm_" if "pass" in left else "leg_"
    al, ar, bl, br = (swing(x, limb + s) for x in (a, b) for s in "LR")
    check(f"gf_{left} strikes with the left and gf_{right} with the right", al > 1.5 * ar and br > 1.5 * bl,
          f"left {al:.0f} v {ar:.0f}, right {br:.0f} v {bl:.0f} degrees")
    check(f"gf_{left} and gf_{right} are the same length", a["duration"] == b["duration"] and a["events"] == b["events"])

under, over = record("wrestle_under"), record("wrestle_over")
check("the two in the wrestle are on one clock", under["duration"] == over["duration"] and under["loop"] and over["loop"])
carried = json.load(open(os.path.join(SRC, "moves.json"), encoding="utf-8"))["wrestle_under"]["ball_m"]
check("the ball is in his arms, off the grass: no hands on it on the ground in Gaelic", min(b[1] for b in carried if b) > 0.2,
      f"middle of it {min(b[1] for b in carried if b):.2f} m up")
from sforge import rig  # noqa: E402
arms = record("arms_up")
poses = [rig.evaluate(k[1]).world for k in arms["keys"]]
check("arms up: both hands above his head all the way round, and apart", arms["loop"] and
      all(min(w[h][1, 3] for h in ("hand_L", "hand_R")) > w["head"][1, 3] + 0.1 and abs(w["hand_L"][0, 3] - w["hand_R"][0, 3]) > 0.5 for w in poses))
for m, side in (("shoulder_in", 1), ("shoulder_taken", 1)):      # x is to his left
    ws = [rig.evaluate(k[1]).world for k in record(m)["keys"]]
    over = [float(w["head"][0, 3] - w["hips"][0, 3]) for w in ws]
    at = max(range(len(ws)), key=lambda i: over[i] * side)
    near, far = ("hand_L", "hand_R") if m == "shoulder_in" else ("hand_R", "hand_L")
    out = {h: abs(float(ws[at][h][0, 3] - ws[at]["hips"][0, 3])) for h in (near, far)}
    check(f"gf_{m}: over to his left, then upright again, the near arm in", over[at] > 0.08 and abs(over[-1]) < 0.09 and out[near] < 0.30,
          f"head {over[at]:.2f} m over, hand {out[near]:.2f} m out")
    if m == "shoulder_taken":
        check("gf_shoulder_taken: the other arm goes out", out[far] > 0.45, f"{out[far]:.2f} m")
ws = [rig.evaluate(k[1]).world for k in record("stop_turn")["keys"]]
hips = [float(w["hips"][1, 3]) for w in ws]
low = hips.index(min(hips))
check("gf_stop_turn: he sits down into it and comes up again", hips[low] < 0.84 * hips[0] and hips[-1] > 0.93 * hips[0], f"hips {hips[0]:.2f}, {hips[low]:.2f}, {hips[-1]:.2f} m")
way = [np.arctan2(float(w["hips"][0, 2]), float(w["hips"][2, 2])) for w in (ws[0], ws[-1])]
check("gf_stop_turn: and is facing back the other way", 1.5 < abs(float(np.arctan2(np.sin(way[1] - way[0]), np.cos(way[1] - way[0])))) < 2.4, f"{abs(np.degrees(way[1] - way[0])):.0f} degrees")
ws = [rig.evaluate(k[1]).world for k in record("push_off")["keys"]]
out = [float(w["hand_L"][0, 3] - w["hips"][0, 3]) for w in ws]
check("gf_push_off: the left hand goes out to him and back, and the right stays in", max(out) > 0.55 and out[-1] < 0.40 and max(abs(float(w["hand_R"][0, 3] - w["hips"][0, 3])) for w in ws) < 0.42,
      f"{max(out):.2f} m out")
at = out.index(max(out))
arm = ws[at]["hand_L"][:3, 3] - ws[at]["upperarm_L"][:3, 3]
check("gf_push_off: level from the shoulder and a little in front of it, never back behind him", abs(float(arm[1])) < 0.14 and float(arm[2]) > 0.05, f"{float(arm[1]):+.2f} m up, {float(arm[2]):+.2f} m in front")
ws = [rig.evaluate(k[1]).world for k in record("bowled_over")["keys"]]
bent = [float(w["head"][1, 3] - w["hips"][1, 3]) for w in ws]
mid = len(ws) // 2
check("gf_bowled_over: doubled over with both hands low in front of him, then up again", min(bent) < 0.42 and bent[-1] > 0.50 and
      all(float(ws[mid][h][1, 3] - ws[mid]["hips"][1, 3]) < 0.0 and float(ws[mid][h][2, 3] - ws[mid]["hips"][2, 3]) > 0.25 for h in ("hand_L", "hand_R")), f"head {min(bent):.2f}, then {bent[-1]:.2f} m over his hips")
ws = [rig.evaluate(k[1]).world for k in record("call_for_ball")["keys"]]
over = {h: [float(w[h][1, 3] - w["head"][1, 3]) for w in ws] for h in ("hand_L", "hand_R")}
up = max(over, key=lambda h: max(over[h]))
check("gf_call_for_ball: one hand up over his head as he runs, the other not, and down again", max(over[up]) > 0.15 and max(over["hand_L" if up == "hand_R" else "hand_R"]) < -0.10 and over[up][-1] < 0.0,
      f"{up} {max(over[up]):.2f} m over his head, {over[up][-1]:.2f} at the end")
rec = record("lands_on_back")
ws = [rig.evaluate(k[1]).world for k in rec["keys"]]
hips, head = ([float(w[b][1, 3]) for w in ws] for b in ("hips", "head"))
lies = [i for i in range(len(ws)) if hips[i] < 0.27 and head[i] < 0.30]
check("gf_lands_on_back: off the grass, then flat on it for most of a second, then on his feet", max(hips) > 1.15 and len(lies) > 24 and hips[-1] > 0.90 and head[-1] > 1.45,
      f"hips {max(hips):.2f}, {min(hips):.2f}, {hips[-1]:.2f} m, flat for {len(lies) / 30:.1f} s")
w = ws[lies[len(lies) // 2]]
front = w["hips"][:3, 2]
check("gf_lands_on_back: on his back, knees up, feet and hands down, arms out", float(front[1]) > 0.9 and all(float(w["shin_" + s][1, 3]) > 0.40 and float(w["foot_" + s][1, 3]) < 0.25 and float(w["hand_" + s][1, 3]) < 0.16 for s in "LR")
      and float(np.linalg.norm(w["hand_L"][:3, 3] - w["hand_R"][:3, 3])) > 1.0, f"his front {np.degrees(np.arcsin(float(front[1]))):.0f} degrees up, knees {float(w['shin_L'][1, 3]):.2f} and {float(w['shin_R'][1, 3]):.2f} m")
shield, behind = record("shield_ball"), record("shield_behind")
check("the man over the ball and the man at his back are on one clock", shield["duration"] == behind["duration"] and shield["loop"] and behind["loop"])
notes = json.load(open(os.path.join(SRC, "moves.json"), encoding="utf-8"))
lift, hit = [b for b in notes["toe_lift"]["ball_m"] if b], notes["toe_lift"]["contact_s"]
still = lift[:int(hit * notes["toe_lift"]["fps"])]
check("the ball lies still on the grass until his toe is under it, then comes up into his hands",
      max(b[1] for b in still) < 0.12 and max(b[2] for b in still) - min(b[2] for b in still) < 0.01 and lift[-1][1] > 0.8,
      f"{still[-1][1]:.2f} m, then {lift[-1][1]:.2f} m")
chip, hit = [b for b in notes["chip_up_run"]["ball_m"] if b], notes["chip_up_run"]["contact_s"]
check("chipped up on the run it is on the grass until his toe is under it, and at his waist a fifth of a second later",
      max(b[1] for b in chip[:int(hit * notes["chip_up_run"]["fps"])]) < 0.12 and chip[int((hit + 0.2) * notes["chip_up_run"]["fps"])][1] > 0.85)
bounce = [b for b in notes["gather_bounce"]["ball_m"] if b]
check("a bouncing ball is taken off the grass", min(b[1] for b in bounce) > 0.3 and bounce[-1][1] > 0.9)
pack = {m["name"]: m for m in json.load(open(os.path.join(ROOT, "game_packs", "gaelic_full.json"), encoding="utf-8"))["moves"]}
for move, clip in {"hand_pass": "gf_hand_pass_right", "kick_from_hand_long": "gf_punt_right", "free_from_hand": "gf_free_right",
                   "kickout_long": "gf_kickout_tee", "free_from_ground": "gf_free_ground_right", "shoot_goal": "gf_low_shot_right",
                   "goalkeeper_save": "gf_save_catch", "goalkeeper_dive_left": "gf_dive_low_left", "goalkeeper_dive_right": "gf_dive_low_right",
                   "gk_catch_high": "gf_save_high", "gk_ready": "gf_keeper_set",
                   "gk_low_save": "gf_save_low", "pick_up_ground": "gf_toe_lift", "block_down": "gf_block_kick", "fist_shoot": "gf_punch_goal"}.items():
    check(f"the Gaelic pack's {move} plays {clip}", pack[move]["prefer"][0] == clip and motionlib.has_move(clip))

print("\n%s" % ("all passed" if not failed else f"{failed} failed"))
sys.exit(1 if failed else 0)
