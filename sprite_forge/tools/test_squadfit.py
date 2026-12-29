#!/usr/bin/env python3
"""sforge.squadfit: generated footballers on the 52-joint skeleton, and the stored results.

    python tools/test_squadfit.py
"""
import hashlib
import json
import os
import sys

import numpy as np

SF = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, SF)
from sforge import gltfread as GR  # noqa: E402
from sforge import squadfit as SQ  # noqa: E402

MESHY = os.path.join(SF, "library_owned", "src", "meshy")
STORE = os.path.join(MESHY, "fitted", "squad52")
RIG = os.path.join(STORE, "rig.glb")
n = 0


def ok(cond, label):
    global n
    assert cond, label
    n += 1
    print("PASS", label)


rig = SQ.read_rig(RIG)
ok(len(rig.names) == 52, "the shared skeleton has 52 joints")

index = json.load(open(os.path.join(STORE, "index.json"), encoding="utf-8"))
ok(len(index["players"]) == 15 and index["no_real_likeness"] and index["ai_generated_not_scan"], "fifteen stored players, provenance flags set")
for name, row in index["players"].items():
    path = os.path.join(STORE, name + ".glb")
    raw = open(path, "rb").read()
    assert hashlib.sha256(raw).hexdigest() == row["sha256"], name + " differs from index.json"
    assert os.path.exists(os.path.join(MESHY, row["source"].split("meshy/", 1)[1], "rigged.glb")), name + " has no source"
    doc, bufs = GR.read(path)[:2]
    assert [doc["nodes"][j]["name"] for j in doc["skins"][0]["joints"]] == rig.names, name + " has other joints"
    assert [m["name"] for m in doc["meshes"]] == ["body", "jersey", "shorts", "socks", "boots"], name
    assert sum(row["triangles"].values()) < 40000, name + " is over budget"
ok(True, "stored files match the index, their sources exist, joints and budget are right")

p = SQ.fit_player(os.path.join(MESHY, "hero", "gaelic", "v0"), rig, SQ.Fit(sock_top=0.455, texture=512))
q = p["parts"]
ok(set(q) == {"body", "jersey", "shorts", "socks", "boots"}, "five parts")
ok(all(np.allclose(x.W.sum(1), 1, atol=1e-6) for x in q.values()), "weights sum to one")
j = q["jersey"].V
ok(all((np.abs(j[:, 0]) > 0.27)[side].any() for side in (j[:, 0] > 0, j[:, 0] < 0)), "the jersey has both sleeves")
ok(q["shorts"].V[:, 1].max() > j[:, 1].min() + 0.03, "the shorts carry on up under the shirt")
ok(abs(q["boots"].V[:, 1].min()) < 0.004, "soles on the ground")
ix = {k: i for i, k in enumerate(rig.names)}
for part in ("body", "jersey"):          # what a raised arm takes with it
    x = q[part]
    arms = x.W[:, ix["upperarm_l"]] + x.W[:, ix["upperarm_r"]]
    collars = x.W[:, ix["clavicle_l"]] + x.W[:, ix["clavicle_r"]]
    middle = np.abs(x.V[:, 0]) < 0.05
    ribs = (np.abs(x.V[:, 0]) < 0.16) & (x.V[:, 1] > 1.0) & (x.V[:, 1] < 1.30)
    assert (arms + collars)[middle].max() < 0.25, part + ": the chest or neck hangs from an arm"
    if part == "jersey":
        assert arms[ribs].max() < 0.35 and arms[ribs].mean() < 0.02, "his side hangs from the arm"
        cuff = np.abs(x.V[:, 0]) > 0.30
        assert arms[cuff].min() > 0.8, "the cuff hangs from the arm"
    top = (np.abs(np.abs(x.V[:, 0]) - 0.15) < 0.02) & (x.V[:, 1] > 1.46)
    assert not top.any() or collars[top].mean() > 0.4, part + ": the top of the shoulder hangs from the collar bone"
ok(True, "the chest and neck go with the spine, the shoulder with the collar bone, the sleeve with the arm")
from scipy.spatial import cKDTree  # noqa: E402
skin, shirt = q["body"], q["jersey"]
d, i = cKDTree(shirt.V).query(skin.V)
by = (d < 0.012) & (skin.V[:, 1] > rig.heads["neck_01"][1] - 0.14) & (np.abs(skin.V[:, 0]) < 0.14)
apart = np.abs(skin.W[by] - shirt.W[i[by]]).sum(1) / 2
ok(by.sum() > 40 and np.quantile(apart, 0.95) < 0.12, f"round the collar his skin goes with the shirt ({by.sum()} points, {np.quantile(apart, 0.95):.2f} apart)")
for s in "lr":
    tip = rig.heads[f"index_03_{s}"]
    own = q["body"].V[q["body"].W[:, ix[f"index_03_{s}"]] > 0.6]
    assert len(own) and np.linalg.norm(own - tip, axis=1).min() < 0.015
ok(True, "index fingers sit on their joints")
print(f"{n} checks passed")
