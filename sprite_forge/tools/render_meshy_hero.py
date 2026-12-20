"""Review sheet for a Meshy hero GLB (#830): front, three-quarter, side and back views of the unlit base colour,
plus a face close-up. Used for the owner's kit / likeness review; Meshy's own thumbnail is dropped by kit-clean.

    python tools/render_meshy_hero.py library_owned/src/meshy/hero/hurling/v0/model.glb [out.png]
"""
import os
import sys

import cv2
import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
from sforge.capture_texture import render  # noqa: E402
from sforge.glbpack import COMP, _acc_bytes, read_glb  # noqa: E402


def _acc(j, buf, i):
    return np.frombuffer(_acc_bytes(j, buf, i), COMP[j["accessors"][i]["componentType"]])


def load(glb):
    j, buf = read_glb(glb)
    Ps, Fs, UVs, off = [], [], [], 0
    for m in j["meshes"]:
        for pr in m["primitives"]:
            P = _acc(j, buf, pr["attributes"]["POSITION"]).reshape(-1, 3)
            Ps.append(P)
            UVs.append(_acc(j, buf, pr["attributes"]["TEXCOORD_0"]).reshape(-1, 2))
            Fs.append(_acc(j, buf, pr["indices"]).reshape(-1, 3).astype(np.int64) + off)
            off += len(P)
    P, UV, F = np.vstack(Ps), np.vstack(UVs).copy(), np.vstack(Fs)
    UV[:, 1] = 1.0 - UV[:, 1]                                  # glTF's V runs down the image
    t = j["materials"][0]["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    bv = j["bufferViews"][j["images"][j["textures"][t]["source"]]["bufferView"]]
    o = bv.get("byteOffset", 0)
    tex = cv2.imdecode(np.frombuffer(buf[o:o + bv["byteLength"]], np.uint8), cv2.IMREAD_COLOR)
    return P, F, UV[F], cv2.cvtColor(tex, cv2.COLOR_BGR2RGB)


def sheet(glb):
    P, F, fuv, tex = load(glb)
    views = [render(P, F, fuv, tex, yaw=y, size=(300, 520))[0] for y in (0, 35, 90, 180)]
    top = P[:, 1].max()
    sel = np.all(P[F][:, :, 1] > top - 0.14 * (top - P[:, 1].min()), axis=1)
    u, inv = np.unique(F[sel], return_inverse=True)
    face = render(P[u], inv.reshape(-1, 3), fuv[sel], tex, yaw=15, size=(360, 520))[0]
    return np.hstack([np.asarray(v, np.uint8) for v in views] + [np.asarray(face, np.uint8)])


if __name__ == "__main__":
    glb = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(glb), "review_sheet.png")
    cv2.imwrite(out, cv2.cvtColor(sheet(glb), cv2.COLOR_RGB2BGR))
    print(out)
