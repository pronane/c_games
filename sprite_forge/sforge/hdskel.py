"""The HD game skeleton: an 18-bone body rig grown into a 63-bone game skeleton on its own mesh.

A footballer on 18 bones has rigid mitten hands, a foot that cannot bend at the toes, shoulders that cannot shrug,
eyes that cannot look and a jaw that cannot open; twisting the hand wrings the whole forearm like a candy wrapper.
The standard game skeleton (UE5 Manny, MakeHuman 'game_engine', MPFB2) fixes those with ~60-80 bones.  This module
adds them to a skinned GLB in place:

    clavicles     LClavicle / RClavicle between the chest and the upper arm       (shrug when the arm goes up)
    twist bones   L/R UpperArmTwist, ForearmTwist, ThighTwist, ShinTwist        (spread a limb's roll along it)
    fingers       L/R Thumb1-3, Index1-3, Middle1-3, Ring1-3, Pinky1-3          (relaxed hand, fist, keeper spread)
    toes          LToe / RToe at the ball of the foot                            (the toe stays flat at push-off)
    face          Jaw, LEye, REye                                                (shout, look at the ball)

    18 core + 2 + 8 + 30 + 2 + 3 = 63 bones.

Where the new joints go comes from MakeHuman's CC0 default skeleton (default.mhskel on base.obj, released CC0 by
the MakeHuman team in September 2020): its finger, toe, clavicle and jaw joints are stored here as proportions of
the hand, foot, shoulder and face (MH_HAND etc. below) and placed on the target mesh's own hand / foot / face, then
each finger joint is pulled to the middle of the mesh's finger (`fit_fingers`) - so it fits any body, not only
MakeHuman ones.  Skin weights come from the 18-bone weights: a bone's weight on a vertex is split between it and
its new children by where the vertex is (`split_weights`); every vertex's weights still add up to 1, and at rest
every vertex stays exactly where it was (new joints have identity bind rotations and matching inverse binds).

The core bones keep their names, positions and order, so every 18-bone rotation clip plays on the HD skeleton
unchanged: the new bones carry no tracks, so they rest (or the game drives them), and the clavicle, inserted
between the chest and the upper arm with an identity rest rotation, leaves the arm where the clip puts it.

    from sforge import hdskel
    report = hdskel.upgrade_glb("soccer_player.glb", "soccer_player.glb")   # idempotent: a HD GLB is left alone

Arena FC's runtime drives the new bones (SoccerClipRig.DriveHdBones): relaxed curl and a loose fist at pace,
the toe bends as the heel lifts, the forearm twist takes half the hand's roll, the clavicle lifts above 60 deg of
arm raise, the eyes follow the ball, the jaw opens on a shout.  `drive_pose` here is the same model for tests and
Sprite Forge previews.
"""
from __future__ import annotations

import numpy as np

from . import skinfit as SF

SIDES = ("L", "R")
FINGERS = ("Thumb", "Index", "Middle", "Ring", "Pinky")
CORE = ("Hips", "Spine", "Chest", "Neck", "Head", "Face", "LUpperArm", "LForearm", "LHand", "RUpperArm", "RForearm",
        "RHand", "LThigh", "LShin", "LFoot", "RThigh", "RShin", "RFoot")

# MakeHuman default skeleton (CC0) fingers in a hand frame: u from the wrist to the middle fingertip (1 = hand length),
# v across the knuckles towards the thumb, w = u x v.  Per finger: joints 1, 2, 3 and the tip.
MH_HAND = {
    "Thumb":  [(0.1881, 0.1305, 0.0667), (0.2875, 0.2332, 0.1095), (0.4487, 0.3354, 0.1792), (0.5569, 0.3931, 0.2268)],
    "Index":  [(0.5399, 0.1629, -0.0403), (0.6794, 0.1919, -0.0360), (0.8031, 0.2095, -0.0081), (0.9286, 0.2270, 0.0248)],
    "Middle": [(0.5434, 0.0235, -0.0392), (0.7230, 0.0107, -0.0452), (0.8623, 0.0071, -0.0223), (1.0000, 0.0000, 0.0000)],
    "Ring":   [(0.5110, -0.0847, -0.0498), (0.6657, -0.1217, -0.0578), (0.7960, -0.1445, -0.0363), (0.9293, -0.1753, -0.0152)],
    "Pinky":  [(0.4662, -0.1891, -0.0403), (0.5815, -0.2252, -0.0256), (0.6557, -0.2482, -0.0051), (0.7495, -0.2804, 0.0239)],
}
# foot: the ball (toe joint) sits 0.68 of the way from the ankle to the toe tip, 1.6 cm above the sole
MH_BALL_FRACTION, MH_BALL_HEIGHT = 0.68, 0.0165
# clavicle head (sternal end) from the shoulder joint, in shoulder half-widths: in, a little down, forward
MH_CLAVICLE = (-0.84, -0.035, 0.32)
# jaw pivot (in front of the ear) and chin from the eyes' midpoint, in eye-to-chin lengths (MakeHuman 0.113 m)
MH_JAW_HEAD, MH_JAW_TAIL = (0.0, -0.353, -0.534), (0.0, -1.0, -0.013)
TWIST_AT = {"UpperArm": 0.5, "Forearm": 0.6, "Thigh": 0.5, "Shin": 0.6}


def hd_bone_list():
    """[(name, parent)] of the 45 bones the HD skeleton adds (parents may be core bones)."""
    out = []
    for s in SIDES:
        out.append((s + "Clavicle", "Chest"))
        out += [(s + "UpperArmTwist", s + "UpperArm"), (s + "ForearmTwist", s + "Forearm"),
                (s + "ThighTwist", s + "Thigh"), (s + "ShinTwist", s + "Shin")]
        for f in FINGERS:
            out += [(s + f + "1", s + "Hand"), (s + f + "2", s + f + "1"), (s + f + "3", s + f + "2")]
        out.append((s + "Toe", s + "Foot"))
    out += [("Jaw", "Head"), ("LEye", "Head"), ("REye", "Head")]
    return out


def _ss(a, b, x):
    t = np.clip((np.asarray(x, float) - a) / (b - a), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def _seg_t(P, a, b):
    ab = b - a
    return ((P - a) @ ab) / max(float(ab @ ab), 1e-12)


def _seg_dist(P, a, b):
    t = np.clip(_seg_t(P, a, b), 0, 1)
    return np.linalg.norm(P - (a + t[:, None] * (b - a)), axis=1)


# --------------------------------------------------------------------------------------------------------------
# joint placement
# --------------------------------------------------------------------------------------------------------------

def hand_frame(H, wrist, side_sign):
    """(u, v, w, length) of a hand from its vertices: u to the farthest (middle) fingertip, v across the four
    fingers towards the thumb (forward, +Z, for an arm hanging palm-in), w = u x v (mirrored for the left hand)."""
    d = np.linalg.norm(H - wrist, axis=1)
    far = H[d >= np.quantile(d, 0.995)].mean(0)
    u = far - wrist
    L = float(np.linalg.norm(u))
    u = u / L
    R = H - wrist
    Fn = R[(R @ u) > 0.65 * L]
    Fn = Fn - Fn.mean(0)
    Fn = Fn - np.outer(Fn @ u, u)
    v = np.linalg.svd(Fn, full_matrices=False)[2][0]
    v = v - u * (v @ u)
    v /= np.linalg.norm(v)
    if v[2] < 0:
        v = -v
    w = np.cross(u, v) * (1.0 if side_sign > 0 else -1.0)
    return u, v, w, L


def place_fingers(H, wrist, side_sign):
    """{finger: [4 points]} - MakeHuman's finger joints on this hand (before fitting)."""
    u, v, w, L = hand_frame(H, wrist, side_sign)
    return {f: [wrist + L * (c[0] * u + c[1] * v + c[2] * w) for c in MH_HAND[f]] for f in FINGERS}


def fit_fingers(H, chains, iters=3, radius_frac=0.6):
    """Pull each finger joint to the middle of the mesh's finger: hand vertices are assigned to their nearest
    finger segment; each joint moves (across its finger, not along it) to the centroid of the vertices around it.
    The thumb and finger roots stay put if too few vertices are found."""
    chains = {f: [np.array(p, float) for p in c] for f, c in chains.items()}
    for _ in range(iters):
        segs = [(f, k) for f in FINGERS for k in range(3)]
        D = np.stack([_seg_dist(H, chains[f][k], chains[f][k + 1]) for f, k in segs], 1)
        own = np.argmin(D, 1)
        for si, (f, k) in enumerate(segs):
            a, b = chains[f][k], chains[f][k + 1]
            seg_len = float(np.linalg.norm(b - a))
            m = (own == si) & (D[:, si] < radius_frac * max(seg_len, 0.012) + 0.01)
            if m.sum() < 8:
                continue
            for end, p in ((0, a), (1, b)):
                if k > 0 and end == 0:
                    continue                      # a shared joint is fitted once, as the end of the segment before
                near = H[m][np.abs(_seg_t(H[m], a, b) - end) < 0.35]
                if len(near) < 6:
                    continue
                axis = (b - a) / max(seg_len, 1e-9)
                c = near.mean(0)
                delta = (c - p) - axis * ((c - p) @ axis)
                if np.linalg.norm(delta) < 0.015:
                    chains[f][k + end] = p + delta
    return chains


def place_hd_joints(world, meshes, names):
    """World rest positions of the 45 new joints.
    world: {core bone: (3,)}; meshes: [(V (n,3), dense weights (n, len(names)), mesh name)] for one identity."""
    idx = {n: i for i, n in enumerate(names)}
    allV = np.concatenate([V for V, _, _ in meshes])
    allW = np.concatenate([W for _, W, _ in meshes])
    body = [(V, W) for V, W, nm in meshes if nm.endswith("_body") or nm == "body"] or [(allV, allW)]
    bV = np.concatenate([V for V, _ in body])
    bW = np.concatenate([W for _, W in body])
    out = {}
    for s in SIDES:
        sg = -1.0 if s == "L" else 1.0          # Arena / Sprite Forge convention: the left side is -X
        sh, el, wr = world[s + "UpperArm"], world[s + "Forearm"], world[s + "Hand"]
        hip, kn, an = world[s + "Thigh"], world[s + "Shin"], world[s + "Foot"]
        half = abs(sh[0]) or 0.2
        out[s + "Clavicle"] = np.array([sh[0] + sg * MH_CLAVICLE[0] * half,
                                        sh[1] + MH_CLAVICLE[1] * half, sh[2] + MH_CLAVICLE[2] * half])
        out[s + "UpperArmTwist"] = sh + TWIST_AT["UpperArm"] * (el - sh)
        out[s + "ForearmTwist"] = el + TWIST_AT["Forearm"] * (wr - el)
        out[s + "ThighTwist"] = hip + TWIST_AT["Thigh"] * (kn - hip)
        out[s + "ShinTwist"] = kn + TWIST_AT["Shin"] * (an - kn)
        H = bV[bW[:, idx[s + "Hand"]] > 0.3]
        chains = fit_fingers(H, place_fingers(H, wr, sg))
        palm = hand_frame(H, wr, sg)[2]                       # +w: the palm side (the thumb sits palmar)
        for f in FINGERS:
            for k in range(3):
                b = "%s%s%d" % (s, f, k + 1)
                out[b] = chains[f][k]
                d = chains[f][k + 1] - chains[f][k]
                ax = np.cross(d, palm)                         # rotating about d x palm turns the finger to the palm
                out["_flex_" + b] = ax / max(np.linalg.norm(ax), 1e-9)
        # toe: at the ball of the foot, measured on everything weighted to the foot (the boot's sole and toe cap)
        Fv = allV[allW[:, idx[s + "Foot"]] > 0.3]
        if len(Fv) < 20:
            Fv = bV[bW[:, idx[s + "Foot"]] > 0.3]
        tip_z, sole = float(Fv[:, 2].max()), float(Fv[:, 1].min())
        bz = an[2] + MH_BALL_FRACTION * (tip_z - an[2])
        near = Fv[np.abs(Fv[:, 2] - bz) < 0.02]
        bx = float(near[:, 0].mean()) if len(near) else float(an[0])
        out[s + "Toe"] = np.array([bx, sole + MH_BALL_HEIGHT + 0.012, bz])
        out["_flex_" + s + "Toe"] = np.array([-1.0, 0.0, 0.0])   # forward x up: positive = toe up (extension)
    # face: eyes at the eye meshes' centres (else MakeHuman's place from the head), jaw from the eyes
    eyes = [(V, nm) for V, _, nm in meshes if nm.endswith("_eyes") or nm == "eyes"]
    hd = world["Head"]
    if eyes:
        E = np.concatenate([V for V, _ in eyes])
        le, re = E[E[:, 0] < 0].mean(0), E[E[:, 0] > 0].mean(0)
    else:
        le, re = hd + np.array([-0.031, 0.047, 0.09]), hd + np.array([0.031, 0.047, 0.09])
    out["LEye"], out["REye"] = le, re
    mid = (le + re) / 2
    chin = _chin(bV, mid)
    scale = max(0.07, min(0.14, mid[1] - chin[1]))
    out["Jaw"] = mid + scale * np.array(MH_JAW_HEAD)
    out["_chin"] = chin
    return out


def _chin(bV, eye_mid):
    """the chin: the front-most point of the face midline 7-12 cm below the eyes"""
    m = (np.abs(bV[:, 0]) < 0.015) & (bV[:, 1] < eye_mid[1] - 0.07) & (bV[:, 1] > eye_mid[1] - 0.13)
    if m.sum() < 5:
        return eye_mid + np.array([0, -0.10, 0.03])
    P = bV[m]
    return P[np.argmax(P[:, 2])]


# --------------------------------------------------------------------------------------------------------------
# skin weights
# --------------------------------------------------------------------------------------------------------------

def split_weights(V, W, names, J, mesh_name=""):
    """Dense 18-bone weights W (n, len(names)) -> dense HD weights (n, len(names)+45) in hd order, each row
    still summing to 1.  J: world joint positions (core and new, incl. '_chin')."""
    hd = names + [b for b, _ in hd_bone_list()]
    ix = {n: i for i, n in enumerate(hd)}
    out = np.zeros((len(V), len(hd)))
    out[:, :len(names)] = W

    def move(src, dst, share):
        share = np.clip(share, 0, 1)
        m = out[:, ix[src]] * share
        out[:, ix[src]] -= m
        out[:, ix[dst]] += m

    eye_mesh = mesh_name.endswith("_eyes") or mesh_name == "eyes"
    for s in SIDES:
        sg = -1.0 if s == "L" else 1.0
        sh, el, wr = J[s + "UpperArm"], J[s + "Forearm"], J[s + "Hand"]
        hip, kn, an = J[s + "Thigh"], J[s + "Shin"], J[s + "Foot"]
        side = _ss(-0.01, 0.01, sg * V[:, 0])
        # clavicle: the top of the shoulder and the side of the chest towards it
        cl = J[s + "Clavicle"]
        reach = abs(sh[0] - cl[0])
        lat = _ss(abs(cl[0]) + 0.25 * reach, abs(cl[0]) + 0.75 * reach, sg * V[:, 0])
        high = _ss(sh[1] - 0.17, sh[1] - 0.06, V[:, 1])
        move("Chest", s + "Clavicle", side * lat * high * 0.8)
        t_ua = _seg_t(V, sh, el)
        move(s + "UpperArm", s + "Clavicle", side * 0.35 * (1 - _ss(0.0, 0.22, t_ua)) * high)
        # twist bones: the upper arm's and thigh's near the body, the forearm's and shin's near the hand / foot
        move(s + "UpperArm", s + "UpperArmTwist", side * 0.5 * (1 - _ss(0.15, 0.85, t_ua)))
        move(s + "Forearm", s + "ForearmTwist", side * _ss(0.15, 0.95, _seg_t(V, el, wr)))
        move(s + "Thigh", s + "ThighTwist", side * 0.5 * (1 - _ss(0.15, 0.85, _seg_t(V, hip, kn))))
        move(s + "Shin", s + "ShinTwist", side * 0.8 * _ss(0.3, 0.95, _seg_t(V, kn, an)))
        # toe: in front of the ball of the foot
        toe = J[s + "Toe"]
        move(s + "Foot", s + "Toe", side * _ss(toe[2] - 0.015, toe[2] + 0.02, V[:, 2]) * (1 - _ss(toe[1] + 0.05, toe[1] + 0.09, V[:, 1])))
        # fingers: nearest finger segment vs the palm (wrist to each knuckle), sharp inverse-distance blend
        hw = out[:, ix[s + "Hand"]]
        sel = np.where(hw > 1e-4)[0]
        if len(sel):
            P = V[sel]
            classes, D = [], []
            for f in FINGERS:
                for k in range(3):
                    a = J["%s%s%d" % (s, f, k + 1)]
                    b = J["%s%s%d" % (s, f, k + 2)] if k < 2 else a + 0.8 * (a - J["%s%s%d" % (s, f, k)])
                    classes.append("%s%s%d" % (s, f, k + 1))
                    D.append(_seg_dist(P, a, b))
            for f in FINGERS:
                classes.append(None)
                D.append(_seg_dist(P, wr, J["%s%s1" % (s, f)]))
            D = np.stack(D, 1) + 1e-4
            A = 1.0 / D ** 6
            A /= A.sum(1, keepdims=True)
            for ci, c in enumerate(classes):
                if c is None:
                    continue
                m = hw[sel] * A[:, ci]
                out[sel, ix[s + "Hand"]] -= m
                out[sel, ix[c]] += m
    # eyes: the eyeballs ride their own bones
    if eye_mesh:
        for s in SIDES:
            sg = -1.0 if s == "L" else 1.0
            move("Head", s + "Eye", _ss(-0.002, 0.002, sg * V[:, 0]))
    else:
        jaw, chin = J["Jaw"], J["_chin"]
        mouth = chin[1] + 0.030                 # the lips sit ~3 cm above the chin
        below = _ss(mouth + 0.012, mouth - 0.008, V[:, 1])
        front = _ss(jaw[2] - 0.005, jaw[2] + 0.03, V[:, 2])
        narrow = 1 - _ss(0.055, 0.075, np.abs(V[:, 0]))
        upper_neck = _ss(chin[1] - 0.04, chin[1] - 0.012, V[:, 1])
        move("Head", "Jaw", below * front * narrow * upper_neck)
    return out


def top4(Wd):
    """dense weights -> (joints (n,4) int, weights (n,4) float32), renormalised"""
    top = np.argsort(-Wd, axis=1)[:, :4]
    tw = np.take_along_axis(Wd, top, 1)
    tw[tw < 0.005] = 0
    tw /= np.maximum(tw.sum(1, keepdims=True), 1e-12)
    top = np.where(tw > 0, top, 0)
    return top, tw.astype(np.float32)


# --------------------------------------------------------------------------------------------------------------
# GLB upgrade
# --------------------------------------------------------------------------------------------------------------

def _write_acc(j, binc, i, arr):
    a = j["accessors"][i]
    bv = j["bufferViews"][a["bufferView"]]
    dt = SF._DT[a["componentType"]]
    n = SF._NCOMP[a["type"]]
    item = n * np.dtype(dt).itemsize
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = bv.get("byteStride", 0) or item
    data = np.ascontiguousarray(arr.astype(dt).reshape(a["count"], n))
    raw = data.view(np.uint8).reshape(a["count"], item)
    for r in range(a["count"]) if stride != item else ():
        binc[off + r * stride: off + r * stride + item] = raw[r].tobytes()
    if stride == item:
        binc[off: off + item * a["count"]] = raw.tobytes()


def _mesh_nodes(j, skin=0):
    for n in j["nodes"]:
        if "mesh" in n and n.get("skin", skin) == skin:
            yield n


def is_hd(j, skin=0):
    names = {j["nodes"][i]["name"] for i in j["skins"][skin]["joints"]}
    return all(b in names for b, _ in hd_bone_list())


def upgrade(j, binc, skin=0, log=print, fit_identity=None):
    """Add the HD bones to the GLB in (j, binc) in place.  Returns a report dict."""
    if is_hd(j, skin):
        return {"already_hd": True}
    sk = j["skins"][skin]
    names = [j["nodes"][i]["name"] for i in sk["joints"]]
    missing = [c for c in CORE if c not in names]
    if missing:
        raise ValueError("not an 18-bone Arena / Sprite Forge rig (missing %s)" % ", ".join(missing))
    world = SF._world_positions(j, skin)
    # every skinned mesh: positions and dense weights
    meshes = []
    for n in _mesh_nodes(j, skin):
        for pi, p in enumerate(j["meshes"][n["mesh"]]["primitives"]):
            at = p["attributes"]
            if "JOINTS_0" not in at:
                continue
            V = SF._acc(j, binc, at["POSITION"])
            Jt = SF._acc(j, binc, at["JOINTS_0"]).astype(int)
            Wt = SF._acc(j, binc, at["WEIGHTS_0"])
            Wd = np.zeros((len(V), len(names)))
            np.add.at(Wd, (np.repeat(np.arange(len(V)), 4), Jt.ravel()), Wt.ravel())
            meshes.append((n.get("name", ""), p, V, Wd))
    ident = fit_identity
    if ident is None:
        pre = sorted({nm.split("_")[0] for nm, _, _, _ in meshes if nm.endswith("_body")})
        ident = pre[0] if pre else ""
    fitm = [(V, Wd, nm) for nm, _, V, Wd in meshes
            if not ident or nm.startswith(ident + "_") and "_lod" not in nm] or [(V, Wd, nm) for nm, _, V, Wd in meshes]
    Jn = place_hd_joints(world, fitm, names)
    Jall = dict(world)
    Jall.update(Jn)
    # nodes: new joints with rest translations relative to their parent; the clavicle adopts the upper arm
    by_name = {n.get("name"): i for i, n in enumerate(j["nodes"]) if n.get("name")}
    par = SF._parents(j)
    new_idx = {}
    for b, parent in hd_bone_list():
        j["nodes"].append({"name": b, "translation": [0.0, 0.0, 0.0]})
        new_idx[b] = len(j["nodes"]) - 1
        by_name[b] = new_idx[b]
    for b, parent in hd_bone_list():
        pi = by_name[parent]
        j["nodes"][pi].setdefault("children", []).append(new_idx[b])
        j["nodes"][new_idx[b]]["translation"] = [float(x) for x in (Jall[b] - Jall[parent])]
    for s in SIDES:
        ua, ch, cl = by_name[s + "UpperArm"], by_name["Chest"], by_name[s + "Clavicle"]
        if par.get(ua) == ch:
            j["nodes"][ch]["children"].remove(ua)
            j["nodes"][cl].setdefault("children", []).append(ua)
            j["nodes"][ua]["translation"] = [float(x) for x in (Jall[s + "UpperArm"] - Jall[s + "Clavicle"])]
    hd_names = names + [b for b, _ in hd_bone_list()]
    sk["joints"] = sk["joints"] + [new_idx[b] for b, _ in hd_bone_list()]
    # inverse bind matrices: identity rotation, minus the world position (column-major)
    ibm = []
    for nm in hd_names:
        p = Jall[nm]
        m = np.eye(4)
        m[:3, 3] = -p
        ibm.append(m.T.ravel())
    ibm = np.array(ibm, np.float32)
    old = j["accessors"][sk["inverseBindMatrices"]]
    off = len(binc)
    binc.extend(b"\0" * ((4 - off % 4) % 4))
    off = len(binc)
    binc.extend(ibm.tobytes())
    j["bufferViews"].append({"buffer": 0, "byteOffset": off, "byteLength": ibm.nbytes})
    j["accessors"].append({"bufferView": len(j["bufferViews"]) - 1, "componentType": 5126, "count": len(hd_names),
                           "type": "MAT4"})
    sk["inverseBindMatrices"] = len(j["accessors"]) - 1
    j["buffers"][0]["byteLength"] = len(binc)
    _ = old
    # weights
    moved = {}
    for nm, p, V, Wd in meshes:
        Wh = split_weights(V, Wd, names, Jall, nm)
        top, tw = top4(Wh)
        _write_acc(j, binc, p["attributes"]["JOINTS_0"], top)
        _write_acc(j, binc, p["attributes"]["WEIGHTS_0"], tw)
        for bi in range(len(names), len(hd_names)):
            moved[hd_names[bi]] = moved.get(hd_names[bi], 0) + int((Wh[:, bi] > 0.05).sum())
    log("  hdskel: %d -> %d bones, fitted on '%s', %d skinned primitives" % (len(names), len(hd_names), ident, len(meshes)))
    flex = {k[6:]: [round(float(x), 5) for x in v] for k, v in Jn.items() if k.startswith("_flex_")}
    j.setdefault("extras", {})["arena_hd_skeleton"] = {"version": 1, "bones": len(hd_names), "flex_axes": flex,
                                                       "source": "sforge.hdskel (MakeHuman CC0 proportions)"}
    return {"bones": len(hd_names), "identity": ident, "flex_axes": flex,
            "joints": {k: [float(x) for x in v] for k, v in Jn.items() if not k.startswith("_")},
            "verts_per_bone": moved}


def upgrade_glb(src, dst=None, log=print):
    j, binc = SF.read_glb(src)
    rep = upgrade(j, binc, log=log)
    if not rep.get("already_hd"):
        SF.write_glb(dst or src, j, binc)
    return rep


# --------------------------------------------------------------------------------------------------------------
# driving the new bones (reference model; Arena FC's SoccerClipRig.DriveHdBones is the runtime port)
# --------------------------------------------------------------------------------------------------------------

def finger_curl(speed, grip=0.0):
    """degrees of flexion (knuckle, middle, tip joint) of the four fingers and the thumb: a relaxed, slightly
    curled hand at rest, a loose fist at sprint pace, `grip` 0..1 closes it fully (a keeper's catch is the
    opposite: negative grip spreads it)."""
    pace = float(np.clip((speed - 2.0) / 5.0, 0, 1))
    k = 1.0 + 0.8 * pace + grip
    fingers = (18 * k, 28 * k, 14 * k)
    thumb = (8 * k, 12 * k, 10 * k)
    return fingers, thumb


def toe_bend(foot_pitch_deg):
    """toe extension (deg, toe up relative to the foot) that keeps the toe flat while the heel lifts: a foot
    pitched toe-down by p degrees bends the toe up by p, up to 50 (a sprinter's push-off reaches ~45-55)."""
    return float(np.clip(foot_pitch_deg, 0.0, 50.0))


def twist_share():
    """fraction of the child's roll each twist bone takes (forearm: of the hand; upper arm / thigh: counter-roll
    of their own; shin: of the foot)"""
    return {"ForearmTwist": 0.5, "UpperArmTwist": -0.5, "ThighTwist": -0.5, "ShinTwist": 0.4}


def clavicle_lift(arm_raise_deg):
    """clavicle elevation (deg) for an upper arm raised `arm_raise_deg` from hanging: none below 60, then a third
    of the rest (the scapulohumeral rhythm, simplified), up to 25"""
    return float(np.clip((arm_raise_deg - 60.0) / 3.0, 0.0, 25.0))
