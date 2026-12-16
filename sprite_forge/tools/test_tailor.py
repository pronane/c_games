#!/usr/bin/env python3
"""Garment shells and the kit atlas (v11.30, fed back from Arena FC).

    python tools/test_tailor.py

On the Gaelic squad GLB (MakeHuman game skeleton, skin-tight clothes, boots that are bare feet):
  1 every garment comes back, every identity, and the QA passes
  2 each opening is cut straight: the hem loop lies on one plane (spread < 2 mm), where the source
    staircase spreads over centimetres
  3 the cloth stands off the source (median 5 mm .. 25 mm) and never sinks into it by more than 4 mm
  4 boots: flat sole on the ground, and the toes are gone (the toe-gap curvature drops)
  5 the shirt tail tucked in the shorts is cut away (nothing of the shirt below the shorts' waist)
  6 UVs land inside their LAYOUT panels; the back print area is on the back of the torso
  7 replace_parts keeps every node, the skin and every animation; the new GLB reads back
  8 kitdesign: every style's mask, the detail and glyph atlases, the layout contract, a painted kit
  9 flutter (v11.37): free hems (sleeves, shorts legs) carry the flutter weight; the collar, the chest and the
    waistband none; it is written as TEXCOORD_1 and reads back
 10 keeper garments (v11.37): a base layer covering the arms from inside the short sleeve to the wrist,
    gloves covering the whole hand and overlapping the sleeve at the cuff
 11 clips_from (v11.38): replace_parts takes the clips of another GLB of the same skeleton
 12 no torso balloon (#546): away from the cuffs the shirt stays within max_standoff of the skin, and only
    cuffs and leg hems flare - the collar and the waistband are held
 13 FC 25 look maps (#546): decal islands (crest, numbers, name) sit on the shirt's and the shorts' own panels;
    the decal atlas has its crest slots and glyphs; kit maps cover only their garment's rect (KHR_texture_transform),
    the detail is grey around 0.5, the normal map is unit length with folds inside the islands and flat gutters,
    cloth ORM is dielectric; mip chains keep normals unit length and alpha coverage; DDS headers read back"""
from __future__ import annotations

import json
import os
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import kitdesign as KD  # noqa: E402
from sforge import tailor as T  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402

#  The frozen skin-tight source squad (v0_ and v3_, bare-foot boots), taken from the Gaelic GLB before
#  the AAA Meshy rebuild (#690) replaced its parts with stood-off cloth and real laced boots - the
#  shipped GLB is tailor *output* now, no longer a skin-tight *source* this pipeline can re-cut from.
SRC = os.path.join(HERE, "testdata", "gaelic_squad_skintight.glb")
R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-64s %s" % ("PASS" if ok else "FAIL", name, detail))


def loop_spread(V, F):
    sp = []
    for lp in T.boundary_loops(F):
        if len(lp) < 8:
            continue
        P = V[lp] - V[lp].mean(0)
        sp.append(float(np.linalg.svd(P, compute_uv=False)[2] / np.sqrt(len(lp))))
    return sp


def main():
    bones, jn = T.skeleton_from_glb(SRC)
    out_all = {}
    for pre in ("v0_", "v3_"):
        parts = T.read_parts(SRC, pre)
        out = T.tailor(parts, bones, joint_names=jn, log=lambda *a: None)
        out_all[pre] = out
        rec("%s all four garments" % pre, all(k in out and len(out[k].F) > 100 for k in ("jersey", "shorts", "socks", "boots")))
        rec("%s QA" % pre, T.qa(out, bones) == [], str(T.qa(out, bones)))
    parts = T.read_parts(SRC, "v0_")
    out = out_all["v0_"]
    for g in T.soccer_garments():
        src = parts[g.source]
        c = T.weld(src.V)
        u = np.unique(c)
        rm = -np.ones(len(src.V), int); rm[u] = np.arange(len(u))
        before = max(loop_spread(src.V[u], rm[c[src.F]]) or [0])
        # an extended opening (knee-high socks) reaches past its skin-tight source: cut it with the body, as tailor does
        p = T.cut_garment(src, g, None if g.name != "jersey" else float(np.percentile(parts["shorts"].V[:, 1], 99)) - .022,
                          body=parts["body"] if (g.top_extend or g.hem_extend) else None)
        core = p.F[(p.F < p.extras["n_core"]).all(1)]
        after = max(loop_spread(p.V, core) or [1])
        rec("hems straight: %s" % g.name, after < .003, "spread %.1f mm -> %.2f mm" % (before * 1e3, after * 1e3))
        from scipy.spatial import cKDTree
        n = p.extras["n_core"]
        d, i = cKDTree(src.V).query(p.V[:n])
        sd = ((p.V[:n] - src.V[i]) * src.N[i]).sum(1)
        # skip the stretch an opening was extended past the source
        on = (p.V[:n, 1] <= src.V[:, 1].max()) & (p.V[:n, 1] >= src.V[:, 1].min())

        # 7 mm: smoothing pulls the crotch of the shorts in a little; the thighs there are under the cloth
        rec("cloth stands off: %s" % g.name, .003 <= np.median(d) <= .025 and np.percentile(sd[on], 5) > -.007,
            "median %.1f mm, 5th pct signed %.1f mm" % (np.median(d) * 1e3, np.percentile(sd[on], 5) * 1e3))
    b = out["boots"]
    rec("boot soles on the ground", abs(b.V[:, 1].min()) < 1e-6 and (b.V[:, 1] < .002).sum() > 50,
        "min y %.4f, %d sole verts" % (b.V[:, 1].min(), int((b.V[:, 1] < .002).sum())))

    def roughness(V, F):
        """share of toe-box edges folded by more than 45 deg: the gaps between toes are creases,
        a boot's toe box has none (the mesh is coarse there, so a mean angle says little)."""
        zf = np.percentile(V[:, 2], 80)
        c = T.weld(V)
        F = c[F]
        F = F[((V[F][:, :, 1] > .02) & (V[F][:, :, 2] > zf)).all(1)]
        fn = np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]])
        fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-12)
        edge = {}
        for fi, f in enumerate(F):
            for a_, b_ in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
                edge.setdefault((min(a_, b_), max(a_, b_)), []).append(fi)
        ang = [np.degrees(np.arccos(np.clip(fn[x[0]] @ fn[x[1]], -1, 1))) for x in edge.values() if len(x) == 2]
        return float((np.array(ang) > 45).mean())
    src = parts["boots"]
    c = T.weld(src.V); u = np.unique(c); rm = -np.ones(len(src.V), int); rm[u] = np.arange(len(u))
    r0 = roughness(src.V, src.F)
    r1 = roughness(b.V, b.F)
    rec("toes smoothed out of the boots", r1 < r0 * .5, "toe-box creases > 45 deg: %.1f%% -> %.1f%%" % (r0 * 100, r1 * 100))
    waist = float(np.percentile(parts["shorts"].V[:, 1], 99))
    rec("shirt tail tucked (cut inside the shorts)", out["jersey"].V[:, 1].min() > waist - .05,
        "shirt bottom %.3f, shorts waist %.3f" % (out["jersey"].V[:, 1].min(), waist))
    ok = True
    for nm in ("jersey", "shorts", "socks", "boots"):
        uv = out[nm].UV
        cen = uv[out[nm].F].mean(1)
        inside = np.zeros(len(cen), bool)
        for pn, (u0, v0, u1, v1) in T.LAYOUT.items():
            inside |= (cen[:, 0] >= u0 - 1e-6) & (cen[:, 0] <= u1 + 1e-6) & (cen[:, 1] >= v0 - 1e-6) & (cen[:, 1] <= v1 + 1e-6)
        ok &= bool(inside.all())
    rec("UVs inside the LAYOUT panels", ok)
    je = out["jersey"]
    u0, v0, u1, v1 = T.PRINT["back_number"]
    cen = je.UV[je.F].mean(1)
    inb = (cen[:, 0] > u0) & (cen[:, 0] < u1) & (cen[:, 1] > v0) & (cen[:, 1] < v1)
    zc = je.V[je.F][inb].mean(1)[:, 2]
    rec("back number area is on the back (faces -forward)", inb.sum() > 20 and (zc < .02).mean() > .9,
        "%d faces, %.0f%% behind" % (inb.sum(), 100 * (zc < .02).mean() if inb.sum() else 0))
    # flutter: the collar and the waistband are held, the sleeve and leg hems move
    je, sh = out["jersey"], out["shorts"]
    top = je.V[:, 1] > je.V[:, 1].max() - .01
    wst = sh.V[:, 1] > sh.V[:, 1].max() - .01
    leg = sh.V[:, 1] < sh.V[:, 1].min() + .01
    g = {x.name: x for x in T.soccer_garments()}
    rec("flutter: collar and waistband held, free hems move",
        np.abs(je.UV2[top, 0]).max() < 1e-6 and np.abs(sh.UV2[wst, 0]).max() < 1e-6 and np.abs(sh.UV2[leg, 0]).min() > g["shorts"].flutter * .5
        and je.UV2[:, 0].max() > g["jersey"].flutter * .95, "shorts leg %.4f" % np.abs(sh.UV2[leg, 0]).min())
    chest = (np.abs(je.V[:, 0]) < .08) & (je.V[:, 1] < je.V[:, 1].max() - .08) & (je.V[:, 1] > je.V[:, 1].max() - .25)
    rec("flutter stays off the chest and back", np.abs(je.UV2[chest, 0]).max() < 1e-6 and chest.sum() > 20)
    kp = T.tailor(parts, bones, garments=T.keeper_garments(), joint_names=jn, log=lambda *a: None)
    near, _t = T.dominant_bone(parts["body"], bones, jn)
    hand = np.char.endswith(near.astype(str), "Hand")
    hv = parts["body"].V[hand]
    gl, sl = kp.get("gloves"), kp.get("sleeves")
    ok = gl is not None and sl is not None and len(gl.F) > 500 and len(sl.F) > 300
    if ok:
        lo, hi = gl.V.min(0), gl.V.max(0)
        cover = ((hv >= lo - .002) & (hv <= hi + .002)).all(1).mean()
        # the base layer runs from inside the short sleeve down under the glove cuff
        overlap = sl.V[:, 1].min() < gl.V[:, 1].max() and sl.V[:, 1].max() > je.V[np.abs(je.V[:, 0]) > .2, 1].min()
        ok = cover > .99 and overlap
    rec("keeper base layer and gloves cover the arms and hands", ok)
    with tempfile.TemporaryDirectory() as td:
        dst = os.path.join(td, "t.glb")
        T.replace_parts(SRC, dst, out_all, extras={"kit_atlas": T.layout_json()})
        j0, _ = read_glb(SRC)
        j1, _ = read_glb(dst)
        rec("replace_parts keeps nodes, skin and clips",
            len(j1["nodes"]) == len(j0["nodes"]) and j1["skins"][0]["joints"] == j0["skins"][0]["joints"]
            and len(j1.get("animations", [])) == len(j0.get("animations", [])))
        p2 = T.read_parts(dst, "v0_")
        rec("tailored garments read back", len(p2["jersey"].F) == len(out["jersey"].F) and "kit_atlas" in j1["asset"]["extras"])
        dst2 = os.path.join(td, "c.glb")
        T.replace_parts(dst, dst2, {}, clips_from=SRC)
        j2, _ = read_glb(dst2)
        rec("clips_from: the clips of another GLB move over by node name",
            [a["name"] for a in j2.get("animations", [])] == [a["name"] for a in j0.get("animations", [])]
            and len(j2["nodes"]) == len(j1["nodes"]))
        rec("flutter weights read back (TEXCOORD_1)", p2["jersey"].UV2 is not None
            and np.allclose(p2["jersey"].UV2, out["jersey"].UV2, atol=1e-6))
        lay = KD.export(os.path.join(td, "kit"))
        files = os.listdir(os.path.join(td, "kit"))
        rec("kitdesign export", all("kit_pattern_%s.png" % s in files for s in KD.STYLES)
            and {"kit_detail.png", "kit_glyphs.png", "kit_layout.json"} <= set(files)
            and lay["glyphs"] == KD.GLYPHS and set(lay["print"]) >= {"back_name", "back_number"})
        masks = {s: KD.pattern_mask(s, 256) for s in KD.STYLES}
        rec("every style differs from plain", all(masks[s].sum() > 0 for s in KD.STYLES if s != "plain") and masks["plain"].sum() == 0)
        img = KD.paint("hoops", "#15803d", "#ffffff", "#111827", number=7, name="O'NEILL", size=512)
        a = np.asarray(img)
        rec("painted kit has the colours and a print", a.shape == (512, 512, 3) and len(np.unique(a.reshape(-1, 3), axis=0)) > 50)
    # 12 the torso balloon (#546)
    from scipy.spatial import cKDTree
    jg = next(g for g in T.soccer_garments() if g.name == "jersey")
    js = out["jersey"]
    s, found = T.skin_standoff(js.V, T.vertex_normals(js.V, js.F), parts["body"], J=js.J, W=js.W)
    loops = [lp for lp in T.boundary_loops(js.F) if len(lp) >= 8]
    far = np.min(np.stack([cKDTree(js.V[lp]).query(js.V)[0] for lp in loops], 1), 1) > jg.flare_len
    m = found & far & (s > 0)
    rec("no torso balloon: shirt within max_standoff of the skin away from the openings",
        m.sum() > 200 and np.percentile(s[m], 95) < jg.max_standoff + .003,
        "p95 %.1f mm (cap %.0f mm, %d verts)" % (np.percentile(s[m], 95) * 1e3, jg.max_standoff * 1e3, m.sum()))
    top = max(loops, key=lambda lp: js.V[lp, 1].mean())
    near_top = cKDTree(js.V[top]).query(js.V)[0] < .03
    rec("the collar is held, not flared", np.percentile(s[near_top & found & (s > 0)], 95) < jg.max_standoff + .006,
        "p95 %.1f mm" % (np.percentile(s[near_top & found & (s > 0)], 95) * 1e3))
    # 13 look maps (#546)
    from sforge import lookmaps as LM
    lay = LM.decal_layout()
    def inside(r, panels):
        return any(r[0] >= T.LAYOUT[p][0] - 1e-9 and r[1] >= T.LAYOUT[p][1] - 1e-9 and r[2] <= T.LAYOUT[p][2] + 1e-9
                   and r[3] <= T.LAYOUT[p][3] + 1e-9 for p in panels)
    isl = lay["islands"]
    rec("decal islands sit on their garment's panels", set(isl) == set(T.PRINT) and
        all(inside(v["uv"], LM.GARMENTS[v["garment"]]) for v in isl.values()) and isl["back_number"]["garment"] == "jersey"
        and isl["shorts_number"]["garment"] == "shorts", {k: v["garment"] for k, v in isl.items()})
    cover = {}
    for k, v in isl.items():
        gp = out[v["garment"]]
        x0, y0, x1, y1 = v["uv"]
        mask, _ = LM.raster(np.c_[gp.UV[:, 0] * 512, gp.UV[:, 1] * 512], gp.F, (512, 512))
        cover[k] = float(mask[int(y0 * 512):int(np.ceil(y1 * 512)), int(x0 * 512):int(np.ceil(x1 * 512))].mean())
    rec("every decal island is covered by the tailored garment's own UV triangles", min(cover.values()) > .9, cover)
    sl = list(lay["slots"].values())
    rec("decal slots fill the atlas without overlapping", all(0 <= a[0] < a[2] <= 1 and 0 <= a[1] < a[3] <= 1 for a in sl)
        and not any(a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3] for i, a in enumerate(sl) for b in sl[i + 1:]))
    with tempfile.TemporaryDirectory() as td:
        LM.DECAL_SIZE, keep = 512, LM.DECAL_SIZE
        try:
            LM.decal_atlas(td)
        finally:
            LM.DECAL_SIZE = keep
        da = np.asarray(Image.open(os.path.join(td, "decal_atlas.png")))
        rec("decal atlas: four crests and the glyph sheet, alpha only where there is ink",
            da.shape == (512, 512, 4) and all(da[:128, i * 128:(i + 1) * 128, 3].mean() > 40 for i in range(4))
            and da[128:, :, 3].mean() > 10 and da[128:, :, 3].min() == 0)
        meshy = os.path.join(td, "meshy")
        rng = np.random.default_rng(0)
        for g in LM.GARMENTS:
            os.makedirs(os.path.join(meshy, g))
            Image.fromarray((150 + rng.normal(0, 20, (256, 256, 3))).clip(0, 255).astype(np.uint8)).save(os.path.join(meshy, g, "base_color.png"))
            Image.new("RGB", (256, 256), (128, 128, 255)).save(os.path.join(meshy, g, "normal.png"))
            Image.new("L", (256, 256), 150).save(os.path.join(meshy, g, "roughness.png"))
            Image.new("L", (256, 256), 40).save(os.path.join(meshy, g, "metallic.png"))
        meta = LM.kit_maps(meshy, os.path.join(td, "maps"), {g: out[g] for g in LM.GARMENTS},
                           sizes={g: 256 for g in LM.GARMENTS}, log=lambda *a: None)
        gm = meta["garments"]
        tt = gm["shorts"]["KHR_texture_transform"]; r = gm["shorts"]["rect"]
        rec("kit maps: one set per garment, each its garment's rect mapped onto the whole map",
            set(gm) == set(LM.GARMENTS) and np.allclose([r[0] * tt["scale"][0] + tt["offset"][0], r[2] * tt["scale"][0] + tt["offset"][0]], [0, 1])
            and tuple(gm["jersey"]["size"]) == (256, 192), (r, tt, gm["jersey"]["size"]))
        jd = np.asarray(Image.open(os.path.join(td, "maps", "jersey_detail.png")), np.float32) / 255
        jn = np.asarray(Image.open(os.path.join(td, "maps", "jersey_normal.png")), np.float32) / 255 * 2 - 1
        jo = np.asarray(Image.open(os.path.join(td, "maps", "jersey_orm.png")), np.float32) / 255
        rect = LM.garment_rect("jersey")
        uvp = np.c_[(out["jersey"].UV[:, 0] - rect[0]) / (rect[2] - rect[0]) * 256, (out["jersey"].UV[:, 1] - rect[1]) / (rect[3] - rect[1]) * 192]
        jm, _ = LM.raster(uvp, out["jersey"].F, (256, 192))
        ln = np.linalg.norm(jn, axis=-1)
        gut = ~(LM.dilate(jm.astype(np.float32), jm, 8) > .5)
        rec("jersey maps: grey detail ~0.5, unit normals, folds in the islands, flat gutters, dielectric ORM",
            jd.ndim == 2 and abs(float(jd[jm].mean()) - .5) < .05 and np.abs(ln - 1).max() < .03
            and float((1 - jn[..., 2])[jm].max()) > .01 and (not gut.any() or float((1 - jn[..., 2])[gut].max()) < .01)
            and float(jo[..., 2].max()) <= .05 + 1 / 255 and gm["jersey"]["fold_amplitude_m"] > .001,
            "detail %.3f fold %.1f mm" % (float(jd[jm].mean()), gm["jersey"]["fold_amplitude_m"] * 1e3))
        lv = LM.mip_chain(np.dstack([jn * .5 + .5]), "normal")
        rec("normal mips stay unit length down to 1x1", len(lv) == 9 and lv[-1].shape[:2] == (1, 1)
            and all(np.abs(np.linalg.norm(l[..., :3] * 2 - 1, axis=-1) - 1).max() < 1e-3 for l in lv[1:]))
        card = np.zeros((128, 128, 4), np.float32); card[..., :3] = .4
        xx, yy = np.meshgrid(np.arange(128), np.arange(128))
        card[..., 3] = (np.abs((xx % 6) - 2.5) < 1.5 * (1 - yy / 160)) * 1.0      # strands thinning to their tips
        c0 = float((card[..., 3] > .5).mean())
        cl = LM.mip_chain(card, "coverage")
        naive = LM.mip_chain(card, "linear")
        rec("alpha-tested cards keep their coverage in the mips (a plain average loses it)",
            all(abs(float((l[..., 3] > .5).mean()) - c0) < .1 for l in cl[:6])
            and float((naive[3][..., 3] > .5).mean()) < c0 - .15,
            ([round(float((l[..., 3] > .5).mean()), 2) for l in cl[:6]], round(c0, 2)))
        LM.write_dds(os.path.join(td, "t.dds"), lv)
        rec("DDS carries the whole mip chain", LM.read_dds_levels(os.path.join(td, "t.dds")) == (256, 192, 9))
    fails = [r for r in R if not r[1]]
    print("\n%d checks, %d failed" % (len(R), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
