#!/usr/bin/env python3
"""Built synthetic people (synthpeople.build) -> new identities in a copy of a squad GLB (v11.51).

    python3 tools/synth_squad.py SQUAD.glb OUT.glb BUILD_ROOT --people people.json --ids sp003,sp004 [--first 9]

Each person becomes identity v<first+k>, from the squad identity whose hair is closest (synthpeople.template_for).
Writes OUT.glb and OUT.json (prefix -> person, template, tint, face texels)."""
import argparse
import json
import re
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import synthpeople as SP  # noqa: E402
from sforge import tailor as T  # noqa: E402


def main(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument("squad"); a.add_argument("out"); a.add_argument("builds")
    a.add_argument("--people", required=True); a.add_argument("--ids", required=True)
    a.add_argument("--first", type=int, default=9)
    a.add_argument("--portraits", help="folder of <id>_portrait.jpg: the hair colour is read off the portrait")
    a.add_argument("--replace", action="store_true", help="the slots already exist: their old parts not rebuilt are dropped")
    a.add_argument("--slots", help="comma list of the slots to fill, in --ids order (e.g. v0,v1,...,v8,v14); "
                   "default v<first>, v<first+1> ...")
    a.add_argument("--template-map", default="",
                   help="slot=template pairs that override --template-self, e.g. v14=v5: a slot whose own mesh is "
                        "unfit (v14's old mesh opens round the head, 19 Dec) is rebuilt from another slot's parts")
    a.add_argument("--template-self", action="store_true",
                   help="each slot is rebuilt from its own parts (a shipped, tailored and refitted model: the kit, "
                        "skeleton weights and LODs carry over) instead of the squad identity with the closest hair")
    args = a.parse_args(argv)
    people = {p["id"]: p for p in json.load(open(args.people))}
    by_prefix, materials, images, report = {}, {}, {}, {}
    slots = args.slots.split(",") if args.slots else None
    for k, pid in enumerate(args.ids.split(",")):
        pre = slots[k].rstrip("_") if slots else "v%d" % (args.first + k)
        tmap = dict(kv.split("=") for kv in args.template_map.split(",") if "=" in kv)
        tpl = tmap.get(pre) or (pre if args.template_self else SP.template_for(people[pid]))
        out = os.path.join(args.builds, pid, "out")
        portrait = os.path.join(args.builds, pid, "portrait.jpg")
        if args.portraits:
            portrait = os.path.join(args.portraits, pid + "_portrait.jpg")
            if not os.path.isfile(portrait):
                portrait = os.path.join(args.portraits, pid + "_portrait.png")   # synth_batch keeps SDXL's PNGs
        if os.path.isfile(portrait):
            people[pid]["hair_rgb"] = SP.hair_rgb_from_portrait(portrait)
        parts, mats, imgs, info = SP.squad_parts(os.path.join(out, pid + ".glb"), os.path.join(out, pid + "_texture.png"),
                                                 args.squad, tpl, pre, person=people[pid])
        slot = {n: p for n, p in parts.items()}
        if args.replace:
            from sforge.glbpack import read_glb
            for nd in read_glb(args.squad)[0]["nodes"]:
                nm = nd.get("name", "")
                if "mesh" in nd and nm.startswith(pre + "_") and nm[len(pre) + 1:] not in slot:
                    slot[nm[len(pre) + 1:]] = None
        by_prefix[pre + "_"] = slot
        materials.update(mats); images.update(imgs)
        report[pre] = dict(person=pid, template=tpl, **info)
        print("%s <- %s (template %s, tint %s, hair %s)" % (pre, pid, tpl, info["gain"], people[pid].get("hair_rgb")))
    image_filter = None
    if args.replace:
        # the slots' skin materials exist already (skin_v0 ...; the look step finds them by that name): replace_parts
        # keeps an existing material and image, so their image bytes are swapped in place instead
        from sforge.glbpack import read_glb
        j = read_glb(args.squad)[0]
        swap = {}
        for m in j.get("materials", []):
            if m["name"] in images and "baseColorTexture" in m.get("pbrMetallicRoughness", {}):
                raw = images[m["name"]]
                swap[j["textures"][m["pbrMetallicRoughness"]["baseColorTexture"]["index"]]["source"]] = raw[0] if isinstance(raw, tuple) else raw
        def image_filter(k, im, raw):
            new = swap.get(k)
            if new is None:
                return None
            # a smaller copy (a LOD's skin, lod2_of) stays its own size and format: the new atlas resized to it
            import io as _io
            from PIL import Image as _Im
            old = _Im.open(_io.BytesIO(raw))
            nim = _Im.open(_io.BytesIO(new))
            if old.size == nim.size and (old.format or "") == (nim.format or ""):
                return new
            out = _io.BytesIO()
            nim.convert("RGB").resize(old.size, _Im.LANCZOS).save(out, old.format or "PNG", **({"quality": 92} if old.format == "JPEG" else {}))
            return out.getvalue()
        print("skins swapped in place:", len(swap))
    n = T.replace_parts(args.squad, args.out, by_prefix, materials=materials, images=images, image_filter=image_filter)
    if args.replace:
        # a swapped skin is a new face: its stored tone (extras.skin_luminance, read by the game's face picker and
        # shading, #758) is measured again from the new atlas - a kept old value would put players on the wrong face
        from sforge.lookbuild import patch_glb
        from sforge.skintone import game_luminance
        new_tone = {m: game_luminance(raw[0] if isinstance(raw, tuple) else raw) for m, raw in images.items()
                    if re.fullmatch(r"skin_v\d+", m)}

        def retone(j):
            for m in j["materials"]:
                if m.get("name") in new_tone and new_tone[m["name"]] is not None:
                    ex = m.setdefault("extras", {})
                    ex.update(skin_luminance=round(new_tone[m["name"]], 6),
                              skin_shading_luminance=round(new_tone[m["name"]], 6),
                              skin_tone_source="synth_squad (new face)", issue=758)
                    ex.pop("painted_hair_cleaned", None)
                    if clean_slots.get(m["name"]):
                        ex["clean_synthetic"] = True       # sforge.scalpclean: only strong paint to find on it
        clean_slots = {"skin_" + (slots[k].rstrip("_") if slots else "v%d" % (args.first + k)): bool(people[pid].get("clean"))
                       for k, pid in enumerate(args.ids.split(","))}
        patch_glb(args.out, retone)
        # the dropped parts' empty nodes and the materials and images nothing uses any more
        from sforge.lookbuild import prune_empty_part_nodes, prune_unused
        print("empty part nodes pruned:", prune_empty_part_nodes(args.out))
        prune_unused(args.out)
        print("tones stored:", ", ".join("%s %.3f" % kv for kv in sorted(new_tone.items())))
    json.dump(report, open(os.path.splitext(args.out)[0] + ".json", "w"), indent=1)
    print("wrote %s (%.1f MB)" % (args.out, n / 1e6))


if __name__ == "__main__":
    main()
