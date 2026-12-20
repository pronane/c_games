"""Painted hair off the skin under generated hair (#758; owner, 14 Dec: "fix the reason it happened so it doesn't
happen again").

The source faces have hair painted on their skin atlases - v4 a blond scalp, v14 a moustache, v1 an orange scalp.
Generated hair (sforge.hairshell shells, sforge.facialhair layers) is see-through where it thins - fades, hairlines,
stubble - so whatever is painted under it shows: v4's high fade read as an olive band (dark hair blended over blond
paint).  Every hair or beard build cleans its own footprint: painted hair is found by colour against the face's own
skin (Lab: lighter, darker or a different hue than the skin's spread allows) and replaced by that skin, keeping a
little of the original's fine detail and a faint shaved shadow, feathered at the edges.

The game reads each face's tone from extras.skin_luminance (tools/store_skin_tones.py), not the atlas pixels, so this
cannot move players between faces any more.
"""
from __future__ import annotations

import numpy as np

from .skintone import lab_to_rgb, rgb_to_lab, uv_mask

SHAVED = .93          # a shaved scalp / jaw is a touch darker than the face
DETAIL = .35          # share of the original's fine detail kept on the cleaned skin
FEATHER_PX = 3.0
OUTER_DL = 18.0       # 'outer' mode (the rest of the head and neck): only paint this much darker than the face...
OUTER_DC = 14.0       # ...or this far off its colour - natural shading at the nape and jaw stays (v4/v5: 5-10 L)


def footprint(shape, body, faces, grow_px=4):
    """Atlas pixels (H, W bool) under a set of body faces (rows of body.F), grown a few pixels past UV seams."""
    from scipy.ndimage import binary_dilation
    m = uv_mask(shape, body.UV, faces)
    return binary_dilation(m, iterations=grow_px) if grow_px else m


def skin_reference(lab, body):
    """(mean, std) Lab of the body's own skin: pixels under the body's faces below the neck (torso, arms, legs -
    nothing is painted there), middle of the lightness range.  The whole body counted the head too: v1's scalp is
    painted ginger all round his face, enough of the atlas to pass for skin, and nothing was cleaned (14 Dec)."""
    fc_y = body.V[body.F].mean(1)[:, 1]
    below = body.F[fc_y < body.V[:, 1].max() - .30]
    cover = uv_mask(lab.shape, body.UV, below if len(below) > 50 else body.F)
    L = lab[..., 0]
    lo, hi = np.percentile(L[cover], 25), np.percentile(L[cover], 90)
    s = lab[cover & (L > lo) & (L < hi)]
    return s.mean(0), s.std(0)


def painted_mask(rgb, body, foot, k=2.6, min_dl=11.0, min_dc=9.0, max_dhue=9.0, ref=None, outer=False):
    """Pixels inside `foot` whose colour is not the face's skin: lightness off by more than max(min_dl, k*std),
    chroma (a*, b*) off by more than max(min_dc, k*std), or - for blond paint, close to fair skin in lightness and
    distance - a hue more than max_dhue degrees from the skin's (v4: skin 62 deg, painted blond scalp 76 deg).
    outer=True (the rest of the head and neck, away from the hair): only strong paint - OUTER_DL darker or OUTER_DC
    off in colour; never lighter (v1 ginger: 26-35 darker, 19 off; the natural nape and jaw shading: 5-10)."""
    lab = rgb_to_lab(rgb)
    mu, sd = skin_reference(lab, body)
    if ref is not None:
        mu = np.asarray(ref, float)                 # the face's own skin (face_target), the body's spread
    dl = np.abs(lab[..., 0] - mu[0])
    dc = np.hypot(lab[..., 1] - mu[1], lab[..., 2] - mu[2])
    hue = np.degrees(np.arctan2(lab[..., 2], lab[..., 1]))
    dhue = np.abs((hue - np.degrees(np.arctan2(mu[2], mu[1])) + 180) % 360 - 180)
    if outer:
        return foot & (((lab[..., 0] - mu[0]) < -OUTER_DL) | (dc > OUTER_DC))
    chroma = np.hypot(lab[..., 1], lab[..., 2])
    off = (dl > max(min_dl, k * sd[0])) | (dc > max(min_dc, k * float(np.hypot(sd[1], sd[2])))) \
        | ((dhue > max_dhue) & (chroma > 15))
    return foot & off


def painted_share(rgb, body, faces, forehead_faces=None, outer=False):
    """Share of the footprint of `faces` that is painted hair, judged against the face's own skin (the shipped-squad
    check: under and round generated hair it must be ~0)."""
    foot = footprint(rgb.shape, body, faces, grow_px=0)
    if not foot.any():
        return 0.0
    ref = face_target(rgb, body, forehead_faces) if forehead_faces is not None else None
    return float(painted_mask(rgb, body, foot, ref=ref, outer=outer).sum() / foot.sum())


def face_target(rgb, body, forehead_faces):
    """Lab the cleaned scalp takes: the forehead's own skin (median, below the hairline, never cleaned), so the
    scalp matches the face rather than the paler torso; the body's reference when no forehead is given."""
    lab = rgb_to_lab(rgb)
    mu, sd = skin_reference(lab, body)
    if forehead_faces is None or len(forehead_faces) == 0:
        return mu
    px = lab[uv_mask(lab.shape, body.UV, forehead_faces)]
    if len(px) < 50:
        return mu
    med = np.median(px, 0)
    return med if abs(med[0] - mu[0]) < 25 else mu


def clean(rgb, body, faces, log=None, passes=3, target=.01, fill=None, outer=False):
    """(rgb cleaned, mask) - painted hair under `faces` replaced by the face's skin, repeated (up to `passes`) until
    under `target` of the footprint is left: large dark paint leaves residue at the feathered borders after one
    pass.  rgb: (H, W, 3) floats 0-1."""
    out, mask = _clean_once(rgb, body, faces, log, fill, outer)
    total = mask.copy()
    foot = footprint(rgb.shape, body, faces, grow_px=0)
    for _ in range(passes - 1):
        if not foot.any() or painted_mask(out, body, foot, ref=fill, outer=outer).sum() / foot.sum() < target:
            break
        out, m2 = _clean_once(out, body, faces, None, fill, outer)
        total |= m2
    return out, total


def _clean_once(rgb, body, faces, log=None, fill=None, outer=False):
    from scipy.ndimage import gaussian_filter, binary_dilation
    foot = footprint(rgb.shape, body, faces)
    mask = painted_mask(rgb, body, foot, ref=fill, outer=outer)
    if not mask.any():
        return rgb, mask
    mask = binary_dilation(mask, iterations=2) & foot
    lab = rgb_to_lab(rgb)
    mu = np.asarray(fill, float) if fill is not None else skin_reference(lab, body)[0]
    # fine detail: the original's departure from its own local mean (pores, texture), toned down
    local = np.stack([gaussian_filter(lab[..., c], 6) for c in range(3)], -1)
    detail = (lab - local) * DETAIL
    target = mu[None, None, :] + detail
    target[..., 0] *= SHAVED
    w = gaussian_filter(mask.astype(np.float32), FEATHER_PX)[..., None]
    w = np.clip(w * 1.6, 0, 1) * foot[..., None]
    out = lab * (1 - w) + target * w
    res = np.clip(lab_to_rgb(out), 0, 1).astype(np.float32)
    if log:
        log("cleaned %.1f%% of the atlas (painted hair under the hair/beard footprint)" % (100 * mask.mean()))
    return res, mask


def clean_identity(glb, pre, faces, log=print, forehead_faces=None, outer_faces=None):
    """Clean painted hair under `faces` (rows of the identity's body.F) on identity `pre`'s skin atlas in `glb`,
    then strong paint anywhere under `outer_faces` (hairshell.head_skin_faces: the rest of the head and neck).
    The guard that stops a repeat (#758): the skin material must carry its stored tone before its atlas changes -
    if it has none, the tone is stored from the atlas as it is now, first.  Returns the share cleaned."""
    import io
    from PIL import Image
    from .lookmaps import glb_images
    from .lookbuild import patch_glb
    from .tailor import read_parts, replace_parts
    from .skintone import game_luminance
    tag = pre.rstrip("_")
    name = "skin_" + tag
    imgs = glb_images(glb)
    if name not in imgs:
        return 0.0

    def ensure_tone(j):
        for m in j["materials"]:
            if m.get("name") == name:
                ex = m.setdefault("extras", {})
                if "skin_luminance" not in ex:
                    v = game_luminance(imgs[name])
                    ex.update({"skin_luminance": round(v, 6), "skin_shading_luminance": round(v, 6),
                               "skin_tone_source": "scalpclean: stored before the atlas changed"})
    patch_glb(glb, ensure_tone)
    from .glbpack import read_glb
    clean_face = any(m.get("name") == name and m.get("extras", {}).get("clean_synthetic")
                     for m in read_glb(glb)[0].get("materials", []))
    if clean_face:
        # a clean-shaven synthetic face (synthpeople clean=True) has no painted hair, only the portrait's buzzed
        # hairline: strong paint is all there is to find. The fine detector read its head skin, a few shades off the
        # forehead, as paint and patched it in triangle-edged blocks (19 Dec)
        outer_faces = faces if outer_faces is None else np.concatenate([faces, outer_faces])
        faces = faces[:0]
    body = read_parts(glb, pre)["body"]
    im = Image.open(io.BytesIO(imgs[name]))
    fmt = (im.format or "PNG").upper()
    rgb = np.asarray(im.convert("RGB"), np.float32) / 255
    fill = face_target(rgb, body, forehead_faces)
    if len(faces):
        out, mask = clean(rgb, body, faces, fill=fill)
    else:
        out, mask = rgb, np.zeros(rgb.shape[:2], bool)
    if outer_faces is not None and len(outer_faces):
        out, m2 = clean(out, body, outer_faces, fill=fill, outer=True)
        mask = mask | m2
    if not mask.any():
        return 0.0
    b = io.BytesIO()
    pil = Image.fromarray((np.clip(out, 0, 1) * 255 + .5).astype(np.uint8))
    if fmt == "JPEG":
        pil.save(b, "JPEG", quality=95)
    else:
        pil.save(b, "PNG")
    raw = b.getvalue()
    replace_parts(glb, glb, {}, image_filter=lambda i, imj, r: raw if imj.get("name") == name else None)

    def mark(j):
        for m in j["materials"]:
            if m.get("name") == name:
                m.setdefault("extras", {})["painted_hair_cleaned"] = {"sprite_forge": "scalpclean", "issue": 758}
    patch_glb(glb, mark)
    log("%s: painted hair cleaned off %.1f%% of the atlas" % (name, 100 * float(mask.mean())))
    return float(mask.mean())

