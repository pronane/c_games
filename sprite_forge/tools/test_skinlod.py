#!/usr/bin/env python3
"""Level-of-detail meshes for skinned characters (v11.38, fed back from Arena FC).

    python tools/test_skinlod.py

On a tailored identity of the Gaelic squad GLB:
  1 each level has fewer triangles than the last (body to about half, then about a fifth)
  2 every LOD vertex is an original vertex with its exact UV, skin weights and normal (half-edge collapses)
  3 openings and UV seams do not move: every hem and seam vertex of the original is still there
  4 no triangle turns over: each LOD face faces the way the original surface did around it
  5 hidden faces are cut (the shins inside the socks) and tiny parts drop out of the far level
  6 the LOD parts go into a GLB next to the originals (same material, same skin) and read back
  7 with `worn_levels` no skin or shirt tail comes through the coarse kit"""
from __future__ import annotations

import os
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))
from sforge import skinlod as SL  # noqa: E402
from sforge import tailor as T  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402

SRC = os.path.join(HERE, "tools", "fixtures", "makehuman_squad.glb")
R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-64s %s" % ("PASS" if ok else "FAIL", name, detail))


def main():
    bones, jn = T.skeleton_from_glb(SRC)
    parts = T.read_parts(SRC, "v0_")
    kit = T.tailor(parts, bones, joint_names=jn, log=lambda *a: None)
    parts.update(kit)
    lods = SL.lod_parts(parts)
    b0, (b1, b2) = parts["body"], lods["body"]
    rec("levels get coarser", len(b0.F) > len(b1.F) > len(b2.F) and len(b1.F) < .6 * len(b0.F) and len(b2.F) < .4 * len(b0.F),
        "body %d / %d / %d" % (len(b0.F), len(b1.F), len(b2.F)))
    tot0 = sum(len(p.F) for p in parts.values())
    tot2 = sum(len(q[1].F) for q in lods.values() if q[1] is not None)
    rec("far level under 45% of the triangles", tot2 < .45 * tot0, "%d -> %d" % (tot0, tot2))
    # 2 exact attributes: look each LOD vertex up in the original
    ok = True
    for name in ("body", "jersey"):
        p, q = parts[name], lods[name][0]
        key = {tuple(np.round(v, 7)) + tuple(np.round(u, 7)): i for i, (v, u) in enumerate(zip(p.V, p.UV))}
        for v, u, w, n in zip(q.V, q.UV, q.W, q.N):
            i = key.get(tuple(np.round(v, 7)) + tuple(np.round(u, 7)))
            if i is None and name == "body":
                ok = False
                break
            if i is not None and not (np.allclose(p.W[i], w) and np.allclose(p.N[i], n)):
                ok = False
                break
    rec("LOD vertices are original vertices with exact UV / weights / normals", ok)
    # 3 hems and seams locked (garments are inflated a hair, so check the body and the hair)
    ok = True
    for name in ("body", "hair"):
        if name not in parts:
            continue
        p, q = parts[name], lods[name][1]
        if q is None:
            continue
        outers = [parts[o] for o in SL.LOD_PLAN["under"].get(name, ()) if o in parts]
        p = SL.cull_covered(p, outers)                       # what the levels are cut from
        lk = SL._locked(p.V, p.F) & np.isin(np.arange(len(p.V)), p.F)
        P = {tuple(np.round(v, 7)) for v in q.V}
        miss = sum(tuple(np.round(v, 7)) not in P for v in p.V[lk])
        ok &= miss == 0
    rec("openings and UV seams kept exactly", ok)
    # 4 no flips: each LOD face normal agrees with the original vertex normals at its corners
    q = lods["body"][1]
    fn = np.cross(q.V[q.F[:, 1]] - q.V[q.F[:, 0]], q.V[q.F[:, 2]] - q.V[q.F[:, 0]])
    fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-12)
    vn = q.N[q.F].mean(1)
    vn /= np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-12)
    flipped = float(((fn * vn).sum(1) < 0).mean())
    rec("no triangles turned over", flipped < .005, "%.2f%%" % (flipped * 100))
    # 5 culling and drops
    sh = lods["socks"]
    culled = len(SL.cull_covered(parts["body"], [parts[o] for o in SL.LOD_PLAN["under"]["body"] if o in parts]).F)
    rec("hidden skin under the kit is cut", culled < len(parts["body"].F), "%d -> %d" % (len(parts["body"].F), culled))
    # with the keeper's (optional) base layer and gloves in the identity, the arms and hands still stay
    kp = dict(parts)
    kp.update(T.tailor(parts, bones, garments=T.keeper_garments(), joint_names=jn, log=lambda *a: None))
    near, _t = T.dominant_bone(parts["body"], bones, jn)
    arm = np.char.endswith(near.astype(str), "Hand") | np.char.endswith(near.astype(str), "Forearm")
    kb = SL.lod_parts({k: kp[k] for k in ("body", "jersey", "shorts", "socks", "boots", "sleeves", "gloves")})["body"][0]
    hv = parts["body"].V[arm]
    lo, hi = hv.min(0), hv.max(0)
    rec("optional layers (keeper sleeves, gloves) never cut the skin", ((kb.V >= lo) & (kb.V <= hi)).all(1).sum() > .3 * arm.sum())
    drop = [n for n in SL.LOD_PLAN["drop"][2] if n in parts]
    rec("tiny parts drop out of the far level", all(lods[n][1] is None for n in drop) and sh[1] is not None, ",".join(drop))
    # 6 into a GLB
    with tempfile.TemporaryDirectory() as td:
        out = os.path.join(td, "l.glb")
        add = {}
        for name, lv in lods.items():
            for k, q in enumerate(lv, start=1):
                if q is not None:
                    add["%s_lod%d" % (name, k)] = q
        T.replace_parts(SRC, out, {"v0_": add})
        j, _ = read_glb(out)
        names = {nd.get("name") for nd in j["nodes"]}
        back = T.read_parts(out, "v0_")
        mat = {m["name"] for m in j["materials"]}
        rec("LOD parts written next to the originals and read back",
            "v0_body_lod1" in names and "v0_body" in names and len(back["body_lod2"].F) == len(lods["body"][1].F)
            and parts["body"].material in mat and all(nd.get("skin") == 0 for nd in j["nodes"] if nd.get("name", "").endswith("_lod1")))
    # 7 nothing comes through the kit (arena-fc, 29 Dec 2026: calves through the socks, the shirt's tail through the shorts)
    from kit_holes import holes
    worn = SL.worn_levels(parts)
    P = lambda lv: {**parts, **{"%s_lod%d" % (n, k + 1): q for n, v in lv.items() for k, q in enumerate(v) if q is not None}}  # noqa: E731
    a, b = [[holes(P(x), "_lod%d" % k) for k in (1, 2)] for x in (lods, worn)]
    rec("far levels still wear their kit", max(b) < .5, "wrong kit pixels %.2f / %.2f %%, untucked %.2f / %.2f %%" % (*b, *a))
    # a round calf in a six-sided sock: under it all round, and the bare knee above stays where it was
    def tube(r, n, y0, y1, rows, name):
        t, y = np.meshgrid(np.arange(n) * 2 * np.pi / n, np.linspace(y0, y1, rows))
        V = np.c_[(r * np.sin(t)).ravel(), y.ravel(), (r * np.cos(t)).ravel()]
        i = (np.arange(rows - 1)[:, None] * n + np.arange(n)).ravel(); j = (np.arange(rows - 1)[:, None] * n + (np.arange(n) + 1) % n).ravel()
        N = V * (1, 0, 1); N /= np.linalg.norm(N, axis=1, keepdims=True)
        return T.Part(name, V, N, V[:, :2] * 0, np.zeros((len(V), 4), np.uint16), np.tile((1., 0, 0, 0), (len(V), 1)), np.r_[np.c_[i, j, i + n], np.c_[j, j + n, i + n]])
    leg, sock, flat = tube(.055, 40, 0, .5, 26, "body"), tube(.058, 40, .02, .4, 20, "socks"), tube(.058, 6, .02, .4, 4, "socks")
    got = SL.tuck(leg, [sock], [flat])
    r = lambda V: np.linalg.norm(V[:, [0, 2]], axis=1)  # noqa: E731
    ap = .058 * np.cos(np.pi / 6); lows, bare = (leg.V[:, 1] > .03) & (leg.V[:, 1] < .39), leg.V[:, 1] > .405
    side = np.cos((np.arctan2(got.V[:, 0], got.V[:, 2]) % (np.pi / 3)) - np.pi / 6)
    rec("a round calf stays inside a six-sided sock; the knee does not move", (r(got.V) * side)[lows].max() < ap - .003 and (r(leg.V) * side)[lows].max() > ap and np.array_equal(got.V[bare], leg.V[bare]),
        "%.1f mm inside, was %.1f mm outside" % (1000 * (ap - (r(got.V) * side)[lows].max()), 1000 * ((r(leg.V) * side)[lows].max() - ap)))
    arm = tube(.03, 12, .1, .3, 9, "body"); arm.V[:, 0] += .058 + .034                  # an arm hanging 4 mm beside it is not under it
    rec("what is beside a garment is left alone", np.array_equal(SL.tuck(arm, [sock], [flat]).V, arm.V) and len(SL.shed(arm, [sock]).F) == len(arm.F) and len(SL.shed(leg, [sock]).F) < len(leg.F))
    b = parts["boots"] if "boots" in parts else parts["body"]
    c = SL.compact(b); turn = (c.N[c.F] * b.N[b.F]).sum(-1) / np.maximum(np.linalg.norm(c.N[c.F], axis=-1) * np.linalg.norm(b.N[b.F], axis=-1), 1e-9)
    rec("a compacted part draws the same", np.abs(c.V[c.F] - b.V[b.F]).max() < 2e-6 and np.abs(c.UV[c.F] - b.UV[b.F]).max() < 2e-6 and turn.min() > .96 and len(c.V) <= len(np.unique(b.F)), "%d -> %d vertices" % (len(b.V), len(c.V)))
    # shorts that are open down one side (as the game's are inside the legs): a gap shows lining, never thigh, and the skin below the hem stays
    thigh, short = tube(.08, 24, 0, .5, 26, "body"), tube(.09, 24, .2, .5, 12, "shorts")
    mid = short.V[short.F].mean(1); short.F = short.F[~((mid[:, 2] < 0) & (np.abs(mid[:, 0]) < .02))]
    skin, lined = SL.line(thigh, short)
    tri = lambda p: {tuple(np.round(t, 5).ravel()) for t in p.V[p.F]}  # noqa: E731
    low = [t for t in tri(thigh) if max(t[1::3]) < .2]
    rec("hidden thigh becomes the lining of the shorts, triangle for triangle", len(skin.F) + len(lined.F) == len(thigh.F) + len(short.F) and tri(skin) | tri(lined) == tri(thigh) | tri(short)
        and set(low) <= tri(skin) and not ((lambda y: (y > .28) & (y < .42))(skin.V[skin.F].mean(1)[:, 1])).any() and lined.material == short.material, "%d triangles moved" % (len(thigh.F) - len(skin.F)))
    again = SL.line(skin, lined)
    rec("lining twice changes nothing", again[0] is skin and again[1] is lined)
    far = tube(.03, 12, .25, .45, 9, "body"); far.V[:, 0] += .09 + .034
    rec("a hand beside the shorts is not lining", SL.line(far, short)[0] is far)
    b2, s2 = SL.line(parts["body"], parts["shorts"]); Q = {**parts, "body": b2, "shorts": s2}
    from kit_holes import worn as drawn
    off = np.mean([(drawn(parts, "", y) != drawn(Q, "", y)).mean() for y in (0, 90, 180, 270)])
    rec("a lined player looks the same standing", off < 1e-3 and len(b2.F) < len(parts["body"].F), "%.4f %% of the picture differs, %d triangles moved" % (100 * off, len(parts["body"].F) - len(b2.F)))
    fails = [x for x in R if not x[1]]
    print("\n%d checks, %d failed" % (len(R), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
