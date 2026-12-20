#!/usr/bin/env python3
"""Open-model route for new heads (#758; owner, 19 Dec: "try both and open source models ... feed the results back to
Sprite Forge as assets"): Sprite Forge's own synthetic people (synthpeople.generate, the same seeds and prompts as the
squad) -> TRELLIS (Microsoft, MIT licence) image-to-3D -> a textured GLB per person, for Sprite Forge's library.

Runs on a GPU pod with TRELLIS installed (github.com/microsoft/TRELLIS, its setup.sh):

    python3 tools/trellis_heads.py --people people.json --ids sp000,sp010,sp022 --out /workspace/heads \\
        [--trellis /workspace/TRELLIS] [--kinds portrait,body]

Writes OUT/imgs/<id>_<kind>.jpg (+ provenance) and OUT/<id>_<kind>.glb, plus OUT/report.json.  Synthetic people
only - no photos of real people go in.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--people", required=True, help="people.json (synthpeople.sample output) or a list of people")
    ap.add_argument("--ids", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--trellis", default="/workspace/TRELLIS")
    ap.add_argument("--kinds", default="portrait")
    ap.add_argument("--model", default="JeffreyXiang/TRELLIS-image-large")
    ap.add_argument("--skip-gen", action="store_true")
    a = ap.parse_args(argv)
    d = json.load(open(a.people))
    people = d if isinstance(d, list) else d.get("people", d)
    want = a.ids.split(",")
    people = [p for p in people if p["id"] in want]
    kinds = tuple(a.kinds.split(","))
    imgs = os.path.join(a.out, "imgs")
    os.makedirs(imgs, exist_ok=True)
    if not a.skip_gen:
        from sforge import synthpeople as SP
        SP.generate(people, imgs, kinds=kinds)
        import gc
        import torch
        gc.collect()
        torch.cuda.empty_cache()
    sys.path.insert(0, a.trellis)
    os.environ.setdefault("SPCONV_ALGO", "native")
    from PIL import Image
    from trellis.pipelines import TrellisImageTo3DPipeline
    from trellis.utils import postprocessing_utils
    pipe = TrellisImageTo3DPipeline.from_pretrained(a.model)
    pipe.cuda()
    report = {}
    for p in people:
        for kind in kinds:
            src = os.path.join(imgs, "%s_%s.jpg" % (p["id"], kind))
            if not os.path.isfile(src):
                src = os.path.join(imgs, "%s_%s.png" % (p["id"], kind))
            t0 = time.time()
            out = pipe.run(Image.open(src), seed=int(p.get("seed", 1)) % (2 ** 31))
            glb = postprocessing_utils.to_glb(out["gaussian"][0], out["mesh"][0], simplify=0.9, texture_size=1024)
            path = os.path.join(a.out, "%s_%s.glb" % (p["id"], kind))
            glb.export(path)
            report["%s_%s" % (p["id"], kind)] = {"glb": os.path.basename(path), "seconds": round(time.time() - t0, 1),
                                                  "bytes": os.path.getsize(path), "model": a.model,
                                                  "licence": "MIT (TRELLIS); input synthetic (Sprite Forge)"}
            print(p["id"], kind, report["%s_%s" % (p["id"], kind)], flush=True)
    json.dump(report, open(os.path.join(a.out, "report.json"), "w"), indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
