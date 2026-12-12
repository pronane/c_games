"""A small software renderer for look QA (#546): one identity of a squad GLB, bind pose, the GLB's own materials.

No GPU and no engine, so CI can render the same shots anywhere and the numbers mean the same thing every run.
Deferred: a per-triangle raster pass (depth, triangle id, perspective-correct barycentrics, alpha test for MASK
materials) and a vectorised shading pass (mip level per triangle from its texel-to-pixel ratio, tangent-space
normal maps, ORM, base colour x factor, a kit's grey detail tinted by a team colour, key + fill + rim light).

    from sforge import lookrender as LR
    sc = LR.Scene.from_glb(glb, "v0_", lod=0, team="#c81e1e")
    img, ids = sc.render(LR.shot("close", sc), (640, 640))
"""
from __future__ import annotations

import io

import numpy as np
from PIL import Image

from . import lookmaps as LM
from .glbpack import read_glb


def _hex(c):
    c = c.lstrip("#")
    return np.array([int(c[i:i + 2], 16) / 255 for i in (0, 2, 4)])


class Tex:
    """A texture as a mip pyramid of float arrays, filtered by kind (lookmaps.mip_chain)."""

    def __init__(self, arr, kind):
        a = np.asarray(arr, np.float32)
        if a.ndim == 2:
            a = a[..., None]
        self.levels = LM.mip_chain(a if a.shape[2] != 1 else a[..., 0], kind) if kind != "normal" else LM.mip_chain(a, kind)
        self.levels = [l if l.ndim == 3 else l[..., None] for l in self.levels]
        self.kind = kind
        self.h, self.w = self.levels[0].shape[:2]

    def sample(self, uv, lod):
        """Bilinear at the nearest mip level (per sample); uv wraps."""
        out = np.zeros((len(uv), self.levels[0].shape[2]), np.float32)
        lv = np.clip(np.round(lod), 0, len(self.levels) - 1).astype(int)
        for L in np.unique(lv):
            m = lv == L
            img = self.levels[L]
            h, w = img.shape[:2]
            x = (uv[m, 0] % 1.0) * w - .5
            y = (uv[m, 1] % 1.0) * h - .5
            x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
            fx, fy = (x - x0)[:, None], (y - y0)[:, None]
            x0 %= w; y0 %= h
            x1, y1 = (x0 + 1) % w, (y0 + 1) % h
            out[m] = (img[y0, x0] * (1 - fx) * (1 - fy) + img[y0, x1] * fx * (1 - fy) +
                      img[y1, x0] * (1 - fx) * fy + img[y1, x1] * fx * fy)
        return out


class Mat:
    def __init__(self, name):
        self.name = name
        self.color = np.ones(3)
        self.base = self.normal = self.orm = self.detail = None
        self.tt = {}                     # map -> (offset, scale)
        self.alpha_cut = None
        self.rough, self.metal = .7, 0.0


def _tt(info):
    ext = (info or {}).get("extensions", {}).get("KHR_texture_transform") or (info or {}).get("KHR_texture_transform")
    if not ext:
        return None
    return np.array(ext.get("offset", [0, 0]), float), np.array(ext.get("scale", [1, 1]), float)


class Scene:
    def __init__(self):
        self.V = np.zeros((0, 3)); self.N = np.zeros((0, 3)); self.UV = np.zeros((0, 2))
        self.F = np.zeros((0, 3), int); self.fmat = np.zeros(0, int)
        self.mats = []
        self.kind = []                   # per material: skin / kit / hair / other

    @classmethod
    def from_glb(cls, glb, prefix, lod=0, team="#c81e1e", hair="#3a2618", hide=("sleeves", "gloves", "trousers")):
        from .tailor import read_parts
        j, buf = read_glb(glb)
        imgs = LM.glb_images(glb)
        names = [im.get("name") for im in j.get("images", [])]
        parts = read_parts(glb, prefix)
        node_mat = {}
        for nd in j["nodes"]:
            if "mesh" in nd and nd.get("name", "").startswith(prefix):
                pr = j["meshes"][nd["mesh"]]["primitives"][0]
                node_mat[nd["name"][len(prefix):]] = pr.get("material")
        chosen = {}
        for name in parts:
            base = name.split("_lod")[0]
            if base in hide:
                continue
            lv = int(name.split("_lod")[1]) if "_lod" in name else 0
            if lv > lod:
                continue
            if base not in chosen or lv > chosen[base][0]:
                chosen[base] = (lv, name)
        sc = cls()
        cache = {}

        def tex(idx, kind):
            if idx is None:
                return None
            src = j["textures"][idx]["source"]
            key = (src, kind)
            if key not in cache:
                im = Image.open(io.BytesIO(imgs[names[src]]))
                a = np.asarray(im.convert("RGBA" if kind == "coverage" else ("L" if kind == "detail" else "RGB")), np.float32) / 255
                cache[key] = Tex(a, "linear" if kind == "detail" else kind)
            return cache[key]
        mat_ix = {}
        Vs, Ns, UVs, Fs, FM = [], [], [], [], []
        off = 0
        team_c = _hex(team)
        for base, (lv, name) in sorted(chosen.items()):
            p = parts[name]
            mi = node_mat.get(name)
            if mi not in mat_ix:
                md = j["materials"][mi] if mi is not None else {"name": "default"}
                m = Mat(md["name"])
                pbr = md.get("pbrMetallicRoughness", {})
                m.color = np.array(pbr.get("baseColorFactor", [1, 1, 1, 1])[:3])
                m.rough, m.metal = pbr.get("roughnessFactor", 1.0), pbr.get("metallicFactor", 1.0)
                if md.get("alphaMode") == "MASK":
                    m.alpha_cut = md.get("alphaCutoff", .5)
                bct = pbr.get("baseColorTexture")
                m.base = tex(bct["index"], "coverage" if m.alpha_cut is not None else "srgb") if bct else None
                if md.get("normalTexture"):
                    m.normal = tex(md["normalTexture"]["index"], "normal"); m.tt["normal"] = _tt(md["normalTexture"])
                if pbr.get("metallicRoughnessTexture"):
                    m.orm = tex(pbr["metallicRoughnessTexture"]["index"], "linear"); m.tt["orm"] = _tt(pbr["metallicRoughnessTexture"])
                kd = md.get("extras", {}).get("kit_detail")
                if kd:
                    m.detail = tex(kd["index"], "detail"); m.tt["detail"] = _tt(kd)
                if md["name"].split("_lod")[0] in ("jersey", "shorts", "socks"):          # the team tint (kits.py)
                    m.color = team_c
                if md["name"].startswith(("hair", "beard", "facial", "eyebrows")):       # the game's HairColor tint
                    m.color = m.color * _hex(hair) / .5
                k = ("skin" if md["name"].startswith("skin") else "kit" if md["name"].split("_lod")[0] in ("jersey", "shorts", "socks", "boots")
                     else "hair" if md["name"].startswith(("hair", "beard", "facial")) else "other")
                mat_ix[mi] = len(sc.mats)
                sc.mats.append(m); sc.kind.append(k)
            Vs.append(p.V); Ns.append(p.N); UVs.append(p.UV); Fs.append(p.F + off); FM.append(np.full(len(p.F), mat_ix[mi]))
            off += len(p.V)
        sc.V, sc.N, sc.UV = np.concatenate(Vs), np.concatenate(Ns), np.concatenate(UVs)
        sc.F, sc.fmat = np.concatenate(Fs), np.concatenate(FM)
        sc.head = parts["body"].V[np.isin(parts["body"].J[np.arange(len(parts["body"].J)), parts["body"].W.argmax(1)],
                                          list(LM.head_joints(glb)))].mean(0)
        return sc

    # ------------------------------------------------------------------------------------------ raster
    def render(self, cam, size, ss=1):
        """-> (RGB float image, per-pixel material index or -1).  ss: supersampling factor (box-filtered down)."""
        W, H = size[0] * ss, size[1] * ss
        eye, target, fov = cam
        fwd = target - eye; fwd /= np.linalg.norm(fwd)
        right = np.cross(fwd, [0, 1, 0]); right /= np.linalg.norm(right)
        up = np.cross(right, fwd)
        rel = self.V - eye
        z = rel @ fwd
        f = 1 / np.tan(np.radians(fov) / 2)
        sx = (rel @ right) / np.maximum(z, 1e-4) * f * (H / 2) + W / 2
        sy = -(rel @ up) / np.maximum(z, 1e-4) * f * (H / 2) + H / 2
        zbuf = np.full((H, W), np.inf, np.float32)
        tid = np.full((H, W), -1, np.int64)
        b1 = np.zeros((H, W), np.float32); b2 = np.zeros((H, W), np.float32)
        P = np.c_[sx, sy]
        F = self.F
        tri_px = P[F]
        area_px = .5 * np.abs((tri_px[:, 1, 0] - tri_px[:, 0, 0]) * (tri_px[:, 2, 1] - tri_px[:, 0, 1]) -
                              (tri_px[:, 2, 0] - tri_px[:, 0, 0]) * (tri_px[:, 1, 1] - tri_px[:, 0, 1]))
        tuv = self.UV[F]
        area_uv = .5 * np.abs((tuv[:, 1, 0] - tuv[:, 0, 0]) * (tuv[:, 2, 1] - tuv[:, 0, 1]) -
                              (tuv[:, 2, 0] - tuv[:, 0, 0]) * (tuv[:, 1, 1] - tuv[:, 0, 1]))
        self._area = (area_px, area_uv)
        vis = (z[F] > .05).all(1)
        alpha_mats = {i for i, m in enumerate(self.mats) if m.alpha_cut is not None and m.base is not None}
        for t in np.nonzero(vis)[0]:
            p = tri_px[t]
            x0, y0 = np.floor(p.min(0)).astype(int)
            x1, y1 = np.ceil(p.max(0)).astype(int)
            x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, W - 1), min(y1, H - 1)
            if x1 < x0 or y1 < y0:
                continue
            xs, ys = np.meshgrid(np.arange(x0, x1 + 1) + .5, np.arange(y0, y1 + 1) + .5)
            (ax, ay), (bx, by), (cx, cy) = p
            d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
            if abs(d) < 1e-12:
                continue
            l0 = ((by - cy) * (xs - cx) + (cx - bx) * (ys - cy)) / d
            l1 = ((cy - ay) * (xs - cx) + (ax - cx) * (ys - cy)) / d
            l2 = 1 - l0 - l1
            ins = (l0 >= 0) & (l1 >= 0) & (l2 >= 0)
            if not ins.any():
                continue
            iz = 1 / z[F[t]]
            w0, w1, w2 = l0 * iz[0], l1 * iz[1], l2 * iz[2]
            s = w0 + w1 + w2
            zz = 1 / s
            pb1, pb2 = w1 / s, w2 / s
            sub = zbuf[y0:y1 + 1, x0:x1 + 1]
            ok = ins & (zz < sub)
            if not ok.any():
                continue
            mi = self.fmat[t]
            if mi in alpha_mats:
                m = self.mats[mi]
                uv = (tuv[t, 0] * (1 - pb1 - pb2)[..., None] + tuv[t, 1] * pb1[..., None] + tuv[t, 2] * pb2[..., None])[ok]
                lod = self._lod(t, m.base)
                a = m.base.sample(uv, np.full(len(uv), lod))[:, 3]
                okk = ok.copy(); okk[ok] = a >= m.alpha_cut
                ok = okk
                if not ok.any():
                    continue
            sub[ok] = zz[ok]
            tid[y0:y1 + 1, x0:x1 + 1][ok] = t
            b1[y0:y1 + 1, x0:x1 + 1][ok] = pb1[ok]
            b2[y0:y1 + 1, x0:x1 + 1][ok] = pb2[ok]
        img, mid = self._shade(tid, b1, b2, eye, right, up, fwd)
        if ss > 1:
            img = img.reshape(H // ss, ss, W // ss, ss, 3).mean((1, 3))
            mid = mid[::ss, ::ss]
        return img, mid

    def _lod(self, t, tex):
        ap, au = self._area
        texels = au[t] * tex.w * tex.h
        return float(max(0.0, .5 * np.log2(max(texels, 1e-9) / max(ap[t], 1e-9))))

    def _shade(self, tid, b1, b2, eye, right, up, fwd):
        H, W = tid.shape
        img = np.zeros((H, W, 3), np.float32)
        bg = np.array([.30, .42, .30])                        # pitch-ish backdrop
        img[:] = bg
        mid = np.full((H, W), -1, int)
        hit = tid >= 0
        if not hit.any():
            return img, mid
        t = tid[hit]
        w1, w2 = b1[hit][:, None], b2[hit][:, None]
        w0 = 1 - w1 - w2
        F = self.F[t]
        uv = self.UV[F[:, 0]] * w0 + self.UV[F[:, 1]] * w1 + self.UV[F[:, 2]] * w2
        n = self.N[F[:, 0]] * w0 + self.N[F[:, 1]] * w1 + self.N[F[:, 2]] * w2
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
        pos = self.V[F[:, 0]] * w0 + self.V[F[:, 1]] * w1 + self.V[F[:, 2]] * w2
        view = eye - pos
        view /= np.linalg.norm(view, axis=1, keepdims=True)
        n = np.where(((n * view).sum(1) < 0)[:, None], -n, n)     # double-sided cards
        # per-triangle tangent frame from the UVs
        e1, e2 = self.V[F[:, 1]] - self.V[F[:, 0]], self.V[F[:, 2]] - self.V[F[:, 0]]
        d1, d2 = self.UV[F[:, 1]] - self.UV[F[:, 0]], self.UV[F[:, 2]] - self.UV[F[:, 0]]
        r = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]
        r = np.where(np.abs(r) < 1e-12, 1e-12, r)
        T = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) / r[:, None]
        B = (e2 * d1[:, 0:1] - e1 * d2[:, 0:1]) / r[:, None]
        T = T - (T * n).sum(1, keepdims=True) * n
        T /= np.maximum(np.linalg.norm(T, axis=1, keepdims=True), 1e-9)
        Bs = np.sign((np.cross(n, T) * B).sum(1, keepdims=True))
        Bv = np.cross(n, T) * np.where(Bs == 0, 1, Bs)
        albedo = np.ones((len(t), 3), np.float32) * .5
        rough = np.full(len(t), .7, np.float32)
        ao = np.ones(len(t), np.float32)
        fm = self.fmat[t]
        for mi in np.unique(fm):
            m = self.mats[mi]
            s = fm == mi
            ts = t[s]
            u = uv[s]

            def tuv(key):
                tt = m.tt.get(key)
                return u if tt is None else tt[0] + u * tt[1]
            lods = np.array([self._lod(x, m.base) for x in ts]) if m.base is not None else None
            if m.base is not None:
                c = m.base.sample(u, lods)[:, :3]
                albedo[s] = LM.srgb_to_lin(c) * LM.srgb_to_lin(m.color)
            else:
                albedo[s] = LM.srgb_to_lin(m.color)
            if m.detail is not None:
                ld = np.array([self._lod(x, m.detail) for x in ts]) - np.log2(max(1e-6, m.tt["detail"][1][0])) if m.tt.get("detail") else \
                    np.array([self._lod(x, m.detail) for x in ts])
                dv = m.detail.sample(tuv("detail"), ld)[:, 0]
                albedo[s] *= np.clip(2 * dv, 0, 2)[:, None]
            if m.normal is not None:
                sc = m.tt.get("normal")[1][0] if m.tt.get("normal") else 1.0
                ln = np.array([self._lod(x, m.normal) for x in ts]) + np.log2(max(sc, 1e-6))
                nm = m.normal.sample(tuv("normal"), ln)[:, :3] * 2 - 1
                nn = T[s] * nm[:, :1] + Bv[s] * nm[:, 1:2] + n[s] * nm[:, 2:3]
                n[s] = nn / np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-9)
            if m.orm is not None:
                sc = m.tt.get("orm")[1][0] if m.tt.get("orm") else 1.0
                lo = np.array([self._lod(x, m.orm) for x in ts]) + np.log2(max(sc, 1e-6))
                o = m.orm.sample(tuv("orm"), lo)
                ao[s], rough[s] = o[:, 0], o[:, 1] * m.rough
            else:
                rough[s] = m.rough
            mid[np.nonzero(hit)[0][s], np.nonzero(hit)[1][s]] = mi
        lights = [(np.array([-.45, .65, .62]), 2.6), (np.array([.6, .3, .5]), .7), (np.array([.2, .5, -.85]), 1.1)]
        col = albedo * .25 * ao[:, None]
        for L, k in lights:
            L = L / np.linalg.norm(L)
            ndl = np.clip(n @ L, 0, None)
            h = L + view
            h /= np.linalg.norm(h, axis=1, keepdims=True)
            power = np.clip(2 / np.maximum(rough, .08) ** 4 - 2, 1, 2048)
            spec = .04 * (power + 2) / 8 * np.clip((n * h).sum(1), 0, None) ** power * ndl
            col += k * (albedo * ndl[:, None] / np.pi * 2 + spec[:, None] * (1 - rough[:, None] * .5))
        out = LM.lin_to_srgb(col / (1 + col))                 # Reinhard, then sRGB
        img[hit] = out * 1.6
        img = np.clip(img, 0, 1)
        return img, mid


# Arena FC's broadcast lens (fed back 5 Dec 2026, Arena PR "telephoto broadcast camera"): 24 m up and 34 m
# back from the play on a 28 degree vertical lens, at 1920x1080.  "arena_broadcast" renders the 480x270 centre
# crop of that frame, so a player has exactly the pixels he gets in the game (~8.9% of 1080, ~96 px).
# 6 Dec (Arena #733): eFootball 27's angle - 16.5 m up, 42 m back, 23 degrees (was 24 m / 34 m / 26): the stands show
# above the far touchline and players are 4% of the frame.
ARENA_BROADCAST = {"offset": (-4.5, 15.3, 42.0), "look_y": 1.2, "fov": 23.0, "frame_h": 1080}


def arena_screen_fraction(height_m=1.82, lens=ARENA_BROADCAST):
    """Share of the game frame's height a player of height_m fills at the focus of Arena's broadcast lens."""
    d = float(np.linalg.norm(np.array(lens["offset"])))
    return height_m / (2 * d * np.tan(np.radians(lens["fov"]) / 2))


def shot(kind, scene, aspect=1.0, crop_h=270):
    """(eye, target, vertical fov) for close / mid / broadcast / arena_broadcast."""
    h = scene.head
    if kind == "close":                                     # head and shoulders
        tgt = h + np.array([0, -.08, 0])
        return tgt + np.array([.15, .02, .75]), tgt, 32.0
    if kind == "mid":                                       # the whole player
        tgt = np.array([0, .95, 0])
        return tgt + np.array([.6, .25, 3.6]), tgt, 34.0
    if kind == "arena_broadcast":                           # Arena FC's own lens, cropped to crop_h rows of 1080
        L = ARENA_BROADCAST
        tgt = np.array([0, L["look_y"], 0])
        half = np.degrees(np.arctan(np.tan(np.radians(L["fov"]) / 2) * crop_h / L["frame_h"]))
        return tgt + np.array(L["offset"]), tgt, 2 * half
    tgt = np.array([0, .9, 0])                              # broadcast: high, far, a long lens
    return tgt + np.array([-9.0, 12.0, 26.0]), tgt, 6.5


# ------------------------------------------------------------------------------------------------ metrics
def luminance(img):
    return LM.srgb_to_lin(np.asarray(img, np.float32)) @ np.array([.2126, .7152, .0722], np.float32)


def metrics(img, mid, scene, ref=None):
    """Per-shot numbers: detail (high-frequency energy on the player), edge sharpness (contrast across the
    silhouette), speckle (share of skin pixels that are single-pixel luminance outliers against their 3x3
    neighbourhood) and, given a supersampled reference, aliasing (RMS difference)."""
    from scipy.ndimage import binary_erosion, median_filter
    Lm = luminance(img) ** (1 / 2.2)
    player = mid >= 0
    skin = np.isin(mid, [i for i, k in enumerate(scene.kind) if k == "skin"])
    inner = binary_erosion(player, iterations=2)
    hp = Lm - LM.blur(Lm, 2.0)
    det = float(np.sqrt((hp[inner] ** 2).mean())) if inner.any() else 0.0
    edge = player & ~binary_erosion(player)
    gy, gx = np.gradient(Lm)
    sharp = float(np.hypot(gx, gy)[edge].mean()) if edge.any() else 0.0
    sk = binary_erosion(skin, iterations=1)
    med = median_filter(Lm, 3)
    spk = float((np.abs(Lm - med)[sk] > .06).mean()) if sk.sum() > 30 else 0.0
    out = {"detail": det, "edge_sharpness": sharp, "speckle": spk, "skin_px": int(sk.sum()), "player_px": int(player.sum())}
    if ref is not None:
        out["aliasing_rms"] = float(np.sqrt(((luminance(img) - luminance(ref))[player] ** 2).mean())) if player.any() else 0.0
    return out
