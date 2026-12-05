#!/usr/bin/env python3
"""Rebuild Data/models/soccer_player.glb from an untailored squad GLB, in the documented order (#546):

    tailor_soccer_player.py --src  ->  add_identities.py  ->  add_lods.py  ->  add_pitchside.py  ->  add_look_maps.py

The clips are their own file, Data/models/soccer_clips.glb (#557): a rebuild leaves them alone (add_pitchside
refreshes its own clips there) and add_look_maps drops the old clips the source brought into the model.  The untailored source is the GLB from before tailoring landed
(git 8f34012^1) unless --src names another.

    python3 Tools/rebuild_soccer_player.py
    python3 Tools/rebuild_soccer_player.py --src OLD.glb
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ARENA = os.path.dirname(HERE)
REPO = os.path.dirname(ARENA)
sys.path.insert(0, os.path.abspath(os.path.join(ARENA, "..", "sprite_forge")))
GLB = os.path.join(ARENA, "Data", "models", "soccer_player.glb")
UNTAILORED_REV = "8f34012^1"


def run(*args):
    print("\n$ " + " ".join(args), flush=True)
    subprocess.run([sys.executable] + list(args), cwd=ARENA, check=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src", help="an untailored GLB (default: git %s:arena-fc/Data/models/soccer_player.glb)" % UNTAILORED_REV)
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as td:
        src = a.src
        if not src:
            src = os.path.join(td, "untailored.glb")
            with open(src, "wb") as f:
                f.write(subprocess.run(["git", "show", "%s:arena-fc/Data/models/soccer_player.glb" % UNTAILORED_REV],
                                       cwd=REPO, check=True, capture_output=True).stdout)
        run("Tools/tailor_soccer_player.py", "--src", src)
        run("Tools/add_identities.py")
        run("Tools/add_lods.py")
        run("Tools/add_pitchside.py")
        run("Tools/add_look_maps.py")
    return 0


if __name__ == "__main__":
    sys.exit(main())
