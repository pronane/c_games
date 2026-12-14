"""Short-hair shells (#758): close crops, buzz cuts and tight coils as one textured layer over the scalp.

Owner, 14 Dec (A40 face check): the close crops grown as cards (haircards SCALP_STYLES) read as ragged black flakes,
lopsided (the cards rooted on the hair painted on the skin atlas, which is patchy) and bald at the front-left.
At 5-15 mm a real crop is not ribbons standing off the head: it is a dense mat lying on the scalp.  Games draw it
as a shell - the scalp's own surface lifted a millimetre or two, with a fine strand texture whose alpha thins at a
soft, irregular hairline.  That covers the whole head evenly, symmetric by construction, and costs one texture
per style and about the triangles the cards did.

  hairline_faces   the scalp faces above a hairline set from the eyes: high on the forehead, over the ears, low at
                   the nape - never the brows or eyelids (the old scalp cap reached the eye sockets)
  shell_part       those faces lifted along the skin normal, skinned like the skin under them, with a seamless
                   azimuthal UV around the crown (strands combed from the crown run radially in it) and the
                   distance to the hairline per vertex
  shell_texture    the style's grey strand texture (RGBA) in that UV, alpha faded at the hairline: the game tints
                   it with each player's hair colour like the cards
"""
from __future__ import annotations

import io

import numpy as np
from PIL import Image

from .tailor import Part, boundary_loops, weld

# lift off the skin (m), strand length (texels at 1024), strokes, opacity, curl
# solid: the shell is opaque inside its hairline - strands are drawn in colour (darker gaps between them), not as
# alpha holes, so nothing flickers at a distance and no scalp tint is needed under it (a tint changed the skin atlas the
# game reads a face's tone from).  A buzz cut shows its scalp: alpha holes.
STYLES = {"buzz": dict(lift=.0009, length=(4, 8), strokes=70000, opacity=.55, curl=0.0, width=1.0, solid=False),
          "crop": dict(lift=.0014, length=(10, 22), strokes=90000, opacity=1.0, curl=0.0, width=1.2, solid=True),
          "coils": dict(lift=.0022, length=(5, 9), strokes=110000, opacity=1.0, curl=1.0, width=1.4, solid=True)}
SIZE = 1024
FADE = .006                      # m: hairline fade width
JITTER = .004                    # m: how ragged the hairline is
THETA_MAX = np.radians(150.0)    # UV disc radius: polar angle from the crown
NORMAL_STRENGTH = 3.0            # strand relief in the normal map


def eye_frame(eyes_V):
    """(eye height, origin): the origin is the cranium's centre at eye height, 9.5 cm behind the eyes."""
    ey = float(eyes_V[:, 1].mean())
    ez = float(eyes_V[:, 2].mean())
    return ey, np.array([0.0, ey, ez - .095])


def hairline_height(az_deg):
    """Hairline height above eye level (m) by azimuth from the front (0) to the back (180) - a short men's cut:
    forehead, temples, over the ear, behind the ear, nape."""
    a = np.abs(az_deg)
    return np.interp(a, [0, 30, 55, 75, 95, 115, 145, 180], [.055, .05, .036, .012, -.02, -.038, -.062, -.075])


def hairline_faces(body, head_joints, eyes_V, jitter=None):
    """Indices into body.F of the faces above the hairline (head-weighted only)."""
    ey, O = eye_frame(eyes_V)
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    head = np.isin(dom[body.F], list(head_joints)).sum(1) >= 2
    fc = body.V[body.F].mean(1)
    rel = fc - O
    az = np.degrees(np.arctan2(rel[:, 0], rel[:, 2]))
    h = hairline_height(az)
    if jitter is not None:
        h = h + jitter
    # behind the eyes only: nothing on the face, whatever the height
    return np.nonzero(head & (fc[:, 1] > ey + h) & ~((rel[:, 2] > .07) & (fc[:, 1] < ey + .05)))[0]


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


def shell_part(body, head_joints, eyes_V, style, name="hair", material="hair_shell"):
    """-> (Part, hairline distance per vertex in m).  The shell is the hairline faces' own vertices (welded, so no
    cracks) lifted along the skin normal, with the skin's joints and weights."""
    pl = STYLES[style]
    fi = hairline_faces(body, head_joints, eyes_V)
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
    V = body.V[used] + N * pl["lift"]
    _, O = eye_frame(eyes_V)
    tmax = crown_theta_max(body.V[used], O)
    UV = crown_uv(body.V[used], O, theta_max=tmax)
    # distance to the hairline: boundary edges of the *welded* faces - the skin is split along its UV seams (the
    # midline at the back of the head), and those cuts are not hairline
    loops = boundary_loops(rep[F])
    edge = np.unique(np.concatenate([np.asarray(l, int) for l in loops])) if loops else np.zeros(0, int)
    edge = np.nonzero(np.isin(rep, edge))[0]
    if len(edge):
        from scipy.spatial import cKDTree
        dist, _ = cKDTree(V[edge]).query(V)
    else:
        dist = np.full(len(V), 1.0)
    part = Part(name, V, N, UV, body.J[used], body.W[used], F, material=material,
                extras={"hair_style": style, "hair_shell": True, "issue": 758,
                        # metres per UV unit along the crown's meridians (the UV is azimuthal equidistant)
                        "m_per_uv": float(2 * tmax * np.linalg.norm(V - O, axis=1).mean()),
                        "hairline_uv": smooth_loop(UV[max(loops, key=len)]).tolist() if loops else []})
    return part, dist


def _splat(acc, x, y, w):
    """Bilinear add of weights w at float texel positions (x, y)."""
    H, W = acc.shape
    x0 = np.floor(x).astype(int); y0 = np.floor(y).astype(int)
    fx = x - x0; fy = y - y0
    for dx, dy, ww in ((0, 0, (1 - fx) * (1 - fy)), (1, 0, fx * (1 - fy)), (0, 1, (1 - fx) * fy), (1, 1, fx * fy)):
        xi = np.clip(x0 + dx, 0, W - 1); yi = np.clip(y0 + dy, 0, H - 1)
        np.add.at(acc, (yi, xi), w * ww)


def shell_texture(style, part, dist=None, seed=0, size=SIZE, maps=False):
    """RGBA uint8 (size, size, 4): grey strands (root darker, tips lighter) in the shell's crown UV, alpha = coverage
    faded over FADE metres inside a hairline made ragged by JITTER.  maps=True -> (rgba, normal RGB, ORM RGB): the
    strands' relief as a tangent-space normal map (light catches each strand, the gaps shade) and an ORM with the gaps
    occluded - a shell lit flat read as a painted cap."""
    pl = STYLES[style]
    rng = np.random.default_rng(seed)
    cov = np.zeros((size, size), np.float32)
    lum = np.zeros((size, size), np.float32)
    n = pl["strokes"]
    p = rng.uniform(0, 1, (n, 2))
    p = p[np.linalg.norm(p - .5, axis=1) < .5]
    n = len(p)
    radial = p - .5
    rn = np.linalg.norm(radial, axis=1, keepdims=True)
    d = np.where(rn > .02, radial / np.maximum(rn, 1e-9), rng.normal(size=(n, 2)))
    ang = np.arctan2(d[:, 1], d[:, 0]) + rng.normal(0, .35, n)
    L = rng.uniform(*pl["length"], n)
    shade = rng.uniform(.55, 1.0, n)
    spin = pl["curl"] * 5.0 * np.where(rng.random(n) < .5, 1.0, -1.0)    # radians over a strand: a coil's arc
    steps = 10
    for k in range(steps):
        t = k / (steps - 1)
        a = ang + spin * t
        x = p[:, 0] * size + np.cos(a) * L * t
        y = p[:, 1] * size + np.sin(a) * L * t
        w = .35 * pl["width"] * np.ones(n, np.float32)
        _splat(cov, x, y, w)
        _splat(lum, x, y, w * shade * (.7 + .3 * t))            # root darker than the tip
    grey = np.where(cov > 1e-6, lum / np.maximum(cov, 1e-6), .8)
    dense = 1 - np.exp(-cov * 2.2)                                # overlapping strands saturate to full coverage
    if pl["solid"]:
        # gaps between strands are shadow, not scalp: darker, opaque
        grey = grey * (.45 + .55 * np.clip(dense / max(float(np.percentile(dense, 50)), 1e-3), 0, 1))
        alpha = np.ones_like(dense)
    else:
        alpha = np.clip(dense * pl["opacity"] / max(float(np.percentile(dense, 50)), 1e-3), 0, 1)
    # the hairline: each texel's distance to the shell's outline in UV (metres along the meridians), made ragged
    from scipy.ndimage import distance_transform_edt, gaussian_filter
    from PIL import ImageDraw
    mask = Image.new("L", (size, size), 0)
    ring = [(float(u) * size, float(v) * size) for u, v in part.extras["hairline_uv"]]
    if len(ring) >= 3:
        ImageDraw.Draw(mask).polygon(ring, fill=255)
    inside = np.asarray(mask) > 127
    mpt = part.extras["m_per_uv"] / size
    # signed: + inside the outline, - outside (the ragged edge may step a few mm past it, no further)
    field = (distance_transform_edt(inside) - distance_transform_edt(~inside)).astype(np.float32) * mpt
    jit = gaussian_filter(rng.normal(0, 1, (size, size)).astype(np.float32), 2.5)
    jit *= JITTER / max(float(jit.std()), 1e-6)
    jit = np.clip(jit, -2 * JITTER, 2 * JITTER)                  # ragged, but never a stray tuft a centimetre out
    fade = np.clip((field + jit) / FADE, 0, 1)
    fade = fade * fade * (3 - 2 * fade)
    alpha *= fade
    rgb = np.clip(grey * .9, 0, 1)
    out = np.dstack([rgb, rgb, rgb, alpha])
    rgba = (out * 255 + .5).astype(np.uint8)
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
    """Share of the shell's area whose texture alpha passes the cutoff, per region: (front, left, right, back) -
    a check that the cut is even (the cards left the front-left bald)."""
    a = rgba[..., 3].astype(np.float32) / 255
    S = a.shape[0]
    fc = part.V[part.F].mean(1)
    uv = part.UV[part.F].mean(1)
    area = .5 * np.linalg.norm(np.cross(part.V[part.F[:, 1]] - part.V[part.F[:, 0]], part.V[part.F[:, 2]] - part.V[part.F[:, 0]]), axis=1)
    x = np.clip((uv[:, 0] * S).astype(int), 0, S - 1); y = np.clip((uv[:, 1] * S).astype(int), 0, S - 1)
    # mean alpha over a 9x9 neighbourhood per face centre (a face is ~10 texels)
    from scipy.ndimage import uniform_filter
    am = uniform_filter((a > cutoff).astype(np.float32), 9)[y, x]
    c = fc - fc.mean(0)
    out = {}
    regions = {"front": c[:, 2] > .03, "back": c[:, 2] < -.03, "left": c[:, 0] > .03, "right": c[:, 0] < -.03,
               "top": c[:, 1] > .02}
    for k, m in regions.items():
        out[k] = float((am[m] * area[m]).sum() / max(area[m].sum(), 1e-12))
    return out
