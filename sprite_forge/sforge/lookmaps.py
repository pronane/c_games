"""Surface maps for the FC 25 player look (#546): recolourable kit maps, decal atlas, per-identity skin, mip chains.

Sprite Forge keeps the geometry, UVs, skeleton and skin weights; Meshy Retexture (`forge.py meshy retexture`) paints
surface detail on *our* meshes with their original UVs.  This module turns those maps into what a game samples:

  kit_maps()     one map set per garment type, shared by every team:
                   <g>_detail.png  L    Meshy's base colour as a grey detail layer (128 = 1.0, x2 range); the engine
                                        tints it with the team colour (kits.py "tint") and the kitdesign pattern masks
                   <g>_normal.png  RGB  Meshy's weave / stitching normal + Sprite Forge's baked folds (OpenGL +Y)
                   <g>_orm.png     RGB  glTF order: R occlusion, G roughness, B metallic
                 each covers only its garment's panels of the shared kit atlas; `texture_transform` gives the
                 KHR_texture_transform that maps atlas UV onto it, so a 1K shorts map is 1K of shorts, not 1K of atlas
  fold_height()  waist gather, sleeve-hem roll, shorts hip folds and underarm creases, as a height field over the
                 garment's UV panel, from the bind-pose mesh: baked into the normal map, so the triangle count is unchanged
  decal_atlas()  2K RGBA: crests (original designs) and the shirt lettering; `decal_layout` maps each print area of
                 the kit atlas (tailor.PRINT) onto its atlas slot - the "UV islands" for chest, back and shorts
  skin_maps()    per identity: 2K albedo (its own 1K skin upsampled, with the 2K MakeHuman source's fine detail
                 carried over below the neck), its own 2K normal (soft pores >= 2 px, knuckle and knee creases from
                 its own albedo) and ORM; the face keeps its albedo and gets a flat normal - faces stay MakeHuman
  mip_chain() / write_dds()   full mip chains, filtered per kind: sRGB colour averaged in linear light, normals
                 renormalised, alpha-tested cards keep their coverage - the fix for skin that sparkles at distance
"""
from __future__ import annotations

import io
import json
import os
import struct

import numpy as np
from PIL import Image, ImageFilter

from .tailor import LAYOUT, PRINT

GARMENTS = {"jersey": ("torso_front", "torso_back", "sleeve_L", "sleeve_R"),
            "shorts": ("shorts_L", "shorts_R"), "socks": ("socks_L", "socks_R"), "boots": ("boots_L", "boots_R")}
SIZES = {"jersey": 2048, "shorts": 1024, "socks": 1024, "boots": 1024}       # long side, px (#546 proposed)
SKIN_SIZE = 2048


# ------------------------------------------------------------------------------------------------ helpers
def srgb_to_lin(a):
    return np.where(a <= .04045, a / 12.92, ((a + .055) / 1.055) ** 2.4)


def lin_to_srgb(a):
    a = np.clip(a, 0, 1)
    return np.where(a <= .0031308, a * 12.92, 1.055 * a ** (1 / 2.4) - .055)


def load(path, mode="RGB", size=None):
    im = Image.open(path).convert(mode)
    if size and im.size != tuple(size):
        im = im.resize(tuple(size), Image.LANCZOS)
    a = np.asarray(im, np.float32) / 255.0
    return a


def save(path, a, mode=None, jpeg_quality=None):
    a = np.clip(np.asarray(a), 0, 1)
    u8 = (a * 255 + .5).astype(np.uint8)
    if mode is None:
        mode = "L" if u8.ndim == 2 else {3: "RGB", 4: "RGBA"}[u8.shape[2]]
    im = Image.fromarray(u8, mode)
    if jpeg_quality:
        im.convert("RGB").save(path, "JPEG", quality=jpeg_quality, subsampling=0, optimize=True)
    else:
        im.save(path, optimize=True)
    return path


def garment_rect(g):
    """(x0, y0, x1, y1) of a garment's panels in the shared kit atlas UV."""
    r = np.array([LAYOUT[p] for p in GARMENTS[g]], float)
    return float(r[:, 0].min()), float(r[:, 1].min()), float(r[:, 2].max()), float(r[:, 3].max())


def texture_transform(rect):
    """KHR_texture_transform for a map that covers only `rect` of the atlas: uv' = offset + scale * uv."""
    x0, y0, x1, y1 = rect
    return {"offset": [-x0 / (x1 - x0), -y0 / (y1 - y0)], "scale": [1.0 / (x1 - x0), 1.0 / (y1 - y0)]}


def map_size(g, sizes=None):
    x0, y0, x1, y1 = garment_rect(g)
    w, h = x1 - x0, y1 - y0
    L = (sizes or SIZES)[g]
    return (L, max(4, int(round(L * h / w)))) if w >= h else (max(4, int(round(L * w / h))), L)


def blur(a, sigma):
    if sigma <= 0:
        return a
    from scipy.ndimage import gaussian_filter
    s = (sigma, sigma) if a.ndim == 2 else (sigma, sigma, 0)
    return gaussian_filter(np.asarray(a, np.float32), s, mode="wrap")


def decode_normal(a):
    n = a[..., :3] * 2 - 1
    return n / np.maximum(1e-6, np.linalg.norm(n, axis=-1, keepdims=True))


def encode_normal(n):
    n = n / np.maximum(1e-6, np.linalg.norm(n, axis=-1, keepdims=True))
    return n * .5 + .5


def blend_normals(base, detail):
    """Reoriented normal mapping (Barré-Brisebois & Hill): detail laid over base, both tangent-space unit vectors."""
    t = base + np.array([0, 0, 1.0])
    u = detail * np.array([-1, -1, 1.0])
    r = t * (t * u).sum(-1, keepdims=True) / np.maximum(1e-6, t[..., 2:3]) - u
    return r / np.maximum(1e-6, np.linalg.norm(r, axis=-1, keepdims=True))


def height_to_normal(h, strength):
    gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * .5 * strength
    gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * .5 * strength
    n = np.stack([-gx, gy, np.ones_like(h)], -1)          # OpenGL +Y: image rows run down, V runs up
    return n / np.linalg.norm(n, axis=-1, keepdims=True)


def raster(uv_px, F, size, values=None):
    """Rasterise triangles (pixel-space UV) into an image: coverage mask and, optionally, barycentric-interpolated
    per-vertex `values` (N x C).  Pure NumPy, one bounding box per triangle."""
    W, H = size
    mask = np.zeros((H, W), bool)
    out = None if values is None else np.zeros((H, W, values.shape[1]), np.float32)
    cnt = np.zeros((H, W), np.float32)
    for f in F:
        p = uv_px[f]
        x0, y0 = np.floor(p.min(0)).astype(int)
        x1, y1 = np.ceil(p.max(0)).astype(int)
        x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, W - 1), min(y1, H - 1)
        if x1 < x0 or y1 < y0:
            continue
        xs, ys = np.meshgrid(np.arange(x0, x1 + 1) + .5, np.arange(y0, y1 + 1) + .5)
        (ax, ay), (bx, by), (cx, cy) = p
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-12:
            continue
        l0 = ((by - cy) * (xs - cx) + (cx - bx) * (ys - cy)) / d
        l1 = ((cy - ay) * (xs - cx) + (ax - cx) * (ys - cy)) / d
        l2 = 1 - l0 - l1
        inside = (l0 >= -1e-4) & (l1 >= -1e-4) & (l2 >= -1e-4)
        if not inside.any():
            continue
        sub = mask[y0:y1 + 1, x0:x1 + 1]
        sub |= inside
        if out is not None:
            v = l0[..., None] * values[f[0]] + l1[..., None] * values[f[1]] + l2[..., None] * values[f[2]]
            out[y0:y1 + 1, x0:x1 + 1][inside] += v[inside]
            cnt[y0:y1 + 1, x0:x1 + 1][inside] += 1
    if out is not None:                       # overlapping UV triangles (inner / outer layers) are averaged
        out /= np.maximum(cnt, 1)[..., None]
    return mask, out


def edge_feather(mask, px=4):
    """0 at an island's border rising to 1 `px` pixels inside: seams carry no relief (no lit or dark lines)."""
    from scipy.ndimage import distance_transform_edt
    d = distance_transform_edt(np.pad(mask, 1))[1:-1, 1:-1]
    return np.clip((d - 1) / px, 0, 1).astype(np.float32)


def masked_blur(a, mask, sigma):
    """Blur inside `mask` only (normalised), so island borders do not pull in the gutter."""
    m = mask.astype(np.float32)
    w = blur(m, sigma)
    am = a * (m[..., None] if a.ndim == 3 else m)
    num = blur(am, sigma)
    return num / np.maximum(w, 1e-4)[..., None] if a.ndim == 3 else num / np.maximum(w, 1e-4)


def fill_outside(a, mask, px=8):
    """Dilate `px` pixels, then fill the rest of the gutter with the island's mean value."""
    a = dilate(a, mask, px)
    if mask.any():
        grown = dilate(mask.astype(np.float32), mask, px) > .5
        mean = a[mask].mean(0)
        a = a.copy()
        a[~grown] = mean
    return a


def dilate(a, mask, px=8):
    """Bleed island colours outwards so mip levels and bilinear filtering never pull in the gutter."""
    a = a.copy()
    m = mask.copy()
    for _ in range(px):
        if m.all():
            break
        acc = np.zeros_like(a, dtype=np.float32)
        cnt = np.zeros(m.shape, np.float32)
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            mm = np.roll(m, (dy, dx), (0, 1))
            aa = np.roll(a, (dy, dx), (0, 1))
            acc += aa * (mm[..., None] if a.ndim == 3 else mm)
            cnt += mm
        grow = (~m) & (cnt > 0)
        if a.ndim == 3:
            a[grow] = acc[grow] / cnt[grow][:, None]
        else:
            a[grow] = acc[grow] / cnt[grow]
        m |= grow
    return a


# ------------------------------------------------------------------------------------------------ mips
def mip_chain(a, kind="srgb", alpha_cutoff=.5):
    """Every level down to 1x1.  kind: srgb (colour; averaged in linear light), linear (data), normal (averaged then
    renormalised), coverage (RGBA hair / lash cards: alpha rescaled per level so the share of pixels passing
    `alpha_cutoff` stays what it is at level 0 - cards do not thin out or vanish with distance)."""
    a = np.asarray(a, np.float32)
    levels = [a]
    cov0 = None
    if kind == "coverage":
        cov0 = float((a[..., 3] > alpha_cutoff).mean())
    cur = srgb_to_lin(a[..., :3]) if kind in ("srgb", "coverage") else a
    if kind == "coverage":
        cur = np.concatenate([cur, a[..., 3:4]], -1)
    while max(cur.shape[0], cur.shape[1]) > 1:
        h, w = cur.shape[:2]
        c = cur
        if h % 2:
            c = np.concatenate([c, c[-1:]], 0)
        if w % 2:
            c = np.concatenate([c, c[:, -1:]], 1)
        c = (c[0::2, 0::2] + c[1::2, 0::2] + c[0::2, 1::2] + c[1::2, 1::2]) * .25
        if h == 1:
            c = c[:1]
        if w == 1:
            c = c[:, :1]
        cur = c
        if kind == "normal":
            n = cur[..., :3] * 2 - 1
            n /= np.maximum(1e-6, np.linalg.norm(n, axis=-1, keepdims=True))
            cur = np.concatenate([n * .5 + .5, cur[..., 3:]], -1)
            levels.append(cur)
        elif kind == "srgb":
            levels.append(lin_to_srgb(cur))
        elif kind == "coverage":
            al = cur[..., 3]
            # scale alpha so the share of pixels past the cutoff matches level 0 (Castaño's coverage-preserving
            # mips): rank-based, with a tiny fixed dither so a level of a few distinct alpha values still hits it
            hh, ww = al.shape
            dith = ((np.arange(hh)[:, None] * 37 + np.arange(ww)[None, :] * 61) % 97 / 97.0 - .5) * 2e-3
            ad = np.clip(al + dith, 1e-4, None)
            t = float(np.quantile(ad, 1 - cov0)) if 0 < cov0 < 1 else alpha_cutoff
            k = alpha_cutoff / max(t, 1e-4)
            lv = np.concatenate([lin_to_srgb(cur[..., :3]), np.clip(ad * k, 0, 1)[..., None]], -1)
            levels.append(lv)
        else:
            levels.append(cur)
    return levels


def write_dds(path, levels):
    """Uncompressed RGBA8 DDS with the whole mip chain (DDSD_MIPMAPCOUNT, DDSCAPS_MIPMAP) - loads in Godot, Unity,
    Unreal and every DDS viewer; the GLB carries PNG/JPEG, these are the pre-filtered chains."""
    def rgba(a):
        a = np.asarray(a, np.float32)
        if a.ndim == 2:
            a = np.stack([a, a, a, np.ones_like(a)], -1)
        elif a.shape[2] == 3:
            a = np.concatenate([a, np.ones(a.shape[:2] + (1,), np.float32)], -1)
        u8 = (np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)
        return u8[..., [2, 1, 0, 3]].tobytes()                   # B8G8R8A8 in memory
    h, w = np.asarray(levels[0]).shape[:2]
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x8 | 0x20000             # caps height width pixelformat pitch mipmapcount
    hdr = struct.pack("<4sIIIIIII11I", b"DDS ", 124, flags, h, w, w * 4, 0, len(levels), *([0] * 11))
    pf = struct.pack("<II4sIIIII", 32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    caps = struct.pack("<IIIII", 0x1000 | 0x8 | 0x400000, 0, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(hdr + pf + caps + struct.pack("<I", 0))
        for lv in levels:
            f.write(rgba(lv))
    return path


def read_dds_levels(path):
    """(width, height, mip count) from a DDS header - for tests and budget reports."""
    with open(path, "rb") as f:
        b = f.read(128)
    _, size, flags, h, w, pitch, depth, mips = struct.unpack("<4sIIIIIII", b[:32])
    return w, h, mips


# ------------------------------------------------------------------------------------------------ folds (D5)
def fold_height(g, part, size, rect):
    """Height field (0 = flat) over a garment's map from its bind-pose mesh: waist gather and underarm creases on
    the shirt, a rolled sleeve hem, diagonal hip folds on the shorts, a soft ankle gather on the socks.  Returns
    (height, island mask).  Amplitudes are metres of virtual displacement, kept small: drape, not crumple."""
    W, H = size
    x0, y0, x1, y1 = rect
    uvp = np.c_[(part.UV[:, 0] - x0) / (x1 - x0) * W, (part.UV[:, 1] - y0) / (y1 - y0) * H]
    mask, P = raster(uvp, part.F, size, part.V.astype(np.float32))
    h = np.zeros((H, W), np.float32)
    if P is None or not mask.any():
        return h, mask
    P = masked_blur(P, mask, max(2.0, W / 256.0))       # smooth the position field: no facet edges
    X, Y, Z = P[..., 0], P[..., 1], P[..., 2]
    vy = part.V[:, 1]
    lo, hi = float(vy.min()), float(vy.max())
    ang = np.arctan2(X - float(part.V[:, 0].mean()), Z - float(part.V[:, 2].mean()))
    rng = np.random.default_rng({"jersey": 1, "shorts": 2, "socks": 3, "boots": 4}[g])
    wob = blur(rng.normal(size=(H, W)).astype(np.float32), max(W, H) / 60.0) * 18.0
    if g == "jersey":
        torso = np.abs(X) < .16
        waist = np.exp(-np.clip(Y - lo, 0, None) / .10) * torso
        h += .0042 * waist * np.sin(ang * 22 + wob)                         # vertical gather above the hem
        arm = ~torso
        ax = np.abs(X)
        dist = ax - ax[arm].min() if arm.any() else ax
        hem = np.clip((dist - (dist[arm].max() - .03 if arm.any() else 0)) / .03, 0, 1) * arm
        h += .004 * np.exp(-((dist - (dist[arm].max() - .012 if arm.any() else 0)) / .006) ** 2) * arm  # hem roll
        pit = np.exp(-(((ax - .17) / .05) ** 2 + ((Y - (hi - .17)) / .07) ** 2))
        h += .004 * pit * np.sin((X * 40 + Y * 70) * np.sign(X + 1e-9) + wob * .5)  # underarm creases
        del hem
    elif g == "shorts":
        hip = np.exp(-((Y - (hi - .07)) / .06) ** 2)
        h += .005 * hip * np.sin((np.abs(X) * 55 - Y * 40) + wob * .6)        # diagonal hip folds
        crotch = np.exp(-((np.abs(X) - .02) / .05) ** 2 - ((Y - lo - .03) / .05) ** 2)
        h += .003 * crotch * np.sin(Y * 120 + wob)
    elif g == "socks":
        ankle = np.exp(-((Y - (lo + .12)) / .04) ** 2)
        h += .002 * ankle * np.sin(ang * 14 + wob)
    h *= edge_feather(mask, max(6, W // 40)) ** 2
    return h, mask


# ------------------------------------------------------------------------------------------------ kit maps (D3)
def kit_maps(meshy_root, out_dir, parts=None, folds=True, dds=False, sizes=None, log=print):
    """Meshy's maps for each garment -> detail / normal / ORM PNGs + DDS mip chains + kit_maps.json.
    `parts`: {garment: tailor.Part} (bind pose, kit atlas UVs) for the island masks and the folds."""
    os.makedirs(out_dir, exist_ok=True)
    meta = {"version": "11.46", "issue": 546, "garments": {}}
    for g in GARMENTS:
        src = os.path.join(meshy_root, g)
        if not os.path.isfile(os.path.join(src, "base_color.png")):
            log("kit maps: no Meshy maps for %s, skipped" % g)
            continue
        base = Image.open(os.path.join(src, "base_color.png")).convert("RGB")
        S = base.size[0]
        rect = garment_rect(g)
        box = tuple(int(round(v * S)) for v in rect)
        size = map_size(g, sizes)
        crop = lambda im: im.crop(box).resize(size, Image.LANCZOS)
        col = np.asarray(crop(base), np.float32) / 255
        nrm = decode_normal(np.asarray(crop(Image.open(os.path.join(src, "normal.png")).convert("RGB").resize(base.size)),
                                       np.float32) / 255)
        rough = np.asarray(crop(Image.open(os.path.join(src, "roughness.png")).convert("L").resize(base.size)), np.float32) / 255
        met_p = os.path.join(src, "metallic.png")
        metal = (np.asarray(crop(Image.open(met_p).convert("L").resize(base.size)), np.float32) / 255
                 if os.path.isfile(met_p) else np.zeros(size[::-1], np.float32))
        part = (parts or {}).get(g)
        if part is not None:
            hgt, mask = fold_height(g, part, size, rect)
        else:
            hgt, mask = np.zeros(size[::-1], np.float32), np.ones(size[::-1], bool)
        lum = srgb_to_lin(col) @ np.array([.2126, .7152, .0722], np.float32)
        mean = float(lum[mask].mean()) if mask.any() else float(lum.mean())
        detail = np.clip(lum / max(mean, 1e-4) * .5, 0, 1)                      # 0.5 = the team colour as is
        ao = np.clip(blur(lum, 6) / max(mean, 1e-4), .55, 1.0) ** 1.5          # cavities and seams a little darker
        # keep only Meshy's fine relief (weave, stitching, seams): its normal map also carries the body's large
        # shapes (pecs, abs) as if they were cloth - the shirt's shape is the mesh's job, its drape our folds'
        hp_sigma = max(4.0, size[0] / 96.0)
        low = blur(nrm, hp_sigma)
        nrm = nrm - low + np.array([0, 0, 1.0])
        nrm /= np.maximum(1e-6, np.linalg.norm(nrm, axis=-1, keepdims=True))
        if part is not None:                                                    # Meshy's seams fade to flat
            ef = edge_feather(mask, max(3, size[0] // 256))[..., None]
            nrm = nrm * ef + np.array([0, 0, 1.0]) * (1 - ef)
            nrm /= np.maximum(1e-6, np.linalg.norm(nrm, axis=-1, keepdims=True))
        if folds and part is not None:
            px_per_m = size[0] / ((rect[2] - rect[0]) * 1.0) / 2.2              # ~2.2 m of cloth across the atlas
            fn = height_to_normal(hgt * px_per_m, 1.0)
            nrm = blend_normals(fn, nrm)
            ao *= 1 - np.clip(-blur(hgt, 3) * 25, 0, .12)                       # fold valleys, lightly
        metal = np.clip(metal, 0, .05)                                           # cloth is dielectric
        orm = np.stack([ao, .62 + .33 * np.clip(rough, 0, 1), metal], -1)          # woven cloth: matte, a little sheen
        nrm_e = encode_normal(nrm)
        if part is not None:
            detail = fill_outside(detail, mask); orm = fill_outside(orm, mask)
            nrm_e = dilate(nrm_e, mask)
            grown = dilate(mask.astype(np.float32), mask, 8) > .5
            nrm_e[~grown] = (.5, .5, 1.0)
        files = {"detail": save(os.path.join(out_dir, g + "_detail.png"), detail),
                 "normal": save(os.path.join(out_dir, g + "_normal.png"), nrm_e),
                 "orm": save(os.path.join(out_dir, g + "_orm.png"), orm)}
        if dds:
            write_dds(os.path.join(out_dir, g + "_detail.dds"), mip_chain(detail, "linear"))
            write_dds(os.path.join(out_dir, g + "_normal.dds"), mip_chain(nrm_e, "normal"))
            write_dds(os.path.join(out_dir, g + "_orm.dds"), mip_chain(orm, "linear"))
        prov = json.load(open(os.path.join(src, "provenance.json"))) if os.path.isfile(os.path.join(src, "provenance.json")) else {}
        meta["garments"][g] = {"rect": rect, "size": list(size), "KHR_texture_transform": texture_transform(rect),
                               "files": {k: os.path.basename(v) for k, v in files.items()},
                               "detail_encoding": "linear grey, 0.5 = 1.0: albedo = team colour x (2 x detail)",
                               "fold_amplitude_m": float(np.abs(hgt).max()), "meshy_task": prov.get("task_id"),
                               "licence": prov.get("licence", {}).get("spdx")}
        log("kit maps: %s %dx%d (folds %.1f mm)" % (g, size[0], size[1], meta["garments"][g]["fold_amplitude_m"] * 1000))
    with open(os.path.join(out_dir, "kit_maps.json"), "w") as f:
        json.dump(meta, f, indent=1)
    return meta


# ------------------------------------------------------------------------------------------------ decal atlas
CREST_SLOTS = 4
DECAL_SIZE = 2048


def _crest(n, i):
    """An original crest (no club's): shield outline, a band and a simple emblem; i picks the variant."""
    yy, xx = np.mgrid[0:n, 0:n] / (n - 1) * 2 - 1
    top = yy < -.2
    shield = np.where(top, np.abs(xx) < .78, (xx / .78) ** 2 + ((yy + .2) / 1.15) ** 2 < 1) & (yy > -.85)
    inner = np.where(top, np.abs(xx) < .66, (xx / .66) ** 2 + ((yy + .2) / 1.0) ** 2 < 1) & (yy > -.73)
    ring = shield & ~inner
    emb = np.zeros_like(shield)
    if i == 0:
        emb = (xx ** 2 + (yy - .05) ** 2) < .22 ** 2                                       # ball
    elif i == 1:
        a = np.arctan2(yy - .05, xx); r = np.hypot(xx, yy - .05)
        emb = r < .34 * (0.55 + 0.45 * np.cos(5 * a) ** 2)                                  # star
    elif i == 2:
        emb = inner & (np.abs((xx + yy) * 3) % 2 < 1)                                       # diagonal bands
    else:
        emb = inner & (np.abs(yy + .35) < .12)                                              # chest band
    band = inner & (yy > -.73) & (yy < -.55)
    a = shield.astype(np.float32)
    lum = np.where(ring | band, 1.0, np.where(emb, .85, .35)).astype(np.float32) * a
    return lum, a


def decal_layout():
    """slot rects (atlas UV, 0..1) and the print-area islands of the kit atlas (tailor.PRINT) that sample them."""
    from .kitdesign import GLYPHS, GRID
    cw = 1.0 / CREST_SLOTS
    slots = {"crest_%d" % i: (i * cw, 0.0, (i + 1) * cw, .25) for i in range(CREST_SLOTS)}
    slots["glyphs"] = (0.0, .25, 1.0, 1.0)
    islands = {k: {"uv": v, "slot": "crest" if k == "crest" else "glyphs",
                   "garment": "shorts" if k.startswith("shorts") else "jersey"} for k, v in PRINT.items()}
    return {"size": DECAL_SIZE, "slots": slots, "islands": islands, "glyph_order": GLYPHS, "glyph_grid": list(GRID),
            "channels": "R glyph fill, G glyph outline, B crest shade (multiply by team colour), A coverage",
            "uv_rule": "decal_uv = slot.min + (uv0 - island.uv.min) / island.uv.size * slot.size (crest) - the game "
                       "picks the glyph cell inside 'glyphs' per character"}


def decal_atlas(out_dir, dds=False):
    from .kitdesign import glyph_atlas
    os.makedirs(out_dir, exist_ok=True)
    S = DECAL_SIZE
    img = np.zeros((S, S, 4), np.float32)
    lay = decal_layout()
    cs = S // CREST_SLOTS
    for i in range(CREST_SLOTS):
        lum, a = _crest(cs - 32, i)
        y0, x0 = 16, i * cs + 16
        img[y0:y0 + cs - 32, x0:x0 + cs - 32, 2] = lum
        img[y0:y0 + cs - 32, x0:x0 + cs - 32, 3] = np.maximum(img[y0:y0 + cs - 32, x0:x0 + cs - 32, 3], a)
    g = glyph_atlas().convert("RGB")
    gx0, gy0, gx1, gy1 = lay["slots"]["glyphs"]
    gw, gh = int((gx1 - gx0) * S), int((gy1 - gy0) * S)
    ga = np.asarray(g.resize((gw, gh), Image.LANCZOS), np.float32) / 255
    y0 = int(gy0 * S)
    img[y0:y0 + gh, :gw, 0] = ga[..., 0]
    img[y0:y0 + gh, :gw, 1] = ga[..., 1]
    img[y0:y0 + gh, :gw, 3] = np.maximum(img[y0:y0 + gh, :gw, 3], np.maximum(ga[..., 0], ga[..., 1]))
    save(os.path.join(out_dir, "decal_atlas.png"), img)
    if dds:
        write_dds(os.path.join(out_dir, "decal_atlas.dds"), mip_chain(img, "linear"))
    with open(os.path.join(out_dir, "decal_layout.json"), "w") as f:
        json.dump(lay, f, indent=1)
    return lay


# ------------------------------------------------------------------------------------------------ skin (D4)
def head_mask(body, size, head_joints, dilate_px=6):
    """UV mask of the head / face: triangles whose vertices are mostly weighted to the head (and the neck above
    the collar) - the area that stays MakeHuman, untouched."""
    W, H = size
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    vsel = np.isin(dom, list(head_joints))
    fsel = vsel[body.F].sum(1) >= 2
    uvp = np.c_[body.UV[:, 0] * W, body.UV[:, 1] * H]
    m, _ = raster(uvp, body.F[fsel], size)
    if dilate_px:
        m = np.asarray(Image.fromarray(m.astype(np.uint8) * 255).filter(ImageFilter.MaxFilter(2 * dilate_px + 1))) > 0
    return m


def pore_height(size, seed, density=1 / 140.0, r=(1.4, 2.4)):
    """Soft pores: Gaussian pits 3-5 px across at 2K (never single-pixel spikes - those sparkle at distance),
    plus fine creases and a gentle undulation."""
    W, H = size
    rng = np.random.default_rng(seed)
    k = int(W * H * density)
    imp = np.zeros((H, W), np.float32)
    ys, xs = rng.integers(0, H, k), rng.integers(0, W, k)
    np.add.at(imp, (ys, xs), -rng.uniform(.5, 1.0, k).astype(np.float32))
    pores = blur(imp, r[0]) * .6 + blur(imp, r[1]) * .4
    pores /= max(1e-6, float(np.abs(pores).max()))
    crease = np.abs(blur(rng.normal(size=(H, W)).astype(np.float32), 3.0))
    crease = -(blur(crease, 1.2) / max(1e-6, float(crease.max()))) * .25     # abs() folds are sharp: soften
    soft = blur(rng.normal(size=(H, W)).astype(np.float32), 24.0)
    soft /= max(1e-6, float(np.abs(soft).max()))
    return pores + crease + soft * .15


HEAD_RELIEF = .6      # v11.52: the face's own relief (photo faces: synthpeople); 0 = the old flat MakeHuman head


def skin_maps(ident_rgb, source_rgb, body, head_joints, out_dir, name, seed=0, size=SKIN_SIZE, uv_mask=None, dds=False,
              head_relief=HEAD_RELIEF, scan=False, body_relief=1.0):
    """One identity's skin: 2K albedo (JPEG q95), its own 2K normal and ORM (PNG), DDS mip chains.  The head keeps
    its albedo; from v11.52 it gets its own relief too (head_relief; 0 = the old flat normal).  ident_rgb: the
    identity's own skin (any size); source_rgb: the 2K MakeHuman source in the same UV layout.  scan (v12, opt-in):
    True or a photoscan.skin_scan bundle - swaps the impulse pores for photogrammetry-grade micro-plates,
    cavity-aware AO/roughness and a hemoglobin mottle in the albedo; False keeps the long-standing look."""
    os.makedirs(out_dir, exist_ok=True)
    W = H = size
    idl = srgb_to_lin(np.asarray(Image.fromarray((np.clip(ident_rgb, 0, 1) * 255).astype(np.uint8)).resize((W, H), Image.LANCZOS),
                                 np.float32) / 255)
    src = srgb_to_lin(np.asarray(Image.fromarray((np.clip(source_rgb, 0, 1) * 255).astype(np.uint8)).resize((W, H), Image.LANCZOS),
                                 np.float32) / 255)
    half = np.asarray(Image.fromarray((lin_to_srgb(src) * 255).astype(np.uint8)).resize((W // 2, H // 2), Image.LANCZOS)
                      .resize((W, H), Image.LANCZOS), np.float32) / 255
    ratio = (src.mean(-1) + 1e-3) / (srgb_to_lin(half).mean(-1) + 1e-3)            # the detail the 1K skin lost
    ratio = np.clip(ratio, .85, 1.18)
    head = head_mask(body, (W, H), head_joints)
    feather = blur(head.astype(np.float32), 6)
    covered = uv_mask if uv_mask is not None else np.ones((H, W), bool)
    body_w = (1 - np.clip(feather, 0, 1)) * edge_feather(covered, 6)   # relief only on the mesh, off its seams
    alb = idl * (1 + (ratio[..., None] - 1) * body_w[..., None])
    bundle = None
    if scan:
        from . import photoscan as PS
        bundle = scan if isinstance(scan, dict) else PS.skin_scan((W, H), seed)
        alb = alb * (1 + (bundle["tint"] - 1) * body_w[..., None]) \
                  * (1 - .30 * (bundle["cavity"] * body_w)[..., None])
        hgt = bundle["height"] * body_w
    else:
        hgt = pore_height((W, H), seed) * body_w * body_relief
    own = srgb_to_lin(np.asarray(Image.fromarray((lin_to_srgb(alb) * 255).astype(np.uint8)), np.float32) / 255).mean(-1)
    hp = blur(own, 1.0) - blur(own, 4)              # its own knuckle / knee creases, band-limited (no 1-px grain)
    # (body_relief < 1: the owner, 19 Dec, found the legs "pock marked and grainy": every blotch of the albedo and
    # every pore read as a dent at match distance)
    hgt += np.clip(hp * 6 * body_relief, -.6, .6) * body_w
    # the face (v11.52): its own creases and pores from the photographed albedo, gentler than the body's and fine
    # (a flat normal and one roughness made a photographed face light like plastic - blotchy at a distance)
    head_w = np.clip(feather, 0, 1) * edge_feather(covered, 6) * head_relief
    hgt += (np.clip((blur(own, .8) - blur(own, 3)) * 4, -.4, .4) + pore_height((W, H), seed + 1) * .5) * head_w
    nrm = height_to_normal(hgt, 1.6)
    if head_relief <= 0:
        nrm[head] = (0, 0, 1)
    if bundle is not None:
        rough = np.clip(bundle["rough"] + (-hgt) * .04, .35, .75)
        ao = np.clip(1 - .22 * bundle["cavity"] * body_w, .8, 1)
    else:
        rough = np.clip(.52 + (-hgt) * .08, .4, .7)
        ao = np.clip(1 + hgt * .08, .85, 1)
    if head_relief <= 0:
        rough[head] = .5
    orm = np.stack([ao, rough, np.zeros_like(rough)], -1)
    nrm_e = dilate(encode_normal(nrm), covered, 4)
    a_srgb = lin_to_srgb(alb)
    files = {"albedo": save(os.path.join(out_dir, name + "_albedo.jpg"), a_srgb, jpeg_quality=95),
             "normal": save(os.path.join(out_dir, name + "_normal.png"), nrm_e),
             "orm": save(os.path.join(out_dir, name + "_orm.png"), orm)}
    if dds:
        write_dds(os.path.join(out_dir, name + "_albedo.dds"), mip_chain(a_srgb, "srgb"))
        write_dds(os.path.join(out_dir, name + "_normal.dds"), mip_chain(nrm_e, "normal"))
        write_dds(os.path.join(out_dir, name + "_orm.dds"), mip_chain(orm, "linear"))
    return {"files": {k: os.path.basename(v) for k, v in files.items()}, "size": [W, H],
            "head_share": float(head.mean()), "detail_gain_p95": float(np.percentile(np.abs(ratio - 1), 95))}


def glb_images(path):
    """{image name: encoded bytes} of every image embedded in a GLB."""
    from .glbpack import read_glb
    j, buf = read_glb(path)
    out = {}
    for k, im in enumerate(j.get("images", [])):
        if "bufferView" not in im:
            continue
        bv = j["bufferViews"][im["bufferView"]]
        o = bv.get("byteOffset", 0)
        out[im.get("name", "image%d" % k)] = bytes(buf[o:o + bv["byteLength"]])
    return out


def head_joints(glb):
    """Skin joint indices of the head (by name: Head, head, ...): the face island stays MakeHuman."""
    from .glbpack import read_glb
    j, _ = read_glb(glb)
    names = [j["nodes"][k].get("name", "") for k in j["skins"][0]["joints"]]
    # (the HD skeleton's jaw and eyes are the head's too: since 19 Dec a face keeps its own shape on them, and the
    # jaw's cheeks and sideburns, left out, opened holes in the generated hair over the ears)
    return tuple(i for i, n in enumerate(names) if n.lower().split(":")[-1] in ("head", "head_01", "jaw", "leye", "reye"))


def head_neck_joints(glb):
    """Skin joint indices of the head and neck (sforge.hairshell.head_skin_faces: old painted hair runs down the
    nape, onto the neck's faces)."""
    from .glbpack import read_glb
    j, _ = read_glb(glb)
    names = [j["nodes"][k].get("name", "") for k in j["skins"][0]["joints"]]
    return tuple(i for i, n in enumerate(names) if n.lower().split(":")[-1] in ("head", "head_01", "jaw", "leye", "reye",
                                                                                "neck", "neck_01"))


def identity_skins(glb, source_png, out_dir, identities=None, size=SKIN_SIZE, dds=False, log=print, body_relief=1.0):
    """skin_maps() for every identity of a player GLB (v0..v8): reads each identity's body part and its own skin
    image; the 2K MakeHuman source supplies fine detail.  Writes skin_maps.json."""
    from .tailor import read_parts
    imgs = glb_images(glb)
    heads = head_joints(glb)
    if not heads:
        raise SystemExit("no head joint in %s: the face could not be kept untouched" % glb)
    src = load(source_png, "RGB")
    meta = {"version": "11.46", "issue": 546, "source": os.path.basename(source_png), "identities": {}}
    for i, ident in enumerate(identities or ["v%d" % k for k in range(9)]):
        body = read_parts(glb, ident + "_").get("body")
        if body is None:
            continue
        key = body.image if body.image in imgs else "skin_" + ident
        own = np.asarray(Image.open(io.BytesIO(imgs[key])).convert("RGB"), np.float32) / 255
        uvm, _ = raster(np.c_[body.UV[:, 0] * size, body.UV[:, 1] * size], body.F, (size, size))
        r = skin_maps(own, src, body, heads, out_dir, "skin_" + ident, seed=100 + i, size=size,
                      uv_mask=uvm, dds=dds, body_relief=body_relief)
        r["source_image"] = key
        meta["identities"][ident] = r
        log("skin %s: %s head %.1f%% detail p95 %.3f" % (ident, r["files"]["albedo"], r["head_share"] * 100,
                                                        r["detail_gain_p95"]))
    with open(os.path.join(out_dir, "skin_maps.json"), "w") as f:
        json.dump(meta, f, indent=1)
    return meta


def speckle_score(img, mask=None):
    """Share of a map's detail energy at the single-pixel scale (0..1): the part that aliases and sparkles once the
    texture is minified - #547's speckled skin.  img: normal map (uses the tilt) or any grey/colour map."""
    a = np.asarray(img, np.float32)
    if a.max() > 1.5:
        a = a / 255.0
    if a.ndim == 3 and a.shape[2] >= 3:
        n = a[..., :3] * 2 - 1
        a = np.sqrt(np.clip(n[..., 0] ** 2 + n[..., 1] ** 2, 0, None)) if np.median(n[..., 2]) > .5 else a[..., :3].mean(-1)
    fine = a - blur(a, .8)
    all_ = a - blur(a, 8)
    m = np.ones(a.shape, bool) if mask is None else mask
    return float((fine[m] ** 2).sum() / max(1e-12, (all_[m] ** 2).sum()))
