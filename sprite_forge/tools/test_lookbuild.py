#!/usr/bin/env python3
"""The FC 25 look map step (#546): hair cards, maps wired into the squad GLB, LOD2 without normals, the web split,
budgets and the look QA shots.

    python tools/test_lookbuild.py

On Arena FC's squad GLB (two identities, small maps, so it runs in CI time):
  1 the strand atlas: four styles, strands darker at the root than the tip, thinning towards the tips
  2 hair cards for short, ponytail, buzz and afro: within 3k triangles, rooted on the shell (or the scalp for a
    buzz cut), outside the head, weighted to the head and neck only
  3 LODs thin cards by whole cards and never decimate them
  4 apply_look: kit materials get normal + ORM with KHR_texture_transform and the grey detail in extras, the skin
    its own normal and 2K-style albedo as JPEG, cards their alpha-tested material; every _lod2 node runs a material
    without a normal map; the old shells' LOD nodes are gone where the cards end; every clip survives intact
  5 web_split: LOD1 is the first level, images capped, byte weights summing to one, smaller than the desktop file
  6 budgets report the sizes and LOD0 triangles and flag a breach
  7 soccer_qa look shots: close / mid / broadcast per identity with detail, edge and speckle numbers
  9 the clips file (#557): the skeleton without meshes, thinned keys within tolerance of every original key,
    16-bit rotations; joining and splitting again leaves it byte for byte; a new clip appended to it is thinned
    and the old ones pass through untouched
  8 the Meshy boot prop: toe forward and collar at the heel, fitted to each tailored sole and mirrored for the left
    foot, weighted to that foot's shin and foot only, laid in its own boots panel; LODs reduce and keep the panel;
    the kit shader's boot mask marks the sole plate and studs"""
from __future__ import annotations

import json
import re
import os
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge import haircards as H  # noqa: E402
from sforge import lookbuild as LB  # noqa: E402
from sforge import lookmaps as LM  # noqa: E402
from sforge import lookprops as LP  # noqa: E402
from sforge import skinlod as SL  # noqa: E402
from sforge import tailor as T  # noqa: E402
from sforge.glbpack import _acc_bytes, read_glb  # noqa: E402

GLB = os.path.join(HERE, "..", "arena-fc", "Data", "models", "soccer_player.glb")
SHELLS = os.path.join(HERE, "..", "Gaelic_Football_3d", "assets", "models", "gaelic_player.glb")   # still has hair shells
MESHY = os.path.join(HERE, "library_owned", "src", "meshy", "textures")
BOOT = os.path.join(HERE, "library_owned", "src", "meshy", "props", "boot")
SRC_SKIN = os.path.join(HERE, "..", "arena-fc", "Data", "source", "young_lightskinned_male_diffuse.png")
R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok)))
    print("%s  %-62s %s" % ("PASS" if ok else "FAIL", name, detail if not ok or detail else ""))


def small_look(glb, look_dir, prefixes):
    """build_maps at test sizes."""
    parts = T.read_parts(glb, prefixes[0])
    root = LB.meshy_roots(MESHY, BOOT, look_dir)
    if root != MESHY:
        parts["boots"] = LP.fit_boots(os.path.join(BOOT, "model.glb"), parts["boots"])
    kit = LM.kit_maps(root, os.path.join(look_dir, "kit"), {g: parts[g] for g in LB.KIT},
                      sizes={g: 256 for g in LB.KIT}, log=lambda *a: None)
    keep = LM.DECAL_SIZE
    LM.DECAL_SIZE = 256
    try:
        lay = LM.decal_atlas(os.path.join(look_dir, "kit"))
    finally:
        LM.DECAL_SIZE = keep
    skin = LM.identity_skins(glb, SRC_SKIN, os.path.join(look_dir, "skin"), [p.rstrip("_") for p in prefixes], size=256,
                             log=lambda *a: None)
    Image.fromarray((H.strand_atlas(256) * 255).astype(np.uint8), "RGBA").save(os.path.join(look_dir, "hair_cards.png"))
    json.dump({"issue": 546, "kit": kit, "decal_layout": lay, "skin": skin, "hair_cards": "hair_cards.png",
               "boot_prop": BOOT if root != MESHY else None},
              open(os.path.join(look_dir, "look.json"), "w"))


def main():
    if not os.path.isfile(GLB) or not os.path.isdir(os.path.join(MESHY, "jersey")):
        print("SKIP: needs arena-fc/Data/models/soccer_player.glb and the Meshy kit maps")
        return 0
    # 1 atlas
    A = H.strand_atlas(512)
    ok, info = True, []
    for style, row in H.ROWS.items():
        cell = A[row * 128:(row + 1) * 128]
        top, bot = cell[:40], cell[88:]
        a_top, a_bot = (top[..., 3] > .5).mean(), (bot[..., 3] > .5).mean()
        info.append("%s cover %.2f/%.2f" % (style, a_top, a_bot))
        if style != "buzz":
            g_top = top[..., 0][top[..., 3] > .5].mean()
            g_bot = bot[..., 0][bot[..., 3] > .5].mean()
            ok &= g_top < g_bot - .1 and a_top > a_bot
        ok &= (cell[..., 3] > .5).mean() > .03
    rec("strand atlas: root darker than tip, strands thin to their tips", ok, "; ".join(info))
    # 2 cards per style
    imgs = LM.glb_images(SHELLS)
    heads = LM.head_joints(SHELLS)
    jn = [read_glb(SHELLS)[0]["nodes"][k].get("name", "").lower() for k in read_glb(SHELLS)[0]["skins"][0]["joints"]]
    neck_ids = {i for i, n in enumerate(jn) if any(t in n for t in ("neck", "head", "spine", "chest", "clavicle"))}
    want = {"v0_": "short", "v3_": "ponytail", "v4_": "buzz", "v6_": "afro"}
    cards = {}
    for pre, style in want.items():
        parts = {k: v for k, v in T.read_parts(SHELLS, pre).items() if "_lod" not in k}
        new, st, col = H.identity_hair(parts, imgs, heads, seed=1)
        c = new["hair"]
        cards[pre] = (new, parts)
        body = parts["body"]
        dom = body.J[np.arange(len(body.J)), body.W.argmax(1)]
        hv = body.V[np.isin(dom, heads)]
        centre = np.array([0, hv[:, 1].mean(), np.percentile(hv[:, 2], 40)])
        skin = H.Surface(body.V, body.F[body.V[body.F].mean(1)[:, 1] > centre[1] - .30], centre, n_samples=60000)
        q, nq, _ = skin.project(c.V)
        outward = ((c.V - q) * nq).sum(1)                 # against the skin surface itself
        js = set(np.unique(c.J[c.W > .05]).tolist())
        rec("hair cards %s: %s, %d cards, %d tris" % (pre, st, c.extras["cards"], len(c.F)),
            st == style and 0 < len(c.F) <= H.MAX_TRIS and c.extras["cards"] > 150
            and np.percentile(outward, 2) > -.002 and js <= set(np.unique(parts["body"].J[np.isin(parts["body"].J[np.arange(len(body.J)), body.W.argmax(1)], heads)]).tolist()) | neck_ids,
            "outward p2 %.1f mm joints %s" % (np.percentile(outward, 2) * 1e3, sorted(js)))
    # 3 LODs keep whole cards
    new, parts = cards["v0_"]
    lods = SL.lod_parts(new)
    segs = H.PLAN["short"]["segs"]
    l1 = lods["hair"][0]
    rec("LOD1 keeps whole cards (about half); LOD2 shows the base alone",
        l1 is not None and len(l1.V) % (2 * (segs + 1)) == 0 and .35 < len(l1.F) / len(new["hair"].F) < .65
        and lods["hair"][1] is None and lods["hairinner"][1] is not None)
    lb = SL.lod_parts(cards["v4_"][0])
    rec("a buzz cut (no base) keeps a quarter of its flecks at LOD2", lb["hair"][1] is not None and
        .1 < len(lb["hair"][1].F) / len(cards["v4_"][0]["hair"].F) < .4)
    # 4 apply_look on a copy, two identities
    # (the faces that still wear cards: since 19 Dec v0-v8 and v14 wear generated shells)
    pre = ["v12_", "v9_"]
    with tempfile.TemporaryDirectory() as td:
        g = os.path.join(td, "p.glb")
        shutil.copy(GLB, g)
        small_look(g, os.path.join(td, "look"), pre)
        j0, b0 = read_glb(g)
        LB.apply_look(g, g, os.path.join(td, "look"), pre, log=lambda *a: None)
        j, b = read_glb(g)
        mats = {}
        for m in j["materials"]:                     # LOD2 copies share the name: the first is the full material
            mats.setdefault(m["name"], m)
        jm = mats["jersey"]
        tt = jm["normalTexture"].get("extensions", {}).get("KHR_texture_transform")
        rec("kit: normal + ORM with KHR_texture_transform, grey detail in extras",
            tt is not None and np.allclose(tt["scale"], [1.0, 1 / .75]) and "KHR_texture_transform" in j["extensionsUsed"]
            and jm["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"] == jm["occlusionTexture"]["index"]
            and "kit_detail" in jm.get("extras", {}) and "baseColorTexture" not in jm["pbrMetallicRoughness"], tt)
        names = [im.get("name") for im in j["images"]]
        sv = j["images"][names.index("skin_v12")]
        rec("skin: its own normal and ORM, the albedo swapped (JPEG)", "normalTexture" in mats["skin_v12"]
            and "normalTexture" in mats["skin_v9"] and sv["mimeType"] == "image/jpeg")
        hc = mats.get("hair_cards_v12", {})
        rec("cards: alpha-tested, double-sided, alpha-to-coverage", hc.get("alphaMode") == "MASK" and hc.get("doubleSided")
            and hc.get("extras", {}).get("alpha_to_coverage") is True)
        node_mat = {nd["name"]: j["materials"][j["meshes"][nd["mesh"]]["primitives"][0]["material"]]
                    for nd in j["nodes"] if "mesh" in nd}
        l2 = {k: v for k, v in node_mat.items() if k.endswith("_lod2") and k.startswith(tuple(pre))}
        rec("every _lod2 node runs without a normal map", l2 and all("normalTexture" not in m for m in l2.values())
            and node_mat["v12_jersey_lod2"]["name"] == "jersey" and node_mat["v12_jersey_lod2"]["extras"]["normal_map"] is False
            and "normalTexture" in node_mat["v12_jersey"], len(l2))
        rec("old shell LODs gone where the cards end (the base carries LOD2)",
            "v12_hair_lod2" not in node_mat and "v12_hair_lod1" in node_mat and "v12_hairinner_lod2" in node_mat
            and node_mat["v12_hair"]["name"] == "hair_cards_v12" and node_mat["v9_hair"]["name"] == "hair_cards_v9")
        if not j0.get("animations"):                   # the clips are their own file (#557): the model stays clip-free
            rec("the model stays clip-free (its clips are soccer_clips.glb)", not j.get("animations"))
        same = not j0.get("animations") or len(j["animations"]) == len(j0["animations"]) and all(
            _acc_bytes(j0, b0, j0["animations"][a]["samplers"][s]["output"]) == _acc_bytes(j, b, j["animations"][a]["samplers"][s]["output"])
            and _acc_bytes(j0, b0, j0["animations"][a]["samplers"][s]["input"]) == _acc_bytes(j, b, j["animations"][a]["samplers"][s]["input"])
            for a in (0, len(j0["animations"]) // 2, len(j0["animations"]) - 1) for s in (0, -1))
        rec("every clip survives byte for byte, buffers pruned", same and len(j["accessors"]) <= len(j0["accessors"]),
            "%d -> %d accessors" % (len(j0["accessors"]), len(j["accessors"])))
        pb = T.read_parts(g, "v12_")
        mb = pb["boots"].V[:, 0] > 0
        u0, v0, u1, v1 = T.LAYOUT["boots_R"]
        rec("the Meshy boots and their LODs on each identity asked for (re-applying keeps them)",
            len(pb["boots_lod2"].F) < len(pb["boots"].F) * .3 and pb["boots"].UV[mb, 0].min() >= u0 - 1e-6
            and pb["boots"].UV[mb, 1].min() >= v0 - 1e-6 and pb["boots"].V[:, 1].max() < .1, (len(pb["boots"].F), len(pb["boots_lod2"].F)))
        styles = json.load(open(os.path.join(HERE, "..", "arena-fc", "Data", "soccer_player_manifest.json"))).get("fc25_look", {}).get("hair_styles", {})
        ok = bool(styles)
        from sforge import haircuts as _HC
        for v, st in styles.items():
            hp = T.read_parts(g, v + "_")
            if hp["hair"].material == "hair_shell_" + v:      # owner, 14 Dec: short cuts are hair shells (sforge.hairshell)
                from sforge import haircuts as _HC              # ... generated from a catalogue cut (sforge.haircuts)
                ok &= _HC.IDENTITY_CUTS.get(v) in _HC.CUTS and len(hp["hair"].F) < 1600 and "hairinner" not in hp
            else:
                ok &= hp["hair"].material == "hair_cards_" + v and len(hp["hair"].F) <= H.MAX_TRIS and (("hairinner" in hp) == (st != "buzz"))
        rec("shipped squad: every identity wears cards within 3k triangles (a base under all but the buzz cuts) or a short-cut shell",
            ok and set(styles.values()) >= {"short", "afro"} and all(styles.get(v) == c for v, c in _HC.IDENTITY_CUTS.items() if v in styles), styles)
        p2 = T.read_parts(g, "v1_")
        p0 = T.read_parts(GLB, "v1_")
        rec("identities the step was not asked about are untouched", np.allclose(p2["jersey"].V, p0["jersey"].V)
            and p2["hair"].material == p0["hair"].material)
        # 5 web split
        w = os.path.join(td, "web.glb")
        LB.web_split(g, w, web_identities=9)          # as Arena ships it: synthetic people (v9_ ...) are desktop only
        jw, _ = read_glb(w)
        wn = {nd["name"] for nd in jw["nodes"] if "mesh" in nd}
        sizes = [Image.open(__import__("io").BytesIO(v)).size for v in LM.glb_images(w).values()]
        wp = T.read_parts(w, "v0_")
        rec("web split: LOD1 first, images <= 512, byte weights summing to one, smaller, desktop-only identities left out",
            not any(re.match(r"v(9|\d\d)_", n) for n in wn) and "v0_body" not in wn and "v0_body_lod1" in wn and "v0_eyes" in wn and max(max(s) for s in sizes) <= 512
            and np.allclose(wp["body_lod1"].W.sum(1), 1, atol=1e-6) and os.path.getsize(w) < os.path.getsize(g) * .7,
            "%.1f MB / %.1f MB" % (os.path.getsize(w) / 1e6, os.path.getsize(g) / 1e6))
        # 6 budgets
        rep, fails = LB.budgets(g, w, pre)
        keep = dict(LB.BUDGET)
        LB.BUDGET["lod0_tris"] = 1000
        try:
            _, fails2 = LB.budgets(g, w, pre)
        finally:
            LB.BUDGET.update(keep)
        rec("budgets: sizes and LOD0 triangles, a breach is flagged", not fails and rep["lod0_tris"]["v12"] <= 45000
            and rep["hair_card_tris"]["v12"] <= H.MAX_TRIS and any("LOD0" in f for f in fails2), (rep["desktop_mb"], fails))
        # 7 look shots
        from sforge import soccer_qa as QA
        keep = dict(QA.LOOK_SHOTS)
        QA.LOOK_SHOTS.update({"close": (160, 160), "mid": (120, 160), "broadcast": (160, 90), "arena_broadcast": (160, 90)})
        try:
            res = QA.look_shots(g, ["v0_"], os.path.join(td, "qa"), log=lambda *a: None)
        finally:
            QA.LOOK_SHOTS.clear(); QA.LOOK_SHOTS.update(keep)
        m = res["v0"]
        from sforge import lookrender as LR
        frac = LR.arena_screen_fraction(1.82)
        rec("arena_broadcast: Arena FC's 23 degree eFootball-angle lens puts a 1.82 m player at ~10% of a 1080p frame at the focus",
            .09 < frac < .105 and 0 < m["arena_broadcast"]["player_px"] < m["close"]["player_px"], round(float(frac), 4))
        rec("look shots: close / mid / broadcast / arena_broadcast with detail, edge and speckle; aliasing against a supersampled shot",
            set(m) == {"close", "mid", "broadcast", "arena_broadcast"} and m["close"]["skin_px"] > 500 and m["close"]["player_px"] > m["broadcast"]["player_px"]
            and all(0 <= v["speckle"] <= 1 and v["detail"] > 0 for v in m.values()) and "aliasing_rms" in m["broadcast"]
            and os.path.isfile(os.path.join(td, "qa", "look_v0.png")) and os.path.isfile(os.path.join(td, "qa", "look_qa.json")))
    # 8 the Meshy boot prop
    if os.path.isfile(os.path.join(BOOT, "model.glb")):
        bones, jnames = T.skeleton_from_glb(SHELLS)
        tb = T.tailor(T.read_parts(SHELLS, "v0_"), bones, joint_names=jnames, log=lambda *a: None)["boots"]
        b = LP.fit_boots(os.path.join(BOOT, "model.glb"), tb)
        ok, info = True, []
        for side in ("L", "R"):
            t = LP.foot_target(tb, side)
            m = b.V[:, 0] < 0 if side == "L" else b.V[:, 0] > 0
            P = b.V[m]
            collar_z = P[np.argmax(P[:, 1]), 2]
            js = set(np.unique(b.J[m][b.W[m] > .05]).tolist())
            mt = tb.V[:, 0] < 0 if side == "L" else tb.V[:, 0] > 0
            own = set(np.unique(tb.J[mt][tb.W[mt] > 1e-6]).tolist())
            u0, v0, u1, v1 = T.LAYOUT["boots_" + side]
            uv = b.UV[m]
            ok &= (abs(np.ptp(P[:, 2]) - (t["zmax"] - t["zmin"])) < .005 and collar_z < (P[:, 2].min() + P[:, 2].max()) / 2
                   and -.012 < P[:, 1].min() < 0 and P[:, 1].max() < t["top"] and js <= own
                   and uv[:, 0].min() >= u0 - 1e-6 and uv[:, 0].max() <= u1 + 1e-6 and uv[:, 1].min() >= v0 - 1e-6 and uv[:, 1].max() <= v1 + 1e-6)
            info.append("%s len %.3f/%.3f joints %s" % (side, np.ptp(P[:, 2]), t["zmax"] - t["zmin"], sorted(js)))
        rec("Meshy boot: toe forward, fitted per sole, mirrored, foot-weighted, in its own panel", ok, "; ".join(info))
        l1, l2 = LP.prop_lods(b)
        rec("boot LODs reduce and stay in the boots panels", len(l1.F) < .6 * len(b.F) and len(l2.F) < .3 * len(b.F)
            and l2.UV[:, 1].min() >= .75 - 1e-6 and l2.UV[:, 0].min() >= .5 - 1e-6, (len(b.F), len(l1.F), len(l2.F)))
        bd = LP.boot_detail(b, 256)
        rec("boot mask: sole plate and studs marked, the upper clear, nothing outside the boots panels",
            .02 < bd[192:, 128:].mean() < .5 and bd[:192].max() == 0 and bd[:, :128].max() == 0, round(float(bd[192:, 128:].mean()), 3))
    # 9 the clips file
    from sforge import clipsplit as CS
    CLIPS = os.path.join(os.path.dirname(GLB), "soccer_clips.glb")
    if os.path.isfile(CLIPS):
        jc, bc = read_glb(CLIPS)
        jm, _ = read_glb(GLB)
        mn, cn = [n.get("name") for n in jm["nodes"]], [n.get("name") for n in jc["nodes"]]
        rots = [jc["accessors"][s["output"]] for a in jc["animations"] for c, s in ((c, a["samplers"][c["sampler"]]) for c in a["channels"])
                if c["target"]["path"] == "rotation"]
        rec("clips file: the model's skeleton, no meshes, 16-bit rotations",
            # (an HD model - sforge.hdskel - adds bones after the core ones; clips animate the core skeleton)
            [cn[i] for i in jc["skins"][0]["joints"]] == [mn[i] for i in jm["skins"][0]["joints"]][:len(jc["skins"][0]["joints"])]
            and len(jc["skins"][0]["joints"]) >= 18 and not jc.get("meshes")
            and all(r["componentType"] == CS.SHORT and r.get("normalized") for r in rots) and len(jc["animations"]) >= 354,
            len(jc["animations"]))
        rng = np.random.default_rng(5)
        t = np.linspace(0, 2, 61)
        ax = np.c_[np.sin(t * 3), np.cos(t * 2), np.ones_like(t)]
        ax /= np.linalg.norm(ax, axis=1, keepdims=True)
        ang = np.sin(t * 4) * .8 + rng.normal(0, .0003, len(t))
        q = np.c_[ax * np.sin(ang / 2)[:, None], np.cos(ang / 2)]
        m = CS.thin(t, q, True)
        err = CS._nlerp_error_deg(t, q, m)
        pos = np.c_[np.sin(t), t * .3, np.zeros_like(t)]
        mp = CS.thin(t, pos, False)
        rec("thinning keeps every original key within tolerance and drops what linear playback does not need",
            err.max() <= CS.ROT_TOL_DEG + 1e-9 and m.sum() < len(t) and CS._lerp_error(t, pos, mp).max() <= CS.POS_TOL_M + 1e-12
            and mp.sum() < len(t), "rot keys %d/%d, max %.3f deg" % (m.sum(), len(t), err.max()))
        with tempfile.TemporaryDirectory() as td:
            mcopy, ccopy = os.path.join(td, "m.glb"), os.path.join(td, "c.glb")
            shutil.copy(GLB, mcopy); shutil.copy(CLIPS, ccopy)
            with CS.editing(mcopy, ccopy) as full:
                jf, _ = read_glb(full)
                rec("join: one GLB with the model's meshes and every clip", len(jf["animations"]) == len(jc["animations"])
                    and len(jf.get("meshes", [])) == len(jm.get("meshes", [])))
            j2, b2 = read_glb(ccopy)
            a0, a1 = jc["animations"][0], j2["animations"][0]
            same = len(j2["animations"]) == len(jc["animations"]) and all(
                _acc_bytes(jc, bc, a0["samplers"][k][key]) == _acc_bytes(j2, b2, a1["samplers"][k][key])
                for k in range(len(a0["samplers"])) for key in ("input", "output"))
            rec("editing and splitting again leaves the clips as they were, and the model clip-free",
                same and not read_glb(mcopy)[0].get("animations"))
            from sforge import officials as O
            from sforge import rigrec as RR
            sys.path.insert(0, os.path.join(HERE, "..", "arena-fc", "Tools"))
            import build_soccer_player as BSP
            tgt = BSP.arena_rig(json.load(open(os.path.join(HERE, "..", "arena-fc", "Data", "rig_default.json"))))
            rest = tgt.rest_clip() if hasattr(tgt, "rest_clip") else None
            clip = None
            if rest is not None:
                F = 31
                Rq = np.repeat(rest.R[:1], F, 0).copy()
                Tr = np.repeat(rest.T[:1], F, 0).copy()
                sw = np.sin(np.linspace(0, np.pi * 2, F)) * .4          # a slow arm swing
                b = tgt.bones.index("LUpperArm") if "LUpperArm" in tgt.bones else 1
                Rq[:, b] = np.c_[np.sin(sw / 2), np.zeros(F), np.zeros(F), np.cos(sw / 2)]
                clip = RR.Clip("test_new_clip", Rq, Tr, fps=30)
            if clip is not None:
                try:
                    O.append_clips(ccopy, ccopy, tgt, {clip.name: clip})
                    CS.clips_glb(ccopy, ccopy)
                    j3, b3 = read_glb(ccopy)
                    new = next(a for a in j3["animations"] if a["name"] == "test_new_clip")
                    nr = [j3["accessors"][new["samplers"][c["sampler"]]["output"]] for c in new["channels"] if c["target"]["path"] == "rotation"]
                    a3 = j3["animations"][0]
                    kept = all(_acc_bytes(jc, bc, a0["samplers"][k]["output"]) == _acc_bytes(j3, b3, a3["samplers"][k]["output"])
                               for k in range(len(a0["samplers"])))
                    rec("a clip appended to the clips file is thinned to 16 bits; the others pass through untouched",
                        nr and all(r["componentType"] == CS.SHORT for r in nr) and kept)
                except Exception as e:                  # the record format is the tools' business: report, don't crash
                    rec("a clip appended to the clips file is thinned to 16 bits; the others pass through untouched", False, repr(e))
    fails = [r for r in R if not r[1]]
    print("\n%d checks, %d failed" % (len(R), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
