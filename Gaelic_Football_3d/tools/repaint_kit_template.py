#!/usr/bin/env python3
"""Repaint the shorts band of the team kit template so it follows the county trim colour.

The runtime kit shader (`applyCountyKit` in src/main.c) recolours only two regions of
assets/textures/kit_home.png:

  * blue-dominant texels  -> the county primary colour  (shirt body, socks)
  * yellow-dominant texels -> the county trim colour     (collar, cuff, sock hoop)

The shorts UV islands happen to sit on plain white texels, which the shader leaves alone, so
every county wears white shorts no matter what. Painting the shorts islands with the template's
own trim yellow puts them on the trim branch, which gives "shirt in the primary, shorts in the
trim" -- white shirt / red shorts for a white-and-red county, navy shirt / gold shorts for
North Coast, and so on.

Run with --check to verify the template already matches the shipped UVs; run bare to rewrite it.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "Gaelic_Football_3d"
GLB = GAME / "assets" / "models" / "gaelic_player.glb"
TEMPLATE = GAME / "assets" / "textures" / "kit_home.png"
PARTS = ("jersey", "shorts")


def _glb_json(path: Path):
    data = path.read_bytes()
    magic, version, length = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67:
        raise SystemExit("%s is not a GLB" % path)
    off, chunks = 12, []
    while off < length:
        clen, ctype = struct.unpack_from("<II", data, off)
        chunks.append((ctype, data[off + 8:off + 8 + clen]))
        off += 8 + clen
    return json.loads(chunks[0][1]), chunks[1][1]


def _accessor(doc, buf, index):
    import numpy as np
    acc = doc["accessors"][index]
    view = doc["bufferViews"][acc["bufferView"]]
    start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    comps = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[acc["type"]]
    dtype = {5126: "<f4", 5123: "<u2", 5125: "<u4", 5121: "<u1"}[acc["componentType"]]
    return np.frombuffer(buf, dtype=dtype, count=acc["count"] * comps,
                         offset=start).reshape(acc["count"], comps)


def uv_islands(part: str):
    """Every triangle of every `v*_<part>` mesh, in normalised UV space."""
    import numpy as np
    doc, buf = _glb_json(GLB)
    tris = []
    for mesh in doc["meshes"]:
        name = mesh.get("name", "")
        if name.split("_")[0][:1] != "v" or not name.endswith("_" + part):
            continue
        for prim in mesh["primitives"]:
            uv = _accessor(doc, buf, prim["attributes"]["TEXCOORD_0"]).astype("f8")
            idx = _accessor(doc, buf, prim["indices"]).astype("i8").reshape(-1)
            for t in range(0, len(idx), 3):
                tris.append(uv[idx[t:t + 3]])
    if not tris:
        raise SystemExit("no %s triangles found in %s" % (part, GLB))
    return tris


def raster(tris, w, h):
    """Boolean coverage mask at texture resolution (pixel centres, half-open)."""
    import numpy as np
    mask = np.zeros((h, w), dtype=bool)
    for tri in tris:
        u = tri[:, 0] * w
        v = tri[:, 1] * h
        x0, x1 = int(max(0, u.min())), int(min(w, u.max()) + 1)
        y0, y1 = int(max(0, v.min())), int(min(h, v.max()) + 1)
        if x1 <= x0 or y1 <= y0:
            continue
        xs, ys = np.meshgrid(np.arange(x0, x1) + 0.5, np.arange(y0, y1) + 0.5)
        ax, ay, bx, by, cx, cy = u[0], v[0], u[1], v[1], u[2], v[2]
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-12:
            continue
        l1 = ((by - cy) * (xs - cx) + (cx - bx) * (ys - cy)) / d
        l2 = ((cy - ay) * (xs - cx) + (ax - cx) * (ys - cy)) / d
        l3 = 1.0 - l1 - l2
        inside = (l1 >= -1e-6) & (l2 >= -1e-6) & (l3 >= -1e-6)
        mask[y0:y1, x0:x1] |= inside
    return mask


def normalise_primary(rgb, base=(120.0, 140.0, 225.0)):
    """Rebalance the primary (blue) region so a bright county colour stays bright.

    `applyCountyKit` scales the primary by lum = weighted(blue texel)/145 clamped to [0.35,1.35].
    The shipped template's blue is dark (lum ~0.52), which is why a white primary renders mid-grey.
    Rescaling the region so its median lum is ~1.0 keeps the baked shading but lets a white or
    navy palette entry come out as the colour it says it is.
    """
    import numpy as np
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    sel = (b > r + 24) & (b > g + 10)
    if sel.sum() < 1000:
        raise SystemExit("template has no primary texels to normalise")
    lum = (0.299 * r + 0.587 * g + 0.114 * b) / 145.0
    shade = np.ones_like(lum)
    shade[sel] = lum[sel] / max(1e-6, float(np.median(lum[sel])))
    out = rgb.copy()
    for c in range(3):
        out[..., c] = np.where(sel, np.clip(base[c] * shade, 0, 255), out[..., c])
    return out


def trim_yellow(rgb):
    """Median colour of the template's existing trim texels - the mask the shader keys on."""
    import numpy as np
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    sel = (r > 170) & (g > 130) & (b < 110)
    if sel.sum() < 1000:
        raise SystemExit("template has no trim texels; nothing to copy the mask colour from")
    return np.median(rgb[sel], axis=0)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true", help="report coverage, do not write")
    ap.add_argument("--preview", default=None, help="write a PNG of the repainted template")
    a = ap.parse_args(argv)
    import numpy as np
    from PIL import Image

    img = Image.open(TEMPLATE).convert("RGB")
    w, h = img.size
    rgb = np.asarray(img).astype("f8")
    base = trim_yellow(rgb)
    shorts = raster(uv_islands("shorts"), w, h)
    jersey = raster(uv_islands("jersey"), w, h)
    overlap = int((shorts & jersey).sum())
    print("template %dx%d  trim mask rgb(%.0f,%.0f,%.0f)" % (w, h, *base))
    print("shorts islands cover %d texels (jersey overlap %d)" % (int(shorts.sum()), overlap))
    if overlap:
        raise SystemExit("shorts and jersey share texels - refusing to repaint")
    if a.check:
        return 0

    rgb = normalise_primary(rgb)
    base = trim_yellow(rgb)
    out = rgb.copy()
    ys, xs = np.nonzero(shorts)
    weave = np.where(((xs + ys) & 1) == 1, 3.0, -3.0)
    shade = 0.92 + 0.08 * (ys - ys.min()) / max(1.0, float(ys.max() - ys.min()))
    for c in range(3):
        out[ys, xs, c] = np.clip(base[c] * shade + weave, 0, 255)
    res = Image.fromarray(np.clip(out, 0, 255).astype("uint8"), "RGB")
    res.save(TEMPLATE)
    print("repainted %s (shorts now follow the county trim)" % TEMPLATE.relative_to(ROOT))
    if a.preview:
        res.save(a.preview)
        print("preview -> %s" % a.preview)
    return 0


if __name__ == "__main__":
    sys.exit(main())
