"""Level-of-detail meshes for skinned game characters (v11.38, fed back from Arena FC).

A football match draws 22 players, 3 officials and the benches; at broadcast distance a 45k-triangle player
is mostly wasted.  `simplify` takes a skinned part (tailor.Part) down to a share of its triangles by
quadric-error *half-edge* collapses: every surviving vertex is an original vertex, so its UVs, skin
weights, normals and flutter weights (UV2) stay exact - no attribute re-projection, no seam smearing.
Openings and UV seams are locked (a hem or a texture seam never moves), and a collapse that would flip or
sliver a triangle is refused.

    from sforge import skinlod as SL
    lods = SL.worn_levels(parts)               # {"body": [lod1, lod2], "jersey": [...], ...}; lod_parts: without the tucking
    SL.simplify(part, .5)                      # one part to half its triangles

`LOD_PLAN` says which parts drop out at which level (eyelashes and brows vanish long before the body
does) and the screen distances a game can switch at.
"""
from __future__ import annotations

import heapq

import numpy as np

from .tailor import Part

# ratio of triangles kept per level, and parts dropped from that level on (too small to see); `under`:
# which parts lie under which (their hidden faces are cut before simplifying, so a coarse level never pokes
# through: the shins inside the socks, the shirt tail inside the shorts)
LOD_PLAN = {
    "ratios": (0.45, 0.22),
    # (optional layers - a keeper's base layer and gloves - never hide the skin: outfield players show it)
    "under": {"body": ("jersey", "shorts", "socks", "boots"), "jersey": ("shorts",),
              "socks": ("boots",), "sleeves": ("gloves",)},
    # whose hidden faces are cut.  Not the shirt's tail nor the sock's foot: cutting them left holes above the waistband and a gap over
    # the boot, for a few dozen triangles (arena-fc, 29 Dec 2026).  They are tucked under instead
    "cut": ("body", "sleeves"),
    "drop": {2: ("lashes", "brows", "beardshell1")},
    # hair cards (#546) are thinned by whole cards, never decimated: share of cards per level.  At LOD2 a style
    # with a base shell shows the base alone; a buzz cut (no base) keeps a quarter of its flecks
    "cards": (0.5, 0.0),
    "cards_no_base": (0.5, 0.25),
    "keep_full": ("eyes",),
    # the shirt is what the camera sees most: it keeps more of its shape than the ratio says
    "min_ratio": {"jersey": (0.5, 0.35), "shorts": (0.65, 0.6), "socks": (0.8, 0.5)},
    # skin this close to an opening of the layer above keeps full detail (unless the opening is loose, below)
    "keep_near_opening": .05,
    "loose_legs": ("shorts",),  # garments whose leg openings hang loose: no detail band under their hems
    # a coarse garment's flat faces cut chords inside its curved original: stand it off a little (m)
    "inflate": {"jersey": (.0012, .0028), "shorts": (.0012, .0028), "socks": (.001, .0025),
                "sleeves": (.001, .0025), "gloves": (.001, .002), "boots": (.0008, .0015)},                       # few triangles, and the silhouette of an eye matters
    # Ultra: the eFootball broadcast camera (42 m back, #749) puts most players 45-100 m away; at the old 22/48 m
    # they all drew as LOD2 (no normal maps) and kits lost their trim (A40 runs, arena-fc #734, 7 Dec 2026)
    "distances_m": {"ultra": (60.0, 130.0), "high": (16.0, 36.0), "performance": (11.0, 26.0)},
}


def _locked(V, F):
    """Vertices that may not move: on an opening (boundary edge) or on a UV seam (another vertex index
    sits at the same position)."""
    n = len(V)
    E = np.sort(np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]]), axis=1)
    e, cnt = np.unique(E, axis=0, return_counts=True)
    lock = np.zeros(n, bool)
    lock[e[cnt == 1].ravel()] = True
    q = np.round(V / 1e-6).astype(np.int64)
    _, inv, c = np.unique(q, axis=0, return_inverse=True, return_counts=True)
    lock |= c[inv.ravel()] > 1
    used = np.zeros(n, bool)
    used[F.ravel()] = True
    return lock | ~used


def _boundary(V, F):
    """Vertices on an opening (a boundary edge after welding coincident vertices: seams do not count)."""
    q = np.round(V / 1e-6).astype(np.int64)
    _, canon = np.unique(q, axis=0, return_inverse=True)
    canon = canon.ravel()
    G = canon[F]
    E = np.sort(np.concatenate([G[:, [0, 1]], G[:, [1, 2]], G[:, [2, 0]]]), axis=1)
    e, cnt = np.unique(E, axis=0, return_counts=True)
    onb = np.zeros(canon.max() + 1, bool)
    onb[e[cnt == 1].ravel()] = True
    return onb[canon]


def _quadrics(V, F):
    Q = np.zeros((len(V), 4, 4))
    a, b, c = V[F[:, 0]], V[F[:, 1]], V[F[:, 2]]
    n = np.cross(b - a, c - a)
    area = np.linalg.norm(n, axis=1)
    n = n / np.maximum(area, 1e-12)[:, None]
    p = np.concatenate([n, -(n * a).sum(1, keepdims=True)], 1)
    K = p[:, :, None] * p[:, None, :] * area[:, None, None]
    for k in range(3):
        np.add.at(Q, F[:, k], K)
    return Q


def simplify(part: Part, ratio: float, max_angle: float = 22.0, keep=None) -> Part:
    """-> a Part with about `ratio` of the triangles; vertices are a subset of the original's.
    `keep`: a mask of vertices that must stay where they are (e.g. skin just inside a sock's top)."""
    V = np.asarray(part.V, float)
    F = np.asarray(part.F, np.int64).copy()
    target = max(4, int(len(F) * ratio))
    lock = _locked(V, F)
    if keep is not None:
        lock |= keep
    Q = _quadrics(V, F)
    alive_f = np.ones(len(F), bool)
    vf = [set() for _ in range(len(V))]
    for fi, f in enumerate(F):
        for v in f:
            vf[v].add(fi)
    cos_max = np.cos(np.radians(max_angle))

    def fnormal(f):
        n = np.cross(V[f[1]] - V[f[0]], V[f[2]] - V[f[0]])
        ln = np.linalg.norm(n)
        return n / ln if ln > 1e-14 else None

    def cost(u, v):
        p = np.append(V[v], 1.0)
        return float(p @ (Q[u] + Q[v]) @ p)

    ver = np.zeros(len(V), np.int64)
    heap = []

    def push(u):
        if lock[u]:
            return
        nbrs = set()
        for fi in vf[u]:
            nbrs.update(int(x) for x in F[fi])
        nbrs.discard(u)
        best = None
        for v in nbrs:
            c = cost(u, v)
            if best is None or c < best[0]:
                best = (c, v)
        if best is not None:
            heapq.heappush(heap, (best[0], int(ver[u]), u, best[1]))

    for u in range(len(V)):
        if vf[u]:
            push(u)
    nf = int(alive_f.sum())
    while nf > target and heap:
        c, vv, u, v = heapq.heappop(heap)
        if vv != ver[u] or lock[u] or not vf[u] or not vf[v]:
            continue
        shared = [fi for fi in vf[u] if v in F[fi]]
        if not shared:
            ver[u] += 1
            push(u)
            continue
        # every face of u that survives gets v in u's place: refuse flips and slivers
        ok = True
        for fi in vf[u]:
            if fi in shared:
                continue
            f0 = F[fi]
            n0 = fnormal(f0)
            f1 = np.where(f0 == u, v, f0)
            n1 = fnormal(f1)
            if n0 is None or n1 is None or n0 @ n1 < cos_max:
                ok = False
                break
            e = V[f1[[1, 2, 0]]] - V[f1]
            la = np.linalg.norm(e, axis=1)
            area2 = np.linalg.norm(np.cross(e[0], -e[2]))
            if area2 < 1e-3 * la.max() ** 2:          # a sliver (very thin triangle)
                ok = False
                break
        # the link condition: u and v may share only the vertices of their shared faces (keeps a manifold)
        if ok:
            nu = set()
            for fi in vf[u]:
                nu.update(int(x) for x in F[fi])
            nv = set()
            for fi in vf[v]:
                nv.update(int(x) for x in F[fi])
            common = (nu & nv) - {u, v}
            opp = set()
            for fi in shared:
                opp.update(int(x) for x in F[fi])
            if common - opp:
                ok = False
        if not ok:
            ver[u] += 1
            # try again later with a worse cost so a blocked vertex does not spin
            heapq.heappush(heap, (c * 4 + 1e-9, int(ver[u]), u, v)) if c < 1e3 else None
            continue
        for fi in shared:
            alive_f[fi] = False
            for x in F[fi]:
                vf[x].discard(fi)
            nf -= 1
        for fi in list(vf[u]):
            F[fi] = np.where(F[fi] == u, v, F[fi])
            vf[v].add(fi)
        vf[u] = set()
        Q[v] = Q[v] + Q[u]
        ver[u] += 1
        touched = set()
        for fi in vf[v]:
            touched.update(int(x) for x in F[fi])
        for x in touched:
            ver[x] += 1
            push(x)
    F = F[alive_f]
    used = np.unique(F)
    remap = -np.ones(len(V), np.int64)
    remap[used] = np.arange(len(used))
    pick = lambda A: None if A is None else np.asarray(A)[used]  # noqa: E731
    return Part(part.name, V[used], pick(part.N), pick(part.UV), pick(part.J), pick(part.W), remap[F],
                material=part.material, UV2=pick(getattr(part, "UV2", None)))


def cull_covered(inner: Part, outers, margin=.0015, reach=.04, clear=.03) -> Part:
    """`inner` without the faces wholly inside any of `outers` (every corner behind the outer surface by
    more than `margin`, measured to the nearest outer vertex along its normal) and at least `clear` from
    any opening of them (what is seen through a sleeve or a collar stays)."""
    if not outers:
        return inner
    BV = np.concatenate([o.V[_locked(o.V, o.F) & _boundary(o.V, o.F)] for o in outers])
    OV = np.concatenate([o.V for o in outers])
    ON = np.concatenate([o.N for o in outers])
    ON = ON / np.maximum(np.linalg.norm(ON, axis=1, keepdims=True), 1e-9)
    inside = np.zeros(len(inner.V), bool)
    used = np.unique(inner.F)
    for a in range(0, len(used), 512):
        idx = used[a:a + 512]
        P = inner.V[idx]
        d2 = ((P[:, None] - OV[None]) ** 2).sum(-1)
        k = d2.argmin(1)
        s = ((P - OV[k]) * ON[k]).sum(1)
        far = ((P[:, None] - BV[None]) ** 2).sum(-1).min(1) > clear * clear if len(BV) else True
        inside[idx] = (s < -margin) & (d2[np.arange(len(idx)), k] < reach * reach) & far
    keep = ~inside[inner.F].all(1)
    return Part(inner.name, inner.V, inner.N, inner.UV, inner.J, inner.W, inner.F[keep], material=inner.material,
                UV2=getattr(inner, "UV2", None))


def is_cards(p):
    return str(p.material or "").startswith("hair_cards")


def thin_cards(p: Part, share, seed=3):
    """Keep `share` of a card part's cards (connected components), whole: a thinned head of hair, not a shredded one."""
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    F = np.asarray(p.F)
    n = len(p.V)
    g = coo_matrix((np.ones(len(F) * 2), (np.r_[F[:, 0], F[:, 1]], np.r_[F[:, 1], F[:, 2]])), shape=(n, n))
    nc, lab = connected_components(g, directed=False)
    rng = np.random.default_rng(seed)
    keep_c = rng.random(nc) < share
    fk = keep_c[lab[F[:, 0]]]
    used = np.unique(F[fk])
    rm = -np.ones(n, int)
    rm[used] = np.arange(len(used))
    return Part(p.name, p.V[used], p.N[used], p.UV[used], p.J[used], p.W[used], rm[F[fk]], material=p.material,
                image=p.image, UV2=None if p.UV2 is None else p.UV2[used])


def _one_normal(V, N):
    """Unit normals shared by the vertices that sit in one place."""
    w = np.unique(np.round(np.asarray(V, np.float64) / 1e-5).astype(np.int64), axis=0, return_inverse=True)[1].reshape(-1)
    s = np.zeros((w.max() + 1, 3))
    np.add.at(s, w, np.asarray(N, np.float64))
    return s[w] / np.maximum(np.linalg.norm(s[w], axis=1, keepdims=True), 1e-9)


def lod_parts(parts, plan=None, log=lambda *a: None):
    """{name: Part} of one identity -> {name: [lod1, lod2, ...]} (a part dropped from a level has None)."""
    plan = plan or LOD_PLAN
    out = {}
    for name, p in parts.items():
        if is_cards(p):
            shares = plan.get("cards_no_base" if "hairinner" not in parts else "cards", (0.5, 0.0))
            out[name] = [thin_cards(p, r) if r > 0 else None for r in shares[:len(plan["ratios"])]]
            log("  lod %-10s %6d -> %s (cards)" % (name, len(p.F), " / ".join("-" if q is None else str(len(q.F)) for q in out[name])))
            continue
        outers = [parts[o] for o in plan.get("under", {}).get(name, ()) if o in parts]
        keep = None
        if outers and name not in plan.get("cut", (name,)):
            outers = []
        if outers:
            n0 = len(p.F)
            p = cull_covered(p, outers)
            log("  lod %-10s hidden faces cut: %d -> %d" % (name, n0, len(p.F)))
            # what sits just inside an opening of the layer above keeps its full detail, or a coarse
            # level pokes out at the sock tops and the waistband
            # (v11.53) a loose leg opening (the shorts' legs hang ~3 cm off the thigh, owner 6 Dec) cannot be poked
            # through: no full-detail band under it - that band alone cost LOD2 2k body triangles
            BV = []
            for o in outers:
                ob = o.V[_boundary(o.V, o.F)]
                if any(str(o.name).endswith(n) for n in plan.get("loose_legs", ())):
                    ob = ob[ob[:, 1] > o.V[:, 1].mean()]               # the waistband stays, the leg hems go
                BV.append(ob)
            BV = np.concatenate(BV) if BV else np.zeros((0, 3))
            keep = np.zeros(len(p.V), bool)
            for a in (range(0, len(p.V), 1024) if len(BV) else ()):
                keep[a:a + 1024] = ((p.V[a:a + 1024, None] - BV[None]) ** 2).sum(-1).min(1) < plan.get("keep_near_opening", .05) ** 2
        levels = []
        for k, r in enumerate(plan["ratios"], start=1):
            dropped = any(name in plan["drop"].get(j, ()) for j in range(1, k + 1))
            if dropped:
                levels.append(None)
            elif name in plan.get("keep_full", ()) or len(p.F) < 200:
                levels.append(p)
            else:
                r = max(r, plan.get("min_ratio", {}).get(name, (0,) * 9)[k - 1])
                q = simplify(p, r, keep=keep)
                off = plan.get("inflate", {}).get(name)
                if off:
                    n = _one_normal(q.V, q.N)                         # (or it opens along its texture seams)
                    q = Part(q.name, q.V + n * off[k - 1], q.N, q.UV, q.J, q.W, q.F, material=q.material, UV2=q.UV2)
                levels.append(q)
        out[name] = levels
        log("  lod %-10s %6d -> %s" % (name, len(p.F), " / ".join("-" if q is None else str(len(q.F)) for q in levels)))
    return out


def _closest(P, V, F, near=24):
    """The nearest point of a mesh to each point: (point, face, on an open edge).  Exact among the `near` faces whose centres are
    nearest for their size."""
    from scipy.spatial import cKDTree
    A, B, C = (V[F[:, i]] for i in range(3))
    k = min(near, len(F))
    cen = cKDTree((A + B + C) / 3).query(P, k=k)[1].reshape(len(P), -1)
    vert = cKDTree(V[np.unique(F)]).query(P)[1]                       # and the faces round the nearest corner
    used = np.unique(F)
    fan = [[] for _ in range(len(V))]
    for i, t in enumerate(F):
        for c in t:
            fan[c].append(i)
    m = max(len(x) for x in fan)
    fans = np.array([(x + [x[0] if x else 0] * m)[:m] for x in fan])[used[vert]]
    cand = np.concatenate([cen, fans], 1)
    a, b, c, p = A[cand], B[cand], C[cand], P[:, None]
    ab, ac, ap = b - a, c - a, p - a
    dot = lambda x, y: (x * y).sum(-1)  # noqa: E731
    d00, d01, d11, d20, d21 = dot(ab, ab), dot(ab, ac), dot(ac, ac), dot(ap, ab), dot(ap, ac)
    den = np.maximum(d00 * d11 - d01 * d01, 1e-18)
    v, w = (d11 * d20 - d01 * d21) / den, (d00 * d21 - d01 * d20) / den
    best = a + ab * v[..., None] + ac * w[..., None]
    out = (v < 0) | (w < 0) | (v + w > 1)
    edge = np.full(v.shape, -1)
    dist = np.where(out, np.inf, dot(best - p, best - p))
    for i, (s, e) in enumerate(((a, b), (b, c), (c, a))):
        se = e - s
        t = np.clip(dot(p - s, se) / np.maximum(dot(se, se), 1e-18), 0, 1)
        q = s + se * t[..., None]
        dd = dot(q - p, q - p)
        nearer = out & (dd < dist)
        best, dist, edge = np.where(nearer[..., None], q, best), np.where(nearer, dd, dist), np.where(nearer, i, edge)
    j = dist.argmin(1)
    r = np.arange(len(P))
    # is that edge an opening?  (joined by position: a texture seam is not one)
    weld = np.unique(np.round(V / 1e-5).astype(np.int64), axis=0, return_inverse=True)[1].reshape(-1)[F]
    E = np.sort(np.stack([weld[:, [0, 1]], weld[:, [1, 2]], weld[:, [2, 0]]], 1).reshape(-1, 2), axis=1)
    _, inv, cnt = np.unique(E, axis=0, return_inverse=True, return_counts=True)
    open_ = (cnt[inv.reshape(-1)] == 1).reshape(-1, 3)
    f, e = cand[r, j], edge[r, j]
    return best[r, j], f, (e >= 0) & open_[f, np.maximum(e, 0)]


def _face_normals(V, F):
    n = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)


def _around(P, V, F):
    """How far a mesh closes round each point: 1 well inside, 0 outside, about a half in the plane of an opening (the solid angle it
    fills).  An elbow beside the shirt is not in the shirt, however near its cloth is."""
    T3 = V[F]
    w = np.zeros(len(P))
    for s in range(0, len(P), 256):
        a, b, c = (T3[None, :, i] - P[s:s + 256, None] for i in range(3))
        la, lb, lc = (np.linalg.norm(x, axis=-1) for x in (a, b, c))
        num = (a * np.cross(b, c)).sum(-1)
        den = la * lb * lc + (a * b).sum(-1) * lc + (b * c).sum(-1) * la + (c * a).sum(-1) * lb
        w[s:s + 256] = (2 * np.arctan2(num, den)).sum(1) / (4 * np.pi)
    return np.abs(w)


def tuck(inner: Part, full, coarse, margin=.004, reach=.05, passes=3) -> Part:
    """Whatever of `inner` lay under a garment at full detail (`full`) goes back under the coarse one (`coarse`, the same garments at
    this level), `margin` m behind its flat faces.  A calf is round and a far level's sock has flat sides: without this the skin came
    through them (arena-fc, 28 Dec 2026: 2 % of the sock's pixels).  What was in the open stays exactly where it was."""
    if inner is None or not len(inner.F):
        return inner
    V = np.array(inner.V, np.float64)
    used = np.unique(inner.F)
    for f, c in zip(full, coarse):
        if f is None or c is None:
            continue
        lo, hi = f.V.min(0) - reach, f.V.max(0) + reach
        ix = used[((V[used] > lo) & (V[used] < hi)).all(1)]
        if not len(ix):
            continue
        fv, cv = np.asarray(f.V, np.float64), np.asarray(c.V, np.float64)
        q, t, brim = _closest(np.asarray(inner.V, np.float64)[ix], fv, f.F)
        d = np.asarray(inner.V, np.float64)[ix] - q
        ix = ix[~brim & ((d ** 2).sum(1) < reach ** 2)]                    # near it, not beyond its edge
        ix = ix[_around(np.asarray(inner.V, np.float64)[ix], fv, f.F) > .45] if len(ix) else ix
        if not len(ix):
            continue
        cn = _face_normals(cv, c.F)
        for _ in range(passes):
            q, t, brim = _closest(V[ix], cv, c.F)
            s = ((V[ix] - q) * cn[t]).sum(1)
            out = (s > -margin) & (((V[ix] - q) ** 2).sum(1) < reach ** 2)
            if not out.any():
                break
            V[ix[out]] -= cn[t[out]] * (s[out] + margin)[:, None]
    return Part(inner.name, V.astype(np.asarray(inner.V).dtype), inner.N, inner.UV, inner.J, inner.W, inner.F, material=inner.material,
                image=getattr(inner, "image", None), UV2=getattr(inner, "UV2", None))


def compact(p: Part, degrees=15.) -> Part:
    """The same faces on fewer vertices: unused ones dropped, and copies in one place with one UV and the same bones merged when their
    normals are within `degrees` of the first's (a browser file: half of an eye's vertices and a quarter of a far boot's were waste)."""
    cols = [np.round(np.asarray(p.V, float) / 1e-6), np.round(np.asarray(p.UV, float) / 1e-6), np.asarray(p.J, float), np.round(np.asarray(p.W, float) * 255)]
    if getattr(p, "UV2", None) is not None:
        cols.append(np.round(np.asarray(p.UV2, float) / 1e-6))
    N = np.asarray(p.N, float) / np.maximum(np.linalg.norm(p.N, axis=1, keepdims=True), 1e-9)
    same, first = {}, np.arange(len(p.V))
    keys = np.concatenate(cols, 1)
    for i in np.unique(p.F):
        heads = same.setdefault(keys[i].tobytes(), [])
        hit = next((h for h in heads if N[h] @ N[i] > np.cos(np.radians(degrees))), None)
        if hit is None:
            heads.append(i)
        else:
            first[i] = hit
    F = first[p.F]
    use = np.unique(F)
    remap = np.zeros(len(p.V), np.int64)
    remap[use] = np.arange(len(use))
    pick = lambda A: None if A is None else np.asarray(A)[use]  # noqa: E731
    return Part(p.name, pick(p.V), pick(p.N), pick(p.UV), pick(p.J), pick(p.W), remap[F], material=p.material, image=getattr(p, "image", None),
                UV2=pick(getattr(p, "UV2", None)))


def line(body: Part, shorts: Part, full: Part = None, inside=.4, short=.03):
    """-> (body, shorts).  The skin that loose shorts hide (`full`: them at full detail) becomes their lining: the same triangles, moved by the
    same bones, in the colour of the cloth.  Shorts that open at a seam or fold in a stride then show more shorts, not a bare thigh, and what
    shows below the hem is as it was (arena-fc, 29 Dec 2026: the back of the thigh came through at every full stride)."""
    full = shorts if full is None else full
    V, gv = np.asarray(body.V, np.float64), np.asarray(full.V, np.float64)
    ix = np.unique(body.F)
    # lined already: the lining's edge lies on the skin's own points
    from scipy.spatial import cKDTree
    if (cKDTree(np.asarray(shorts.V, np.float64)).query(V[ix])[0] < 2e-5).sum() > 8:
        return body, shorts
    # hands hang beside the shorts: only what moves with bones that the shorts know
    main = np.take_along_axis(body.J, np.argmax(body.W, 1)[:, None], 1)[:, 0]
    ix = ix[((V[ix] > gv.min(0)) & (V[ix] < gv.max(0))).all(1) & np.isin(main[ix], np.unique(full.J[full.W > .05]))]
    hid = np.zeros(len(V), bool)
    if len(ix):
        # and `short` m further down too, so that no lining hangs out where the hem is uneven
        hid[ix] = np.minimum(_around(V[ix], gv, full.F), _around(V[ix] - (0, short, 0), gv, full.F)) > inside
    under = hid[body.F].all(1)
    if not under.any():
        return body, shorts
    use, F = np.unique(body.F[under], return_inverse=True)
    F = F.reshape(-1, 3)
    # one plain spot of the cloth: at the back of a thigh, half way up; spread a little, so that the picture's directions stay defined
    q = gv[:, 1].min() + .5 * np.ptp(gv[:, 1])
    spot = np.asarray(full.UV, np.float64)[np.argmin(np.abs(gv[:, 1] - q) + np.abs(np.abs(gv[:, 0]) - .1) + (gv[:, 2] - gv[:, 2].min()))]
    UV = spot + .004 * (np.stack([V[use, 0] + V[use, 2], V[use, 1]], 1) - [0, q])
    k = max(body.J.shape[1], shorts.J.shape[1])

    def wide(A):
        return np.pad(A, ((0, 0), (0, k - A.shape[1])))
    dt = np.asarray(shorts.V).dtype
    lined = Part(shorts.name, np.concatenate([shorts.V, V[use]]).astype(dt), np.concatenate([shorts.N, body.N[use]]).astype(dt),
                 np.concatenate([shorts.UV, UV]).astype(np.asarray(shorts.UV).dtype), np.concatenate([wide(shorts.J), wide(body.J[use]).astype(shorts.J.dtype)]),
                 np.concatenate([wide(shorts.W), wide(body.W[use])]).astype(np.asarray(shorts.W).dtype), np.concatenate([shorts.F, F + len(shorts.V)]).astype(shorts.F.dtype),
                 material=shorts.material, image=getattr(shorts, "image", None))
    return _only(body, ~under), lined


def _only(p: Part, keep) -> Part:
    """A part with only some of its triangles, and only the points those use."""
    use, F = np.unique(p.F[keep], return_inverse=True)
    UV2 = getattr(p, "UV2", None)
    return Part(p.name, p.V[use], p.N[use], p.UV[use], p.J[use], p.W[use], F.reshape(-1, 3).astype(p.F.dtype), material=p.material,
                image=getattr(p, "image", None), UV2=None if UV2 is None else UV2[use])


def shed(inner: Part, full, near=.03, loose=.05) -> Part:
    """A far level without the faces that lie wholly under garments (`full`: at full detail, before `tuck`), more than `near` m from
    where they can be seen: past a garment's edge, or up a loose sleeve or leg (`loose` m then)."""
    P = np.asarray(inner.V, np.float64)
    used = np.unique(inner.F)
    hid = np.zeros(len(P), bool)
    for g in full:
        lo, hi = g.V.min(0), g.V.max(0)
        ix = used[((P[used] > lo) & (P[used] < hi)).all(1)]
        if not len(ix):
            continue
        gv = np.asarray(g.V, np.float64)
        q, t, brim = _closest(P[ix], gv, g.F)
        d = P[ix] - q
        under = ~brim & ((d ** 2).sum(1) < .06 ** 2) & (_around(P[ix], gv, g.F) > .45)
        rim = gv[_boundary(gv, g.F)]
        if len(rim):
            from scipy.spatial import cKDTree
            wide = any(str(g.name).endswith(n) for n in LOD_PLAN["loose_legs"] + ("jersey",))
            under &= cKDTree(rim).query(P[ix])[0] > (loose if wide else near)
        hid[ix] |= under
    F = inner.F[~hid[inner.F].all(1)]
    use = np.unique(F)
    remap = -np.ones(len(P), np.int64)
    remap[use] = np.arange(len(use))
    pick = lambda A: None if A is None else np.asarray(A)[use]  # noqa: E731
    return Part(inner.name, pick(inner.V), pick(inner.N), pick(inner.UV), pick(inner.J), pick(inner.W), remap[F], material=inner.material,
                image=getattr(inner, "image", None), UV2=pick(getattr(inner, "UV2", None)))


# the outermost first: the shirt's tail goes under the shorts before the skin goes under both
TUCK_ORDER = ("socks", "jersey", "body")


def tuck_levels(parts, levels, plan=None):
    """`tuck` for every level of an identity: parts {name: Part} at full detail, levels {name: [lod1, lod2, ...]}, changed in place."""
    under = (plan or LOD_PLAN).get("under", {})
    for name in TUCK_ORDER:
        outs = [o for o in under.get(name, ()) if o in parts and o in levels]
        if name not in levels or not outs:
            continue
        for k, p in enumerate(levels[name]):
            if p is not None:
                if name == "body":
                    p = shed(p, [parts[o] for o in outs], *((.03, .09), (.022, .07))[min(k, 1)])
                levels[name][k] = tuck(p, [parts[o] for o in outs], [levels[o][k] for o in outs])
    return levels


def worn_levels(parts, plan=None, log=lambda *a: None):
    """`lod_parts` for a dressed player, with nothing coming through his kit: what a game should ship."""
    return tuck_levels(parts, lod_parts(parts, plan, log), plan)


def deviation(a: Part, b: Part, samples=4000, seed=1):
    """How far the simplified surface `b` strays from `a`: the 95th percentile distance (m) from points
    on `a` to the nearest vertex of `b` (vertex-based, an upper bound on the true distance)."""
    rng = np.random.default_rng(seed)
    F = a.F[rng.integers(0, len(a.F), samples)]
    w = rng.dirichlet((1, 1, 1), samples)
    P = (a.V[F] * w[:, :, None]).sum(1)
    d = np.empty(samples)
    for i in range(0, samples, 512):
        d[i:i + 512] = np.sqrt(((P[i:i + 512, None] - b.V[None]) ** 2).sum(-1).min(1))
    return float(np.percentile(d, 95))
