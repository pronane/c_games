#!/usr/bin/env python3
"""Coiled crop and scalp tint (#758; owner, 13 Dec: the black player's hair looked painted on, the head bald).

    python3 tools/test_haircoils.py [squad_player.glb]
"""
import io
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import haircards as H  # noqa: E402
from sforge.tailor import Part  # noqa: E402

fails = []
ran = []


def rec(name, ok, detail=""):
    ran.append(name)
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  " + str(detail)))
    if not ok:
        fails.append(name)


# style table: v5 is the coiled crop, grown on the scalp like a buzz cut, inside the card budget
rec("v5 wears the coiled crop", H.STYLE_OF["hair_cards_v5"] == "coils" and "coils" in H.SCALP_STYLES)
pl = H.PLAN["coils"]
rec("coils stay inside the 3k-triangle card budget", pl["n"] * pl["segs"] * 2 <= H.MAX_TRIS, pl)
rec("coils use the curled-clump cells", H.cell_uv("coils", 3) == H.cell_uv("afro", 3))
rec("v14 wears a close crop grown on its scalp (its hair was a painted band)", H.STYLE_OF["hair_cards_v14"] == "crop" and "crop" in H.SCALP_STYLES
    and H.cell_uv("crop", 2) == H.cell_uv("short", 2) and H.PLAN["crop"]["n"] * H.PLAN["crop"]["segs"] * 2 <= H.MAX_TRIS)
rng = np.random.default_rng(0)
P = rng.normal(size=(50, 3)); N = P / np.linalg.norm(P, axis=1, keepdims=True)
d = H.flow_field("coils", P, N, np.zeros(3), rng=rng)
rec("coils lie along the scalp at random angles", np.allclose((d * N).sum(1), 0, atol=1e-6) and np.std(d[:, 0]) > .3)

# a quad body in UV space: the left half of the atlas is 'scalp'
V = np.array([[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0], [2, 0, 0], [2, 1, 0]], float)
UV = np.array([[0, 0], [.5, 0], [.5, 1], [0, 1], [1, 0], [1, 1]], float)
F = np.array([[0, 1, 2], [0, 2, 3], [1, 4, 5], [1, 5, 2]])
body = Part("body", V, np.zeros_like(V), UV, np.zeros((6, 4), int), np.ones((6, 4)) / 4, F)
alb = np.full((64, 64, 3), [.35, .22, .15], np.float32)
out, m = H.scalp_tint(alb, body, F[:2], (.05, .04, .03), strength=.85, feather_px=1)
rec("scalp tint darkens the scalp towards the hair colour", out[32, 10].mean() < .12 and m[32, 10] > .8, out[32, 10])
rec("... and leaves the face's skin as it was", np.allclose(out[32, 60], alb[32, 60], atol=.02), out[32, 60])
rec("... with a soft hairline, not a hard edge", 0 < m[32, 31:35].min() < m[32, 31:35].max() and m[32, 34] < m[32, 30])

# painted_hair: roots only where the atlas has hair painted on
atl = alb.copy(); atl[:, :16] = .04                            # hair painted on the left quarter
ok = H.painted_hair(body, atl, F[:2])
bary = np.array([[[.8, .1, .1]], [[.1, .1, .8]]]).reshape(2, 3)
face = np.array([0, 1])
res = ok(None, face, bary)
uvs = [(UV[F[f]] * b[:, None]).sum(0) for f, b in zip(face, bary)]
want = [u[0] < .25 for u in uvs]
rec("coils root only on the hair painted on the atlas (the identity's own hairline)", list(res) == want, (uvs, res))

# a game's squad GLB, when given (a game's own tests pass theirs: Arena FC's test_soccer_forge.py)
glb = sys.argv[1] if len(sys.argv) > 1 else ""
if glb and os.path.exists(glb) and os.path.getsize(glb) > 10_000_000:
    from sforge.tailor import read_parts
    p = read_parts(glb, "v5_")
    h = p.get("hair")
    rec("the shipped v5 wears the coiled crop (1000+ cards on its scalp)", h is not None and len(h.F) >= 2000 and len(h.F) <= H.MAX_TRIS,
        None if h is None else len(h.F))
    if h is not None:
        e = p["eyes"].V
        # nothing over the face: hair below the top of the eyes is only at the sides and back (sideburns, nape),
        # behind the eyes - off the geometric cap it came down over the brows
        low = h.V[h.V[:, 1] < e[:, 1].max() + .01]
        front = low[(low[:, 2] > e[:, 2].min() - .005) & (np.abs(low[:, 0]) < np.abs(e[:, 0]).max())] if len(low) else low
        rec("... none of it over the brows or eyes (it came down there off the geometric cap)", len(front) == 0, len(front))
    h14 = read_parts(glb, "v14_").get("hair")
    rec("the shipped v14 wears the close crop (1000+ cards over its painted band)", h14 is not None and 2000 <= len(h14.F) <= H.MAX_TRIS,
        None if h14 is None else len(h14.F))
    # #758: the squad has deep-skinned faces to give dark-skinned players (it had one)
    from sforge import lookmaps as LM
    from PIL import Image
    imgs = LM.glb_images(glb)
    lums = {}
    for k, raw in imgs.items():
        if k.startswith("skin_v") and not k.endswith(("_normal", "_orm")):
            a = np.asarray(Image.open(io.BytesIO(raw)).convert("RGB").resize((32, 32), Image.BILINEAR), np.float32)[8:24, 8:24] / 255
            lums[k] = float((a @ np.array([.2126, .7152, .0722])).mean())
    deep = sorted(k for k, v in lums.items() if v < .3)
    rec("3+ deep-skinned identities in the squad (it had one)", len(deep) >= 3, deep)
    rec("... and every derived identity wears its own skin and hair material",
        all(read_parts(glb, v + "_")["body"].material == "skin_" + v and read_parts(glb, v + "_")["hair"].material == "hair_cards_" + v
            for v in ("v15", "v16")))
print("%d checks, %d failed" % (len(ran), len(fails)))
sys.exit(1 if fails else 0)
