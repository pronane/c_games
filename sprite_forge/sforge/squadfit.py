"""Sleeved footballers for the games that share the 52-joint skeleton (MakeHuman joint names, real finger joints).

herofit.py does the general work.  This adds what a field-sport squad needs on top: one kit cut that suits every hero
(sleeves, round neck, shirt worn outside the shorts), cloth that stands off the body with skin or shorts underneath,
clean skin where the generated kit had bands or trim, and fingers carried onto the skeleton's own finger joints.

    rig   = read_rig("player.glb")               # joint names and bind positions of the game's own model
    player = fit_player("library_owned/.../hero/gaelic/v0", rig, Fit(sock_top=0.44))
    write_player("out.glb", player, rig)          # meshes, weights and skin texture; no clips
"""
from __future__ import annotations

import io
import os
from dataclasses import dataclass

import cv2
import numpy as np
from scipy.spatial import cKDTree

from . import gltfread as GR
from . import herofit as HF
from .bindconform import minrot
from .glbwrite import Glb

FINGERS = ("thumb", "index", "middle", "ring", "pinky")
REGIONS = (HF.SKIN, HF.JERSEY, HF.SHORTS, HF.SOCKS, HF.BOOTS)
PART = {HF.SKIN: "body", HF.JERSEY: "jersey", HF.SHORTS: "shorts", HF.SOCKS: "socks", HF.BOOTS: "boots"}
TRIS = {HF.SKIN: 14500, HF.JERSEY: 6000, HF.SHORTS: 2600, HF.SOCKS: 1900, HF.BOOTS: 2200}

# mixamo joint -> game joint
TO_GAME = {"Hips": "pelvis", "Spine": "spine_01", "Spine1": "spine_02", "Spine2": "spine_03", "Neck": "neck_01",
           "Head": "head", "HeadTop_End": "head", "headfront": "head"}
for _s, _S in (("l", "Left"), ("r", "Right")):
    TO_GAME.update({_S + "Shoulder": "clavicle_" + _s, _S + "Arm": "upperarm_" + _s, _S + "ForeArm": "lowerarm_" + _s,
                    _S + "Hand": "hand_" + _s, _S + "HandMiddle4": "hand_" + _s, _S + "UpLeg": "thigh_" + _s,
                    _S + "Leg": "calf_" + _s, _S + "Foot": "foot_" + _s, _S + "ToeBase": "ball_" + _s, _S + "Toe_End": "ball_" + _s})


@dataclass
class Fit:
    sock_top: float = 0.44          # metres above the ground, on the hero as generated
    sleeve: float = 0.0             # how far down the upper arm (0..1.2); 0 finds the end of the generated sleeve
    texture: int = 1024
    waist: float = -0.060           # bottom of the shirt, metres from the hip joint


@dataclass
class Rig:
    names: list
    heads: dict


def read_rig(path) -> Rig:
    gl, bufs = GR.read(path)[:2]
    skin = gl["skins"][0]
    names = [gl["nodes"][k]["name"] for k in skin["joints"]]
    ibm = np.asarray(GR.accessor(gl, bufs, skin["inverseBindMatrices"]), float).reshape(-1, 4, 4).transpose(0, 2, 1)
    return Rig(names, {n: np.linalg.inv(m)[:3, 3] for n, m in zip(names, ibm)})


def herofit_bind(heads):
    """The game's bind positions under the names herofit.Conform uses."""
    b = {"neck": heads["neck_01"], "head": heads["head"]}
    for s in "lr":
        for k, j in (("arm", "upperarm"), ("fore", "lowerarm"), ("hand", "hand"), ("thigh", "thigh"), ("shin", "calf"), ("foot", "foot")):
            b[f"{s.upper()}_{k}"] = heads[f"{j}_{s}"]
    return b


def _weight(h, *stems):
    return sum(h.W[:, i] for i, k in enumerate(h.bones) if any(t in k for t in stems))


def skin_tone(h):
    """The hero's own skin colour, from the forearm: bare on every hero, away from wristbands."""
    w = h.W[:, h.bones.index("LeftForeArm")] + h.W[:, h.bones.index("RightForeArm")] > 0.95
    ref = np.median(h.RGB[w], 0)
    for _ in range(3):
        ref = np.median(h.RGB[w][np.abs(h.RGB[w] - ref).max(1) < 0.12], 0)
    return ref


def _off_skin(rgb, ref):
    """How far a colour is from this skin at the same brightness (0 = the same skin, lit differently)."""
    k = np.array([0.3, 0.59, 0.11])
    lum = rgb @ k
    return np.abs(rgb - ref * (lum / max(float(ref @ k), 1e-3))[..., None]).max(-1) / np.maximum(rgb.max(-1), 0.15), lum / float(ref @ k)


def sleeve_end(h, S):
    """Where the generated sleeve stops, as a share of the upper arm: the sharpest drop in girth."""
    a, e = h.heads[S + "Arm"], h.heads[S + "ForeArm"]
    L = np.linalg.norm(e - a)
    d = (e - a) / L
    u = (h.V - a) @ d / L
    m = (_weight(h, S + "Arm", S + "ForeArm") > 0.6) & (u > 0.2) & (u < 1.2)
    r = np.linalg.norm(h.V[m] - a - np.outer(u[m] * L, d), axis=1)
    ring = np.linspace(0.2, 1.2, 51)
    k = np.searchsorted(ring, u[m]).clip(0, 50)
    girth = np.array([np.median(r[k == i]) if (k == i).sum() > 3 else np.nan for i in range(51)])
    ok = ~np.isnan(girth)
    girth = np.interp(ring, ring[ok], girth[ok])
    fall = girth[:-3] - girth[3:]
    lo, hi = np.searchsorted(ring, [0.40, 0.95])
    return ring[lo + int(fall[lo:hi].argmax()) + 2]


def cut_kit(h, fit: Fit):
    """Cut the kit out along the same shaped lines on every hero.  The generated colours are no guide: the heroes carry
    different trim, armbands, knee bands and painted-out sleeves."""
    n = len(h.V)
    x, y, z = h.V.T
    neck, hip = h.heads["Neck"], h.heads["Hips"]
    turn = np.arctan2(x - neck[0], z - neck[2])               # 0 at the front, +-pi at the back
    rim = neck[1] + 0.074 - 0.070 * np.clip(np.cos(turn), 0, 1) ** 1.5
    kit = HF._smooth(h.F, n, rim - y, 4)
    for S in ("Left", "Right"):
        a, e = h.heads[S + "Arm"], h.heads[S + "ForeArm"]
        L = np.linalg.norm(e - a)
        arm = HF._smooth(h.F, n, _weight(h, S + "Arm", S + "ForeArm", S + "Hand"), 8)
        u = (h.V - a) @ (e - a) / L ** 2
        end = fit.sleeve or sleeve_end(h, S)
        kit = np.minimum(kit, (end - u) * L + np.clip(0.6 - arm, 0, 1) * 1.5)
    # the shorts end where their cloth does
    off, level = _off_skin(h.RGB, skin_tone(h))
    leg = (y > 0.60) & (y < 0.84) & (_weight(h, "Arm", "Hand") < 0.2)
    cloth = leg & ((off > 0.20) | (level > 1.7))
    hem = np.percentile(y[cloth], 2.0) if cloth.sum() > 50 else 0.725
    hem = float(np.clip(hem, 0.66, 0.76))
    st = {"V": h.V, "N": h.N, "RGB": h.RGB, "W": h.W, "F": h.F, "TUV": h.tri_uv, "L": np.zeros(len(h.F), int),
          "waist": y - (hip[1] + fit.waist), "sock": fit.sock_top - y, "boot": 0.112 - y, "fields": ("waist", "sock", "boot")}

    def split(field, where, yes):
        nonlocal st
        f = st[field] if isinstance(field, str) else field
        st, f = HF._cut(st, f, st["L"] == where)
        st["L"] = np.where((st["L"] == where) & HF._side(st["F"], f), yes, st["L"])

    split(np.minimum(kit, y - hem), HF.SKIN, HF.SHORTS)
    split("waist", HF.SHORTS, HF.JERSEY)
    split("sock", HF.SKIN, HF.SOCKS)
    split("boot", HF.SOCKS, HF.BOOTS)
    st["L"] = HF._tidy(st["F"], st["L"], len(st["V"]), 150)
    return st


def _texels(st, faces, size, grow):
    m = np.zeros((size, size), np.uint8)
    for t in np.round((st["TUV"][faces] % 1.0) * size * 16).astype(np.int32):
        cv2.fillConvexPoly(m, t, 255, shift=4)
    return cv2.dilate(m, np.ones((grow, grow), np.uint8)) > 0


def clean_skin(h, st):
    """Armbands, wristbands, knee bands, sock and collar left on what is now bare skin take the player's own skin colour."""
    size = h.image.shape[0]
    c = st["V"][st["F"]].mean(1)
    body = _texels(st, (st["L"] == HF.SKIN) & (c[:, 1] < h.heads["Neck"][1] + 0.060), size, 9)
    ref = skin_tone(h)
    img = cv2.GaussianBlur(h.image, (0, 0), 1).astype(np.float32) / 255
    off, level = _off_skin(img, ref)
    bad = body & ((off > 0.17) | (level > 1.55) | (level < 0.35))
    # higher up only what is plainly kit colour, never hair or beard
    nape = _texels(st, (st["L"] == HF.SKIN) & (c[:, 1] < h.heads["Neck"][1] + 0.13), size, 1)
    r, g, b = img[..., 0], img[..., 1], img[..., 2]
    collar = nape & (((r - g > 0.35) & (np.abs(g - b) < 0.10)) | ((g + b) / 2 - r > 0.10)
                     | ((r > 0.6) & (r - b < 0.24 * r)))
    reach = body | (cv2.dilate(collar.astype(np.uint8), np.ones((31, 31), np.uint8)) > 0)
    bad = cv2.morphologyEx((bad | collar).astype(np.uint8), cv2.MORPH_CLOSE, np.ones((15, 15), np.uint8))
    a = cv2.GaussianBlur(cv2.dilate(bad, np.ones((13, 13), np.uint8)).astype(np.float32), (0, 0), 5)[..., None] * reach[..., None]
    grain = cv2.GaussianBlur(np.random.default_rng(1105).normal(0, 1, (size, size)).astype(np.float32), (0, 0), 3)[..., None] * 0.05
    good = (body & (a[..., 0] < 0.02)).astype(np.float32)[..., None]
    small = lambda q: cv2.resize(q, (size // 8, size // 8), interpolation=cv2.INTER_AREA)  # noqa: E731
    num, den = cv2.GaussianBlur(small(img * good), (0, 0), 14), cv2.GaussianBlur(small(good), (0, 0), 14)[..., None]
    local = cv2.resize((num + ref.astype(np.float32) * 0.02) / (den + 0.02), (size, size), interpolation=cv2.INTER_LINEAR)
    out = h.image / 255.0 * (1 - a) + np.clip(local * (1 + grain), 0, 1) * a
    # some arms and legs were painted far redder than the face above them: hold them to a natural range
    even = np.stack([out[..., 0], np.maximum(out[..., 1], out[..., 0] * 0.66), np.maximum(out[..., 2], out[..., 0] * 0.49)], -1)
    k = cv2.GaussianBlur(body.astype(np.float32), (0, 0), 6)[..., None] * 0.9
    h.image = ((out * (1 - k) + even * k) * 255).round().astype(np.uint8)


def plain_boots(h, st):
    """Coloured soles, laces and sock would clash with every other team: grey them, keeping light and dark."""
    size = h.image.shape[0]
    m = _texels(st, st["L"] == HF.BOOTS, size, 9)
    img = h.image.astype(np.float32) / 255
    grey = img @ np.float32([0.3, 0.59, 0.11])
    grey = np.where(grey > 0.45, 0.10 + grey * 0.12, 0.03 + grey * 0.9)
    img[m] = grey[m][:, None]
    h.image = (img * 255).round().clip(0, 255).astype(np.uint8)


# ------------------------------------------------------------------ hands
def fit_fingers(P, N, lab, J, heads, s):
    """Carry each finger, segment by segment, onto the game's finger joints.  -> (V, N, finger weights by joint)"""
    V, M, W = P.copy(), N.copy(), {}
    ramp = lambda t: np.clip(t, 0, 1) ** 2 * (3 - 2 * np.clip(t, 0, 1))  # noqa: E731
    for d, f in enumerate(FINGERS):
        m = np.nonzero(lab == d)[0]
        if not len(m):
            continue
        T = [heads[f"{f}_0{k}_{s}"] for k in (1, 2, 3)]
        T.append(T[2] + (T[2] - T[1]) * 0.9)
        S = J[d]
        axis = (S[3] - S[0]) / np.linalg.norm(S[3] - S[0])
        t = (P[m] - S[0]) @ axis
        cuts = [(S[k] - S[0]) @ axis for k in range(3)]
        on = [np.ones(len(m))] + [ramp((t - c + 0.006) / 0.012) for c in cuts[1:]] + [np.zeros(len(m))]
        base = ramp((t + 0.012) / 0.024)                      # the knuckle blends into the palm
        X, Y = np.zeros((len(m), 3)), np.zeros((len(m), 3))
        for k in range(3):
            w = (on[k] - on[k + 1])[:, None]
            a, b = S[k + 1] - S[k], T[k + 1] - T[k]
            u = a / np.linalg.norm(a)
            R = minrot(a, b)
            A = R @ (np.eye(3) + (np.linalg.norm(b) / np.linalg.norm(a) - 1) * np.outer(u, u))
            X += w * ((P[m] - S[k]) @ A.T + T[k])
            Y += w * (N[m] @ R.T)
            full = np.zeros(len(P))
            full[m] = w[:, 0] * base
            W[f"{f}_0{k + 1}_{s}"] = full
        V[m] = P[m] * (1 - base[:, None]) + X * base[:, None]
        M[m] = N[m] * (1 - base[:, None]) + Y * base[:, None]
    M /= np.maximum(np.linalg.norm(M, axis=1, keepdims=True), 1e-9)
    return V, M, W


def _hands(h, st, pose, rig):
    """Tell the fingers apart on the full surface, and the turn that lays each open hand on the game's hand."""
    hi = {b: i for i, b in enumerate(h.bones)}
    full = np.unique(st["F"][st["L"] == HF.SKIN])
    remap = np.full(len(st["V"]), -1)
    remap[full] = np.arange(len(full))
    F = remap[st["F"][st["L"] == HF.SKIN]]
    W = st["W"][full]
    V = pose(st["V"][full], st["N"][full], W)[0]
    out = {}
    for S, s, x in (("Left", "l", -1.0), ("Right", "r", 1.0)):
        inh = W[:, hi[S + "Hand"]] + W[:, hi[S + "HandMiddle4"]] > 0.5
        wrist = rig.heads["hand_" + s]
        d = wrist - rig.heads["lowerarm_" + s]
        d /= np.linalg.norm(d)
        normal = HF.palm_normal(V, inh, wrist, d, np.array([x, 0, 0.2]))
        lab, J = HF.find_fingers(V, F, inh, wrist, d, normal, np.array([0, 0, 1.0]))
        src = np.stack([J[k, 0] for k in range(1, 5)]) - wrist  # knuckles to knuckles
        dst = np.stack([rig.heads[f"{f}_01_{s}"] for f in FINGERS[1:]]) - wrist
        U, _, Vt = np.linalg.svd(src.T @ dst)
        R = (U @ np.diag([1, 1, np.sign(np.linalg.det(U @ Vt))]) @ Vt).T
        out[s] = (S, wrist, lab, (J - wrist) @ R.T + wrist, R)
    return out, cKDTree(st["V"][full])


# ------------------------------------------------------------------ cloth
def _to_border(p, other):
    """Distance from each vertex of p to the line it shares with another part."""
    a = {tuple(v) for v in np.round(other.V, 5)}
    rim = np.array([v for v in p.V if tuple(np.round(v, 5)) in a])
    return cKDTree(rim).query(p.V)[0] if len(rim) else np.full(len(p.V), 9.0)


def _swell(p, d, reach, by, only=None):
    """Lift cloth off the body by `by` metres at an edge, fading to nothing `reach` metres in."""
    k = np.clip(1 - d / reach, 0, 1)
    k = k * k * (3 - 2 * k) * by
    if only is not None:
        k = k * only
    p.V = p.V + p.N * k[:, None]


def _under(over, d, depth, inset=0.006):
    """A band of what is worn beneath a garment edge, so the lifted cloth has something under it."""
    F = over.F[(d[over.F] < depth).all(1)]
    u, f = HF._sub(F)
    k = np.clip(d[u] / 0.015, 0, 1)[:, None]
    return HF.Part(over.region, over.V[u] - over.N[u] * inset * k, over.N[u], f, over.W[u], over.RGB[u], d[u])


def _keep_under(skin, shirt, nape, tuck=0.003):
    """Round the collar his skin goes where the shirt beside it goes, and sits just inside it, so a raised shoulder does not
    bring it through the cloth.  It is his own again a few centimetres up his neck."""
    from scipy.spatial import cKDTree
    d, i = cKDTree(shirt.V).query(skin.V, k=4)
    near = 1 / (d + 1e-4) ** 2
    near /= near.sum(1, keepdims=True)
    y, x = skin.V[:, 1], np.abs(skin.V[:, 0])
    g = (1 - _ramp((d[:, 0] - 0.012) / 0.040)) * _ramp((y - (nape - 0.22)) / 0.06) * (1 - _ramp((x - 0.16) / 0.05))
    out = ((skin.V - shirt.V[i[:, 0]]) * shirt.N[i[:, 0]]).sum(1)          # + is outside the cloth
    covered = (d[:, 0] < 0.030) & (out < 0.001)
    g = np.maximum(g, covered * _ramp((y - (nape - 0.40)) / 0.06))           # and all that is under it, armpits too
    skin.W = skin.W * (1 - g[:, None]) + (shirt.W[i] * near[:, :, None]).sum(1) * g[:, None]
    np.put_along_axis(skin.W, np.argsort(-skin.W, 1)[:, 4:], 0, 1)
    skin.W /= skin.W.sum(1, keepdims=True)
    N = (shirt.N[i] * near[:, :, None]).sum(1)
    skin.V = skin.V - N * (np.clip(tuck + out, 0, None) * g * covered)[:, None]


def _join(p, q):
    for k in ("V", "N", "W", "RGB", "edge", "UV"):
        a, b = getattr(p, k), getattr(q, k)
        p.F = np.concatenate([p.F, q.F + len(p.V)]) if k == "V" else p.F
        setattr(p, k, np.concatenate([a, b]) if a is not None and b is not None else a)
    return p


def _ramp(x):
    x = np.clip(x, 0, 1)
    return x * x * (3 - 2 * x)


SMOOTH = 30             # passes: the shirt gives a little all the way from his neck to his shoulder, not all at one line


def shoulders(V, W, F, names, rest):
    """Which bones the top of a man hangs from, set by where each point is.  -> new weights, four to a point.

    The generated rigs hang the chest and neck on the collar bones and the side of the ribs on the upper arm, so a raised
    arm drags them along: a thin neck, a caved-in shoulder, flaps under the arms.  Here the chest and back go with the spine, the top of
    the shoulder with the collar bone, the sleeve with the arm and the collar of the shirt with the neck.  `rest` holds each
    joint's place in the bind pose.  Skin and shirt get the same answer in the same place, so neither comes through the
    other.  Below the ribs, the head, the forearms and the hands keep what they had."""
    ix = {n: i for i, n in enumerate(names)}
    spine = [ix[k] for k in ("spine_01", "spine_02", "spine_03")]
    own = [ix[f"{b}_{s}"] for b in ("clavicle", "upperarm") for s in "lr"] + [ix["neck_01"], *spine]
    mass, y, nape = W[:, own].sum(1), V[:, 1], rest[ix["neck_01"]][1]
    weld = np.unique(np.round(V, 4), axis=0, return_inverse=True)[1].ravel()
    n, f = weld.max() + 1, weld[F]
    flat = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    N = np.zeros((n, 3))
    for k in range(3):
        np.add.at(N, f[:, k], flat)
    N = (N / (np.linalg.norm(N, axis=1, keepdims=True) + 1e-12))[weld]
    new, left = np.zeros((len(V), len(names))), np.ones(len(V))
    for s, side in (("l", 1), ("r", -1)):
        S, E = rest[ix["upperarm_" + s]], rest[ix["lowerarm_" + s]]
        d = (E - S) / np.linalg.norm(E - S)
        r, x = V - S, V[:, 0] * side
        t = r @ d                                                  # metres down the arm
        off = np.linalg.norm(r - np.outer(t, d), axis=1)           # and out from the middle of it
        inward = np.array([-side, 0, 0]) - d * (-side * d[0])
        inward /= np.linalg.norm(inward)                           # from the arm towards his ribs
        p = r @ inward
        under = _ramp((p + 0.02) / 0.06)
        arm = _ramp((t + 0.14) / 0.21) * (1 - under) + _ramp((t + 0.02) / 0.10) * under
        # the inside of the sleeve and his side nearly touch: what faces the arm is his side
        ribs = _ramp((p - 0.02) / 0.03) * _ramp((0.15 - N @ inward) / 0.45) * np.where(t > 0.05, _ramp((off - 0.066) / 0.02), 1)
        arm *= (1 - np.maximum(ribs, _ramp((off - 0.095) / 0.04))) * (x > 0.05)
        top = 1 - _ramp((y - (nape + 0.03)) / 0.05) * (1 - _ramp((x - 0.07) / 0.05))
        collar = _ramp((x - 0.045) / 0.10) * _ramp((y - 1.31) / 0.12) * top
        new[:, ix["upperarm_" + s]] = arm
        new[:, ix["clavicle_" + s]] = (1 - arm) * collar
        left -= arm + (1 - arm) * collar
    left = np.clip(left, 0, 1)
    neck = _ramp((y - (nape - 0.02)) / 0.07) * (1 - _ramp((np.abs(V[:, 0]) - 0.055) / 0.07))
    new[:, ix["neck_01"]] = left * neck
    left = left * (1 - neck)
    was = W[:, spine]
    total = was.sum(1, keepdims=True)
    share = np.where(total > 0.05, was / np.maximum(total, 1e-6), [0, 0, 1.0])
    up = _ramp((y - 1.22) / 0.14)[:, None]
    new[:, spine] = left[:, None] * (share * (1 - up) + up * np.array([0, 0, 1.0]))
    A = np.zeros((n, len(names)))                                  # evened out over the cloth, seams welded
    np.add.at(A, weld, new)
    A /= np.bincount(weld, minlength=n)[:, None]
    e = np.unique(np.sort(np.concatenate([f[:, [0, 1]], f[:, [1, 2]], f[:, [2, 0]]]), axis=1), axis=0)
    e = e[e[:, 0] != e[:, 1]]
    links = np.bincount(e.ravel(), minlength=n)[:, None]
    for _ in range(SMOOTH):
        Q = np.zeros_like(A)
        np.add.at(Q, e[:, 0], A[e[:, 1]])
        np.add.at(Q, e[:, 1], A[e[:, 0]])
        A = np.where(links > 0, 0.5 * A + 0.5 * Q / np.maximum(links, 1), A)
    new = A[weld]
    new /= np.maximum(new.sum(1, keepdims=True), 1e-9)
    keep = (_ramp((mass - 0.55) / 0.35) * _ramp((y - 1.10) / 0.08))[:, None]
    out = W.copy()
    out[:, own] *= 1 - keep
    out += mass[:, None] * keep * new
    np.put_along_axis(out, np.argsort(-out, 1)[:, 4:], 0, 1)
    return out / out.sum(1, keepdims=True)


def fit_player(folder, rig: Rig, fit: Fit = Fit()):
    """-> dict(parts={name: Part with UV and 52-joint weights}, shade={name: per-vertex fold shading}, skin=RGB image)"""
    h = HF.load_hero(os.path.join(folder, "rigged.glb"))
    head = h.bones.index("Head")                               # long hair must follow the head, not a shoulder
    k = np.clip((h.V[:, 1] - h.heads["Neck"][1] - 0.07) / 0.04, 0, 1)
    stray = _weight(h, "Shoulder", "Arm", "Hand", "Spine", "Hips", "Leg", "Foot", "Toe_", "ToeBase") * k
    if stray.max() > 0:
        for i, b in enumerate(h.bones):
            if b not in ("Neck", "Head", "HeadTop_End", "headfront"):
                h.W[:, i] *= 1 - k
        h.W[:, head] += stray
    st = cut_kit(h, fit)
    clean_skin(h, st)
    plain_boots(h, st)
    pose = HF.Conform(h, st, herofit_bind(rig.heads))
    hands, near = _hands(h, st, pose, rig)
    hi = {b: i for i, b in enumerate(h.bones)}
    ix = {n: i for i, n in enumerate(rig.names)}
    P = {r: HF.reduce_region(st, r, TRIS[r], 0.52 if r == HF.SKIN else None) for r in REGIONS}
    waist = _to_border(P[HF.JERSEY], P[HF.SHORTS])
    (P[HF.SKIN], P[HF.BOOTS]), tex = HF.bake_skin(st, h.image, [P[HF.SKIN], P[HF.BOOTS]], fit.texture, head_y=h.heads["Neck"][1] + 0.01)
    skin = P[HF.SKIN]
    of = near.query(skin.V)[1]
    for p in P.values():
        p.V, p.N = pose(p.V, p.N, p.W)
    fingers = {}
    for s, (S, wrist, lab, J, R) in hands.items():
        w = (skin.W[:, hi[S + "Hand"]] + skin.W[:, hi[S + "HandMiddle4"]])[:, None]
        skin.V = skin.V * (1 - w) + ((skin.V - wrist) @ R.T + wrist) * w
        skin.N = skin.N * (1 - w) + (skin.N @ R.T) * w
        skin.V, skin.N, more = fit_fingers(skin.V, skin.N, lab[of], J, rig.heads, s)
        fingers.update({k: (q, "hand_" + s) for k, q in more.items()})
    for p in P.values():
        G = np.zeros((len(p.V), len(rig.names)))
        for b, i in hi.items():
            G[:, ix[TO_GAME[b]]] += p.W[:, i]
        if p is skin:
            for j, (q, hand) in fingers.items():
                G[:, ix[j]] = q * G[:, ix[hand]]
            for s in "lr":
                G[:, ix["hand_" + s]] -= sum(G[:, ix[j]] for j in fingers if j.endswith("_" + s))
        p.W = np.maximum(G, 0)
    boots = P[HF.BOOTS]
    lift = boots.V[:, 1].min()                                # soles on the turf
    boots.V[:, 1] -= lift * np.clip((0.10 - boots.V[:, 1]) / 0.10, 0, 1)
    # what shows under a lifted edge: skin in the sleeves, at the neck, up the shorts and down the socks; shorts under the shirt
    arm = rig.heads["upperarm_l"]
    bare = skin.UV[np.argmin(np.linalg.norm(skin.V - (rig.heads["lowerarm_l"] * 0.75 + rig.heads["hand_l"] * 0.25), axis=1))]
    under = [_under(P[r], P[r].edge, 0.050) for r in (HF.JERSEY, HF.SHORTS, HF.SOCKS)]
    tuck = _under(P[HF.JERSEY], waist, 0.060)
    shorts, jersey, socks = P[HF.SHORTS], P[HF.JERSEY], P[HF.SOCKS]
    limb = (np.abs(jersey.V[:, 0]) > arm[0]).astype(float)     # sleeves hang loose, the collar sits close
    _swell(jersey, waist, 0.16, 0.012)
    _swell(jersey, jersey.edge, 0.13, 0.009, limb)
    _swell(jersey, jersey.edge, 0.03, 0.003, 1 - limb)
    _swell(shorts, shorts.edge, 0.16, 0.010)
    _swell(socks, socks.edge, 0.03, 0.003)
    shade = {HF.JERSEY: HF.kit_shade(jersey), HF.SHORTS: HF.kit_shade(shorts), HF.SOCKS: HF.kit_shade(socks)}
    for p in (jersey, shorts, socks):
        p.UV = HF.kit_uv(p)
    tuck.UV = np.tile([0.30, 0.68], (len(tuck.V), 1))          # plain shorts cloth
    _join(shorts, tuck)
    shade[HF.SHORTS] = np.concatenate([shade[HF.SHORTS], np.full(len(tuck.V), 0.86)])
    for q in under:
        q.UV = np.tile(bare, (len(q.V), 1))
        _join(skin, q)
    rest = np.array([rig.heads[k] for k in rig.names])
    for p in (skin, jersey):
        p.W = shoulders(p.V, p.W, p.F, rig.names, rest)
    _keep_under(skin, jersey, rig.heads["neck_01"][1])
    return {"parts": {PART[r]: P[r] for r in REGIONS}, "shade": {PART[r]: s for r, s in shade.items()}, "skin": tex}


# ------------------------------------------------------------------ files
def png(img):
    """Palette PNG: a third of the size of RGB, and loaded by every raylib build (JPEG is not)."""
    from PIL import Image
    q = Image.fromarray(img).quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    b = io.BytesIO()
    q.save(b, "PNG", optimize=True)
    return b.getvalue()


def write_player(path, player, rig_glb, name, source):
    """One fitted player on the shared skeleton, in the bind pose, with its skin texture.  Clips stay with the game."""
    old, bufs = GR.read(rig_glb)[:2]
    g = Glb()
    rig = [i for i, n in enumerate(old["nodes"]) if "mesh" not in n]
    ren = {o: i for i, o in enumerate(rig)}
    nodes = []
    for i in rig:
        n = dict(old["nodes"][i])
        if "children" in n:
            n["children"] = [ren[c] for c in n["children"] if c in ren]
        nodes.append(n)
    child = {c for n in nodes for c in n.get("children", [])}
    roots = [i for i in range(len(nodes)) if i not in child]
    ibm = np.asarray(GR.accessor(old, bufs, old["skins"][0]["inverseBindMatrices"]), np.float32).reshape(-1, 16)
    tex = {"baseColorTexture": {"index": 0}, "metallicFactor": 0}
    mats = [{"name": "skin_" + name, "pbrMetallicRoughness": dict(tex, roughnessFactor=0.62)},
            {"name": "boots_" + name, "pbrMetallicRoughness": dict(tex, roughnessFactor=0.5)},
            {"name": "kit", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.85}}]
    meshes = [{"name": k, "primitives": [g.prim(p, {"body": 0, "boots": 1}.get(k, 2), player["shade"].get(k))]} for k, p in player["parts"].items()]
    for i, m in enumerate(meshes):
        roots.append(len(nodes))
        nodes.append({"name": m["name"], "mesh": i, "skin": 0})
    image = {"name": "skin_" + name, "mimeType": "image/png", "bufferView": g.view(png(player["skin"]))}
    skin = {"joints": [ren[j] for j in old["skins"][0]["joints"]], "inverseBindMatrices": g.add(ibm, "MAT4")}
    return g.save(path, {"asset": {"version": "2.0", "generator": "sprite_forge/tools/fit_squad52.py",
                                   "extras": {"licence": "LicenseRef-Owned-Meshy", "source": source, "ai_generated_not_scan": True, "no_real_likeness": True}},
                         "scene": 0, "scenes": [{"nodes": roots}], "nodes": nodes, "meshes": meshes, "skins": [skin], "materials": mats,
                         "images": [image], "textures": [{"source": 0}]})
