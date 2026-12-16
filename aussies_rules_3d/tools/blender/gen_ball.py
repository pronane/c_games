"""Blender stand-in for the offline match video.

The match loads `public/assets/ball.glb`, built by `tools/build_sherrin.py`
(four panels, profile size, red leather). Running this file rebuilds that
GLB. `main()` only drops an oval into the current Blender scene for
`gen_match_video.py`; it does not write the game asset.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

if __name__ == "__main__":
    # No Blender required: the match asset is the Python mesh.
    import runpy

    target = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build_sherrin.py")
    runpy.run_path(os.path.abspath(target), run_name="__main__")
    raise SystemExit(0)

import bpy

from ard_lib import (
    add_box,
    add_sphere,
    assign_material,
    clear_scene,
    export_glb,
    join_objects,
    make_material,
)

def main():
    """Oval for the Blender video only. The game mesh is build_sherrin.py."""
    clear_scene()
    leather = make_material("leather", (0.64, 0.13, 0.09), roughness=0.58)
    lace = make_material("lace", (0.87, 0.79, 0.66), roughness=0.46)
    seam = make_material("seam", (0.15, 0.04, 0.03), roughness=0.74)

    parts = []
    ball = add_sphere("bladder", 0.5, (0, 0, 0), seg=40, rings=28)
    ball.scale = (1.60, 1.0, 1.0)  # long axis X, ratio 1.60. Blender Z is up.
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    assign_material(ball, leather)
    parts.append(ball)

    # Laces toward Blender +Z (up). The game GLB is a different file; this
    # scene is only what gen_match_video.py parents under BallRoot.
    for i, x in enumerate((-0.28, -0.16, -0.05, 0.05, 0.16, 0.28)):
        bar = add_box(f"lace{i}", (0.07, 0.09, 0.03), (x, 0, 0.48))
        assign_material(bar, lace)
        parts.append(bar)
    # Four short seam marks along the top, not hoops around the tips.
    for i, x in enumerate((-0.35, -0.12, 0.12, 0.35)):
        mark = add_box(f"seam{i}", (0.16, 0.02, 0.02), (x, 0, 0.50))
        assign_material(mark, seam)
        parts.append(mark)

    join_objects(parts, "Ball")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    print("[ball] blender stand-in (game GLB is tools/build_sherrin.py)")
