"""Refit squad identities to the shared skeleton (Arena FC owner report, 7 Dec 2026).

A squad GLB carries many identities (v0_body, v0_jersey ... v11_body ...) skinned to ONE skeleton.  Bodies made at
other heights or proportions (sforge.synthpeople athletes are 1.70-1.92 m; the skeleton is ~1.77 m) end up with
their shoulders, elbows, neck and knees away from the joints that bend them, so animated limbs stretch and kink:
"arms unusually long or awkward when running".

`joint_rings(P, J, W, ...)` finds where a body actually bends: the centroid of the vertices shared by a bone and its
parent (both weights > 0.25).  `refit(...)` moves every vertex of an identity, using its own skin weights, so that
those rings land on a reference identity's rings: a vertex on bone b moves by the head ring's correction, blended
towards the child ring's correction along the bone (segments stretch or shrink smoothly).  Feet stay grounded.
Runtime height variety is untouched: games scale the whole player (Arena FC: CharacterSpec.Height).

    python3 -m sforge.refit SQUAD.glb OUT.glb --reference v0 [--only v9,v11] [--min-cm 3]
"""
from __future__ import annotations

import argparse
import json
import re

import numpy as np

from .glbpack import read_glb
from .clipsplit import _write, read_values

RING_W = .25
# face bones (sforge.hdskel: the jaw and the eyes) move with the head: their "ring" - the vertices they share with
# the head, the mouth line and the eyelids - is a feature of each face, not a joint to line up with another face's.
# Fitting it sheared a new face's jaw against its upper face: a crease through the mouth and a misshapen chin
# (owner, 19 Dec: "the mouth and chin is terrible")
FACE_BONES = ("Jaw", "LEye", "REye")


def _skeleton(j):
    names = [n.get("name", "") for n in j["nodes"]]
    skin = j["skins"][0]
    joints = [names[i] for i in skin["joints"]]
    parent = {}
    for i, n in enumerate(j["nodes"]):
        for c in n.get("children", []):
            parent[names[c]] = names[i]
    par = [joints.index(parent[b]) if parent.get(b) in joints else -1 for b in joints]
    children = {k: [c for c in range(len(joints)) if par[c] == k] for k in range(len(joints))}
    return joints, par, children


def _attr(j, buf, prim):
    a = prim["attributes"]
    P = read_values(j, buf, a["POSITION"]).astype(np.float64)
    J = read_values(j, buf, a["JOINTS_0"]).astype(int)
    W = read_values(j, buf, a["WEIGHTS_0"]).astype(np.float64)
    if W.max() > 1.5:
        W /= 255.0 if W.max() <= 255 else 65535.0
    return P, J, W


def joint_rings(P, J, W, par):
    """bone index -> centroid of the vertices it shares with its parent (where the body bends at that joint)."""
    rings = {}
    for b, p in enumerate(par):
        if p < 0:
            continue
        wb = (W * (J == b)).sum(1)
        wp = (W * (J == p)).sum(1)
        m = (wb > RING_W) & (wp > RING_W)
        if m.sum() >= 6:
            rings[b] = P[m].mean(0)
    return rings


def _bone_corrections(rings, ref, par, children):
    """per bone: (head point, head correction, tail point, tail correction) in the identity's space."""
    nb = len(par)
    d = {b: ref[b] - rings[b] for b in rings if b in ref}
    out = {}
    for b in range(nb):
        if b in d:
            head, dh = rings[b], d[b]
        elif par[b] < 0:                           # root (hips): the mean of its child joints' corrections
            kids = [c for c in children[b] if c in d]
            head = np.mean([rings[c] for c in kids], 0) if kids else np.zeros(3)
            dh = np.mean([d[c] for c in kids], 0) if kids else np.zeros(3)
        else:
            head, dh = None, None
        kids = [c for c in children[b] if c in d]
        if len(kids) == 1:
            tail, dt = rings[kids[0]], d[kids[0]]
        else:
            tail, dt = None, None
        out[b] = (head, dh, tail, dt)
    # bones with no ring of their own (face, a bone without a usable ring) follow their parent's tail/head
    for b in range(nb):
        if out[b][1] is None:
            p = par[b]
            while p >= 0 and out[p][1] is None:
                p = par[p]
            ph = out[p] if p >= 0 else (np.zeros(3), np.zeros(3), None, None)
            dd = ph[3] if ph[3] is not None else ph[1]
            out[b] = (None, dd, None, None)
    return out


def _displace(P, J, W, corr):
    D = np.zeros_like(P)
    for b, (head, dh, tail, dt) in corr.items():
        w = (W * (J == b)).sum(1)
        m = w > 0
        if not m.any():
            continue
        if head is not None and tail is not None:
            seg = tail - head
            L2 = float(seg @ seg)
            t = np.clip(((P[m] - head) @ seg) / max(L2, 1e-9), 0.0, 1.0)[:, None]
            v = dh[None] + t * (dt - dh)[None]
        else:
            v = np.broadcast_to(dh, (int(m.sum()), 3))
        D[m] += w[m, None] * v
    return D


def identity_prefixes(j):
    out = []
    for n in j["nodes"]:
        m = re.match(r"^(v\d+)_body$", n.get("name", ""))
        if m and "mesh" in n:
            out.append(m.group(1))
    return out


def core_map(joints, par, core):
    """joint index -> its nearest ancestor (or itself) named in `core`; -1 when none.  Lets the bend points of
    an HD skeleton (sforge.hdskel: fingers, twists, clavicles ...) be measured as the core skeleton's."""
    out = []
    for i in range(len(joints)):
        k = i
        while k >= 0 and joints[k] not in core:
            k = par[k]
        out.append(k)
    return np.array(out, int)


def measure(j, buf, core=None):
    """prefix -> (rings, par) for every identity body.  core: only these joints, the others' weights counted
    as their nearest core ancestor's (an HD skeleton's rings measured on its core bones)."""
    joints, par, children = _skeleton(j)
    cmap = None
    if core:
        cmap = core_map(joints, par, set(core))
        mpar = [int(cmap[par[i]]) if par[i] >= 0 else -1 for i in range(len(joints))]
        mpar = [p if joints[i] in core else -1 for i, p in enumerate(mpar)]
    res = {}
    for n in j["nodes"]:
        m = re.match(r"^(v\d+)_body$", n.get("name", ""))
        if m and "mesh" in n:
            P, J, W = _attr(j, buf, j["meshes"][n["mesh"]]["primitives"][0])
            if cmap is not None:
                res[m.group(1)] = joint_rings(P, cmap[J], W, mpar)
            else:
                res[m.group(1)] = joint_rings(P, J, W, par)
    return res, joints, par, children


def offsets_cm(rings, ref):
    return {b: float(np.linalg.norm(rings[b] - ref[b])) * 100 for b in rings if b in ref}


def refit(src, out_path, reference="v0", only=None, min_cm=3.0, log=print):
    j, buf = read_glb(src)
    buf = bytearray(buf)
    rings, joints, par, children = measure(j, bytes(buf))
    face = {i for i, n in enumerate(joints) if n in FACE_BONES}
    rings = {pre: {b: v for b, v in r.items() if b not in face} for pre, r in rings.items()}
    ref = rings[reference]
    report = {}
    for prefix, r in rings.items():
        if prefix == reference or (only and prefix not in only):
            continue
        worst = max(offsets_cm(r, ref).values() or [0])
        if worst < min_cm:
            continue
        corr = _bone_corrections(r, ref, par, children)
        nmesh = 0
        for n in j["nodes"]:
            nm = n.get("name", "")
            if not (nm.startswith(prefix + "_") and "mesh" in n and "skin" in n):
                continue
            for prim in j["meshes"][n["mesh"]]["primitives"]:
                P, J, W = _attr(j, bytes(buf), prim)
                Q = (P + _displace(P, J, W, corr)).astype("<f4")
                acc = j["accessors"][prim["attributes"]["POSITION"]]
                bv = j["bufferViews"][acc["bufferView"]]
                if acc["componentType"] != 5126 or bv.get("byteStride", 12) != 12:
                    raise ValueError("refit: %s positions are not tightly packed float32" % nm)
                o = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
                buf[o:o + Q.nbytes] = Q.tobytes()
                acc["min"] = [float(x) for x in Q.min(0)]
                acc["max"] = [float(x) for x in Q.max(0)]
                nmesh += 1
        j2, b2 = j, bytes(buf)
        after = joint_rings(*_attr(j2, b2, [n for n in j2["nodes"] if n.get("name") == prefix + "_body"]
                                   and j2["meshes"][[n for n in j2["nodes"] if n.get("name") == prefix + "_body"][0]["mesh"]]["primitives"][0]), par)
        worst_after = max(offsets_cm({b: v for b, v in after.items() if b not in face}, ref).values() or [0])
        report[prefix] = {"meshes": nmesh, "worst_joint_off_cm_before": round(worst, 1),
                          "worst_joint_off_cm_after": round(worst_after, 1)}
        if log:
            log("refit %s: %d meshes, worst joint %.1f -> %.1f cm off %s's" % (prefix, nmesh, worst, worst_after, reference))
    size = _write(out_path, j, buf)
    return report, size


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src"); ap.add_argument("out")
    ap.add_argument("--reference", default="v0")
    ap.add_argument("--only", default="")
    ap.add_argument("--min-cm", type=float, default=3.0)
    a = ap.parse_args()
    rep, size = refit(a.src, a.out, a.reference, set(filter(None, a.only.split(","))) or None, a.min_cm)
    print(json.dumps(rep, indent=1), size)


if __name__ == "__main__":
    main()
