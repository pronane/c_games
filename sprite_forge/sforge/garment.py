"""New kit garments made from the body, not reshaped from old meshes (owner, 19 Dec: "we don't have to keep reusing
or fixing the existing Sprite Forge assets, we can create new ones").

Every garment is built the same way:

  1. the person's full body (the game body where it has one, MakeHuman's athletic shape of the same person under the
     kit), limbs posed out so the cloth around an arm or a leg never welds to its neighbour (arms 40 deg, legs 12 deg);
  2. a shell EASE off the skin: the iso-surface of the unsigned distance to the body (holes in the body don't matter),
     ease varying with height (a shirt looser at the hem than the chest, shorts snug at the waist under the shirt);
  3. cut at clean openings - every rim vertex put exactly on its cut (hem, crew neck, sleeve square to the upper arm,
     short legs square to the thigh) and the rings behind relaxed: no ragged, stair-stepped edges;
  4. draped with Blender cloth on the posed body (gravity, collisions, self-collision): real folds, not sculpted ones;
  5. skinned from the body under it, put back in the bind pose, a rib collar stood up off the neckline, every opening
     turned in (tailor._add_lips), laid on the kit atlas (tailor.unwrap) so the team colours, names and numbers work.

Blender is used as a Python module (pip install bpy); nothing here needs a GPU.
"""
from __future__ import annotations

import math
from dataclasses import dataclass, field

import numpy as np

from . import tailor as T

ARM_POSE = math.radians(40)       # arms out while building (bind pose has them against the torso)
LEG_POSE = math.radians(12)       # legs apart while building (so the shorts' legs are two tubes; more and unposing
                                  # flares the hips, where the skin blends hips and thigh)
VOX = .012                        # m: shell resolution (about 1.2 cm edges)
ARM_BONES = ("UpperArm", "Forearm", "Hand", "Thumb", "Index", "Middle", "Ring", "Pinky")
LEG_BONES = ("Thigh", "Shin", "Foot", "Toe")


@dataclass
class Spec:
    """One garment.  Heights are relative to the Hips joint (m); `ease` is [(height, m off the skin), ...]
    interpolated over height."""
    name: str
    top: float                    # the waist / neckline (crew neck: this at the back, `neck_dip` lower at the front)
    bottom: float                 # the hem (shirt) or the top of the leg cut search (shorts)
    ease: list
    sleeve: float = 0.0           # sleeve length as a share of the upper arm (shirt)
    leg_above_knee: float = 0.0   # shorts' hem this far above the knee, square to the thigh
    knee_y: float = 0.0           # the knee's height (from the socks' tops when the identity has socks), 0: the Shin joint
    neck_dip: float = 0.0
    collar: float = 0.0           # rib collar height (m)
    lip: float = .010             # hems turned in this deep
    drape_frames: int = 30
    smooth: int = 20              # Taubin passes after the drape: the folds stay, the voxel / solver crinkle goes
    pose_arms: bool = True        # limbs posed out while building: only those the garment covers, so garments made
    pose_legs: bool = True        # in turn share a frame (the shirt is draped over the finished shorts)
    extras: dict = field(default_factory=dict)


def soccer_specs():
    """Shirt worn out over the shorts (as in the owner's eFootball / FC 25 references), crew neck with a rib collar,
    short sleeves; long loose shorts (8-11 cm above the knee) with two leg tubes."""
    return [
        # (owner, 19 Dec) long, loose, two legs; snug at the waist so the shirt hangs over the waistband
        Spec("shorts", top=.04, bottom=-.62, ease=[(.04, .006), (-.04, .012), (-.12, .020), (-.30, .024)],
             leg_above_knee=.12, pose_arms=False, drape_frames=8),
        Spec("jersey", top=.60, bottom=-.09, ease=[(-.09, .040), (0, .030), (.25, .018), (.6, .016)],
             sleeve=.45, neck_dip=.045, collar=.014, pose_legs=False),
    ]


# ---------------------------------------------------------------- the body
def joints(glb):
    """{arena joint name: bind position} from the first skin's inverse bind matrices."""
    from .glbpack import read_glb
    j, binc = read_glb(glb)
    sk = j["skins"][0]
    names = [j["nodes"][n]["name"].split(":")[-1] for n in sk["joints"]]
    acc = j["accessors"][sk["inverseBindMatrices"]]
    bv = j["bufferViews"][acc["bufferView"]]
    M = np.frombuffer(binc, np.float32, acc["count"] * 16,
                      bv.get("byteOffset", 0) + acc.get("byteOffset", 0)).reshape(-1, 4, 4)
    return names, {n: np.linalg.inv(m.T)[:3, 3].astype(float) for n, m in zip(names, M)}


def full_body(glb, prefix, build_glb=None):
    """-> (V, F, J, W): the game body plus, where the kit hides it, MakeHuman's athletic shape of the same person
    (or, with no capture to hand - the 5 Dec faces - a footballer of the same height: under a shirt it hardly shows)."""
    from scipy.spatial import cKDTree
    from . import synthpeople as SP
    body = T.read_parts(glb, prefix)["body"]
    if build_glb:
        bm, _ = SP._shape_of(build_glb)
        cap = SP._capture_of(build_glb)
        ath = bm.shape(dict(cap["macros"], **SP.ATHLETE_MACROS), cap["sliders"], cap["height_m"])
    else:
        from .capture_body import BodyModel
        bm = BodyModel()
        ath = bm.shape(dict(SP.ATHLETE_MACROS), {}, float(body.V[:, 1].max()))
    idx, dmax = SP._uv_match(body.UV, bm)
    if dmax > 1e-3:
        raise ValueError("garment: %sbody is not MakeHuman's mesh" % prefix)
    V = ath.V.astype(float).copy()
    V[idx] = body.V
    F = np.asarray(bm.F)
    if F.shape[1] == 4:
        F = np.concatenate([F[:, [0, 1, 2]], F[:, [0, 2, 3]]])
    _, nn = cKDTree(body.V).query(V)
    J, W = body.J[nn].copy(), body.W[nn].astype(float).copy()
    J[idx], W[idx] = body.J, body.W
    return V, F, J, W


def _limb_weight(J, W, names, side, bones):
    m = np.array([n.startswith(side) and any(k in n for k in bones) for n in names])
    return (W * m[J]).sum(1)


def _rot_z(th):
    c, s = math.cos(th), math.sin(th)
    return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1.0]])


def pose(P, J, W, names, jp, inverse=False, arms=True, legs=True):
    """Arms out by ARM_POSE about the shoulders, legs apart by LEG_POSE about the hips (linear blend by skin weight)."""
    P = P.astype(float).copy()
    k = -1 if inverse else 1
    for side, sg in (("L", -1), ("R", 1)):
        for bones, root, ang in ((ARM_BONES, "UpperArm", ARM_POSE), (LEG_BONES, "Thigh", LEG_POSE)):
            if (root == "UpperArm" and not arms) or (root == "Thigh" and not legs):
                continue
            a = jp[side + root]
            R = _rot_z(k * sg * ang)
            w = _limb_weight(J, W, names, side, bones)[:, None]
            P = P + w * (((P - a) @ R.T + a) - P)
    return P


def posed_joints(jp, arms=True, legs=True):
    out = dict(jp)
    for side, sg in (("L", -1), ("R", 1)):
        for chain, root, ang in ((("Forearm", "Hand"), "UpperArm", ARM_POSE), (("Shin", "Foot"), "Thigh", LEG_POSE)):
            if (root == "UpperArm" and not arms) or (root == "Thigh" and not legs):
                continue
            a = jp[side + root]
            for c in chain:
                out[side + c] = (jp[side + c] - a) @ _rot_z(sg * ang).T + a
    return out


# ---------------------------------------------------------------- the shell
def offset_shell(V, F, lo, hi, ease_of_y, vox=VOX, split_below=None):
    """Iso-surface `ease_of_y(y)` off the body (unsigned distance) inside the box -> (P, F)."""
    from scipy.spatial import cKDTree
    from skimage.measure import marching_cubes
    tri = V[F]
    c = tri.mean(1)
    tri = tri[((c > lo - .08) & (c < hi + .08)).all(1)]
    area = np.linalg.norm(np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]), axis=1) / 2
    k = np.maximum(1, np.ceil(area / (vox * vox / 10))).astype(int)
    rng = np.random.default_rng(0)
    i = np.repeat(np.arange(len(tri)), k)
    r1, r2 = rng.random(len(i)), rng.random(len(i))
    sq = np.sqrt(r1)[:, None]
    pts = (1 - sq) * tri[i, 0] + sq * (1 - r2[:, None]) * tri[i, 1] + sq * r2[:, None] * tri[i, 2]
    fn = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
    nrm = (fn / np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-12))[i]
    ax = [np.arange(lo[d], hi[d] + vox, vox) for d in range(3)]
    G3 = np.stack(np.meshgrid(*ax, indexing="ij"), -1).reshape(-1, 3)
    emax = .06
    d, _ = cKDTree(pts).query(G3, workers=2, distance_upper_bound=emax * 2)
    d = np.minimum(d, emax * 2) - ease_of_y(G3[:, 1])
    if split_below is not None:
        # two leg tubes: a thin slot down the middle below the crotch, however close the thighs are
        slot = (G3[:, 1] < split_below) & (np.abs(G3[:, 0]) < SLOT)
        d[slot] = np.maximum(d[slot], SLOT - np.abs(G3[slot, 0]))
    Pm, Fm, _, _ = marching_cubes(d.reshape(len(ax[0]), len(ax[1]), len(ax[2])), 0.0, spacing=(vox, vox, vox))
    Pm = Pm + lo
    # unsigned distance has a second surface inside the body wherever it is thicker than twice the ease: keep the
    # outside one (on the side of the skin its nearest point faces)
    _, k = cKDTree(pts).query(Pm, k=8, workers=2)
    out = (((Pm[:, None] - pts[k]) * nrm[k]).sum(2) > 0).mean(1) > .5
    Fm = Fm[out[Fm].all(1)]
    return Pm, Fm


def _largest(P, F):
    import scipy.sparse as sp
    import scipy.sparse.csgraph as cg
    n = len(P)
    E = np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]])
    _, lab = cg.connected_components(sp.coo_matrix((np.ones(len(E)), (E[:, 0], E[:, 1])), (n, n)), directed=False)
    used = np.zeros(n, bool)
    used[F.ravel()] = True
    big = np.argmax(np.bincount(lab[used]))
    F = F[lab[F[:, 0]] == big]
    u, inv = np.unique(F, return_inverse=True)
    return P[u], inv.reshape(F.shape)


def clip(P, F, f):
    """Keep the part of a triangle mesh where f >= 0, cutting triangles exactly on f = 0 (new vertices shared along
    each cut edge), so every opening's rim lies on its cut: clean, manifold edges -> (P, F)."""
    P = [p for p in P]
    vals = list(f)
    key = {}

    def mid(i, j):
        k = (min(i, j), max(i, j))
        if k not in key:
            t = vals[i] / (vals[i] - vals[j])
            key[k] = len(P)
            P.append(P[i] + t * (P[j] - P[i]))
            vals.append(0.0)
        return key[k]
    out = []
    for tri in F:
        s_ = [vals[v] >= 0 for v in tri]
        n = sum(s_)
        if n == 3:
            out.append(list(tri))
        elif n == 0:
            continue
        else:
            poly = []
            for c in range(3):
                i, j = tri[c], tri[(c + 1) % 3]
                if s_[c]:
                    poly.append(i)
                if s_[c] != s_[(c + 1) % 3]:
                    poly.append(mid(i, j))
            for c in range(1, len(poly) - 1):
                out.append([poly[0], poly[c], poly[c + 1]])
    P = np.array(P)
    F = np.array(out, np.int64)
    u, inv = np.unique(F, return_inverse=True)
    return P[u], inv.reshape(F.shape)


def cut(spec, P, F, V, J, W, names, jp, Vbind=None):
    """Keep the garment's part of the shell, cut cleanly at its openings: hem / waist, crew neck, sleeves square to
    the upper arm, shorts' legs square to the thigh -> (P, F)."""
    from scipy.spatial import cKDTree
    hy = jp["Hips"][1]
    top, bottom = hy + spec.top, hy + spec.bottom
    f = P[:, 1] - bottom                                                # above the hem
    if spec.neck_dip:
        neck = top - spec.neck_dip * np.clip(P[:, 2] / .08, 0, 1) - .01 * np.clip(-P[:, 2] / .08, 0, 1)
    else:
        neck = np.full(len(P), top)
    f = np.minimum(f, neck - P[:, 1])                                   # below the neckline / waist
    if spec.collar:
        # a crew neck hugs the neck: round the neck's axis, NECK_RADIUS out (a level cut through the shoulders
        # opened a wide boat neck), dipping to the front
        nk = jp["Neck"]
        R = P[:, [0, 2]] - [nk[0], nk[2] + NECK_FORWARD]
        f = np.where(P[:, 1] > nk[1] - .10, np.minimum(f, np.linalg.norm(R, axis=1) - NECK_RADIUS), f)
    _, near = cKDTree(V).query(P)
    for side in "LR":
        limbs = []
        if spec.sleeve:
            limbs.append((ARM_BONES, "UpperArm", "Forearm", lambda L: spec.sleeve * L))
        if spec.leg_above_knee:
            if spec.knee_y:
                # level hems at a height (a standing player's shorts hang level), a little higher than asked:
                # the drape lets the legs sag a few centimetres
                on = _limb_weight(J, W, names, side, LEG_BONES)[near] > .5
                # level in the bind pose, not in the legs-apart pose the shell is built in
                yb = P[:, 1] + ((Vbind[near, 1] - V[near, 1]) if Vbind is not None else 0)
                f = np.where(on, np.minimum(f, yb - (spec.knee_y + spec.leg_above_knee + SAG)), f)
            else:
                limbs.append((LEG_BONES, "Thigh", "Shin", lambda L: L - spec.leg_above_knee))
        for bones, root, child, at_of in limbs:
            a, e = jp[side + root], jp[side + child]
            ax = (e - a) / np.linalg.norm(e - a)
            on = _limb_weight(J, W, names, side, bones)[near] > .5
            f = np.where(on, np.minimum(f, at_of(np.linalg.norm(e - a)) - (P - a) @ ax), f)
    P, F = clip(P, F, f)
    P, F = _largest(P, F)
    # pinholes (the shell pinches shut over the navel or a crease): closed with a fan
    extra = []
    for lp in T.boundary_loops(F):
        if len(lp) < 16:
            c = len(P) + len(extra)
            extra.append(P[np.array(lp)].mean(0))
            F = np.concatenate([F, np.array([[lp[i], lp[(i + 1) % len(lp)], c] for i in range(len(lp))])])
    if extra:
        P = np.concatenate([P, np.array(extra)])
    nb = T.neighbours(F, len(P))[0]
    rim = np.zeros(len(P), bool)
    for lp in T.boundary_loops(F):
        rim[np.array(lp)] = True
    return T.taubin(P, nb, rim, 6), F


def hang_straight(P, near, J, W, names, jp, crotch, bins=32):
    """Shorts' legs hang straight down from the widest point of the thigh, they don't taper in with the leg to the
    knee (a tapering hem gathered in like bloomers): per leg and per direction round it, the distance from the thigh
    axis never shrinks going down."""
    P = P.copy()
    for side in "LR":
        a, e = jp[side + "Thigh"], jp[side + "Shin"]
        ax = (e - a) / np.linalg.norm(e - a)
        on = (_limb_weight(J, W, names, side, LEG_BONES)[near] > .5) & (P[:, 1] < crotch)
        if on.sum() < 50:
            continue
        R = P[on] - a
        t = R @ ax
        radial = R - np.outer(t, ax)
        r = np.linalg.norm(radial, axis=1)
        u = np.cross(ax, [0, 0, 1.0]); u /= np.linalg.norm(u)
        v = np.cross(ax, u)
        ang = ((np.arctan2(radial @ v, radial @ u) + np.pi) / (2 * np.pi) * bins).astype(int) % bins
        order = np.argsort(t)
        best = np.zeros(bins)
        newr = r.copy()
        for i in order:                                  # down the leg: never closer to the axis than above
            b = ang[i]
            best[b] = max(best[b], r[i])
            newr[i] = best[b]
        scale = newr / np.maximum(r, 1e-9)
        P[np.nonzero(on)[0]] = a + np.outer(t, ax) + radial * scale[:, None]
    return P


# ---------------------------------------------------------------- drape
def drape(P, F, V, FB, frames=40, under=(), pin=None):
    """Blender cloth: the shell hangs on the posed body -> folds.  -> P"""
    import bpy

    def to_b(Q):
        return Q[:, [0, 2, 1]] * [1, -1, 1]

    def from_b(Q):
        return Q[:, [0, 2, 1]] * [1, 1, -1]

    bpy.ops.wm.read_factory_settings(use_empty=True)

    def obj(name, Q, Fs):
        me = bpy.data.meshes.new(name)
        me.from_pydata(to_b(Q).tolist(), [], np.asarray(Fs).tolist())
        me.update()
        o = bpy.data.objects.new(name, me)
        bpy.context.collection.objects.link(o)
        return o
    lo, hi = P.min(0) - .15, P.max(0) + .15
    c = V[FB].mean(1)
    body = obj("body", V, FB[((c > lo) & (c < hi)).all(1)])
    body.modifiers.new("col", "COLLISION")
    body.collision.thickness_outer = .004
    body.collision.cloth_friction = 8
    for i, (Q, FQ) in enumerate(under):                        # garments already made: this one hangs over them
        o = obj("under%d" % i, Q, FQ)
        o.modifiers.new("col", "COLLISION")
        o.collision.thickness_outer = .004
    cloth = obj("cloth", P, F)
    m = cloth.modifiers.new("cloth", "CLOTH")
    s = m.settings
    if pin is not None and pin.any():                              # held where it's worn (a waistband on the hips)
        g = cloth.vertex_groups.new(name="pin")
        g.add([int(i) for i in np.nonzero(pin)[0]], 1.0, "REPLACE")
        s.vertex_group_mass = "pin"
    s.quality, s.mass, s.air_damping = 8, .15, 10
    # match-shirt polyester: stretchy but springy - it hangs in a few soft folds, it doesn't crumple
    s.tension_stiffness, s.compression_stiffness = 40, 30         # it doesn't stretch under its own weight
    s.shear_stiffness, s.bending_stiffness = 8, 3.0
    m.collision_settings.use_self_collision = True
    m.collision_settings.distance_min = m.collision_settings.self_distance_min = .003
    sc = bpy.context.scene
    sc.frame_start, sc.frame_end = 1, frames
    m.point_cache.frame_end = frames
    for f in range(1, frames + 1):
        sc.frame_set(f)
    ev = cloth.evaluated_get(bpy.context.evaluated_depsgraph_get())
    return from_b(np.array([v.co for v in ev.data.vertices]))


def smooth_cloth(P, F, iters):
    """Taubin over the cloth (no shrinking), then each opening's rim smoothed along itself (no wavy hems)."""
    nb = T.neighbours(F, len(P))[0]
    P = T.taubin(P, nb, np.zeros(len(P), bool), iters)
    for lp in T.boundary_loops(F):
        lp = np.array(lp)
        Q = P[lp]
        c = Q.mean(0)
        r0 = np.linalg.norm(Q - c, axis=1).mean()
        for _ in range(iters):
            Q = .5 * Q + .25 * (np.roll(Q, 1, 0) + np.roll(Q, -1, 0))
        c = Q.mean(0)
        Q = c + (Q - c) * (r0 / max(np.linalg.norm(Q - c, axis=1).mean(), 1e-9))   # smoothing shrinks a loop: keep its size
        P[lp] = Q
    return P


# ---------------------------------------------------------------- into the game
def _bones(jp):
    pairs = (("Hips", "Spine"), ("Spine", "Chest"), ("Chest", "Neck"), ("Neck", "Head"))
    out = {a: (jp[a], jp[b]) for a, b in pairs}
    for s in "LR":
        for a, b in (("Clavicle", "UpperArm"), ("UpperArm", "Forearm"), ("UpperArmTwist", "Forearm"),
                     ("Forearm", "Hand"), ("Thigh", "Shin"), ("ThighTwist", "Shin"), ("Shin", "Foot")):
            out[s + a] = (jp[s + a], jp[s + b])
    return out


def restore_skin(body, V, J, W, names, bones=("UpperArm",)):
    """The game body with its skin put back on the limb parts in `bones` (the old kit's longer sleeves hid it, so
    the body had no faces there; a modern, shorter sleeve shows that hole): MakeHuman's own faces, UVs and weights,
    at the full body's positions (V, J, W from full_body).  -> tailor.Part"""
    from scipy.spatial import cKDTree
    from .capture_body import BodyModel
    bm = BodyModel()
    fuv = bm.fuv.reshape(-1, 2).copy()
    fuv[:, 1] = 1.0 - fuv[:, 1]                                    # glTF v
    d, corner = cKDTree(fuv).query(body.UV.astype(float))
    face_of = corner // 3
    bF = np.asarray(body.F)
    present = set(int(f) for f, g, h in face_of[bF] if f == g == h)
    lw = sum(_limb_weight(J, W, names, sd, bones) for sd in "LR")
    want = [f for f in range(len(bm.F)) if f not in present and (lw[bm.F[f]] > .5).all()]
    if not want:
        return body
    # reuse the body's vertex for a corner it already has (same MakeHuman vertex and UV), else a new one
    have = {}
    for i, c in enumerate(corner):
        have[(int(bm.F.reshape(-1)[c]), round(float(body.UV[i, 0]), 5), round(float(body.UV[i, 1]), 5))] = i
    Vn, UVn, Jn, Wn = [body.V], [body.UV], [body.J], [body.W]
    nxt = len(body.V)
    newF = []
    extra_v, extra_uv, extra_j, extra_w = [], [], [], []
    for f in want:
        tri = []
        for k in range(3):
            mv = int(bm.F[f, k])
            uv = fuv[f * 3 + k]
            key = (mv, round(float(uv[0]), 5), round(float(uv[1]), 5))
            if key not in have:
                have[key] = nxt
                nxt += 1
                extra_v.append(V[mv]); extra_uv.append(uv); extra_j.append(J[mv]); extra_w.append(W[mv])
            tri.append(have[key])
        newF.append(tri)
    if extra_v:
        Vn.append(np.array(extra_v, np.float32)); UVn.append(np.array(extra_uv, np.float32))
        Jn.append(np.array(extra_j, body.J.dtype)); Wn.append(np.array(extra_w, np.float32))
    Vn, UVn, Jn, Wn = (np.concatenate(a) for a in (Vn, UVn, Jn, Wn))
    Fn = np.concatenate([bF, np.array(newF, bF.dtype)])
    # same winding as the body's own faces
    N = T.vertex_normals(Vn.astype(float), Fn)
    Nn = body.N.astype(float)
    Nn = np.concatenate([Nn, N[len(body.V):]]) if len(Vn) > len(body.V) else Nn
    return T.Part(body.name, Vn.astype(np.float32), Nn.astype(np.float32), UVn, Jn, Wn.astype(np.float32), Fn,
                  material=body.material, C=body.C, extras=dict(body.extras or {}))


# triangles per garment in the game (the old kit: shirt 3812, shorts 1396; a player's LOD0 budget is ~43k)
GAME_TRIS = {"jersey": 4000, "shorts": 2900}
# LOD1 / LOD2 triangles, as the old meshes (the broadcast and close shots' budgets are measured on these)
LOD_TRIS = {"body": (7735, 3999), "jersey": (1902, 1332), "shorts": (698, 570)}
LOD_DEFAULT = (.5, .3)
HEM_KEEP = .012                            # m from an opening kept at full detail in LOD0


def drop_lips(p):
    """The garment without its turned-in hems (the ring of faces on each opening): nobody sees inside a hem at
    LOD1/LOD2 distances, and the lip's locked edge kept the coarse levels from simplifying."""
    Fw = T.weld(p.V)[np.asarray(p.F)]
    edge = np.zeros(len(p.V), bool)
    for lp in T.boundary_loops(Fw):
        edge[np.array(lp)] = True
    canon = T.weld(p.V)
    on_edge = edge[canon]
    F = np.asarray(p.F)
    keep = ~on_edge[F].any(1)
    used = np.unique(F[keep])
    remap = -np.ones(len(p.V), np.int64)
    remap[used] = np.arange(len(used))
    q = T.Part(p.name, p.V[used], p.N[used], p.UV[used], p.J[used], p.W[used], remap[F[keep]], material=p.material,
               UV2=p.UV2[used] if p.UV2 is not None else None)
    return q


def game_parts(parts, log=print):
    """{name: LOD0 Part} -> {name: Part, name_lod1: Part, name_lod2: Part}, simplified for the game."""
    from . import skinlod as SL
    out = {}
    from scipy.spatial import cKDTree
    for name, p in parts.items():
        r = min(1.0, GAME_TRIS.get(name, len(p.F)) / max(len(p.F), 1))
        keep = None
        if name != "body":
            # the hems: the turned-in lip and the fold at the rim stay at full detail (no saw-tooth edges)
            Fw = T.weld(p.V)[np.asarray(p.F)]
            rim = np.concatenate([np.array(lp) for lp in T.boundary_loops(Fw)] or [np.zeros(0, int)])
            if len(rim):
                keep = cKDTree(p.V[rim]).query(p.V)[0] < HEM_KEEP
        p0 = SL.simplify(p, r, keep=keep) if r < 1 else p
        p0.name = p.name
        out[name] = p0
        base = drop_lips(p0) if name != "body" else p0
        for k in (1, 2):
            sh = (LOD_TRIS[name][k - 1] / max(len(base.F), 1)) if name in LOD_TRIS else LOD_DEFAULT[k - 1]
            q = SL.simplify(base, min(sh, 1.0), keep=None, max_angle=60.0)
            q.name = "%s_lod%d" % (p.name, k)
            out["%s_lod%d" % (name, k)] = q
        log("  %s: %d -> %s" % (p.name, len(p.F), " / ".join(str(len(out[n].F)) for n in (name, name + "_lod1", name + "_lod2"))))
    # simplifying and smoothing each garment on its own can bring the waistband a few mm through the shirt: the shirt
    # is kept just outside the shorts at every level
    for k in ("", "_lod1", "_lod2"):
        je, sh = out.get("jersey" + k), out.get("shorts" + k)
        if je is not None and sh is not None:
            sh.V = tuck_waistband(sh.V)
            nb = T.neighbours(np.asarray(je.F), len(je.V))[0]
            for _ in range(2):                     # a second pass catches what the spread-out first push left
                je.V = T.clear_body(je.V.astype(float), je.N.astype(float), nb, sh, OVER_SHORTS).astype(np.float32)
    return out


def tuck_waistband(V, band=.025, depth=.009):
    """The shorts' top `band` drawn `depth` in towards the body's axis (it sits under the shirt; its turned-in rim
    stood a few mm proud of the shirt's hem)."""
    V = V.astype(np.float32).copy()
    top = float(V[:, 1].max())
    w = np.clip((V[:, 1] - (top - band)) / band, 0, 1)
    r = V[:, [0, 2]] - [0, .02]
    rn = np.maximum(np.linalg.norm(r, axis=1, keepdims=True), 1e-6)
    V[:, [0, 2]] -= (r / rn) * (depth * w)[:, None]
    return V


OVER_SHORTS = .004                         # m the shirt stays outside the shorts


NECK_RADIUS = .085      # m from the neck's axis to a crew neckline
NECK_FORWARD = .015     # the neckline's centre a little in front of the neck joint
SAG = .0               # m the shorts' legs drop in the drape (the waistband is pinned)
SLOT = .008             # m half-width of the slot between the shorts' legs


def crotch_y(jp):
    """Height of the crotch, from the hip joints (MakeHuman's sits ~6 cm under them; the middle line of the body is
    no guide: muscular thighs touch it all the way to the knees)."""
    return float(min(jp["LThigh"][1], jp["RThigh"][1])) - CROTCH_UNDER_THIGH


CROTCH_UNDER_THIGH = .06


COVER = .06            # the sleeve this far (share of the upper arm) past the body's hidden skin


def hidden_reach(body, jp):
    """How far down the limbs the game body has no skin (it was under the old kit): {"UpperArm": share of the upper
    arm, "Thigh": share of the thigh, "Thigh_above_knee": m above the knee}."""
    Fw = T.weld(body.V)[np.asarray(body.F)]
    out = {}
    for lp in T.boundary_loops(Fw):
        lp = np.array(lp)
        if len(lp) < 8:
            continue
        c = body.V[lp].mean(0)
        sd = "L" if c[0] < 0 else "R"
        for root, child in (("UpperArm", "Forearm"), ("Thigh", "Shin")):
            a, e = jp[sd + root], jp[sd + child]
            L = np.linalg.norm(e - a)
            ax = (e - a) / L
            t = (body.V[lp] - a) @ ax
            r = np.linalg.norm((body.V[lp] - a) - np.outer(t, ax), axis=1)
            if (t > 0).all() and (t < L).all() and np.median(r) < .11:
                out[root] = max(out.get(root, 0), float(t.max() / L))
                if root == "Thigh":
                    out["Thigh_above_knee"] = min(out.get("Thigh_above_knee", 9), float(L - t.max()))
    return out


def finish(spec, P, F, Vb, Jb, Wb, names, jp, material="", arms=True, legs=True, src=None, crotch=None):
    """Draped (posed) cloth -> tailor.Part in the bind pose, with collar, turned hems and atlas UVs."""
    from scipy.spatial import cKDTree
    src = np.arange(len(Vb)) if src is None else src           # skin weights only from what the garment covers
    _, nn = cKDTree(Vb[src]).query(P)
    nn = src[nn]
    J, W = Jb[nn].copy(), Wb[nn].copy()
    nb = T.neighbours(F, len(P))[0]
    J, W = T.smooth_weights(J, W, nb, 6)
    P = pose(P, J, W, names, jp, inverse=True, arms=arms, legs=legs)
    N = T.vertex_normals(P, F)
    if spec.collar:
        neck = max((np.array(lp) for lp in T.boundary_loops(F)), key=lambda lp: P[lp, 1].mean())
        k = len(neck)
        out = P[neck] - P[neck].mean(0)
        out[:, 1] = 0
        out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-9)
        ring = P[neck] + [0, spec.collar, 0] - out * spec.collar * .3
        b0 = len(P)
        P = np.concatenate([P, ring])
        N = np.concatenate([N, out])
        J = np.concatenate([J, J[neck]])
        W = np.concatenate([W, W[neck]])
        a, b = neck, np.roll(neck, -1)
        ia, ib = b0 + np.arange(k), b0 + np.roll(np.arange(k), -1)
        F = np.concatenate([F, np.stack([a, b, ib], 1), np.stack([a, ib, ia], 1)])
    loops = [np.array(lp) for lp in T.boundary_loops(F)]
    n_core = len(P)
    V2, N2, F2, J2, W2, lipsrc = T._add_lips(P, N, F, J, W, loops, spec.lip)
    part = T.Part(spec.name, V2.astype(np.float32), N2.astype(np.float32), np.zeros((len(V2), 2)), J2,
                  W2.astype(np.float32), F2, material=material, extras={"n_core": n_core, "lip_src": lipsrc})
    return T.unwrap(part, _bones(jp), names)


def build(glb, prefix, build_glb, specs=None, log=print):
    """-> {garment name: tailor.Part} for one identity, made fresh from its body."""
    names, jp = joints(glb)
    V, F, J, W = full_body(glb, prefix, build_glb)
    old = T.read_parts(glb, prefix)
    out = {}
    if "body" in old:                       # skin back where the old, longer sleeves hid it
        out["body"] = restore_skin(old["body"], V, J, W, names)
    for spec in specs or soccer_specs():
        # the game body has no skin where the old kit covered it: the new kit must still cover that
        if spec.leg_above_knee and "socks" in old:
            # the knee as the rest of the squad's checks see it: just over the socks' tops (test_clean_squad)
            spec = Spec(**{**spec.__dict__, "knee_y": float(old["socks"].V[:, 1].max()) + .03})
        Vp = pose(V, J, W, names, jp, arms=spec.pose_arms, legs=spec.pose_legs)
        jpp = posed_joints(jp, arms=spec.pose_arms, legs=spec.pose_legs)
        hy = jp["Hips"][1]
        ys = np.array([hy + e[0] for e in spec.ease])
        es = np.array([e[1] for e in spec.ease])
        order = np.argsort(ys)

        def ease_of_y(y, ys=ys[order], es=es[order]):
            return np.interp(y, ys, es)
        lo = np.array([Vp[:, 0].min() - .08, hy + spec.bottom - .12, Vp[:, 2].min() - .08])
        hi = np.array([Vp[:, 0].max() + .08, hy + spec.top + .06, Vp[:, 2].max() + .08])
        # the shell wraps only what the garment covers: arms hanging by the hips are not part of the shorts
        Fsrc = F
        if not spec.sleeve:
            arm = (_limb_weight(J, W, names, "L", ARM_BONES) + _limb_weight(J, W, names, "R", ARM_BONES)) > .5
            Fsrc = F[~arm[F].any(1)]
        crotch = crotch_y(jp) if spec.leg_above_knee else None
        P, Fs = offset_shell(Vp, Fsrc, lo, hi, ease_of_y)
        P, Fs = cut(spec, P, Fs, Vp, J, W, names, jpp, Vbind=V)
        if spec.leg_above_knee:
            from scipy.spatial import cKDTree
            P = hang_straight(P, cKDTree(Vp).query(P)[1], J, W, names, jpp, crotch)
            P = T.taubin(P, T.neighbours(Fs, len(P))[0], np.zeros(len(P), bool), 8)
        # what is already made hangs underneath, in the bind pose of the limbs this garment leaves alone
        under = [(q.V.astype(float), np.asarray(q.F)) for n_, q in out.items() if n_ != "body"]
        pin = P[:, 1] > hy + spec.top - .03 if not spec.sleeve else None    # the shorts hang from their waistband
        P = drape(P, Fs, Vp, Fsrc, spec.drape_frames, under, pin)
        P = smooth_cloth(P, Fs, spec.smooth)
        part = finish(spec, P, Fs, Vp, J, W, names, jp, material=old[spec.name].material if spec.name in old else "",
                      arms=spec.pose_arms, legs=spec.pose_legs, src=np.unique(Fsrc), crotch=crotch)
        part.name = old[spec.name].name if spec.name in old else prefix + spec.name
        log("%s%s: %d verts, %d tris (was %d)" % (prefix, spec.name, len(part.V), len(part.F),
                                                  len(old[spec.name].F) if spec.name in old else 0))
        out[spec.name] = part
    return out
