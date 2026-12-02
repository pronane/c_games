#!/usr/bin/env python3
"""Validate Gaelic Football 3D PBR textures, jersey/shorts numbers, and county crest shader wiring."""
import os
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEX_DIR = os.path.join(ROOT, "assets", "textures")
STADIUM_C = os.path.join(ROOT, "src", "stadium.c")
MAIN_C = os.path.join(ROOT, "src", "main.c")


def check_png(path, min_w=256, min_h=256):
    assert os.path.isfile(path), f"Missing PNG: {path}"
    with open(path, "rb") as f:
        assert f.read(8) == b"\x89PNG\r\n\x1a\n", f"Bad PNG sig: {path}"
        ln, ct = struct.unpack(">I4s", f.read(8))
        assert ct == b"IHDR"
        w, h, bd, col, _, _, _ = struct.unpack(">IIBBBBB", f.read(ln))
        assert w >= min_w and h >= min_h and bd == 8 and col in (2, 6), (path, w, h, bd, col)


def main():
    for name in ("kit_home.png", "kit_away.png", "kit_gk_home.png", "kit_gk_away.png",
                 "kit_referee.png", "kit_umpire.png", "kit_normal.png", "kit_rough_ao.png", "turf_normal.png"):
        check_png(os.path.join(TEX_DIR, name), 256, 256)

    with open(STADIUM_C) as f:
        st = f.read()
    for sym in ("uNormalMap", "uRoughAoMap", "uHasNormalMap", "uHasRoughAoMap",
                "uCountyId", "uShirtNum", "jerseyNumFill", "kitRough", "uKitPart",
                "uCountyId == 0", "uCountyId == 1", "uCountyId == 2", "uCountyId == 3",
                "fragLocalPos.y < 0.88"):
        assert sym in st, f"Missing {sym} in Gaelic_Football_3d/src/stadium.c"

    with open(MAIN_C) as f:
        mc = f.read()
    assert "countyId" in mc and "setCharacterShaderUniforms" in mc and "setCharacterKitPart" in mc
    assert "GAA_WEATHER_DAY" in mc and "GAA_WEATHER_FLOODLIGHT" in mc and "GAA_WEATHER_RAIN" in mc and "GAA_WEATHER_OVERCAST" in mc
    print("Gaelic Football PBR render & crest/number shader checks passed.")


if __name__ == "__main__":
    main()
