"""A clean neckline and a real ribbed collar for a tailored shirt.

Tailored shirts ended at the neck in the staircase of the mesh they came from, with the turned-in lip poking through and
an opening far wider than a neck; the "collar" was a rectangle of trim painted on it.  Here the ragged edge is cut away
along a smooth curve, the shirt is carried on over the shoulders to the neck, and a rib is built round it.

    shirt = collar(parts["jersey"], parts["body"], neck_joint)

Everything is found along rays from a point low in the neck, so each direction meets the shirt and the body once.
"""
from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

from . import tailor as T


@dataclass
class Neck:
    front: float = -.046         # height of the neckline below (-) or above the neck joint at the throat (m)
    side: float = .008
    back: float = .013
    rib: float = .020            # height of the collar
    stand: float = .0065         # how far the cloth stands off the skin
    thick: float = .0035
    columns: int = 29
    cloth: tuple = (.34, .67, 1.)                # rings between the shirt and the neckline
    rib_rings: tuple = (0., .6, 1.03, .5)   # outside up, over the edge and in again (the last two are inside)
    trim_uv: tuple = (.02, .48, .722, .745)      # a patch of the kit atlas that is all trim (the cuffs)


def _polar(P, c):
    d = P - c; r = np.linalg.norm(d, axis=1)
    return np.arctan2(d[:, 0], d[:, 2]), np.arccos(np.clip(d[:, 1] / np.maximum(r, 1e-9), -1, 1)), r


def _dir(th, ph):
    return np.stack([np.sin(ph) * np.sin(th), np.cos(ph), np.sin(ph) * np.cos(th)], -1)


def _surface(mesh_V, mesh_F, c):
    """f(theta, phi) -> the outermost point of the mesh along each ray (nan where there is none);
    how far it looks stops short of the chin in front and reaches the shoulders at the sides."""
    import open3d as o3d
    s = o3d.t.geometry.RaycastingScene(); s.add_triangles(o3d.core.Tensor(mesh_V.astype(np.float32)), o3d.core.Tensor(mesh_F.astype(np.uint32)))

    def f(th, ph):
        d = _dir(th, ph); shape = d.shape[:-1]; d = d.reshape(-1, 3); low = np.clip((np.degrees(np.ravel(ph)) - 38) / 22, 0, 1)
        reach = np.where(np.cos(np.ravel(th)) > .3, .165, .205) + .09 * low; t = np.zeros(len(d)); best = np.full(len(d), np.nan)
        for _ in range(8):
            h = s.cast_rays(o3d.core.Tensor(np.c_[c + d * t[:, None], d].astype(np.float32)))["t_hit"].numpy(); t = t + h
            ok = np.isfinite(t) & (t < reach)
            best[ok] = t[ok]; t = np.where(ok, t + 1e-4, 9.)
        return (c + d * best[:, None]).reshape(shape + (3,)), best.reshape(shape)
    return f


def _smooth(x, n):
    k = np.hanning(2 * n + 3)[1:-1]; k /= k.sum()
    return np.convolve(np.r_[x[-n:], x, x[:n]], k, "valid")


def _level(V, F, c, th, y):
    """How far the skin is from the neck's axis at height y(theta), measured level."""
    import open3d as o3d
    s = o3d.t.geometry.RaycastingScene(); s.add_triangles(o3d.core.Tensor(V.astype(np.float32)), o3d.core.Tensor(F.astype(np.uint32)))
    d = _dir(th, np.full(len(th), math.pi / 2)); o = np.stack([np.zeros(len(th)), y, np.full(len(th), c[2])], 1); h = s.cast_rays(o3d.core.Tensor(np.c_[o, d].astype(np.float32)))["t_hit"].numpy()
    return np.where(h < .13, h, np.nan)


def _even(th, y, order):
    """A smooth left-right symmetric curve through y(theta), ignoring holes and bumps."""
    A = np.stack([np.cos(k * th) for k in range(order + 1)], 1); ok = np.isfinite(y); w = ok.astype(float); y = np.where(ok, y, 0)
    for _ in range(25):
        q = np.linalg.lstsq(np.r_[A * w[:, None], .05 * np.diag(np.arange(order + 1.) ** 2)], np.r_[y * w, np.zeros(order + 1)], rcond=None)[0]; e = np.abs(A @ q - y); w = np.where(ok, 1 / np.sqrt(1 + (e / .002) ** 2), 0)
    return A @ q


def _clip(p, s):
    """The part of the shirt where s > 0, cut exactly along s = 0.  -> Part, mask of the vertices on the cut."""
    F = p.F; keep = (s[F] > 0).all(1); mixed = (s[F] > 0).any(1) & ~keep
    cols = [np.asarray(x, float) for x in (p.V, p.N, p.UV, p.W)] + [p.UV2 if p.UV2 is not None else np.zeros((len(p.V), 2))]
    new = [[] for _ in cols]; J = []; made = {}; extra = []; n0 = len(p.V)

    def cut(a, b):
        k = (min(a, b), max(a, b))
        if k not in made:
            a, b = k; t = s[a] / (s[a] - s[b]); made[k] = n0 + len(J)
            for c_, o in zip(cols, new):
                o.append(c_[a] * (1 - t) + c_[b] * t)
            w = {}
            for v, m in ((a, 1 - t), (b, t)):
                for q, x in zip(p.J[v], p.W[v]):
                    w[int(q)] = w.get(int(q), 0) + m * x
            top = sorted(w.items(), key=lambda x: -x[1])[:4]; top += [(0, 0.)] * (4 - len(top))
            J.append([q for q, _ in top]); new[3][-1] = np.array([x for _, x in top]) / max(sum(x for _, x in top), 1e-9)
        return made[k]
    for f in F[mixed]:
        poly = []
        for a, b in zip(f, np.roll(f, -1)):
            if s[a] > 0:
                poly.append(int(a))
            if (s[a] > 0) != (s[b] > 0):
                poly.append(cut(int(a), int(b)))
        extra += [(poly[0], poly[k], poly[k + 1]) for k in range(1, len(poly) - 1)]
    V, N, UV, W, UV2 = (np.r_[c_, np.array(o).reshape(-1, c_.shape[1])] for c_, o in zip(cols, new))
    JJ = np.r_[p.J, np.array(J, int).reshape(-1, 4)]; FF = np.r_[F[keep], np.array(extra, np.int64).reshape(-1, 3)]
    u, inv = np.unique(FF, return_inverse=True)
    return T.Part(p.name, V[u], N[u], UV[u], JJ[u], W[u], inv.reshape(-1, 3), material=p.material, UV2=None if p.UV2 is None else UV2[u]), u >= n0


def collar(shirt, body, joint, neck_id, cfg: Neck = Neck()):
    """-> the shirt with a clean neckline and a rib; `joint` is the neck joint, `neck_id` its number."""
    c = np.array([0., joint[1] - .115, joint[2] + .004]); th0 = np.linspace(-math.pi, math.pi, 144, endpoint=False)
    # ---- where the old opening ends, all round
    can = T.weld(shirt.V); F = can[shirt.F]; d = np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]])
    _, inv, num = np.unique(np.sort(d, 1), axis=0, return_inverse=True, return_counts=True)
    op = d[num[inv.ravel()] == 1]; op = op[(shirt.V[op][..., 1] > joint[1] - .10).all(1)]              # the neck's own loop, not an open sleeve seam
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    lab = connected_components(coo_matrix((np.ones(len(op)), (op[:, 0], op[:, 1])), shape=(len(shirt.V),) * 2), directed=False)[1]
    b = np.unique(op); b = b[_polar(shirt.V[b], c)[1] < math.radians(62)]; b = b[lab[b] == np.bincount(lab[b]).argmax()] if len(b) else b
    et, ep, _ = _polar(shirt.V[b], c); st, sp, sr = _polar(shirt.V, c)
    edge = np.array([max(ep[np.abs((et - t + math.pi) % (2 * math.pi) - math.pi) < .22], default=np.nan) for t in th0])
    edge = np.interp(th0, th0[~np.isnan(edge)], edge[~np.isnan(edge)], period=2 * math.pi)
    cut0 = _smooth(np.maximum.reduce([np.roll(edge, k) for k in range(-4, 5)]), 9) + math.radians(9)      # past the lip and the ragged teeth
    at = lambda f, t: np.interp(t, th0, f, period=2 * math.pi)                                            # noqa: E731
    kept, _ = _clip(shirt, np.where(shirt.V[:, 1] > joint[1] - .16, sp - at(cut0, st), 1.))
    # ---- the loop of the cut, in order
    can = T.weld(kept.V); F = can[kept.F]; d = np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]])
    _, inv, num = np.unique(np.sort(d, 1), axis=0, return_inverse=True, return_counts=True); o = d[num[inv.ravel()] == 1]
    kt, kp, _ = _polar(kept.V, c); o = o[(np.abs(kp[o] - at(cut0, kt[o])) < .09).all(1) & (kept.V[o][..., 1] > joint[1] - .16).all(1)]
    loop = np.unique(o); loop = loop[np.argsort(kt[loop])]
    # ---- the body under it and the new neckline
    f = _surface(body.V, body.F, c); n = cfg.columns; th = -math.pi + (np.arange(n) + .5) * 2 * math.pi / n
    
    k = np.cos(th); want = joint[1] + np.where(k > 0, cfg.side + (cfg.front - cfg.side) * np.abs(k) ** 1.6, cfg.side + (cfg.back - cfg.side) * np.abs(k))
    start = at(cut0, th)

    def skin_at(y):                                                   # round the neck at the heights y(theta), measured level: the neck leans, rays from below graze its back
        real = _level(body.V, body.F, c, th, y); fit = _even(th, real, 4); real = np.where(np.isfinite(real), np.minimum(real, fit + .02), fit)
        return np.maximum(fit, _smooth(np.maximum.reduce([real, np.roll(real, 1), np.roll(real, -1)]), 1))

    def point(y, r_):
        return np.stack([np.sin(th) * r_, y, np.cos(th) * r_ + c[2]], 1)
    # the shirt goes on to the neck: from its own surface and slope at the cut to the neck's at the neckline
    g = _surface(shirt.V, shirt.F, c); lr = np.interp(th, kt[loop], np.linalg.norm(kept.V[loop] - c, axis=1), period=2 * math.pi); lr = _smooth(lr, 1)
    h_ = math.radians(5); out_r = _even(th, g(th, start + h_)[1], 6); in_r = _even(th, g(th, start)[1], 6); s0 = np.clip((in_r - out_r) / h_, -.25, .25)      # dr against phi going up
    for _ in range(25):                                               # the neckline stays above the edge the shirt was cut at,
        low = _polar(point(want, skin_at(want) + cfg.stand), c)[1] > start - math.radians(6)
        low |= (skin_at(want) > np.maximum(skin_at(want + cfg.rib) + .010, .068)) & (want < joint[1] + .03) & (np.abs(np.cos(th)) < .8)      # and off the slope of the shoulders
        if not low.any():
            break
        want = want + .003 * _smooth(low.astype(float), 3)
    P1 = point(want, skin_at(want) + cfg.stand); P2 = point(want + .012, skin_at(want + .012) + cfg.stand); line, r1 = _polar(P1, c)[1:]; l2, r2 = _polar(P2, c)[1:]
    s1 = np.clip((r2 - r1) / np.maximum(line - l2, .02), -.25, .25); wide = start - line
    rows, kind = [], []
    for a in cfg.cloth:
        p_ = start * (1 - a) + line * a; a2, a3 = a * a, a * a * a
        rr = (2 * a3 - 3 * a2 + 1) * lr + (a3 - 2 * a2 + a) * wide * s0 + (3 * a2 - 2 * a3) * r1 + (a3 - a2) * wide * s1
        skin = f(th, p_)[1]; skin = np.where(np.isfinite(skin), np.minimum(skin + cfg.stand, rr + .03), rr); rr = np.maximum(rr, _smooth(np.maximum.reduce([skin, np.roll(skin, 1), np.roll(skin, -1)]), 1)) if a < 1 else rr
        rows.append(c + _dir(th, p_) * rr[:, None]); kind.append("cloth")
    for i, a in enumerate(cfg.rib_rings):
        k = len(cfg.rib_rings) - i; off = cfg.stand - .003 if k == 1 else cfg.stand + cfg.thick * (.4 if k == 2 else 1.25 if 0 < a < .9 else 1.)
        y = want + cfg.rib * a; rows.append(point(y, skin_at(y) + off)); kind.append("rib")
    # ---- triangles: ragged loop -> even columns -> rib
    V = [kept.V]; UV = [kept.UV]; J = [kept.J]; W = [kept.W]; tri = []; count = len(kept.V)
    near = loop[[np.abs((kt[loop] - t + math.pi) % (2 * math.pi) - math.pi).argmin() for t in th]]
    high = shirt.V[:, 1] > joint[1] - .25; fr = high & (shirt.UV[:, 0] < .5) & (shirt.UV[:, 1] < .5); fit = np.polyfit(shirt.V[fr, 1], shirt.UV[fr, 1], 1)

    def uv_of(P, back):
        a = np.arctan2(P[:, 0], P[:, 2] - .02); v = np.clip(np.polyval(fit, P[:, 1]), .002, .498)
        u = .5 + a / math.pi if not back else .5 - np.arctan2(P[:, 0], -(P[:, 2] - .02)) / math.pi
        return np.stack([np.clip(u, .01, .99) * .5 + (.5 if back else 0), v], 1)

    def add(P, uv, w):
        nonlocal count
        ids = np.arange(count, count + len(P)); count += len(P); V.append(P); UV.append(uv)
        Jn, Wn = kept.J[near].copy() if len(P) == n else kept.J[loop].copy(), (kept.W[near] if len(P) == n else kept.W[loop]).copy()
        if w:                                                          # towards the neck the cloth goes a little with it
            Wn = Wn * (1 - w); small = Wn.argmin(1); has = (Jn == neck_id) & (Wn > 0); r = np.arange(len(P))
            hit = has.any(1); slot = np.where(hit, has.argmax(1), small); Jn[r, slot] = neck_id; Wn[r, slot] = np.where(hit, Wn[r, slot], 0) + w; Wn /= Wn.sum(1, keepdims=True)
        J.append(Jn); W.append(Wn)
        return ids
    is_back = np.cos(th) < 0
    lp = kept.V[loop]; L = [add(lp, uv_of(lp, b_), 0) for b_ in (False, True)]
    cloth = [r for r, k_ in zip(rows, kind) if k_ == "cloth"]; ids = [[add(r, uv_of(r, b_), .3 * (i + 1) / len(cloth)) for b_ in (False, True)] for i, r in enumerate(cloth)]
    # the first strip joins two rings with different numbers of points
    a, b_ = 0, 0; la = np.r_[kt[loop], kt[loop][0] + 2 * math.pi]; lb = np.r_[th, th[0] + 2 * math.pi]; m = len(loop)
    while a < m or b_ < n:
        go_a = b_ >= n or (a < m and la[a + 1] <= lb[b_ + 1]) if a < m else False
        mid = la[min(a, m)]; bk = int(math.cos(mid) < 0); A, B = L[bk], ids[0][bk]
        if go_a:
            tri.append((A[a % m], A[(a + 1) % m], B[b_ % n])); a += 1
        else:
            tri.append((A[a % m], B[(b_ + 1) % n], B[b_ % n])); b_ += 1

    def strip(x, y, sel=None):
        for i in range(n):
            j_ = (i + 1) % n; bk = int(is_back[i]) if sel is None else 0; X, Y = x[bk], y[bk]
            tri.append((X[i], X[j_], Y[j_])); tri.append((X[i], Y[j_], Y[i]))
    for x, y in zip(ids[:-1], ids[1:]):
        strip(x, y)
    u0, u1, v0, v1 = cfg.trim_uv; ribs = [r for r, k_ in zip(rows, kind) if k_ == "rib"]
    rid = [[add(r, np.stack([np.linspace(u0, u1, n), np.full(n, v0 + (v1 - v0) * i / (len(ribs) - 1))], 1), .3)] for i, r in enumerate([cloth[-1]] + ribs)]
    for x, y in zip(rid[:-1], rid[1:]):
        strip(x, y, 0)
    V, UV, J, W = (np.concatenate(x) for x in (V, UV, J, W)); FF = np.r_[kept.F, np.array(tri, np.int64)]
    # outward winding, then smooth normals over the join (the rib keeps its own edge)
    new = FF[len(kept.F):]; e1, e2 = V[new[:, 1]] - V[new[:, 0]], V[new[:, 2]] - V[new[:, 0]]
    first = new[: m + n]; flip = (np.cross(e1, e2)[: m + n] * (V[first].mean(1) - c)).sum(1).mean() < 0
    if flip:
        FF[len(kept.F):] = new[:, ::-1]
    q = np.arange(len(kept.F), len(FF)); q = q[(FF[q] < rid[0][0][0]).all(1)]; t_ = FF[q]                       # on coarse cloth the cut doubles back here and there: no triangle may face in
    back = (np.cross(V[t_[:, 1]] - V[t_[:, 0]], V[t_[:, 2]] - V[t_[:, 0]]) * (V[t_].mean(1) - c)).sum(1) < 0; FF[q[back]] = t_[back][:, ::-1]
    N = np.r_[kept.N, np.zeros((len(V) - len(kept.V), 3))]; rib_from = rid[0][0][0]; cl = T.weld(V); shell = FF[(FF < rib_from).all(1)]
    # the join is ironed: the cloth between the neckline and a hand's breadth into the shirt relaxes, everything else stays
    pt, pp, _ = _polar(V, c); w_ = np.clip((at(cut0, pt) + math.radians(16) - pp) / math.radians(8), 0, 1) * (V[:, 1] > joint[1] - .16)
    w_[np.concatenate([i for i in ids[-1]])] = 0; w_[rib_from:] = 0; e = cl[np.concatenate([shell[:, [0, 1]], shell[:, [1, 2]], shell[:, [2, 0]]])]; e = np.unique(np.sort(e, 1), axis=0); e = e[e[:, 0] != e[:, 1]]
    deg = np.maximum(np.bincount(e.ravel(), minlength=len(V)), 1)[:, None]; X = V.copy()
    for _ in range(14):
        m_ = np.zeros_like(X); np.add.at(m_, e[:, 0], X[e[:, 1]]); np.add.at(m_, e[:, 1], X[e[:, 0]]); X = X + (w_[:, None] * .6 * (m_ / deg - X))[cl] * (deg[cl] > 1); X = X[cl]
    V[:rib_from] = X[:rib_from]
    vn = T.vertex_normals(V, cl[shell])[cl]; pt, pp, _ = _polar(V, c)
    # light: the new cloth has its own smooth normals, and they pass into the old shirt's over a hand's breadth (a hard edge there showed as a ragged line)
    mix = np.clip((at(cut0, pt) + math.radians(30) - pp) / math.radians(28), 0, 1); mix = mix * mix * (3 - 2 * mix) * (V[:, 1] > joint[1] - .20); mix[len(kept.V):] = 1; mix[rib_from:] = 0
    N = N * (1 - mix[:, None]) + vn * mix[:, None]; rf = FF[(FF >= rib_from).any(1)]; rn = T.vertex_normals(V, rf); N[rib_from:] = rn[rib_from:]
    u, inv = np.unique(FF, return_inverse=True)
    UV2 = np.r_[kept.UV2 if kept.UV2 is not None else np.zeros((len(kept.V), 2)), np.zeros((len(V) - len(kept.V), 2))]
    return T.Part(shirt.name, V[u], N[u], UV[u], J[u], W[u], inv.reshape(-1, 3), material=shirt.material, UV2=UV2[u], extras={"neckline": (th, want, float(c[2]))})


def hide_skin(body, shirt, joint, margin=.007):
    """The body without the skin just inside the collared shirt: nobody sees it, and it comes through the cloth when he moves.
    (Further down the shirt it was taken away when the kit was made.)"""
    th, want, z = shirt.extras["neckline"]; V = body.V
    line = np.interp(np.arctan2(V[:, 0], V[:, 2] - z), th, want, period=2 * math.pi)
    near = (V[:, 1] > joint[1] - .20) & (np.abs(V[:, 0]) < .20)
    return _clip(body, np.where(near, V[:, 1] - (line - margin), 1.))[0]                  # cut along the line: a big triangle left whole came out through the shoulder


def fill_throat(far, near, shirt, joint):
    """A far level of a body had no skin where the old, higher shirt covered it: the near level's skin round the neckline is added."""
    th, want, z = shirt.extras["neckline"]; m = near.V[near.F].mean(1)
    line = np.interp(np.arctan2(m[:, 0], m[:, 2] - z), th, want, period=2 * math.pi); r = np.hypot(m[:, 0], m[:, 2] - z)
    import open3d as o3d
    sc = o3d.t.geometry.RaycastingScene(); sc.add_triangles(o3d.core.Tensor(far.V.astype(np.float32)), o3d.core.Tensor(far.F.astype(np.uint32)))
    pts = np.stack([m] + [near.V[near.F[:, k]] * .7 + m * .3 for k in range(3)], 1).astype(np.float32); bare = sc.compute_distance(o3d.core.Tensor(pts.reshape(-1, 3))).numpy().reshape(-1, 4).max(1) > .0025
    F = near.F[bare & (m[:, 1] > line - .012) & (m[:, 1] < joint[1] + .040) & (r < .13) & (m[:, 2] > z - .02)]; u, inv = np.unique(F, return_inverse=True)
    c2 = lambda a: np.concatenate([getattr(far, a), getattr(near, a)[u]])            # noqa: E731
    return T.Part(far.name, c2("V"), c2("N"), c2("UV"), c2("J"), c2("W"), np.r_[far.F, inv.reshape(-1, 3) + len(far.V)], material=far.material)
