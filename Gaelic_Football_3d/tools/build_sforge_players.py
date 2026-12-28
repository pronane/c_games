#!/usr/bin/env python3
"""Build assets/models/gaelic_player.glb from the fifteen footballers stored in Sprite Forge.

sprite_forge/tools/fit_squad52.py has already fitted the generated players (fictional, owned) to the game's 52-joint
skeleton and stored them in sprite_forge/library_owned/src/meshy/fitted/squad52.  This puts them into one file with the
skeleton and every clip of --base, unchanged: contact times, motion sidecar and simulation stay valid.

    python3 tools/build_sforge_players.py            # writes gaelic_player.glb and .parts (numpy only)
"""
import argparse
import hashlib
import json
import sys
from pathlib import Path
from types import SimpleNamespace

import numpy as np

GAME = Path(__file__).resolve().parents[1]
SF = GAME.parent / "sprite_forge"
sys.path.insert(0, str(SF))
from sforge import glbwrite, gltfread as GR  # noqa: E402

PLAYERS = SF / "library_owned" / "src" / "meshy" / "fitted" / "squad52"
OUT = GAME / "assets" / "models" / "gaelic_player.glb"
ROLE = {"body": "body", "boots": "boots", "jersey": "kit", "shorts": "kit", "socks": "kit"}
# look number -> player; team-mates get looks in the shuffle of lookOf() in src/main.c
LOOKS = ["gaelic_v0", "hurling_v1", "gaelic_v1", "hurling_v3", "gaelic_v4", "hurling_v0", "gaelic_v3", "hurling_v4", "gaelic_v2",
         "hurling_v5", "hurling_v2", "gaelic_v5", "gaelic_v6", "gaelic_v7", "gaelic_v8"]
# two men in the long white coat at the posts: looks after the players', drawn for umpires only
FINGERS = ("thumb", "index", "middle", "ring", "pinky")
UMPIRES = ["hurling_v0", "gaelic_v1"]


def coat(parts, names):
    """A long white coat over a fitted player, with dark trousers below it. -> glbwrite-ready part on the umpire kit sheet"""
    ix = {k: i for i, k in enumerate(names)}
    w = lambda p, *js: sum(p.W[:, ix[j]] for j in js)  # noqa: E731
    skin, jersey, shorts, socks = (parts[k] for k in ("body", "jersey", "shorts", "socks"))
    out = {k: [] for k in ("V", "N", "UV", "W")}
    faces, n = [], 0
    white, dark = (0.4, 0.30), (0.4, 0.93)

    def add(V, N, W, F, uv):
        nonlocal n
        for k, x in (("V", V), ("N", N), ("UV", np.tile(uv, (len(V), 1))), ("W", W)):
            out[k].append(x)
        faces.append(F + n)
        n += len(V)

    def shell(p, keep, lift, uv):
        F = p.F[keep[p.F].all(1)]
        u, f = np.unique(F, return_inverse=True)
        add(p.V[u] + p.N[u] * lift, p.N[u], p.W[u], f.reshape(-1, 3), uv)

    arm = w(skin, "upperarm_l", "upperarm_r", "lowerarm_l", "lowerarm_r")
    shell(jersey, jersey.V[:, 1] > 1.00, 0.006, white)
    shell(skin, (arm > 0.5) & (skin.V[:, 1] > 1.0), 0.011, white)
    shell(skin, (skin.V[:, 1] < 0.80) & (arm < 0.01) & (w(skin, "hand_l", "hand_r") < 0.01), 0.010, dark)
    shell(socks, np.ones(len(socks.V), bool), 0.007, dark)
    # the skirt of the coat: a tube round hips and thighs
    P = np.concatenate([p.V[w(p, "upperarm_l", "upperarm_r", "lowerarm_l", "lowerarm_r", "hand_l", "hand_r") < 0.05] for p in (skin, jersey, shorts)])
    P = P[np.abs(P[:, 0]) < 0.30]
    ys, ang = np.linspace(1.16, 0.56, 18), np.linspace(-np.pi, np.pi, 48, endpoint=False)
    cz = np.median(jersey.V[np.abs(jersey.V[:, 1] - 1.0) < 0.05][:, 2])
    R = np.zeros((len(ys), len(ang)))
    for i, y in enumerate(ys):
        q = P[np.abs(P[:, 1] - y) < 0.045]
        th, r = np.arctan2(q[:, 0], q[:, 2] - cz), np.hypot(q[:, 0], q[:, 2] - cz)
        for j, a in enumerate(ang):
            m = np.abs((th - a + np.pi) % (2 * np.pi) - np.pi) < 0.10
            R[i, j] = r[m].max() if m.any() else 0
    R = np.maximum.accumulate(R, 0)                           # cloth hangs from the widest point above
    for _ in range(3):
        R = np.maximum(R, (np.roll(R, 1, 1) + np.roll(R, -1, 1)) / 2)
    drop = (ys[0] - ys) / (ys[0] - ys[-1])
    R += (0.0065 + 0.024 * drop)[:, None] + 0.005 * drop[:, None] * np.cos(9 * ang)
    G = np.stack([np.sin(ang) * R, np.repeat(ys[:, None], len(ang), 1), np.cos(ang) * R + cz], -1)
    du, dv = np.roll(G, -1, 1) - np.roll(G, 1, 1), np.gradient(G, axis=0)
    N = np.cross(dv, du)
    N /= np.linalg.norm(N, axis=2, keepdims=True)
    a, b = np.meshgrid(np.arange(len(ys) - 1), np.arange(len(ang)), indexing="ij")
    c, k = (b + 1) % len(ang), len(ang)
    F = np.concatenate([np.stack([a * k + b, (a + 1) * k + b, a * k + c], -1).reshape(-1, 3),
                        np.stack([a * k + c, (a + 1) * k + b, (a + 1) * k + c], -1).reshape(-1, 3)])
    V, N = G.reshape(-1, 3), N.reshape(-1, 3)
    if (N * (V - [0, 0, cz]) * [1, 0, 1]).sum() < 0:
        N = -N
    if (np.cross(V[F[:, 1]] - V[F[:, 0]], V[F[:, 2]] - V[F[:, 0]]) * N[F[:, 0]]).sum() < 0:
        F = F[:, ::-1]
    hang = np.clip((1.0 - V[:, 1]) / 0.22, 0, 1)
    left = np.clip(0.5 + V[:, 0] / 0.22, 0, 1)
    near = np.array([np.argmin(((jersey.V - v) ** 2).sum(1)) for v in V])
    W = jersey.W[near] * (1 - hang)[:, None]
    W[:, ix["pelvis"]] += hang * 0.08
    W[:, ix["thigh_l"]] += hang * 0.92 * left
    W[:, ix["thigh_r"]] += hang * 0.92 * (1 - left)
    add(V, N, W, F, white)
    return SimpleNamespace(F=np.concatenate(faces), **{k: np.concatenate(v) for k, v in out.items()})


def as_part(doc, raw, mesh, joints):
    at = mesh["primitives"][0]
    get = lambda i: np.asarray(GR.accessor(doc, raw, i))  # noqa: E731
    J, Q = get(at["attributes"]["JOINTS_0"]).astype(int), get(at["attributes"]["WEIGHTS_0"]).astype(float)
    W = np.zeros((len(J), joints))
    np.add.at(W, (np.repeat(np.arange(len(J)), 4), J.ravel()), Q.ravel())
    W /= W.sum(1, keepdims=True)
    return SimpleNamespace(V=get(at["attributes"]["POSITION"]).astype(float), N=get(at["attributes"]["NORMAL"]).astype(float), W=W,
                           F=get(at["indices"]).reshape(-1, 3).astype(int))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", default=str(OUT), help="GLB whose skeleton and clips are kept")
    ap.add_argument("--players", default=str(PLAYERS))
    ap.add_argument("--out", default=str(OUT))
    a = ap.parse_args()
    old, bufs = GR.read(a.base)[:2]
    g, copied = glbwrite.Glb(), {}

    def copy(doc, raw, i, key):
        if (key, i) not in copied:
            src = doc["accessors"][i]
            bv = doc["bufferViews"][src["bufferView"]]
            o = bv.get("byteOffset", 0)
            g.acc.append(dict(src, bufferView=g.view(bytes(raw[bv.get("buffer", 0)][o:o + bv["byteLength"]]), bv.get("target"))))
            copied[key, i] = len(g.acc) - 1
        return copied[key, i]

    joints = old["skins"][0]["joints"]
    names = [old["nodes"][j]["name"] for j in joints]
    rig = [i for i, n in enumerate(old["nodes"]) if "mesh" not in n]
    ren = {o: i for i, o in enumerate(rig)}
    nodes = []
    for i in rig:
        n = dict(old["nodes"][i])
        if "children" in n:
            n["children"] = [ren[c] for c in n["children"] if c in ren]
        nodes.append(n)
    child = {c for n in nodes for c in n.get("children", [])}
    roots = [i for i in range(len(nodes)) if i not in child]
    ibm = np.asarray(GR.accessor(old, bufs, old["skins"][0]["inverseBindMatrices"]))
    kit = {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 0.85}
    materials, images, textures, meshes = [{"name": "kit", "pbrMetallicRoughness": kit}], [], [], []
    parts, tris = [], []
    for look, name in enumerate(LOOKS):
        doc, raw = GR.read(str(Path(a.players) / (name + ".glb")))[:2]
        sk = doc["skins"][0]
        assert [doc["nodes"][j]["name"] for j in sk["joints"]] == names, name + ": other joints"
        assert np.allclose(np.asarray(GR.accessor(doc, raw, sk["inverseBindMatrices"])), ibm, atol=1e-5), name + ": other bind pose"
        bv = doc["bufferViews"][doc["images"][0]["bufferView"]]
        images.append({"name": f"skin_v{look}", "mimeType": "image/png",
                       "bufferView": g.view(bytes(raw[0][bv["byteOffset"]:bv["byteOffset"] + bv["byteLength"]]))})
        textures.append({"source": look})
        tex = {"baseColorTexture": {"index": look}, "metallicFactor": 0}
        mat = {"body": len(materials), "boots": len(materials) + 1}
        source = {"source": doc["asset"]["extras"]["source"]}
        materials += [{"name": f"skin_v{look}", "extras": source, "pbrMetallicRoughness": dict(tex, roughnessFactor=0.62)},
                      {"name": f"boots_v{look}", "extras": source, "pbrMetallicRoughness": dict(tex, roughnessFactor=0.5)}]
        n = 0
        for m in doc["meshes"]:
            p = m["primitives"][0]
            parts.append(f"{len(meshes)} {look} {ROLE[m['name']]}")
            meshes.append({"name": f"v{look}_{m['name']}", "primitives": [{
                "attributes": {k: copy(doc, raw, i, name) for k, i in p["attributes"].items()},
                "indices": copy(doc, raw, p["indices"], name), "material": mat.get(m["name"], 0)}]})
            n += doc["accessors"][p["indices"]]["count"] // 3
        tris.append(n)
    for look, name in enumerate(UMPIRES, len(LOOKS)):         # same man, same data; the coat replaces the kit
        doc, raw = GR.read(str(Path(a.players) / (name + ".glb")))[:2]
        first = LOOKS.index(name) * 5
        made = coat({m["name"]: as_part(doc, raw, m, len(names)) for m in doc["meshes"]}, names)
        for src, role in ((first, "body"), (first + 4, "boots")):
            parts.append(f"{len(meshes)} {look} {role}")
            prim = dict(meshes[src]["primitives"][0])
            if role == "body":                                # only the head and hands show
                p = as_part(doc, raw, doc["meshes"][0], len(names))
                hand = sum(p.W[:, i] for i, k in enumerate(names) if k[:-2] == "hand" or k[:-5] in FINGERS)
                shows = (p.V[:, 1] > 1.40) | (hand > 0.02)
                prim["indices"] = g.add(p.F[shows[p.F].any(1)].astype(np.uint16).ravel(), "SCALAR", 34963)
            meshes.append({"name": meshes[src]["name"].replace(f"v{first // 5}_", f"v{look}_"), "primitives": [prim]})
        parts.append(f"{len(meshes)} {look} coat")
        meshes.append({"name": f"v{look}_coat", "primitives": [g.prim(made, 0)]})
    for i, m in enumerate(meshes):
        roots.append(len(nodes))
        nodes.append({"name": m["name"], "mesh": i, "skin": 0})
    skin = {"joints": [ren[j] for j in joints], "inverseBindMatrices": copy(old, bufs, old["skins"][0]["inverseBindMatrices"], "")}
    if "skeleton" in old["skins"][0]:
        skin["skeleton"] = ren[old["skins"][0]["skeleton"]]
    clip = lambda i: copy(old, bufs, i, "")  # noqa: E731
    anims = [dict(an, samplers=[dict(s, input=clip(s["input"]), output=clip(s["output"])) for s in an["samplers"]],
                  channels=[dict(c, target=dict(c["target"], node=ren[c["target"]["node"]])) for c in an["channels"]]) for an in old["animations"]]
    blob = g.save(a.out, {
        "asset": {"version": "2.0", "generator": "Gaelic_Football_3d/tools/build_sforge_players.py",
                  "extras": {"licence": "LicenseRef-Owned-Meshy", "players": LOOKS, "umpires": UMPIRES, "base_rig": "CC0 MakeHuman 52-joint",
                             "ai_generated_not_scan": True, "no_real_likeness": True}},
        "scene": 0, "scenes": [{"nodes": roots}], "nodes": nodes, "meshes": meshes, "skins": [skin], "materials": materials,
        "images": images, "textures": textures, "animations": anims})
    Path(a.out[:-4] + ".parts").write_text("# mesh look role  (Sprite Forge squad52 players; roles: body kit boots coat)\n" + "\n".join(parts) + "\n")
    print(json.dumps({"mb": round(len(blob) / 1e6, 2), "triangles": tris, "clips": len(anims), "sha256": hashlib.sha256(blob).hexdigest()}))


if __name__ == "__main__":
    main()
