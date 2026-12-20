#!/usr/bin/env python3
"""The clean-shaven synthetic squad's shape guards (#758; owner, 19 Dec: "the mouth and chin is terrible and the knee
comes out over the sock like it's deformed").

Unit checks (no files):
  - athletic_disp keeps the jaw and eyes the person's own (the HD skeleton's jaw carries the lower lip and chin)
  - ear_hairline raises a cut's side hairline over the ears, and leaves a head with low ears alone
  - clear_kit.tuck pulls skin standing through a sock back under it, and leaves the skin above the hem alone

With a game's squad GLB (python3 test_clean_squad.py GAME.glb), for every face marked clean_synthetic:
  - the lower lip sits within 10 mm of the upper lip's depth (the shear left it 18 mm back)
  - its generated hair's outline is whole (no holes) and stays off the ears
  - under 7% of the leg skin above the boots stands through the socks (the old faces: ~9%)
"""
from __future__ import annotations

import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
from sforge import synthpeople as SP  # noqa: E402
from sforge import hairshell as HS  # noqa: E402
from sforge import tailor as T  # noqa: E402
import clear_kit as CK  # noqa: E402
import shape_shorts as SS  # noqa: E402
import unfold_kit as UK  # noqa: E402

fails = []
ran = []


def rec(name, ok, detail=None):
    ran.append(name)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok or detail is None else "  -- %s" % (detail,)))
    if not ok:
        fails.append(name)


# 1. athletic_disp: jaw and eyes keep the person's shape, like the head
names = ["Hips", "Head", "Jaw", "LEye", "LThigh"]
Vt = np.array([[0, 1.7, .10], [0, 1.6, .10], [0, 1.6, .12], [.03, 1.68, .09], [.1, .5, 0], [0, 0, 0]], float)
J = np.zeros((6, 4), int); W = np.zeros((6, 4))
for i, b in enumerate([1, 2, 2, 3, 4, 0]):
    J[i, 0], W[i, 0] = b, 1
disp = np.zeros_like(Vt)
disp[1:3, 2] = .03                                 # the person's chin and lower lip 3 cm further forward
disp[3, 2] = .02
disp[4, 0] = .03                                   # and a thigh 3 cm wider
d = SP.athletic_disp(Vt, disp, J, W, names, heights=(0.0, 9.0))
rec("athletic body: the jaw's vertices keep the person's own shape (not the body's 1.2 cm cap)",
    np.allclose(d[1:3, 2], .03, atol=1e-6), d[1:3, 2])
rec("... and so do the eyes'", abs(d[3, 2] - .02) < 1e-6, d[3, 2])
rec("... while the body is still capped", abs(np.linalg.norm(d[4]) - SP.BODY_CAP) < 1e-6, d[4])

# 2. ear_hairline
az = np.array([0., 45., 95., -95., 180.])
h = np.array([.06, .0, -.012, -.012, -.04])
raised = HS.ear_hairline(az, h, .006)
rec("hairline over the ears: raised above a high ear's top, left alone at the front, back and temples",
    raised[2] >= .006 + HS.EAR_CLEAR - 1e-9 and raised[3] >= .006 + HS.EAR_CLEAR - 1e-9
    and raised[0] == h[0] and raised[4] == h[4] and raised[1] == h[1], raised)
rec("... and a head with low ears (MakeHuman's, 22 mm under the eyes) keeps the cut's own hairline",
    np.allclose(HS.ear_hairline(az, h, -.022), h))

# 3. clear_kit.tuck on a cylinder sock with a bulge of skin through its front
ang = np.linspace(-np.pi, np.pi, 48, endpoint=False)
ys = np.arange(.10, .52, .01)
sock_V = np.array([[.1 + .045 * np.cos(a), y, .045 * np.sin(a)] for y in ys for a in ang], float)
n = len(ang)
F = []
for r in range(len(ys) - 1):
    for k in range(n):
        a, b, c, e = r * n + k, r * n + (k + 1) % n, (r + 1) * n + k, (r + 1) * n + (k + 1) % n
        F += [[a, c, b], [b, c, e]]
F = np.array(F)
N = np.c_[np.cos(np.tile(ang, len(ys))), np.zeros(len(sock_V)), np.sin(np.tile(ang, len(ys)))]
sock = T.Part("sock", sock_V.astype(np.float32), N.astype(np.float32), np.zeros((len(sock_V), 2), np.float32),
              np.zeros((len(sock_V), 4), int), np.c_[np.ones(len(sock_V)), np.zeros((len(sock_V), 3))], F, "socks")
bang = np.linspace(-np.pi, np.pi, 36, endpoint=False)
bys = np.arange(.10, .62, .005)
BV = []
for y in bys:
    for a in bang:
        r = .040 + (.03 if (a > 1.2 and a < 1.9 and .40 < y < .50) else 0)    # a knee bulge 2.5 cm through the front
        BV.append([.1 + r * np.cos(a), y, r * np.sin(a)])
BV = np.array(BV)
body = T.Part("body", BV.astype(np.float32), np.zeros_like(BV, dtype=np.float32), np.zeros((len(BV), 2), np.float32),
              np.zeros((len(BV), 4), int), np.c_[np.ones(len(BV)), np.zeros((len(BV), 3))], np.zeros((0, 3), int), "skin")
before = CK.through(body, sock, .12)
V2, moved = CK.tuck(body, sock, .004, floor=.12)
after = CK.through(T.Part("b", V2.astype(np.float32), body.N, body.UV, body.J, body.W, body.F, "skin"), sock, .12)
above = BV[:, 1] > .52
rec("tuck: skin through the sock is pulled back under it", before[0] > .02 and after[0] < .005 and moved > 0,
    (before, after, moved))
rec("tuck: nothing above the knee blend moves", np.allclose(V2[BV[:, 1] > .52 + CK.KNEE_BLEND], BV[BV[:, 1] > .52 + CK.KNEE_BLEND]))

# 4. the shipped squad
# unfold_kit: a crumpled lump in a sheet is found and relaxed; the sheet's open edge is left alone
g = np.linspace(-.1, .1, 21)
X, Y = np.meshgrid(g, g)
Vs = np.stack([X.ravel(), Y.ravel(), np.zeros(X.size)], 1)
Vs[220, 2] = .02                                       # a 2 cm spike in the middle
Fs = np.array([[i * 21 + j, i * 21 + j + 1, (i + 1) * 21 + j] for i in range(20) for j in range(20)]
              + [[i * 21 + j + 1, (i + 1) * 21 + j + 1, (i + 1) * 21 + j] for i in range(20) for j in range(20)])
Ns = np.tile([0, 0, 1.0], (len(Vs), 1))
Js, Ws = np.zeros((len(Vs), 4), int), np.tile([1.0, 0, 0, 0], (len(Vs), 1))
sheet = T.Part("sheet", Vs.astype(np.float32), Ns, np.zeros((len(Vs), 2)), Js, Ws, Fs, 0)
skin = T.Part("skin", (Vs * [1, 1, 0] - [0, 0, .05]).astype(np.float32), Ns, np.zeros((len(Vs), 2)), Js, Ws, Fs, 0)
lump = UK.folds(sheet)[0]
rec("unfold_kit: the crumpled lump is found, and only there", lump[220] and lump.sum() < 10, int(lump.sum()))
V2, _, b4, af = UK.unfold(sheet, skin)
rec("unfold_kit: the lump is smoothed out (%.1f mm left), the edge untouched" % (V2[220, 2] * 1e3),
    V2[220, 2] < .006 and af == 0 and np.allclose(V2[:21], Vs[:21], atol=1e-6), (b4, af))

def slice_rings(part, y):
    """-> [array of xz-points] per connected ring where the part's (welded) surface crosses height y."""
    canon = T.weld(part.V)
    F = canon[np.asarray(part.F)]
    V = part.V.astype(np.float64)
    d = V[:, 1] - y
    parent = {}

    def find(a):
        while parent.setdefault(a, a) != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a
    pts = {}
    for f in F:
        es = [tuple(sorted((int(f[i]), int(f[j])))) for i, j in ((0, 1), (1, 2), (2, 0)) if d[f[i]] * d[f[j]] < 0]
        for e in es:
            if e not in pts:
                t = d[e[0]] / (d[e[0]] - d[e[1]])
                pts[e] = (V[e[0]] + t * (V[e[1]] - V[e[0]]))[[0, 2]]
        for e in es[1:]:
            parent[find(es[0])] = find(e)
    groups = {}
    for e, q in pts.items():
        groups.setdefault(find(e), []).append(q)
    return [np.array(g) for g in groups.values()]


glb = sys.argv[1] if len(sys.argv) > 1 else ""
if glb and os.path.exists(glb) and os.path.getsize(glb) > 10_000_000:
    from sforge import haircuts as HC, lookmaps as LM
    from sforge.glbpack import read_glb
    j, _ = read_glb(glb)
    clean = sorted({m["name"][5:] for m in j["materials"] if m.get("name", "").startswith("skin_v")
                    and m.get("extras", {}).get("clean_synthetic")}, key=lambda t: int(t[1:]))
    rec("shipped: the clean-shaven synthetic faces are marked (clean_synthetic)", len(clean) >= 10, clean)
    heads = LM.head_joints(glb)
    for v in clean:
        p = T.read_parts(glb, v + "_")
        b = p["body"]
        gap = (b.V[594, 2] - b.V[742, 2]) * 1e3
        rec("shipped %s: lower lip within 10 mm of the upper lip's depth (%.1f mm)" % (v, gap), abs(gap) < 10, gap)
        cut = HC.IDENTITY_CUTS.get(v)
        if cut:
            sh, _ = HS.shell_part(b, heads, p["eyes"].V, cut)
            ear = HS.ear_vertices(b, p["eyes"].V)
            foot = HS.hairline_faces(b, heads, p["eyes"].V, cut)
            on_ear = np.isin(b.F[foot], np.nonzero(ear)[0]).any(1).sum()
            rec("shipped %s: its hair's outline is whole (no holes)" % v,
                not sh.extras["holes_uv"] or HC.cut(cut).get("bald_above") is not None, len(sh.extras["holes_uv"]))
            rec("shipped %s: no hair on the ears (%d of its %d triangles touch an ear)" % (v, on_ear, len(foot)),
                on_ear == 0, on_ear)
        if "socks" in p and "boots" in p:
            share, _ = CK.through(b, p["socks"], float(p["boots"].V[:, 1].max()) - .02)
            rec("shipped %s: %.1f%% of the leg skin above the boots stands through the socks (< 7%%)" % (v, share * 100),
                share < .07, share)
    # modern match shorts on every identity (owner, 19 Dec: "the shorts now look like skirts", then "shorts longer")
    ids = sorted({n["name"][:-5] for n in j["nodes"] if n.get("name", "").endswith("_body") and "mesh" in n
                  and n["name"][:-5][1:].isdigit()}, key=lambda t: int(t[1:]))
    for v in ids:
        p = T.read_parts(glb, v + "_")
        if not all(k in p for k in ("shorts", "socks", "body")):
            continue
        sh, b = p["shorts"], p["body"]
        knee = float(p["socks"].V[:, 1].max()) + SS.KNEE_OVER_SOCK
        cx = float(np.median(b.V[:, 0]))
        hem_y = float(sh.V[np.abs(sh.V[:, 0] - cx) > .04, 1].min())    # the leg hems, not the gusset between them
        hem = (hem_y - knee) * 100
        rec("shipped %s: shorts' hem near the knee, %.0f cm above it (6-14, as eFootball / FC 25)" % (v, hem), 6 <= hem <= 14, hem)
        rings = slice_rings(sh, hem_y + .02)
        # one ring round both legs is a skirt; a leg tube may lean a little past the middle where the thighs touch
        across = [r for r in rings if r[:, 0].min() < cx - .06 and r[:, 0].max() > cx + .06]
        sides = {bool(r[:, 0].mean() > cx) for r in rings if len(r) > 6}
        rec("shipped %s: 2 cm over the hem the shorts are two leg tubes (%d rings, %d across both legs)"
            % (v, len(rings), len(across)), not across and sides == {True, False}, (len(rings), len(across)))
        lumps = int(UK.inside_out(p["jersey"]).sum()) if "jersey" in p else 0
        rec("shipped %s: no inside-out folds in the shirt (%d)" % (v, lumps), lumps == 0, lumps)
print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
