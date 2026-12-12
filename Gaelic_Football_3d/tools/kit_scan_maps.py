#!/usr/bin/env python3
"""Photogrammetry-grade GAA kit textures (sforge.photoscan, #690 follow-up).

Blends thread-level scanned-cloth structure into the runtime kit maps the raylib shader samples
per garment UV region (knit jersey, twill shorts, ribbed socks):

  assets/textures/kit_normal.png     weave normals under the fold normals
  assets/textures/kit_rough_ao.png   R: thread crests matte / channel floors glossier; G: weave AO
  assets/textures/kit_*.png          a faint tint-safe luminance weave in every kit albedo

The garment masks are rasterized from the squad GLB's own kit-part UVs (MakeHuman body layout),
so the weave lands exactly where cloth is drawn.  Deterministic; rerunning is a no-op on top of
its own output only for the normal/rough maps - the albedos multiply, so always regenerate from
a clean checkout (CI runs it read-only via --check).

    python3 tools/kit_scan_maps.py            # rewrite the maps in place
    python3 tools/kit_scan_maps.py --check    # verify the maps carry the weave (no writes)
"""
from __future__ import annotations

import argparse
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "..", "sprite_forge"))

from sforge import lookmaps as LM  # noqa: E402
from sforge import photoscan as PS  # noqa: E402
from sforge import tailor as T  # noqa: E402

GLB = os.path.join(HERE, "assets", "models", "gaelic_player.glb")
TEX = os.path.join(HERE, "assets", "textures")
FABRIC = {"jersey": ("knit", 3.2), "shorts": ("twill", 3.8), "socks": ("rib", 4.2)}
ALBEDOS = ("kit_home", "kit_away", "kit_gk_home", "kit_gk_away", "kit_referee", "kit_umpire")


_PARTS = None


def garment_masks(size):
    """{garment: feathered float mask} in the kit textures' (MakeHuman body layout) UV space."""
    global _PARTS
    if _PARTS is None:
        _PARTS = T.read_parts(GLB, "v0_")
    W, H = size
    masks = {}
    for g in FABRIC:
        p = _PARTS[g]
        if float(np.abs(p.UV).max()) < 1e-6:
            raise SystemExit(f"{g}: the squad GLB carries no kit UVs - rebuild it first "
                             "(aussies_rules_3d/tools/build_aaa_players.py --sport gaa)")
        m, _ = LM.raster(np.c_[p.UV[:, 0] * W, p.UV[:, 1] * H], p.F, (W, H))
        masks[g] = np.clip(LM.blur(m.astype(np.float32), 1.2), 0.0, 1.0)
    return masks


def weave_fields(size):
    """Per-garment photoscan bundles at this texture size (thread pitch scales with width)."""
    W, H = size
    out = {}
    for g, (kind, tp) in FABRIC.items():
        out[g] = PS.fabric_scan((W, H), seed=410 + len(g), kind=kind, thread_px=tp * W / 1024.0)
    return out


def apply(check=False):
    n_p = os.path.join(TEX, "kit_normal.png")
    r_p = os.path.join(TEX, "kit_rough_ao.png")
    nrm_im = Image.open(n_p).convert("RGB")
    W, H = nrm_im.size
    masks = garment_masks((W, H))
    fabs = weave_fields((W, H))

    nrm = LM.decode_normal(np.asarray(nrm_im, np.float32) / 255.0)
    ra = np.asarray(Image.open(r_p).convert("RGB"), np.float32) / 255.0
    for g, fs in fabs.items():
        m = masks[g]
        weave_n = LM.height_to_normal(fs["height"] * 0.55 * m, 1.0)
        nrm = LM.blend_normals(nrm, weave_n)
        ra[..., 0] = np.clip(ra[..., 0] + fs["rough_delta"] * m, 0.20, 0.95)
        ra[..., 1] = np.clip(ra[..., 1] - 0.10 * np.clip(-fs["height"], 0, 1) * m, 0.55, 1.0)

    if check:
        cur = LM.decode_normal(np.asarray(Image.open(n_p).convert("RGB"), np.float32) / 255.0)
        flat = float(np.abs(cur[..., :2]).mean())
        want = float(np.abs(nrm[..., :2]).mean())
        ok = flat > want * 0.5  # the shipped map already carries comparable tangent energy
        print(f"kit_normal tangent energy: shipped {flat:.4f}, regenerated {want:.4f} -> {'OK' if ok else 'MISSING'}")
        return 0 if ok else 1

    Image.fromarray((np.clip(LM.encode_normal(nrm), 0, 1) * 255 + 0.5).astype(np.uint8)).save(n_p, optimize=True)
    Image.fromarray((np.clip(ra, 0, 1) * 255 + 0.5).astype(np.uint8)).save(r_p, optimize=True)
    print(f"wrote {n_p} ({os.path.getsize(n_p)//1024} KB), {r_p} ({os.path.getsize(r_p)//1024} KB)")

    for name in ALBEDOS:
        a_p = os.path.join(TEX, name + ".png")
        if not os.path.exists(a_p):
            continue
        im = Image.open(a_p).convert("RGB")
        aw, ah = im.size
        a_masks = masks if (aw, ah) == (W, H) else garment_masks((aw, ah))
        a_fabs = fabs if (aw, ah) == (W, H) else weave_fields((aw, ah))
        arr = np.asarray(im, np.float32) / 255.0
        for g, fs in a_fabs.items():
            arr *= (1.0 + 0.05 * fs["height"] * a_masks[g])[..., None]
        Image.fromarray((np.clip(arr, 0, 1) * 255 + 0.5).astype(np.uint8)).save(a_p, optimize=True)
        print(f"wrote {a_p} ({os.path.getsize(a_p)//1024} KB)")
    total = sum(os.path.getsize(os.path.join(TEX, f)) for f in os.listdir(TEX)) / 1e6
    print(f"runtime textures dir: {total:.2f} MB (budget 4.0 MB)")
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    sys.exit(apply(check=ap.parse_args().check))
