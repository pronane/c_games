"""Import more CMU motion capture for Arena FC: running and walking variety, veers, turns and stops (7 Dec 2026).

The 19 takes in Data/mocap/cmu/ (Tools/import_cmu_football.py) were the first pick.  This adds the rest of the
CMU database's football-useful locomotion - about 55 takes: run/jog cycles from three more subjects, every
veer and 90-degree turn at walking and running pace, turns on the spot, backward walks and walk-to-stop - for
gait variety in the game and for Learned Motion Matching (#385).  Same licence and method as the first pick
(BVH -> retarget onto the shared skeleton -> canonical keys, a cycle cut for loops), written to
Data/mocap/cmu_ext/ as cx_* and put in the game with Tools/add_capture_clips.py cmu_ext.

    python3 Tools/import_cmu_extended.py --cmu /path/to/cmu-mocap   [--only NAME ...]
"""
from __future__ import annotations

import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ARENA = os.path.dirname(HERE)
SF = os.path.abspath(os.path.join(ARENA, "..", "sprite_forge"))
sys.path.insert(0, SF)

OUT = os.path.join(ARENA, "Data", "mocap", "cmu_ext")

LICENCE = dict(
    spdx="custom",
    custom_text=("CMU Graphics Lab Motion Capture Database: free for all uses; may be included in "
                 "commercially-sold products; the data may not be resold directly, even in converted form."),
    author="Carnegie Mellon University Graphics Lab",
    source_url="http://mocap.cs.cmu.edu/",
    redistribution="yes", ml_training="yes",  # v11.40: CMU: free for all uses
    attribution=("The data used in this project was obtained from mocap.cs.cmu.edu. "
                 "The database was created with funding from NSF EIA-0196217."),
    notes="BVH conversion by B. Hahne (cgspeed), mirrored at github.com/meshula/cmu-mocap.",
)

# name, take, loop, category, cut: ("cycle",) | ("peak", bone, before_s, after_s) | ("span", start_s, end_s) | None
TAKES = [
    ('cx_run_0903', '09_03', True, 'Locomotion', ('cycle',)),
    ('cx_run_0904', '09_04', True, 'Locomotion', ('cycle',)),
    ('cx_run_0905', '09_05', True, 'Locomotion', ('cycle',)),
    ('cx_run_0907', '09_07', True, 'Locomotion', ('cycle',)),
    ('cx_run_0908', '09_08', True, 'Locomotion', ('cycle',)),
    ('cx_run_0909', '09_09', True, 'Locomotion', ('cycle',)),
    ('cx_run_0910', '09_10', True, 'Locomotion', ('cycle',)),
    ('cx_run_0911', '09_11', True, 'Locomotion', ('cycle',)),
    ('cx_jog_1645', '16_45', True, 'Locomotion', ('cycle',)),
    ('cx_jog_1646', '16_46', True, 'Locomotion', ('cycle',)),
    ('cx_jog_1656', '16_56', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3517', '35_17', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3518', '35_18', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3519', '35_19', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3520', '35_20', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3521', '35_21', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3522', '35_22', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3523', '35_23', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3524', '35_24', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3525', '35_25', True, 'Locomotion', ('cycle',)),
    ('cx_jog_3526', '35_26', True, 'Locomotion', ('cycle',)),
    ('cx_walk_0701', '07_01', True, 'Locomotion', ('cycle',)),
    ('cx_walk_0706', '07_06', True, 'Locomotion', ('cycle',)),
    ('cx_walk_0712', '07_12', True, 'Locomotion', ('cycle',)),
    ('cx_walk_0801', '08_01', True, 'Locomotion', ('cycle',)),
    ('cx_walk_0805', '08_05', True, 'Locomotion', ('cycle',)),
    ('cx_walk_1615', '16_15', True, 'Locomotion', ('cycle',)),
    ('cx_walk_1621', '16_21', True, 'Locomotion', ('cycle',)),
    ('cx_runturn_1637', '16_37', False, 'Cut', None),
    ('cx_runturn_1638', '16_38', False, 'Cut', None),
    ('cx_runturn_1639', '16_39', False, 'Cut', None),
    ('cx_runturn_1640', '16_40', False, 'Cut', None),
    ('cx_runturn_1642', '16_42', False, 'Cut', None),
    ('cx_runturn_1644', '16_44', False, 'Cut', None),
    ('cx_runturn_1648', '16_48', False, 'Cut', None),
    ('cx_runturn_1649', '16_49', False, 'Cut', None),
    ('cx_runturn_1650', '16_50', False, 'Cut', None),
    ('cx_runturn_1652', '16_52', False, 'Cut', None),
    ('cx_runturn_1654', '16_54', False, 'Cut', None),
    ('cx_walkturn_1611', '16_11', False, 'Cut', None),
    ('cx_walkturn_1613', '16_13', False, 'Cut', None),
    ('cx_walkturn_1617', '16_17', False, 'Cut', None),
    ('cx_walkturn_1618', '16_18', False, 'Cut', None),
    ('cx_walkturn_1619', '16_19', False, 'Cut', None),
    ('cx_walkturn_1620', '16_20', False, 'Cut', None),
    ('cx_walkturn_6920', '69_20', False, 'Cut', None),
    ('cx_walkturn_6924', '69_24', False, 'Cut', None),
    ('cx_walkturn_6928', '69_28', False, 'Cut', None),
    ('cx_walkturn_6931', '69_31', False, 'Cut', None),
    ('cx_turnspot_6916', '69_16', False, 'Cut', None),
    ('cx_turnspot_6918', '69_18', False, 'Cut', None),
    ('cx_backturn_6934', '69_34', False, 'Cut', None),
    ('cx_backturn_6936', '69_36', False, 'Cut', None),
    ('cx_stop_1633', '16_33', False, 'Recovery', None),
    ('cx_stop_1634', '16_34', False, 'Recovery', None),
]


def take_path(cmu: str, take: str) -> str:
    subject = int(take.split("_")[0])
    return os.path.join(cmu, "data", "%03d" % subject, take + ".bvh")


MANIFEST = os.path.join(ARENA, "Data", "clips", "clip_manifest.json")


def manifest_rows(speeds_from_stride=False, folder=None) -> int:
    """clip-manifest rows for the cx_* takes (from _import.json; no BVH needed).  Speeds start at 0 and, after
    Tools/bake_clip_manifest_v2.py has measured each clip's stride, `--manifest --speeds` copies that stride speed
    into preferredSpeed / rootVelocityZ (stops keep preferredSpeed 0) - the same fields the first CMU pick uses."""
    imp = json.load(open(os.path.join(folder or OUT, "_import.json")))
    man = json.load(open(MANIFEST))
    stride = {}
    if speeds_from_stride:
        # in-place clips: a planted foot slides back at the speed the body is meant to travel
        # (bake_clip_manifest_v2 only measures this for clips that already carry a speed)
        sys.path.insert(0, HERE)
        import bake_clip_manifest_v2 as BK
        glb = BK.GlbAnimations(os.path.join(ARENA, "Data", "models", "soccer_clips.glb"))
        for t in imp["takes"]:
            v = glb.stride_speed("soccer_" + t["name"])
            stride["soccer_" + t["name"]] = float(v) if v and v > 0.2 else 0.0
    old = {c["id"]: c for c in man["clips"]}
    ids = {"soccer_" + t["name"] for t in imp["takes"]}
    man["clips"] = [c for c in man["clips"] if c["id"] not in ids]
    for t in imp["takes"]:
        cid = "soccer_" + t["name"]
        prev = old.get(cid, {})
        speed = stride.get(cid, 0.0)
        moving = t["category"] != "Recovery"
        row = dict(prev) if prev else {}
        row.update(id=cid, poseDataKey=cid, category=t["category"], duration=t["duration"], loop=bool(t["loop"]),
                   contactFraction=-1.0, ballState="None", boneCount=18,
                   preferredSpeed=round(speed if moving else 0.0, 3), preferredTurnRate=0.0,
                   rootVelocityX=0.0, rootVelocityZ=round(speed, 3),
                   tags=sorted(set((prev.get("tags") or []) + ["mocap", "cmu", "cmu_ext", "studio"])))
        row.setdefault("footPlantFrames", []); row.setdefault("footPlantSides", [])
        man["clips"].append(row)
    with open(MANIFEST, "w") as f:
        json.dump(man, f, indent=2)
        f.write("\n")              # the bake writes one; --check compares byte for byte
    print("clip manifest: %d cx rows%s" % (len(imp["takes"]), " (speeds from stride)" if speeds_from_stride else ""))
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cmu", help="folder of the cmu-mocap BVH mirror (has data/NNN/NN_NN.bvh)")
    ap.add_argument("--manifest", action="store_true", help="write the cx_* clip-manifest rows (after add_capture_clips)")
    ap.add_argument("--speeds", action="store_true", help="with --manifest: speeds from the baked stride")
    ap.add_argument("--dir", default=None, help="with --manifest: another folder of CMU-derived takes (e.g. "
                    "Data/mocap/cmu_sprint from Tools/warp_sprint.py)")
    ap.add_argument("--only", nargs="*", help="import just these names")
    args = ap.parse_args()
    if args.manifest:
        return manifest_rows(args.speeds, args.dir)
    if not args.cmu:
        ap.error("--cmu is required to import")
    from sforge import motionlib as ML
    os.makedirs(OUT, exist_ok=True)
    report = []
    for name, take, loop, category, cut in TAKES:
        if args.only and name not in args.only:
            continue
        path = take_path(args.cmu, take)
        if not os.path.isfile(path):
            print("  missing %s (%s) - skipped" % (take, path))
            continue
        kw = dict(name=name, library=OUT, licence=LICENCE, loop=loop, category=category)
        if cut and cut[0] == "cycle":
            kw["cycle"] = True
        elif cut and cut[0] == "peak":
            kw["peak"] = cut[1:]
            kw["cycle"] = False
        elif cut and cut[0] == "span":
            kw["start"], kw["end"] = cut[1], cut[2]
            kw["cycle"] = False
        else:
            kw["cycle"] = False
        rec, out, problems = ML.import_file(path, **kw)
        imp = rec.get("import", {})
        line = "%-22s %s  %5.2fs  %3d keys  retarget err %.1f deg  projection %.3f m%s" % (
            name, take, rec["duration"], len(rec["keys"]), imp.get("retarget_mean_dir_err_deg") or 0.0,
            imp.get("projection_mean_m") or 0.0, ("  LICENCE: " + "; ".join(problems)) if problems else "")
        print("  " + line)
        report.append(dict(name=name, take=take, loop=loop, category=category, duration=rec["duration"],
                           keys=len(rec["keys"]), retarget_err_deg=imp.get("retarget_mean_dir_err_deg"),
                           projection_m=imp.get("projection_mean_m")))
    with open(os.path.join(OUT, "_import.json"), "w") as f:
        json.dump(dict(source="CMU Graphics Lab Motion Capture Database (extended pick, 7 Dec 2026)", licence=LICENCE, takes=report), f, indent=1)
    print("wrote %d moves to %s" % (len(report), os.path.relpath(OUT, ARENA)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
