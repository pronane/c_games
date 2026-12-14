#!/usr/bin/env python3
"""Tests for sforge.facialhair (#758; owner, 14 Dec: v14's moustache looked "like someone put a marker on the face and
started scribbling"; the beards were blocky painted shells).  Zones and textures are checked on synthetic landmarks
and a flat patch; given a game's squad GLB (and its web tier), the shipped facial hair is checked too.

    python3 tools/test_facialhair.py [squad_player.glb [squad_player_web.glb]]
"""
from __future__ import annotations

import io
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import facialhair as FH  # noqa: E402
from sforge.tailor import Part  # noqa: E402

ran, fails = [], []


def rec(name, ok, detail=""):
    ran.append(name)
    if not ok:
        fails.append(name)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  -- %s" % (detail,)))


# 1. the catalogue: complete recipes, grooming conventions, the squad's beards in it
need = {"moustache", "chin", "cheeks", "stubble", "line", "moustache_style"}
rec("every facial-hair recipe is complete", all(need <= set(v) for v in FH.BEARDS.values()),
    {k: sorted(need - set(v)) for k, v in FH.BEARDS.items() if not need <= set(v)})
rec("stubble is 0.5-5 mm, a short beard 6-20 mm (grooming convention)",
    all((.0005 <= v[z] <= .005) if v["stubble"] and z != "moustache" else (v[z] == 0 or .0005 <= v[z] <= .02)
        for v in FH.BEARDS.values() for z in ("moustache", "chin", "cheeks")))
rec("the squad's facial hair is in the catalogue", all(v in FH.BEARDS for v in FH.IDENTITY_BEARDS.values()), FH.IDENTITY_BEARDS)

# 2. zones on synthetic landmarks (face frame: y up from the eyes, metres)
L = {"subnasale": np.array([0, -.039, .04]), "lip_top": np.array([0, -.054, .048]), "mouth": np.array([0, -.062, .044]),
     "lower_lip": np.array([0, -.07, .05]), "chin": np.array([0, -.093, .05]), "under_chin": np.array([0, -.113, .04]),
     "half_mouth": .024}
P = np.array([[0, -.046, .045],    # upper-lip skin, middle
              [0, -.06, .048],     # the lips
              [0, -.085, .05],     # the chin
              [.05, -.07, .03],    # the cheek / jaw
              [.04, -.01, .04],    # under the eye (above any cheek line)
              [0, -.15, .02]])     # the throat, below any neckline
for name, want in (("chevron_stubble", {"moustache": [0], "cheeks": [3]}),
                   ("circle_beard", {"moustache": [0], "chin": [2]}),
                   ("short_boxed_beard", {"cheeks": [3]})):
    z, lips = FH._zones(FH.beard(name), L, P)
    ok = all(z[k][i] > 0 for k, idx in want.items() for i in idx)
    rec("%s: its zones cover the upper lip / chin / jaw where it should" % name, ok, {k: z[k].round(4) for k in z})
    rec("%s: never the lips, under the eyes or the throat" % name,
        lips[1] > 0 and all(z[k][4] < 0 and z[k][5] < 0 for k in z), {k: z[k].round(4) for k in z})
    d, ln = FH.density_length(FH.beard(name), L, P)
    rec("%s: no hair on the lips (density %.2f)" % (name, d[1]), d[1] < .05, d)
z, _ = FH._zones(FH.beard("circle_beard"), L, np.array([[0, -.085, .05], [.026, -.1, .04], [.03, -.112, .03]]))
rec("circle beard: round at the chin, not a box (the bottom corner is outside)", z["chin"][0] > 0 and z["chin"][2] < 0, z["chin"])

# 3. texture on a flat patch: stubble is a soft shadow, a beard is near opaque, nothing where there is no zone
n = 40
gx, gy = np.meshgrid(np.linspace(0, 1, n), np.linspace(0, 1, n))
V = np.c_[gx.ravel() * .1, -gy.ravel() * .1, np.zeros(n * n)]
UV = np.c_[gx.ravel(), gy.ravel()]
F = []
for i in range(n - 1):
    for j in range(n - 1):
        a = i * n + j
        F += [(a, a + 1, a + n), (a + 1, a + n + 1, a + n)]
part = Part("facialhair", V, np.tile([0, 0, 1.0], (n * n, 1)), UV, np.zeros((n * n, 4), int), np.c_[np.ones(n * n), np.zeros((n * n, 3))],
            np.array(F), material="beard_t", extras={})
left = gx.ravel() < .5
dens = np.where(left, 1.0, 0.0) * (gy.ravel() < .8)
for name, lo, hi in (("light_stubble", .12, .55), ("short_boxed_beard", .7, 1.01)):
    b = FH.beard(name)
    length = np.full(n * n, b["cheeks"])
    rgba = FH.beard_texture(b, part, dens, length, seed=4, size=256)
    a = rgba[..., 3].astype(float) / 255
    core = a[40:160, 20:100].mean()
    rec("%s: alpha %.2f inside the zone (stubble a shadow, a beard near opaque)" % (name, core), lo <= core <= hi, core)
    rec("%s: nothing outside the zone" % name, a[:, 160:].max() == 0 and a[230:, :].max() == 0, (a[:, 160:].max(), a[230:, :].max()))
rgba, nrm, orm = FH.beard_texture(FH.beard("short_boxed_beard"), part, dens, np.full(n * n, .008), seed=4, size=128, maps=True)
rec("normal and ORM maps come with the colour", nrm.shape == (128, 128, 3) and orm.shape == (128, 128, 3) and nrm[..., 2].min() > 127)

# 4. the shipped squad
glb = sys.argv[1] if len(sys.argv) > 1 else ""
if glb and os.path.exists(glb) and os.path.getsize(glb) > 10_000_000:
    from sforge import lookmaps as LM
    from sforge.glbpack import read_glb
    from sforge.tailor import read_parts
    j, _ = read_glb(glb)
    mats = {m["name"]: m for m in j["materials"]}
    imgs = LM.glb_images(glb)
    nodes = {nd.get("name", "") for nd in j["nodes"] if "mesh" in nd}
    for v, name in FH.IDENTITY_BEARDS.items():
        p = read_parts(glb, v + "_")
        fh = p.get("facialhair")
        rec("shipped %s: wears its %s as a Sprite Forge layer (beard_%s)" % (v, name, v),
            fh is not None and fh.material == "beard_" + v and mats.get("beard_" + v, {}).get("extras", {}).get("beard") == name,
            None if fh is None else fh.material)
        rec("shipped %s: the old painted beard shells are gone" % v, not any(x in nodes for x in (v + "_beardshell0", v + "_beardshell1")))
        m = mats.get("beard_" + v, {})
        rec("shipped %s: blended, with its own colour, normal and ORM maps" % v,
            m.get("alphaMode") == "BLEND" and "normalTexture" in m and "beard_" + v in imgs, m.get("alphaMode"))
        if fh is not None:
            Lm = FH.landmarks(p["body"], p["eyes"].V)
            R = fh.V - Lm["ref"]
            hm = Lm["half_mouth"]
            on_lips = (np.abs(R[:, 0]) < hm - .006) & (R[:, 1] < Lm["lip_top"][1] - .003) & (R[:, 1] > Lm["lower_lip"][1] + .002) & (R[:, 2] > .03)
            rec("shipped %s: no facial hair on the lips" % v, on_lips.sum() == 0, int(on_lips.sum()))
            rec("shipped %s: nothing up by the eyes" % v, R[:, 1].max() < -.02, R[:, 1].max())
            from PIL import Image
            a = np.asarray(Image.open(io.BytesIO(imgs["beard_" + v])).convert("RGBA"))[..., 3]
            rec("shipped %s: its texture has hair and bare skin (not one block)" % v, 0 < (a > 200).mean() < .9 and (a == 0).mean() > .1,
                ((a > 200).mean(), (a == 0).mean()))
    web = sys.argv[2] if len(sys.argv) > 2 else ""
    if web and os.path.exists(web):
        wj, _ = read_glb(web)
        wn = {nd.get("name", "") for nd in wj["nodes"] if "mesh" in nd}
        rec("web: no alternative cuts (web players wear each face's main cut)", not any("_hairalt" in x for x in wn))
        from PIL import Image
        wi = LM.glb_images(web)
        big = {k: Image.open(io.BytesIO(v)).size for k, v in wi.items() if k.startswith(("beard_", "hair_shell_")) and k != "beard_shell"
               and Image.open(io.BytesIO(v)).size[0] > 256}
        rec("web: hair and beard textures at most 256 px", not big, big)
print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
