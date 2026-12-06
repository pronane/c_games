#!/usr/bin/env python3
"""Rebuild Data/models/soccer_player.glb from an untailored squad GLB, in the documented order (#546):

    tailor_soccer_player.py --src  ->  add_identities.py  ->  add_lods.py  ->  clips_from  ->  add_pitchside.py
    ->  add_look_maps.py

`clips_from` takes every clip of the GLB as it was before the rebuild (Meshy, mocap, pitch-side ...) onto the
rebuilt meshes, so a rebuild never loses clips.  The untailored source is the GLB from before tailoring landed
(git 8f34012^1) unless --src names another.

    python3 Tools/rebuild_soccer_player.py
    python3 Tools/rebuild_soccer_player.py --src OLD.glb
    python3 Tools/rebuild_soccer_player.py --squad PEOPLE.glb    # + synthetic people (Sprite Forge synth_squad,
                                                                  #   tools/squad_subset.py), desktop only (#736)
"""
from __future__ import annotations

import argparse
import os
import shutil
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
    ap.add_argument("--squad", help="a squad GLB of extra identities (v9_ ...) to add after the nine")
    a = ap.parse_args()
    from sforge import tailor as T
    with tempfile.TemporaryDirectory() as td:
        src = a.src
        if not src:
            src = os.path.join(td, "untailored.glb")
            with open(src, "wb") as f:
                f.write(subprocess.run(["git", "show", "%s:arena-fc/Data/models/soccer_player.glb" % UNTAILORED_REV],
                                       cwd=REPO, check=True, capture_output=True).stdout)
        clips = os.path.join(td, "clips.glb")
        shutil.copy(GLB, clips)                                  # every clip as it is now
        run("Tools/tailor_soccer_player.py", "--src", src)
        run("Tools/add_identities.py")
        if a.squad:
            import re
            from sforge.glbpack import read_glb
            pres = sorted({m.group(1) for nd in read_glb(a.squad)[0]["nodes"]
                           for m in [re.match(r"(v\d+)_body$", nd.get("name", ""))] if m and "mesh" in nd}, key=lambda v: int(v[1:]))
            run("Tools/add_identities.py", "--src", os.path.abspath(a.squad), "--prefixes", ",".join(pres))
        run("Tools/add_lods.py")
        print("\n$ clips_from %s" % clips, flush=True)
        n = T.replace_parts(GLB, GLB, {}, clips_from=clips)
        print("clips carried over (%.1f MB)" % (n / 1e6))
        run("Tools/add_pitchside.py")
        run("Tools/add_look_maps.py")
    return 0


if __name__ == "__main__":
    sys.exit(main())
