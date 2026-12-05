#!/usr/bin/env python3
"""Built synthetic people (synthpeople.build) -> new identities in a copy of a squad GLB (v11.51).

    python3 tools/synth_squad.py SQUAD.glb OUT.glb BUILD_ROOT --people people.json --ids sp003,sp004 [--first 9]

Each person becomes identity v<first+k>, from the squad identity whose hair is closest (synthpeople.template_for).
Writes OUT.glb and OUT.json (prefix -> person, template, tint, face texels)."""
import argparse
import json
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
    args = a.parse_args(argv)
    people = {p["id"]: p for p in json.load(open(args.people))}
    by_prefix, materials, images, report = {}, {}, {}, {}
    for k, pid in enumerate(args.ids.split(",")):
        pre = "v%d" % (args.first + k)
        tpl = SP.template_for(people[pid])
        out = os.path.join(args.builds, pid, "out")
        parts, mats, imgs, info = SP.squad_parts(os.path.join(out, pid + ".glb"), os.path.join(out, pid + "_texture.png"),
                                                 args.squad, tpl, pre, person=people[pid])
        by_prefix[pre + "_"] = {n: p for n, p in parts.items()}
        materials.update(mats); images.update(imgs)
        report[pre] = dict(person=pid, template=tpl, **info)
        print("%s <- %s (template %s, tint %s)" % (pre, pid, tpl, info["gain"]))
    n = T.replace_parts(args.squad, args.out, by_prefix, materials=materials, images=images)
    json.dump(report, open(os.path.splitext(args.out)[0] + ".json", "w"), indent=1)
    print("wrote %s (%.1f MB)" % (args.out, n / 1e6))


if __name__ == "__main__":
    main()
