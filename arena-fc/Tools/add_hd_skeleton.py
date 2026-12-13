#!/usr/bin/env python3
"""Grow Data/models/soccer_player.glb from Arena's 18-bone skeleton into the 63-bone HD game skeleton
(Sprite Forge sforge.hdskel: clavicles, twist bones, 15 finger bones a hand, toes, jaw, eyes - joints from
MakeHuman's CC0 default skeleton, fitted to the player's own hands, feet and face; weights split from the 18-bone
skin).  The 18 core bones keep their names and places, so every clip plays unchanged; SoccerClipRig.DriveHdBones
drives the new ones.  Idempotent: an HD player is left as it is.

  python3 Tools/add_hd_skeleton.py [--glb Data/models/soccer_player.glb]

Run it after any step that rebuilds the player's skin from 18 bones (build_soccer_player.py, add_identities.py).
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ARENA = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ARENA, "..", "sprite_forge"))
from sforge import hdskel  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--glb", default=os.path.join(ARENA, "Data", "models", "soccer_player.glb"))
    a = ap.parse_args()
    rep = hdskel.upgrade_glb(a.glb)
    if rep.get("already_hd"):
        print("already HD:", a.glb)
    else:
        print("HD skeleton: %d bones, fitted on %s" % (rep["bones"], rep["identity"]))


if __name__ == "__main__":
    main()
