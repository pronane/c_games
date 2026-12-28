"""A generated hero's head (hair included) on a game's own body, so the game keeps its kits, hands and skeleton.

The generated kits are never used: the generator prints real brands on them whatever the prompt says.  The head is lined
up on the game body's eyes and chin, cut at the neck above the generated collar, thinned, unwrapped again and baked from
the full-detail model; its neck goes on down inside the shirt's collar (the old neck is gone); the body's skin takes the head's colour.

    fit = fit_head("library_owned/.../hero/soccer/v0", "player.glb", "v11_", Marks(eye_px=(1463, 1554, 237), chin_px=407))
"""
from __future__ import annotations

import io
import os
from dataclasses import dataclass

import cv2
import numpy as np
from PIL import Image

from . import gltfread as G
from . import lookmaps as LM
from . import tailor as T

HERO_H = 1.82
FACE_WORLD, FACE_PX, FACE_X0 = .36, 520, 1248          # the front face panel of tools/hero_sheet.py


@dataclass
class Marks:
    """Where the eyes' centres and the chin are in the front face panel of the review sheet (pixels)."""
    eye_px: tuple                 # (x of one eye, x of the other, y)
    chin_px: float
    cut: float = .116             # the cut, metres under the eyes at the sides of the neck (on the game body)
    short: bool = True            # short hair: the top is made whole and smooth (off for curls, twists and long hair)
    slope: float = .35            # how much lower it is at the front (m a metre)


def _hero(folder):
    gl, b = G.read(os.path.join(folder, "model.glb"))[:2]
    p = gl["meshes"][0]["primitives"][0]; a = p["attributes"]
    V, N, UV = (np.asarray(G.accessor(gl, b, a[k]), float) for k in ("POSITION", "NORMAL", "TEXCOORD_0"))
    F = np.asarray(G.accessor(gl, b, p["indices"])).reshape(-1, 3).astype(np.int64)
    lo, hi = V[:, 1].min(), V[:, 1].max(); s = HERO_H / (hi - lo)
    return (V - [0, lo, 0]) * s, N, UV, F


def _tex(folder, name, size=4096):
    im = Image.open(os.path.join(folder, name)).convert("RGB")
    return np.asarray(im if im.width <= size else im.resize((size, size), Image.BOX), np.float32) / 255


def _sample(img, uv):
    h, w = img.shape[:2]
    x = (np.mod(uv[:, 0], 1) * w - .5).astype(np.float32); y = (np.mod(uv[:, 1], 1) * h - .5).astype(np.float32)
    n = len(x); k = 8192; m = -(-n // k) * k
    X = np.zeros(m, np.float32); Y = np.zeros(m, np.float32); X[:n] = x; Y[:n] = y
    return cv2.remap(img, X.reshape(-1, k), Y.reshape(-1, k), cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE).reshape(m, -1)[:n]


def _compact(F, *arrs):
    u, inv = np.unique(F, return_inverse=True)
    return (inv.reshape(-1, 3),) + tuple(x[u] for x in arrs)


def _lin(c):
    return np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4)


def _srgb(c):
    c = np.clip(c, 0, 1)
    return np.where(c <= .0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - .055)


def _raster(UV, F, size):
    """-> triangle index and barycentrics of every texel (index -1 = none)."""
    tid = np.full((size, size), -1, np.int32); bc = np.zeros((size, size, 3), np.float32)
    P = UV * size - .5
    for i, f in enumerate(F):
        a, b, c = P[f]
        x0, y0 = np.floor(np.minimum(np.minimum(a, b), c)).astype(int); x1, y1 = np.ceil(np.maximum(np.maximum(a, b), c)).astype(int)
        x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, size - 1), min(y1, size - 1)
        X, Y = np.meshgrid(np.arange(x0, x1 + 1), np.arange(y0, y1 + 1))
        d = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])
        if abs(d) < 1e-9:
            continue
        w1 = ((X - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (Y - a[1])) / d
        w2 = ((b[0] - a[0]) * (Y - a[1]) - (X - a[0]) * (b[1] - a[1])) / d
        w0 = 1 - w1 - w2; m = (w0 >= -.02) & (w1 >= -.02) & (w2 >= -.02)
        tid[Y[m], X[m]] = i; bc[Y[m], X[m]] = np.stack([w0[m], w1[m], w2[m]], 1)
    return tid, bc


def _pad(img, have, n=12):
    out = img.copy(); have = have.astype(np.uint8)
    k = np.ones((3, 3), np.uint8)
    for _ in range(n):
        w = cv2.blur(have.astype(np.float32), (3, 3)); s = cv2.blur(out * have[..., None].astype(np.float32), (3, 3))
        grown = cv2.dilate(have, k); new = (grown > 0) & (have == 0)
        out[new] = s[new] / w[new][:, None]; have = grown
    return out


def seen_from_outside(V, F, size=900):
    """Mask of the triangles a camera anywhere round the head can see: the scalp under the hair, and the inside of the
    mouth, would otherwise be mixed into the thinned head."""
    import open3d as o3d
    sc = o3d.t.geometry.RaycastingScene(); sc.add_triangles(o3d.core.Tensor(V.astype(np.float32)), o3d.core.Tensor(F.astype(np.uint32)))
    c = (V.min(0) + V.max(0)) / 2; R = np.linalg.norm(V - c, axis=1).max(); hit = np.zeros(len(F), bool)
    k = np.arange(90) + .5; ph = np.arccos(1 - 1.7 * k / 90); th = np.pi * (1 + 5 ** .5) * k               # not from straight below
    g = np.linspace(-R, R, size); X, Y = np.meshgrid(g, g)
    for p, t in zip(ph, th):
        d = np.array([np.cos(t) * np.sin(p), np.cos(p), np.sin(t) * np.sin(p)]); a = np.cross(d, [0, 1, 0] if abs(d[1]) < .9 else [1, 0, 0]); a /= np.linalg.norm(a); b = np.cross(d, a)
        o = c + d * R * 2 + X[..., None] * a + Y[..., None] * b
        q = sc.cast_rays(o3d.core.Tensor(np.concatenate([o, np.broadcast_to(-d, o.shape)], -1).reshape(-1, 6).astype(np.float32)))["primitive_ids"].numpy()
        hit[q[q < len(F)]] = True
    return hit


def mend_hair(P, rgb, crown, seed=5):
    """Bald spots the generator painted into the hair: on the crown, texels much lighter than the hair within 3 cm take
    the colour of a hair texel nearby.  -> (colours, mask of the mended texels)."""
    from scipy.spatial import cKDTree
    k = np.nonzero(crown)[0]; lum = _lin(rgb[k]) @ [.2126, .7152, .0722]; rng = np.random.default_rng(seed)
    some = rng.choice(len(k), min(len(k), 3000), replace=False); tree = cKDTree(P[k][some])
    L = [np.median(lum[some][i]) for i in tree.query_ball_point(P[k][some], .03)]
    typical = np.array(L)[tree.query(P[k])[1]]
    dots = rng.choice(len(k), min(len(k), 40000), replace=False); td = cKDTree(P[k][dots]); near = td.query(P[k][dots], k=12)[1]
    lum = np.median(lum[dots][near], 1)[td.query(P[k])[1]]             # patches, not single strands
    typical = np.minimum(typical, np.median(lum) * 1.3); bad = lum > np.maximum(typical * 2.2, typical + .02)
    out = np.zeros(len(P), bool)
    if not bad.any() or bad.mean() > .35:                            # fair hair with strong strands is not a bald spot
        return rgb, out
    bad |= np.isfinite(cKDTree(P[k][bad]).query(P[k], distance_upper_bound=.003)[0])
    good = np.nonzero(~bad)[0]; _, g = cKDTree(P[k][good]).query(P[k][bad], k=12)
    pick = good[g[np.arange(len(g)), rng.integers(0, 12, len(g))]]; rgb = rgb.copy(); rgb[k[bad]] = .5 * rgb[k[pick]] + .5 * rgb[k[good[g]]].mean(1); out[k[bad]] = True
    return rgb, out


SPLIT = .75                    # the head's own share of its half of the sheet (from the top); its far levels have the rest


def far_levels(head, sheets, tris=(3600, 1500), px=512):
    """Far levels of a baked head: thinned freely (its UV seams would keep most of it), unwrapped again and painted from the
    near one.  `sheets`: the head's square half of each map -> the same with the near head in the top part and the levels under it."""
    import open3d as o3d
    import xatlas
    from scipy.spatial import cKDTree
    S = next(iter(sheets.values())).shape[0]; out = {}; top = int(S * SPLIT); levels = []
    for k, im in sheets.items():
        o = np.empty_like(im); o[:] = im[-1, -1]; o[:top] = cv2.resize(im, (S, top), interpolation=cv2.INTER_AREA); out[k] = o
    sc = o3d.t.geometry.RaycastingScene(); sc.add_triangles(o3d.core.Tensor(head.V.astype(np.float32)), o3d.core.Tensor(head.F.astype(np.uint32))); tree = cKDTree(head.V)
    cn = T.weld(head.V); F = cn[head.F]; F = F[(F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 0] != F[:, 2])]
    for i, n in enumerate(tris):
        m = o3d.geometry.TriangleMesh(o3d.utility.Vector3dVector(head.V), o3d.utility.Vector3iVector(F)).simplify_quadric_decimation(n, boundary_weight=1.0)
        m.remove_degenerate_triangles(); m.remove_duplicated_triangles(); m.remove_unreferenced_vertices()
        V, f = np.asarray(m.vertices), np.asarray(m.triangles).astype(np.uint32); N = T.vertex_normals(V, f.astype(np.int64))
        vm, ix, uv = xatlas.parametrize(V.astype(np.float32), f, N.astype(np.float32)); ix = ix.astype(np.int64); tid, bc = _raster(uv, ix, px); have = tid >= 0
        P = (V[vm][ix[tid[have]]] * bc[have][..., None]).sum(1); q = sc.compute_closest_points(o3d.core.Tensor(P.astype(np.float32)))
        g = head.F[q["primitive_ids"].numpy().astype(np.int64)]; w = q["primitive_uvs"].numpy(); w = np.stack([1 - w.sum(1), w[:, 0], w[:, 1]], 1)[..., None]; huv = (head.UV[g] * w).sum(1)
        for k, im in sheets.items():
            t = np.zeros((px, px, 3), np.float32); t[have] = _sample(im, huv) if k != "_normal" else (.5, .5, 1.); t = _pad(t, have, 6); void = t.sum(2) == 0; t[void] = im[-1, -1]; out[k][top:top + px, i * px:(i + 1) * px] = t
        _, nn = tree.query(V[vm])
        levels.append(T.Part(head.name, V[vm], N[vm], np.stack([(uv[:, 0] + i) * px / S, SPLIT + uv[:, 1] * px / S], 1), head.J[nn], head.W[nn], ix, material=head.material))
    return T.Part(head.name, head.V, head.N, head.UV * [1, SPLIT], head.J, head.W, head.F, material=head.material), out, levels


def fit_head(folder, glb, prefix, marks: Marks, tris=11000, size=2048, log=print, base=None):
    """-> (parts {"body": Part, head-only parts removed: None}, images {"": rgb, "_normal": rgb, "_orm": rgb}, report)."""
    import open3d as o3d
    import xatlas
    o3d.utility.set_verbosity_level(o3d.utility.VerbosityLevel.Error)
    base = base or prefix; parts = T.read_parts(glb, base); body = parts["body"]        # base: whose body he gets
    j, buf = T.read_glb(glb); sk = j["skins"][0]; names = [j["nodes"][k]["name"] for k in sk["joints"]]
    ibm = np.asarray(G.accessor(*G.read(glb)[:2], sk["inverseBindMatrices"]), float).reshape(-1, 4, 4).transpose(0, 2, 1)
    at = {n: np.linalg.inv(m)[:3, 3] for n, m in zip(names, ibm)}
    eye = (at["LEye"] + at["REye"]) / 2; ids = {n: k for k, n in enumerate(names)}
    # the game body's chin: its lowest point ahead of the jaw joint
    jaw = (body.W * (body.J == ids["Jaw"])).sum(1) > .6
    chin = body.V[jaw & (body.V[:, 2] > at["Jaw"][2] + .03), 1].min()
    # ---- line the head up
    V, N, UV, F = _hero(folder)
    top = V[:, 1].max(); hx, hz = V[V[:, 1] > top - .22][:, [0, 2]].mean(0); px = FACE_WORLD / FACE_PX
    ex = ((marks.eye_px[0] + marks.eye_px[1]) / 2 - FACE_X0 - FACE_PX / 2) * px + hx
    ey = top - .14 + (FACE_PX / 2 - marks.eye_px[2]) * px
    s_chin = (eye[1] - chin) / ((marks.chin_px - marks.eye_px[2]) * px); s_eyes = abs(at["LEye"][0] - at["REye"][0]) / (abs(marks.eye_px[1] - marks.eye_px[0]) * px)
    s = .5 * (s_chin + s_eyes)
    near = (np.abs(np.abs(V[:, 0] - ex) - .5 * abs(marks.eye_px[1] - marks.eye_px[0]) * px) < .006) & (np.abs(V[:, 1] - ey) < .006)
    ez = np.percentile(V[near, 2], 95)
    V = (V - [ex, ey, ez]) * s + [eye[0], eye[1], eye[2] + .012]
    # ---- cut at the neck
    foot_y = lambda t: at["Neck"][1] - .012 - .036 * np.clip(np.cos(t), 0, 1) ** 1.5      # noqa: E731  (lower at the throat, where a collar is open)
    height = lambda P: P[:, 1] - (eye[1] - marks.cut) + marks.slope * (P[:, 2] - at["Neck"][2])   # noqa: E731
    far = np.hypot(V[:, 0] - eye[0], V[:, 2] - at["Head"][2]) < .19
    keep = ((height(V) > 0) & far)[F].all(1)
    hF, hV, hN, hUV = _compact(F[keep], V, N, UV)
    hF, hV, hN, hUV = _compact(hF[seen_from_outside(hV, hF)], hV, hN, hUV)
    weld = T.weld(hV); wF = weld[hF]; wF = wF[(wF[:, 0] != wF[:, 1]) & (wF[:, 1] != wF[:, 2]) & (wF[:, 0] != wF[:, 2])]
    # only the piece that holds the face, and pieces of a fair size (hair)
    m = o3d.geometry.TriangleMesh(o3d.utility.Vector3dVector(hV), o3d.utility.Vector3iVector(wF))
    lab, cnt, _ = m.cluster_connected_triangles(); lab, cnt = np.asarray(lab), np.asarray(cnt)
    m.remove_triangles_by_mask(cnt[lab] < 60); m.remove_unreferenced_vertices()
    if marks.short:                                                  # one whole surface round everything that can be seen: no tears, no layers
        o3d.utility.random.seed(1); m.triangle_normals = o3d.utility.Vector3dVector(); m.vertex_normals = o3d.utility.Vector3dVector(T.vertex_normals(np.asarray(m.vertices), np.asarray(m.triangles).astype(np.int64)))
        pc = m.sample_points_uniformly(400000, use_triangle_normal=False); m, _ = o3d.geometry.TriangleMesh.create_from_point_cloud_poisson(pc, depth=9, n_threads=2)
        A = np.asarray(m.vertices); m.remove_vertices_by_mask((height(A) <= 0) | (np.hypot(A[:, 0] - eye[0], A[:, 2] - at["Head"][2]) > .19))
        lab, cnt, _ = m.cluster_connected_triangles(); lab, cnt = np.asarray(lab), np.asarray(cnt); m.remove_triangles_by_mask(lab != cnt.argmax()); m.remove_unreferenced_vertices()
    low = m.simplify_quadric_decimation(tris, boundary_weight=4.0)
    low.remove_degenerate_triangles(); low.remove_duplicated_triangles(); low.remove_unreferenced_vertices()
    if marks.short:                                                  # small tears catch the light in the stadium
        A, Fv = np.asarray(low.vertices).copy(), np.asarray(low.triangles).astype(np.int64); E = np.unique(np.sort(np.concatenate([Fv[:, [0, 1]], Fv[:, [1, 2]], Fv[:, [2, 0]]]), 1), axis=0)
        deg = np.bincount(E.ravel(), minlength=len(A))[:, None]; w = np.clip((A[:, 1:2] - eye[1] - .068) / .02, 0, 1)
        for k in range(24):                                          # Taubin: smooth without shrinking
            m_ = np.zeros_like(A); np.add.at(m_, E[:, 0], A[E[:, 1]]); np.add.at(m_, E[:, 1], A[E[:, 0]]); A += w * (.5 if k % 2 == 0 else -.53) * (m_ / np.maximum(deg, 1) - A)
        low.vertices = o3d.utility.Vector3dVector(A)
    LV, LF = np.asarray(low.vertices), np.asarray(low.triangles).astype(np.uint32)
    LN = T.vertex_normals(LV, LF.astype(np.int64))
    # ---- the cut is a clean edge, and the neck goes on down inside the collar
    LF = LF.astype(np.int64); e = np.sort(np.concatenate([LF[:, [0, 1]], LF[:, [1, 2]], LF[:, [2, 0]]]), 1)
    d = np.concatenate([LF[:, [0, 1]], LF[:, [1, 2]], LF[:, [2, 0]]]); _, inv, num = np.unique(e, axis=0, return_inverse=True, return_counts=True)
    rim = d[num[inv.ravel()] == 1]; neck_r = np.hypot(LV[:, 0], LV[:, 2] - at["Neck"][2])
    rim = rim[(height(LV)[rim] < .02).all(1) & (neck_r[rim] < .1).all(1)]; low_v = np.unique(rim)
    from scipy.sparse import coo_matrix                              # only the neck itself goes on down: hair that is cut off at the collar just ends there
    from scipy.sparse.csgraph import connected_components
    lab = connected_components(coo_matrix((np.ones(len(rim)), (rim[:, 0], rim[:, 1])), shape=(len(LV),) * 2), directed=False)[1]
    spread = {k: np.ptp(np.arctan2(LV[rim[lab[rim[:, 0]] == k][:, 0], 0], LV[rim[lab[rim[:, 0]] == k][:, 0], 2] - at["Neck"][2])) * (lab[rim[:, 0]] == k).sum() for k in np.unique(lab[rim[:, 0]])}
    rim = rim[lab[rim[:, 0]] == max(spread, key=spread.get)]; low_v = np.unique(rim)
    PV = LV.copy(); PV[low_v, 1] -= height(LV)[low_v]
    axis = PV[low_v].mean(0)
    LF = LF.astype(np.uint32)
    # ---- new UVs and the bake
    vmap, idx, uv = xatlas.parametrize(LV.astype(np.float32), LF, LN.astype(np.float32))
    idx = idx.astype(np.int64)
    tid, bc = _raster(uv, idx, size); have = tid >= 0; f = idx[tid[have]]; b = bc[have][..., None]
    P = (LV[vmap][f] * b).sum(1)
    hi = o3d.t.geometry.RaycastingScene(); hi.add_triangles(o3d.core.Tensor(hV.astype(np.float32)), o3d.core.Tensor(hF.astype(np.uint32)))
    r = hi.compute_closest_points(o3d.core.Tensor(P.astype(np.float32))); pid = r["primitive_ids"].numpy().astype(np.int64); wuv = r["primitive_uvs"].numpy()
    g = hF[pid]; W3 = np.stack([1 - wuv.sum(1), wuv[:, 0], wuv[:, 1]], 1)[..., None]
    huv = (hUV[g] * W3).sum(1); Nh = (hN[g] * W3).sum(1); Nh /= np.linalg.norm(Nh, axis=1, keepdims=True) + 1e-9
    rgb = _sample(_tex(folder, "base_color.png"), huv); rough = _sample(_tex(folder, "roughness.png"), huv)[:, 0]
    # tangent-space normals against the thinned mesh
    e1, e2 = PV[vmap][idx[:, 1]] - PV[vmap][idx[:, 0]], PV[vmap][idx[:, 2]] - PV[vmap][idx[:, 0]]
    d1, d2 = uv[idx[:, 1]] - uv[idx[:, 0]], uv[idx[:, 2]] - uv[idx[:, 0]]
    det = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]; det[np.abs(det) < 1e-12] = 1e-12
    Tt = (e1 * d2[:, 1:] - e2 * d1[:, 1:]) / det[:, None]; Bt = (e2 * d1[:, :1] - e1 * d2[:, :1]) / det[:, None]
    PN = T.vertex_normals(PV, LF.astype(np.int64))
    n = (LN[vmap][f] * b).sum(1); n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-9
    t = Tt[tid[have]]; t = t - n * (t * n).sum(1, keepdims=True); t /= np.linalg.norm(t, axis=1, keepdims=True) + 1e-9
    bt = np.cross(n, t); bt *= np.sign((bt * Bt[tid[have]]).sum(1, keepdims=True)) + 0.0
    tn = np.stack([(Nh * t).sum(1), -(Nh * bt).sum(1), np.clip((Nh * n).sum(1), .3, 1)], 1); tn /= np.linalg.norm(tn, axis=1, keepdims=True)
    crown = (P[:, 1] > eye[1] + .062) & ((LN[vmap][f] * b).sum(1)[:, 1] > .45)
    rgb, mended = mend_hair(P, rgb, crown); tn[mended] = (0, 0, 1)
    torn = (Nh * n).sum(1) < .6; tn[torn] = (0, 0, 1)                      # flipped or folded pieces of the generated surface
    rough = np.where(crown, np.maximum(rough, .78), rough)             # hair does not shine like skin in the sun
    if mended.any():                                                 # and the torn surface under them is smoothed
        from scipy.spatial import cKDTree
        soft = np.isfinite(cKDTree(P[mended]).query(PV, distance_upper_bound=.012)[0]); E = np.unique(np.sort(np.concatenate([LF[:, [0, 1]], LF[:, [1, 2]], LF[:, [2, 0]]]).astype(np.int64), 1), axis=0)
        deg = np.bincount(E.ravel(), minlength=len(PV))[:, None]
        for _ in range(25):
            m_ = np.zeros_like(PV); np.add.at(m_, E[:, 0], PV[E[:, 1]]); np.add.at(m_, E[:, 1], PV[E[:, 0]]); PV[soft] = (.4 * PV + .6 * m_ / np.maximum(deg, 1))[soft]
        PN = T.vertex_normals(PV, LF.astype(np.int64))
    black = (_lin(rgb) @ [.2126, .7152, .0722] < .035) & (P[:, 1] > eye[1] + .025)      # black hair turned grey in the sun: as a dark metal it keeps no white sheen
    # ---- one skin colour: the body takes the head's
    imgs = LM.glb_images(glb); key = "skin_" + base.rstrip("_")
    old = {k: np.asarray(Image.open(io.BytesIO(imgs[key + k])).convert("RGB").resize((size, size), Image.LANCZOS), np.float32) / 255 for k in ("", "_normal", "_orm") if key + k in imgs}
    nb = (np.abs(body.V[:, 0]) < .12) & (body.V[:, 1] > at["Neck"][1] - .06) & (body.V[:, 1] < at["Neck"][1] + .02) & (body.V[:, 2] > at["Neck"][2] + .02)
    hb = height(P); ring = (hb > .008) & (hb < .03) & (np.hypot(P[:, 0], P[:, 2] - at["Neck"][2]) < .09)
    ring &= P[:, 2] > axis[2]                                        # the front of the neck: at the back there may be hair
    lum = rgb[ring].mean(1); mid = np.abs(lum - np.median(lum)) < .12
    head_c = np.median(_lin(rgb[ring][mid]), 0)
    # generators paint shade onto the neck: the skin colour is half way (in light) to the cheeks', never darker than the neck
    cheek = (P[:, 1] < eye[1] - .030) & (P[:, 1] > eye[1] - .055) & (np.abs(np.abs(P[:, 0]) - .040) < .010) & (P[:, 2] > eye[2] - .035)
    if cheek.sum() > 200:
        head_c = np.maximum(head_c, np.sqrt(head_c * np.median(_lin(rgb[cheek]), 0)))
    body_c = np.median(_lin(_sample(old[""], body.UV[nb])), 0)
    gain = head_c / np.maximum(body_c, 1e-3)
    skin = _srgb(_lin(old[""]) * gain)
    fade = np.clip(1 - hb / .045, 0, 1)[:, None] * (np.hypot(P[:, 0], P[:, 2] - at["Neck"][2]) < .1)[:, None]
    if not marks.short:                                              # hair that hangs over the neck keeps its colour
        fade[(np.hypot(P[:, 0], P[:, 2] - at["Neck"][2]) > .060) & (P[:, 2] < axis[2])] = 0
    rgb = _srgb(_lin(rgb) * (1 - fade) + head_c * fade)
    sheets = {}
    for k, val, blank in (("", rgb, None), ("_normal", tn * .5 + .5, (.5, .5, 1)), ("_orm", np.stack([np.ones(len(rough)), np.clip(rough, .35, .95), np.where(black, .9, 0.)], 1), (1, .7, 0))):
        im = np.zeros((size, size, 3), np.float32); im[have] = val; im = _pad(im, have); un = im.sum(2) == 0
        im[un] = blank if blank is not None else _srgb(head_c)
        left = skin if k == "" else old.get(k, np.full((size, size, 3), blank, np.float32))
        sheets[k] = np.concatenate([left, im], 1)
    # ---- the body without its head, and the two together
    def headless(p):
        gone = p.V[:, 1] > foot_y(np.arctan2(p.V[:, 0], p.V[:, 2] - at["Neck"][2] - .012)) + .002
        return _compact(p.F[~gone[p.F].any(1)], p.V, p.N, p.UV, p.J, p.W)

    def join(p, h):
        bF, bV, bN, bUV, bJ, bW = headless(p)
        return T.Part(prefix + "body", np.r_[bV, h.V], np.r_[bN, h.N], np.r_[bUV * [.5, 1], h.UV * [.5, 1] + [.5, 0]], np.r_[bJ, h.J], np.r_[bW, h.W], np.r_[bF, h.F + len(bV)], material="skin_" + prefix.rstrip("_"))
    from scipy.spatial import cKDTree
    HV, HN, Huv, HF_ = PV[vmap], PN[vmap], uv, idx
    free = cv2.distanceTransform((cv2.dilate(have.astype(np.uint8), np.ones((25, 25), np.uint8)) == 0).astype(np.uint8), cv2.DIST_L2, 5)
    fy, fx = np.unravel_index(free.argmax(), free.shape); plain = np.array([(fx + .5) / size, (fy + .5) / size])      # a patch of plain skin
    first = np.full(len(LV), -1, np.int64); first[vmap[::-1]] = np.arange(len(vmap))[::-1]
    rows = [first]; o3 = o3d.t.geometry.RaycastingScene(); o3.add_triangles(o3d.core.Tensor(body.V.astype(np.float32)), o3d.core.Tensor(body.F.astype(np.uint32)))
    ring = PV[low_v]; end = foot_y(np.arctan2(ring[:, 0], ring[:, 2] - at["Neck"][2] - .012))
                         # it widens onto the shoulders of the body, just under its cut
    core = np.stack([np.full(len(ring), axis[0]), end, np.full(len(ring), at["Neck"][2] + .012)], 1); dd = ring - core; reach = np.hypot(dd[:, 0], dd[:, 2]); dd[:, 1] = 0; dd /= np.linalg.norm(dd, axis=1, keepdims=True)
    hit = o3.cast_rays(o3d.core.Tensor(np.c_[core, dd].astype(np.float32)))["t_hit"].numpy()
    hit = np.where(np.isfinite(hit), hit, np.median(hit[np.isfinite(hit)])); hit = np.minimum(hit, reach + .028); foot = core + dd * (hit - .001)[:, None]
    for k in (0, .2, .4, .6, .8, 1, 1.4):
        r1 = np.full(len(LV), -1, np.int64); r1[low_v] = len(HV) + np.arange(len(low_v)); rows.append(r1)
        q = ring * (1 - k * k) + foot * k * k; q[:, 1] = ring[:, 1] * (1 - k) + foot[:, 1] * k
        if k > 1:                                                     # and tucks in under the body's own edge
            q = foot - dd * .006 - [0, .022, 0]
        HV = np.r_[HV, q]; HN = np.r_[HN, dd]; Huv = np.r_[Huv, np.repeat(plain[None], len(low_v), 0)]
    for r0, r1 in zip(rows[1:-1], rows[2:]):
        x, y = rim[:, 0], rim[:, 1]
        HF_ = np.r_[HF_, np.stack([r0[y], r0[x], r1[x]], 1), np.stack([r0[y], r1[x], r1[y]], 1)]
    canon = T.weld(HV); vn = T.vertex_normals(HV, canon[HF_])[canon]; near_rim = (height(HV) < .012) & (np.hypot(HV[:, 0], HV[:, 2] - at["Neck"][2]) < .13); HN = np.where(near_rim[:, None], vn, HN)
    _, nn = cKDTree(body.V).query(HV); HJ, HW = body.J[nn].copy(), body.W[nn].copy()
    for a in ("Jaw", "LEye", "REye", "Face"):                       # one sealed skin: it turns with the head
        HJ[HJ == ids[a]] = ids["Head"]
    t = np.clip((height(HV) - .02) / .05, 0, 1); t = t * t * (3 - 2 * t)                                    # the neck bends into the head
    t = np.where((height(HV) > -.002) & (np.hypot(HV[:, 0], HV[:, 2] - at["Neck"][2]) > .075), 1., t)         # long hair goes with the head, not the neck
    HW = HW * (1 - t)[:, None]; r_ = np.arange(len(HV)); has = (HJ == ids["Head"]) & (HW > 0); slot = np.where(has.any(1), has.argmax(1), HW.argmin(1))
    HJ[r_, slot] = ids["Head"]; HW[r_, slot] = np.where(has.any(1), HW[r_, slot], 0) + t; HW /= HW.sum(1, keepdims=True)
    head, right, far = far_levels(T.Part("head", HV, HN, Huv, HJ, HW, HF_), {k: v[:, size:] for k, v in sheets.items()})
    sheets = {k: np.concatenate([v[:, :size], right[k]], 1) for k, v in sheets.items()}
    sheets = {k: v if k == "" else cv2.resize(v, (size, size // 2), interpolation=cv2.INTER_AREA) for k, v in sheets.items()}       # relief and shine at half size: a new face costs what an old one did
    out = join(body, head); lods = [join(parts["body_lod%d" % (i + 1)], h) for i, h in enumerate(far) if "body_lod%d" % (i + 1) in parts]
    rep = {"scale": round(float(s), 3), "scale_chin": round(float(s_chin), 3), "scale_eyes": round(float(s_eyes), 3), "tris": [len(x.F) for x in [out] + lods], "head_tris": [len(x.F) for x in [head] + far],
           "skin_gain": gain.round(3).tolist(), "skin_linear": head_c.round(4).tolist(), "top": round(float(HV[:, 1].max()), 3), "hair_mended": round(float(mended.sum() / max(crown.sum(), 1)), 3), "lods": lods}
    log({k: v for k, v in rep.items() if k != "lods"})
    return out, sheets, rep


def drops(parts):
    """The old face's own pieces: eyes, lashes, brows, hair and their detail levels."""
    return {k: None for k in parts if k.split("_lod")[0] in ("eyes", "lashes", "brows", "hair", "hairinner", "hairalt")}


def tone(sheet):
    """A face's skin tone as the games read it: mean luminance of the middle of the (square) skin sheet."""
    im = Image.fromarray((np.clip(sheet, 0, 1) * 255 + .5).astype(np.uint8)).resize((32, 32), Image.BILINEAR)
    return float((np.asarray(im, float)[8:24, 8:24] / 255 @ [.2126, .7152, .0722]).mean())


def whole_heads(glb):
    """The players whose head is one generated piece: no hair, eyes or lashes of their own to look for."""
    return {m["name"][5:] for m in T.read_glb(glb)[0].get("materials", []) if m.get("extras", {}).get("whole_head")}
