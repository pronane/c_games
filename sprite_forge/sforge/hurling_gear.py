"""A hurler's helmet, faceguard and hurley, built in code (from Hurling 3D).

No maker's design or mark. Colours are plain RGB, 0 to 1; everything is metres, y up, facing +z.
`helmet` is shaped from a player's own head, so it fits any hero herofit can load."""
from __future__ import annotations

import numpy as np

from .herofit import Tubes


def hurley(tb, top, along, wood, grip, bone="hurley"):
    """A hurley into `tb` (herofit.Tubes): `top` is where the hand holds it, `along` points down the stick to the bas. Metres."""
    d, h0 = np.array(along, float), np.array(top, float)
    face = np.array([0.0, 0.0, 1.0])                          # flat of the bas looks forward
    across = np.cross(d, face)
    t = np.array([-0.075, -0.062, 0.0, 0.25, 0.44, 0.54, 0.61, 0.67, 0.715, 0.74])
    wide = np.array([0.017, 0.014, 0.0135, 0.0145, 0.019, 0.030, 0.048, 0.061, 0.056, 0.032])   # 12 cm bas; the rules allow 13
    thick = np.array([0.013, 0.011, 0.0105, 0.010, 0.009, 0.0085, 0.0075, 0.0065, 0.006, 0.004])
    bend = np.array([0, 0, 0, 0, 0.002, 0.007, 0.016, 0.025, 0.030, 0.033])
    path = h0 + d * t[:, None] + across * bend[:, None]
    grain = np.outer(0.95 + 0.05 * np.sin(np.arange(len(t)) * 2.1), wood)
    tb.tube(path, wide, thick, grain, bone, 10, up=face)
    g = np.linspace(-0.070, 0.17, 15)
    tb.tube(h0 + d * g[:, None], 0.0165 + 0.0012 * (np.arange(15) % 2), 0.0140 + 0.0012 * (np.arange(15) % 2), grip, bone, 8, up=face)
    for a in (0.60, 0.665):                                   # the metal bands round the bas
        k = np.interp([a, a + 0.012], t, wide) + 0.0012
        c = h0 + d * np.array([[a], [a + 0.012]]) + across * np.interp([a, a + 0.012], t, bend)[:, None]
        tb.tube(c, k, np.interp([a, a + 0.012], t, thick) + 0.0012, (0.62, 0.64, 0.66), bone, 10, up=face)


def helmet(head_V, shell_col, cage_col, bars=5, bone="head", floor=None):
    """A hurling helmet: close to the head, no peak (a peak reads as a batting helmet), a raised band over the crown and one
    each side, vent slots between them, and a full steel cage fixed to the outside of the shell from brow to chin.
    -> (shell, cage, tuck): tuck(P) -> (points drawn in under the shell, mask of the ones it hides).
    `floor` is the height of the head joint: nothing below it is touched."""
    floor = head_V[:, 1].min() if floor is None else floor
    top = head_V[:, 1].max()
    crown = head_V[head_V[:, 1] > top - 0.13]
    c = np.array([0.0, top - 0.115, (crown[:, 2].max() + crown[:, 2].min()) / 2])
    A, E = 48, 13
    az = np.arange(A) * 2 * np.pi / A                         # 0 = front
    # big hair is flattened, so the shell is the size of a head
    size = np.array([0.090, 0.112, 0.108])
    X = head_V - c
    rad = np.linalg.norm(X, axis=1)
    D = X / np.maximum(rad[:, None], 1e-9)
    ell = lambda d: 1 / np.linalg.norm(d / size, axis=-1)  # noqa: E731
    rad = np.minimum(rad, ell(D))
    f, sd = np.clip(np.cos(az), 0, 1) ** 1.5, np.abs(np.sin(az)) ** 3
    rim = np.radians(20 * f - 36 * sd - 30 * np.clip(-np.cos(az), 0, 1))         # brow, ears, nape
    t = np.linspace(0, 1, E)
    el = rim[None] + (np.pi / 2 - 0.02 - rim[None]) * t[:, None]
    ray = lambda a, e: np.stack([np.cos(e) * np.sin(a), np.sin(e), np.cos(e) * np.cos(a)], -1)  # noqa: E731
    dirs = ray(np.broadcast_to(az, el.shape), el)
    up = D[:, 1] > -0.65
    cosd = dirs.reshape(-1, 3) @ D[up].T
    R = np.where(cosd > np.cos(np.radians(10)), rad[up][None], 0).max(1).reshape(E, A)
    R[R == 0] = np.median(rad[up])
    R = np.maximum(R, 0.93 * ell(dirs))
    for _ in range(4):
        R = 0.5 * R + 0.25 * (np.roll(R, 1, 1) + np.roll(R, -1, 1))
        R[1:-1] = 0.5 * R[1:-1] + 0.25 * (R[2:] + R[:-2])
    R = (R + R[:, (-np.arange(A)) % A]) / 2 + 0.009
    P = c + dirs * R[..., None]
    band = np.abs(P[..., 0])                                  # metres from the middle line
    raised = np.clip((0.021 - band) / 0.004, 0, 1) + np.clip((0.011 - np.abs(band - 0.062)) / 0.004, 0, 1)
    raised *= np.clip(t / 0.12, 0, 1)[:, None]
    P = P + dirs * (0.0045 * np.clip(raised, 0, 1))[..., None]
    lip = c + dirs[0] * (R[0] - 0.013)[:, None]
    V = np.concatenate([lip, P.reshape(-1, 3), [c + [0, R[-1].mean() + 0.0045, 0]]])
    F = []
    for i in range(E):
        for j in range(A):
            a, b = i * A + j, i * A + (j + 1) % A
            F += [(a, b, a + A), (b, b + A, a + A)]
    F += [(E * A + j, E * A + (j + 1) % A, len(V) - 1) for j in range(A)]
    F = np.array(F)
    n = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    if (n * (V[F].mean(1) - c)).sum() < 0:
        F = F[:, ::-1]
    shell_col = np.asarray(shell_col, float)
    col = np.tile(shell_col, (len(V), 1))
    col[A:-1] *= (0.80 + 0.20 * np.clip(raised, 0, 1)).reshape(-1, 1)
    col[:A] = 0.06
    tb = Tubes()
    tb.add(V, F, np.clip(col, 0, 1), bone)

    def on(a, e, out):
        """Point `out` metres off the shell at azimuth a, elevation e (radians)."""
        a, e = np.broadcast_arrays(np.asarray(a, float), np.asarray(e, float))
        r0 = np.interp(a, np.r_[az, 2 * np.pi], np.r_[rim, rim[0]], period=2 * np.pi)
        v = np.clip((e - r0) / (np.pi / 2 - 0.02 - r0), 0, 1) * (E - 1)
        u = (a % (2 * np.pi)) / (2 * np.pi) * A
        i, j = np.minimum(v.astype(int), E - 2), u.astype(int) % A
        fi, fj, k = v - i, u - u.astype(int), (j + 1) % A
        r = (R[i, j] * (1 - fi) + R[i + 1, j] * fi) * (1 - fj) + (R[i, k] * (1 - fi) + R[i + 1, k] * fi) * fj
        return c + ray(a, e) * (r + out)[..., None]

    vent = (0.045, 0.045, 0.05)
    for s in (-1, 1):
        for q in (0.10, 0.36, 0.62):                          # slots along the groove each side of the middle band
            z = np.linspace(q - 0.09, q + 0.09, 5) * np.pi    # over the crown, front to back
            d = np.stack([np.full(5, s * 0.33), np.sin(z * 0.92 + 0.35), np.cos(z * 0.92 + 0.35)], 1)
            d /= np.linalg.norm(d, axis=1, keepdims=True)
            path = on(np.arctan2(d[:, 0], d[:, 2]), np.arcsin(d[:, 1]), 0.0)
            tb.tube(path, 0.0052, 0.0016, vent, bone, 6, up=d[2])
        for a in (1.05, 1.55, 2.05):                          # and three upright ones above the ear
            tb.tube(on(s * a, np.linspace(0.10, 0.42, 4), 0.0), 0.0050, 0.0016, vent, bone, 6, up=ray(np.array(s * a), np.array(0.2)))
    # the cage: side to side round the outside of the shell, standing off the face
    cage = Tubes()
    low = head_V[:, 1].min()
    fix = rim[0] + np.radians(9)                              # the top bar is bolted across the front of the shell
    brow, chin = on(0.0, fix, 0.004)[1], c[1] - 0.135
    face = head_V[(head_V[:, 2] > c[2]) & (head_V[:, 1] > low + 0.02) & (head_V[:, 1] > chin) & (head_V[:, 1] < brow)]
    zs = on(0.0, fix, 0.004)[2]
    zf = max(face[:, 2].max() + 0.026, zs)
    half = np.abs(P[0, A // 4, 0]) + 0.004
    ang = np.linspace(-1.50, 1.50, 15)

    def across(y, a):
        q = np.clip((brow - y) / (brow - chin), 0, 1)
        w = 1.0 - 0.30 * q ** 2.2                             # narrows to the chin
        k = np.clip(q / 0.30, 0, 1)
        front = zs + (zf - zs) * k * k * (3 - 2 * k)          # on the shell at the brow, then out past the nose
        z = c[2] + (front - c[2]) * (1.0 - 0.10 * q ** 3) * np.cos(a)
        return np.stack(np.broadcast_arrays(half * w * np.sin(a), y, z), -1)

    for i, y in enumerate(np.linspace(brow, chin, bars)):
        thick = 0.0032 if i in (0, bars - 1) else 0.0026
        cage.tube(across(y, ang if i < bars - 1 else ang * 0.75), thick, thick, cage_col, bone, 5, up=(0, 1, 0), cap=False)
    for a in (-1.12, -0.68, -0.23, 0.23, 0.68, 1.12):
        cage.tube(across(np.linspace(brow, chin, 7), np.full(7, a)), 0.0024, 0.0024, cage_col, bone, 5, cap=False)
    for s in (-1, 1):                                         # the back edge of the cage, the fixing at the temple, and the chin strap
        p = across(np.array([brow, brow - 0.03]), np.full(2, s * 1.50))
        cage.tube(across(np.linspace(brow, brow + (chin - brow) * (bars - 2) / (bars - 1), 6), np.full(6, s * 1.46)), 0.0028, 0.0028, cage_col, bone, 5, cap=False)
        tb.tube(p, 0.009, 0.004, (0.07, 0.07, 0.08), bone, 6, up=(1, 0, 0))
        a0, a1 = np.array([s * half * 0.93, c[1] - 0.055, c[2] + 0.01]), np.array([s * 0.030, chin - 0.004, c[2] + 0.075])
        cage.tube(np.stack([a0 + (a1 - a0) * q for q in (0, 0.5, 1)]), 0.0060, 0.0018, (0.07, 0.07, 0.08), bone, 4, up=(1, 0, 0), cap=False)

    def tuck(Q):
        X = Q - c
        r = np.linalg.norm(X, axis=1)
        d = X / np.maximum(r[:, None], 1e-9)
        e, a = np.arcsin(np.clip(d[:, 1], -1, 1)), np.arctan2(d[:, 0], d[:, 2])
        lim = np.interp(a, np.r_[az, 2 * np.pi], np.r_[rim, rim[0]], period=2 * np.pi)
        inner = np.linalg.norm(on(a, e, -0.006) - c, axis=1)
        w = np.clip((e - lim + 0.22) / 0.16, 0, 1) * (Q[:, 1] > floor)   # eased in just below the rim
        return c + d * np.where(r > inner, r + (inner - r) * w, r)[:, None], (e > lim + 0.16) & (Q[:, 1] > floor)

    return tb, cage, tuck
