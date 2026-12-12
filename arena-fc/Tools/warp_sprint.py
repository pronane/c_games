#!/usr/bin/env python3
"""Sprint cycles warped from real CMU running takes.

Our licensed studio mocap tops out at jogging pace (~3.7 m/s), so every sprint in a match fell back to the
hand-built sine-wave cycle: 77% of running frames (owner, 12 Dec: "none of the runs appear lifelike").  This
takes CMU's running cycles (subject 09) and warps each joint's sagittal swing towards published sprint
kinematics while keeping the person's own timing, asymmetries and secondary motion:

  hip (thigh)    swing x1.45 about its mean, mean +6 deg   (sprint hip flexion ~70 deg, extension ~15)
  knee           swing x1.35 above its minimum            (swing-phase knee fold ~120-130 deg)
  arms           swing x1.40 about the mean, elbow +6 deg (bigger, tighter arm drive)
  trunk          +2 deg forward (spine), hips +1          (sprint trunk lean ~10-15 deg)
  cadence        cycle x0.80 shorter                      (~4.5 steps/s instead of ~3)

Output: Data/mocap/cmu_sprint/cx_sprint_<take>.json + _import.json + README (CMU licence and attribution,
noting the warp).  Then: python3 Tools/add_capture_clips.py cmu_sprint
"""
import copy, json, os, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "Data", "mocap", "cmu_ext")
OUT = os.path.join(ROOT, "Data", "mocap", "cmu_sprint")
BASES = ["cx_run_0901", "cx_run_0902", "cx_run_0903", "cx_run_0904", "cx_run_0905", "cx_run_0906"]
HIP_GAIN, HIP_SHIFT = 1.45, 6.0
KNEE_GAIN = 1.35
ARM_GAIN, ELBOW_SHIFT = 1.40, 6.0
SPINE_LEAN, HIPS_LEAN = 2.0, 1.0
CADENCE = 0.80


def warp(take):
    keys = take["keys"]
    poses = [k[1] for k in keys]
    def mean(fn): return sum(fn(p) for p in poses) / len(poses)
    m = {}
    for s in "LR":
        m["leg_" + s] = mean(lambda p: p["leg_" + s][0])
        m["arm_" + s] = mean(lambda p: p["arm_" + s][0])
        m["knee_" + s] = min(p["knee_" + s] for p in poses)
    out = []
    for t, p in keys:
        q = copy.deepcopy(p)
        for s in "LR":
            leg = list(q["leg_" + s]); leg[0] = m["leg_" + s] + HIP_SHIFT + (leg[0] - m["leg_" + s]) * HIP_GAIN
            q["leg_" + s] = leg
            q["knee_" + s] = m["knee_" + s] + (q["knee_" + s] - m["knee_" + s]) * KNEE_GAIN
            arm = list(q["arm_" + s]); arm[0] = m["arm_" + s] + (arm[0] - m["arm_" + s]) * ARM_GAIN
            q["arm_" + s] = arm
            q["elbow_" + s] = q["elbow_" + s] + ELBOW_SHIFT
        sp = list(q["spine"]); sp[0] += SPINE_LEAN; q["spine"] = sp
        hp = list(q["hips"]); hp[0] += HIPS_LEAN; q["hips"] = hp
        out.append([t, q])   # key times are phase (0..1): the cycle is shortened by duration alone
    w = dict(take)
    w["name"] = take["name"].replace("cx_run_", "cx_sprint_")
    w["desc"] = "sprint warped from CMU running take %s (Tools/warp_sprint.py)" % take["source"].split(":")[-1]
    w["keys"] = out
    w["duration"] = round(take["duration"] * CADENCE, 4)
    w["origin"] = "import+warp"
    w["tags"] = dict(take.get("tags", {}), action="sprint", gait="sprint")
    w["warp"] = dict(base=take["name"], hip_gain=HIP_GAIN, hip_shift_deg=HIP_SHIFT, knee_gain=KNEE_GAIN,
                     arm_gain=ARM_GAIN, elbow_shift_deg=ELBOW_SHIFT, spine_lean_deg=SPINE_LEAN,
                     hips_lean_deg=HIPS_LEAN, cadence=CADENCE)
    return w


def main():
    os.makedirs(OUT, exist_ok=True)
    src_index = json.load(open(os.path.join(SRC, "_import.json")))
    takes = []
    for b in BASES:
        f = os.path.join(SRC, b + ".json")
        if not os.path.exists(f):
            continue
        w = warp(json.load(open(f)))
        with open(os.path.join(OUT, w["name"] + ".json"), "w") as fh:
            json.dump(w, fh, indent=1)
        takes.append(dict(name=w["name"], take=w["source"].split(":")[-1], loop=True, category="Locomotion",
                          duration=w["duration"], keys=len(w["keys"]), warped_from=b))
    with open(os.path.join(OUT, "_import.json"), "w") as fh:
        json.dump(dict(source="CMU Graphics Lab Motion Capture Database, subject 09 running, warped to sprint",
                       licence=src_index.get("licence"), takes=takes), fh, indent=1)
    print("wrote %d sprint takes to %s" % (len(takes), OUT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
