"""One squad GLB from a plan: generated heads on a good body in different builds, and a real collar on every shirt.

    python tools/build_faces.py SQUAD.glb OUT.glb --plan game_packs/meshy/squad_soccer.json
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, "tools"))
from fit_heads import jpg  # noqa: E402
from sforge import builds as B  # noqa: E402
from sforge import gltfread as G  # noqa: E402
from sforge import headfit as HF  # noqa: E402
from sforge import neckline as NL  # noqa: E402
from sforge import skinlod as SL  # noqa: E402
from sforge import tailor as T  # noqa: E402
from sforge.lookbuild import patch_glb, prune_empty_part_nodes, prune_unused  # noqa: E402


def joints(glb):
    j, b = G.read(glb)[:2]; sk = j["skins"][0]; n = [j["nodes"][k]["name"] for k in sk["joints"]]
    m = np.asarray(G.accessor(j, b, sk["inverseBindMatrices"]), float).reshape(-1, 4, 4).transpose(0, 2, 1)
    return n, {k: np.linalg.inv(x)[:3, 3] for k, x in zip(n, m)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0]); ap.add_argument("glb"); ap.add_argument("out"); ap.add_argument("--plan", required=True); a = ap.parse_args()
    plan = json.load(open(a.plan)); names, at = joints(a.glb); nk = names.index("Neck"); base = plan["base"] + "_"
    marks = json.load(open(os.path.join(HERE, "game_packs", "meshy", plan["marks"])))["marks"]; root = os.path.join(HERE, "library_owned", "src", "meshy", "hero", plan["sport"])
    good = {k: v for k, v in T.read_parts(a.glb, base).items() if "_lod" not in k}; by, imgs, lums, necks = {}, {}, {}, {}
    for slot, d in plan["heads"].items():
        pre = slot + "_"; body, sheets, rep = HF.fit_head(os.path.join(root, d["hero"]), a.glb, pre, HF.Marks(**marks[d["hero"]]), base=base)
        cur = {k: v for k, v in good.items() if k not in HF.drops(good)}; cur["body"] = body
        cur = {k: B.reshape(v, at, names, d.get("build", {})) for k, v in cur.items()}
        necks[slot] = cur["body"]; cur["jersey"] = NL.collar(cur["jersey"], necks[d.get("neck_of", slot)], at["Neck"], nk)       # long hair hides a neck: measure another
        cur["body"] = NL.hide_skin(cur["body"], cur["jersey"], at["Neck"])
        new = HF.drops(T.read_parts(a.glb, pre)); lods = SL.lod_parts(cur)
        for k, v in cur.items():
            new[k] = v; new[k + "_lod1"], new[k + "_lod2"] = lods[k][:2]
        by[pre] = new
        for k, v in sheets.items():
            imgs["skin_" + slot + k] = jpg(v)
        lums["skin_" + slot] = HF.tone(sheets[""][:, :sheets[""].shape[0]])          # read as every other face's: off the body's own sheet
    for slot in plan.get("collars", []):
        pre = slot + "_"; cur = {k: v for k, v in T.read_parts(a.glb, pre).items() if "_lod" not in k}
        cur["jersey"] = NL.collar(good["jersey"], cur["body"], at["Neck"], nk); lods = SL.lod_parts({k: cur[k] for k in ("jersey",)})
        by[pre] = {"jersey": cur["jersey"], "jersey_lod1": lods["jersey"][0], "jersey_lod2": lods["jersey"][1]}
        old = T.read_parts(a.glb, pre); by[pre].update({k: NL.hide_skin(old[k], cur["jersey"], at["Neck"]) for k in ("body", "body_lod1", "body_lod2")})
    for pre, ps in by.items():
        for k, v in ps.items():
            if v is not None:
                v.name = pre + k
                if v.material == "skin_" + base[:-1]:
                    v.material = "skin_" + pre[:-1]
    have = {im.get("name") for im in T.read_glb(a.glb)[0]["images"]}; extra = {k: (v, "image/jpeg") for k, v in imgs.items() if k not in have}      # a slot that borrowed another man's maps gets its own
    T.replace_parts(a.glb, a.out, by, images=extra, image_filter=lambda i, im, raw: imgs.get(im.get("name")))

    def tones(j):
        ix = {im.get("name"): k for k, im in enumerate(j["images"])}; tex = {}

        def texture(name):
            if name not in tex:
                j["textures"].append({"source": ix[name], "sampler": 0}); tex[name] = len(j["textures"]) - 1
            return {"index": tex[name]}
        for m in j["materials"]:
            if m["name"] in lums and m["name"] + "_normal" in extra:
                far = "lod2_of" in m.get("extras", {})
                if m["name"] in extra:                                    # a new man, not a new face for an old one
                    m["pbrMetallicRoughness"].update(baseColorFactor=[1, 1, 1, 1.0], baseColorTexture=texture(m["name"]))
                m["pbrMetallicRoughness"].update(metallicFactor=1.0, roughnessFactor=1.0, metallicRoughnessTexture=texture(m["name"] + "_orm")); m["occlusionTexture"] = dict(texture(m["name"] + "_orm"), strength=1.0)
                if not far:
                    m["normalTexture"] = dict(texture(m["name"] + "_normal"), scale=1.0)
        for m in j["materials"]:
            if m["name"] in lums:
                m.setdefault("extras", {}).update(skin_luminance=round(lums[m["name"]], 6), skin_shading_luminance=round(lums[m["name"]], 6), skin_tone_source="build_faces (generated head)", whole_head=True)
    patch_glb(a.out, tones); prune_unused(a.out); prune_empty_part_nodes(a.out); print("wrote", a.out, os.path.getsize(a.out) // 1000000, "MB", {k: round(v, 3) for k, v in lums.items()})


if __name__ == "__main__":
    main()
