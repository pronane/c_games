#!/usr/bin/env python3
"""Paint the kit sheets for the Sprite Forge footballers (sforge/herofit.py kit_uv layout).

    jersey  v .05-.49, collar and cuffs above it; u .15 (front centre) to .85 (back centre), mirrored left to right
    shorts  v .55-.80, hem trim below it; the side of the leg is at u .25
    socks   v .83-.99, a band under the turnover

In kit_home.png blue is replaced by the county's first colour and yellow by its second (applyCountyKit in src/main.c).
kit_normal.png and kit_rough_ao.png hold the knit and soft folds shared by every kit.

    python3 tools/paint_kit_sheets.py            # writes assets/textures/kit_*.png
    python3 tools/paint_kit_sheets.py --check    # the files on disk match
"""
import argparse
import io
import sys
from pathlib import Path

import numpy as np
from PIL import Image

TEX = Path(__file__).resolve().parents[1] / "assets" / "textures"
N = 1024
BLUE, GOLD = (120, 140, 225), (255, 222, 31)
#          body             trim             shorts           shorts side      socks            sock band
KITS = {
    "home": (BLUE, GOLD, GOLD, BLUE, BLUE, GOLD),
    "away": ((200, 20, 40), (21, 154, 43), (238, 238, 236), (200, 20, 40), (200, 20, 40), (21, 154, 43)),
    "gk_home": ((20, 170, 90), (10, 93, 51), (28, 28, 30), (20, 170, 90), (20, 170, 90), (10, 93, 51)),
    "gk_away": ((250, 140, 20), (31, 31, 31), (31, 31, 31), (250, 140, 20), (250, 140, 20), (31, 31, 31)),
    "referee": ((25, 25, 25), (237, 206, 0), (26, 26, 26), (26, 26, 26), (25, 25, 25), (237, 206, 0)),
    "umpire": ((245, 245, 243), (245, 245, 243), (40, 40, 44), (40, 40, 44), (30, 30, 30), (30, 30, 30)),
}


def noise(rng, fx, fy):
    """Smooth tileable noise, about -1..1, with features fx by fy texels."""
    k = np.fft.fftfreq(N)
    f = np.exp(-2 * (np.pi * k * fx / 2.5) ** 2)[None, :] * np.exp(-2 * (np.pi * k * fy / 2.5) ** 2)[:, None]
    x = np.fft.ifft2(np.fft.fft2(rng.normal(size=(N, N))) * f).real
    return x / (3 * x.std())


def sheet(kit):
    body, trim, shorts, side, socks, band = (np.array(c, float) for c in KITS[kit])
    v, u = (np.mgrid[0:N, 0:N] + 0.5) / N
    im = np.zeros((N, N, 3))
    im[:] = body
    im[v < 0.050] = trim
    m = v > 0.52
    im[m] = shorts
    im[m & (np.abs(u - 0.25) < 0.018) & (v < 0.81)] = side
    im[v > 0.82] = socks
    im[(v > 0.852) & (v < 0.884)] = band
    return im


def png(a, mode="RGB"):
    b = io.BytesIO()
    Image.fromarray(np.clip(a, 0, 255).round().astype(np.uint8), mode).save(b, "PNG", optimize=True)
    return b.getvalue()


def cloth():
    rng = np.random.default_rng(1105)
    y, x = np.mgrid[0:N, 0:N]
    knit = 0.5 * np.cos(2 * np.pi * x / 8) * np.cos(2 * np.pi * (y / 8 + 0.5 * np.floor(x / 4) % 1))
    fold = 9 * noise(rng, 60, 150) + 4 * noise(rng, 110, 45)
    h = fold + 0.30 * knit
    gx, gy = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) / 2, (np.roll(h, -1, 0) - np.roll(h, 1, 0)) / 2
    n = np.stack([-gx * 1.6, gy * 1.6, np.ones_like(h)], -1)
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    fine = noise(rng, 12, 12)
    ra = np.stack([200 + 10 * fine + 6 * knit, 236 + 12 * np.clip(fold / 6, -1, 1) + 6 * knit, np.full_like(h, 255)], -1)
    return (n * 0.5 + 0.5) * 255, ra


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    n, ra = cloth()
    out = {f"kit_{k}.png": sheet(k) for k in KITS}
    out.update({"kit_normal.png": n, "kit_rough_ao.png": ra})
    bad = []
    for name, im in out.items():
        path = TEX / name
        if a.check:
            have = np.asarray(Image.open(path).convert("RGB")).astype(int) if path.exists() else None
            if have is None or have.shape != im.shape or np.abs(have - np.clip(im, 0, 255).round()).max() > 2:
                bad.append(name)
        else:
            path.write_bytes(png(im))
    if bad:
        sys.exit("kit sheets differ from what this tool paints: " + ", ".join(bad))
    print("kit sheets", "match" if a.check else "written")


if __name__ == "__main__":
    main()
