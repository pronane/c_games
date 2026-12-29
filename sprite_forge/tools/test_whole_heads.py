"""Generated heads on a game's own body, the shirt collar and the builds (sforge headfit, neckline, builds, kit_clean).

    python tools/test_whole_heads.py [SQUAD.glb]        # the squad's own checks need the game's file
"""
import math
import os
import sys

import cv2
import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, HERE)
from sforge import builds as B  # noqa: E402
from sforge import headfit as HF  # noqa: E402
from sforge import kit_clean as KC  # noqa: E402
from sforge import tailor as T  # noqa: E402

ran, fails = [], []


def rec(name, ok, detail=""):
    ran.append(name)
    if not ok:
        fails.append(name)
    print("%s  %s  %s" % ("PASS" if ok else "FAIL", name, "" if ok else "-- %s" % (detail,)))


def open_edges(p):
    F = T.weld(p.V)[p.F]; d = np.concatenate([F[:, [0, 1]], F[:, [1, 2]], F[:, [2, 0]]])
    _, i, n = np.unique(np.sort(d, 1), axis=0, return_inverse=True, return_counts=True)
    return d[n[i.ravel()] == 1]


# a bald spot painted into dark hair is mended, the hair round it is left alone; fair hair is not taken for one big spot
rng = np.random.default_rng(1); P = np.c_[rng.uniform(-.08, .08, 20000), np.zeros(20000), rng.uniform(-.08, .08, 20000)]
hair = np.clip(np.array([.2, .12, .08]) + rng.normal(0, .02, (20000, 1)), 0, 1); spot = np.hypot(P[:, 0] - .02, P[:, 2]) < .01; img = hair.copy(); img[spot] = (.8, .6, .5)
out, m = HF.mend_hair(P, img, np.ones(len(P), bool))
rec("mend_hair: the bald spot takes the hair's colour", out[spot].mean() < .2, out[spot].mean()); rec("mend_hair: and no more than 5 mm round it changes", not m[np.hypot(P[:, 0] - .02, P[:, 2]) > .018].any(), int(m.sum()))
# a build changes thickness, never the joints: the bone's own line stays, cloth and skin move alike
names = ["Hips", "Spine", "Chest", "LUpperArm", "LForearm", "LHand", "LThigh", "LShin", "LFoot", "RUpperArm", "RForearm", "RHand", "RThigh", "RShin", "RFoot"]
at = {n: np.array(v, float) for n, v in zip(names, [(0, 1, 0), (0, 1.1, 0), (0, 1.3, 0), (.2, 1.4, 0), (.2, 1.1, 0), (.2, .85, 0), (.1, .95, 0), (.1, .5, 0), (.1, .08, 0), (-.2, 1.4, 0), (-.2, 1.1, 0), (-.2, .85, 0), (-.1, .95, 0), (-.1, .5, 0), (-.1, .08, 0)])}
a = np.linspace(0, 2 * math.pi, 24, endpoint=False); y = np.linspace(.9, .55, 12); V = np.array([[.1 + .07 * math.cos(t), h, .07 * math.sin(t)] for h in y for t in a])
F = np.array([[i * 24 + k, i * 24 + (k + 1) % 24, i * 24 + 24 + k] for i in range(11) for k in range(24)]); J = np.zeros((len(V), 4), int); J[:, 0] = names.index("LThigh"); W = np.tile([1., 0, 0, 0], (len(V), 1))
leg = T.Part("leg", V, T.vertex_normals(V, F), np.zeros((len(V), 2)), J, W, F); q = B.reshape(leg, at, names, {"thigh": 1.1}); r = np.hypot(q.V[:, 0] - .1, q.V[:, 2])
rec("builds: a 10 % thicker thigh is 10 % thicker round the same bone, at the same height", np.allclose(r, .077, atol=1e-6) and np.allclose(q.V[:, 1], V[:, 1]), (r.min(), r.max()))
# the shipped heroes: their kits are flat, so no brand is left on them
root = os.path.join(HERE, "library_owned", "src", "meshy", "hero", "soccer")
for i in sorted(os.listdir(root)) if os.path.isdir(root) else []:
    img = cv2.imread(os.path.join(root, i, "base_color.png"))
    if img is None:
        continue
    Y, X = KC._heights(os.path.join(root, i), img.shape[0]); mid = cv2.erode(((Y > .86) & (Y < 1.38) & (X < .15)).astype(np.uint8), np.ones((9, 9), np.uint8)) > 0; feet = cv2.erode((Y < .09).astype(np.uint8), np.ones((9, 9), np.uint8)) > 0
    odd = sum(int((np.abs(img[z].astype(int) - c).max(1) > 3).sum()) for z, c in ((mid & (Y > 1.01), 235), (mid & (Y < .99), 128), (feet, 24)))
    rec("hero %s: shirt front and back, shorts and boots are plain (no printed brand)" % i, odd == 0 and mid.sum() > 50000, odd)

glb = sys.argv[1] if len(sys.argv) > 1 else ""
if glb and os.path.exists(glb) and os.path.getsize(glb) > 10_000_000:
    j, _ = T.read_glb(glb); whole = HF.whole_heads(glb); jn = [j["nodes"][k]["name"] for k in j["skins"][0]["joints"]]; hd, nk = jn.index("Head"), jn.index("Neck")
    mats = {m["name"]: m for m in reversed(j["materials"])}; img = {k: t["source"] for k, t in enumerate(j["textures"])}
    everyone = sorted({n["name"].split("_")[0] for n in j["nodes"] if "mesh" in n and n["name"].endswith("_jersey")}, key=lambda t: int(t[1:]))
    for v in sorted(whole, key=lambda t: int(t[1:])):
        p = T.read_parts(glb, v + "_"); b = p["body"]
        rec("%s: nothing of the old face is left (eyes, lashes, hair)" % v, not [k for k in p if k.split("_")[0] in ("eyes", "lashes", "hair", "hairinner", "hairalt", "brows")], sorted(p))
        up = b.V[:, 1] > 1.645; w = (b.W * (b.J == hd)).sum(1)
        rec("%s: the whole head turns with the head bone" % v, w[up].min() > .97, w[up].min())
        rec("%s: the head stands at the height of the others (1.74-1.81 m with hair)" % v, 1.74 < b.V[:, 1].max() < 1.81, b.V[:, 1].max())
        m = mats["skin_" + v]; own = [j["images"][img[t["index"]]]["name"] for t in (m["pbrMetallicRoughness"]["baseColorTexture"], m["normalTexture"], m["pbrMetallicRoughness"]["metallicRoughnessTexture"])]
        rec("%s: wears its own skin, normal and ORM maps (two slots borrowed another man's: blotches)" % v, own == ["skin_" + v, "skin_" + v + "_normal", "skin_" + v + "_orm"], own)
        rec("%s: far levels are there and lighter" % v, len(p["body_lod2"].F) < len(p["body_lod1"].F) < .6 * len(b.F), [len(p[k].F) for k in ("body", "body_lod1", "body_lod2")])
    from kit_holes import holes, stride
    run = stride(glb)
    for v in everyone:
        h = [holes(T.read_parts(glb, v + "_"), lv, (0, 180), M) for lv in ("_lod1", "_lod2") for M in (None, run)]
        rec("%s: far levels still wear their kit, standing and running (skin came through the socks, the shirt tail through the shorts)" % v, max(h) < .6, np.round(h, 2))
        s = T.read_parts(glb, v + "_")["jersey"]; b = T.read_parts(glb, v + "_")["body"]
        o = open_edges(s); high = o[(s.V[o][..., 1] > 1.45).all(1) & (np.abs(s.V[o][..., 0]) < .12).all(1)]
        th = np.sort(np.arctan2(s.V[high[:, 0], 0], s.V[high[:, 0], 2])); gap = np.diff(np.r_[th, th[0] + 2 * math.pi]).max() if len(th) else 9
        rec("%s: the collar is one clean ring (it was a staircase of triangles)" % v, 26 <= len(high) <= 45 and gap < .3, (len(high), round(float(gap), 2)))
        rib = (s.UV[:, 1] > .71) & (s.UV[:, 1] < .75) & (s.UV[:, 0] < .5) & (s.V[:, 1] > 1.44) & (np.abs(s.V[:, 0]) < .13); R = s.V[rib]
        ang = np.arctan2(R[:, 0], R[:, 2]); top = np.array([R[np.abs(ang - t) < .15][:, 1].max() if (np.abs(ang - t) < .15).any() else np.nan for t in np.linspace(-3, 3, 41)])
        low = np.array([R[np.abs(ang - t) < .15][:, 1].min() if (np.abs(ang - t) < .15).any() else np.nan for t in np.linspace(-3.1, 3.1, 41)]); far = []
        for lv in ("body", "body_lod1", "body_lod2"):
            B_ = T.read_parts(glb, v + "_")[lv].V; B_ = B_[(B_[:, 1] > 1.33) & (np.abs(B_[:, 0]) < .19)]
            far.append(int((B_[:, 1] < np.interp(np.arctan2(B_[:, 0], B_[:, 2] - .004), np.linspace(-3.1, 3.1, 41), low) - .02).sum()))
        rec("%s: no skin is left under the shirt round the collar (it came through)" % v, far == [0, 0, 0], far)
        rec("%s: its rib runs level round the neck, lower at the throat (no peaks)" % v, np.isfinite(top).all() and np.abs(np.diff(top)).max() < .016 and top[20] < top[0] - .02, np.round(top[::5], 3))
print("%d checks, %d failed" % (len(ran), len(fails))); sys.exit(1 if fails else 0)
