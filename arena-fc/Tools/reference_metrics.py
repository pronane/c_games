#!/usr/bin/env python3
"""Reference targets from gameplay footage (#732): the graphics gate's image measures on clean gameplay frames.

    python3 Tools/reference_metrics.py --name efootball27 CLIP.mp4 [CLIP2.mp4 ...] [--every 10] [--width 1280]
    python3 Tools/reference_metrics.py --name arena --frames DIR_OF_PNGS        (our own frames, same measures)

Footage is reference only (never committed, never trained on). Frames are scaled to --width so every source is
measured at the same size. A frame is gameplay when grass covers 35-90% of it (cut-scenes, menus and the
YouTube overlay frames of a screen recording fall outside). On top of the gate's measures (Tools/graphics_benchmark
image_metrics: edges, detail, speckle, brightness, colour):
  grain_pct          speckle on the grass only (sparkling turf, noisy textures: the "grainy" look)
  blotch             mean local contrast of the grass at 8 px scale (mottled shading / compression blocks)
  player_height_frac median height of the non-grass blobs standing on the grass (players) / frame height
  grass_teal         median G - B on the grass (low = teal turf; real and game turf is yellow-green, ~30+)
Writes Tools/reference_targets_<name>.json: per-measure median, 25th and 75th percentiles, frame count.
"""
import argparse
import glob
import json
import os
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from graphics_benchmark import image_metrics  # noqa: E402

KEYS = ("aa_edge_smoothness", "detail", "speckle_pct", "dynamic_range", "colourfulness", "grass_saturation",
        "grass_brightness", "grain_pct", "blotch", "player_height_frac", "grass_teal", "aa_pitch", "pitch_top_frac")


def aa_pitch(img):
    """the gate's edge measure on the middle of the picture only (12-62% down, 20-78% across): no HUD.
    5 Dec: on the whole frame our HUD (hard-edged panels, small text) was most of the strong edges - 0.43 full
    frame against 0.75 on the pitch, where eFootball is 0.91 / 0.97"""
    H, W, _ = img.shape
    a = img[int(H * .12):int(H * .62), int(W * .2):int(W * .78)]
    lum = .299 * a[..., 0] + .587 * a[..., 1] + .114 * a[..., 2]
    gx = np.abs(lum[1:-1, 2:] - lum[1:-1, :-2]); gy = np.abs(lum[2:, 1:-1] - lum[:-2, 1:-1])
    edge = np.maximum(gx, gy) > 60
    nb = np.stack([lum[:-2, 1:-1], lum[2:, 1:-1], lum[1:-1, :-2], lum[1:-1, 2:]])
    lo, hi = nb.min(0), nb.max(0)
    c = lum[1:-1, 1:-1]
    span = np.maximum(hi - lo, 1)
    mid = ((c - lo) / span > .15) & ((hi - c) / span > .15)
    return round(float(mid[edge].mean()), 4) if edge.sum() >= 200 else None


def extra_metrics(png):
    """grain, blotch and player height (see the module doc)"""
    from scipy import ndimage as nd
    a = np.asarray(Image.open(png).convert("RGB")).astype(np.float32)
    pitch_aa = aa_pitch(a)
    # #733 camera angle: how far down the frame the far side of the pitch starts (first row that is mostly
    # grass).  A high, steep camera fills the frame with grass (0); eFootball shows the stands above it.
    fg = (a[..., 1] > a[..., 0] + 12) & (a[..., 1] >= a[..., 2] - 4)
    rows = np.nonzero(fg.mean(1) > .5)[0]
    pitch_top = float(rows[0] / a.shape[0]) if len(rows) else None
    H, W, _ = a.shape
    a = a[int(H * .06):int(H * .94), int(W * .03):int(W * .97)]
    R, G, B = a[..., 0], a[..., 1], a[..., 2]
    lum = .299 * R + .587 * G + .114 * B
    # grass: green over red, and not bluer than green (our own grade turned turf teal - G close to B - on 5 Dec;
    # the gate's own grass test needs G > B + 12 and would drop those frames)
    grass = (G > R + 12) & (G >= B - 4)
    out = {"aa_pitch": pitch_aa, "pitch_top_frac": pitch_top, "grass_share": float(grass.mean()), "grass_teal": float(np.median((G - B)[grass])) if grass.any() else None}
    med = nd.median_filter(lum, 3)
    g_in = nd.binary_erosion(grass, iterations=2)
    out["grain_pct"] = round(float((np.abs(lum - med)[g_in] > 10).mean() * 100), 3) if g_in.any() else None
    lo = nd.uniform_filter(lum, 9)
    loc = np.abs(nd.uniform_filter(lum, 3) - lo)
    out["blotch"] = round(float(loc[g_in].mean()), 3) if g_in.any() else None
    # players: blobs that are not grass, fully surrounded by grass, a plausible size and taller than wide
    fg = nd.binary_opening(~grass, iterations=1) & nd.binary_dilation(grass, iterations=6)
    lab, n = nd.label(fg)
    hs = []
    for sl in nd.find_objects(lab):
        h, w = sl[0].stop - sl[0].start, sl[1].stop - sl[1].start
        if 8 <= h <= .4 * a.shape[0] and h > 1.2 * w:
            hs.append(h)
    out["player_height_frac"] = round(float(np.median(hs) / H), 4) if len(hs) >= 3 else None
    return out


def frames_from(video, every, width, td):
    pat = os.path.join(td, os.path.basename(video) + "_%04d.png")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", video, "-vf", "fps=1/%g,scale=%d:-2" % (every, width), pat],
                   check=True)
    return sorted(glob.glob(pat.replace("%04d", "*")))


def measure(pngs, log=print):
    rows = []
    for p in pngs:
        x = extra_metrics(p)
        if not .35 <= x["grass_share"] <= .9:
            continue
        m = image_metrics(p)
        m.update(x)
        rows.append(m)
    res = {}
    for k in KEYS:
        v = np.array([r[k] for r in rows if r.get(k) is not None], float)
        if len(v):
            res[k] = {"median": round(float(np.median(v)), 4), "p25": round(float(np.percentile(v, 25)), 4),
                      "p75": round(float(np.percentile(v, 75)), 4)}
    log("%d gameplay frames of %d" % (len(rows), len(pngs)))
    return res, len(rows)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("clips", nargs="*")
    ap.add_argument("--name", required=True)
    ap.add_argument("--frames", help="a folder of PNG frames instead of clips")
    ap.add_argument("--every", type=float, default=10.0)
    ap.add_argument("--width", type=int, default=1280)
    ap.add_argument("--out")
    a = ap.parse_args(argv)
    with tempfile.TemporaryDirectory() as td:
        if a.frames:
            pngs = []
            for p in sorted(glob.glob(os.path.join(a.frames, "*.png"))):
                q = os.path.join(td, os.path.basename(p))
                im = Image.open(p).convert("RGB")
                im.resize((a.width, round(im.height * a.width / im.width)), Image.LANCZOS).save(q)
                pngs.append(q)
        else:
            pngs = [f for c in a.clips for f in frames_from(c, a.every, a.width, td)]
        res, n = measure(pngs)
    doc = {"source": a.name, "frames": n, "width": a.width, "every_s": a.every,
           "note": "reference only - footage never committed or trained on (#732)", "metrics": res}
    out = a.out or os.path.join(HERE, "reference_targets_%s.json" % a.name)
    with open(out, "w") as f:
        json.dump(doc, f, indent=1)
    print(json.dumps(res, indent=1))
    print("wrote", out)


if __name__ == "__main__":
    main()
