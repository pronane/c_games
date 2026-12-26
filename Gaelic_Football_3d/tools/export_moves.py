#!/usr/bin/env python3
"""Write the moves the game works out as it draws them (hand-pass, frees, kicks, kick-outs, the keeper's set position)
as BVH files, for Sprite Forge's motion library.

    make motion_headless
    python3 tools/export_moves.py OUT_DIR [--tool ./motion_headless] [--model assets/models/gaelic_player.glb]

One file a move, 30 frames a second, z towards the target. OUT_DIR/moves.json gives the time of contact and where
the ball is in every frame until then. Sprite Forge reads the files with `forge.py motion import`."""
import argparse
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from inspect_hand_grip import bind_rotations            # noqa: E402
from inspect_shorts_skin import load_glb                # noqa: E402


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def qinv(q):
    return (-q[0], -q[1], -q[2], q[3])


def qrot(q, v):
    x, y, z, _ = qmul(qmul(q, (*v, 0.0)), qinv(q))
    return x, y, z


def euler_zxy(q):
    """Degrees for BVH channels Zrotation Xrotation Yrotation."""
    x, y, z, w = q
    m01, m11, m21 = 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)
    m20, m22 = 2 * (x * z - y * w), 1 - 2 * (x * x + y * y)
    return (math.degrees(math.atan2(-m01, m11)), math.degrees(math.asin(max(-1.0, min(1.0, m21)))),
            math.degrees(math.atan2(-m20, m22)))


def write_bvh(path, names, parents, bind, frames, fps):
    kids = {i: [k for k, p in enumerate(parents) if p == i] for i in range(-1, len(names))}
    order, lines = [], ["HIERARCHY"]

    def joint(i, depth):
        pad = "  " * depth
        off = bind[i][:3] if parents[i] < 0 else [bind[i][k] - bind[parents[i]][k] for k in range(3)]
        lines.append(f"{pad}{'ROOT' if parents[i] < 0 else 'JOINT'} {names[i]}")
        lines.append(pad + "{")
        lines.append(f"{pad}  OFFSET " + " ".join(f"{v * 100:.4f}" for v in off))
        move = "6 Xposition Yposition Zposition" if parents[i] < 0 else "3"
        lines.append(f"{pad}  CHANNELS {move} Zrotation Xrotation Yrotation")
        order.append(i)
        for k in kids[i]:
            joint(k, depth + 1)
        if not kids[i]:
            lines.extend([f"{pad}  End Site", pad + "  {", f"{pad}    OFFSET 0 3 0", pad + "  }"])
        lines.append(pad + "}")

    roots = kids[-1]
    if len(roots) != 1:
        raise SystemExit("expected one root bone")
    joint(roots[0], 0)
    lines += ["MOTION", f"Frames: {len(frames)}", f"Frame Time: {1.0 / fps:.6f}"]
    for fr in frames:
        world, row = {}, []
        for i in order:
            world[i] = qmul(fr[i][1], qinv(bind[i][3:7]))
            local = world[i] if parents[i] < 0 else qmul(qinv(world[parents[i]]), world[i])
            if parents[i] < 0:
                row += [f"{v * 100:.4f}" for v in fr[i][0]]
            row += [f"{v:.4f}" for v in euler_zxy(local)]
        lines.append(" ".join(row))
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--tool", default=str(HERE.parent / "motion_headless"))
    ap.add_argument("--model", default=str(HERE.parent / "assets/models/gaelic_player.glb"))
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    doc, blob = load_glb(a.model)
    nodes = doc["nodes"]
    up = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
    with tempfile.TemporaryDirectory() as tmp:
        bind_file, raw = Path(tmp) / "bind", Path(tmp) / "moves.json"
        bind_file.write_text(bind_rotations(doc, blob), encoding="utf-8")
        subprocess.run([a.tool, "--export-moves", a.model, str(raw), str(bind_file)], check=True)
        data = json.loads(raw.read_text(encoding="utf-8"))
    names = data["bones"]
    node = {nodes[i].get("name"): i for i in doc["skins"][0]["joints"]}
    parents = []
    for n in names:
        p = up.get(node[n])
        parents.append(names.index(nodes[p]["name"]) if p is not None and nodes[p].get("name") in names else -1)
    notes = {}
    for mv in data["moves"]:
        frames, balls = [], []
        for fr in mv["frames"]:
            rx, rz, yaw = fr["root"]
            turn = (0.0, math.sin(yaw / 2), 0.0, math.cos(yaw / 2))
            pose = []
            for b in fr["pose"]:
                x, y, z = qrot(turn, b[:3])
                pose.append(((x + rx, y, z + rz), qmul(turn, tuple(b[3:7]))))
            frames.append(pose)
            balls.append(fr["ball"])
        write_bvh(out / f"{mv['name']}.bvh", names, parents, data["bind"], frames, 30)
        notes[mv["name"]] = {"frames": len(frames), "fps": 30, "contact_s": mv["contact"] if mv["contact"] >= 0 else None,
                             "ball_m": [None if b is None else [round(v, 3) for v in b] for b in balls]}
    (out / "moves.json").write_text(json.dumps(notes, indent=1) + "\n", encoding="utf-8")
    print(f"{len(notes)} moves -> {out}")


if __name__ == "__main__":
    main()
