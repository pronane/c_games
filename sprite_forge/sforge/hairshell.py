"""Short-hair shells (#758): short haircuts as one textured layer over the scalp, generated from a barber's recipe.

Owner, 14 Dec (A40 face check): the close crops grown as cards (haircards SCALP_STYLES) read as ragged black flakes,
lopsided and bald at the front-left.  At 5-40 mm a real cut is not ribbons standing off the head: it is a mat lying
on the scalp.  Games draw it as a shell - the scalp's own surface lifted a few millimetres, with a strand texture.
The first shells (#898) were one even thickness, one smooth hairline at one height and as dense at the sides as on
top: owner, 14 Dec, "it looks like a bowl cut".  Now every shell is generated from a haircut recipe
(sforge.haircuts: top length, fade height and finish, burst, fringe, line-up, texture), the way a barber is asked:

  hairline_faces   the scalp faces above a hairline set from the eyes: a recessed temple corner, a sideburn, an
                   arch over the ear, the nape; lowered across the forehead for a fringe; never the brows or eyelids
  shell_part       those faces lifted along the skin normal by the cut's thickness there - full on top, close above
                   the fade, down to a fraction of a millimetre in a skin fade and at the hairline (no step) - skinned
                   like the skin under them, with a seamless azimuthal UV round the crown
  shell_texture    the cut's grey strand texture (RGBA) in that UV: strands long on top and short in the fade, combed
                   from the crown (forward into the fringe), curled or waved for coily hair; the fade thins them out
                   by height above the hairline (skin shows through, as in a real fade); plus normal and ORM maps.
                   The game tints it with each player's hair colour.
"""
from __future__ import annotations

import io

import numpy as np
from PIL import Image

from . import haircuts as HC
from .tailor import Part, boundary_loops, weld

SIZE = 1024
FADE = .006                      # m: hairline softness (a line-up is crisper, see _edge)
JITTER = .004                    # m: how ragged the hairline is
THETA_MAX = np.radians(150.0)    # UV disc radius: polar angle from the crown
NORMAL_STRENGTH = 3.0            # strand relief in the normal map
EDGE_RAMP = .02                  # m from the hairline over which the shell rises from EDGE_LIFT
EDGE_LIFT = .0004                # m: lift at the hairline and at the bottom of a skin fade
SKIN_FLOOR, TAPER_FLOOR = 0.0, .55   # hair left at the bottom of a skin fade / a taper (share of full density)

# the shell styles of #898, kept as names for their cuts (regrow_hair / older callers)
STYLES = {k: HC.cut(k) for k in HC.STYLE_CUT}


def eye_frame(eyes_V):
    """(eye height, origin): the origin is the cranium's centre at eye height, 9.5 cm behind the eyes."""
    ey = float(eyes_V[:, 1].mean())
    ez = float(eyes_V[:, 2].mean())
    return ey, np.array([0.0, ey, ez - .095])


def _smoothstep(e0, e1, x):
    t = np.clip((np.asarray(x, float) - e0) / (np.asarray(e1, float) - e0), 0, 1)
    return t * t * (3 - 2 * t)


def hairline_height(az_deg, c=None):
    """Hairline height above eye level (m) by azimuth from the front (0) to the back (180): a slightly recessed temple
    corner, a sideburn down in front of the ear, an arch about a centimetre over the ear, then down behind it to the
    nape.  A fringe lowers it across the forehead by the cut's `fringe` (it lies on the forehead)."""
    a = np.abs(np.asarray(az_deg, float))
    h = np.interp(a, [0, 18, 32, 45, 58, 66, 70, 74, 79, 83, 92, 103, 112, 135, 160, 180],
                  [.054, .055, .06, .052, .035, .015, -.01, -.032, -.032, -.01, -.013, -.012, -.03, -.055, -.07, -.075])
    if c is not None and c.get("fringe", 0) > 0:
        h = h - c["fringe"] * (1 - _smoothstep(22, 42, a))
    return h


def _face_floor(c):
    """Lowest height above the eyes the shell may reach on the front of the head (the brows sit ~2 cm up)."""
    return max(.028, .05 - (c.get("fringe", 0) if c else 0))


EAR_AZ = (95.0, 25.0, 12.0)     # the ears: azimuth centre, half-width, fade (deg either side of the head)
EAR_CLEAR = .006                # m the hairline keeps over the ear's top


def ear_vertices(body, eyes_V):
    """Boolean mask of the ears' vertices: the outermost tenth of the head's side within 6 cm of eye level (the ears
    stand out from the skull)."""
    ey, O = eye_frame(eyes_V)
    rel = body.V - O
    az = np.abs(np.degrees(np.arctan2(rel[:, 0], rel[:, 2])))
    side = (np.abs(az - EAR_AZ[0]) < EAR_AZ[1]) & (np.abs(rel[:, 1]) < .06)
    if side.sum() < 20:
        return np.zeros(len(body.V), bool)
    r = np.hypot(rel[:, 0], rel[:, 2])
    return side & (r > np.percentile(r[side], 90))


def ear_top(body, eyes_V):
    """Height of the ears' tops over the eyes (m): the outermost tenth of the head's side within 6 cm of eye level
    (the ears stand out from the skull).  MakeHuman's ears sat 22 mm under the eyes; the synthetic faces' 6 mm over."""
    ear = ear_vertices(body, eyes_V)
    if not ear.any():
        return None
    ey, O = eye_frame(eyes_V)
    return float((body.V[ear, 1] - O[1]).max())


def ear_hairline(az, h, top):
    """The cut's hairline height `h` (over the eyes, per azimuth) raised over the ears to `top` + EAR_CLEAR: a cut goes
    round the ear (19 Dec: the synthetic faces' higher ears put the recipes' side hairline through them)."""
    if top is None:
        return h
    d = np.abs(np.abs(az) - EAR_AZ[0])
    w = np.clip((EAR_AZ[1] + EAR_AZ[2] - d) / EAR_AZ[2], 0, 1)
    return np.maximum(h, h + w * (top + EAR_CLEAR - h))


def hairline_faces(body, head_joints, eyes_V, c=None):
    """Indices into body.F of the faces above the hairline (head-weighted only), the hairline raised over the ears."""
    c = HC.cut(c) if c is not None else None
    ey, O = eye_frame(eyes_V)
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    head = np.isin(dom[body.F], list(head_joints)).sum(1) >= 2
    fc = body.V[body.F].mean(1)
    rel = fc - O
    az = np.degrees(np.arctan2(rel[:, 0], rel[:, 2]))
    h = ear_hairline(az, hairline_height(az, c), ear_top(body, eyes_V))
    # in front of the head nothing below the face floor, whatever the hairline says
    sel = head & (fc[:, 1] > ey + h) & ~((rel[:, 2] > .07) & (fc[:, 1] < ey + _face_floor(c)))
    if c is not None and c.get("bald_above") is not None:
        sel &= fc[:, 1] < ey + c["bald_above"]          # a balding cut: nothing on top
    fi = np.nonzero(sel)[0]
    return _largest_piece(body, fi)


def _largest_piece(body, fi):
    """The faces of the largest edge-connected piece (welded across UV seams): a narrow sideburn on a coarse scalp can
    leave one or two triangles cut off - stray islands, not hair."""
    if len(fi) == 0:
        return fi
    rep = weld(body.V)
    F = rep[body.F[fi]]
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    # faces sharing an edge are linked
    edges = {}
    for k, (a, b, c) in enumerate(F):
        for e in ((a, b), (b, c), (c, a)):
            edges.setdefault((min(e), max(e)), []).append(k)
    r, cidx = [], []
    for ks in edges.values():
        for i in range(1, len(ks)):
            r.append(ks[0]); cidx.append(ks[i])
    n = len(fi)
    g = coo_matrix((np.ones(len(r)), (r, cidx)), shape=(n, n))
    _, lab = connected_components(g, directed=False)
    big = np.bincount(lab).argmax()
    return fi[lab == big]


def _theta(V, O):
    rel = V - O
    r = np.linalg.norm(rel, axis=1)
    return np.arccos(np.clip(rel[:, 1] / np.maximum(r, 1e-9), -1, 1)), np.arctan2(rel[:, 0], rel[:, 2])


def crown_theta_max(V, O):
    """The disc's radius: the shell's lowest point (the nape) plus a margin, so the scalp fills the texture."""
    return min(float(_theta(V, O)[0].max()) * 1.04, THETA_MAX)


def crown_uv(V, O, theta_max=THETA_MAX):
    """Azimuthal equidistant UV about the crown (+y over O): seamless, strands combed from the crown are radial."""
    theta, phi = _theta(V, O)
    rad = .5 * np.clip(theta / theta_max, 0, 1)
    return np.stack([.5 + rad * np.sin(phi), .5 - rad * np.cos(phi)], 1)


def smooth_loop(P, iters=8, lam=.5):
    """A closed polyline relaxed towards its neighbours' midpoints: the scalp's 1 cm triangles leave the hairline
    notched in steps of a triangle edge; a real hairline is a smooth curve (made ragged at hair scale by JITTER)."""
    P = np.asarray(P, float).copy()
    if len(P) < 4:
        return P
    for _ in range(iters):
        P = P + lam * (.5 * (np.roll(P, 1, 0) + np.roll(P, -1, 0)) - P)
    return P


def fade_density(c, az_deg, y_rel, hairline_h):
    """Share of full density left by the cut's fade at a point (azimuth, height above the eyes): 1 above the fade's
    top, down to the finish (skin / taper) at the hairline; only at the sides and back (a burst keeps the back)."""
    top = HC.FADE_TOP.get(c["fade"])
    a = np.abs(np.asarray(az_deg, float))
    if top is None:
        return np.ones_like(a)
    floor = SKIN_FLOOR if c["skin"] else TAPER_FLOOR
    # a taper shortens only round the ears and at the neckline: its band is the lowest few centimetres
    lo = np.asarray(hairline_h, float)
    hi = np.maximum(top, lo + .012) if c["skin"] else np.minimum(np.maximum(top, lo + .012), lo + .025)
    t = _smoothstep(lo, hi, y_rel)
    side = _smoothstep(40, 72, a)
    if c.get("burst"):
        side = side * (1 - _smoothstep(120, 155, a))
    return 1 - side * (1 - (floor + (1 - floor) * t))


def topness(c, az_deg, y_rel, up):
    """0 at the sides (short) .. 1 on top (the cut's full length): above the fade's top and facing up; the fringe
    carries the top's length forward."""
    top = HC.FADE_TOP.get(c["fade"])
    up = np.asarray(up, float)
    base = _smoothstep(.45, .9, up) if top is None else np.maximum(_smoothstep(top, top + .03, y_rel), _smoothstep(.45, .9, up))
    front = 1 - _smoothstep(25, 45, np.abs(np.asarray(az_deg, float)))
    return np.clip(np.maximum(base, .7 * front), 0, 1)


def lift_profile(c, N, dist, az_deg, y_rel, hairline_h):
    """Per-vertex lift (m): the cut's thickness there (side_thick .. top_thick by topness, thinned by the fade),
    rising from EDGE_LIFT at the hairline over EDGE_RAMP - fuller on top, close in the fade, no step at the edge."""
    t = topness(c, az_deg, y_rel, N[:, 1])
    thick = c["side_thick"] + (c["top_thick"] - c["side_thick"]) * t
    thick = EDGE_LIFT + (thick - EDGE_LIFT) * fade_density(c, az_deg, y_rel, hairline_h)
    return EDGE_LIFT + (thick - EDGE_LIFT) * _smoothstep(0, EDGE_RAMP, dist)


def shell_part(body, head_joints, eyes_V, c, name="hair", material="hair_shell"):
    """-> (Part, hairline distance per vertex in m) for haircut `c` (a sforge.haircuts name, a #898 style name or a
    recipe dict).  The shell is the hairline faces' own vertices (welded, so no cracks) lifted along the skin
    normal, with the skin's joints and weights."""
    c = HC.cut(c)
    fi = hairline_faces(body, head_joints, eyes_V, c)
    F0 = body.F[fi]
    used, inv = np.unique(F0, return_inverse=True)
    F = inv.reshape(-1, 3).astype(np.int64)
    # the skin is split along its UV seams (the midline at the back of the head) with a normal per side: one normal
    # per position, or the lifted copies part and open a crack down the back of the head
    rep = weld(body.V[used])
    N = body.N[used].astype(np.float64)
    Ns = np.zeros_like(N)
    np.add.at(Ns, rep, N)
    N = Ns[rep] / np.maximum(np.linalg.norm(Ns[rep], axis=1, keepdims=True), 1e-9)
    S = body.V[used]
    ey, O = eye_frame(eyes_V)
    tmax = crown_theta_max(S, O)
    UV = crown_uv(S, O, theta_max=tmax)
    # distance to the hairline: boundary edges of the *welded* faces (the UV-seam cuts are not hairline)
    loops = boundary_loops(rep[F])
    edge = np.unique(np.concatenate([np.asarray(l, int) for l in loops])) if loops else np.zeros(0, int)
    edge = np.nonzero(np.isin(rep, edge))[0]
    if len(edge):
        from scipy.spatial import cKDTree
        dist, _ = cKDTree(S[edge]).query(S)
    else:
        dist = np.full(len(S), 1.0)
    rel = S - O
    az = np.degrees(np.arctan2(rel[:, 0], rel[:, 2]))
    y_rel = S[:, 1] - ey
    V = S + N * lift_profile(c, N, dist, az, y_rel, hairline_height(az, c))[:, None]
    part = Part(name, V, N, UV, body.J[used], body.W[used], F, material=material,
                extras={"hair_cut": c["name"], "hair_style": c["name"], "hair_shell": True, "issue": 758,
                        # metres per UV unit along the crown's meridians (the UV is azimuthal equidistant)
                        "m_per_uv": float(2 * tmax * np.linalg.norm(V - O, axis=1).mean()),
                        "eye_y": ey, "origin": [float(x) for x in O],
                        "hairline_uv": smooth_loop(UV[_outer(loops, UV)]).tolist() if loops else [],
                        # a balding cut is a band: its upper edge is a second outline, softened the same way
                        "holes_uv": [smooth_loop(UV[l]).tolist() for l in loops if l is not _outer(loops, UV)]})
    return part, dist


def _area(P):
    P = np.asarray(P, float)
    return .5 * abs(float(np.dot(P[:, 0], np.roll(P[:, 1], 1)) - np.dot(P[:, 1], np.roll(P[:, 0], 1))))


def _outer(loops, UV):
    """The outline enclosing the most UV area (a band's other outline is a hole in it)."""
    return max(loops, key=lambda l: _area(UV[l]))


def _splat(acc, x, y, w):
    """Bilinear add of weights w at float texel positions (x, y)."""
    H, W = acc.shape
    x0 = np.floor(x).astype(int); y0 = np.floor(y).astype(int)
    fx = x - x0; fy = y - y0
    for dx, dy, ww in ((0, 0, (1 - fx) * (1 - fy)), (1, 0, fx * (1 - fy)), (0, 1, (1 - fx) * fy), (1, 1, fx * fy)):
        xi = np.clip(x0 + dx, 0, W - 1); yi = np.clip(y0 + dy, 0, H - 1)
        np.add.at(acc, (yi, xi), w * ww)


def _field(part, values, size):
    """A per-vertex value interpolated over the shell's UV, at every texel (nearest outside the hull)."""
    from scipy.interpolate import LinearNDInterpolator, NearestNDInterpolator
    g = (np.arange(size) + .5) / size
    gu, gv = np.meshgrid(g, g)
    f = LinearNDInterpolator(part.UV, values)(gu, gv)
    bad = ~np.isfinite(f)
    if bad.any():
        f[bad] = NearestNDInterpolator(part.UV, values)(gu[bad], gv[bad])
    return f.astype(np.float32)


def _edge(c):
    """(hairline softness, raggedness, raggedness scale in texels) - a line-up is crisp; a textured fringe is cut
    into pieces; a blunt fringe is straight."""
    if c.get("line_up"):
        return .0022, .0008, 2.0
    if c.get("fringe_style") == "textured":
        return .0045, .0015, 2.0         # GPU checks 14 Dec: coarser raggedness cut the fringe into notches
    if c.get("fringe_style") == "blunt":
        return .003, .0010, 3.0
    return FADE, .0022, 2.0              # owner, 14 Dec: the buzz's front hairline was choppy


def shell_texture(c, part, dist=None, seed=0, size=SIZE, maps=False):
    """RGBA uint8 (size, size, 4) for haircut `c`: grey strands (root darker, tips lighter) in the shell's crown UV,
    thinned by the fade and at the hairline.  maps=True -> (rgba, normal RGB, ORM RGB): the strands' relief as a
    tangent-space normal map and an ORM with the gaps occluded - a shell lit flat read as a painted cap."""
    c = HC.cut(c)
    rng = np.random.default_rng(seed)
    from scipy.ndimage import distance_transform_edt, gaussian_filter
    from PIL import ImageDraw
    mpt = part.extras["m_per_uv"] / size                           # metres per texel along the meridians
    ey = part.extras["eye_y"]
    y_f = _field(part, part.V[:, 1] - ey, size)
    up_f = _field(part, part.N[:, 1], size)
    g = (np.arange(size) + .5) / size
    gu, gv = np.meshgrid(g, g)
    az_f = np.degrees(np.arctan2(gu - .5, -(gv - .5)))
    hl_f = hairline_height(az_f, c)
    top_f = topness(c, az_f, y_f, up_f)
    fd_f = fade_density(c, az_f, y_f, hl_f)
    # strands: long on top, short in the fade; combed radially from the crown (forward into a fringe, down the sides)
    cov = np.zeros((size, size), np.float32)
    lum = np.zeros((size, size), np.float32)
    coily = c["texture"] in ("coily", "waves")
    n = int((140000 if coily else 100000) * (size / 1024) ** 2)
    p = rng.uniform(0, 1, (n, 2))
    p = p[np.linalg.norm(p - .5, axis=1) < .5]
    n = len(p)
    ix = np.clip((p * size).astype(int), 0, size - 1)
    tp = top_f[ix[:, 1], ix[:, 0]]
    radial = p - .5
    rn = np.linalg.norm(radial, axis=1, keepdims=True)
    d = np.where(rn > .02, radial / np.maximum(rn, 1e-9), rng.normal(size=(n, 2)))
    ang = np.arctan2(d[:, 1], d[:, 0]) + rng.normal(0, .3, n)
    if c["texture"] == "waves":                                   # 360 waves: ripples round the crown
        r = rn[:, 0] * part.extras["m_per_uv"]
        ang = ang + 1.1 * np.sin(2 * np.pi * r / .011)
    # visible strand length: a fraction of the hair's length (it lies down, overlapping); the fade's hair is short
    top_len_px = np.clip(.45 * c["top_len"] / mpt, 6, 70) * 1.0
    side_len_px = np.clip(.45 * max(c["side_thick"] * 2.5, .003) / mpt, 3, 20)
    L = (side_len_px + (top_len_px - side_len_px) * tp) * rng.uniform(.6, 1.2, n)
    if coily:
        L = np.minimum(L, rng.uniform(5, 10, n) * size / 1024)    # coils: short arcs, the length is in the lift
    shade = rng.uniform(.55, 1.0, n)
    spin = (3.5 if c["texture"] == "coily" else 0.0) * np.where(rng.random(n) < .5, 1.0, -1.0)
    width = (1.4 if coily else 1.15) * size / 1024
    steps = 10
    for k in range(steps):
        t = k / (steps - 1)
        a = ang + spin * t
        x = p[:, 0] * size + np.cos(a) * L * t
        y = p[:, 1] * size + np.sin(a) * L * t
        w = .35 * width * np.ones(n, np.float32)
        _splat(cov, x, y, w)
        _splat(lum, x, y, w * shade * (.7 + .3 * t))            # root darker than the tip
    grey = np.where(cov > 1e-6, lum / np.maximum(cov, 1e-6), .8)
    dense = 1 - np.exp(-cov * 2.2)                                # overlapping strands saturate to full coverage
    strand = np.clip(dense / max(float(np.percentile(dense, 50)), 1e-3), 0, 1)
    # the hairline: each texel's signed distance to the shell's outline (metres), made ragged as the cut says
    mask = Image.new("L", (size, size), 0)
    ring = [(float(u) * size, float(v) * size) for u, v in part.extras["hairline_uv"]]
    if len(ring) >= 3:
        ImageDraw.Draw(mask).polygon(ring, fill=255)
    for hole in part.extras.get("holes_uv", []):
        if len(hole) >= 3:
            ImageDraw.Draw(mask).polygon([(float(u) * size, float(v) * size) for u, v in hole], fill=0)
    inside = np.asarray(mask) > 127
    field = (distance_transform_edt(inside) - distance_transform_edt(~inside)).astype(np.float32) * mpt
    soft, rag, scale = _edge(c)
    jit = gaussian_filter(rng.normal(0, 1, (size, size)).astype(np.float32), scale * size / 1024)
    jit *= rag / max(float(jit.std()), 1e-6)
    jit = np.clip(jit, -2 * rag, 2 * rag)                         # ragged, never a stray tuft a centimetre out
    edge = _smoothstep(0, 1, (field + jit) / soft)
    # density: the fade x the hairline; where it is below full, strands drop out and the skin shows through
    density = np.clip(edge * fd_f * c["coverage"], 0, 1)
    # the shell is drawn blended over a depth pre-pass (the game): solid hair stays solid; where it thins - the fade,
    # the hairline - alpha falls smoothly with a fine stubble grain, so a fade is a gradient of short hair, not specks
    # or a hard band (owner, 14 Dec: "choppy" hairline, abrupt fade on the A40)
    grain = gaussian_filter((rng.random((size, size)) < .5).astype(np.float32), .5)
    soft_a = np.clip(density ** 1.3 * (.55 + .45 * grain), 0, 1)
    alpha = np.where(density > .985, 1.0, soft_a)
    grey = grey * (.45 + .55 * strand)                            # gaps between strands are shadow, not scalp
    grey = grey * (.75 + .25 * fd_f)                              # the fade's short hair reads darker, thinner
    rgb = np.clip(grey * .9, 0, 1)
    rgba = (np.dstack([rgb, rgb, rgb, np.clip(alpha, 0, 1)]) * 255 + .5).astype(np.uint8)
    if not maps:
        return rgba
    from .skinshade import height_to_normal
    h = gaussian_filter(np.clip(dense / max(float(np.percentile(dense, 90)), 1e-3), 0, 1), .8)
    nrm = height_to_normal(h, strength=NORMAL_STRENGTH)
    nrm_u8 = ((nrm * .5 + .5) * 255 + .5).astype(np.uint8)
    ao = .55 + .45 * h                                             # the gaps between strands are occluded
    orm = np.dstack([ao, np.full_like(h, .95), np.zeros_like(h)])  # roughness ~1 x the game's matte value
    return rgba, nrm_u8, (np.clip(orm, 0, 1) * 255 + .5).astype(np.uint8)


def png_bytes(rgba):
    b = io.BytesIO()
    Image.fromarray(rgba, "RGBA").save(b, "PNG")
    return b.getvalue()


def coverage(part, rgba, cutoff=.45):
    """Share of the shell's area whose texture alpha passes the cutoff, per region (front, back, left, right, top) -
    a check that the cut is even side to side and full on top (the cards left the front-left bald)."""
    a = rgba[..., 3].astype(np.float32) / 255
    S = a.shape[0]
    fc = part.V[part.F].mean(1)
    uv = part.UV[part.F].mean(1)
    area = .5 * np.linalg.norm(np.cross(part.V[part.F[:, 1]] - part.V[part.F[:, 0]], part.V[part.F[:, 2]] - part.V[part.F[:, 0]]), axis=1)
    x = np.clip((uv[:, 0] * S).astype(int), 0, S - 1); y = np.clip((uv[:, 1] * S).astype(int), 0, S - 1)
    from scipy.ndimage import uniform_filter
    am = uniform_filter((a > cutoff).astype(np.float32), max(3, int(9 * S / 1024)))[y, x]
    c = fc - fc.mean(0)
    out = {}
    regions = {"front": c[:, 2] > .03, "back": c[:, 2] < -.03, "left": c[:, 0] > .03, "right": c[:, 0] < -.03,
               "top": c[:, 1] > .02}
    for k, m in regions.items():
        out[k] = float((am[m] * area[m]).sum() / max(area[m].sum(), 1e-12))
    return out


def flatten_shell_maps(glb, log=print):
    """Web tier (#557 web texture budget; owner, 14 Dec approved +0.2 MB for the shells on web): every shell's normal
    and ORM map becomes a 4x4 flat map (the shape and strand colour stay; the relief is a desktop close-up detail).
    Idempotent.  Returns the image names flattened."""
    from .lookmaps import glb_images
    from .tailor import replace_parts
    imgs = glb_images(glb)
    names = [k for k in imgs if (k.startswith("hair_shell_") or (k.startswith("beard_") and k != "beard_shell"))
             and (k.endswith("_normal") or k.endswith("_orm"))]

    def flat(name):
        col = (128, 128, 255) if name.endswith("_normal") else (255, 242, 0)     # up normal / AO 1, rough .95
        b = io.BytesIO()
        Image.new("RGB", (4, 4), col).save(b, "PNG")
        return b.getvalue()
    todo = {k: flat(k) for k in names if Image.open(io.BytesIO(imgs[k])).size != (4, 4)}
    if todo:
        replace_parts(glb, glb, {}, image_filter=lambda i, im, raw: todo.get(im.get("name")))
        log("flattened %d shell maps for the web tier" % len(todo))
    return sorted(todo)


def web_tier(glb, colour_px=256, log=print):
    """The web tier's generated hair (#557 web texture budget, owner-approved +5% per change): web players wear each
    face's main cut only (the "hairalt" parts go; the game falls back to "hair"), hair and beard colour textures are
    capped at colour_px, and every detail map is flat (flatten_shell_maps).  Idempotent."""
    from .glbpack import read_glb
    from .lookmaps import glb_images
    from .tailor import replace_parts
    j, _ = read_glb(glb)
    drop = {}
    for n in j["nodes"]:
        nm = n.get("name", "")
        k = nm.find("_hairalt")
        if k > 0 and "mesh" in n:
            drop.setdefault(nm[:k + 1], {})[nm[k + 1:]] = None
    imgs = glb_images(glb)

    def shrink(name, raw):
        im = Image.open(io.BytesIO(raw))
        side = 4 if name.endswith("_alt") else colour_px
        if im.size[0] <= side:
            return None
        b = io.BytesIO()
        im.resize((side, side), Image.LANCZOS).save(b, "PNG")
        return b.getvalue()
    todo = {}
    for k, v in imgs.items():
        if (k.startswith("hair_shell_") or (k.startswith("beard_") and k != "beard_shell")) and not k.endswith(("_normal", "_orm")):
            r = shrink(k, v)
            if r is not None:
                todo[k] = r
    if drop or todo:
        replace_parts(glb, glb, drop, image_filter=lambda i, im, raw: todo.get(im.get("name")))
        log("web tier: dropped %d alternative-cut parts, capped %d hair/beard textures" % (sum(len(v) for v in drop.values()), len(todo)))
    flatten_shell_maps(glb, log=log)


def scalp_region_faces(body, head_joints, eyes_V, margin=.022, front_margin=.008, ear_margin=.006):
    """Rows of body.F for the whole scalp and a band below any hairline: where old painted hair can show next to
    generated hair (owner, 14 Dec: v1's orange paint at the temple, below his new crop).  `margin` below the default
    hairline at the back, `front_margin` across the forehead (the brows sit ~3.5 cm below it), `ear_margin` over the
    ears; never the face (the face floor) - and the whole crown, bald or not."""
    ey, O = eye_frame(eyes_V)
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    head = np.isin(dom[body.F], list(head_joints)).sum(1) >= 2
    fc = body.V[body.F].mean(1)
    rel = fc - O
    az = np.abs(np.degrees(np.arctan2(rel[:, 0], rel[:, 2])))
    m = np.interp(az, [0, 35, 60, 80, 100, 120, 180], [front_margin, front_margin, margin, ear_margin, ear_margin, margin, margin])
    sel = head & (fc[:, 1] > ey + hairline_height(az) - m) & ~((rel[:, 2] > .07) & (fc[:, 1] < ey + .035))
    return np.nonzero(sel)[0]


def head_skin_faces(body, head_neck_joints, eyes_V):
    """Rows of body.F for the whole head and neck except the eyes (lids, sockets), brows, nose and lips: where old painted
    hair can be once the cards that hid it go (owner, 14 Dec renders: v1's ginger temples and nape, v2's dark sides,
    v14's painted sideburns - all outside the new hair's own footprint).  The brows are kept (the synthetic faces paint them in the atlas).
    sforge.scalpclean cleans it in its 'outer' mode (only strong paint: much darker or much more coloured)."""
    ey, O = eye_frame(eyes_V)
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    hn = np.isin(dom[body.F], list(head_neck_joints)).sum(1) >= 2
    fc = body.V[body.F].mean(1)
    rel = fc - O
    y = fc[:, 1] - ey
    az = np.abs(np.degrees(np.arctan2(rel[:, 0], rel[:, 2])))
    features = ((az < 30) & (y > -.02) & (y < .012)) | ((az < 28) & (y > -.105) & (y <= -.02))
    # the brows: since the clean-shaven synthetic squad (15 Dec) they are painted from each person's portrait into
    # the atlas, not a separate mesh - never paint to clean
    features |= (az < 50) & (y >= .004) & (y < .04)
    return np.nonzero(hn & ~features)[0]


def forehead_faces(body, head_joints, eyes_V):
    """Rows of body.F on the forehead between the brows and the hairline (2.8-4.5 cm over the eyes, in front): the
    face's own skin colour for a cleaned scalp (sforge.scalpclean.face_target)."""
    ey, O = eye_frame(eyes_V)
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    head = np.isin(dom[body.F], list(head_joints)).sum(1) >= 2
    fc = body.V[body.F].mean(1)
    rel = fc - O
    az = np.abs(np.degrees(np.arctan2(rel[:, 0], rel[:, 2])))
    return np.nonzero(head & (az < 30) & (fc[:, 1] > ey + .028) & (fc[:, 1] < ey + .045))[0]

