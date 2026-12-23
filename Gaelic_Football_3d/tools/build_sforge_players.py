#!/usr/bin/env python3
"""Build assets/models/gaelic_player.glb from the eleven footballers stored in Sprite Forge.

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
         "hurling_v5", "hurling_v2"]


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
                  "extras": {"licence": "LicenseRef-Owned-Meshy", "players": LOOKS, "base_rig": "CC0 MakeHuman 52-joint",
                             "ai_generated_not_scan": True, "no_real_likeness": True}},
        "scene": 0, "scenes": [{"nodes": roots}], "nodes": nodes, "meshes": meshes, "skins": [skin], "materials": materials,
        "images": images, "textures": textures, "animations": anims})
    Path(a.out[:-4] + ".parts").write_text("# mesh look role  (Sprite Forge squad52 players; roles: body kit boots)\n" + "\n".join(parts) + "\n")
    print(json.dumps({"mb": round(len(blob) / 1e6, 2), "triangles": tris, "clips": len(anims), "sha256": hashlib.sha256(blob).hexdigest()}))


if __name__ == "__main__":
    main()
