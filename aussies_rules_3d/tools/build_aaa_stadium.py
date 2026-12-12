#!/usr/bin/env python3
"""Bake photogrammetry-grade PBR surfaces into the AFL stadium GLB (#691 stadium half, v13).

The Blender-built stadium ships with 15 flat-colour materials and no textures.  This tool
synthesises tileable venue materials with sforge.venuescan (concrete, moulded seat shells,
corrugated roof cladding, painted box steel, park turf), box-projects world-scale UVs onto
every primitive that uses one of those materials, and embeds albedo / normal / ORM sheets.
Albedo sheets are neutral (tint-only), so each material's existing baseColorFactor keeps
supplying the colour - one shared texture set per surface family.

    python tools/build_aaa_stadium.py            # rewrite public/assets/stadium.glb in place
    python tools/build_aaa_stadium.py --check    # verify the bake without writing

Deterministic: same source GLB in, same bytes out (seeded synthesis, zlib PNG).
"""
from __future__ import annotations

import argparse
import io
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "sprite_forge"))
from sforge import venuescan as V  # noqa: E402

GLB = os.path.join(HERE, "..", "public", "assets", "stadium.glb")
SIZE_BUDGET = 9_500_000
TEX = 512

# material name -> (texture-set key, tile metres)
MAT_PLAN = {
    "concrete": ("concrete", 2.5), "concrete_dark": ("concrete", 2.5), "pad": ("concrete", 1.6),
    "dark": ("concrete", 2.2),
    "seat": ("seat", 1.2), "seat_alt": ("seat", 1.2),
    "roof": ("roof", 2.4), "metal": ("steel", 2.0),
    "grass_park": ("turf", 3.0),
}
# texture-set key -> (venuescan kind, kwargs)
SETS = {
    "concrete": ("concrete", dict()),
    "seat": ("seat", dict()),
    "roof": ("cladding", dict(profile="corrugated", ridge_px=26.0)),
    "steel": ("cladding", dict(profile="painted")),
    "turf": ("turf", dict()),
}
COMP = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def read_glb(path):
    d = open(path, "rb").read()
    L = struct.unpack("<I", d[12:16])[0]
    j = json.loads(d[20:20 + L])
    o = 20 + L
    bl = struct.unpack("<I", d[o:o + 4])[0]
    return j, bytearray(d[o + 8:o + 8 + bl])


def write_glb(path, j, buf):
    while len(buf) % 4:
        buf.append(0)
    j["buffers"][0]["byteLength"] = len(buf)
    jb = json.dumps(j, separators=(",", ":")).encode()
    jb += b" " * (-len(jb) % 4)
    tot = 12 + 8 + len(jb) + 8 + len(buf)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, tot))
        f.write(struct.pack("<II", len(jb), 0x4E4F534A) + jb)
        f.write(struct.pack("<II", len(buf), 0x004E4942) + bytes(buf))


def acc_array(j, buf, i):
    a = j["accessors"][i]
    bv = j["bufferViews"][a["bufferView"]]
    dt, n = COMP[a["componentType"]], NCOMP[a["type"]]
    isz = np.dtype(dt).itemsize * n
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    st = bv.get("byteStride", 0) or isz
    raw = bytes(buf[off: off + st * (a["count"] - 1) + isz])
    if st != isz:
        raw = b"".join(raw[k * st: k * st + isz] for k in range(a["count"]))
    return np.frombuffer(raw, dt).reshape(a["count"], n)


def add_view(j, buf, data):
    while len(buf) % 4:
        buf.append(0)
    j.setdefault("bufferViews", []).append({"buffer": 0, "byteOffset": len(buf), "byteLength": len(data)})
    buf += data
    return len(j["bufferViews"]) - 1


def node_world(j):
    """mesh index -> world matrix of the first node that instances it."""
    out = {}

    def mat(nd):
        if "matrix" in nd:
            return np.array(nd["matrix"], np.float64).reshape(4, 4).T
        m = np.eye(4)
        t = nd.get("translation", [0, 0, 0])
        s = nd.get("scale", [1, 1, 1])
        q = nd.get("rotation", [0, 0, 0, 1])
        x, y, z, w = q
        R = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                      [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                      [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        m[:3, :3] = R * np.array(s)[None, :]
        m[:3, 3] = t
        return m

    def walk(idx, parent):
        nd = j["nodes"][idx]
        w = parent @ mat(nd)
        if "mesh" in nd and nd["mesh"] not in out:
            out[nd["mesh"]] = w
        for c in nd.get("children", []):
            walk(c, w)

    for sc in j.get("scenes", [{}]):
        for r in sc.get("nodes", []):
            walk(r, np.eye(4))
    return out


def box_uv(P, N, tile):
    """World-scale box projection: pick the dominant normal axis per vertex, use the other two
    world coordinates over the tile size."""
    ax = np.argmax(np.abs(N), axis=1)
    u = np.where(ax == 0, P[:, 2], np.where(ax == 1, P[:, 0], P[:, 0]))
    v = np.where(ax == 0, P[:, 1], np.where(ax == 1, P[:, 2], P[:, 1]))
    return (np.stack([u, -v], 1) / tile).astype(np.float32)


def flat_normals(P, F):
    N = np.zeros_like(P)
    a, b, c = P[F[:, 0]], P[F[:, 1]], P[F[:, 2]]
    fn = np.cross(b - a, c - a)
    for k in range(3):
        np.add.at(N, F[:, k], fn)
    n = np.linalg.norm(N, axis=1, keepdims=True)
    return N / np.maximum(n, 1e-9)


def build(check_only=False):
    j, buf = read_glb(GLB)
    baked = any(im.get("name", "").startswith("venue_") for im in j.get("images", []))
    if baked:
        size = os.path.getsize(GLB)
        n_img = len(j["images"])
        texmats = sum(1 for m in j.get("materials", [])
                      if "baseColorTexture" in m.get("pbrMetallicRoughness", {}))
        ok = size <= SIZE_BUDGET and n_img >= 3 * len(SETS) and texmats >= len(MAT_PLAN) - 1
        print("stadium already baked: %d images, %d textured materials, %.2f MB -> %s"
              % (n_img, texmats, size / 1e6, "OK" if ok else "FAIL"))
        if not check_only:
            print("refusing to bake twice; restore the Blender source GLB first (git checkout)")
            return 1
        return 0 if ok else 1
    mat_by_name = {m.get("name"): i for i, m in enumerate(j.get("materials", []))}
    plan = {mat_by_name[n]: v for n, v in MAT_PLAN.items() if n in mat_by_name}
    world = node_world(j)

    # ---- texture sets -------------------------------------------------------
    j.setdefault("samplers", [])
    j["samplers"].append({"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497})
    samp = len(j["samplers"]) - 1
    j.setdefault("images", [])
    j.setdefault("textures", [])
    tex_of = {}
    for key, (kind, kw) in SETS.items():
        alb, nrm, orm = V.venue_pbr(kind, (TEX, TEX), seed=13, metallic=1.0, **kw)
        ids = []
        for tag, arr in (("alb", alb), ("nrm", nrm), ("orm", orm)):
            b = io.BytesIO()
            Image.fromarray(arr).save(b, "PNG", optimize=True)
            j["images"].append({"name": "venue_%s_%s" % (key, tag), "mimeType": "image/png",
                                "bufferView": add_view(j, buf, b.getvalue())})
            j["textures"].append({"sampler": samp, "source": len(j["images"]) - 1})
            ids.append(len(j["textures"]) - 1)
        tex_of[key] = ids

    # ---- materials ----------------------------------------------------------
    for name, (key, _tile) in MAT_PLAN.items():
        if name not in mat_by_name:
            continue
        m = j["materials"][mat_by_name[name]]
        pbr = m.setdefault("pbrMetallicRoughness", {})
        ta, tn, to = tex_of[key]
        pbr["baseColorTexture"] = {"index": ta}
        pbr["metallicRoughnessTexture"] = {"index": to}
        pbr["roughnessFactor"] = 1.0
        pbr.setdefault("metallicFactor", 0.0)
        m["normalTexture"] = {"index": tn}
        m["occlusionTexture"] = {"index": to}

    # ---- UVs ----------------------------------------------------------------
    uv_done = 0
    for mi, mesh in enumerate(j["meshes"]):
        W = world.get(mi, np.eye(4))
        for pr in mesh["primitives"]:
            if pr.get("material") not in plan:
                continue
            _key, tile = plan[pr["material"]]
            P = acc_array(j, buf, pr["attributes"]["POSITION"]).astype(np.float64)
            Pw = (P @ W[:3, :3].T) + W[:3, 3]
            if "NORMAL" in pr["attributes"]:
                N = acc_array(j, buf, pr["attributes"]["NORMAL"]).astype(np.float64)
                Nw = N @ np.linalg.inv(W[:3, :3]) if abs(np.linalg.det(W[:3, :3])) > 1e-9 else N
            else:
                F = acc_array(j, buf, pr["indices"]).reshape(-1, 3).astype(np.int64)
                Nw = flat_normals(Pw, F)
            uv = box_uv(Pw, Nw, tile)
            bv = add_view(j, buf, uv.tobytes())
            j["accessors"].append({"bufferView": bv, "componentType": 5126, "type": "VEC2",
                                   "count": int(uv.shape[0])})
            pr["attributes"]["TEXCOORD_0"] = len(j["accessors"]) - 1
            uv_done += 1

    tmp = GLB + ".tmp"
    write_glb(tmp, j, buf)
    size = os.path.getsize(tmp)
    ok = size <= SIZE_BUDGET and uv_done > 0 and len(j["images"]) >= 3 * len(SETS)
    print("stadium bake: %d prims UV-mapped, %d images, %.2f MB (budget %.1f MB) -> %s"
          % (uv_done, len(j["images"]), size / 1e6, SIZE_BUDGET / 1e6, "OK" if ok else "FAIL"))
    if check_only or not ok:
        os.remove(tmp)
        return 0 if ok else 1
    os.replace(tmp, GLB)
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    sys.exit(build(ap.parse_args().check))
