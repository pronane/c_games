#!/usr/bin/env python3
"""Write the moves the game works out as it draws them (strike, puck-out, free, ground strike, lift, hand pass, solo) as BVH
files, for Sprite Forge's motion library.

    make motion_headless
    python3 tools/export_moves.py ../sprite_forge/motion_library_owned/src/hurling_game
    python3 ../sprite_forge/tools/import_hurling_moves.py

One file a move, 30 frames a second, facing +z.  OUT/moves.json gives the time of contact, where the ball is until then, and
the hurley in every frame, from the hand to the middle of the bas.  Needs numpy and scipy."""
import argparse
import json
import os
import subprocess
import sys
import tempfile

import numpy as np
from scipy.spatial.transform import Rotation

GAME = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(GAME, "tools"), os.path.join(os.path.dirname(GAME), "sprite_forge")]
import gen_hurler_squad as RIG  # noqa: E402  (joint order and bind pose; every bind frame is unrotated)
from sforge.clipfit import PARENT  # noqa: E402

SAY = {"hips": "Hips", "spine": "Spine", "chest": "Spine1", "neck": "Neck", "head": "Head"}
for s, side in (("L", "Left"), ("R", "Right")):
    SAY.update({s + "_arm": side + "Arm", s + "_fore": side + "ForeArm", s + "_hand": side + "Hand",
                s + "_thigh": side + "UpLeg", s + "_shin": side + "Leg", s + "_foot": side + "Foot"})
FPS = 30


def write_bvh(path, frames):
    names = [n for n in RIG.NAMES if n in SAY]                # the hurley is not a joint of the man: moves.json has it
    idx = {n: i for i, n in enumerate(RIG.NAMES)}
    kids = {n: [k for k in names if PARENT[k] == n] for n in names}
    bind = {n: np.array(RIG.BIND[n], float) for n in names}
    order, lines = [], ["HIERARCHY"]

    def joint(n, depth):
        pad, root = "  " * depth, PARENT[n] is None
        off = bind[n] if root else bind[n] - bind[PARENT[n]]
        lines.extend([f"{pad}{'ROOT' if root else 'JOINT'} {SAY[n]}", pad + "{", f"{pad}  OFFSET " + " ".join(f"{v * 100:.4f}" for v in off),
                      f"{pad}  CHANNELS {'6 Xposition Yposition Zposition' if root else '3'} Zrotation Xrotation Yrotation"])
        order.append(n)
        for k in kids[n]:
            joint(k, depth + 1)
        if not kids[n]:
            lines.extend([f"{pad}  End Site", pad + "  {", f"{pad}    OFFSET 0 {-3 if n[2:] in ('hand', 'foot') else 3} 0", pad + "  }"])
        lines.append(pad + "}")

    joint(names[0], 0)
    lines += ["MOTION", f"Frames: {len(frames)}", f"Frame Time: {1.0 / FPS:.6f}"]
    for fr in frames:
        pose, row = np.array(fr["pose"]), []
        rot = {n: Rotation.from_quat(pose[idx[n]][3:7]) for n in names}
        for n in order:
            up = PARENT[n]
            if up is None:
                row += [f"{v * 100:.4f}" for v in pose[idx[n]][:3]]
            local = rot[n] if up is None else rot[up].inv() * rot[n]
            row += [f"{v:.4f}" for v in local.as_euler("ZXY", degrees=True)]
        lines.append(" ".join(row))
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--tool", default=os.path.join(GAME, "motion_headless"))
    ap.add_argument("--model", default=os.path.join(GAME, "assets", "hurler_squad.glb"))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        raw = os.path.join(tmp, "moves.json")
        subprocess.run([a.tool, a.model, "--export-moves", raw], check=True, stdout=subprocess.DEVNULL)
        with open(raw, encoding="utf-8") as f:
            data = json.load(f)
    notes = {}
    for mv in data["moves"]:
        write_bvh(os.path.join(a.out, mv["name"] + ".bvh"), mv["frames"])
        notes[mv["name"]] = {"frames": len(mv["frames"]), "fps": FPS, "speed_mps": mv["speed"],
                             "contact_s": round(mv["lead"] + mv["contact"], 4) if mv["name"] not in ("lift", "solo") else None,
                             "ball_m": [f["ball"] and [round(v, 3) for v in f["ball"]] for f in mv["frames"]],
                             "hurley_m": [[round(v, 3) for v in f["hurley"]] for f in mv["frames"]]}
    with open(os.path.join(a.out, "moves.json"), "w", encoding="utf-8") as f:
        f.write("{\n" + ",\n".join(f' "{k}": {json.dumps(v)}' for k, v in notes.items()) + "\n}\n")
    print(f"{len(notes)} moves -> {a.out}")


if __name__ == "__main__":
    main()
