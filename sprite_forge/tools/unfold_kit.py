#!/usr/bin/env python3
"""Smooth out folds crumpled into a kit part (and its LODs), in place (#758).

On the clean squad's athletic chests the jersey tailored to the old, fuller body was pulled in (synthpeople's kit
caps) and its old creases folded over themselves: two crumpled lumps either side of the shirt number (v5/v14 most).
A lump is a vertex standing LUMP off the cloth's own smoothed surface (openings left alone).  Each lump, grown by GROW rings, is replaced by a
smooth membrane over it (everything else held), its normals rebuilt, and the skin cleared again under it.
UV seams are welded first, so a seam never opens.

    python3 sprite_forge/tools/unfold_kit.py --glb GAME/Data/models/soccer_player.glb [--ids v5,v14] [--part jersey]
"""
from __future__ import annotations

import argparse
import os
import re
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import tailor as T  # noqa: E402

LUMP = .006            # m a vertex stands off the cloth's own smoothed surface: a crumpled fold
FLIP_DOT = -.2          # a vertex whose normal turns this far against its smoothed neighbourhood's is folded in
EDGE_RINGS = 4         # rings in from the collar, sleeve and hem openings left alone (their lips are meant)
GROW = 3               # rings of neighbours relaxed with it
ITERS = 120            # membrane passes
CLEARANCE = .004       # m of skin kept under the cloth afterwards


def _welded(p):
    canon = T.weld(p.V)
    F = canon[np.asarray(p.F)]
    F = F[(F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 0] != F[:, 2])]
    return canon, F


def folds(p, lump=LUMP):
    """-> (bool per vertex: in a crumpled lump, welded faces, canon map, welded neighbours)."""
    canon, F = _welded(p)
    V = p.V.astype(np.float64)
    nb = T.neighbours(F, len(V))[0]
    edge = np.zeros(len(V), bool)
    for loop in T.boundary_loops(F):
        edge[loop] = True
    for _ in range(EDGE_RINGS):
        grow = edge.copy()
        for i in np.nonzero(edge)[0]:
            grow[nb[i]] = True
        edge = grow
    used = np.zeros(len(V), bool)
    used[F.ravel()] = True
    S = T.taubin(V, nb, np.zeros(len(V), bool), 10)
    # ...or turned inside out: its normal against its neighbourhood's (a pocket folded in on itself)
    N = p.N / np.maximum(np.linalg.norm(p.N, axis=1, keepdims=True), 1e-9)
    Nc = np.zeros_like(N)
    np.add.at(Nc, canon, N)
    Ns = T.smooth_normals(Nc, nb, 12)
    flipped = (Nc * Ns).sum(1) < FLIP_DOT
    return ((np.linalg.norm(V - S, axis=1) > lump) | flipped) & used & ~edge, F, canon, nb


def inside_out(p):
    """bool per vertex: turned against its neighbourhood (a pocket folded in on itself), away from the openings.
    Unlike `folds`, a real drape fold (the new garments, sforge.garment) is not counted."""
    canon, F = _welded(p)
    nb = T.neighbours(F, len(p.V))[0]
    edge = np.zeros(len(p.V), bool)
    for loop in T.boundary_loops(F):
        edge[loop] = True
    for _ in range(EDGE_RINGS):
        grow = edge.copy()
        for i in np.nonzero(edge)[0]:
            grow[nb[i]] = True
        edge = grow
    N = p.N / np.maximum(np.linalg.norm(p.N, axis=1, keepdims=True), 1e-9)
    Nc = np.zeros_like(N)
    np.add.at(Nc, canon, N)
    used = np.zeros(len(p.V), bool)
    used[F.ravel()] = True
    return ((Nc * T.smooth_normals(Nc, nb, 12)).sum(1) < FLIP_DOT)[canon] & used[canon] & ~edge[canon]


def unfold(p, body, lump=LUMP):
    """-> (V, N, lump vertices before, after)."""
    bad, F, canon, nb = folds(p, lump)
    if not bad.any():
        return p.V, p.N, 0, 0
    mark = bad.copy()
    for _ in range(GROW):
        grow = mark.copy()
        for i in np.nonzero(mark)[0]:
            grow[nb[i]] = True
        mark = grow
    used = np.zeros(len(p.V), bool)
    used[F.ravel()] = True
    # a membrane over the fold: each marked vertex the mean of its neighbours, the ring round it held
    # (Taubin keeps shape, so it would keep the pocket too)
    A = T._avg_matrix(nb)
    V = p.V.astype(np.float64).copy()
    free = mark & used
    for _ in range(ITERS):
        V[free] = (A @ V)[free]
    V = V[canon]                                  # seam duplicates follow their welded vertex
    N = p.N.astype(np.float64).copy()
    Nw = T.vertex_normals(V, F)[canon]
    moved = mark[canon]
    N[moved] = Nw[moved]
    nb_all = T.neighbours(np.asarray(p.F), len(V))[0]
    V = T.clear_body(V, N, nb_all, body, CLEARANCE, J=p.J, W=p.W)
    q = T.Part(p.name, V.astype(np.float32), N.astype(np.float32), p.UV, p.J, p.W, p.F, p.material)
    return q.V, q.N, int(bad.sum()), int(folds(q, lump)[0].sum())


def _edge(p):
    F = np.asarray(p.F)
    return float(np.median(np.linalg.norm(p.V[F[:, 0]] - p.V[F[:, 1]], axis=1)))


def run(glb, ids=None, part="jersey", log=print):
    from sforge.glbpack import read_glb
    j, _ = read_glb(glb)
    prefixes = ids or sorted({m.group(1) for n in j["nodes"] for m in [re.match(r"^(v\d+)_body$", n.get("name", ""))]
                              if m and "mesh" in n}, key=lambda t: int(t[1:]))
    by_prefix = {}
    for v in prefixes:
        pre = v.rstrip("_") + "_"
        parts = T.read_parts(glb, pre)
        body = parts.get("body")
        if body is None or part not in parts:
            continue
        new, msg = {}, []
        for name, p in parts.items():
            if not (name == part or name.startswith(part + "_lod")):
                continue
            # a coarser LOD strays further from its own smoothing: the threshold scales with its edge length
            V, N, b4, af = unfold(p, body, LUMP * _edge(p) / _edge(parts[part]))
            if b4:
                new[name] = T.Part(pre + name, V, N, p.UV, p.J, p.W, p.F, p.material)
                msg.append("%s %d->%d" % (name, b4, af))
        if new:
            by_prefix[pre] = new
            log("%s crumpled vertices: %s" % (pre, ", ".join(msg)))
    if by_prefix:
        T.replace_parts(glb, glb, by_prefix)
    return by_prefix


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    ap.add_argument("--ids", help="comma list (default: every identity)")
    ap.add_argument("--part", default="jersey")
    a = ap.parse_args(argv)
    run(a.glb, a.ids.split(",") if a.ids else None, a.part)
    return 0


if __name__ == "__main__":
    sys.exit(main())
