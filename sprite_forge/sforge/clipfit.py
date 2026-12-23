"""Put a generated motion (Meshy Text to Motion BVH) on a game's own skeleton, at the game's own timing.

    take = load_take("strike.bvh")
    clip = fit(take, bind, seconds=1.2, contact=0.567, take_contact=..., window=(a, b))

The game keeps its clip lengths and ball-contact times: the take is stretched on either side of the contact so the strike
lands exactly when the rules engine expects it.  Loops are cut at the best matching stride and closed.  The hurley follows the hands.
"""
from __future__ import annotations

from dataclasses import dataclass

import numpy as np
from scipy.ndimage import gaussian_filter1d
from scipy.spatial.transform import Rotation, Slerp

from .bindconform import minrot

# game joint -> (take joint that turns it, take child for the rest direction)
MAP = {"hips": ("Hips", None), "spine": ("Spine1", None), "chest": ("Chest", None), "neck": ("Neck2", None), "head": ("Head", None)}
for _s, _S in (("L", "Left"), ("R", "Right")):
    MAP.update({_s + "_arm": (_S + "Arm", _S + "ForeArm"), _s + "_fore": (_S + "ForeArm", _S + "Hand"), _s + "_hand": (_S + "Hand", _S + "HandMiddle1"),
                _s + "_thigh": (_S + "Leg", _S + "Shin"), _s + "_shin": (_S + "Shin", _S + "Foot"), _s + "_foot": (_S + "Foot", None)})
PARENT = {"hips": None, "spine": "hips", "chest": "spine", "neck": "chest", "head": "neck", "hurley": "R_hand"}
for _s in "LR":
    PARENT.update({_s + "_arm": "chest", _s + "_fore": _s + "_arm", _s + "_hand": _s + "_fore", _s + "_thigh": "hips", _s + "_shin": _s + "_thigh", _s + "_foot": _s + "_shin"})
ORDER = ["hips", "spine", "chest", "neck", "head", "L_arm", "L_fore", "L_hand", "L_thigh", "L_shin", "L_foot",
         "R_arm", "R_fore", "R_hand", "R_thigh", "R_shin", "R_foot", "hurley"]


@dataclass
class Take:
    fps: float
    names: list
    rest: np.ndarray      # (j,3) metres, T-pose, facing +z
    P: np.ndarray         # (n,j,3) metres
    G: np.ndarray         # (n,j,3,3) world turns away from the T-pose


def load_take(path) -> Take:
    lines = open(path).read().split("\n")
    names, par, off, ch, st, i = [], [], [], [], [], 0
    while not lines[i].startswith("MOTION"):
        t = lines[i].split()
        if t:
            if t[0] in ("ROOT", "JOINT"):
                names.append(t[1])
                par.append(st[-1] if st else -1)
                st.append(len(names) - 1)
            elif t[0] == "End":
                st.append(None)
            elif t[0] == "OFFSET" and st[-1] is not None:
                off.append([float(x) for x in t[1:4]])
            elif t[0] == "CHANNELS":
                ch.append(t[2:])
            elif t[0] == "}":
                st.pop()
        i += 1
    n, dt = int(lines[i + 1].split()[1]), float(lines[i + 2].split()[2])
    D = np.array([[float(x) for x in l.split()] for l in lines[i + 3:i + 3 + n]])
    P, G, rest, c = np.zeros((n, len(names), 3)), np.zeros((n, len(names), 3, 3)), np.zeros((len(names), 3)), 0
    for j in range(len(names)):
        o, seq, ang = np.tile(np.array(off[j]), (n, 1)), "", []
        for k in ch[j]:
            if k.endswith("position"):
                o[:, "XYZ".index(k[0])] = D[:, c]
            else:
                seq += k[0]
                ang.append(D[:, c])
            c += 1
        q = Rotation.from_euler(seq, np.stack(ang, 1), degrees=True).as_matrix()
        p = par[j]
        rest[j] = off[j] if p < 0 else rest[p] + off[j]
        P[:, j] = o if p < 0 else P[:, p] + np.einsum("nij,nj->ni", G[:, p], o)
        G[:, j] = q if p < 0 else G[:, p] @ q
    return Take(1.0 / dt, names, rest / 100.0, P / 100.0, G)


def at(t: Take, name):
    return t.P[:, t.names.index(name)]


def facing(t: Take, i=0):
    """Yaw of the pelvis at frame i (0 = +z)."""
    f = t.G[i, t.names.index("Hips")] @ [0, 0, 1]
    return np.arctan2(f[0], f[2])


def turned(t: Take, yaw):
    R = Rotation.from_euler("Y", -yaw).as_matrix()
    c = at(t, "Hips")[0] * [1, 0, 1]
    return Take(t.fps, t.names, t.rest, (t.P - c) @ R.T, R @ t.G)


_CMU = {"LowerBack": "Spine1", "Spine1": "Chest", "Neck1": "Neck2"}
for _S in ("Left", "Right"):
    _CMU.update({_S + "UpLeg": _S + "Leg", _S + "Leg": _S + "Shin", _S + "HandIndex1": _S + "HandMiddle1"})


def load_cmu(path, yaw=0.0) -> Take:
    """A Carnegie Mellon take (cgspeed BVH) with the joint names and size used here, turned by `yaw` degrees.
    The files themselves must stay out of the repository; games may ship what is fitted from them."""
    t = load_take(path)
    k = 1.55 / (t.rest[t.names.index("Head"), 1] - t.rest[t.names.index("LeftFoot"), 1])
    rest = t.rest * k
    Y = Rotation.from_euler("Y", yaw, degrees=True).as_matrix()
    return Take(t.fps, [_CMU.get(n, n) for n in t.names], rest - [0, rest[:, 1].min(), 0], (t.P * k) @ Y.T, Y @ t.G)


def fit_facing(t: Take, bind, frames, fps, window, **kw):
    """fit(), but the take keeps its own heading (a side-on swing must not be turned to face the target)."""
    Q, H = fit(t, bind, frames, fps, window=window, **kw)
    Y = Rotation.from_euler("Y", facing(t, window[0]))
    Q[:, 0] = (Y * Rotation.from_quat(Q[:, 0])).as_quat()
    return Q, H @ Y.as_matrix().T


def mirrored(t: Take):
    """Left and right swapped, for a take that uses the other hand."""
    M = np.diag([-1.0, 1.0, 1.0])
    swap = {"Left": "Right", "Right": "Left"}
    names = [next((b + n[len(a):] for a, b in swap.items() if n.startswith(a)), n) for n in t.names]
    return Take(t.fps, names, t.rest @ M, t.P @ M, M @ t.G @ M)


def find_loop(t: Take, lo, hi, skip=3):
    """Best stride cycle between lo and hi seconds long. -> (start, end) frames."""
    keys = [k for k in t.names if k in ("LeftFoot", "RightFoot", "LeftHand", "RightHand", "Head", "LeftShin", "RightShin")]
    X = np.concatenate([at(t, k) - at(t, "Hips") for k in keys], 1)
    X = np.concatenate([X, np.gradient(X, axis=0) * 4], 1)
    best = None
    for a in range(skip, len(X) - int(lo * t.fps)):
        for b in range(a + int(round(lo * t.fps)), min(len(X) - 1, a + int(round(hi * t.fps))) + 1):
            e = np.linalg.norm(X[a] - X[b])
            if best is None or e < best[0]:
                best = (e, a, b)
    return best[1], best[2]


def _resample(t: Take, x):
    x = np.clip(x, 0, len(t.P) - 1)
    i = np.minimum(x.astype(int), len(t.P) - 2)
    f = (x - i)[:, None, None]
    P = t.P[i] * (1 - f) + t.P[i + 1] * f
    G = np.stack([Slerp(np.arange(len(t.P)), Rotation.from_matrix(t.G[:, j]))(x).as_matrix() for j in range(len(t.names))], 1)
    return Take(t.fps, t.names, t.rest, P, G)


def fit(t: Take, bind, frames, fps=30.0, window=None, contact=None, take_contact=None, loop=False, travel=0.0, smooth=0.0,
        wrist_limit=38.0, carry=0.0, snap=0.0):
    """-> (local quaternions (n, 18, 4) xyzw, hips translation (n, 3)) for the game's 18 main joints.

    bind: joint -> bind position (unrotated bind frames).  window: (first, last) take frames.  contact seconds in the clip lands
    on take frame `take_contact`.  snap: how much quicker the take plays through the contact (0 = even).  carry: 0..1, hold the hurley forward and down in one hand (running).  travel: share of the take's own ground movement kept (the game moves the player itself)."""
    a, b = window or (0, len(t.P) - 1)
    t = turned(t, facing(t, a))
    n = frames
    s = np.arange(n) / fps
    if contact is None:
        x = a + (b - a) * s / s[-1]
    else:
        x = np.interp(s, [0, contact, s[-1]], [a, take_contact, b])
        if snap:                                              # quicker through the hit, slower either side; ends stay put
            f = np.linspace(0, s[-1], 2001)
            w = np.cumsum(1 + snap * np.exp(-((f - contact) / 0.06) ** 2))
            x = np.interp(np.interp(s, f, w), [w[0], np.interp(contact, f, w), w[-1]], [a, take_contact, b])
    r = _resample(t, x)
    ix = {k: i for i, k in enumerate(t.names)}
    W = np.zeros((n, len(ORDER), 3, 3))
    for j, g in enumerate(ORDER[:-1]):
        src, child = MAP[g]
        A = np.eye(3)
        if child:
            want = t.rest[ix[child]] - t.rest[ix[src]]
            kid = next(k for k, p in PARENT.items() if p == g) if g[2:] != "hand" else None
            have = bind[kid] - bind[g] if kid else bind[g] - bind[PARENT[g]]
            A = minrot(have, want)
        W[:, j] = r.G[:, ix[src]] @ A
    # the hurley: along the two-handed grip when both hands are on it, else across the palm
    jh, jl = ORDER.index("R_hand"), ORDER.index("hurley")
    d = bind["R_hand"] - bind["R_fore"]
    d /= np.linalg.norm(d)
    palm = r.G[:, ix["RightHand"]] @ (np.array([-0.62, 0.0, 0.78]))
    gap = r.P[:, ix["LeftHandMiddle1"]] - r.P[:, ix["RightHandMiddle1"]]
    dist = np.linalg.norm(gap, axis=1)
    both = gaussian_filter1d(np.clip((0.30 - dist) / 0.10, 0, 1), 2)[:, None]
    axis = gap / np.maximum(dist, 1e-6)[:, None]
    axis = axis * np.where((axis * palm).sum(1) < 0, -1, 1)[:, None]
    u = palm * (1 - both * 0.85) + axis * both * 0.85
    if carry:
        fa = r.G[:, ix["RightForeArm"]] @ np.array([-1.0, 0.0, 0.0])
        trail = fa * 0.80 + np.array([-0.10, -0.42, 0.42])
        u = u * (1 - carry) + trail / np.linalg.norm(trail, axis=1, keepdims=True) * carry
    u = gaussian_filter1d(u, 1.0, axis=0, mode="wrap" if loop else "nearest")
    u /= np.linalg.norm(u, axis=1, keepdims=True)
    for i in range(n):
        now = W[i, jh] @ d
        full = Rotation.from_matrix(minrot(now, u[i]))
        ang = np.degrees(full.magnitude())
        part = Rotation.from_rotvec(full.as_rotvec() * min(1.0, wrist_limit / max(ang, 1e-6)))
        W[i, jh] = part.as_matrix() @ W[i, jh]
        W[i, jl] = minrot(W[i, jh] @ d, u[i]) @ W[i, jh]
    hips = r.P[:, ix["Hips"]].copy()
    drift = np.linspace(0, 1, n)[:, None] * (hips[-1] - hips[0])
    hips[:, [0, 2]] -= (hips[0] + drift * (1 - travel))[:, [0, 2]]
    hips[:, 1] += bind["hips"][1] - t.rest[ix["Hips"]][1]
    Q = np.zeros((n, len(ORDER), 4))
    for j, g in enumerate(ORDER):
        p = PARENT[g]
        L = W[:, j] if p is None else np.transpose(W[:, ORDER.index(p)], (0, 2, 1)) @ W[:, j]
        Q[:, j] = Rotation.from_matrix(L).as_quat()
    if loop:
        Q, hips = _close(Q, hips)
    for j in range(Q.shape[1]):                               # keep neighbouring keys on the same side
        for i in range(1, n):
            if Q[i, j] @ Q[i - 1, j] < 0:
                Q[i, j] *= -1
    if smooth:
        Q = gaussian_filter1d(Q, smooth, axis=0, mode="wrap" if loop else "nearest")
        Q /= np.linalg.norm(Q, axis=2, keepdims=True)
    # stand on the turf: the lowest ankle of the clip sits at the bind ankle height
    y = foot_heights(Q, hips, bind)
    # (clips that go to ground are placed by their standing part)
    hips[:, 1] += bind["L_foot"][1] - np.percentile(y.min(1), 12)
    return Q, hips


def reach_down(Q, hips, bind, fps, contact, drop, lean, before=0.16, after=0.14):
    """Bend the knees (drop, metres) and back (lean, degrees) round `contact` so a swing taken from a longer club or a higher
    ball meets one near the turf.  The feet stay where they are; the clip's ends are untouched."""
    s = np.arange(len(Q)) / fps - contact
    w = np.exp(-(s / np.where(s < 0, before, after)) ** 2)
    P, G = world(Q, hips, bind)
    J = ORDER.index
    out, hips = G.copy(), hips - np.outer(w * drop, [0, 1, 0])
    k = int(round(contact * fps))
    aim = (P[k, J("R_hand")] - P[k, J("hips")]) * [1, 0, 1]
    axis = np.cross([0, 1, 0], aim / np.linalg.norm(aim))
    upper = [j for j in ORDER if j not in ("hips", "spine") and not j.endswith(("thigh", "shin", "foot"))]
    for i in range(len(Q)):
        full = Rotation.from_rotvec(axis * np.radians(lean) * w[i]).as_matrix()
        half = Rotation.from_rotvec(axis * np.radians(lean) * w[i] / 2).as_matrix()
        out[i, J("spine")] = half @ G[i, J("spine")]
        for j in upper:
            out[i, J(j)] = full @ G[i, J(j)]
        for sd in ("L_", "R_"):
            T, S, F = J(sd + "thigh"), J(sd + "shin"), J(sd + "foot")
            h, a = P[i, T] - [0, w[i] * drop, 0], P[i, F]
            l1, l2 = np.linalg.norm(P[i, S] - P[i, T]), np.linalg.norm(P[i, F] - P[i, S])
            e = np.linalg.norm(a - h)
            u = (a - h) / e
            e = min(e, (l1 + l2) * 0.999)
            pole = P[i, S] - (P[i, T] + P[i, F]) / 2 + G[i, J("hips")] @ [0, 0, 0.05]
            pole = pole - u * (pole @ u)
            c = (l1 * l1 + e * e - l2 * l2) / (2 * l1 * e)
            knee = h + l1 * (u * c + pole / np.linalg.norm(pole) * np.sqrt(max(0.0, 1 - c * c)))
            for j, was, now in ((T, P[i, S] - P[i, T], knee - h), (S, P[i, F] - P[i, S], a - knee)):
                out[i, j] = minrot(was / np.linalg.norm(was), now / np.linalg.norm(now)) @ G[i, j]
    q = np.zeros_like(Q)
    for j, g in enumerate(ORDER):
        L = out[:, j] if PARENT[g] is None else np.transpose(out[:, J(PARENT[g])], (0, 2, 1)) @ out[:, j]
        q[:, j] = Rotation.from_matrix(L).as_quat()
    q *= np.where((q * Q).sum(2, keepdims=True) < 0, -1, 1)
    return q, hips


def _close(Q, hips):
    """Spread the leftover difference between the last and first key over the loop."""
    n = len(Q)
    k = np.linspace(0, 1, n)
    for j in range(Q.shape[1]):
        d = (Rotation.from_quat(Q[0, j]) * Rotation.from_quat(Q[-1, j]).inv()).as_rotvec()
        w = np.where(k > 0.5, (k - 0.5), 0) * 1.0
        v = np.where(k <= 0.5, -(0.5 - k), 0) * 1.0
        Q[:, j] = (Rotation.from_rotvec(d[None] * (w + v)[:, None]) * Rotation.from_quat(Q[:, j])).as_quat()
    e = hips[0] - hips[-1]
    hips = hips + (k - 0.5)[:, None] * e
    return Q, hips


def world(Q, hips, bind):
    """Forward kinematics on the game skeleton. -> (positions (n,18,3), rotations)."""
    n = len(Q)
    P, G = np.zeros((n, len(ORDER), 3)), np.zeros((n, len(ORDER), 3, 3))
    for j, g in enumerate(ORDER):
        L = Rotation.from_quat(Q[:, j]).as_matrix()
        p = PARENT[g]
        if p is None:
            P[:, j], G[:, j] = hips, L
        else:
            k = ORDER.index(p)
            P[:, j] = P[:, k] + G[:, k] @ (bind[g] - bind[p])
            G[:, j] = G[:, k] @ L
    return P, G


def foot_heights(Q, hips, bind):
    P, _ = world(Q, hips, bind)
    return P[:, [ORDER.index("L_foot"), ORDER.index("R_foot")], 1]
