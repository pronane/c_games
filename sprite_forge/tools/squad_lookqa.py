#!/usr/bin/env python3
"""Look-QA sheet of a squad GLB's identities: each one's head, front and three-quarter, unlit with its skin atlas.

    python3 tools/squad_lookqa.py SQUAD.glb OUT.jpg [--prefixes v9,v10,...] [--cols 8]

The check for synthetic people after synth_squad (#736): the face painted in, the side of the head (the template's
skin, colour-matched) without the smear a single portrait leaves past the cheeks, hair and eyes in place."""
import argparse
import io
import os
import re
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import tailor as T  # noqa: E402
from sforge import capture_texture as CT  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402


def image_of(j, buf, material):
    m = next(m for m in j["materials"] if m["name"] == material)
    ti = m["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    im = j["images"][j["textures"][ti]["source"]]
    bv = j["bufferViews"][im["bufferView"]]
    o = bv.get("byteOffset", 0)
    return np.asarray(Image.open(io.BytesIO(bytes(buf[o:o + bv["byteLength"]]))).convert("RGB"))


def head_views(parts, j, buf, yaws=(0, 35), size=(220, 260)):
    body = parts["body"]
    top = body.V[:, 1].max()
    cut = top - .27                                        # crown to the base of the neck
    ims = []
    for y in yaws:
        canvas = None
        for name in ("body",):                 # skin only: hair shells are grey maps tinted in the shader, eyes need depth
            p = parts.get(name)
            if p is None or not p.material:
                continue
            keep = (p.V[p.F][:, :, 1] > cut).all(1)
            if not keep.any():
                continue
            try:
                tex = image_of(j, buf, p.material)
            except (StopIteration, KeyError):
                continue
            F = p.F[keep]
            fuv = p.UV[F].astype(np.float64).copy()
            fuv[..., 1] = 1 - fuv[..., 1]                       # glTF (u, 1 - v) -> the texture's own v
            used = np.unique(F); remap = -np.ones(len(p.V), int); remap[used] = np.arange(len(used))
            Vh = body.V[(body.V[:, 1] > cut)].astype(np.float64)      # frame on the head, the same for every part
            P = np.concatenate([p.V[used].astype(np.float64), Vh.min(0, keepdims=True), Vh.max(0, keepdims=True)])
            img = CT.render(P, remap[F], fuv, tex, y, size=size)[0]
            if canvas is None:
                canvas = img
            else:                                              # later parts over the head where they drew
                bg = (img == np.array([205, 210, 216])).all(-1)
                canvas = np.where(bg[..., None], canvas, img)
        ims.append(Image.fromarray(canvas.astype(np.uint8)))
    out = Image.new("RGB", (size[0] * len(ims), size[1]))
    for i, im in enumerate(ims):
        out.paste(im, (i * size[0], 0))
    return out


def main(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument("glb"); a.add_argument("out")
    a.add_argument("--prefixes"); a.add_argument("--cols", type=int, default=6)
    args = a.parse_args(argv)
    j, buf = read_glb(args.glb)
    have = sorted({m.group(1) for nd in j["nodes"] for m in [re.match(r"(v\d+)_body$", nd.get("name", ""))] if m},
                  key=lambda s: int(s[1:]))
    pres = args.prefixes.split(",") if args.prefixes else have
    tiles = []
    for pre in pres:
        parts = T.read_parts(args.glb, pre + "_")
        tiles.append(head_views(parts, j, buf))
        print(pre, "ok", flush=True)
    w, h = tiles[0].size
    rows = (len(tiles) + args.cols - 1) // args.cols
    sheet = Image.new("RGB", (w * args.cols, h * rows), (205, 210, 216))
    for i, t in enumerate(tiles):
        sheet.paste(t, ((i % args.cols) * w, (i // args.cols) * h))
    sheet.save(args.out, quality=88)
    print("wrote", args.out, sheet.size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
