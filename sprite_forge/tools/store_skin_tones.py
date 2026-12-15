#!/usr/bin/env python3
"""Store each face's skin tone on its skin material (extras.skin_luminance, extras.skin_shading_luminance) (#758).

Owner, 14 Dec: "fix the reason it happened so it doesn't happen again".  The game's face picker and skin shading read
a face's tone from the pixels of its skin atlas, so editing the atlas - a scalp tint (#898), painted hair cleaned off a
scalp - silently moved players onto other faces.  The tone belongs to the face: stored once, the game reads it and
atlas edits cannot move anyone.  Values come from the game's own reading (its --dump-skin-lum lines, so every pick
stays exactly as it was), or, for a face the game has not seen, from the same routine here (32x32 bilinear, the middle
16x16, Rec.709 luminance).  Existing stored values are kept unless --force.

    GAME --headless --path GAME -- --dump-skin-lum > dump.txt
    python3 sprite_forge/tools/store_skin_tones.py --glb GAME/Data/models/soccer_player.glb --from-dump dump.txt
"""
from __future__ import annotations

import argparse
import io
import os
import re
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from sforge import lookmaps as LM  # noqa: E402
from sforge.lookbuild import patch_glb  # noqa: E402


def measure(raw):
    """The game's routine (sforge.skintone.game_luminance)."""
    from sforge.skintone import game_luminance
    return game_luminance(raw)


def read_dump(path):
    """{material: (picker tone, shading tone)} from SKINLUM lines."""
    out = {}
    for line in open(path):
        m = re.match(r"\s*SKINLUM\s+(\S+)\s+(\S+)\s+([-\d.eE]+)\s+([-\d.eE]+)", line)
        if m and float(m.group(3)) >= 0:
            out[m.group(2)] = (float(m.group(3)), float(m.group(4)))
    return out


def store(glb, dump=None, force=False, log=print):
    imgs = LM.glb_images(glb)
    tones = read_dump(dump) if dump else {}
    done = []

    def fix(j):
        for m in j["materials"]:
            name = m.get("name", "")
            if not re.fullmatch(r"skin_v\d+", name):
                continue
            ex = m.setdefault("extras", {})
            if "skin_luminance" in ex and not force:
                continue
            if name in tones:
                pick, shade = tones[name]
                src = "game --dump-skin-lum"
            elif name in imgs and measure(imgs[name]) is not None:
                pick = shade = measure(imgs[name])
                src = "store_skin_tones.measure"
            else:
                continue
            ex.update({"skin_luminance": round(pick, 6), "skin_shading_luminance": round(shade, 6),
                       "skin_tone_source": src, "issue": ex.get("issue", 758)})
            done.append((name, pick, src))
    patch_glb(glb, fix)
    for name, v, src in sorted(done):
        log("%s: %.4f (%s)" % (name, v, src))
    return done


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    ap.add_argument("--from-dump")
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args(argv)
    store(a.glb, a.from_dump, a.force)
    return 0


if __name__ == "__main__":
    sys.exit(main())
