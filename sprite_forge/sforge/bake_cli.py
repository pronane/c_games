"""forge.py bake-pose - #829 solved-pose baker CLI.

Bakes the reference carry -> high-catch transition with a two-bone reach and
named-bone grip targets, writes the motion record + a comparison report
against the plain crossfade "original". Owner visual review gates acceptance.
"""
from __future__ import annotations

import json
import os
import sys


USAGE = "forge.py bake-pose [--out DIR] [--report FILE] [--targets FILE]"


def main(argv):
    out_dir = "motion_library_owned"
    report_f = None
    targets_f = None
    i = 0
    while i < len(argv):
        if argv[i] == "--out" and i + 1 < len(argv):
            out_dir = argv[i + 1]; i += 2
        elif argv[i] == "--report" and i + 1 < len(argv):
            report_f = argv[i + 1]; i += 2
        elif argv[i] == "--targets" and i + 1 < len(argv):
            targets_f = argv[i + 1]; i += 2
        else:
            print("usage:", USAGE); return 2
    from . import pose_baker as PB
    from . import pose_qa
    from .sport_profiles import BALL
    from .motionlib import MotionLibrary

    keys = PB.carry_to_high_catch()
    baked, reach_errs = PB.bake_transition(
        "baked_carry_to_high_catch", keys,
        desc="Baked carry->high-catch (two-bone reach, named grip targets)",
        category="Baked")
    orig = PB.plain_transition("orig_carry_to_high_catch", keys)
    grips = [(b, xyz) for _t, _p, (b, xyz) in keys]
    if targets_f is None:
        targets_f = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                                 "data", "pose_targets_example.json")
    with open(targets_f, encoding="utf-8") as f:
        targets = json.load(f)
    report = {
        "baked_clip": "baked_carry_to_high_catch",
        "contract": "95-mesh / 52-joint shared skeleton (unchanged)",
        "reach_errors": reach_errs,
        "channel_delta_vs_plain": PB.compare(orig, baked),
        "hand_path_error": {
            "baked": PB.hand_path_error(baked, grips),
            "plain": PB.hand_path_error(orig, grips)},
        # #829 AC4 offline checks (proxies; owner visual review gates acceptance):
        "ball_head_clearance_m": PB.ball_head_clearance(baked, BALL["gaelic"]["radius_m"]),
        "palm_ball_clearance_m": PB.palm_ball_clearance(
            baked, BALL["gaelic"]["radius_m"], BALL["gaelic"]["clearance_m"]),
        "hand_clearance_path": dict(
            pose_qa.check_path(baked, targets, kinds=("gaps", "spans")),
            targets_file=os.path.basename(targets_f)),
        "note": "comparison only - not a quality claim; owner visual review gates acceptance",
    }
    os.makedirs(out_dir, exist_ok=True)
    lib = MotionLibrary(path=out_dir)
    lib.save({"name": "baked_carry_to_high_catch",
              "keys": baked.keys, "desc": baked.desc,
              "category": baked.category, "loop": False})
    if report_f:
        with open(report_f, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=1)
    print("baked -> %s/baked_carry_to_high_catch.json" % out_dir)
    print("reach errors:", reach_errs)
    print("hand-path baked %s vs plain %s"
          % (report["hand_path_error"]["baked"], report["hand_path_error"]["plain"]))
    if report_f:
        print("report ->", report_f)
    return 0
