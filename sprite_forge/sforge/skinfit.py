"""Fit a skin's limb joints to where its mesh actually bends.

A body skinned onto someone else's skeleton keeps that skeleton's joint positions in its bind pose, while its
vertex weights follow its own anatomy.  Arena FC's MakeHuman squad (Tools/build_soccer_player.py) was skinned onto
Arena's 18-bone skeleton that way, and every limb joint sat 5-11 cm above the mesh's own: the elbow 6 cm up the
upper arm, the wrist 9 cm up the forearm, the knee 6 cm up the thigh, the hip 10 cm up.  Bent, the mesh pivoted in
the wrong place - a forearm that came away from the upper arm and seemed to grow out of the chest, a forearm
longer than the upper arm (owner review, 12 Dec 2026).

The mesh's own joint is where its skin weights hand over from one bone to the next: the centre of the ring of
vertices weighted to both.  `ring_centres` measures it; `refit` moves the bind joints there (node rest
translations and inverse bind matrices together, so the rest pose - and so every vertex at rest - is unchanged);
`rest_offsets` / `set_rest_offsets` carry the same skeleton to an animation-only GLB.  Rotations are untouched,
so rotation clips play on the fitted skeleton as they are.

Only bind poses whose joints carry no rotation (identity bind rotations) are handled; that is checked.
"""
from __future__ import annotations

import json
import struct

import numpy as np

LIMB_JOINTS = ("LUpperArm", "LForearm", "LHand", "RUpperArm", "RForearm", "RHand",
               "LThigh", "LShin", "LFoot", "RThigh", "RShin", "RFoot")
CHAIN_ROOTS = ("UpperArm", "Thigh")
_NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
_DT = {5126: np.float32, 5123: np.uint16, 5121: np.uint8, 5125: np.uint32, 5122: np.int16, 5120: np.int8}


def read_glb(path):
    d = open(path, "rb").read()
    if d[:4] != b"glTF":
        raise ValueError("not a GLB: " + path)
    jl = struct.unpack("<I", d[12:16])[0]
    j = json.loads(d[20:20 + jl])
    rest = d[20 + jl:]
    binc = bytearray(rest[8:8 + struct.unpack("<I", rest[:4])[0]]) if len(rest) >= 8 else bytearray()
    return j, binc


def write_glb(path, j, binc):
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * ((4 - len(js) % 4) % 4)
    binc = bytes(binc) + b"\0" * ((4 - len(binc) % 4) % 4)
    total = 12 + 8 + len(js) + (8 + len(binc) if binc else 0)
    out = struct.pack("<III", 0x46546C67, 2, total) + struct.pack("<II", len(js), 0x4E4F534A) + js
    if binc:
        out += struct.pack("<II", len(binc), 0x004E4942) + binc
    open(path, "wb").write(out)


def _acc(j, binc, i):
    a = j["accessors"][i]
    bv = j["bufferViews"][a["bufferView"]]
    n, dt = _NCOMP[a["type"]], _DT[a["componentType"]]
    item = n * np.dtype(dt).itemsize
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = bv.get("byteStride", 0) or item
    raw = np.frombuffer(bytes(binc[off:off + stride * (a["count"] - 1) + item]), np.uint8)
    rows = np.lib.stride_tricks.as_strided(raw, (a["count"], item), (stride, 1)).copy()
    v = rows.view(dt).reshape(a["count"], n).astype(np.float64)
    if a.get("normalized") and dt != np.float32:
        v /= float(np.iinfo(dt).max)
    return v


def _parents(j):
    par = {}
    for i, n in enumerate(j["nodes"]):
        for c in n.get("children", []):
            par[c] = i
    return par


def _world_positions(j, skin=0):
    """Bind-pose world position of each joint (from the inverse bind matrices are not needed: the node chain)."""
    par = _parents(j)
    nodes = j["nodes"]
    out = {}
    for ji in j["skins"][skin]["joints"]:
        p, i = np.zeros(3), ji
        while i is not None:
            n = nodes[i]
            if n.get("rotation") and not np.allclose(n["rotation"], [0, 0, 0, 1], atol=1e-5):
                raise ValueError("skinfit handles identity-rotation skeletons only (%s)" % n.get("name"))
            if n.get("scale") and not np.allclose(n["scale"], [1, 1, 1], atol=1e-6):
                raise ValueError("skinfit handles unscaled skeletons only (%s)" % n.get("name"))
            p = p + np.array(n.get("translation", [0, 0, 0]), float)
            i = par.get(i)
        out[nodes[ji]["name"]] = p
    return out


def ring_centres(j, binc, mesh_node_name, joints=LIMB_JOINTS, min_w=0.2, skin=0, symmetric=True, keep_z=True):
    """Where `mesh_node_name`'s skin hands each joint over from its parent: the weight-averaged centre of the
    vertices weighted at least `min_w` to both.  symmetric: L/R mirrored to their mean.  keep_z: keep each
    joint's front-back position (the clips were authored with it).  -> {joint: xyz}"""
    nodes = j["nodes"]
    sk = j["skins"][skin]
    names = [nodes[i]["name"] for i in sk["joints"]]
    par = _parents(j)
    world = _world_positions(j, skin)
    node = next(n for n in nodes if n.get("name") == mesh_node_name)
    at = j["meshes"][node["mesh"]]["primitives"][0]["attributes"]
    P = _acc(j, binc, at["POSITION"])
    J = _acc(j, binc, at["JOINTS_0"]).astype(int)
    W = _acc(j, binc, at["WEIGHTS_0"])
    out = {}
    for b in joints:
        pi = par.get(sk["joints"][names.index(b)])
        pname = nodes[pi]["name"] if pi is not None else None
        if pname not in names:
            continue
        wp = (W * (J == names.index(pname))).sum(1)
        wc = (W * (J == names.index(b))).sum(1)
        m = np.minimum(wp, wc)
        ring = (wp >= min_w) & (wc >= min_w)
        if ring.sum() < 8:
            continue
        c = (P[ring] * m[ring, None]).sum(0) / m[ring].sum()
        if keep_z:
            c[2] = world[b][2]
        out[b] = c
    # a chain's first joint (shoulder, hip) hands over to the trunk on a slanting ring - the armpit, the groin - whose
    # centre sits towards the midline: keep its side-to-side position, take only its height
    for b in list(out):
        if b[1:] in CHAIN_ROOTS:
            out[b][0] = world[b][0]
    if symmetric:
        for b in list(out):
            if b.startswith("L") and "R" + b[1:] in out:
                l, r = out[b], out["R" + b[1:]]
                x, y, z = (abs(l[0]) + abs(r[0])) / 2, (l[1] + r[1]) / 2, (l[2] + r[2]) / 2
                out[b] = np.array([np.sign(l[0]) * x, y, z])
                out["R" + b[1:]] = np.array([np.sign(r[0]) * x, y, z])
    return out


def refit(j, binc, centres, skin=0):
    """Move the bind joints in `centres` (world xyz) and keep every other joint where it is: node rest
    translations are re-derived from the joints' world positions and the skin's inverse bind matrices rewritten.
    -> {joint: moved by (m)}"""
    nodes = j["nodes"]
    sk = j["skins"][skin]
    par = _parents(j)
    world = _world_positions(j, skin)
    new = dict(world)
    for b, c in centres.items():
        new[b] = np.asarray(c, float)
    joint_ids = {nodes[i]["name"]: i for i in sk["joints"]}
    for b, i in joint_ids.items():
        pi = par.get(i)
        parent_world = np.zeros(3)
        if pi is not None:
            pn = nodes[pi]["name"]
            parent_world = new[pn] if pn in new else _world_positions_any(j, pi)
        nodes[i]["translation"] = [round(float(v), 6) for v in (new[b] - parent_world)]
    # inverse bind matrices: translation by -world (identity rotation), column-major float32
    a = j["accessors"][sk["inverseBindMatrices"]]
    bv = j["bufferViews"][a["bufferView"]]
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    ibm = np.frombuffer(bytes(binc[off:off + 64 * a["count"]]), np.float32).reshape(-1, 4, 4).copy()
    for k, i in enumerate(sk["joints"]):
        m = np.eye(4, dtype=np.float32)
        m[3, :3] = -new[nodes[i]["name"]]          # column-major: translation in the 4th column = row 3 here
        ibm[k] = m
    binc[off:off + 64 * a["count"]] = ibm.astype(np.float32).tobytes()
    return {b: float(np.linalg.norm(new[b] - world[b])) for b in centres}


def _world_positions_any(j, i):
    par = _parents(j)
    p = np.zeros(3)
    while i is not None:
        p = p + np.array(j["nodes"][i].get("translation", [0, 0, 0]), float)
        i = par.get(i)
    return p


def rest_offsets(j, joints=None):
    """{joint: node rest translation} for the named nodes (all named nodes when joints is None)."""
    return {n["name"]: list(n.get("translation", [0, 0, 0])) for n in j["nodes"]
            if n.get("name") and (joints is None or n["name"] in joints)}


def world_rest(j):
    """{named node: rest world position} through the node chain (translations only, as this module assumes)."""
    par = _parents(j)
    out = {}
    for i, n in enumerate(j["nodes"]):
        if not n.get("name"):
            continue
        p, k = np.zeros(3), i
        while k is not None:
            p = p + np.array(j["nodes"][k].get("translation", [0, 0, 0]), float)
            k = par.get(k)
        out[n["name"]] = p
    return out


def offsets_matching(j, world):
    """Rest translations that put j's named nodes at these world positions under j's OWN hierarchy - for carrying
    a skeleton to a GLB whose hierarchy differs (an HD player, sforge.hdskel, has a clavicle between the chest and
    the upper arm; the clips file does not).  Only nodes named in `world` whose parent is too (or the root)."""
    par = _parents(j)
    out = {}
    for i, n in enumerate(j["nodes"]):
        nm = n.get("name")
        if nm not in world:
            continue
        pi = par.get(i)
        if pi is None:
            out[nm] = [float(x) for x in world[nm]]
        elif j["nodes"][pi].get("name") in world:
            out[nm] = [float(x) for x in (np.asarray(world[nm]) - np.asarray(world[j["nodes"][pi]["name"]]))]
    return out


def set_rest_offsets(j, offsets):
    """Give an animation GLB's skeleton nodes these rest translations (rotation clips are unaffected; a
    translation channel on one of these joints would fight it, so that is refused).  -> nodes changed"""
    names = {i: n.get("name") for i, n in enumerate(j["nodes"])}
    for a in j.get("animations", []):
        for ch in a["channels"]:
            if ch["target"]["path"] == "translation" and names.get(ch["target"].get("node")) in offsets \
                    and names.get(ch["target"].get("node")) not in ("Hips",):
                raise ValueError("%s has a translation channel on %s" % (a.get("name"), names[ch["target"]["node"]]))
    n = 0
    for nd in j["nodes"]:
        if nd.get("name") in offsets and list(nd.get("translation", [0, 0, 0])) != list(offsets[nd["name"]]):
            nd["translation"] = list(offsets[nd["name"]])
            n += 1
    return n
