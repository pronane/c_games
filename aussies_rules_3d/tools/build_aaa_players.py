#!/usr/bin/env python3
"""Build photorealistic AAA player squad GLBs (52-joint MakeHuman rig preserved).

Produces high-poly, Meshy-tier player models matching the uploaded Meshy reference
visuals (`Gaelic_Football_2/Meshy_AI_clean_football_player.png` & `image_b3b675a8.jpg`):
  - Full 26,754-tri MakeHuman body restoration + Red-Green adaptive curved Loop subdivision
  - Athletic tailored garments (sleeveless AFL guernsey or short-sleeve GAA jersey, crisp 3D rolled
    collar/hem lips, fitted shorts, ribbed socks, hidden covered body culling -> zero skin poke-through)
  - Real 3D Meshy laced studded football boots (`sprite_forge/library_owned/src/meshy/props/boot`)
  - 2K Meshy skin pores/veins/creases + facial micro-normal + ORM across all 9 looks (v0..v8),
    eliminating washed-out chalk skin, v7/v8 face texture glitches, and white eye-lash alpha halos
  - Groomed facial hair / stubble baked cleanly without coarse beard_shell polygon blobs
  - Dense multi-layer strand hair cards + LOD0 / LOD1 / LOD2 hierarchy + provenance report

Usage:
  /tmp/sfvenv/bin/python aussies_rules_3d/tools/build_aaa_players.py --sport afl
  /tmp/sfvenv/bin/python aussies_rules_3d/tools/build_aaa_players.py --sport gaa
"""
from __future__ import annotations

import argparse
import io
import json
import os
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "sprite_forge"))

from sforge import haircards as HC
from sforge import lookbuild as LB
from sforge import lookmaps as LM
from sforge import lookprops as LP
from sforge import photoscan as PS
from sforge import skinlod as SL
from sforge import tailor as T
from sforge.glbpack import _acc_bytes, read_glb

MESHY_ROOT = REPO / "sprite_forge" / "library_owned" / "src" / "meshy"
MESHY_TEX = MESHY_ROOT / "textures"
MESHY_BOOT = MESHY_ROOT / "props" / "boot"
MH_SKIN_2K = REPO / "Gaelic_Football_3d" / "assets" / "source" / "young_lightskinned_male_diffuse.png"
MH_TEMPLATE_GLB = REPO / "Gaelic_Football_3d" / "assets" / "source" / "makehuman_template.glb"

PREFIXES = [f"v{i}_" for i in range(9)]


def load_full_body_faces() -> np.ndarray:
    """Return the complete un-culled 26,754-triangle MakeHuman body face array (exact vertex index match)."""
    mh = read_parts_safe(str(MH_TEMPLATE_GLB), "")["makehuman_template"]
    return mh.F.copy()


def restore_full_body(body: T.Part, full_F: np.ndarray) -> T.Part:
    """Restore missing chest, collarbone, shoulder, and neck triangles onto MakeHuman morphed vertices."""
    assert len(body.V) == 14517 and int(full_F.max()) < len(body.V)
    N = _welded_normals(body.V, full_F)
    return T.Part(
        body.name, body.V, N, body.UV, body.J, body.W, full_F.copy(),
        material=body.material, image=body.image, C=body.C, extras=dict(body.extras),
    )


# --------------------------------------------------------------------------- GLB safe part reader
def read_parts_safe(glb_path: str, prefix: str) -> dict[str, T.Part]:
    """Like tailor.read_parts, but handles primitives missing TEXCOORD_0."""
    j, b = read_glb(glb_path)
    out: dict[str, T.Part] = {}
    for nd in j["nodes"]:
        name = nd.get("name", "")
        if "mesh" not in nd or not name.startswith(prefix):
            continue
        pr = j["meshes"][nd["mesh"]]["primitives"][0]
        at = pr["attributes"]

        def acc(ix, n):
            return np.frombuffer(_acc_bytes(j, b, ix), np.float32).reshape(-1, n)

        def acc_int(ix, n):
            dt = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32}[j["accessors"][ix]["componentType"]]
            return np.frombuffer(_acc_bytes(j, b, ix), dt).reshape(-1, n)

        V = acc(at["POSITION"], 3).astype(float)
        N = acc(at["NORMAL"], 3).astype(float)
        UV = acc(at["TEXCOORD_0"], 2).astype(float) if "TEXCOORD_0" in at else np.zeros((len(V), 2), float)
        J = acc_int(at["JOINTS_0"], 4).astype(int)
        W = acc(at["WEIGHTS_0"], 4).astype(float)
        ct = j["accessors"][pr["indices"]]["componentType"]
        dt = {5125: np.uint32, 5123: np.uint16, 5121: np.uint8}[ct]
        F = np.frombuffer(_acc_bytes(j, b, pr["indices"]), dt).reshape(-1, 3).astype(np.int64)
        mi = pr.get("material")
        mname = j["materials"][mi].get("name", "") if mi is not None else ""
        img = ""
        if mi is not None:
            tx = j["materials"][mi].get("pbrMetallicRoughness", {}).get("baseColorTexture")
            if tx is not None:
                img = j["images"][j["textures"][tx["index"]]["source"]].get("name", "")
        C = None
        if "COLOR_0" in at:
            c_acc = j["accessors"][at["COLOR_0"]]
            ncomp = {"VEC3": 3, "VEC4": 4}[c_acc["type"]]
            if c_acc["componentType"] == 5126:
                C = acc(at["COLOR_0"], ncomp).astype(float)
            else:
                C = acc_int(at["COLOR_0"], ncomp).astype(float) / (65535.0 if c_acc["componentType"] == 5123 else 255.0)
        key = name[len(prefix):]
        out[key] = T.Part(key, V, N, UV, J, W, F, mname, img, C=C)
    return out


# --------------------------------------------------------------------------- Mesh smoothing & Red-Green subdivision
def _welded_normals(V: np.ndarray, F: np.ndarray) -> np.ndarray:
    """Compute area-weighted smooth vertex normals across coincident positions (seam-free)."""
    canon, inv = np.unique(np.round(V * 1e5).astype(np.int64), axis=0, return_inverse=True)
    Fc = inv[F]
    v0, v1, v2 = V[F[:, 0]], V[F[:, 1]], V[F[:, 2]]
    fn = np.cross(v1 - v0, v2 - v0)
    Nc = np.zeros((len(canon), 3), float)
    for k in range(3):
        np.add.at(Nc, Fc[:, k], fn)
    Nc /= np.maximum(np.linalg.norm(Nc, axis=1, keepdims=True), 1e-12)
    return Nc[inv]


def subdivide_adaptive_smooth(part: T.Part, edge_thresh: float = 0.017, curve_lift: float = 0.08,
                              vert_smooth: float = 0.25) -> T.Part:
    """Red-Green curved Loop subdivision: splits only coarse edges (> edge_thresh) with 0/1/2/3-edge
    templates so thighs, calves, biceps, shoulders, and cloth become silky-smooth with ZERO T-junctions
    while already-dense fingers, eyelids, lips, and ears stay lean within the 45k LOD0 budget."""
    V = np.asarray(part.V, float)
    F = np.asarray(part.F, np.int64)
    UV = np.asarray(part.UV, float)
    J = np.asarray(part.J, np.int64)
    W = np.asarray(part.W, float)
    UV2 = np.asarray(part.UV2, float) if part.UV2 is not None else None
    C = np.asarray(part.C, float) if part.C is not None else None
    N0 = _welded_normals(V, F)

    _, inv = np.unique(np.round(V * 1e5).astype(np.int64), axis=0, return_inverse=True)
    n_c = int(inv.max()) + 1
    Vc = np.zeros((n_c, 3), float)
    Nc = np.zeros((n_c, 3), float)
    cnt_c = np.zeros(n_c, float)
    np.add.at(Vc, inv, V)
    np.add.at(Nc, inv, N0)
    np.add.at(cnt_c, inv, 1.0)
    Vc /= np.maximum(cnt_c, 1.0)[:, None]
    Nc /= np.maximum(np.linalg.norm(Nc, axis=1, keepdims=True), 1e-12)

    Fc = inv[F]
    edge_opps: dict[tuple[int, int], list[int]] = {}
    nbrs: list[set[int]] = [set() for _ in range(n_c)]
    for fc in Fc:
        a, b, c = int(fc[0]), int(fc[1]), int(fc[2])
        for u, v, opp in ((a, b, c), (b, c, a), (c, a, b)):
            if u == v:
                continue
            ek = (u, v) if u < v else (v, u)
            edge_opps.setdefault(ek, []).append(opp)
            nbrs[u].add(v)
            nbrs[v].add(u)

    boundary_c = np.zeros(n_c, bool)
    split_edge: set[tuple[int, int]] = set()
    active_c = np.zeros(n_c, bool)
    for (u, v), opps in edge_opps.items():
        if len(opps) == 1:
            boundary_c[u] = True
            boundary_c[v] = True
        if float(np.linalg.norm(Vc[v] - Vc[u])) > edge_thresh:
            split_edge.add((u, v))
            active_c[u] = True
            active_c[v] = True

    if not split_edge:
        return part

    Vc_smooth = Vc.copy()
    if vert_smooth > 0:
        for ci in range(n_c):
            if boundary_c[ci] or not active_c[ci] or not nbrs[ci]:
                continue
            avg = Vc[list(nbrs[ci])].mean(0)
            Vc_smooth[ci] = (1.0 - vert_smooth) * Vc[ci] + vert_smooth * avg

    edge_pos: dict[tuple[int, int], np.ndarray] = {}
    for ek in split_edge:
        u, v = ek
        opps = edge_opps[ek]
        if len(opps) == 2:
            mid = 0.375 * (Vc[u] + Vc[v]) + 0.125 * (Vc[opps[0]] + Vc[opps[1]])
            if curve_lift > 0:
                dv = Vc[v] - Vc[u]
                el = np.linalg.norm(dv)
                if el > 1e-6:
                    n_avg = Nc[u] + Nc[v]
                    n_avg /= max(np.linalg.norm(n_avg), 1e-9)
                    k = abs(np.dot(Nc[v] - Nc[u], dv / el))
                    mid = mid + n_avg * (curve_lift * el * min(k, 1.5))
        else:
            b_nbrs_u = [w for w in nbrs[u] if boundary_c[w] and w != v and len(edge_opps.get((min(u, w), max(u, w)), [])) == 1]
            b_nbrs_v = [w for w in nbrs[v] if boundary_c[w] and w != u and len(edge_opps.get((min(v, w), max(v, w)), [])) == 1]
            if b_nbrs_u and b_nbrs_v:
                mid = 0.5625 * (Vc[u] + Vc[v]) - 0.0625 * (Vc[b_nbrs_u[0]] + Vc[b_nbrs_v[0]])
            else:
                mid = 0.5 * (Vc[u] + Vc[v])
        edge_pos[ek] = mid

    mid_idx_map: dict[tuple[int, int], int] = {}
    next_idx = len(V)
    app_V, app_UV, app_J, app_W, app_UV2, app_C = [], [], [], [], [], []

    def get_mid(a: int, b: int) -> int:
        nonlocal next_idx
        key = (a, b) if a < b else (b, a)
        if key in mid_idx_map:
            return mid_idx_map[key]
        ca, cb = int(inv[a]), int(inv[b])
        ek = (ca, cb) if ca < cb else (cb, ca)
        pos = edge_pos[ek] if ek in edge_pos else 0.5 * (V[a] + V[b])
        app_V.append(pos)
        app_UV.append(0.5 * (UV[a] + UV[b]))
        if np.array_equal(J[a], J[b]):
            app_J.append(J[a])
            w = 0.5 * (W[a] + W[b])
            app_W.append(w / max(w.sum(), 1e-9))
        else:
            acc: dict[int, float] = {}
            for jv, wv in zip(J[a], W[a]):
                if wv > 0:
                    acc[int(jv)] = acc.get(int(jv), 0.0) + 0.5 * float(wv)
            for jv, wv in zip(J[b], W[b]):
                if wv > 0:
                    acc[int(jv)] = acc.get(int(jv), 0.0) + 0.5 * float(wv)
            top = sorted(acc.items(), key=lambda kv: -kv[1])[:4]
            while len(top) < 4:
                top.append((0, 0.0))
            jt = np.array([k for k, _ in top], np.int64)
            wt = np.array([val for _, val in top], float)
            wt /= max(wt.sum(), 1e-9)
            app_J.append(jt)
            app_W.append(wt)
        if UV2 is not None:
            app_UV2.append(0.5 * (UV2[a] + UV2[b]))
        if C is not None:
            app_C.append(0.5 * (C[a] + C[b]))
        mid_idx_map[key] = next_idx
        next_idx += 1
        return mid_idx_map[key]

    def is_split(a: int, b: int) -> bool:
        ca, cb = int(inv[a]), int(inv[b])
        return (ca, cb) in split_edge or (cb, ca) in split_edge

    tris = []
    for a, b, c in F:
        a, b, c = int(a), int(b), int(c)
        sab, sbc, sca = is_split(a, b), is_split(b, c), is_split(c, a)
        cnt_s = int(sab) + int(sbc) + int(sca)
        if cnt_s == 0:
            tris.append((a, b, c))
        elif cnt_s == 1:
            if sab:
                m = get_mid(a, b); tris.extend([(a, m, c), (m, b, c)])
            elif sbc:
                m = get_mid(b, c); tris.extend([(b, m, a), (m, c, a)])
            else:
                m = get_mid(c, a); tris.extend([(c, m, b), (m, a, b)])
        elif cnt_s == 2:
            if not sbc:
                a, b, c = c, a, b
            elif not sab:
                a, b, c = b, c, a
            mab = get_mid(a, b)
            mbc = get_mid(b, c)
            tris.extend([(mab, b, mbc), (a, mab, mbc), (a, mbc, c)])
        else:
            mab, mbc, mca = get_mid(a, b), get_mid(b, c), get_mid(c, a)
            tris.extend([(a, mab, mca), (mab, b, mbc), (mca, mbc, c), (mab, mbc, mca)])

    new_F = np.asarray(tris, np.int64)
    V_out = np.vstack([Vc_smooth[inv], np.asarray(app_V, float)]) if app_V else Vc_smooth[inv]
    UV_out = np.vstack([UV, np.asarray(app_UV, float)]) if app_UV else UV
    J_out = np.vstack([J, np.asarray(app_J, np.int64)]) if app_J else J
    W_out = np.vstack([W, np.asarray(app_W, float)]) if app_W else W
    UV2_out = np.vstack([UV2, np.asarray(app_UV2, float)]) if (UV2 is not None and app_UV2) else UV2
    C_out = np.vstack([C, np.asarray(app_C, float)]) if (C is not None and app_C) else C
    N_out = _welded_normals(V_out, new_F)
    return T.Part(part.name, V_out, N_out, UV_out, J_out, W_out, new_F,
                  material=part.material, image=part.image, C=C_out,
                  extras=dict(part.extras), UV2=UV2_out)


# --------------------------------------------------------------------------- Sleeveless AFL & Athletic Tailoring
def trim_sleeveless_jersey(jersey: T.Part) -> T.Part:
    """Cut sleeves cleanly at the deltoid seam while keeping full shoulder straps, ribcage wrap, and V/crew neck."""
    V = jersey.V
    x, y, z = V[:, 0], V[:, 1], V[:, 2]
    ax = np.abs(x)

    arm_limit = np.where(y >= 1.24, 0.148 + 0.024 * np.clip((y - 1.24) / 0.19, 0.0, 1.0), 0.35)
    in_arm = ax <= arm_limit

    front_scoop = 1.375 + 0.088 * (np.clip(ax / 0.085, 0.0, 1.0) ** 1.3)
    back_scoop = 1.425 + 0.042 * (np.clip(ax / 0.085, 0.0, 1.0) ** 1.5)
    neck_cut_y = np.where(z > 0.015, front_scoop, back_scoop)
    below_collar = (ax >= 0.085) | (y <= neck_cut_y)

    above_waist = y >= 0.895

    keep_v = in_arm & below_collar & above_waist
    keep_f = keep_v[jersey.F].all(1)
    F = jersey.F[keep_f]
    for _ in range(4):
        deg = np.zeros(len(V), int)
        for col in range(3):
            np.add.at(deg, F[:, col], 1)
        bad = (deg[F] == 1).any(1)
        if not bad.any():
            break
        F = F[~bad]
    used, inv = np.unique(F, return_inverse=True)
    return T.Part(
        jersey.name, V[used], jersey.N[used], jersey.UV[used], jersey.J[used], jersey.W[used],
        inv.reshape(-1, 3), material=jersey.material, image=jersey.image,
        C=jersey.C[used] if jersey.C is not None else None,
    )


def trim_gaa_collar_and_waist(jersey: T.Part) -> T.Part:
    """Cleanly lower the high MakeHuman neck into a realistic athletic crew-neck for GAA short-sleeve jerseys."""
    V = jersey.V
    ax, y, z = np.abs(V[:, 0]), V[:, 1], V[:, 2]
    front_scoop = 1.385 + 0.075 * (np.clip(ax / 0.085, 0.0, 1.0) ** 1.3)
    back_scoop = 1.428 + 0.038 * (np.clip(ax / 0.085, 0.0, 1.0) ** 1.5)
    neck_cut_y = np.where(z > 0.015, front_scoop, back_scoop)
    keep_v = ((ax >= 0.085) | (y <= neck_cut_y)) & (y >= 0.895)
    F = jersey.F[keep_v[jersey.F].all(1)]
    for _ in range(4):
        deg = np.zeros(len(V), int)
        for col in range(3):
            np.add.at(deg, F[:, col], 1)
        bad = (deg[F] == 1).any(1)
        if not bad.any():
            break
        F = F[~bad]
    used, inv = np.unique(F, return_inverse=True)
    return T.Part(
        jersey.name, V[used], jersey.N[used], jersey.UV[used], jersey.J[used], jersey.W[used],
        inv.reshape(-1, 3), material=jersey.material, image=jersey.image,
        C=jersey.C[used] if jersey.C is not None else None,
    )


def add_ribbed_collar_trim(jersey: T.Part, ease_collar: float = 0.0028) -> T.Part:
    """Smoothly round & lift the collar/armhole openings so the neckline and armholes are crisp athletic curves."""
    V = jersey.V.copy()
    _, inv = np.unique(np.round(V * 1e5).astype(np.int64), axis=0, return_inverse=True)
    n_c = int(inv.max()) + 1
    Vc = np.zeros((n_c, 3), float)
    cnt = np.zeros(n_c, float)
    np.add.at(Vc, inv, V)
    np.add.at(cnt, inv, 1.0)
    Vc /= np.maximum(cnt, 1.0)[:, None]
    Fc = inv[jersey.F]
    Fc = Fc[(Fc[:, 0] != Fc[:, 1]) & (Fc[:, 1] != Fc[:, 2]) & (Fc[:, 0] != Fc[:, 2])]
    loops = [lp for lp in T.boundary_loops(Fc) if len(lp) >= 8]
    if not loops:
        return jersey

    nb, _ = T.neighbours(Fc, n_c)
    on_openings = np.zeros(n_c, bool)
    for lp in loops:
        lp_arr = np.array(lp)
        if Vc[lp_arr, 1].mean() < 1.05:
            continue
        on_openings[lp_arr] = True

    band = on_openings.copy()
    for _ in range(3):
        nxt = band.copy()
        for i, ns in enumerate(nb):
            if band[i]:
                nxt[ns] = True
        band = nxt
    Vc = T.taubin(Vc, nb, ~band, 12)

    top_lp = max(loops, key=lambda lp: float(Vc[lp, 1].mean()))
    c = Vc[top_lp].mean(0)
    on_top = np.zeros(n_c, bool)
    on_top[top_lp] = True
    band_top = on_top.copy()
    for _ in range(3):
        nxt = band_top.copy()
        for i, ns in enumerate(nb):
            if band_top[i]:
                nxt[ns] = True
        band_top = nxt
    radial = Vc[:, [0, 2]] - c[[0, 2]]
    radial /= np.maximum(np.linalg.norm(radial, axis=1, keepdims=True), 1e-6)
    Vc[on_top, 0] += radial[on_top, 0] * ease_collar
    Vc[on_top, 2] += radial[on_top, 1] * ease_collar
    ring1 = band_top & ~on_top
    Vc[ring1, 0] += radial[ring1, 0] * (ease_collar * 0.45)
    Vc[ring1, 2] += radial[ring1, 1] * (ease_collar * 0.45)

    V_out = Vc[inv]
    N = _welded_normals(V_out, jersey.F)
    return T.Part(jersey.name, V_out, N, jersey.UV, jersey.J, jersey.W, jersey.F,
                  material=jersey.material, image=jersey.image, C=jersey.C,
                  extras=dict(jersey.extras), UV2=jersey.UV2)


def cull_and_recess_body(body: T.Part, garments: list[T.Part]) -> T.Part:
    """Cull body faces deeply covered by tailored garments and softly tuck border skin vertices
    inward so zero skin poke-through occurs in any animation clip."""
    from scipy.spatial import cKDTree

    BV, BN = body.V.copy(), body.N.copy()
    jersey, shorts, socks, boots = garments[0], garments[1], garments[2], garments[3]
    cover_verts = np.zeros(len(BV), bool)
    recess_verts = np.zeros(len(BV), bool)

    if jersey is not None and len(jersey.F):
        jt = cKDTree(jersey.V)
        jd, _ = jt.query(BV, workers=-1)
        under_j = jd < 0.040
        deep_j = under_j & (BV[:, 1] > 0.98) & (BV[:, 1] < 1.35) & (np.abs(BV[:, 0]) < 0.136)
        near_j = under_j & (BV[:, 1] < 1.40) & (np.abs(BV[:, 0]) < 0.155) & ~deep_j
        cover_verts |= deep_j
        recess_verts |= near_j

    if shorts is not None and len(shorts.F):
        st = cKDTree(shorts.V)
        sd, _ = st.query(BV, workers=-1)
        under_s = sd < 0.042
        s_ymin = float(shorts.V[:, 1].min()) + 0.045
        deep_s = under_s & (BV[:, 1] > s_ymin) & (BV[:, 1] < 0.96)
        near_s = under_s & ~deep_s
        cover_verts |= deep_s
        recess_verts |= near_s

    for g, ymin, ymax in ((socks, 0.06, 0.29), (boots, -0.05, 0.09)):
        if g is not None and len(g.F):
            gt = cKDTree(g.V)
            gd, _ = gt.query(BV, workers=-1)
            deep_g = (gd < 0.075) & (BV[:, 1] >= ymin) & (BV[:, 1] <= ymax)
            cover_verts |= deep_g

    keep_visible = (BV[:, 1] > 1.36) | ((np.abs(BV[:, 0]) > 0.142) & (BV[:, 1] > 0.96))
    cover_verts &= ~keep_visible

    keep_f = ~cover_verts[body.F].all(1)
    F_kept = body.F[keep_f]
    used, inv = np.unique(F_kept, return_inverse=True)

    recess_amount = np.where(recess_verts & (BV[:, 1] < 1.47), 0.0038, 0.0)
    BV = BV - BN * recess_amount[:, None]

    V_out = BV[used]
    F_out = inv.reshape(-1, 3)
    N_out = _welded_normals(V_out, F_out)
    return T.Part(
        body.name, V_out, N_out, body.UV[used], body.J[used], body.W[used], F_out,
        material=body.material, image=body.image,
        C=body.C[used] if body.C is not None else None, extras=dict(body.extras),
    )


def athletic_garment_specs(sport: str) -> list[T.Garment]:
    """Tight, sculpted athletic tailoring (smooth pec drape, crisp hems, zero ballooning)."""
    return [
        T.Garment("jersey", "jersey", ease=0.0062, flare=0.002, flare_len=0.035, smooth=22,
                  flare_above=1.18, max_standoff=0.011, skip_lip_below=1.0, extend=0.0,
                  tuck_into="shorts", flutter=0.008, flutter_len=0.07, hem_band=5),
        T.Garment("shorts", "shorts", ease=0.0105, flare=0.008, flare_len=0.09, smooth=8,
                  max_standoff=0.016, flutter=0.009, flutter_len=0.10),
        T.Garment("socks", "socks", ease=0.0055, smooth=5, lip=0.004, extend=0.018),
        T.Garment("boots", "boots", ease=0.004, smooth=400, lip=0.004, flat_sole=True, body_clearance=0),
    ]


def tailor_athletic(parts: dict[str, T.Part], bones: dict, jnames: list[str], sport: str) -> dict[str, T.Part]:
    """Tailor athletic kit + fit Meshy 3D boots + cull covered body + adaptive curved Loop subdivide LOD0."""
    body = parts["body"]
    src_jersey = trim_sleeveless_jersey(parts["jersey"]) if sport == "afl" else trim_gaa_collar_and_waist(parts["jersey"])
    specs = athletic_garment_specs(sport)

    src_map = dict(parts)
    sj = src_jersey
    nb_j, _ = T.neighbours(sj.F, len(sj.V))
    loops_j = T.boundary_loops(sj.F)
    fixed_j = np.zeros(len(sj.V), bool)
    for lp in loops_j:
        fixed_j[lp] = True
    sj_V = T.taubin(sj.V.copy(), nb_j, fixed_j, 14)
    src_map["jersey"] = T.Part(sj.name, sj_V, _welded_normals(sj_V, sj.F), sj.UV, sj.J, sj.W, sj.F,
                               material=sj.material, image=sj.image, C=sj.C)

    nb_b, _ = T.neighbours(body.F, len(body.V))
    chest_band = (body.V[:, 1] > 1.14) & (body.V[:, 1] < 1.37) & (np.abs(body.V[:, 0]) < 0.16)
    b_cloth_V = T.taubin(body.V.copy(), nb_b, ~chest_band, 16)
    src_map["body"] = T.Part(body.name, b_cloth_V, _welded_normals(b_cloth_V, body.F),
                             body.UV, body.J, body.W, body.F, material=body.material, image=body.image)

    if sport == "afl":
        tailored = T.tailor(src_map, bones, garments=specs, joint_names=jnames, log=lambda m: None)
    else:
        from scipy.spatial import cKDTree
        tailored = {}
        for g in specs:
            tuck = float(np.percentile(src_map[g.tuck_into].V[:, 1], 99)) - 0.022 if g.tuck_into else None
            p = T.cut_garment(src_map[g.source], g, tuck, src_map["body"])
            # carry the skin-tight source's MakeHuman-layout UVs onto the cut cloth: the raylib
            # runtime samples kit_*.png + kit_normal/kit_rough_ao with these coordinates (#690)
            src_g = src_map[g.source]
            _, ii = cKDTree(src_g.V).query(p.V)
            p.UV = np.asarray(src_g.UV, float)[ii]
            tailored[g.name] = p
    tailored["jersey"] = add_ribbed_collar_trim(tailored["jersey"], ease_collar=0.0022)

    meshy_boots = LP.fit_boots(str(MESHY_BOOT / "model.glb"), tailored["boots"], collar_frac=0.64, sink=0.005)
    meshy_boots.material = "boots"
    if sport == "gaa":
        uv_b = meshy_boots.UV.copy()
        meshy_boots.UV = np.c_[0.06 + (uv_b[:, 0] % 1.0) * 0.34, 0.87 + (uv_b[:, 1] % 1.0) * 0.09]

    body_clean = cull_and_recess_body(body, [tailored["jersey"], tailored["shorts"], tailored["socks"], meshy_boots])

    body_hd = subdivide_adaptive_smooth(body_clean, edge_thresh=0.035, curve_lift=0.08, vert_smooth=0.24)
    jersey_hd = subdivide_adaptive_smooth(tailored["jersey"], edge_thresh=0.030, curve_lift=0.07, vert_smooth=0.22)
    shorts_hd = subdivide_adaptive_smooth(tailored["shorts"], edge_thresh=0.025, curve_lift=0.07, vert_smooth=0.22)
    socks_hd = subdivide_adaptive_smooth(tailored["socks"], edge_thresh=0.024, curve_lift=0.07, vert_smooth=0.22)

    return {
        "body": body_hd,
        "jersey": jersey_hd,
        "shorts": shorts_hd,
        "socks": socks_hd,
        "boots": meshy_boots,
        "_body_lod1_src": body_clean,
        "_jersey_lod1_src": tailored["jersey"],
        "_shorts_lod1_src": tailored["shorts"],
        "_socks_lod1_src": tailored["socks"],
    }


# --------------------------------------------------------------------------- 2K Meshy Skin, Groomed Facial Hair, Eyes/Lashes/Brows
IDENTITY_SPEC = [
    dict(tone=(1.00, 0.99, 0.98), style="short", hair_col="#382414", beard="none",   eye="brown"),
    dict(tone=(1.04, 0.96, 0.92), style="short", hair_col="#8c421c", beard="full",   eye="green"),
    dict(tone=(0.94, 0.87, 0.81), style="short", hair_col="#4a382b", beard="short",  eye="bluegreen"),
    dict(tone=(0.92, 0.84, 0.77), style="ponytail", hair_col="#1e150e", beard="stubble", eye="brown"),
    dict(tone=(1.05, 0.99, 0.95), style="buzz",  hair_col="#b89352", beard="none",   eye="blue"),
    dict(tone=(0.36, 0.25, 0.20), style="buzz",  hair_col="#110d0b", beard="goatee", eye="brown"),
    dict(tone=(0.64, 0.49, 0.39), style="afro",  hair_col="#23160f", beard="none",   eye="brownlight"),
    dict(tone=(0.97, 0.92, 0.87), style="short", hair_col="#5d5a56", beard="stubble", eye="grey"),
    dict(tone=(0.95, 0.88, 0.78), style="short", hair_col="#2b1e16", beard="none",   eye="brown"),
]


def _hex_rgb(h: str) -> np.ndarray:
    h = h.lstrip("#")
    return np.array([int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)], np.float32)


def _patch_meshy_briefs(alb: np.ndarray, mh_2k: np.ndarray) -> np.ndarray:
    """Replace grey briefs & smooth out Meshy's faint upper-chest polygon shading lines with matched MH 2K skin."""
    out = alb.copy()
    H, W = out.shape[:2]
    yy, xx = np.mgrid[0:H, 0:W]
    u = xx / float(W)
    v = yy / float(H)
    sat = out.max(-1) - out.min(-1)
    grey_box = (u > 0.14) & (u < 0.62) & (v > 0.31) & (v < 0.57) & (sat < 0.055)
    clean_patch = out[int(0.24 * H):int(0.30 * H), int(0.32 * W):int(0.45 * W)]
    mean_skin = clean_patch.mean((0, 1))
    swatch = (u < 0.40) & (v > 0.87)
    mask = grey_box | swatch
    mh_ref = float(mh_2k[int(0.24 * H):int(0.30 * H), int(0.32 * W):int(0.45 * W)].mean())
    mh_matched = np.clip(mh_2k * (mean_skin / max(mh_ref, 1e-4))[None, None, :], 0.0, 1.0)
    if mask.any():
        soft = LM.blur(mask.astype(np.float32), 4.0)
        out = out * (1.0 - soft[..., None]) + mh_matched * soft[..., None]
    torso_top = (u > 0.05) & (u < 0.62) & (v < 0.33)
    torso_soft = LM.blur(torso_top.astype(np.float32), 14.0) * 0.65
    out = out * (1.0 - torso_soft[..., None]) + mh_matched * torso_soft[..., None]
    return out


def _beard_uv_masks(body_part: T.Part, size: int) -> dict[str, np.ndarray]:
    """Rasterize exact 3D jawline, chin, and upper-lip masks from body geometry into UV space."""
    V = body_part.V
    UV_px = np.c_[body_part.UV[:, 0] * size, body_part.UV[:, 1] * size]
    x, y, z = V[:, 0], V[:, 1], V[:, 2]
    ax = np.abs(x)
    jaw = (y >= 1.498) & (y <= 1.576) & (z >= 0.008) & (ax <= 0.072) & (y <= 1.552 + 0.032 * (ax / 0.07))
    lips = (y >= 1.542) & (y <= 1.560) & (ax <= 0.028) & (z >= 0.072)
    stache = (y >= 1.558) & (y <= 1.572) & (ax <= 0.030) & (z >= 0.072)
    goatee = (y >= 1.500) & (y <= 1.546) & (ax <= 0.035) & (z >= 0.045)

    uv_full = np.where((jaw | stache) & ~lips, 1.0, 0.0).astype(np.float32)[:, None]
    uv_goat = np.where((goatee | stache) & ~lips, 1.0, 0.0).astype(np.float32)[:, None]
    _, r_full = LM.raster(UV_px, body_part.F, (size, size), uv_full)
    _, r_goat = LM.raster(UV_px, body_part.F, (size, size), uv_goat)
    return {
        "full": LM.blur(r_full[..., 0], 6.0),
        "goatee": LM.blur(r_goat[..., 0], 5.0),
    }


def _paint_groomed_beard(alb_lin: np.ndarray, nrm: np.ndarray, beard: str, hair_col: str,
                         beard_masks: dict[str, np.ndarray], seed: int) -> tuple[np.ndarray, np.ndarray]:
    """Paint crisp, photorealistic stubble / short athletic beard directly onto exact 3D jaw/chin/lip UVs."""
    if beard == "none":
        return alb_lin, nrm
    H, W = alb_lin.shape[:2]
    rng = np.random.default_rng(seed)
    base_m = beard_masks["goatee"] if beard == "goatee" else beard_masks["full"]
    strength = {"stubble": 0.50, "short": 0.78, "goatee": 0.88, "full": 0.92}[beard]

    follicle = LM.blur(rng.normal(size=(H, W)).astype(np.float32), 0.9)
    follicle = np.clip(0.65 + 0.35 * (follicle / max(float(np.abs(follicle).max()), 1e-4)), 0.30, 1.0)
    mask = np.clip(base_m * strength * (0.76 + 0.36 * follicle), 0.0, 0.94)

    h_lin = LM.srgb_to_lin(_hex_rgb(hair_col)) * 0.28
    alb_out = alb_lin * (1.0 - mask[..., None]) + h_lin[None, None, :] * mask[..., None]
    hn = LM.height_to_normal(mask * 0.0025, 1.8)
    nrm_out = LM.blend_normals(nrm, hn)
    return alb_out, nrm_out


def build_aaa_skins(body_part: T.Part, head_j: tuple[int, ...], out_dir: Path) -> dict[str, dict]:
    """Generate 2K photorealistic skin albedos (JPEG q86) + shared 1K Meshy skin normal & 512px ORM."""
    out_dir.mkdir(parents=True, exist_ok=True)
    S = 2048
    m_base = LM.load(str(MESHY_TEX / "skin" / "v0" / "base_color.png"), "RGB", (S, S))
    mh_2k = LM.load(str(MH_SKIN_2K), "RGB", (S, S))
    m_base = _patch_meshy_briefs(m_base, mh_2k)
    m_nrm = LM.decode_normal(LM.load(str(MESHY_TEX / "skin" / "v0" / "normal.png"), "RGB", (S, S)))
    m_rgh = LM.load(str(MESHY_TEX / "skin" / "v0" / "roughness.png"), "L", (S, S))

    m_lin = LM.srgb_to_lin(m_base)
    head_m = LM.head_mask(body_part, (S, S), head_j, dilate_px=8)
    uvm, _ = LM.raster(np.c_[body_part.UV[:, 0] * S, body_part.UV[:, 1] * S], body_part.F, (S, S))
    beard_masks = _beard_uv_masks(body_part, S)

    # photogrammetry-grade micro-structure (sforge.photoscan, v12): polygonal micro-plates with
    # pores at plate junctions, oriented micro-wrinkle runs, cavity AO and sebum-aware roughness
    scan = PS.skin_scan((S, S), seed=77, plate_px=7.0, wrinkle_wavelength=22.0)
    feather_edge = LM.edge_feather(uvm, 6)
    region_w = np.where(head_m, 0.35, 0.70) * feather_edge
    scan_nrm = LM.height_to_normal(scan["height"] * region_w, 1.35)
    shared_nrm = LM.blend_normals(m_nrm, scan_nrm)

    cav = scan["cavity"] * feather_edge
    rough = np.clip(scan["rough"] + (m_rgh - 0.5) * 0.20, 0.48, 0.78)
    yy, xx = np.mgrid[0:S, 0:S]
    u, v = xx / float(S), yy / float(S)
    tzone = np.exp(-(((u - 0.885) / 0.055) ** 2 + ((v - 0.50) / 0.045) ** 2))
    rough = np.clip(rough - 0.05 * tzone, 0.46, 0.78)
    ao = np.clip(1.0 - 0.22 * cav, 0.80, 1.0)
    shared_orm = np.stack([ao, rough, np.zeros_like(rough)], -1)

    shared_nrm_p = out_dir / "skin_shared_normal.png"
    n_shared_enc = LM.dilate(LM.encode_normal(shared_nrm), uvm, 4)
    Image.fromarray((np.clip(n_shared_enc, 0, 1) * 255 + 0.5).astype(np.uint8)).resize((1024, 1024), Image.LANCZOS).save(shared_nrm_p, optimize=True)
    shared_orm_p = out_dir / "skin_shared_orm.png"
    orm_im = Image.fromarray((np.clip(shared_orm, 0, 1) * 255 + 0.5).astype(np.uint8)).resize((512, 512), Image.LANCZOS)
    orm_im.save(shared_orm_p, optimize=True)

    meta: dict[str, dict] = {
        "_shared_normal": shared_nrm_p.read_bytes(),
        "_shared_orm": shared_orm_p.read_bytes(),
    }
    body_only = np.where(head_m, 0.0, 1.0) * feather_edge
    shade = 1.0 - 0.28 * cav * region_w                      # scanner-baked crevice darkening
    for i, spec in enumerate(IDENTITY_SPEC):
        ident = f"v{i}"
        tone = np.array(spec["tone"], np.float32)
        tone_lin = np.power(np.clip(tone, 0.05, 1.4), 2.1)
        alb_lin = m_lin * tone_lin[None, None, :]
        # scanned-skin life per identity: hemoglobin mottle, crevice shading, faint lentigines
        mottle = PS.hemoglobin_mottle((S, S), seed=900 + i, strength=0.05)
        alb_lin = alb_lin * (1.0 + (mottle - 1.0) * region_w[..., None]) * shade[..., None]
        if float(tone.sum()) > 2.55:                         # freckles read only on lighter tones
            fr = PS.freckles((S, S), seed=1200 + i, density=1 / 3200.0, strength=0.30)
            alb_lin = alb_lin * (1.0 - (1.0 - fr) * body_only)[..., None]
        alb_lin, _ = _paint_groomed_beard(alb_lin, shared_nrm, spec["beard"], spec["hair_col"], beard_masks, seed=500 + i)

        alb_srgb = LM.lin_to_srgb(alb_lin)
        alb_p = out_dir / f"skin_{ident}_albedo.jpg"
        LM.save(str(alb_p), alb_srgb, jpeg_quality=86)
        meta[ident] = {"albedo": alb_p.read_bytes()}
        print(f"  skin {ident}: tone={spec['tone']} beard={spec['beard']} (2048x2048)")
    return meta


def fix_alpha_bleed_rgba(raw: bytes, tint: tuple[float, float, float] | None = None, soften_alpha: float = 1.0) -> bytes:
    """Bleed foreground RGB into alpha=0 pixels to eliminate white halo artifacts on eyelashes/brows."""
    im = Image.open(io.BytesIO(raw)).convert("RGBA")
    a = np.asarray(im, np.float32) / 255.0
    rgb, alp = a[..., :3], a[..., 3]
    if tint is not None:
        rgb = rgb * np.array(tint, np.float32)[None, None, :]
    alp = np.clip(alp * soften_alpha, 0.0, 1.0)
    rgb = LM.dilate(rgb, alp > 0.10, 10)
    out = np.dstack([np.clip(rgb, 0.0, 1.0), alp])
    buf = io.BytesIO()
    Image.fromarray((out * 255 + 0.5).astype(np.uint8), "RGBA").save(buf, "PNG", optimize=True)
    return buf.getvalue()


def enhance_eye_texture(raw: bytes) -> bytes:
    """Rich natural iris contrast and soft warm sclera balance (prevents bright glowing eyeballs)."""
    im = Image.open(io.BytesIO(raw)).convert("RGB")
    a = np.asarray(im, np.float32) / 255.0
    out = np.clip(np.power(np.clip(a, 0.0, 1.0), 1.48) * 0.78, 0.0, 1.0)
    buf = io.BytesIO()
    Image.fromarray((out * 255 + 0.5).astype(np.uint8), "RGB").save(buf, "PNG", optimize=True)
    return buf.getvalue()


# --------------------------------------------------------------------------- Dense Sculpted Hair Cards
def build_aaa_hair(parts_by_v: dict[str, dict[str, T.Part]], imgs: dict[str, bytes], head_j: tuple[int, ...]):
    """Generate dense, natural hair cards (replacing dated bald/mop shells and removing coarse beard blobs)."""
    HC.PLAN.update({
        "short":    dict(n=520, segs=3, length=0.044, width=0.019, lift=(0.0012, 0.0042)),
        "afro":     dict(n=720, segs=2, length=0.026, width=0.022, lift=(0.0022, 0.0095)),
        "ponytail": dict(n=520, segs=3, length=0.068, width=0.021, lift=(0.0012, 0.0035)),
        "buzz":     dict(n=1200, segs=1, length=0.0075, width=0.0095, lift=(0.0012, 0.0016)),
    })
    HC.MAX_TRIS = 3400

    v0_hair = parts_by_v["v0_"].get("hair")
    v0_hairinner = parts_by_v["v0_"].get("hairinner")
    v0_tex = imgs.get(v0_hair.image if v0_hair else "")

    by_prefix: dict[str, dict[str, T.Part | None]] = {}
    mats: dict[str, dict] = {}
    for i, pre in enumerate(PREFIXES):
        spec = IDENTITY_SPEC[i]
        p = parts_by_v[pre]
        work = {"body": p["body"]}
        if spec["style"] == "buzz":
            pass
        elif spec["style"] in ("afro", "ponytail") and "hair" in p:
            work["hair"] = p["hair"]
            if "hairinner" in p:
                work["hairinner"] = p["hairinner"]
        else:
            work["hair"] = p["hair"] if (i in (0, 1, 8) and "hair" in p) else v0_hair
            work["hairinner"] = p.get("hairinner") or v0_hairinner

        img_map = dict(imgs)
        if i in (2, 7) and v0_tex is not None and work.get("hair") is not None:
            img_map[work["hair"].image] = v0_tex

        new_h, style, _ = HC.identity_hair(work, img_map, head_j, seed=21 + i)
        if "hairinner" in new_h and new_h["hairinner"] is not None:
            hi = new_h["hairinner"]
            if len(hi.F) > 600:
                hi = SL.simplify(hi, 0.22, max_angle=25.0)
            N_hi = _welded_normals(hi.V, hi.F)
            V_hi = hi.V - N_hi * 0.0035
            forehead = (V_hi[:, 2] > 0.035) & (V_hi[:, 1] > 1.55) & (V_hi[:, 1] < 1.67)
            V_hi[forehead, 2] -= 0.006
            V_hi[forehead, 1] += 0.004
            scalp_mat = f"hair_scalp_{pre.rstrip('_')}"
            new_h["hairinner"] = T.Part("hairinner", V_hi, N_hi, hi.UV, hi.J, hi.W, hi.F,
                                        material=scalp_mat, image="", C=None)
            col_s = _hex_rgb(spec["hair_col"]) * 0.42
            mats[scalp_mat] = {
                "color": col_s.tolist(),
                "image": None,
                "alpha": "OPAQUE",
                "cutoff": 0.5,
                "double": False,
                "roughness": 0.90,
            }

        mat_name = f"hair_cards_{pre.rstrip('_')}"
        new_h["hair"].material = mat_name
        col = _hex_rgb(spec["hair_col"])
        mats[mat_name] = {
            "color": col.tolist(),
            "image": "hair_cards",
            "alpha": "MASK",
            "cutoff": 0.44,
            "double": True,
            "roughness": 0.78,
        }
        lods = SL.lod_parts(new_h)
        add: dict[str, T.Part | None] = dict(new_h)
        for name in ("hair", "hairinner"):
            for k in (1, 2):
                add[f"{name}_lod{k}"] = lods[name][k - 1] if name in lods else None
        if "hairinner" not in new_h:
            add["hairinner"] = None
        for dead in ("beardshell0", "beardshell1", "facialhair"):
            if dead in p:
                add[dead] = None
        by_prefix[pre] = add
        print(f"  hair {pre}: style={style:8s} cards={new_h['hair'].extras.get('cards', 0):4d} tris={len(new_h['hair'].F):4d}")
    return by_prefix, mats


# --------------------------------------------------------------------------- Meshy Kit & Boot PBR Maps
def build_kit_boot_images(work_dir: Path, sample_parts: dict[str, T.Part]) -> tuple[dict[str, tuple[bytes, str]], dict]:
    """Generate Meshy 1K detail, normal, and ORM maps for jersey, shorts, socks, and two-tone athletic boots."""
    kit_dir = work_dir / "kit"
    kit_dir.mkdir(parents=True, exist_ok=True)
    meshy_work = LB.meshy_roots(str(MESHY_TEX), str(MESHY_BOOT), str(work_dir))
    kit_meta = LM.kit_maps(
        meshy_work,
        str(kit_dir),
        {g: sample_parts[g] for g in ("jersey", "shorts", "socks", "boots")},
        sizes={"jersey": 1024, "shorts": 1024, "socks": 1024, "boots": 1024},
        log=lambda m: print(" ", m),
    )

    # photogrammetry cloth (sforge.photoscan): thread-level weave blended into each garment's
    # normal / roughness / detail - knit jersey, twill shorts, ribbed socks (boots keep Meshy scans)
    for g, (kind, tp) in {"jersey": ("knit", 5.0), "shorts": ("twill", 6.0), "socks": ("rib", 7.0)}.items():
        gm = kit_meta["garments"].get(g)
        if not gm:
            continue
        files = gm["files"]
        n_p = kit_dir / files["normal"]
        n_arr = LM.decode_normal(np.asarray(Image.open(n_p).convert("RGB"), np.float32) / 255.0)
        fs = PS.fabric_scan((n_arr.shape[1], n_arr.shape[0]), seed=400 + len(g), kind=kind, thread_px=tp)
        weave_nrm = LM.height_to_normal(fs["height"] * 0.55, 1.0)
        Image.fromarray((np.clip(LM.encode_normal(LM.blend_normals(n_arr, weave_nrm)), 0, 1) * 255 + 0.5)
                        .astype(np.uint8)).save(n_p, optimize=True)
        o_p = kit_dir / files["orm"]
        o_arr = np.asarray(Image.open(o_p).convert("RGB"), np.float32) / 255.0
        o_arr[..., 1] = np.clip(o_arr[..., 1] + fs["rough_delta"], 0.25, 0.95)
        o_arr[..., 0] = np.clip(o_arr[..., 0] - 0.10 * np.clip(-fs["height"], 0, 1), 0.75, 1.0)
        Image.fromarray((o_arr * 255 + 0.5).astype(np.uint8)).save(o_p, optimize=True)
        d_p = kit_dir / files["detail"]
        d_arr = np.asarray(Image.open(d_p).convert("L"), np.float32) / 255.0
        d_arr = np.clip(d_arr * (1.0 + fs["height"] * 0.10), 0.0, 1.0)
        Image.fromarray((d_arr * 255 + 0.5).astype(np.uint8), "L").save(d_p, optimize=True)
        print(f"  fabric scan {g}: {kind} thread={tp}px")

    boot_base = Image.open(MESHY_BOOT / "base_color.png").convert("RGB")
    boot_rect = LM.garment_rect("boots")
    bw, bh = LM.map_size("boots", {"jersey": 1024, "shorts": 1024, "socks": 1024, "boots": 1024})
    boot_col_canvas = Image.new("RGB", (bw, bh), (230, 232, 235))
    x0, y0, x1, y1 = boot_rect
    for side in ("L", "R"):
        u0, v0, u1, v1 = T.LAYOUT["boots_" + side]
        px0 = int(round((u0 - x0) / (x1 - x0) * bw))
        py0 = int(round((v0 - y0) / (y1 - y0) * bh))
        px1 = int(round((u1 - x0) / (x1 - x0) * bw))
        py1 = int(round((v1 - y0) / (y1 - y0) * bh))
        boot_col_canvas.paste(boot_base.resize((max(1, px1 - px0), max(1, py1 - py0)), Image.LANCZOS), (px0, py0))
    b_arr = np.asarray(boot_col_canvas, np.float32) / 255.0
    b_arr = np.clip((b_arr - 0.5) * 1.12 + 0.52, 0.04, 0.96)
    boot_col_p = kit_dir / "boots_albedo.jpg"
    LM.save(str(boot_col_p), b_arr, jpeg_quality=92)

    images: dict[str, tuple[bytes, str]] = {}
    for g, gm in kit_meta["garments"].items():
        for k, fn in gm["files"].items():
            p_map = kit_dir / fn
            if k == "detail" and g in ("shorts", "socks"):
                arr = np.asarray(Image.open(p_map).convert("L"), np.float32) / 255.0
                arr = np.clip(arr * 1.90, 0.35, 1.0)
                buf_d = io.BytesIO()
                Image.fromarray((arr * 255 + 0.5).astype(np.uint8), "L").save(buf_d, "PNG", optimize=True)
                images[f"kit_{g}_{k}"] = (buf_d.getvalue(), "image/png")
            else:
                images[f"kit_{g}_{k}"] = (p_map.read_bytes(), "image/png")
    images["kit_boots_albedo"] = (boot_col_p.read_bytes(), "image/jpeg")

    atlas = HC.strand_atlas(size=1024, seed=7)
    hc_p = work_dir / "hair_cards.png"
    Image.fromarray((atlas * 255 + 0.5).astype(np.uint8), "RGBA").save(hc_p, optimize=True)
    images["hair_cards"] = (hc_p.read_bytes(), "image/png")
    return images, kit_meta


# --------------------------------------------------------------------------- Main Build & GLB Wiring
def build(sport: str, src_glb: Path, out_glb: Path, work_dir: Path) -> None:
    print(f"=== Building AAA {sport.upper()} Player Squad: {src_glb.name} -> {out_glb.name} ===")
    work_dir.mkdir(parents=True, exist_ok=True)
    bones, jnames = T.skeleton_from_glb(str(src_glb))
    heads = LM.head_joints(str(src_glb))
    orig_imgs = LM.glb_images(str(src_glb))
    full_body_F = load_full_body_faces()

    print("1/5 Tailoring & subdividing body + garments across v0..v8...")
    raw_by_v: dict[str, dict[str, T.Part]] = {}
    tailored_by_v: dict[str, dict[str, T.Part]] = {}
    for pre in PREFIXES:
        raw = read_parts_safe(str(src_glb), pre)
        raw["body"] = restore_full_body(raw["body"], full_body_F)
        raw_by_v[pre] = raw
        t_parts = tailor_athletic(raw, bones, jnames, sport)
        tailored_by_v[pre] = t_parts
        if pre == "v0_":
            print(f"  v0 LOD0 tris: body={len(t_parts['body'].F)} jersey={len(t_parts['jersey'].F)} "
                  f"shorts={len(t_parts['shorts'].F)} socks={len(t_parts['socks'].F)} boots={len(t_parts['boots'].F)}")

    print("2/5 Generating 2K Meshy skin pores/veins/creases + facial hair + eyes/brows/lashes...")
    skin_meta = build_aaa_skins(raw_by_v["v0_"]["body"], heads, work_dir / "skin")

    print("3/5 Generating dense hair cards & LODs...")
    hair_by_v, hair_mats = build_aaa_hair(raw_by_v, orig_imgs, heads)

    print("4/5 Baking Meshy fabric weave/fold normal & ORM maps + hair atlas...")
    if sport == "afl":
        images, kit_meta = build_kit_boot_images(work_dir, tailored_by_v["v0_"])
    else:
        images = {}
        kit_meta = {"garments": {}}
        atlas = HC.strand_atlas(size=1024, seed=7)
        hc_p = work_dir / "hair_cards.png"
        Image.fromarray((atlas * 255 + 0.5).astype(np.uint8), "RGBA").save(hc_p, optimize=True)
        images["hair_cards"] = (hc_p.read_bytes(), "image/png")

    images["skin_shared_normal"] = (skin_meta["_shared_normal"], "image/png")
    images["skin_shared_orm"] = (skin_meta["_shared_orm"], "image/png")
    for i in range(9):
        ident = f"v{i}"
        files = skin_meta[ident]
        if "normal" in files:
            images[f"skin_{ident}_normal"] = (files["normal"], "image/png")

    print("5/5 Generating LOD1/LOD2 and packing GLB...")
    by_prefix: dict[str, dict[str, T.Part | None]] = {}
    for pre in PREFIXES:
        tp = tailored_by_v[pre]
        lod1_src = {
            "body": tp["_body_lod1_src"],
            "jersey": tp["_jersey_lod1_src"],
            "shorts": tp["_shorts_lod1_src"],
            "socks": tp["_socks_lod1_src"],
        }
        lods = SL.lod_parts(lod1_src)
        boot_lods = LP.prop_lods(tp["boots"])

        out_p: dict[str, T.Part | None] = {
            "body": tp["body"],
            "jersey": tp["jersey"],
            "shorts": tp["shorts"],
            "socks": tp["socks"],
            "boots": tp["boots"],
        }
        if sport == "afl":
            out_p["boots_lod1"] = boot_lods[0]
            out_p["boots_lod2"] = boot_lods[1]
            for name in ("body", "jersey", "shorts", "socks"):
                out_p[f"{name}_lod1"] = lods[name][0]
                out_p[f"{name}_lod2"] = lods[name][1]
        for hk, hv in hair_by_v[pre].items():
            if sport == "gaa" and ("_lod1" in hk or "_lod2" in hk):
                continue
            out_p[hk] = hv
        by_prefix[pre] = out_p

    if sport == "afl":
        garment_mats = {
            "jersey": {"color": [1.0, 1.0, 1.0], "roughness": 0.80, "double": True},
            "shorts": {"color": [1.0, 1.0, 1.0], "roughness": 0.82, "double": True},
            "socks":  {"color": [1.0, 1.0, 1.0], "roughness": 0.88, "double": True},
            "boots":  {"color": [1.0, 1.0, 1.0], "image": "kit_boots_albedo", "roughness": 0.42},
        }
    else:
        garment_mats = {
            "jersey": {"color": [1.0, 1.0, 1.0], "roughness": 0.78, "double": True},
            "shorts": {"color": [1.0, 1.0, 1.0], "roughness": 0.82, "double": True},
            "socks":  {"color": [1.0, 1.0, 1.0], "roughness": 0.88, "double": True},
            "boots":  {"color": [1.0, 1.0, 1.0], "roughness": 0.42},
        }
    hair_mats_rp = {
        k: {
            "color": v["color"],
            "image": v.get("image"),
            "alpha": v.get("alpha", "MASK"),
            "cutoff": v.get("cutoff", 0.44),
            "double": v.get("double", True),
            "roughness": v.get("roughness", 0.78),
        }
        for k, v in hair_mats.items()
    }
    all_mats = {**garment_mats, **hair_mats_rp}

    def image_filter(idx, im, raw):
        nm = im.get("name", "")
        if nm.startswith("skin_v") and nm in [f"skin_v{i}" for i in range(9)]:
            return skin_meta[nm.replace("skin_", "")]["albedo"]

        if nm.startswith("eyelashes_"):
            return fix_alpha_bleed_rgba(raw, tint=(0.18, 0.14, 0.12), soften_alpha=0.90)
        if nm.startswith("eyebrows_"):
            return fix_alpha_bleed_rgba(raw, tint=(0.48, 0.44, 0.40), soften_alpha=0.82)
        if nm.startswith("eyes_"):
            return enhance_eye_texture(raw)
        return None

    tmp_glb = work_dir / "tmp_replaced.glb"
    T.replace_parts(str(src_glb), str(tmp_glb), by_prefix, materials=all_mats,
                    images=images, image_filter=image_filter)

    j, buf = read_glb(str(tmp_glb))
    imgs = j["images"]
    img_ix = {im.get("name"): k for k, im in enumerate(imgs)}
    for k, im in enumerate(imgs):
        if "bufferView" in im:
            bv = j["bufferViews"][im["bufferView"]]
            o = bv.get("byteOffset", 0)
            if buf[o:o + 3] == b"\xff\xd8\xff":
                im["mimeType"] = "image/jpeg"

    texs = j.setdefault("textures", [])
    tex_of: dict[str, int] = {}

    def tex(name: str) -> int:
        if name not in tex_of:
            texs.append({"source": img_ix[name], "sampler": 0, "name": name})
            tex_of[name] = len(texs) - 1
        return tex_of[name]

    mats_j = j["materials"]
    by_name = {}
    for m in mats_j:
        by_name.setdefault(m["name"], m)

    for g, gm in kit_meta["garments"].items():
        m = by_name.get(g)
        if m is None:
            continue
        tt = {"KHR_texture_transform": {
            "offset": gm["KHR_texture_transform"]["offset"],
            "scale": gm["KHR_texture_transform"]["scale"],
        }}
        m["normalTexture"] = {"index": tex(f"kit_{g}_normal"), "scale": 1.0, "extensions": tt}
        m["occlusionTexture"] = {"index": tex(f"kit_{g}_orm"), "strength": 1.0, "extensions": tt}
        pbr = m.setdefault("pbrMetallicRoughness", {})
        pbr["metallicRoughnessTexture"] = {"index": tex(f"kit_{g}_orm"), "extensions": tt}
        pbr["metallicFactor"] = 1.0
        pbr["roughnessFactor"] = 1.0
        if g == "boots":
            pbr["baseColorTexture"] = {"index": tex("kit_boots_albedo"), "extensions": tt}
        else:
            pbr["baseColorTexture"] = {"index": tex(f"kit_{g}_detail"), "extensions": tt}
        m.setdefault("extras", {})["kit_detail"] = {
            "index": tex(f"kit_{g}_detail"),
            "KHR_texture_transform": tt["KHR_texture_transform"],
        }

    for i in range(9):
        ident = f"v{i}"
        m = by_name.get(f"skin_{ident}")
        if m is None:
            continue
        nrm_key = f"skin_{ident}_normal" if f"skin_{ident}_normal" in img_ix else "skin_shared_normal"
        m["normalTexture"] = {"index": tex(nrm_key), "scale": 1.0}
        m["occlusionTexture"] = {"index": tex("skin_shared_orm"), "strength": 1.0}
        pbr = m.setdefault("pbrMetallicRoughness", {})
        pbr["metallicRoughnessTexture"] = {"index": tex("skin_shared_orm")}
        pbr["metallicFactor"] = 1.0
        pbr["roughnessFactor"] = 1.0

    for m in mats_j:
        if m.get("name", "").startswith("eyes_"):
            pbr = m.setdefault("pbrMetallicRoughness", {})
            pbr["roughnessFactor"] = 0.24
            pbr["metallicFactor"] = 0.0

    lod2_of: dict[int, int] = {}
    for nd in j["nodes"]:
        if "mesh" not in nd or not nd.get("name", "").endswith("_lod2"):
            continue
        for pr in j["meshes"][nd["mesh"]]["primitives"]:
            mi = pr.get("material")
            if mi is None or "normalTexture" not in mats_j[mi]:
                continue
            if mi not in lod2_of:
                c = json.loads(json.dumps(mats_j[mi]))
                c.pop("normalTexture", None)
                c.setdefault("extras", {}).update({"lod2_of": mi, "normal_map": False})
                mats_j.append(c)
                lod2_of[mi] = len(mats_j) - 1
            pr["material"] = lod2_of[mi]

    used_ext = set(j.get("extensionsUsed", []))
    used_ext.add("KHR_texture_transform")
    j["extensionsUsed"] = sorted(used_ext)
    j["asset"].setdefault("extras", {})["aaa_look"] = {
        "pipeline": "build_aaa_players.py",
        "sport": sport,
        "meshy_assets": "LicenseRef-Owned-Meshy",
        "base_rig": "CC0 MakeHuman 52-joint",
        "kit_maps": {g: {"rect": gm["rect"], "size": gm["size"]} for g, gm in kit_meta["garments"].items()},
    }

    js = json.dumps(j, separators=(",", ":")).encode()
    while len(js) % 4:
        js += b" "
    b = bytes(buf)
    while len(b) % 4:
        b += b"\0"
    total_len = 12 + 8 + len(js) + 8 + len(b)
    out_bytes = (
        struct.pack("<III", 0x46546C67, 2, total_len)
        + struct.pack("<II", len(js), 0x4E4F534A) + js
        + struct.pack("<II", len(b), 0x004E4942) + b
    )
    out_glb.parent.mkdir(parents=True, exist_ok=True)
    out_glb.write_bytes(out_bytes)
    mb = len(out_bytes) / (1024 * 1024)
    print(f"Wrote {out_glb} ({mb:.2f} MB, {len(j['meshes'])} meshes, {len(j['images'])} images, {len(j['animations'])} clips)")

    if sport == "gaa":
        parts_lines = ["# mesh variant role  (AAA Meshy-look squad; roles: body kit hair brows lashes eyes)"]
        for mi, m in enumerate(j["meshes"]):
            nm = m.get("name", "")
            var = int(nm[1]) if len(nm) >= 3 and nm[0] == "v" and nm[2] == "_" and nm[1].isdigit() else 0
            part = nm.split("_", 1)[1] if "_" in nm else nm
            if part == "body":
                role = "body"
            elif part in ("jersey", "shorts", "socks", "boots"):
                role = "kit"
            elif part in ("eyes", "lashes", "brows"):
                role = part
            else:
                role = "hair"
            parts_lines.append(f"{mi} {var} {role}")
        parts_path = out_glb.with_suffix(".parts")
        parts_path.write_text("\n".join(parts_lines) + "\n")
        print(f"Wrote {parts_path} ({len(j['meshes'])} entries)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sport", choices=("afl", "gaa"), default="afl")
    ap.add_argument("--src", default=None)
    ap.add_argument("--out", default=None)
    ap.add_argument("--work", default="/tmp/aaa_players_work")
    args = ap.parse_args()
    if args.sport == "afl":
        src = Path(args.src or (REPO / "aussies_rules_3d" / "public" / "assets" / "gaelic_player.glb"))
        out = Path(args.out or (REPO / "aussies_rules_3d" / "public" / "assets" / "afl_player.glb"))
    else:
        src = Path(args.src or (REPO / "Gaelic_Football_3d" / "assets" / "models" / "gaelic_player.glb"))
        out = Path(args.out or (REPO / "Gaelic_Football_3d" / "assets" / "models" / "gaelic_player.glb"))
    build(args.sport, src, out, Path(args.work) / args.sport)


if __name__ == "__main__":
    main()
