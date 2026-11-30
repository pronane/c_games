"""Rigid props from Meshy for the squad (#546 deliverable 7): refit, bind to the foot bones, lay on the kit atlas.

A Meshy Text to 3D boot (`forge.py meshy prop --name boot`) is a clean static mesh with its own UVs and PBR maps.
`fit_boots` turns it into the squad's boots part:

  orient    Meshy's toe (-X in its frame, found from the model) turned to the player's +Z, heel collar up
  fit       per foot, scaled to the tailored boot it replaces (length and width at the sole, the collar below the
            ankle), its stud tips a few millimetres into the turf, centred on the tailored boot's sole
  mirror    the right boot mirrored for the left foot (winding and normals flipped)
  bind      skin weights from the nearest tailored-boot vertex: foot and toes as before, the collar on the shin
  lay out   Meshy's own UV atlas scaled into each boot's square panel of the kit atlas (boots_L / boots_R), so
            its maps drop straight into the kit maps' boots rect - a uniform scale keeps tangent-space normals valid

`boot_maps` writes Meshy's maps into the kit atlas layout (the 'boots' entry kit_maps reads), and `boot_detail`
the kit shader's boot mask (G of kit_detail: 1 sole plate and studs, 0 upper) for the new layout.
"""
from __future__ import annotations

import os

import numpy as np
from PIL import Image

from .tailor import LAYOUT, Part


def load_glb_mesh(path):
    """(V, N, UV, F) of a single-mesh GLB (node transforms applied)."""
    from .glbpack import _acc_bytes, read_glb
    j, b = read_glb(path)
    nd = next(n for n in j["nodes"] if "mesh" in n)
    pr = j["meshes"][nd["mesh"]]["primitives"][0]
    g = lambda k, n, dt=np.float32: np.frombuffer(_acc_bytes(j, b, k), dt).reshape(-1, n)
    V = g(pr["attributes"]["POSITION"], 3).astype(float)
    N = g(pr["attributes"]["NORMAL"], 3).astype(float)
    UV = g(pr["attributes"]["TEXCOORD_0"], 2).astype(float)
    ct = j["accessors"][pr["indices"]]["componentType"]
    F = g(pr["indices"], 1, {5125: np.uint32, 5123: np.uint16, 5121: np.uint8}[ct]).reshape(-1, 3).astype(np.int64)
    if "matrix" in nd:
        M = np.array(nd["matrix"], float).reshape(4, 4).T
        V = V @ M[:3, :3].T + M[:3, 3]
        N = N @ np.linalg.inv(M[:3, :3])
    N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-12)
    return V, N, UV, F


def orient_boot(V, N):
    """Meshy frame -> player frame: the long horizontal axis becomes Z with the toe at +Z (the toe is the low end,
    the heel collar the high one), Y up, sole at the bottom."""
    ext = np.ptp(V, 0)
    long_ax = 0 if ext[0] >= ext[2] else 2
    s = V[:, long_ax]
    mid = (s.min() + s.max()) / 2
    top_hi = V[s > mid, 1].max() > V[s < mid, 1].max()          # the heel collar stands higher
    toe_sign = -1.0 if top_hi else 1.0                          # toe at the low end of the long axis
    if long_ax == 0:
        R = np.array([[0, 0, toe_sign], [0, 1, 0], [-toe_sign, 0, 0]], float).T  # x -> z (toe +), z -> x
        R = np.array([[0, 0, -toe_sign], [0, 1, 0], [toe_sign, 0, 0]], float)
    else:
        R = np.diag([1.0, 1.0, toe_sign]) if toe_sign > 0 else np.diag([-1.0, 1.0, -1.0])
    Vo, No = V @ R.T, N @ R.T
    if Vo[:, 2][np.argmax(Vo[:, 1])] > (Vo[:, 2].min() + Vo[:, 2].max()) / 2:   # collar must be at the heel (-Z)
        Vo[:, [0, 2]] *= -1; No[:, [0, 2]] *= -1
    return Vo, No


def foot_target(boots: Part, side):
    """The tailored boot of one foot: sole length / width / centre and collar height."""
    m = boots.V[:, 0] < 0 if side == "L" else boots.V[:, 0] > 0
    P = boots.V[m]
    sole = P[P[:, 1] < .035]
    return {"zmin": float(sole[:, 2].min()), "zmax": float(sole[:, 2].max()), "xc": float(np.median(sole[:, 0])),
            "width": float(np.ptp(sole[:, 0])), "top": float(P[:, 1].max()), "mask": m}


def fit_boots(model_glb, tailored: Part, collar_frac=.62, sink=.006):
    """-> Part 'boots' (both feet) from a Meshy boot GLB, fitted to and weighted from the tailored boots."""
    from scipy.spatial import cKDTree
    V0, N0, UV0, F0 = load_glb_mesh(model_glb)
    V0, N0 = orient_boot(V0, N0)
    parts = []
    tree = cKDTree(tailored.V)
    for side in ("L", "R"):
        t = foot_target(tailored, side)
        V, N, F = V0.copy(), N0.copy(), F0.copy()
        if side == "L":                                          # Meshy made a right boot: mirror it
            V[:, 0] *= -1; N[:, 0] *= -1; F = F[:, [0, 2, 1]]
        # scale: length and width to the tailored sole, height so the collar sits below the ankle
        L0, W0 = np.ptp(V[:, 2]), np.ptp(V[V[:, 1] < V[:, 1].min() + .25 * np.ptp(V[:, 1]), 0])
        H0 = np.ptp(V[:, 1])
        sz = (t["zmax"] - t["zmin"]) / L0
        sx = t["width"] / max(W0, 1e-9)
        sy = min(sz, collar_frac * t["top"] / H0)
        V = V * np.array([sx, sy, sz])
        N = N / np.array([sx, sy, sz])
        N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-12)
        V[:, 1] -= V[:, 1].min() + sink                           # stud tips just into the turf
        V[:, 2] += t["zmin"] - V[:, 2].min()
        V[:, 0] += t["xc"] - np.median(V[V[:, 1] < .02, 0])
        _, k = tree.query(V)
        J, W = tailored.J[k], tailored.W[k]
        u0, v0, u1, v1 = LAYOUT["boots_" + side]
        UV = np.c_[u0 + UV0[:, 0] * (u1 - u0), v0 + UV0[:, 1] * (v1 - v0)]
        parts.append((V, N, UV, J, W, F))
    off = 0
    Vs, Ns, UVs, Js, Ws, Fs = [], [], [], [], [], []
    for V, N, UV, J, W, F in parts:
        Vs.append(V); Ns.append(N); UVs.append(UV); Js.append(J); Ws.append(W); Fs.append(F + off)
        off += len(V)
    return Part("boots", np.concatenate(Vs), np.concatenate(Ns), np.concatenate(UVs), np.concatenate(Js),
                np.concatenate(Ws), np.concatenate(Fs), material=tailored.material or "boots",
                extras={"meshy_prop": "boot"})


def boot_maps(prop_dir, out_root, atlas=2048):
    """Meshy's boot maps into the kit atlas layout: out_root/boots/<map>.png at atlas size, each boot's panel
    holding the whole Meshy texture (kit_maps crops the boots rect)."""
    out = os.path.join(out_root, "boots")
    os.makedirs(out, exist_ok=True)
    for m in ("base_color", "normal", "roughness", "metallic"):
        p = os.path.join(prop_dir, m + ".png")
        if not os.path.isfile(p):
            continue
        im = Image.open(p)
        mode = "L" if m in ("roughness", "metallic") else "RGB"
        fill = {"normal": (128, 128, 255), "base_color": (200, 200, 200), "roughness": 160, "metallic": 0}[m]
        canvas = Image.new(mode, (atlas, atlas), fill)
        for side in ("L", "R"):
            u0, v0, u1, v1 = LAYOUT["boots_" + side]
            box = (int(u0 * atlas), int(v0 * atlas), int(u1 * atlas), int(v1 * atlas))
            canvas.paste(im.convert(mode).resize((box[2] - box[0], box[3] - box[1]), Image.LANCZOS), box[:2])
        canvas.save(os.path.join(out, m + ".png"), optimize=True)
    return out


def boot_detail(boots: Part, size=1024, sole_height=.014):
    """The kit shader's boot mask (G of kit_detail) for the Meshy layout: 1 where the boot is sole plate or stud
    (below `sole_height`), 0 on the upper.  -> float array (size, size), zero outside the boots panels."""
    from .lookmaps import raster
    H = np.zeros((size, size), np.float32)
    vals = (boots.V[:, 1:2] < sole_height).astype(np.float32)
    m, v = raster(np.c_[boots.UV[:, 0] * size, boots.UV[:, 1] * size], boots.F, (size, size), vals)
    H[m] = v[m, 0] > .5
    return H


def _islands(F, n):
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    g = coo_matrix((np.ones(len(F) * 3), (np.r_[F[:, 0], F[:, 1], F[:, 2]], np.r_[F[:, 1], F[:, 2], F[:, 0]])), shape=(n, n))
    return connected_components(g, directed=False)[1]


def simplify_reuv(part: Part, ratio, max_angle=22.0, split_islands=True):
    """LOD for a prop whose UV atlas is cut into many small islands (Meshy's): skinlod locks every seam, so the
    mesh would barely simplify.  Weld the seams, simplify the shape, then give each new face the UVs of the
    original island under it (each corner from the nearest original vertex of that island) - a face never
    straddles two islands, so the texture does not smear across the atlas."""
    from scipy.spatial import cKDTree
    from .skinlod import simplify
    from .tailor import weld
    canon = weld(part.V, 1e-5)
    u, first = np.unique(canon, return_index=True)
    rm = -np.ones(len(part.V), int)
    rm[u] = np.arange(len(u))
    Fw = rm[canon[part.F]]
    Fw = Fw[(Fw[:, 0] != Fw[:, 1]) & (Fw[:, 1] != Fw[:, 2]) & (Fw[:, 0] != Fw[:, 2])]
    welded = Part(part.name, part.V[first], part.N[first], np.zeros((len(first), 2)), part.J[first], part.W[first], Fw,
                  material=part.material)
    q = simplify(welded, ratio, max_angle=max_angle)
    if not split_islands:
        # broadcast distance: one UV per vertex from the nearest original vertex (a face across a seam smears
        # a few texels - invisible at a few pixels - and the vertex count stays at the welded count)
        _, j = cKDTree(part.V).query(q.V)
        return Part(part.name, q.V, q.N, part.UV[j], q.J, q.W, q.F, material=part.material, extras=dict(part.extras))
    isl = _islands(part.F, len(part.V))
    fisl = isl[part.F[:, 0]]
    fc_tree = cKDTree(part.V[part.F].mean(1))
    _, near_f = fc_tree.query(q.V[q.F].mean(1))
    face_isl = fisl[near_f]
    trees = {}
    newV, newN, newUV, newJ, newW, newF = [], [], [], [], [], []
    key = {}
    for fi, f in enumerate(q.F):
        k_isl = int(face_isl[fi])
        if k_isl not in trees:
            vs = np.nonzero(isl == k_isl)[0]
            trees[k_isl] = (cKDTree(part.V[vs]), vs)
        tr, vs = trees[k_isl]
        tri = []
        for vi in f:
            kk = (int(vi), k_isl)
            if kk not in key:
                _, j = tr.query(q.V[vi])
                key[kk] = len(newV)
                newV.append(q.V[vi]); newN.append(q.N[vi]); newUV.append(part.UV[vs[j]]); newJ.append(q.J[vi]); newW.append(q.W[vi])
            tri.append(key[kk])
        newF.append(tri)
    return Part(part.name, np.array(newV), np.array(newN), np.array(newUV), np.array(newJ), np.array(newW),
                np.array(newF, np.int64), material=part.material, extras=dict(part.extras))


def prop_lods(part: Part, ratios=(.45, .22)):
    """LOD1 keeps Meshy's UV islands (seen close enough to matter); LOD2 (broadcast, no normal map) is welded."""
    return [simplify_reuv(part, ratios[0]), simplify_reuv(part, ratios[1], max_angle=45.0, split_islands=False)]
