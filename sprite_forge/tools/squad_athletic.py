#!/usr/bin/env python3
"""Make a squad GLB's synthetic people athletic after the fact (synthpeople.athletic_disp, v11.53): the person's
head, face and height kept, the body below the neck within BODY_CAP of the template's athletic shape. Every other
part (eyes, hair, the squad's kit) moves with its nearest skin.

    python3 tools/squad_athletic.py PEOPLE.glb OUT.glb --template-glb SQUAD.glb --map v9:v6,v11:v0,v12:v0

--map gives each identity's template (synth_squad prints it: "v9 <- sp044 (template v6 ...").
"""
import argparse
import os
import sys

import numpy as np
from scipy.spatial import cKDTree

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import synthpeople as SP  # noqa: E402
from sforge import tailor as T  # noqa: E402


def main(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument("glb"); a.add_argument("out")
    a.add_argument("--template-glb", required=True); a.add_argument("--map", required=True)
    args = a.parse_args(argv)
    jn = SP._joint_names(args.template_glb)
    by_prefix = {}
    for pair in args.map.split(","):
        pre, tpl_pre = pair.split(":")
        tpl = T.read_parts(args.template_glb, tpl_pre + "_")["body"]
        cur = T.read_parts(args.glb, pre + "_")
        body = cur["body"]
        if len(body.V) != len(tpl.V):
            raise SystemExit("%s_body and %s_body differ in vertices" % (pre, tpl_pre))
        disp = body.V - tpl.V
        new = SP.athletic_disp(tpl.V, disp, body.J, body.W, jn)
        delta = new - disp
        tree = cKDTree(body.V)
        parts = {}
        for name, p in cur.items():
            if "_lod" in name:
                continue
            if name == "body":
                V = (tpl.V + new).astype(np.float32)
            else:
                _, k = tree.query(p.V)
                V = (p.V + delta[k]).astype(np.float32)
            parts[name] = T.Part(p.name, V, SP._normals(V, p.F, p.N), p.UV, p.J, p.W, p.F, p.material)
        h0, h1 = np.ptp(body.V[:, 1]), np.ptp(parts["body"].V[:, 1])
        print("%s (template %s): height %.2f -> %.2f m, largest body change %.1f cm" % (
            pre, tpl_pre, h0, h1, 100 * np.linalg.norm(delta, axis=1).max()))
        by_prefix[pre + "_"] = parts
    T.replace_parts(args.glb, args.out, by_prefix)
    print("wrote", args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
