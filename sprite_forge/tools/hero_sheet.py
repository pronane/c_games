"""Review pictures of generated heroes: front, three-quarter, side, back and face, one row a player.  No credits, no GPU.

    python tools/hero_sheet.py library_owned/src/meshy/hero/soccer            # review_sheet.png in each hero folder
    python tools/hero_sheet.py library_owned/src/meshy/hero/soccer --all out.png
"""
import argparse
import os
import sys
from types import SimpleNamespace as NS

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import gltfread as G  # noqa: E402
from sforge import mhrender as MR  # noqa: E402

BG = (.80, .82, .85)


def load(folder):
    gl, bufs = G.read(os.path.join(folder, "model.glb"))[:2]
    parts = []
    for m in gl["meshes"]:
        for p in m["primitives"]:
            a = p["attributes"]
            V, N, UV = (np.asarray(G.accessor(gl, bufs, a[k]), float) for k in ("POSITION", "NORMAL", "TEXCOORD_0"))
            F = np.asarray(G.accessor(gl, bufs, p["indices"])).reshape(-1, 3)
            parts.append(NS(name="hero", role="body", V=V, N=N, UV=UV, F=F, C=None, image="skin"))
    lo = min(p.V[:, 1].min() for p in parts); hi = max(p.V[:, 1].max() for p in parts)
    s = 1.82 / (hi - lo)
    for p in parts:
        p.V = (p.V - [0, lo, 0]) * s
    tex = np.asarray(Image.open(os.path.join(folder, "base_color.png")).convert("RGBA").resize((2048, 2048), Image.BOX), np.float32) / 255
    return NS(parts=parts, images={}), {"skin": tex}


def row(folder, px=520):
    ch, tex = load(folder)
    posed = [(p, p.V, p.N) for p in ch.parts]
    top = max(p.V[:, 1].max() for p in ch.parts); V = ch.parts[0].V; head = V[V[:, 1] > top - .22].mean(0)
    views = [MR.View(yaw=y, centre=(0, .92, 0), height=2.0) for y in (0, 35, 90, 180)]
    ims = [MR.render(ch, posed, v, (px * 3 // 5, px), 2, BG, images=tex) for v in views]
    ims += [MR.render(ch, posed, MR.View(yaw=y, centre=(head[0], top - .14, head[2]), height=.36), (px, px), 2, BG, images=tex) for y in (0, 30)]
    out = Image.new("RGB", (sum(i.width for i in ims), px)); x = 0
    for i in ims:
        out.paste(i.convert("RGB"), (x, 0)); x += i.width
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("folder", help="a hero folder, or the folder of a sport's heroes"); ap.add_argument("--all", help="also stack every row into this picture")
    a = ap.parse_args()
    dirs = [a.folder] if os.path.isfile(os.path.join(a.folder, "model.glb")) else [os.path.join(a.folder, d) for d in sorted(os.listdir(a.folder)) if os.path.isfile(os.path.join(a.folder, d, "model.glb"))]
    if not dirs:
        raise SystemExit("no model.glb under " + a.folder)
    rows = []
    for d in dirs:
        rows.append(row(d)); rows[-1].save(os.path.join(d, "review_sheet.png")); print(d)
    if a.all:
        o = Image.new("RGB", (rows[0].width, sum(r.height for r in rows))); y = 0
        for r in rows:
            o.paste(r, (0, y)); y += r.height
        o.save(a.all)


if __name__ == "__main__":
    main()
