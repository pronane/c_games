#!/usr/bin/env python3
"""#557: make Godot store the player GLB's extracted textures VRAM-compressed.

Godot's scene import extracts every image of Data/models/soccer_player*.glb next to it
(soccer_player_<name>.png/.jpg) and imports it lossless, i.e. uncompressed on the GPU: about 22 MB per
2K map with mips, 644 MB for one v11.46 player.  The game loads these imported textures instead of
the GLB's embedded copies (SoccerClipRig.ImportedImages).  This switches them to VRAM compression
(compress/mode=2; normal maps as normal maps, RGTC/BC5).

The settings can't simply be committed: with an .import file present but no image, Godot skips the
extraction.  So, after the first import:

    godot --headless --editor --path . --import --quit      # extracts the images
    python3 Tools/compress_player_textures.py                # flips their import settings
    godot --headless --editor --path . --import --quit      # re-imports them compressed

Prints how many import files it changed; exit 0 even when there is nothing to do.
"""
import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main(root=HERE):
    changed = 0
    files = sorted(glob.glob(os.path.join(root, "Data", "models", "soccer_player_*.png.import"))
                   + glob.glob(os.path.join(root, "Data", "models", "soccer_player_*.jpg.import")))
    for f in files:
        s = open(f).read()
        t = re.sub(r"^compress/mode=\d", "compress/mode=2", s, flags=re.M)
        if "_normal." in os.path.basename(f):
            t = re.sub(r"^compress/normal_map=\d", "compress/normal_map=1", t, flags=re.M)
        if t != s:
            open(f, "w").write(t)
            changed += 1
    print("compress_player_textures: %d of %d player texture imports switched to VRAM compression" % (changed, len(files)))
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
