"""Hair cards for the FC 25 player look (#546): strand ribbons in place of the alpha-masked hair shells.

A shell is one alpha-tested surface hugging the scalp: at a distance it reads as a helmet with a fuzzy edge, and
it has nowhere to put a root-to-tip gradient or let light through.  Cards are short ribbons of strands laid over
the head like shingles, combed along a flow field:

  short     from the crown outwards and down (hair_short01/02/04)
  afro      short curled clumps at random angles, lifted off the shell for volume (hair_afro01)
  ponytail  over the head towards the tie point, then down the tail (hair_ponytail01)
  buzz      stubble flecks on the scalp of an identity without hair (v4)
  coils     a short, tightly coiled crop (v5; owner, 13 Dec: the black player's buzz flecks read as a bald head with
            a painted band): dense curled clumps over the whole scalp cap, on a scalp tinted to the hair colour
            (scalp_tint) so the head reads as a full head of short hair at every distance, LOD2 included

Every card is rooted on the identity's *own* shell (or scalp) where the shell's texture says there is hair, so
the hairline and parting stay what they were; it takes the skin weights of the nearest shell vertex, so it moves
with the head.  The inner shell stays, simplified, as the base layer so gaps never show bare scalp.

One shared grey strand atlas (RGBA, root darker than tip, strands thinning to their tips) serves every identity;
each identity's material tints it with its own hair colour, measured from its old shell texture.  The material
is alpha-tested with `extras.alpha_to_coverage` for engines that support it (Godot: alpha_antialiasing_mode), and
the atlas's mips keep their coverage (lookmaps.mip_chain "coverage") so cards do not thin out with distance.
"""
from __future__ import annotations

import io

import numpy as np
from PIL import Image, ImageDraw

from .tailor import Part

STYLE_OF = {"hair_short01": "short", "hair_short02": "short", "hair_short04": "short",
            "hair_afro01": "afro", "hair_ponytail01": "ponytail",
            # AAA Meshy squad (#690): per-identity card materials keep their groomed style, so
            # identity_hair regenerates the same cut when the look step is re-run on the shipped GLB
            # (v0..v2, v7, v8 fall through to the "short" default).
            "hair_cards_v3": "ponytail", "hair_cards_v4": "buzz", "hair_cards_v5": "coils",
            # #758 deep-skinned identities derived by a game's identity tool (v15 keeps v9's afro)
            "hair_cards_v15": "afro", "hair_cards_v16": "coils",
            # owner, 14 Dec: v14's hair was a painted band on a balding scalp ('painted on') - a cropped cut grown on it
            "hair_cards_v14": "crop",
            "hair_cards_v6": "afro"}
ROWS = {"short": 0, "afro": 1, "ponytail": 2, "buzz": 3}
COLS = 8
# cards, segments, length (m), width (m), lift at the root and the tip (m) - LOD0 stays within 3k triangles
PLAN = {"short": dict(n=440, segs=3, length=.045, width=.020, lift=(.001, .004)),
        "afro": dict(n=700, segs=2, length=.026, width=.022, lift=(.002, .009)),
        "ponytail": dict(n=470, segs=3, length=.070, width=.022, lift=(.001, .003)),
        "buzz": dict(n=1100, segs=1, length=.008, width=.010, lift=(.0012, .0016)),
        # within the 3k-triangle budget: 1450 single-segment clumps, wide enough to overlap on the tinted scalp
        "coils": dict(n=1450, segs=1, length=.016, width=.024, lift=(.0015, .005)),
        # a close crop combed back on a painted hairline (v14): short straight cards, dense enough to hide the paint
        "crop": dict(n=1450, segs=1, length=.014, width=.022, lift=(.0012, .004))}
SCALP_STYLES = ("buzz", "coils", "crop")                  # grown on the scalp cap, not on a shell
MAX_TRIS = 3000


# ------------------------------------------------------------------------------------------------ atlas
def strand_atlas(size=1024, seed=7):
    """RGBA strand atlas: 4 rows (short, afro, ponytail, buzz) x 8 variants.  Grey runs from 0.55 at the root
    (v = top of each cell) to 1.0 at the tip; alpha strands thin to their tips.  Drawn at 4x and box-filtered."""
    ss = 4
    W, H = size * ss, size * ss
    cw, ch = W // COLS, H // len(ROWS)
    lum = Image.new("L", (W, H), 0)
    alp = Image.new("L", (W, H), 0)
    dl, da = ImageDraw.Draw(lum), ImageDraw.Draw(alp)
    rng = np.random.default_rng(seed)
    for style, row in ROWS.items():
        for col in range(COLS):
            x0, y0 = col * cw, row * ch
            n = {"short": 34, "afro": 22, "ponytail": 40, "buzz": 90}[style]
            for _ in range(n):
                if style == "buzz":                               # scattered flecks over the whole cell
                    cx, cy = x0 + rng.uniform(.05, .95) * cw, y0 + rng.uniform(.05, .95) * ch
                    a = rng.uniform(-.5, .5) + np.pi / 2
                    L = rng.uniform(.04, .09) * ch
                    pts = [(cx, cy), (cx + np.cos(a) * L, cy + np.sin(a) * L)]
                    w0 = rng.uniform(.010, .016) * cw
                    for k in range(len(pts) - 1):
                        t = k / (len(pts) - 1)
                        g = int(255 * (.6 + .3 * t + rng.uniform(-.05, .05)))
                        dl.line([pts[k], pts[k + 1]], fill=g, width=max(1, int(w0)))
                        da.line([pts[k], pts[k + 1]], fill=255, width=max(1, int(w0)))
                    continue
                xr = x0 + rng.uniform(.08, .92) * cw
                L = rng.uniform(.72, .98) * ch
                steps = 24
                amp = {"short": .03, "afro": .10, "ponytail": .025}[style] * cw
                freq = {"short": rng.uniform(.5, 1.2), "afro": rng.uniform(2.5, 4.0), "ponytail": rng.uniform(.4, .9)}[style]
                ph = rng.uniform(0, 2 * np.pi)
                drift = rng.uniform(-.06, .06) * cw
                w0 = rng.uniform(.018, .030) * cw * (1.3 if style == "afro" else 1.0)
                shade = rng.uniform(-.08, .08)
                prev = None
                for k in range(steps + 1):
                    t = k / steps
                    x = xr + amp * np.sin(ph + t * freq * 2 * np.pi) + drift * t
                    y = y0 + 2 + t * L
                    if prev is not None:
                        w = max(1, int(w0 * (1 - .75 * t)))
                        g = int(np.clip(255 * (.55 + .45 * t + shade), 0, 255))
                        dl.line([prev, (x, y)], fill=g, width=w)
                        da.line([prev, (x, y)], fill=int(255 * (1 - .25 * t)), width=w)
                    prev = (x, y)
    lum = lum.resize((size, size), Image.BOX)
    alp = alp.resize((size, size), Image.BOX)
    L = np.asarray(lum, np.float32) / 255
    A = np.asarray(alp, np.float32) / 255
    Lc = np.where(A > 1e-3, L / np.maximum(A, 1e-3), .8)           # un-premultiply the grey
    Lc = np.clip(Lc, 0, 1)
    # bleed the strand grey into the gaps so filtering never pulls black into the strands' edges
    from .lookmaps import dilate
    Lc = dilate(Lc, A > .05, 6)
    return np.dstack([Lc, Lc, Lc, A]).astype(np.float32)


def cell_uv(style, col):
    """(u0, v0, u1, v1) of a variant's cell; v0 is the root edge."""
    r = ROWS[style if style in ROWS else ("short" if style == "crop" else "afro")]   # coils: curled; crop: short
    return col / COLS, r / len(ROWS), (col + 1) / COLS, (r + 1) / len(ROWS)


# ------------------------------------------------------------------------------------------------ surface
def _face_normals(V, F):
    n = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    a = np.linalg.norm(n, axis=1)
    return n / np.maximum(a, 1e-12)[:, None], a * .5


class Surface:
    """Dense samples of a mesh (position, outward normal, nearest-vertex index) for projection and lookup."""

    def __init__(self, V, F, centre, n_samples=40000, seed=0):
        from scipy.spatial import cKDTree
        V = np.asarray(V, float)
        fn, area = _face_normals(V, F)
        # outward: away from the head centre
        fc = V[F].mean(1)
        flip = ((fc - centre) * fn).sum(1) < 0
        fn[flip] *= -1
        rng = np.random.default_rng(seed)
        fi = rng.choice(len(F), n_samples, p=area / area.sum())
        b = rng.random((n_samples, 2))
        b = np.where(b.sum(1, keepdims=True) > 1, 1 - b, b)
        bc = np.c_[1 - b.sum(1), b]
        self.P = (V[F[fi]] * bc[:, :, None]).sum(1)
        self.N = fn[fi]
        self.vert = F[fi, bc.argmax(1)]
        self.face, self.bary = fi, bc
        self.tree = cKDTree(self.P)
        self.V, self.F, self.fn, self.area = V, F, fn, area

    def project(self, p):
        _, k = self.tree.query(p)
        q = self.P[k]
        n = self.N[k]
        return p - ((p - q) * n).sum(-1, keepdims=True) * n, n, k


def _texture_alpha(img_bytes):
    if img_bytes is None:
        return None
    im = Image.open(io.BytesIO(img_bytes)).convert("RGBA")
    return np.asarray(im, np.float32) / 255


def sample_tex(tex, uv):
    h, w = tex.shape[:2]
    x = np.clip((uv[:, 0] % 1.0) * w, 0, w - 1).astype(int)
    y = np.clip((uv[:, 1] % 1.0) * h, 0, h - 1).astype(int)
    return tex[y, x]


def hair_colour(tex):
    """sRGB mean colour of a shell texture where it is opaque."""
    from .lookmaps import lin_to_srgb, srgb_to_lin
    m = tex[..., 3] > .5
    if not m.any():
        return np.array([.2, .15, .1])
    return lin_to_srgb(srgb_to_lin(tex[..., :3][m]).mean(0))


# ------------------------------------------------------------------------------------------------ flow
def flow_field(style, P, N, centre, tie=None, rng=None):
    """Unit tangent directions at points P (normals N) for a style."""
    if style in ("afro", "coils"):
        a = rng.normal(size=P.shape)
        d = a
    elif style == "ponytail" and tie is not None:
        tail = P[:, 1] < tie[1] - .01
        d = np.where(tail[:, None], np.array([0, -1.0, -.15]), tie - P)
    else:
        crown = centre + np.array([0, .11, -.035])
        d = P - crown
        d = d + np.array([0, -.35, 0]) * np.linalg.norm(d, axis=1, keepdims=True)
        if rng is not None:
            d = d + rng.normal(0, .25, P.shape) * np.linalg.norm(d, axis=1, keepdims=True)
    d = d - (d * N).sum(1, keepdims=True) * N
    n = np.linalg.norm(d, axis=1, keepdims=True)
    fallback = np.cross(N, np.array([1.0, 0, 0]))
    d = np.where(n > 1e-6, d / np.maximum(n, 1e-9), fallback / np.maximum(np.linalg.norm(fallback, axis=1, keepdims=True), 1e-9))
    return d


# ------------------------------------------------------------------------------------------------ cards
def scalp_cap(body, head_joints, centre):
    """Faces of the body's scalp (head-weighted, above a hairline that is low at the back and high at the front,
    clear of the ears): where a buzz cut grows."""
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    fc = body.V[body.F].mean(1)
    rel = fc - centre
    r = np.linalg.norm(rel, axis=1)
    elev = np.degrees(np.arcsin(np.clip(rel[:, 1] / np.maximum(r, 1e-9), -1, 1)))
    fwd = np.clip(rel[:, 2] / np.maximum(r, 1e-9), -1, 1)                        # +z is the face
    side = np.abs(rel[:, 0]) / np.maximum(r, 1e-9)
    line = np.interp(fwd, [-1, 0, .5, 1], [-28, 2, 22, 40]) + 14 * np.clip(side - .8, 0, 1) / .2
    head = np.isin(dom[body.F], list(head_joints)).sum(1) >= 2
    return body.F[head & (elev > line)]


def clear_skin(V, skin: "Surface", clearance=.0015):
    """Push card vertices out along the skin's normal wherever they are less than `clearance` outside it: a shell
    that dips under the scalp, or a card marching over the crown, must not put strands inside the head."""
    q, nq, _ = skin.project(V)
    s = ((V - q) * nq).sum(1)
    return V + np.maximum(clearance - s, 0)[:, None] * nq


def make_cards(style, surf: Surface, J, W, centre, root_ok=None, seed=0, n=None, tie=None, skin=None):
    """-> Part 'hair' of cards on `surf`.  root_ok(points, face, bary) -> bool mask of allowed roots."""
    pl = dict(PLAN[style])
    if n is not None:
        pl["n"] = n
    rng = np.random.default_rng(seed)
    # roots: area-weighted over the surface samples, kept where there is hair
    cand = rng.choice(len(surf.P), pl["n"] * 6, replace=True)
    if root_ok is not None:
        ok = root_ok(surf.P[cand], surf.face[cand], surf.bary[cand])
        cand = cand[ok]
    # thin out to an even spread (greedy Poisson-ish: drop roots too close to an earlier one)
    from scipy.spatial import cKDTree
    pts = surf.P[cand]
    r_min = np.sqrt(surf.area[np.unique(surf.face[cand])].sum() / max(pl["n"], 1) / np.pi) * .9 if len(cand) else 0
    keep = []
    tree = cKDTree(pts) if len(pts) else None
    taken = np.zeros(len(pts), bool)
    for i in range(len(pts)):
        if taken[i]:
            continue
        keep.append(i)
        taken[tree.query_ball_point(pts[i], r_min)] = True
        if len(keep) >= pl["n"]:
            break
    roots = cand[np.array(keep, int)] if keep else np.zeros(0, int)
    segs, L, w = pl["segs"], pl["length"], pl["width"]
    nv = 2 * (segs + 1)
    Vs, Ns, UVs, Js, Ws, Fs = [], [], [], [], [], []
    P = surf.P[roots].copy()
    Nn = surf.N[roots].copy()
    lens = L * rng.uniform(.75, 1.15, len(roots))
    widths = w * rng.uniform(.8, 1.2, len(roots))
    cols = rng.integers(0, COLS, len(roots))
    lift0, lift1 = pl["lift"]
    path = [P + Nn * lift0]
    nrm = [Nn]
    cur = P
    for k in range(1, segs + 1):
        d = flow_field(style, cur, Nn, centre, tie, rng)
        nxt = cur + d * (lens / segs)[:, None]
        nxt, Nn, _ = surf.project(nxt)
        t = k / segs
        path.append(nxt + Nn * (lift0 + (lift1 - lift0) * t))
        nrm.append(Nn)
        cur = nxt
    path = np.stack(path, 1)                                         # (cards, segs+1, 3)
    nrm = np.stack(nrm, 1)
    tang = np.gradient(path, axis=1)
    side = np.cross(nrm, tang)
    side /= np.maximum(np.linalg.norm(side, axis=2, keepdims=True), 1e-9)
    taper = np.linspace(1.0, .8, segs + 1)[None, :, None]
    half = (widths[:, None, None] * .5) * taper
    left, right = path - side * half, path + side * half
    if skin is not None:
        sh = left.shape
        left = clear_skin(left.reshape(-1, 3), skin).reshape(sh)
        right = clear_skin(right.reshape(-1, 3), skin).reshape(sh)
    _, kn = surf.tree.query(path.reshape(-1, 3))
    vidx = surf.vert[kn].reshape(len(roots), segs + 1)
    for c in range(len(roots)):
        u0, v0, u1, v1 = cell_uv(style, cols[c])
        base = len(Vs) * nv
        V = np.empty((nv, 3)); N = np.empty((nv, 3)); UV = np.empty((nv, 2))
        V[0::2], V[1::2] = left[c], right[c]
        N[0::2] = N[1::2] = nrm[c]
        tv = np.linspace(v0 + .004, v1 - .004, segs + 1)
        UV[0::2, 0], UV[1::2, 0] = u0 + .004, u1 - .004
        UV[0::2, 1] = UV[1::2, 1] = tv
        F = []
        for k in range(segs):
            a, b, c2, d2 = 2 * k, 2 * k + 1, 2 * k + 2, 2 * k + 3
            F += [(a, c2, b), (b, c2, d2)]
        Vs.append(V); Ns.append(N); UVs.append(UV)
        vi = np.repeat(vidx[c], 2)
        Js.append(J[vi]); Ws.append(W[vi])
        Fs.append(np.array(F) + base)
    if not Vs:
        return Part("hair", np.zeros((0, 3)), np.zeros((0, 3)), np.zeros((0, 2)), np.zeros((0, 4), int),
                    np.zeros((0, 4)), np.zeros((0, 3), int), material="hair_cards")
    return Part("hair", np.concatenate(Vs), np.concatenate(Ns), np.concatenate(UVs), np.concatenate(Js),
                np.concatenate(Ws), np.concatenate(Fs).astype(np.int64), material="hair_cards",
                extras={"hair_style": style, "cards": int(len(roots))})


def painted_hair(body, atlas, faces, dark=.55):
    """root_ok for scalp styles: a root is kept where the skin atlas has hair painted on (darker than `dark` x the
    head's median skin), so the cards follow the identity's own hairline - the geometric scalp cap alone reached
    down to the brows on some heads."""
    lum = atlas[..., :3] @ np.array([.2126, .7152, .0722], np.float32)
    H, W = lum.shape

    def at(uv):
        x = np.clip((uv[:, 0] % 1) * W, 0, W - 1).astype(int)
        y = np.clip((uv[:, 1] % 1) * H, 0, H - 1).astype(int)
        return lum[y, x]
    ref = float(np.median(at(body.UV[body.F].mean(1))))           # the body's skin, not the (painted) scalp

    def ok(p, face, bary):
        uv = (body.UV[faces[face]] * bary[:, :, None]).sum(1)
        return at(uv) < dark * ref
    return ok


def painted_share(body, atlas, faces, dark=.55):
    """Share of the scalp cap's faces with hair painted on the atlas (UV centre darker than `dark` x the body's skin)."""
    lum = atlas[..., :3] @ np.array([.2126, .7152, .0722], np.float32)
    H, W = lum.shape
    def at(uv):
        x = np.clip((uv[:, 0] % 1) * W, 0, W - 1).astype(int)
        y = np.clip((uv[:, 1] % 1) * H, 0, H - 1).astype(int)
        return lum[y, x]
    v = at(body.UV[faces].mean(1))
    ref = float(np.median(at(body.UV[body.F].mean(1))))           # the body's skin
    return float((v < dark * ref).mean()) if len(v) else 0.0


def identity_hair(parts, images, head_joints, seed=0, base_ratio=None, max_base_tris=1500, skin_atlas=None):
    """{'hair': cards, 'hairinner': simplified base shell (or absent for buzz)}, the style and the hair colour
    for one identity's parts (tailor.read_parts) and the GLB's images ({name: bytes})."""
    body = parts["body"]
    dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
    hv = body.V[np.isin(dom, list(head_joints))]
    centre = np.array([0.0, hv[:, 1].mean(), np.percentile(hv[:, 2], 40)])
    shell = parts.get("hair")
    style = (next((v for k, v in STYLE_OF.items() if shell.material.startswith(k)), "short")   # a per-identity copy
             if shell is not None else "buzz")                                               # (hair_afro01_v6) too
    out = {}
    # every bit of skin the hair can reach - head, neck, the top of the back and shoulders (a ponytail lies there)
    headf = body.F[body.V[body.F].mean(1)[:, 1] > centre[1] - .30]
    skin = Surface(body.V, headf, centre, n_samples=30000, seed=seed + 1)
    if style in SCALP_STYLES:
        F = scalp_cap(body, head_joints, centre)
        surf = Surface(body.V, F, centre, seed=seed)
        # coils follow the hair painted on the skin atlas when it is given (its own hairline)
        # coils follow the hair painted on the skin atlas when there is some (its own hairline); a scalp with none
        # painted takes the whole cap (and the caller tints it, scalp_tint)
        use_paint = style in ("coils", "crop") and skin_atlas is not None and painted_share(body, skin_atlas, F) > .1
        root_ok = painted_hair(body, skin_atlas, F) if use_paint else None
        eyes = parts.get("eyes")
        if style in ("coils", "crop") and root_ok is None:
            root_ok = lambda p, face, bary: np.ones(len(p), bool)  # noqa: E731
        if style in ("coils", "crop") and eyes is not None:
            # the brows are painted dark too: nothing grows in front of the head below 3 cm over the eyes
            e = eyes.V
            brow_y, front_z, half_x = e[:, 1].max() + .03, e[:, 2].min() - .02, np.abs(e[:, 0]).max() + .01
            painted = root_ok

            def root_ok(p, face, bary, painted=painted):
                brow = (p[:, 1] < brow_y) & (p[:, 2] > front_z) & (np.abs(p[:, 0]) < half_x)
                return painted(p, face, bary) & ~brow
        out["hair"] = make_cards(style, surf, body.J, body.W, centre, root_ok=root_ok, seed=seed, skin=skin)
        colour = np.array([.8, .8, .8])          # grey like the shells: the game tints hair per player (HairColor)
    else:
        tex = _texture_alpha(images.get(shell.image or shell.material) if images else None)
        surf = Surface(shell.V, shell.F, centre, seed=seed)
        uvs = shell.UV

        def root_ok(p, face, bary):
            if tex is None:
                return np.ones(len(p), bool)
            uv = (uvs[shell.F[face]] * bary[:, :, None]).sum(1)
            return sample_tex(tex, uv)[:, 3] > .6
        tie = None
        if style == "ponytail":
            tail = shell.V[(shell.V[:, 1] < centre[1] - .06) & (shell.V[:, 2] < centre[2] - .05)]
            tie = tail[tail[:, 1].argmax()] if len(tail) else centre + np.array([0, -.03, -.1])
        out["hair"] = make_cards(style, surf, shell.J, shell.W, centre, root_ok, seed=seed, tie=tie, skin=skin)
        colour = hair_colour(tex) if tex is not None else np.array([.15, .1, .07])
        inner = parts.get("hairinner")
        if inner is not None:
            from .skinlod import simplify
            ratio = base_ratio or min(1.0, max_base_tris / max(len(inner.F), 1))
            b = simplify(inner, ratio) if ratio < 1 else inner
            out["hairinner"] = Part("hairinner", b.V, b.N, b.UV, b.J, b.W, b.F, material=inner.material, image=inner.image)
    return out, style, colour


def scalp_tint(albedo, body, cap_faces, colour, strength=.85, feather_px=None):
    """Albedo (H, W, 3 floats 0-1) with the scalp under short hair coloured towards `colour`: the cap's faces drawn
    into a mask in the body's UV space, feathered so the hairline is soft, and dilated a few pixels past UV seams.
    Real short hair hides the scalp - without this the gaps between cards show bare skin and the head reads bald."""
    from PIL import ImageFilter
    H, W = albedo.shape[:2]
    ss = 2
    m = Image.new("L", (W * ss, H * ss), 0)
    d = ImageDraw.Draw(m)
    uv = body.UV
    for f in cap_faces:
        pts = [(float(uv[k, 0]) * W * ss, float(uv[k, 1]) * H * ss) for k in f]
        d.polygon(pts, fill=255)
    m = m.resize((W, H), Image.BOX)
    m = m.filter(ImageFilter.MaxFilter(5))                                   # past the UV seams
    fp = feather_px or max(2, W // 256)
    m = m.filter(ImageFilter.GaussianBlur(fp))
    a = (np.asarray(m, np.float32) / 255.0)[:, :, None] * strength
    c = np.asarray(colour, np.float32)[None, None, :3]
    return albedo * (1 - a) + c * a, a[:, :, 0]


def card_material(name, colour, image_name="hair_cards"):
    """glTF material for an identity's cards: the shared strand atlas tinted with the hair colour."""
    grey_mean = .78                                               # the atlas's mean strand grey
    c = np.clip(np.asarray(colour, float) / grey_mean, 0, 1)
    return {"name": name, "pbrMetallicRoughness": {"baseColorFactor": [float(c[0]), float(c[1]), float(c[2]), 1.0],
                                                    "metallicFactor": 0.0, "roughnessFactor": .55},
            "alphaMode": "MASK", "alphaCutoff": .5, "doubleSided": True,
            "extras": {"alpha_to_coverage": True, "hair_cards": True, "image": image_name}}
