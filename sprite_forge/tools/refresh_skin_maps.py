#!/usr/bin/env python3
"""Rebuild named identities' skin maps (albedo, normal, ORM) from their current skin atlas, in place (#758).

A face swapped into an existing slot (tools/synth_squad.py --replace --template-self) brings a new skin atlas, but the
slot's normal and ORM maps were baked from the old face: its painted hair and beard edges stayed in the relief and
shaded the new face in hard-edged patches (19 Dec CPU renders). This reruns lookmaps.identity_skins - the same step
the look build uses - for just those identities and swaps the three images in place, each kept at its own size and
format.

    python3 sprite_forge/tools/refresh_skin_maps.py --glb GAME/Data/models/soccer_player.glb --ids v0,v1,v14 \
        --source GAME/Data/source/young_lightskinned_male_diffuse.png
"""
from __future__ import annotations

import argparse
import io
import os
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from sforge import lookmaps as LM  # noqa: E402
from sforge.tailor import replace_parts  # noqa: E402

def _encode_like(path, old_raw):
    """The new map's bytes in the old image's size and format (JPEG albedo, PNG normal / ORM)."""
    old = Image.open(io.BytesIO(old_raw))
    new = Image.open(path).convert(old.mode if old.mode in ("RGB", "RGBA", "L") else "RGB")
    if new.size != old.size:
        new = new.resize(old.size, Image.LANCZOS)
    out = io.BytesIO()
    if (old.format or "PNG") == "JPEG":
        new.convert("RGB").save(out, "JPEG", quality=95, subsampling=0)
    else:
        new.save(out, "PNG")
    return out.getvalue()


# the clean-shaven synthetic squad's body relief (owner, 19 Dec: legs "pock marked and grainy, no definition"):
# the definition comes from the body's shape (synthpeople.ATHLETE_MACROS), not from dents in the normal map
BODY_RELIEF = .3


def refresh(glb, ids, source_png, log=print, body_relief=BODY_RELIEF):
    imgs = LM.glb_images(glb)
    with tempfile.TemporaryDirectory() as td:
        meta = LM.identity_skins(glb, source_png, td, ids, log=log, body_relief=body_relief)
        new = {}
        for ident, r in meta["identities"].items():
            for kind, suffix in (("albedo", ""), ("normal", "_normal"), ("orm", "_orm")):
                key = "skin_%s%s" % (ident, suffix)
                if key in imgs:
                    new[key] = _encode_like(os.path.join(td, r["files"][kind]), imgs[key])
        replace_parts(glb, glb, {}, image_filter=lambda i, im, raw: new.get(im.get("name")))
    return sorted(new)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", required=True)
    ap.add_argument("--ids", required=True, help="comma list, e.g. v0,v1,v14")
    ap.add_argument("--source", required=True, help="the 2K MakeHuman source skin the game's look was built from "
                    "(fine body detail), e.g. GAME/Data/source/young_lightskinned_male_diffuse.png")
    ap.add_argument("--body-relief", type=float, default=BODY_RELIEF, help="the body's normal-map relief (1 = the "
                    "look build's own; the clean squad's legs read pock-marked at 1)")
    a = ap.parse_args(argv)
    done = refresh(a.glb, a.ids.split(","), a.source, body_relief=a.body_relief)
    print("refreshed %d maps: %s" % (len(done), ", ".join(done)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
