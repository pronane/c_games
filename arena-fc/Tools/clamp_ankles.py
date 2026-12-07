#!/usr/bin/env python3
"""Anatomical ankle limits on every clip (Sprite Forge jointlimits, v11.53): the player GLBs and the browser rig.

Video-pose moves (SkillCorner, stock footage, the older st_/vo_ sets and the base run cycle) carried the foot in
line with the shin - 80 to 130 degrees of plantar flexion in a jog - so feet read as pointed paddles at broadcast
distance (owner, 6 Dec 2026). The foot's rotation is clamped to 35 degrees down in gait (55 in strikes of the ball) and 25 up (25 / 20 off-axis); ankle
positions are unchanged. Then the clip manifest and motion features are rebuilt (the features use the toes).
Idempotent; Tools/add_capture_clips.py runs it on new moves.

    python3 Tools/clamp_ankles.py [--no-post]
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ARENA = os.path.dirname(HERE)
sys.path.insert(0, os.path.abspath(os.path.join(ARENA, "..", "sprite_forge")))

from sforge import jointlimits as JL  # noqa: E402

CLIPS = os.path.join(ARENA, "Data", "models", "soccer_clips.glb")        # the clips are their own file (#557)
FILES = [CLIPS] if os.path.exists(CLIPS) else [os.path.join(ARENA, "Data", "models", n)
                                                 for n in ("soccer_player.glb", "soccer_player_web.glb")]
RIG_JSON = os.path.join(ARENA, "Data", "soccer_rig.json")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-post", action="store_true", help="skip the clip manifest and motion features")
    a = ap.parse_args(argv)
    for f in FILES:
        if os.path.exists(f):
            JL.clamp_rotations(f, JL.ANKLE_LIMITS, log=lambda m, f=f: print(os.path.basename(f) + " strikes: " + m),
                               only=JL.is_strike)
            JL.clamp_rotations(f, JL.ANKLE_LIMITS_GAIT, log=lambda m, f=f: print(os.path.basename(f) + " gait: " + m),
                               only=lambda c: not JL.is_strike(c))
    JL.clamp_rig_json(RIG_JSON, JL.ANKLE_LIMITS, only=JL.is_strike)
    JL.clamp_rig_json(RIG_JSON, JL.ANKLE_LIMITS_GAIT, only=lambda c: not JL.is_strike(c))
    if not a.no_post:
        for cmd in (["Tools/bake_clip_manifest_v2.py", "Data/clips/clip_manifest.json", "Data/models/soccer_clips.glb"],
                    ["Tools/build_motion_features.py"]):
            subprocess.run([sys.executable] + cmd, cwd=ARENA, check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
