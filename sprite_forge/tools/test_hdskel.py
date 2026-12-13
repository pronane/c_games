"""sforge.hdskel: an 18-bone body grown into the 63-bone HD game skeleton (Arena FC #758, owner 12 Dec 2026:
"Let's do the proper game skeleton use makehuman or whatever you want but feed it back into sprite forge").

Runs on a synthetic 18-bone body (no Arena assets needed): limbs as tubes, hands with five fingers laid along
MakeHuman's finger joints (so a correct fit lands on them), boxy feet, a head with a chin and two eyeballs."""
import json
import os
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from sforge import hdskel as HD, skinfit as SF, refit as RF  # noqa: E402

fails = []


def rec(name, ok, detail=""):
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "  " + str(detail)))
    if not ok:
        fails.append(name)


# Arena's 18-bone skeleton (rest world positions, left = -X, facing +Z)
BONES = [("Hips", None, (0, .99, 0)), ("Spine", "Hips", (0, 1.13, 0)), ("Chest", "Spine", (0, 1.33, 0)),
         ("Neck", "Chest", (0, 1.52, 0)), ("Head", "Neck", (0, 1.62, 0)), ("Face", "Head", (0, 1.72, .08)),
         ("LUpperArm", "Chest", (-.20, 1.43, 0)), ("LForearm", "LUpperArm", (-.21, 1.15, 0)),
         ("LHand", "LForearm", (-.24, .88, 0)), ("RUpperArm", "Chest", (.20, 1.43, 0)),
         ("RForearm", "RUpperArm", (.21, 1.15, 0)), ("RHand", "RForearm", (.24, .88, 0)),
         ("LThigh", "Hips", (-.10, .89, 0)), ("LShin", "LThigh", (-.12, .50, 0)), ("LFoot", "LShin", (-.13, .09, 0)),
         ("RThigh", "Hips", (.10, .89, 0)), ("RShin", "RThigh", (.12, .50, 0)), ("RFoot", "RShin", (.13, .09, 0))]
NAMES = [b[0] for b in BONES]
POS = {b[0]: np.array(b[2], float) for b in BONES}
HAND_LEN = .19


def tube(a, b, r, bone, n=10, k=8):
    P, B = [], []
    for t in np.linspace(0, 1, n):
        c = a + t * (b - a)
        d = (b - a) / np.linalg.norm(b - a)
        e1 = np.cross(d, [0, 0, 1.0]) if abs(d[2]) < .9 else np.cross(d, [1.0, 0, 0])
        e1 /= np.linalg.norm(e1)
        e2 = np.cross(d, e1)
        for ang in np.linspace(0, 2 * np.pi, k, endpoint=False):
            P.append(c + r * (np.cos(ang) * e1 + np.sin(ang) * e2))
            B.append(bone)
    return P, B


def finger_sticks(side):
    """MakeHuman's finger joints on a hand hanging palm-in: u down, v forward (thumb side), w = u x v mirrored"""
    sg = -1.0 if side == "L" else 1.0
    wr = POS[side + "Hand"]
    u, v = np.array([0, -1.0, 0]), np.array([0, 0, 1.0])
    w = np.cross(u, v) * sg
    return {f: [wr + HAND_LEN * (c[0] * u + c[1] * v + c[2] * w) for c in HD.MH_HAND[f]] for f in HD.FINGERS}, u, v, w


def body():
    P, B = [], []

    def add(pb):
        P.extend(pb[0]); B.extend(pb[1])
    seg = [("Hips", "Spine", .14), ("Spine", "Chest", .15), ("Chest", "Neck", .16), ("Neck", "Head", .05)]
    for s in "LR":
        seg += [(s + "UpperArm", s + "Forearm", .045), (s + "Forearm", s + "Hand", .035),
                (s + "Thigh", s + "Shin", .07), (s + "Shin", s + "Foot", .05)]
    owner = {"Hips": "Hips", "Spine": "Spine", "Chest": "Chest", "Neck": "Neck"}
    for a, b, r in seg:
        add(tube(POS[a], POS[b], r, owner.get(a, a)))
    # shoulders: chest points out to the shoulder top
    for s in "LR":
        add(tube(POS["Chest"] + [0, .17, 0], POS[s + "UpperArm"] + [0, .03, 0], .05, "Chest", n=8))
    # hands: palm plate + fingers along MakeHuman's joints
    for s in "LR":
        sticks, u, v, w = finger_sticks(s)
        wr = POS[s + "Hand"]
        for a_ in np.linspace(0, .45, 6):
            for b_ in np.linspace(-.22, .2, 6):
                for c_ in (-.04, .04):
                    P.append(wr + HAND_LEN * (a_ * u + b_ * v + c_ * w)); B.append(s + "Hand")
        for f in HD.FINGERS:
            for k in range(3):
                add(tube(sticks[f][k], sticks[f][k + 1], .008, s + "Hand", n=5, k=6))
        # feet: heel to toe tip, sole to instep
        an = POS[s + "Foot"]
        for z in np.linspace(-.06, .20, 14):
            for x in np.linspace(-.045, .045, 4):
                for y in np.linspace(0, .07 if z < .12 else .035, 4):
                    P.append([an[0] + x, y, z]); B.append(s + "Foot")
    # head: a sphere with a chin, and the eyeballs as their own mesh
    hc = POS["Head"] + [0, .09, .02]
    for th in np.linspace(.15, np.pi - .15, 12):
        for ph in np.linspace(0, 2 * np.pi, 16, endpoint=False):
            P.append(hc + .1 * np.array([np.sin(th) * np.cos(ph), np.cos(th), np.sin(th) * np.sin(ph)]))
            B.append("Head")
    for y in np.linspace(1.57, 1.64, 8):
        for x in (-.03, 0, .03):
            P.append([x, y, .10 + (1.64 - y) * .3]); B.append("Head")          # jaw front, chin forward-most
    E = []
    for s in (-1, 1):
        ec = np.array([s * .03, 1.665, .085])
        for th in np.linspace(0, np.pi, 5):
            for ph in np.linspace(0, 2 * np.pi, 6, endpoint=False):
                E.append(ec + .012 * np.array([np.sin(th) * np.cos(ph), np.cos(th), np.sin(th) * np.sin(ph)]))
    return np.array(P, np.float32), [NAMES.index(b) for b in B], np.array(E, np.float32)


def glb(path):
    P, Bi, E = body()

    def jw(n, bi):
        J = np.zeros((n, 4), np.uint16); W = np.zeros((n, 4), np.float32)
        J[:, 0] = bi; W[:, 0] = 1
        return J, W
    Jb, Wb = jw(len(P), np.array(Bi))
    Je, We = jw(len(E), NAMES.index("Head"))
    nodes = []
    for name, parent, p in BONES:
        rel = np.array(p) - (POS[parent] if parent else 0)
        nodes.append({"name": name, "translation": [float(x) for x in rel]})
    for i, (name, parent, _) in enumerate(BONES):
        if parent:
            nodes[NAMES.index(parent)].setdefault("children", []).append(i)
    ibm = np.stack([np.eye(4, dtype=np.float32)] * len(BONES))
    for i, n in enumerate(NAMES):
        ibm[i, 3, :3] = -POS[n]
    blobs = [P.tobytes(), Jb.tobytes(), Wb.tobytes(), E.tobytes(), Je.tobytes(), We.tobytes(), ibm.tobytes()]
    offs, b = [], b""
    for x in blobs:
        offs.append(len(b)); b += x + b"\0" * ((4 - len(x) % 4) % 4)
    views = [{"buffer": 0, "byteOffset": o, "byteLength": len(x)} for o, x in zip(offs, blobs)]
    acc = [{"bufferView": 0, "componentType": 5126, "count": len(P), "type": "VEC3"},
           {"bufferView": 1, "componentType": 5123, "count": len(P), "type": "VEC4"},
           {"bufferView": 2, "componentType": 5126, "count": len(P), "type": "VEC4"},
           {"bufferView": 3, "componentType": 5126, "count": len(E), "type": "VEC3"},
           {"bufferView": 4, "componentType": 5123, "count": len(E), "type": "VEC4"},
           {"bufferView": 5, "componentType": 5126, "count": len(E), "type": "VEC4"},
           {"bufferView": 6, "componentType": 5126, "count": len(BONES), "type": "MAT4"}]
    meshes = [{"primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2}}]},
              {"primitives": [{"attributes": {"POSITION": 3, "JOINTS_0": 4, "WEIGHTS_0": 5}}]}]
    nodes += [{"name": "v0_body", "mesh": 0, "skin": 0}, {"name": "v0_eyes", "mesh": 1, "skin": 0}]
    j = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0, len(nodes) - 2, len(nodes) - 1]}],
         "nodes": nodes, "meshes": meshes, "skins": [{"joints": list(range(len(BONES))), "inverseBindMatrices": 6}],
         "accessors": acc, "bufferViews": views, "buffers": [{"byteLength": len(b)}]}
    SF.write_glb(path, j, bytearray(b))


def dense(j, b, mesh=0):
    p = j["meshes"][mesh]["primitives"][0]["attributes"]
    V = SF._acc(j, b, p["POSITION"]); J = SF._acc(j, b, p["JOINTS_0"]).astype(int); W = SF._acc(j, b, p["WEIGHTS_0"])
    n = len(j["skins"][0]["joints"])
    D = np.zeros((len(V), n))
    np.add.at(D, (np.repeat(np.arange(len(V)), 4), J.ravel()), W.ravel())
    return V, D


def lbs(j, b, rots, mesh=0):
    """skin a mesh with local rotations {bone: (axis, deg)} on the GLB's own hierarchy"""
    from scipy.spatial.transform import Rotation as R
    sk = j["skins"][0]
    names = [j["nodes"][i]["name"] for i in sk["joints"]]
    par = SF._parents(j)
    world = SF.world_rest(j)
    G = {}

    def g(i):
        if i in G:
            return G[i]
        n = j["nodes"][i]["name"]
        M = np.eye(4)
        if n in rots:
            ax, deg = rots[n]
            M[:3, :3] = R.from_rotvec(np.radians(deg) * np.asarray(ax, float) / np.linalg.norm(ax)).as_matrix()
        M[:3, 3] = j["nodes"][i].get("translation", [0, 0, 0])
        G[i] = (g(par[i]) @ M) if i in par else M
        return G[i]
    S = []
    for ji, n in zip(sk["joints"], names):
        B = np.eye(4); B[:3, 3] = -world[n]
        S.append(g(ji) @ B)
    S = np.array(S)
    V, D = dense(j, b, mesh)
    Vh = np.c_[V, np.ones(len(V))]
    X = np.einsum("nk,kij,nj->ni", D, S, Vh)
    return V, X[:, :3], D, names


with tempfile.TemporaryDirectory() as td:
    src, dst = os.path.join(td, "b18.glb"), os.path.join(td, "hd.glb")
    glb(src)
    j0, b0 = SF.read_glb(src)
    rings0 = RF.measure(j0, b0)[0]
    rep = HD.upgrade_glb(src, dst, log=lambda *a: None)
    j, b = SF.read_glb(dst)
    names = [j["nodes"][i]["name"] for i in j["skins"][0]["joints"]]
    hd = [n for n, _ in HD.hd_bone_list()]
    rec("63 bones: the 18 core bones first, in their order, then the 45 HD bones", names == NAMES + hd and len(names) == 63,
        len(names))
    par = {j["nodes"][c]["name"]: n["name"] for n in j["nodes"] for c in n.get("children", [])}
    rec("the clavicle sits between the chest and the upper arm; fingers chain from the hand; toe on the foot",
        par["LUpperArm"] == "LClavicle" and par["LClavicle"] == "Chest" and par["RIndex3"] == "RIndex2"
        and par["RIndex1"] == "RHand" and par["LToe"] == "LFoot" and par["Jaw"] == "Head" and par["REye"] == "Head")
    w0, w1 = SF.world_rest(j0), SF.world_rest(j)
    rec("every core joint stays exactly where it was", max(np.abs(w0[n] - w1[n]).max() for n in NAMES) < 1e-6)
    ibm = SF._acc(j, b, j["skins"][0]["inverseBindMatrices"]).reshape(-1, 4, 4)
    rec("inverse binds match the joints (identity rotation, minus the rest position)",
        all(np.allclose(ibm[i][3, :3], -w1[n], atol=1e-5) and np.allclose(ibm[i][:3, :3], np.eye(3)) for i, n in enumerate(names)))
    V, X, D, _ = lbs(j, b, {})
    rec("at rest every vertex stays where it was", np.abs(V - X).max() < 1e-5, np.abs(V - X).max())
    rec("every vertex's weights sum to 1", np.abs(D.sum(1) - 1).max() < 1e-4)
    # fingers fitted onto the sticks
    worst = 0.0
    for s in "LR":
        sticks = finger_sticks(s)[0]
        for f in HD.FINGERS:
            for k in range(3):
                worst = max(worst, float(np.linalg.norm(w1["%s%s%d" % (s, f, k + 1)] - sticks[f][k])))
    rec("every finger joint lands on its finger (within 1.2 cm)", worst < .012, "%.3f m" % worst)
    # fingertip vertices ride the tip bone, the palm stays on the hand
    tip = np.linalg.norm(V - finger_sticks("R")[0]["Middle"][3], axis=1) < .012
    palm = np.linalg.norm(V - (POS["RHand"] + [0, -.03, 0]), axis=1) < .02
    rec("the middle fingertip is skinned to RMiddle3, the palm stays on RHand",
        D[tip, names.index("RMiddle3")].mean() > .8 and D[palm, names.index("RHand")].mean() > .8,
        (D[tip, names.index("RMiddle3")].mean(), D[palm, names.index("RHand")].mean()))
    toe = w1["RToe"]
    cap = (V[:, 2] > toe[2] + .04) & (V[:, 1] < .05) & (V[:, 0] > 0)
    heel = (V[:, 2] < 0) & (V[:, 1] < .03) & (V[:, 0] > 0)
    rec("the toe cap is skinned to the toe, the heel to the foot",
        D[cap, names.index("RToe")].mean() > .9 and D[heel, names.index("RToe")].max() < .01)
    rec("the toe joint is at the ball of the foot (60-75% of ankle to toe tip, 2-5 cm up)",
        .6 < (toe[2] - POS["RFoot"][2]) / .20 < .75 and .02 < toe[1] < .05, toe)
    Ve, De = dense(j, b, 1)
    rec("each eyeball rides its own eye bone",
        (De[Ve[:, 0] < 0, names.index("LEye")] > .99).all() and (De[Ve[:, 0] > 0, names.index("REye")] > .99).all())
    rec("the eye bones sit at the eyeballs' centres", np.linalg.norm(w1["LEye"] - [-.03, 1.665, .085]) < .005)
    # curl: fingertips move, palm does not; forearm twist spreads the hand's roll
    fx = rep["flex_axes"]
    rots = {"R%s%d" % (f, k): (fx["R%s%d" % (f, k)], 60) for f in HD.FINGERS[1:] for k in (1, 2, 3)}
    V, X, D, _ = lbs(j, b, rots)
    moved = np.linalg.norm(X - V, axis=1)
    rec("curling the fingers moves the fingertips 4 cm+ and leaves the palm still",
        moved[tip].mean() > .04 and moved[palm].max() < .005, (moved[tip].mean(), moved[palm].max()))
    palm_side = finger_sticks("R")[3]
    rec("... towards the palm (the side the thumb sits)", ((X - V)[tip] @ palm_side).mean() > .02)
    V, X, D, _ = lbs(j, b, {"RToe": (fx["RToe"], 40)})
    rec("bending the toe lifts the toe cap and leaves the heel", (X - V)[cap, 1].mean() > .02 and np.abs(X - V)[heel].max() < 1e-6)
    V, X, D, _ = lbs(j, b, {"Jaw": ((1, 0, 0), 20)})
    chin = (np.abs(V[:, 0]) < .001) & (V[:, 1] < 1.585) & (V[:, 1] > 1.56)
    top = V[:, 1] > 1.75
    rec("opening the jaw drops the chin and leaves the top of the head", (X - V)[chin, 1].mean() < -.005
        and np.abs(X - V)[top].max() < 1e-6, (X - V)[chin, 1].mean())
    # the core skeleton's bend points are as before (refit.measure on the core bones)
    # (rigid fixture: no blended rings to compare; Arena's test_soccer_forge.py compares the real squad's)
    rings1 = RF.measure(j, b, core=HD.CORE)[0]
    rec("refit.measure(core=...) measures an HD skin on its 18 core bones only",
        all(k < 18 for k in rings1["v0"]), sorted(rings1["v0"]))
    # idempotent; and the clip skeleton sync works across the new hierarchy
    rec("upgrading an HD skeleton again changes nothing", HD.upgrade_glb(dst, dst, log=lambda *a: None).get("already_hd"))
    off2 = SF.offsets_matching(j0, SF.world_rest(j))
    rec("an 18-bone clips skeleton synced from the HD player keeps the upper arm's own offset from the chest",
        np.allclose(off2["LUpperArm"], POS["LUpperArm"] - POS["Chest"], atol=1e-6))
    rec("GLB extras carry the flexion axes for game runtimes",
        "RIndex2" in j.get("extras", {}).get("arena_hd_skeleton", {}).get("flex_axes", {}))

# driver model
rec("finger curl: relaxed standing, a looser fist sprinting, closed gripping",
    HD.finger_curl(0)[0][1] < HD.finger_curl(8)[0][1] < HD.finger_curl(8, grip=1)[0][1])
rec("toe bend follows the foot's pitch and stops at 50 deg", HD.toe_bend(30) == 30 and HD.toe_bend(80) == 50 and HD.toe_bend(-10) == 0)
rec("clavicle lifts only above 60 deg of arm raise", HD.clavicle_lift(45) == 0 and 0 < HD.clavicle_lift(120) <= 25)
print("%d checks, %d failed" % (25, len(fails)))
sys.exit(1 if fails else 0)
