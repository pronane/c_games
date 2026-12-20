"""Facial hair as recipes (#758; owner, 14 Dec: v14's moustache "is like someone put a marker on the face and started
scribbling"; the beards of v1, v2 and v5 were blocky painted shells with cards on top).

Like sforge.haircuts / sforge.hairshell for the scalp: a beard or moustache is written the way it is groomed, and
generated as a thin strand layer over the face skin.  Grooming conventions (public guides, descriptions only):

  stubble      light 0.5-2 mm, heavy 3-5 mm; a short beard 6-20 mm
  cheek line   from the sideburn to about the moustache's outer corner, sloping down
  neckline     about two finger-widths above the Adam's apple; a boxed beard keeps to the jaw
  circle beard a moustache joined to a rounded chin beard, 10-20 mm
  chevron      a thick moustache covering the upper lip, often worn with stubble

The faces share one base mesh (MakeHuman topology, 14517 vertices), so landmarks are vertex numbers: the base of the
nose, the upper lip's border, the mouth line, the lower lip, the chin, under the chin.  Zones are placed from them in
the eye frame (sforge.hairshell.eye_frame), scaled by the face.
"""
from __future__ import annotations

import copy

import numpy as np
from PIL import Image

from . import hairshell as HS
from .tailor import Part, boundary_loops, weld

LANDMARKS = {"nose_tip": 518, "subnasale": 478, "lip_top": 594, "mouth": 753, "lower_lip": 742, "chin": 6011,
             "under_chin": 1506}
SIZE = 1024
AZ_MAX = 110.0                   # degrees either side of the front the UV covers (to in front of the ears)

# zones: "moustache", "chin" (goatee / chin), "cheeks" (cheeks and jaw down to the neckline)
# length in metres per zone (0 = none); stubble = a fine dot pattern under/around; line: crisp / natural
BEARDS = {
    "light_stubble": dict(moustache=.0012, chin=.0012, cheeks=.0012, stubble=True, line="natural", moustache_style="natural"),
    "heavy_stubble": dict(moustache=.004, chin=.004, cheeks=.004, stubble=True, line="natural", moustache_style="natural"),
    "short_boxed_beard": dict(moustache=.008, chin=.01, cheeks=.008, stubble=False, line="crisp", moustache_style="natural",
                              neck="jaw"),
    "full_beard_short": dict(moustache=.012, chin=.018, cheeks=.014, stubble=False, line="natural", moustache_style="natural"),
    "circle_beard": dict(moustache=.008, chin=.012, cheeks=0.0, stubble=False, line="crisp", moustache_style="natural",
                         connect=True),
    "goatee": dict(moustache=0.0, chin=.01, cheeks=0.0, stubble=False, line="crisp", moustache_style="none"),
    "chevron_stubble": dict(moustache=.008, chin=.0015, cheeks=.0015, stubble=True, line="crisp", moustache_style="chevron"),
}
# the squad's facial hair (identity -> recipe): v1 had a full beard, v2 and v14 a moustache, v5 a moustache + goatee
# owner, 14-15 Dec: the beards and moustaches built on the old faces looked bad ("like someone put a marker on the
# face"); the replacement squad is clean-shaven (synthpeople clean=True). The recipes stay for when facial hair
# passes a GPU close-up; until then no face wears one.
IDENTITY_BEARDS = {}


def beard(name_or_dict):
    if isinstance(name_or_dict, dict):
        b = copy.deepcopy(name_or_dict)
    else:
        b = copy.deepcopy(BEARDS[name_or_dict])
        b["name"] = name_or_dict
    b.setdefault("name", "custom")
    b.setdefault("neck", "throat")
    b.setdefault("connect", False)
    return b


def landmarks(body, eyes_V):
    """{name: (x, y, z)} in the face frame - x right, y up from eye level, z forward from the eye plane - plus the
    mouth's half width and the eye spacing (a face's scale)."""
    ey, O = HS.eye_frame(eyes_V)
    ref = np.array([0.0, ey, O[2] + .095])
    out = {k: body.V[i] - ref for k, i in LANDMARKS.items()}
    ipd = float(np.ptp(eyes_V[:, 0])) * .5          # outer span of both eyeballs / 2 ~ eye spacing
    out["half_mouth"] = .41 * ipd * 2 * .5 + .004   # MakeHuman mouths ~0.8 eye spacings wide
    out["ref"] = ref
    return out


def _zones(b, L, R):
    """Per point (R: positions in the face frame, (n, 3)): {zone: soft membership 0..1} and the signed distance
    (m, + inside) to the nearest outline, for the recipe's zones."""
    x, y, z = np.abs(R[:, 0]), R[:, 1], R[:, 2]
    hm = L["half_mouth"]
    y_sub, y_lip = L["subnasale"][1], L["lip_top"][1] + .0025          # upper lip skin: under the nose to the border
    y_low, y_chin, y_under = L["lower_lip"][1] - .004, L["chin"][1], L["under_chin"][1]
    out = {}
    # moustache: the upper-lip skin, as wide as the mouth (a chevron overhangs the lip a little and reaches the corners)
    over = .003 if b["moustache_style"] == "chevron" else .0
    wide = hm + (.004 if b["moustache_style"] == "chevron" else 0)
    top = y_sub - .0015
    d_m = np.minimum.reduce([top - y, y - (y_lip - over), wide - x])
    # the corners droop a little (a natural moustache follows the lip line down at the sides)
    out["moustache"] = d_m + np.clip((x - .6 * hm) * .35, 0, None) * (y < y_lip)
    # chin: a rounded patch from under the lower lip round the chin (an ellipse in the front view - a goatee and a
    # circle beard are round, never a box); a circle beard joins it to the moustache down the mouth corners
    yc, ry = .5 * (y_low + y_under - .004), .5 * (y_low - (y_under - .004))
    rx = hm + .003
    q = np.sqrt((x / rx) ** 2 + ((y - yc) / ry) ** 2)
    d_c = (1 - q) * min(rx, ry)
    if b.get("connect"):
        bar_x = np.abs(x - (hm + .001))                         # a 7 mm bar down each mouth corner
        side = np.minimum.reduce([top - y, y - yc, .0035 - bar_x])
        d_c = np.maximum(d_c, side)
    out["chin"] = d_c
    # cheeks and jaw: below the cheek line (sideburn at |x| .072, y -.032 -> the moustache corner at |x| hm),
    # above the neckline (two fingers above the Adam's apple; a boxed beard keeps to the jaw), in front of the ear
    t = np.clip((x - hm) / max(.072 - hm, 1e-3), 0, 1)
    cheek_line = (L["mouth"][1] + .006) * (1 - t) + (-.032) * t
    neck = (y_under - .022) if b["neck"] == "throat" else (y_under - .004)
    neck_line = neck + np.clip((x - .03) / .04, 0, 1) * .03          # rises behind the jaw towards the ear lobe
    d_k = np.minimum.reduce([cheek_line - y, y - neck_line, .078 - x])
    # never the lips: carve the red of both lips out of every zone
    lips = np.minimum.reduce([y_lip - y, y - (y_low + .001), hm - .002 - x])
    out["cheeks"] = d_k
    return out, lips


def face_part(body, head_joints, eyes_V, b, material="beard"):
    """head_joints: the head and jaw joints (lookmaps.head_joints + the jaw: see face_joints)."""
    return _face_part(body, head_joints, eyes_V, b, material)


def face_joints(glb):
    """Joint indices of the head and the jaw in a squad GLB."""
    from .glbpack import read_glb
    from . import lookmaps as LM
    j, _ = read_glb(glb)
    names = [j["nodes"][k].get("name", "") for k in j["skins"][0]["joints"]]
    return set(LM.head_joints(glb)) | {i for i, n in enumerate(names) if n.lower() == "jaw"}


def face_rows(body, head_joints, eyes_V, b):
    """Rows of body.F that recipe `b`'s layer is built from: its footprint on the skin."""
    b = beard(b)
    L = landmarks(body, eyes_V)
    ref = L["ref"]
    R = body.V - ref
    # the head and the jaw (the chin, the lower lip and the jaw line move with the jaw bone)
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    head = np.isin(dom[body.F], list(head_joints)).sum(1) >= 2
    fc = R[body.F].mean(1)
    # outer surface only: the face's normal points away from the head's vertical axis (the mouth's inside, the
    # nostrils and the teeth face inwards), in front of the ears, below the eyes
    axis = np.c_[np.zeros(len(fc)), fc[:, 1], np.full(len(fc), -.095)]
    out_dir = fc - axis
    out_dir /= np.maximum(np.linalg.norm(out_dir, axis=1, keepdims=True), 1e-9)
    fn = np.cross(body.V[body.F[:, 1]] - body.V[body.F[:, 0]], body.V[body.F[:, 2]] - body.V[body.F[:, 0]])
    fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-12)
    outer = (fn * out_dir).sum(1) > .15
    az = np.degrees(np.arctan2(fc[:, 0], fc[:, 2] + .095))
    zones, lips = _zones(b, L, fc)
    any_zone = np.zeros(len(fc), bool)
    for k in ("moustache", "chin", "cheeks"):
        if b[k] > 0:
            any_zone |= zones[k] > -.006
    keep = head & outer & any_zone & (np.abs(az) < AZ_MAX) & (fc[:, 1] < -.02) & (lips < 0)
    fi = HS._largest_piece(body, np.nonzero(keep)[0]) if keep.any() else np.zeros(0, int)
    return fi


def _face_part(body, head_joints, eyes_V, b, material):
    """-> (Part, per-vertex density 0..1, per-vertex length m) for recipe `b`: the outer face skin the recipe can
    reach, lifted by its length, skinned like the skin under it."""
    b = beard(b)
    L = landmarks(body, eyes_V)
    ref = L["ref"]
    fi = face_rows(body, head_joints, eyes_V, b)
    F0 = body.F[fi]
    used, inv = np.unique(F0, return_inverse=True)
    F = inv.reshape(-1, 3).astype(np.int64)
    rep = weld(body.V[used])
    N = body.N[used].astype(np.float64)
    Ns = np.zeros_like(N)
    np.add.at(Ns, rep, N)
    N = Ns[rep] / np.maximum(np.linalg.norm(Ns[rep], axis=1, keepdims=True), 1e-9)
    S = body.V[used]
    Rv = S - ref
    dens, length = density_length(b, L, Rv)
    lift = .00025 + np.clip(length * .45, 0, .008) * _ramp(Rv, b, L)
    V = S + N * lift[:, None]
    UV = face_uv(Rv)
    part = Part("facialhair", V, N, UV, body.J[used], body.W[used], F, material=material,
                extras={"beard": b["name"], "facial_hair": True, "issue": 758, "ref": [float(v) for v in ref]})
    return part, dens, length


def _ramp(Rv, b, L):
    """1 well inside the zones, falling to 0 at their outlines over 4 mm: the lift follows the density, no step."""
    zones, _ = _zones(b, L, Rv)
    d = np.full(len(Rv), -1.0)
    for k in ("moustache", "chin", "cheeks"):
        if b[k] > 0:
            d = np.maximum(d, zones[k])
    return HS._smoothstep(-.001, .004, d)


def density_length(b, L, Rv):
    """Per point: hair density 0..1 (soft at the outlines: crisp lines over 1.5 mm, natural over 5 mm) and the hair's
    length (m) - the zone's length; stubble everywhere it reaches."""
    zones, lips = _zones(b, L, Rv)
    soft = .0015 if b["line"] == "crisp" else .005
    dens = np.zeros(len(Rv))
    length = np.zeros(len(Rv))
    for k in ("moustache", "chin", "cheeks"):
        if b[k] <= 0:
            continue
        dk = HS._smoothstep(-soft * .5, soft * .5, zones[k])
        better = dk * b[k] > dens * np.maximum(length, 1e-6)
        length = np.where(better, b[k], length)
        dens = np.maximum(dens, dk)
    dens *= HS._smoothstep(-.0005, .0015, -lips)
    return dens, length


def face_uv(Rv):
    """Cylindrical UV round the head's vertical axis: u = azimuth (±AZ_MAX), v = height (eyes .. under the jaw)."""
    az = np.degrees(np.arctan2(Rv[:, 0], Rv[:, 2] + .095))
    u = .5 + az / (2 * AZ_MAX)
    v = np.clip((-.02 - Rv[:, 1]) / .14, 0, 1)
    return np.stack([u, v], 1)


def beard_texture(b, part, dens, length, seed=0, size=SIZE, maps=False):
    """RGBA strands for recipe `b` in the face UV: short hairs growing down (outwards from the philtrum on the
    moustache, down and towards the chin on the cheeks); stubble as fine dark dots; alpha = density with a ragged
    edge (crisp lines barely).  maps=True adds normal and ORM maps."""
    from scipy.ndimage import gaussian_filter
    b = beard(b)
    rng = np.random.default_rng(seed)
    d_f = HS._field(part, dens, size)
    l_f = HS._field(part, length, size)
    g = (np.arange(size) + .5) / size
    gu, gv = np.meshgrid(g, g)
    # metres per texel: u spans 2*AZ_MAX of a ~7.5 cm radius, v spans 14 cm
    mpt_u, mpt_v = np.radians(2 * AZ_MAX) * .075 / size, .14 / size
    cov = np.zeros((size, size), np.float32)
    lum = np.zeros((size, size), np.float32)
    n = int(160000 * (size / 1024) ** 2)
    p = rng.uniform(0, 1, (n, 2))
    ix = np.clip((p * size).astype(int), 0, size - 1)
    dp = d_f[ix[:, 1], ix[:, 0]]
    lp = l_f[ix[:, 1], ix[:, 0]]
    ok = (dp > .02) & (lp > .0006)
    p, dp, lp = p[ok], dp[ok], lp[ok]
    n = len(p)
    # direction: down (+v); the moustache fans out from the middle, the cheeks lean to the chin
    side = p[:, 0] - .5
    ang = np.pi / 2 - np.clip(side * 4.0, -.6, .6) * np.where(p[:, 1] < .28, -1.0, 1.0) + rng.normal(0, .35, n)
    L_px = np.clip(lp * .55 / mpt_v, 1.5, 40) * rng.uniform(.6, 1.15, n)
    shade = rng.uniform(.55, 1.0, n)
    width = .9 * size / 1024
    steps = 6
    for k in range(steps):
        t = k / (steps - 1)
        x = p[:, 0] * size + np.cos(ang) * L_px * t * (mpt_v / mpt_u)
        y = p[:, 1] * size + np.sin(ang) * L_px * t
        w = .4 * width * np.ones(n, np.float32)
        HS._splat(cov, x, y, w)
        HS._splat(lum, x, y, w * shade * (.7 + .3 * t))
    grey = np.where(cov > 1e-6, lum / np.maximum(cov, 1e-6), .7)
    dense = 1 - np.exp(-cov * 2.0)
    strand = np.clip(dense / max(float(np.percentile(dense[d_f > .5], 50)) if (d_f > .5).any() else 1.0, 1e-3), 0, 1)
    # ragged edge: natural lines get a few mm of jitter, crisp ones a fraction of a millimetre
    rag = .3 if b["line"] == "crisp" else 1.0
    jit = gaussian_filter(rng.normal(0, 1, (size, size)).astype(np.float32), 2.0)
    jit = np.clip(jit / max(float(jit.std()), 1e-6), -2, 2) * .12 * rag
    dd = np.clip(d_f + jit * (d_f > .02) * (d_f < .98), 0, 1)
    # alpha is blended (the game draws facial hair blended on the skin): stubble is a soft shadow of fine dots
    # (~35% at 1 mm, ~65% at 5 mm opacity, averaging out at a distance); a beard is near opaque where strands are dense,
    # lighter in the gaps, and feathers at its outline (crisp lines over ~1.5 mm, natural over ~5 mm)
    dots = gaussian_filter((rng.random((size, size)) < .45).astype(np.float32), .5)
    short = HS._smoothstep(.0045, .007, l_f)                        # 0 stubble .. 1 a beard
    stub = dd * np.clip(.35 + l_f / .005 * .3, .35, .65) * (.3 + .7 * dots)
    full = dd * np.clip(.3 + strand * .9, 0, 1)
    alpha = np.clip(stub * (1 - short) + full * short, 0, 1) * (dd > .02)
    grey = grey * (.55 + .45 * strand)
    rgb = np.clip(grey * .85, 0, 1)
    rgba = (np.dstack([rgb, rgb, rgb, alpha]) * 255 + .5).astype(np.uint8)
    if not maps:
        return rgba
    from .skinshade import height_to_normal
    h = gaussian_filter(np.clip(dense / max(float(np.percentile(dense, 90)), 1e-3), 0, 1), .7)
    nrm = height_to_normal(h, strength=2.5)
    nrm_u8 = ((nrm * .5 + .5) * 255 + .5).astype(np.uint8)
    orm = np.dstack([.6 + .4 * h, np.full_like(h, .95), np.zeros_like(h)])
    return rgba, nrm_u8, (np.clip(orm, 0, 1) * 255 + .5).astype(np.uint8)
