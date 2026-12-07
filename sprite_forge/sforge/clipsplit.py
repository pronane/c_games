"""Clips as their own file (#557): one animation library shared by the desktop and web player models.

A squad GLB carried its 515 clips inside the model: 7.4 of the web file's 24.2 MB, so every new move pushed the
web budget.  `split` separates a full GLB into

  <model>.glb   meshes, skins, materials, images - no animations
  <clips>.glb   the skeleton only (the joints, their ancestors and the skin, no meshes) and every clip, with
                keys thinned to what linear playback needs (rotation within `rot_tol_deg`, translation and scale
                within `pos_tol_m`) and rotations stored as normalised 16-bit integers (core glTF 2.0: a rotation
                sampler output may be SHORT normalised; translation stays float)

Both files keep the same node names, so a player's scene and the clips' scene put Skeleton3D at the same path
and the clips' tracks drive any player model of the squad (Arena FC: SoccerClipRig.AttachClips).

`join(model, clips, out)` puts them back together (tailor.replace_parts clips_from) for tools that still want one
file, and `editing(model, clips)` is a context manager for the clip-adding tools: they edit a joined copy, and the
copy is split again on exit.  A clip whose rotations are already 16-bit has been thinned before and goes through
untouched, so editing never stacks one thinning on another.
"""
from __future__ import annotations

import contextlib
import json
import os
import shutil
import struct
import tempfile

import numpy as np

from .glbpack import _acc_bytes, read_glb

ROT_TOL_DEG = 0.1          # ~1.7 mm at the toes of a 1 m chain
POS_TOL_M = 0.0005
SHORT = 5122


def _write(path, j, out):
    while len(out) % 4:
        out.append(0)
    j["buffers"] = [{"byteLength": len(out)}]
    js = json.dumps(j, separators=(",", ":")).encode()
    while len(js) % 4:
        js += b" "
    data = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(out)) + struct.pack("<II", len(js), 0x4E4F534A) + js + \
        struct.pack("<II", len(out), 0x004E4942) + bytes(out)
    with open(path, "wb") as f:
        f.write(data)
    return len(data)


def read_values(j, buf, k):
    """An accessor as float32 (normalised integers mapped to -1..1 / 0..1, as glTF defines them)."""
    a = j["accessors"][k]
    n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
    dt = {5126: np.float32, 5122: np.int16, 5123: np.uint16, 5120: np.int8, 5121: np.uint8, 5125: np.uint32}[a["componentType"]]
    v = np.frombuffer(_acc_bytes(j, buf, k), dt).reshape(-1, n).astype(np.float64)
    if a.get("normalized"):
        v = np.maximum(v / np.iinfo(dt).max, -1.0) if np.issubdtype(dt, np.signedinteger) else v / np.iinfo(dt).max
    return v


def _nlerp_error_deg(t, q, keep):
    kt, kq = t[keep], q[keep]
    idx = np.clip(np.searchsorted(kt, t, side="right") - 1, 0, len(kt) - 2)
    a = ((t - kt[idx]) / np.maximum(kt[idx + 1] - kt[idx], 1e-12))[:, None]
    q0, q1 = kq[idx], kq[idx + 1]
    q1 = np.where(((q0 * q1).sum(1) < 0)[:, None], -q1, q1)
    r = q0 * (1 - a) + q1 * a
    r /= np.maximum(np.linalg.norm(r, axis=1, keepdims=True), 1e-12)
    d = np.clip(np.abs((r * q).sum(1)), 0, 1)
    return np.degrees(2 * np.arccos(d))


def _lerp_error(t, v, keep):
    kt = t[keep]
    return np.max(np.abs(np.stack([np.interp(t, kt, v[keep][:, c]) for c in range(v.shape[1])], 1) - v), 1)


def thin(t, v, rotation, rot_tol_deg=ROT_TOL_DEG, pos_tol_m=POS_TOL_M):
    """Keys needed so linear playback stays within tolerance of every original key (greedy: start from the end
    keys, add the worst-fitting key until none is out of tolerance).  -> boolean mask."""
    keep = np.zeros(len(t), bool)
    keep[[0, -1]] = True
    if len(t) <= 2:
        return np.ones(len(t), bool)
    if rotation:
        q = v / np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-12)
    while True:
        e = _nlerp_error_deg(t, q, keep) if rotation else _lerp_error(t, v, keep)
        i = int(e.argmax())
        if e[i] <= (rot_tol_deg if rotation else pos_tol_m):
            break
        keep[i] = True
    if keep.sum() == 2 and not rotation and np.allclose(v[0], v[-1]):
        pass
    return keep


def _skeleton_nodes(j):
    """Joint nodes of every skin, their ancestors, and the skins' skeleton roots."""
    parent = {}
    for i, nd in enumerate(j["nodes"]):
        for c in nd.get("children", []):
            parent[c] = i
    keep = set()
    for sk in j.get("skins", []):
        for k in sk["joints"] + ([sk["skeleton"]] if "skeleton" in sk else []):
            while k is not None and k not in keep:
                keep.add(k)
                k = parent.get(k)
    for an in j.get("animations", []):                 # nodes a clip animates that are not joints (rare)
        for c in an["channels"]:
            k = c["target"].get("node")
            while k is not None and k not in keep:
                keep.add(k)
                k = parent.get(k)
    return sorted(keep)


def clips_glb(src, out_path, rot_tol_deg=ROT_TOL_DEG, pos_tol_m=POS_TOL_M, quantize=True, log=None):
    """The clips file of a full GLB.  -> report dict."""
    j, buf = read_glb(src)
    keep = _skeleton_nodes(j)
    rm = {o: k for k, o in enumerate(keep)}
    nodes = []
    for o in keep:
        nd = {k: v for k, v in j["nodes"][o].items() if k not in ("mesh", "skin", "children", "weights")}
        ch = [rm[c] for c in j["nodes"][o].get("children", []) if c in rm]
        if ch:
            nd["children"] = ch
        nodes.append(nd)
    out = bytearray()
    accs, views = [], []

    def add(arr, comp, typ, normalized=False, minmax=False):
        data = np.ascontiguousarray(arr).tobytes()
        while len(out) % 4:
            out.append(0)
        views.append({"buffer": 0, "byteOffset": len(out), "byteLength": len(data)})
        out.extend(data)
        a = {"bufferView": len(views) - 1, "componentType": comp, "count": int(arr.shape[0]), "type": typ}
        if normalized:
            a["normalized"] = True
        if minmax:
            a["min"] = [float(x) for x in np.atleast_1d(arr.min(0))]
            a["max"] = [float(x) for x in np.atleast_1d(arr.max(0))]
        accs.append(a)
        return len(accs) - 1
    skins = []
    for sk in j.get("skins", []):
        s2 = {"joints": [rm[k] for k in sk["joints"]]}
        if "skeleton" in sk:
            s2["skeleton"] = rm[sk["skeleton"]]
        if "inverseBindMatrices" in sk:
            s2["inverseBindMatrices"] = add(read_values(j, buf, sk["inverseBindMatrices"]).astype(np.float32), 5126, "MAT4")
        if "name" in sk:
            s2["name"] = sk["name"]
        skins.append(s2)
    keys0 = keys1 = 0
    anims = []
    inputs = {}

    def time_acc(t):
        key = t.tobytes()
        if key not in inputs:
            inputs[key] = add(t.astype(np.float32)[:, None], 5126, "SCALAR", minmax=True)
        return inputs[key]
    for an in j.get("animations", []):
        rot_q = [an["samplers"][c["sampler"]] for c in an["channels"] if c["target"]["path"] == "rotation"]
        already = rot_q and all(j["accessors"][s["output"]]["componentType"] == SHORT for s in rot_q)
        sm, ch = [], []
        for c in an["channels"]:
            node = c["target"].get("node")
            if node not in rm:
                continue
            s = an["samplers"][c["sampler"]]
            path = c["target"]["path"]
            t = read_values(j, buf, s["input"])[:, 0]
            v = read_values(j, buf, s["output"])
            interp = s.get("interpolation", "LINEAR")
            keys0 += len(t)
            if not already and interp == "LINEAR":
                m = thin(t, v, path == "rotation", rot_tol_deg, pos_tol_m)
                t, v = t[m], v[m]
            keys1 += len(t)
            if path == "rotation" and already:              # thinned before: its 16-bit keys as they are
                raw = np.frombuffer(_acc_bytes(j, buf, s["output"]), np.int16).reshape(-1, 4)
                o = add(raw.copy(), SHORT, "VEC4", normalized=True)
            elif path == "rotation" and quantize:
                q = v / np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-12)
                o = add(np.round(q * 32767).astype(np.int16), SHORT, "VEC4", normalized=True)
            else:
                o = add(v.astype(np.float32), 5126, {1: "SCALAR", 3: "VEC3", 4: "VEC4"}[v.shape[1]])
            sm.append({"input": time_acc(t), "output": o, "interpolation": interp})
            ch.append({"sampler": len(sm) - 1, "target": {"node": rm[node], "path": path}})
        if ch:
            anims.append({"name": an.get("name", "anim"), "channels": ch, "samplers": sm})
    scenes = []
    for sc in j.get("scenes", [{"nodes": []}]):
        roots = [rm[n] for n in sc.get("nodes", []) if n in rm]
        scenes.append(dict({k: v for k, v in sc.items() if k != "nodes"}, nodes=roots))
    jo = {"asset": dict(j["asset"]), "scene": j.get("scene", 0), "scenes": scenes, "nodes": nodes, "skins": skins,
          "animations": anims, "accessors": accs, "bufferViews": views}
    jo["asset"]["extras"] = {"clips_only": True, "issue": 557, "source": os.path.basename(src),
                             "keys": {"rotation_tol_deg": rot_tol_deg, "position_tol_m": pos_tol_m,
                                      "rotation": "SHORT normalised" if quantize else "float"}}
    size = _write(out_path, jo, out)
    rep = {"clips": len(anims), "keys_before": keys0, "keys_after": keys1, "bytes": size}
    if log:
        log("clips: %d clips, keys %d -> %d (%.0f%%), %.1f MB" % (len(anims), keys0, keys1, 100 * keys1 / max(keys0, 1), size / 1e6))
    return rep


def model_glb(src, out_path):
    """A full GLB without its animations (buffers pruned)."""
    from .lookbuild import dedupe_and_prune, patch_glb
    patch_glb(src, lambda j: j.pop("animations", None), out=out_path)
    dedupe_and_prune(out_path)
    return os.path.getsize(out_path)


def split(full, model_out, clips_out, log=None, **kw):
    """full GLB -> model file + clips file (either path may equal `full`)."""
    with tempfile.TemporaryDirectory() as td:
        src = os.path.join(td, "full.glb")
        shutil.copy(full, src)
        rep = clips_glb(src, clips_out, log=log, **kw)
        rep["model_bytes"] = model_glb(src, model_out)
    return rep


def join(model, clips, out):
    """model + clips -> one GLB (the clips matched to the model's nodes by name)."""
    from .tailor import replace_parts
    return replace_parts(model, out, {}, clips_from=clips)


def has_clips(path):
    j, _ = read_glb(path)
    return bool(j.get("animations"))


@contextlib.contextmanager
def editing(model, clips, log=None):
    """Yield the path of a joined GLB; on a clean exit, split it back into `model` and `clips`."""
    with tempfile.TemporaryDirectory() as td:
        full = os.path.join(td, "joined.glb")
        if os.path.isfile(clips):
            join(model, clips, full)
        else:                                          # first split: the model still carries its clips
            shutil.copy(model, full)
        yield full
        split(full, model, clips, log=log)
