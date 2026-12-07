#!/usr/bin/env python3
"""#734: every texture the game draws is imported with mipmaps.

The pitch lines, kit patterns, shirt names and numbers and skin detail were imported without them: minified at
broadcast distance they shimmered and stair-stepped (the grainy, blocky look the owner reported against eFootball).
Exit 1 and list the files when any Data/**.import texture has mipmaps/generate=false."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
bad = []
for imp in sorted((ROOT / "Data").rglob("*.import")):
    t = imp.read_text(encoding="utf-8", errors="replace")
    if 'importer="texture"' in t and "mipmaps/generate=false" in t:
        bad.append(str(imp.relative_to(ROOT)))
if bad:
    print("textures imported without mipmaps (set mipmaps/generate=true):")
    for b in bad:
        print("  " + b)
    sys.exit(1)
print("check_texture_mipmaps: every Data texture import has mipmaps")
