#!/usr/bin/env python3
"""Make every eye texture's cornea patch black in a squad GLB (#758; owner, 14 Dec: brown irises read blue-grey).

The eye mesh's cornea shell samples one corner of the eye map (skinshade.CORNEA_BOX).  It is black on every map but
MakeHuman's "brown", where it is lavender: the cornea laid a blue film over every brown iris.  Idempotent.

    python3 sprite_forge/tools/fix_eye_cornea.py --glb GAME/Data/models/soccer_player.glb
"""
from __future__ import annotations

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import lookmaps as LM  # noqa: E402
from sforge import skinshade as SS  # noqa: E402
from sforge.tailor import replace_parts  # noqa: E402


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    a = ap.parse_args(argv)
    imgs = LM.glb_images(a.glb)
    todo = {k: SS.clear_cornea_patch(v) for k, v in imgs.items() if k.startswith("eyes_") and SS.cornea_patch_mean(v).max() > .05}
    if not todo:
        print("every eye map's cornea patch is already dark")
        return 0
    print("clearing the cornea patch on: %s" % ", ".join(sorted(todo)))
    replace_parts(a.glb, a.glb, {}, image_filter=lambda i, im, raw: todo.get(im.get("name")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
