"""sforge.skinfit: fitting a skin's joints to where its mesh bends (Arena FC #758, owner review 12 Dec 2026:
forearms that came away from the upper arm - the bind joints sat 5-11 cm above the mesh's own)."""
import os
import struct
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from sforge import skinfit as SF  # noqa: E402

fails = []


def rec(name, ok, detail=""):
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  " + str(detail)))
    if not ok:
        fails.append(name)


def limb_glb(joint_y=0.6, bend_y=0.5):
    """A two-bone 'limb': rings of vertices every 2 cm from y=0 to 1, weighted to the parent (LThigh, at y=0) below
    the bend and to the child (LShin) above it, blended linearly over bend_y +- 5 cm; the child joint is put at
    joint_y."""
    ys = np.arange(0, 1.0001, 0.02)
    ang = np.linspace(0, 2 * np.pi, 8, endpoint=False)
    P, J, W = [], [], []
    for y in ys:
        t = np.clip((y - (bend_y - .05)) / .10, 0, 1)            # 0 below the bend, 1 above
        for a in ang:
            P.append((.05 * np.cos(a), y, .05 * np.sin(a)))
            J.append((0, 1, 0, 0)); W.append((1 - t, t, 0, 0))
    P = np.asarray(P, np.float32); J = np.asarray(J, np.uint8); W = np.asarray(W, np.float32)
    ibm = np.stack([np.eye(4, dtype=np.float32)] * 2)
    ibm[0, 3, :3] = -np.array([0, 0, 0]); ibm[1, 3, :3] = -np.array([0, joint_y, 0])
    blobs = [P.tobytes(), J.tobytes(), W.tobytes(), ibm.tobytes()]
    offs, b = [], b""
    for x in blobs:
        offs.append(len(b)); b += x + b"\0" * ((4 - len(x) % 4) % 4)
    j = {"asset": {"version": "2.0"},
         "nodes": [{"name": "LThigh", "translation": [0, 0, 0], "children": [1]},
                   {"name": "LShin", "translation": [0, joint_y, 0]},
                   {"name": "v0_body", "mesh": 0, "skin": 0}],
         "skins": [{"joints": [0, 1], "inverseBindMatrices": 3}],
         "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2}}]}],
         "buffers": [{"byteLength": len(b)}],
         "bufferViews": [{"buffer": 0, "byteOffset": o, "byteLength": len(x)} for o, x in zip(offs, blobs)],
         "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(P), "type": "VEC3"},
                       {"bufferView": 1, "componentType": 5121, "count": len(P), "type": "VEC4"},
                       {"bufferView": 2, "componentType": 5126, "count": len(P), "type": "VEC4"},
                       {"bufferView": 3, "componentType": 5126, "count": 2, "type": "MAT4"}]}
    return j, bytearray(b), P, J, W


def skinned(j, binc, P, J, W, rot_child=None):
    """Linear blend skinning of the test limb; rot_child: rotation of LShin about z (rad)."""
    w = SF._world_positions(j)
    ibm = SF._acc(j, binc, j["skins"][0]["inverseBindMatrices"]).reshape(-1, 4, 4)
    mats = []
    for k, nm in enumerate(("LThigh", "LShin")):
        M = np.eye(4); M[:3, 3] = w[nm]
        if nm == "LShin" and rot_child:
            c, s = np.cos(rot_child), np.sin(rot_child); R = np.eye(4); R[:2, :2] = [[c, -s], [s, c]]
            M = M @ R
        mats.append(M @ ibm[k].T)
    hp = np.c_[P, np.ones(len(P))]
    out = np.zeros((len(P), 3))
    for k in range(2):
        out += W[:, k:k + 1] * (hp @ mats[k].T)[:, :3]
    return out


j, b, P, J, W = limb_glb(joint_y=0.6, bend_y=0.5)
c = SF.ring_centres(j, b, "v0_body", joints=("LShin",), symmetric=False)
rec("the joint is found where the skin hands over (0.50), not where the skeleton put it (0.60)",
    abs(c["LShin"][1] - .5) < .01, c)
rest0 = skinned(j, b, P, J, W)
moved = SF.refit(j, b, c)
rec("refit reports the move", abs(moved["LShin"] - .1) < .01, moved)
rec("the node rest translation and the inverse bind matrix move together",
    abs(j["nodes"][1]["translation"][1] - .5) < 1e-3 and abs(SF._world_positions(j)["LShin"][1] - .5) < 1e-3)
rest1 = skinned(j, b, P, J, W)
rec("at rest every vertex stays exactly where it was", np.abs(rest1 - rest0).max() < 1e-5, np.abs(rest1 - rest0).max())
# bent 90 deg: the ring at the bend stays on the limb (it pivots about the joint the mesh has)
bent = skinned(j, b, P, J, W, rot_child=np.pi / 2)
ring = np.abs(P[:, 1] - .5) < 1e-6
rec("bent, the limb pivots at its own joint: the bend ring stays within 4 cm (blend-skinning's own pinch)",
    np.linalg.norm(bent[ring] - P[ring], axis=1).max() < .04, np.linalg.norm(bent[ring] - P[ring], axis=1).max())
j2, b2, P2, J2, W2 = limb_glb(joint_y=0.6, bend_y=0.5)
bent_old = skinned(j2, b2, P2, J2, W2, rot_child=np.pi / 2)
rec("(as it was: with the joint 10 cm too high the bend ring moved 7 cm+)",
    np.linalg.norm(bent_old[ring] - P2[ring], axis=1).max() > .07)
f = os.path.join(tempfile.mkdtemp(), "t.glb")
SF.write_glb(f, j, b)
j3, b3 = SF.read_glb(f)
rec("write_glb / read_glb round-trip", j3["nodes"][1]["translation"] == j["nodes"][1]["translation"] and bytes(b3[:len(b)]) == bytes(b))
anim = {"nodes": [{"name": "LThigh", "translation": [0, 0, 0]}, {"name": "LShin", "translation": [0, .6, 0]}], "animations": []}
rec("set_rest_offsets carries the fitted skeleton to an animation file", SF.set_rest_offsets(anim, SF.rest_offsets(j)) == 1
    and abs(anim["nodes"][1]["translation"][1] - .5) < 1e-3)
print("%d checks, %d failed" % (8, len(fails)))
sys.exit(1 if fails else 0)
