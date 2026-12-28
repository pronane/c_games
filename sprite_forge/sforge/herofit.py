"""Fit a generated, auto-rigged hero (Meshy, mixamo joint names) onto a game's own skeleton.

A generated hero is one 120k-triangle mesh with its kit painted into a single texture and an auto-rig no game clip
was made for.  This turns it into what a sport renderer needs, without touching the game's skeleton or clips:

    hero    = load_hero("rigged.glb")            # welded mesh, colours, weights, joints
    regions = split_regions(hero)                # skin / jersey / shorts / socks / boots, cut on clean lines
    parts   = [reduce_region(hero, r, tris) ...] # quadric decimation, shared borders locked so nothing cracks
    pose    = Conform(hero, bind)                # per-limb rotation + length match to the game's bind pose
    joints  = detail_skeleton(bind, fingers, n)  # collarbones, twist, elbows, knees, hips, toes and fingers
    skin    = bake_skin(hero, parts, res)        # skin, hair and boots re-baked into one compact texture

Kit parts carry UVs in the shared kit-sheet layout, so the game recolours them per team.  Trim (collar, cuffs, sock
tops) follows the distance to the garment edge, so it stays a straight line at any triangle count.
"""
from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree

from . import gamemesh as GM
from . import gltfread as GR
from .bindconform import minrot

SKIN, JERSEY, SHORTS, SOCKS, BOOTS = range(5)
REGION_NAMES = ("skin", "jersey", "shorts", "socks", "boots")


@dataclass
class Hero:
    V: np.ndarray          # welded positions, metres, y up, facing +z
    N: np.ndarray
    F: np.ndarray
    RGB: np.ndarray        # base colour per vertex, 0..1
    W: np.ndarray          # dense weights over `bones`
    bones: list
    heads: dict            # bone -> position
    tri_uv: np.ndarray     # (m,3,2) original UVs per corner
    image: np.ndarray      # base colour texture, RGB uint8


def load_hero(path) -> Hero:
    gl, bufs = GR.read(path)[:2]
    acc = lambda i: np.asarray(GR.accessor(gl, bufs, i))  # noqa: E731
    p = gl["meshes"][0]["primitives"][0]
    at = p["attributes"]
    P, UV = acc(at["POSITION"]).astype(float), acc(at["TEXCOORD_0"]).astype(float)
    J, W = acc(at["JOINTS_0"]).astype(int), acc(at["WEIGHTS_0"]).astype(float)
    F = acc(p["indices"]).reshape(-1, 3).astype(np.int64)
    skin = gl["skins"][0]
    ibm = acc(skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
    names = [gl["nodes"][k]["name"].split(":")[-1] for k in skin["joints"]]
    heads = {n: np.linalg.inv(m)[:3, 3] for n, m in zip(names, ibm)}
    mat = gl["materials"][p["material"]]["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    im = gl["images"][gl["textures"][mat]["source"]]
    bv = gl["bufferViews"][im["bufferView"]]
    raw = bytes(bufs[bv["buffer"]][bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]])
    img = cv2.cvtColor(cv2.imdecode(np.frombuffer(raw, np.uint8), cv2.IMREAD_COLOR), cv2.COLOR_BGR2RGB)
    _, first, inv = np.unique(np.round(P, 6), axis=0, return_index=True, return_inverse=True)
    inv = inv.ravel()
    dense = np.zeros((len(P), len(names)))
    np.add.at(dense, (np.repeat(np.arange(len(P)), J.shape[1]), J.ravel()), W.ravel())
    G = inv[F]
    ok = (G[:, 0] != G[:, 1]) & (G[:, 1] != G[:, 2]) & (G[:, 0] != G[:, 2])
    V, F2, tuv = P[first], G[ok], UV[F[ok]]
    dense = dense[first]
    dense /= np.maximum(dense.sum(1, keepdims=True), 1e-9)
    small = cv2.GaussianBlur(img, (0, 0), 3)
    return Hero(V, GM.vertex_normals(V, F2), F2, sample(small, UV[first]), dense, names, heads, tuv, img)


def sample(img, uv):
    h, w = img.shape[:2]
    m = ((uv % 1.0) * [w, h] - 0.5).astype(np.float32)
    flat = m.reshape(-1, 1, 2)
    out = [cv2.remap(img, flat[i:i + 30000, :, 0], flat[i:i + 30000, :, 1], cv2.INTER_LINEAR, borderMode=cv2.BORDER_WRAP)
           for i in range(0, len(flat), 30000)]
    return np.concatenate(out).reshape(len(flat), 3) / 255.0


# ------------------------------------------------------------------ regions
def _smooth(F, n, x, it):
    e = np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]])
    e = np.concatenate([e, e[:, ::-1]])
    A = coo_matrix((np.ones(len(e)), (e[:, 0], e[:, 1])), (n, n)).tocsr()
    A.data[:] = 1.0
    deg = np.maximum(np.asarray(A.sum(1)).ravel(), 1)
    if x.ndim == 2:
        deg = deg[:, None]
    for _ in range(it):
        x = 0.4 * x + 0.6 * (A @ x) / deg
    return x


def _cut(st, f, faces):
    """Split `faces` (mask) of the state where the per-vertex field f crosses zero; returns the new (state, field)."""
    f = np.where(np.abs(f) < 1e-6, 1e-6, f)
    F = st["F"]
    pos = f[F] > 0
    cross = faces & (pos.any(1)) & (~pos.all(1))
    keep = ~cross
    new_edges, extra = {}, []
    out, src, tuv = [], [], []
    base = len(f)

    def mid(a, b, ua, ub):
        k = (a, b) if a < b else (b, a)
        t = f[a] / (f[a] - f[b])
        if k not in new_edges:
            new_edges[k] = base + len(extra)
            extra.append((a, b, t))
        return new_edges[k], ua + t * (ub - ua)

    for i in np.nonzero(cross)[0]:
        tri, uv, s = F[i], st["TUV"][i], pos[i]
        odd = next(k for k in range(3) if s[k] != s[(k + 1) % 3] and s[k] != s[(k + 2) % 3])
        a, b, c = tri[odd], tri[(odd + 1) % 3], tri[(odd + 2) % 3]
        ua, ub, uc = uv[odd], uv[(odd + 1) % 3], uv[(odd + 2) % 3]
        ab, uab = mid(a, b, ua, ub)
        ac, uac = mid(a, c, ua, uc)
        out += [(a, ab, ac), (ab, b, c), (ab, c, ac)]
        tuv += [(ua, uab, uac), (uab, ub, uc), (uab, uc, uac)]
        src += [i] * 3
    res = dict(st)
    if not out:
        return res, f
    ea = np.array([(a, b) for a, b, _ in extra])
    t = np.array([x[2] for x in extra])[:, None]
    lerp = lambda X: np.concatenate([X, X[ea[:, 0]] * (1 - t) + X[ea[:, 1]] * t])  # noqa: E731
    for k in ("V", "N", "RGB", "W"):
        res[k] = lerp(st[k])
    for k in st.get("fields", ()):
        res[k] = lerp(st[k][:, None])[:, 0]
    res["F"] = np.concatenate([F[keep], np.array(out, np.int64)])
    res["TUV"] = np.concatenate([st["TUV"][keep], np.array(tuv)])
    res["L"] = np.concatenate([st["L"][keep], st["L"][np.array(src)]])
    return res, np.concatenate([f, np.zeros(len(extra))])


def _side(F, f):
    """Which side of the field a face is on (cut vertices sit at exactly zero)."""
    v = f[F]
    return v[np.arange(len(F)), np.abs(v).argmax(1)] > 0


def _tidy(F, lab, n, min_faces=400):
    """Faces in small islands take the label around them."""
    for _ in range(4):
        changed = False
        e = np.sort(np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]]), 1)
        fid = np.tile(np.arange(len(F)), 3)
        key = e[:, 0] * n + e[:, 1]
        o = np.argsort(key, kind="stable")
        key, fid = key[o], fid[o]
        m = key[1:] == key[:-1]
        a, b = fid[:-1][m], fid[1:][m]
        same = lab[a] == lab[b]
        k, comp = connected_components(coo_matrix((np.ones(same.sum()), (a[same], b[same])), (len(F), len(F))), directed=False)
        size = np.bincount(comp, minlength=k)
        ca, cb = comp[a[~same]], comp[b[~same]]
        new = lab.copy()
        rep = np.zeros(k, int)
        rep[comp] = lab
        for c in np.nonzero(size < min_faces)[0]:
            nb = np.concatenate([cb[ca == c], ca[cb == c]])
            nb = nb[size[nb] > size[c]]
            if len(nb):
                new[comp == c] = np.bincount(rep[nb]).argmax()
                changed = True
        lab = new
        if not changed:
            break
    return lab


def split_regions(h: Hero, wear=None):
    """Label every face skin / jersey / shorts / socks / boots, cut along smooth lines.

    wear: kit the generated picture left out though the shape has it (a sleeve painted as bare arm, socks that stop at the
    ankle): {"sleeve": how far down the upper arm, 0 to 1, "sock_top": metres off the ground, "waist": where the jersey meets
    shorts of the same colour, metres, "trim": how strong a cream may be and still be trim, not skin (0.30)}.  Kept in the
    hero's prompts.json as identity.wear."""
    wear = wear or {}
    n = len(h.V)
    r, g, b = h.RGB.T
    y = h.V[:, 1]
    mx, mn = h.RGB.max(1), h.RGB.min(1)
    warm = (r - b) - 0.07 - 0.16 * mx                         # skin is warm; cream trim, cool kit and black boots are not
    skinny = np.clip(warm / 0.08, -1, 1)
    skinny[(mx < 0.16)] = -1
    cream = (mx > 0.62) & ((mx - mn) / np.maximum(mx, 1e-6) < wear.get("trim", 0.30)) & (h.V[:, 1] < h.heads["Neck"][1] + 0.03)
    skinny[cream] = -1
    wb = {k: h.W[:, h.bones.index(k)] for k in h.bones}
    hand = sum(wb[k] for k in wb if "Hand" in k or "ForeArm" in k)
    head = sum(wb[k] for k in wb if k in ("Head", "HeadTop_End", "headfront"))
    neck_y = h.heads["Neck"][1]
    skinny[(hand > 0.7) | ((head > 0.5) & (y > neck_y + 0.02))] = 1
    skinny[y < 0.13] = -1
    teal_leg = (y < 0.57) & (((g + b) / 2 - r > 0.12) | cream)          # a cream band inside a sock is still sock
    for side in (h.V[:, 0] > 0, h.V[:, 0] <= 0):
        if (teal_leg & side).sum() > 50:
            skinny[side & (y < np.percentile(y[teal_leg & side], 99))] = -1
    hip = h.heads["Hips"][1]
    torso = (hand < 0.3) & (y > hip - 0.25) & (y < neck_y - 0.10) & (np.abs(h.V[:, 0]) < 0.17)
    skinny[torso] = -1
    rgb = h.RGB
    if wear:
        rgb = rgb.copy()
        cloth = np.median(rgb[torso & (y > hip + 0.15)], 0)
        made = np.zeros(n, bool)
        if wear.get("sleeve"):
            for S in ("Left", "Right"):
                a, e = h.heads[S + "Arm"], h.heads[S + "ForeArm"]
                along = (h.V - a) @ (e - a) / ((e - a) @ (e - a))
                mine = (np.sign(h.V[:, 0]) == np.sign(a[0])) & (np.abs(h.V[:, 0]) > 0.11) & (y > hip)
                arm = mine & (wb[S + "Arm"] + wb[S + "ForeArm"] > 0.5) & (along > 0)
                skinny[arm] = np.clip((along[arm] - wear["sleeve"]) / 0.05, -1, 1)
                body = mine & ~arm & (hand < 0.3) & (y < a[1] + 0.12)        # the shoulder and the side under the arm
                skinny[body] = -1
                made |= (arm & (along < wear["sleeve"] + 0.1)) | (body & (y > a[1] - 0.22))
        if wear.get("sock_top"):
            leg = (y < 0.62) & (y > 0.13) & (hand < 0.3)
            skinny[leg] = np.clip((y[leg] - wear["sock_top"]) / 0.02, -1, 1)
            made |= leg & (y < wear["sock_top"] + 0.03)
        rgb[made] = cloth                                     # no folds in the picture there: shade it evenly
    f_skin = _smooth(h.F, n, skinny, 14)
    teal = _smooth(h.F, n, np.clip(((g + b) / 2 - r - 0.10) / 0.08, -1, 1), 20)
    if wear.get("waist"):
        teal = np.clip((y - wear["waist"]) / 0.02, -1, 1)
    waist = np.where(y > hip + 0.09, 1.0, np.where(y < hip - 0.12, -1.0, teal))
    waist = _smooth(h.F, n, waist, 20)
    boot = _smooth(h.F, n, np.clip((0.145 - y) / 0.03, -1, 1), 6)
    st = {"V": h.V, "N": h.N, "RGB": rgb, "W": h.W, "F": h.F, "TUV": h.tri_uv, "L": np.zeros(len(h.F), int),
          "waist": waist, "boot": boot, "fields": ("waist", "boot")}
    st, f = _cut(st, f_skin, np.ones(len(st["F"]), bool))
    kit = _tidy(st["F"], (~_side(st["F"], f)).astype(int), len(st["V"]))
    st["L"] = kit
    upper = st["V"][st["F"]][:, :, 1].mean(1) > 0.66
    st["L"] = np.where(kit == 1, np.where(upper, 10, 20), 0)
    st, f = _cut(st, st["waist"], st["L"] == 10)
    s = _side(st["F"], f)
    st["L"] = np.where(st["L"] == 10, np.where(s, JERSEY, SHORTS), st["L"])
    st, f = _cut(st, st["boot"], st["L"] == 20)
    s = _side(st["F"], f)
    st["L"] = np.where(st["L"] == 20, np.where(s, BOOTS, SOCKS), st["L"])
    st["L"] = _tidy(st["F"], st["L"], len(st["V"]), 150)
    return st


# ------------------------------------------------------------------ reduction
@dataclass
class Part:
    region: int
    V: np.ndarray
    N: np.ndarray
    F: np.ndarray
    W: np.ndarray
    RGB: np.ndarray
    edge: np.ndarray        # distance to the garment's skin border (kit parts)
    UV: np.ndarray = None


def _sub(F):
    u, inv = np.unique(F, return_inverse=True)
    return u, inv.reshape(-1, 3)


def reduce_region(st, region, tris, head_share=None):
    """Decimate one region; every open border is locked, so neighbouring regions still meet exactly."""
    sel = st["L"] == region
    u, F = _sub(st["F"][sel])
    V = st["V"][u]
    _, comp = connected_components(coo_matrix((np.ones(len(F) * 2), (np.r_[F[:, 0], F[:, 1]], np.r_[F[:, 1], F[:, 2]])),
                                              (len(V), len(V))), directed=False)
    fc = comp[F[:, 0]]
    cnt = np.bincount(fc)
    outV, outF, base = [], [], 0
    big = [c for c in np.argsort(-cnt) if cnt[c] >= 40]
    share = {c: cnt[c] / cnt[big].sum() for c in big}
    if head_share and len(big) > 1:                           # the face gets the lion's share of the skin budget
        top = max(big, key=lambda c: V[comp == c][:, 1].mean())
        rest = sum(share[c] for c in big if c != top)
        share = {c: head_share if c == top else share[c] / rest * (1 - head_share) for c in big}
    for c in big:
        uu, ff = _sub(F[fc == c])
        m = GM.decimate(GM.GameMesh(V[uu], ff), max(60, int(tris * share[c])), aggressiveness=5)
        outV.append(m.V)
        outF.append(m.F + base)
        base += len(m.V)
    P, F = np.concatenate(outV), np.concatenate(outF)
    _, nn = cKDTree(V).query(P)
    src = u[nn]
    # distance to where this garment meets bare skin
    sk = np.unique(st["F"][st["L"] == SKIN])
    rim = np.intersect1d(sk, u)
    edge = cKDTree(st["V"][rim]).query(P)[0] if len(rim) else np.full(len(P), 1.0)
    # soften the normals a little: small creases of the dense mesh look like dents on this many triangles
    N = _smooth(F, len(P), 0.5 * st["N"][src] + 0.5 * GM.vertex_normals(P, F), 0 if region == SKIN else 2)
    N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)
    return Part(region, P, N, F, st["W"][src], st["RGB"][src], edge)


# ------------------------------------------------------------------ kit sheet UVs
def kit_uv(p: Part, centre_z=0.0):
    """Kit-sheet layout shared by the GAA games: jersey v .05-.49 (trim above it), shorts v .55-.80 with side stripes
    at u .25, socks v .85-1 with hoops at the top.  The angle is mirrored front to back, so there is no seam."""
    ang = np.abs(np.arctan2(p.V[:, 0], p.V[:, 2] - centre_z)) / np.pi
    d = p.edge
    if p.region == JERSEY:
        return np.stack([0.15 + 0.70 * ang, np.clip(0.05 + (d - 0.016) * 0.9, 0.012, 0.47)], 1)
    if p.region == SHORTS:
        return np.stack([0.5 * ang, np.clip(0.80 - (d - 0.008) * 0.5, 0.57, 0.83)], 1)
    return np.stack([0.15 + 0.70 * ang, np.clip(0.83 + d * 0.9, 0.83, 0.985)], 1)


def kit_shade(p: Part):
    """Fold shading from the generated texture, as a grey vertex colour around 1."""
    lum = p.RGB @ [0.3, 0.59, 0.11]
    ref = np.median(lum)
    s = _smooth(p.F, len(p.V), np.clip(lum / max(ref, 1e-3), 0.6, 1.2), 1)
    return np.clip(0.55 + 0.45 * s, 0.80, 1.0)


# ------------------------------------------------------------------ pose
class Conform:
    """Move the hero's limbs onto a game bind pose: rotate each limb to the bind direction and match its length."""

    def __init__(self, h: Hero, st, bind, natural_neck=False):
        V, H = h.V, h.heads
        self.bones = h.bones
        self.M = {}
        shift = lambda a, b: (np.eye(3), a, b)  # noqa: E731
        mid = (H["LeftUpLeg"] + H["RightUpLeg"]) / 2
        tm = (bind["L_thigh"] + bind["R_thigh"]) / 2
        body = shift(mid, tm)
        for b in ("Hips", "Spine", "Spine1", "Spine2", "LeftShoulder", "RightShoulder"):
            self.M[b] = body
        self.M["Neck"] = shift(H["Neck"], bind["neck"])
        for b in ("Head", "HeadTop_End", "headfront"):
            self.M[b] = shift(H["Head"], bind["head"])
        if natural_neck:
            # The game's shoulders can sit lower than the hero's and its head joint higher.  Taking the head to that joint
            # makes up the difference in neck, so move neck and head with the chest and shoulders instead.
            arms = np.mean([bind[s + "_arm"][1] - H[S + "Arm"][1] for s, S in (("L", "Left"), ("R", "Right"))])
            move = np.array([tm[0] - mid[0], (arms + tm[1] - mid[1]) / 2, tm[2] - mid[2]])
            for b in ("Neck", "Head", "HeadTop_End", "headfront"):
                self.M[b] = shift(H["Neck"], H["Neck"] + move)
        for s, S in (("L", "Left"), ("R", "Right")):
            sgn = 1 if s == "L" else -1
            a, e, w = H[S + "Arm"], H[S + "ForeArm"], H[S + "Hand"]
            self.M[S + "Arm"] = self._limb(a, e, bind[s + "_arm"], bind[s + "_fore"])
            self.M[S + "ForeArm"] = self._limb(e, w, bind[s + "_fore"], bind[s + "_hand"])
            tip = H[S + "HandMiddle4"]
            d = bind[s + "_hand"] - bind[s + "_fore"]
            hand = (minrot(tip - w, d), w, bind[s + "_hand"])
            self.M[S + "Hand"] = self.M[S + "HandMiddle4"] = hand
            # auto-rigs put the knee and ankle high; use the anatomical heights the game skeleton uses
            hip, knee, ank = H[S + "UpLeg"], H[S + "Leg"], H[S + "Foot"]
            at = lambda yy: knee + (ank - knee) * (yy - knee[1]) / (ank[1] - knee[1])  # noqa: E731
            k2 = at(bind[s + "_shin"][1])
            near = (np.sign(V[:, 0]) == sgn) & (np.abs(V[:, 1] - 0.10) < 0.012)
            a2 = np.array([V[near, 0].mean(), bind[s + "_foot"][1], V[near, 2].mean()])
            self.M[S + "UpLeg"] = self._limb(hip, k2, bind[s + "_thigh"], bind[s + "_shin"])
            self.M[S + "Leg"] = self._limb(k2, a2, bind[s + "_shin"], bind[s + "_foot"])
            toe = (H[S + "Toe_End"] - H[S + "Foot"]) * [1, 0, 1]
            foot = (minrot(toe, np.array([0.12 * sgn, 0, 1.0])), a2, bind[s + "_foot"])
            for b in ("Foot", "ToeBase", "Toe_End"):
                self.M[S + b] = foot

    @staticmethod
    def _limb(a, b, ta, tb):
        d = (b - a) / np.linalg.norm(b - a)
        k = np.linalg.norm(tb - ta) / np.linalg.norm(b - a)
        return minrot(b - a, tb - ta) @ (np.eye(3) + (k - 1) * np.outer(d, d)), a, ta

    def __call__(self, V, N, W):
        P, Q = np.zeros_like(V), np.zeros_like(N)
        for i, b in enumerate(self.bones):
            w = W[:, i:i + 1]
            A, a, t = self.M[b]
            P += w * ((V - a) @ A.T + t)
            Q += w * (N @ np.linalg.inv(A))
        return P, Q / np.maximum(np.linalg.norm(Q, axis=1, keepdims=True), 1e-9)


def seat_grip(V, in_hand, wrist, arm_dir, palm_hint, rho=0.027, turn_deg=25.0):
    """Turn and shift a posed open hand so a stick along `arm_dir` through `wrist` lies in the palm.
    -> (V, palm normal).  The fingers close at run time, on the finger joints."""
    d = arm_dir / np.linalg.norm(arm_dir)
    n = palm_normal(V, in_hand, wrist, d, palm_hint)
    a = (V - wrist) @ d
    m = in_hand & (a > -0.02)
    ang = np.radians(turn_deg) * np.clip(a / 0.05, 0, 1)
    K = np.array([[0, -n[2], n[1]], [n[2], 0, -n[0]], [-n[1], n[0], 0]])
    X = V - wrist
    X = X + np.sin(ang)[:, None] * (X @ K.T) + (1 - np.cos(ang))[:, None] * (X @ (K @ K).T)
    P = V.copy()
    P[m] = (wrist + X - n * rho * np.clip((a + 0.02) / 0.05, 0, 1)[:, None])[m]
    return P, n


def palm_normal(V, in_hand, wrist, d, hint):
    R = V - wrist
    a = R @ d
    q = R[in_hand & (a > 0.02) & (a < 0.08)]
    q = q - q.mean(0)
    q = q - np.outer(q @ d, d)
    n = np.linalg.svd(q, full_matrices=False)[2][1]
    n = n - d * (n @ d)
    n /= np.linalg.norm(n)
    return n if n @ hint > 0 else -n


# ------------------------------------------------------------------ detailed skeleton
def find_fingers(V, F, in_hand, wrist, arm_dir, normal, thumb_hint):
    """Tell the five fingers of an open hand apart.  -> (label per vertex: -1 palm, 0 thumb, 1..4 index to little;
    joints (5, 4, 3): three joints and the tip of each)."""
    R = V - wrist
    d = arm_dir / np.linalg.norm(arm_dir)
    L = np.percentile((R @ d)[in_hand], 99.5)
    c = np.cross(d, normal)
    if c @ thumb_hint < 0:
        c = -c                                                # +c points to the thumb side
    a, cc = R @ d / L, R @ c

    def blobs(lo):
        s = in_hand & (a > lo)
        f = F[s[F].all(1)]
        if not len(f):
            return []
        u, g = _sub(f)
        k, comp = connected_components(coo_matrix((np.ones(2 * len(g)), (np.r_[g[:, 0], g[:, 1]], np.r_[g[:, 1], g[:, 2]])),
                                                  (len(u), len(u))), directed=False)
        return [u[comp == i] for i in range(k) if (comp == i).sum() > 8]

    thumb = None
    for lo in np.arange(0.36, 0.64, 0.02):
        bl = blobs(lo)
        if len(bl) >= 2:
            t = max(bl, key=lambda x: cc[x].mean())
            if a[t].max() < 0.86 and len(t) < 0.6 * sum(map(len, bl)):
                thumb = t
                break
    if thumb is None:
        s = np.nonzero(in_hand & (a > 0.25) & (a < 0.6))[0]
        thumb = s[cc[s] > np.percentile(cc[s], 92)]
    rest = np.nonzero(in_hand & (a > 0.60) & ~np.isin(np.arange(len(V)), thumb))[0]
    best = None
    for lo in np.arange(0.58, 0.76, 0.02):
        bl = [x for x in blobs(lo) if not np.isin(x, thumb).any()]
        if len(bl) == 4:
            best = bl
            break
    if best is None:                                          # fingers touch: share the width out
        w = np.array([0.27, 0.27, 0.25, 0.21])
        lo_, hi_ = np.percentile(cc[rest], [1, 99])
        edges = hi_ - (hi_ - lo_) * np.r_[0, np.cumsum(w)]
        best = [rest[(cc[rest] <= edges[i]) & (cc[rest] > edges[i + 1])] for i in range(4)]
        best = [x if len(x) else rest for x in best]
    best = sorted(best, key=lambda x: -cc[x].mean())
    seeds = [thumb] + best
    tree = cKDTree(V[np.concatenate(seeds)])
    own = np.concatenate([[i] * len(x) for i, x in enumerate(seeds)])
    lab = np.full(len(V), -1)
    hv = np.nonzero(in_hand & (a > 0.40))[0]
    lab[hv] = own[tree.query(V[hv])[1]]
    th = np.nonzero(in_hand & (a > 0.16) & (cc > cc[thumb].mean() - 0.022) & (a < a[thumb].max() + 0.01))[0]
    lab[th] = np.where(own[tree.query(V[th])[1]] == 0, 0, lab[th])
    lab[hv[(lab[hv] > 0) & (a[hv] < 0.44)]] = -1
    J = np.zeros((5, 4, 3))
    for i, x in enumerate(seeds):
        tip = V[x[np.argsort(-(a[x] if i else R[x] @ (d + c)))[:6]]].mean(0)
        if i:
            near = x[a[x] < np.percentile(a[x], 35)]
            q = V[near].mean(0)
            u = (tip - q) / max(np.linalg.norm(tip - q), 1e-6)
            base = q - u * max((q - wrist) @ d - 0.47 * L, 0.0)
            fr = (0, 0.46, 0.76, 1)
        else:
            base = wrist + d * 0.16 * L + c * 0.45 * cc[x].mean()
            fr = (0, 0.42, 0.72, 1)
        J[i] = [base + (tip - base) * k for k in fr]
    return lab, J


def natural_hand(P, N, lab, J, wrist, d, normal, thumb_hint, T, F=None, soften=12):
    """Put an open hand on a game's hand and keep its own shape: finger lengths and spacing stay the hero's.

    The four fingers bend together to the average of the game's resting fingers, so fingers that touch are never pulled
    apart into a web.  P, N: hand vertices with the wrist at the game's wrist; lab, J, d, normal as for find_fingers;
    T: (5, 3, 3) the game's finger joints.  With the faces F the skin between thumb and fingers is spread evenly.  -> (V, N, {(finger, joint 0..2): weight within the hand})"""
    unit = lambda q: q / max(np.linalg.norm(q), 1e-9)  # noqa: E731

    def frame(f, c):
        f = unit(f)
        c = unit(c - f * (c @ f))
        return np.stack([f, c, np.cross(f, c)], 1)

    c = np.cross(d, normal)
    c = c if c @ thumb_hint > 0 else -c
    R = frame(T[1:, 0].mean(0) - wrist, T[1, 0] - T[4, 0]) @ frame(J[1:, 0].mean(0) - wrist, c).T
    V, M, S = (P - wrist) @ R.T + wrist, N @ R.T, (J - wrist) @ R.T + wrist
    fwd = unit(S[1:, 0].mean(0) - wrist)
    reach = (S[1:, 0].mean(0) - wrist) @ fwd
    off = T[1:, 0].mean(0) - S[1:, 0].mean(0)                 # knuckles onto knuckles, shared out along the palm
    V = V + off * np.clip((V - wrist) @ fwd / reach, 0, 1)[:, None]
    S = S + off * np.clip((S - wrist) @ fwd / reach, 0, 1)[..., None]
    ramp = lambda t: np.clip(t, 0, 1) ** 2 * (3 - 2 * np.clip(t, 0, 1))  # noqa: E731
    game = lambda q: [q[1] - q[0], q[2] - q[1], q[2] - q[1]]  # noqa: E731
    four = [np.mean([unit(game(T[k])[i]) for k in range(1, 5)], 0) for i in range(3)]
    own4 = np.mean([unit(S[k, 3] - S[k, 0]) for k in range(1, 5)], 0)
    out, nout, W = V.copy(), M.copy(), {}
    for k in range(5):
        m = np.nonzero(lab == k)[0]
        if not len(m):
            continue
        A = S[k]
        turn = [minrot(own4, q) for q in four] if k else [minrot(A[i + 1] - A[i], q) for i, q in enumerate(game(T[0]))]
        axis = unit(A[3] - A[0])
        t = (V[m] - A[0]) @ axis
        cuts = [(A[i] - A[0]) @ axis for i in range(3)]
        on = [np.ones(len(m))] + [ramp((t - q + 0.007) / 0.014) for q in cuts[1:]] + [np.zeros(len(m))]
        base = ramp((t + 0.014) / 0.028)
        at = A[0] + (0 if k else 1) * (T[0, 0] - A[0]) * 0.5
        X, Y = np.zeros((len(m), 3)), np.zeros((len(m), 3))
        for i in range(3):
            w = (on[i] - on[i + 1])[:, None]
            X += w * ((V[m] - A[i]) @ turn[i].T + at)
            Y += w * (M[m] @ turn[i].T)
            full = np.zeros(len(P))
            full[m] = w[:, 0] * base
            W[(k, i)] = full
            at = at + turn[i] @ (A[i + 1] - A[i])
        out[m] = V[m] * (1 - base[:, None]) + X * base[:, None]
        nout[m] = M[m] * (1 - base[:, None]) + Y * base[:, None]
    if F is not None and soften:
        out = P + _smooth(F, len(P), out - P, soften)
        W = {k: _smooth(F, len(P), q, soften // 2) for k, q in W.items()}
    return out, nout / np.maximum(np.linalg.norm(nout, axis=1, keepdims=True), 1e-9), W


HELPER_STEMS = ("clav", "elbow", "knee", "glute", "arm_tw", "fore_tw", "toe")


def detail_skeleton(bind, fingers, normals):
    """The helper joints the shared motion engine drives (am_rig_*).  -> list of (name, parent, head, 3x3 bind frame)."""
    out = []
    I = np.eye(3)
    for s in "LR":
        x = 1.0 if s == "L" else -1.0
        B = {k: bind[f"{s}_{k}"] for k in ("arm", "fore", "hand", "thigh", "shin", "foot")}
        out += [(s + "_clav", "chest", np.array([0.035 * x, B["arm"][1] + 0.015, 0.0]), I),
                (s + "_elbow", s + "_arm", B["fore"], I), (s + "_knee", s + "_thigh", B["shin"], I),
                (s + "_glute", "hips", B["thigh"], I),
                (s + "_arm_tw", s + "_arm", B["arm"] + 0.25 * (B["fore"] - B["arm"]), I),
                (s + "_fore_tw", s + "_fore", B["fore"] + 0.72 * (B["hand"] - B["fore"]), I),
                (s + "_toe", s + "_foot", np.array([B["foot"][0] + 0.012 * x, 0.025, 0.125]), I)]
        J, n = fingers[s], normals[s]
        for d in range(5):
            y = J[d, 3] - J[d, 0]
            y /= np.linalg.norm(y)
            to = n if d else n - 0.8 * (J[0, 3] - J[2, 1]) / np.linalg.norm(J[0, 3] - J[2, 1])
            X = np.cross(y, to)                               # turning about +X carries the finger to the palm
            X /= np.linalg.norm(X)
            fr = np.stack([X, y, np.cross(X, y)], 1)
            for g in range(3):
                out.append((f"{s}_f{d}_{g}", s + "_hand" if g == 0 else f"{s}_f{d}_{g - 1}", J[d, g], fr))
    return out


def detail_weights(P, G, names, bind, fingers=None, labels=None):
    """Share main-bone weights G (columns in `names` order, main bones first) with the helper joints."""
    ix = {k: i for i, k in enumerate(names)}
    W = np.zeros((len(P), len(names)))
    W[:, :G.shape[1]] = G
    ramp = lambda t: np.clip(t, 0, 1) ** 2 * (3 - 2 * np.clip(t, 0, 1))  # noqa: E731

    def give(dst, take, srcs):
        tot = sum(W[:, ix[k]] for k in srcs)
        amt = np.minimum(take, tot)
        for k in srcs:
            W[:, ix[k]] -= amt * W[:, ix[k]] / np.maximum(tot, 1e-9)
        W[:, ix[dst]] += amt

    for s in "LR":
        w = lambda k: W[:, ix[f"{s}_{k}"]].copy()  # noqa: E731
        arm, fore, thigh, shin = w("arm"), w("fore"), w("thigh"), w("shin")
        give(s + "_knee", 2.8 * thigh * shin, [s + "_thigh", s + "_shin"])
        give(s + "_elbow", 2.8 * arm * fore, [s + "_arm", s + "_fore"])
        give(s + "_glute", 2.6 * thigh * W[:, ix["hips"]], [s + "_thigh", "hips"])
        give(s + "_clav", 2.4 * arm * W[:, ix["chest"]], [s + "_arm", "chest"])
        a, b, h = bind[s + "_arm"], bind[s + "_fore"], bind[s + "_hand"]
        u = (P - a) @ (b - a) / ((b - a) @ (b - a))
        give(s + "_arm_tw", w("arm") * ramp(1 - u / 0.60) * 0.95, [s + "_arm"])
        u = (P - b) @ (h - b) / ((h - b) @ (h - b))
        give(s + "_fore_tw", w("fore") * ramp((u - 0.2) / 0.7), [s + "_fore"])
        give(s + "_toe", w("foot") * ramp((P[:, 2] - 0.085) / 0.07), [s + "_foot"])
        if fingers is not None:
            for d in range(5):
                m = labels[s] == d
                if not m.any():
                    continue
                J = fingers[s][d]
                y = J[3] - J[0]
                L = np.linalg.norm(y)
                t = (P - J[0]) @ y / L
                have = w("hand")
                r = 0.007
                on = [ramp((t - np.linalg.norm(J[g] - J[0]) + r) / (2 * r)) for g in range(3)] + [np.zeros(len(P))]
                for g in range(3):
                    give(f"{s}_f{d}_{g}", have * (on[g] - on[g + 1]) * m, [s + "_hand"])
    return W


# ------------------------------------------------------------------ skin bake
def bake_skin(st, img, parts, res=1024, head_y=None, head_scale=1.9, colours=256):
    """Unwrap the skin and boots of one hero together and transfer the generated colour. -> ([Part with UV], RGB image)"""
    V = np.concatenate([p.V for p in parts])
    N = np.concatenate([p.N for p in parts])
    off = np.cumsum([0] + [len(p.V) for p in parts])
    F = np.concatenate([p.F + o for p, o in zip(parts, off)])
    big = V.copy()
    if head_y is not None:                                    # more texels for the face than for a shin
        fy = V[F][:, :, 1].min(1) > head_y
        hv = np.unique(F[fy])
        big[hv] = (V[hv] - V[hv].mean(0)) * head_scale + V[hv].mean(0) + [0, 3, 0]
        far = np.setdiff1d(np.arange(len(V)), hv)
        mixed = ~fy & np.isin(F, hv).any(1)
        if mixed.any():                                       # duplicate the ring so charts split there
            ring = np.unique(F[mixed][np.isin(F[mixed], hv)])
            dup = {v: len(V) + i for i, v in enumerate(ring)}
            G = F.copy()
            G[mixed] = np.vectorize(lambda v: dup.get(v, v))(F[mixed])
            big = np.concatenate([big, V[ring]])
            V, N, F = np.concatenate([V, V[ring]]), np.concatenate([N, N[ring]]), G
            src = np.concatenate([np.arange(off[-1]), ring])
        else:
            src = np.arange(len(V))
        del far
    else:
        src = np.arange(len(V))
    m, vmap = GM.unwrap(GM.GameMesh(big, F, N), res, padding=5)
    tid, bc = GM.raster_uv(m, res)
    idx = np.nonzero(tid >= 0)
    P = (V[vmap][m.F[tid[idx]]] * bc[idx][..., None]).sum(1)
    # colour source: a dense sample of the original surface, skin and boots only
    sel = np.isin(st["L"], [p.region for p in parts])
    T, TU = st["V"][st["F"][sel]], st["TUV"][sel]
    area = np.linalg.norm(np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]), axis=1)
    if head_y is not None:
        area = area * np.where(T[:, :, 1].mean(1) > head_y, 4.0, 1.0)
    rng = np.random.default_rng(830)
    pick = rng.choice(len(T), 2_500_000, p=area / area.sum())
    s, t = np.sqrt(rng.random(len(pick))), rng.random(len(pick))
    B = np.stack([1 - s, s * (1 - t), s * t], 1)[..., None]
    _, nn = cKDTree((T[pick] * B).sum(1)).query(P, workers=-1)
    tex = np.zeros((res, res, 3))
    ok = np.zeros((res, res), bool)
    tex[idx] = sample(cv2.GaussianBlur(img, (0, 0), 1.0), (TU[pick] * B).sum(1)[nn])
    ok[idx] = True
    tex = (GM.dilate(tex, ok) * 255).round().astype(np.uint8)
    # back to one Part per region
    vs = src[vmap]
    out = []
    W, RGB, own = (np.concatenate([getattr(p, k) for p in parts]) for k in ("W", "RGB", "edge"))
    fr = np.searchsorted(off, vs[m.F[:, 0]], side="right") - 1
    for i, p in enumerate(parts):
        u, ff = _sub(m.F[fr == i])
        o = vs[u]
        q = Part(p.region, V[vmap[u]], N[vmap[u]], ff, W[o], RGB[o], own[o], m.UV[u])
        out.append(q)
    return out, tex


# ------------------------------------------------------------------ equipment
class Tubes:
    """Small hard-surface builder: swept tubes and grids with vertex colours, one bone each."""

    def __init__(self):
        self.V, self.N, self.F, self.C, self.B = [], [], [], [], []
        self.n = 0

    def add(self, V, F, col, bone, N=None):
        V = np.asarray(V, float)
        F = np.asarray(F, np.int64)
        N = GM.vertex_normals(V, F) if N is None else N
        self.V.append(V)
        self.N.append(N)
        self.F.append(F + self.n)
        self.C.append(np.broadcast_to(np.asarray(col, float), (len(V), 3)).copy())
        self.B += [bone] * len(V)
        self.n += len(V)

    def tube(self, path, ru, rv, col, bone, segs=6, up=(0, 0, 1), cap=True):
        P = np.asarray(path, float)
        k = len(P)
        ru, rv = np.broadcast_to(ru, k), np.broadcast_to(rv, k)
        T = np.gradient(P, axis=0)
        T /= np.linalg.norm(T, axis=1, keepdims=True)
        U = np.cross(T, up)
        U /= np.maximum(np.linalg.norm(U, axis=1, keepdims=True), 1e-9)
        Q = np.cross(T, U)
        th = np.arange(segs) * 2 * np.pi / segs
        ring = P[:, None] + U[:, None] * (np.cos(th) * ru[:, None])[..., None] + Q[:, None] * (np.sin(th) * rv[:, None])[..., None]
        V = ring.reshape(-1, 3)
        F = []
        for i in range(k - 1):
            for j in range(segs):
                a, b = i * segs + j, i * segs + (j + 1) % segs
                F += [(a, b, a + segs), (b, b + segs, a + segs)]
        if cap:
            for r, flip in ((0, 1), (k - 1, 0)):
                for j in range(1, segs - 1):
                    t = (r * segs, r * segs + j, r * segs + j + 1)
                    F.append(t[::-1] if flip else t)
        F = np.array(F)
        if GM.signed_volume(V, F) < 0:
            F = F[:, ::-1]
        c = np.asarray(col, float)
        self.add(V, F, np.repeat(c, segs, 0) if c.ndim == 2 else c, bone)

    def arrays(self):
        return (np.concatenate(self.V), np.concatenate(self.N), np.concatenate(self.F), np.concatenate(self.C), list(self.B))


def fit_helmet(head_V, shell_col, cage_col, bone="head", bars=4, uprights=3, clearance=0.010):
    """A hurling helmet and faceguard shaped from this player's own head and hair.  -> (Tubes, cover) where
    cover(P) is True for head points hidden under the shell (they can be dropped)."""
    top, low = head_V[:, 1].max(), head_V[:, 1].min()
    crown = head_V[head_V[:, 1] > top - 0.13]
    c = np.array([0.0, top - 0.115, (crown[:, 2].max() + crown[:, 2].min()) / 2])
    X = head_V - c
    rad = np.linalg.norm(X, axis=1)
    D = X / np.maximum(rad[:, None], 1e-9)
    A, E = 28, 9
    az = np.arange(A) * 2 * np.pi / A                         # 0 = front
    front = np.clip(np.cos(az), 0, 1) ** 1.5
    side = np.abs(np.sin(az)) ** 3
    rim = np.radians(24 * front - 28 * side - 22 * np.clip(-np.cos(az), 0, 1))   # brow, ears, nape
    t = np.linspace(0, 1, E)
    el = rim[None] + (np.pi / 2 - 0.02 - rim[None]) * t[:, None]
    dirs = np.stack([np.cos(el) * np.sin(az)[None], np.sin(el), np.cos(el) * np.cos(az)[None]], -1)
    up = D[:, 1] > -0.65
    cosd = np.clip(dirs.reshape(-1, 3) @ D[up].T, -1, 1)
    R = np.where(cosd > np.cos(np.radians(16)), rad[up][None], 0).max(1).reshape(E, A)
    R[R == 0] = np.median(rad[up])
    for _ in range(3):
        R = 0.5 * R + 0.25 * (np.roll(R, 1, 1) + np.roll(R, -1, 1))
        R[1:-1] = 0.5 * R[1:-1] + 0.25 * (R[2:] + R[:-2])
    R = (R + R[:, (-np.arange(A)) % A]) / 2 + clearance
    ridge = 0.004 * np.clip(np.cos(3 * az), 0, 1)[None] * np.sin(np.pi * np.clip(t, 0, 1))[:, None]
    P = c + dirs * (R + ridge)[..., None]
    lip = c + dirs[0] * (R[0] - 0.012)[:, None]
    V = np.concatenate([lip, P.reshape(-1, 3), [c + [0, R[-1].mean(), 0]]])
    F = []
    for i in range(E):
        for j in range(A):
            a, b = i * A + j, i * A + (j + 1) % A
            F += [(a, b, a + A), (b, b + A, a + A)]
    last = E * A
    F += [(last + j, last + (j + 1) % A, len(V) - 1) for j in range(A)]
    F = np.array(F)
    n = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    if (n * (V[F].mean(1) - c)).sum() < 0:
        F = F[:, ::-1]
    col = np.tile(np.asarray(shell_col, float), (len(V), 1))
    panel = np.tile(np.cos(3 * az) < -0.80, E + 1)
    col[:-1][panel] *= 0.55                                   # panel gaps and vents
    col[:A] *= 0.35
    tb = Tubes()
    tb.add(V, F, np.clip(col, 0, 1), bone)
    cage = Tubes()
    # peak
    j = [k % A for k in range(-4, 5)]
    e0 = P[0][j]
    out = e0 + np.stack([np.sin(az[j]) * 0.022, np.full(9, -0.006), 0.012 + 0.024 * np.cos(az[j])], 1)
    pv = np.concatenate([e0 + [0, 0.004, 0], out + [0, 0.003, 0], out - [0, 0.003, 0], e0 - [0, 0.004, 0]])
    pf = [f for r in range(3) for k in range(8) for f in ((r * 9 + k, r * 9 + k + 1, (r + 1) * 9 + k),
                                                          (r * 9 + k + 1, (r + 1) * 9 + k + 1, (r + 1) * 9 + k))]
    pf = np.array(pf)
    n = np.cross(pv[pf[0, 1]] - pv[pf[0, 0]], pv[pf[0, 2]] - pv[pf[0, 0]])
    tb.add(pv, pf if n[1] > 0 else pf[:, ::-1], np.asarray(shell_col) * 0.8, bone)
    # faceguard: bars follow the face at a constant stand-off, tied back to the shell at the temples
    face = head_V[(head_V[:, 2] > c[2]) & (head_V[:, 1] > low + 0.02)]
    brow, chin = P[0, 0, 1] - 0.012, c[1] - 0.128
    zf = face[(face[:, 1] > chin) & (face[:, 1] < brow)][:, 2].max() + 0.024
    half = np.abs(P[0, 6, 0]) + 0.001
    ang = np.linspace(-1.42, 1.42, 11)

    def bar(yy, w):
        return np.stack([half * w * np.sin(ang), np.full(11, yy), c[2] + (zf - c[2]) * np.cos(ang) * (0.94 + 0.06 * w)], 1)

    for i, yy in enumerate(np.linspace(brow - 0.010, chin, bars)):
        cage.tube(bar(yy, 1.0 - 0.13 * (i / max(bars - 1, 1)) ** 2), 0.0021, 0.0021, cage_col, bone, 4, up=(0, 1, 0), cap=False)
    for a in np.linspace(-0.62, 0.62, uprights):
        ys = np.linspace(brow + 0.004, chin, 5)
        w = 1.0 - 0.13 * (np.clip((brow - 0.010 - ys) / (brow - 0.010 - chin), 0, 1)) ** 2
        cage.tube(np.stack([half * w * np.sin(a), ys, c[2] + (zf - c[2]) * np.cos(a) * (0.94 + 0.06 * w)], 1), 0.0019, 0.0019,
                  cage_col, bone, 4, cap=False)
    # chin strap
    for sx in (-1, 1):
        a0, a1 = np.array([sx * half * 0.97, c[1] - 0.045, c[2] + 0.01]), np.array([sx * 0.030, chin - 0.012, c[2] + 0.075])
        cage.tube(np.stack([a0 + (a1 - a0) * q for q in (0, 0.5, 1)]), 0.0050, 0.0015, (0.07, 0.07, 0.08), bone, 4, up=(1, 0, 0), cap=False)

    def cover(Q):
        X = Q - c
        r = np.linalg.norm(X, axis=1)
        e = np.arcsin(np.clip(X[:, 1] / np.maximum(r, 1e-9), -1, 1))
        a = np.arctan2(X[:, 0], X[:, 2]) % (2 * np.pi)
        lim = np.interp(a, np.r_[az, 2 * np.pi], np.r_[rim, rim[0]])
        return e > lim + 0.16

    return tb, cage, cover
