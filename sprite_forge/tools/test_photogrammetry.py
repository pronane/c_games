#!/usr/bin/env python3
"""Photogrammetry for players (#740 phase 2).

    python tools/test_photogrammetry.py [GLB PREFIX]

A synthetic capture: the template head of a squad identity, rendered flat-lit (its own albedo) from 36 views on a
ring round the head with a little height change - the photos a phone orbit gives.
  1 known cameras: the bake puts the photos back on the UVs - PSNR against the identity's own skin >= 33 dB over
    the baked head texels, >= 80% of the head covered
  2 COLMAP (pycolmap) registers most of the photos from the pixels alone
  3 alignment (camera up + face-on photo 0 + scaled ICP + silhouette polish) puts the cameras within 1.5 degrees
    and 2.5 cm of the truth
  4 baking with the recovered cameras still gives a usable texture: >= 28 dB, >= 65% covered
  5 push-pull fills are smooth (no blocks): the filled texels' gradient is no rougher than the photo texels'"""
from __future__ import annotations

import os
import sys
import tempfile
import time

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import photogrammetry as PG  # noqa: E402
from sforge.tailor import read_parts  # noqa: E402

GLB = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "arena-fc", "Data", "models", "soccer_player.glb")
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "v0_"
R = []


def rec(name, ok, detail=""):
    R.append(ok)
    print(("ok   " if ok else "FAIL ") + name + ("   [%s]" % detail if detail != "" else ""))
    sys.stdout.flush()


def psnr(a, b):
    return 10 * np.log10(1 / max(float(((a - b) ** 2).mean()), 1e-12))


def main():
    from PIL import Image
    body = read_parts(GLB, PREFIX)["body"]
    hf, hv = PG.head_faces(body, GLB)
    skin, _ = PG.base_image(GLB, PREFIX)
    H = body.V[hv]; c = H.mean(0)

    def render(cam):
        P2, z = cam.project(body.V)
        _, tid, b1, b2 = PG.raster(P2, z, body.F, (cam.w, cam.h))
        img = np.zeros((cam.h, cam.w, 3), np.float32) + np.array([.35, .45, .4], np.float32)
        m = tid >= 0
        tri = body.F[tid[m]]; w1 = b1[m][:, None]; w2 = b2[m][:, None]
        uv = body.UV[tri[:, 0]] * (1 - w1 - w2) + body.UV[tri[:, 1]] * w1 + body.UV[tri[:, 2]] * w2
        img[m] = PG.bilinear(skin, uv * [skin.shape[1], skin.shape[0]])
        return img, m.astype(np.float32)

    t0 = time.time()
    cams, imgs, masks = [], [], []
    for k in range(36):
        yaw = np.radians(k * 10); pitch = np.radians(8 if k % 2 else -6)
        eye = c + .62 * np.array([np.sin(yaw) * np.cos(pitch), np.sin(pitch), np.cos(yaw) * np.cos(pitch)])
        cam = PG.look_at(eye, c, 34, (640, 640))
        im, m = render(cam)
        cams.append(cam); imgs.append(im); masks.append(m)
    print("rendered 36 views in %.0fs" % (time.time() - t0))
    res = 1024
    gt = np.asarray(Image.fromarray((skin * 255).astype(np.uint8)).resize((res, res), Image.LANCZOS), np.float32) / 255

    b = PG.bake(body.V, body.F, body.UV, imgs, cams, masks, res, faces=hf, log=lambda *a: None)
    sel = b["texels"] & (b["weight"] > 0)
    p1 = psnr(b["texture"][sel], gt[sel])
    rec("known cameras: the bake reproduces the skin (>= 33 dB, >= 80% of the head)", p1 >= 33 and b["coverage"] >= .8,
        "%.1f dB, %.0f%%" % (p1, 100 * b["coverage"]))
    fill = b["texels"] & (b["weight"] <= 0)
    if fill.sum() > 50:
        gy, gx = np.gradient(b["texture"].mean(2))
        g = np.hypot(gx, gy)
        rec("push-pull fills are smooth (no blocks)", g[fill].mean() <= 1.5 * g[sel].mean() + 1e-3,
            "%.4f filled vs %.4f photo" % (g[fill].mean(), g[sel].mean()))
    with tempfile.TemporaryDirectory() as td:
        paths = []
        for k, im in enumerate(imgs):
            pth = os.path.join(td, "%02d.png" % k)
            Image.fromarray((im * 255).astype(np.uint8)).save(pth); paths.append(pth)
        sc, pts, _ = PG.sfm(paths, os.path.join(td, "colmap"), masks, log=print)
        nreg = sum(x is not None for x in sc)
        rec("COLMAP registers most photos from the pixels", nreg >= 18, "%d of 36, %d points" % (nreg, len(pts)))
        sim, tc, resid = PG.align(sc, pts, H, 0, log=print, target_V=body.V)
        sim, tc, iou = PG.refine_alignment(sc, masks, body.V, sim, log=print, F=body.F)
    ce = [np.linalg.norm(a.center - g.center) for a, g in zip(tc, cams) if a is not None]
    re = [np.degrees(np.arccos(np.clip((np.trace(a.R @ g.R.T) - 1) / 2, -1, 1))) for a, g in zip(tc, cams) if a is not None]
    rec("alignment: cameras within 1.5 degrees and 2.5 cm of the truth", np.median(re) <= 1.5 and np.median(ce) <= .025,
        "median %.2f deg, %.1f mm" % (np.median(re), 1000 * np.median(ce)))
    b2 = PG.bake(body.V, body.F, body.UV, imgs, tc, masks, res, faces=hf, log=lambda *a: None)
    sel2 = b2["texels"] & (b2["weight"] > 0)
    p2 = psnr(b2["texture"][sel2], gt[sel2])
    rec("recovered cameras: a usable texture (>= 28 dB, >= 65% covered)", p2 >= 28 and b2["coverage"] >= .65,
        "%.1f dB, %.0f%%" % (p2, 100 * b2["coverage"]))
    print("\n%s: %d of %d" % ("all photogrammetry checks passed" if all(R) else "FAILED", sum(R), len(R)))
    return 0 if all(R) else 1


if __name__ == "__main__":
    sys.exit(main())
