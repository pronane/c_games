"""Haircut recipes for Sprite Forge hair shells (#758; owner, 14 Dec: "look at haircuts online, generate synthetic
haircuts and use them via Sprite Forge" - the first shells read as a bowl cut).

A cut is written the way a barber is asked for it, in metres, so the shell (sforge.hairshell) can be generated from
it: how long the top is, where the fade sits and what it finishes at, the fringe, the line-up, the texture.
Barber conventions (public barbering guides, 2026; descriptions only, no images used):

  fade height  where the shortest hair climbs to: low = just above the ear, mid = about eyebrow level / top of the
               ear, high = the temples.  A skin fade finishes at bare skin; a taper only shortens the neckline and
               around the ears and keeps some length at the bottom.
  burst        the fade curves in a half circle round the ear and keeps length at the back of the neck.
  temple fade  tapered from the scalp to ~1 cm over the first ~2 cm from the hairline; the rest 2-5 cm.
  crop         textured crop: top 1.5-3 in (4-8 cm), fringe from mid-forehead to just above the brow;
               French crop: shorter top (1-1.5 in), blunt fringe cut straight across.
  buzz         one clipper guard all over (#1 = 3 mm, #2 = 6 mm, #4 = 13 mm), often tapered at the nape.
  line-up      (edge-up, shape-up) a crisp, geometric hairline with a sharp temple corner.
  curly taper  natural curls on top, clean taper round the temples and neckline; 360 waves: coily hair brushed into
               concentric ripples from the crown, low fade.

Heights in a recipe are above eye level (the hairshell eye frame): the ear's top sits about 2.7 cm below it, the
brows about 2 cm above, the temples about 4.5 cm above.

Visible thickness is not hair length: hair lies down.  `top_thick` is how far the top stands off the scalp
(about a quarter of the top length for a crop, more for curls); `side_thick` above the fade.
"""
from __future__ import annotations

import copy

FADE_TOP = {"none": None, "low": -.015, "mid": .015, "high": .045}   # fade's upper edge, m above eye level

CUTS = {
    # one guard all over, the nape and round the ears tapered
    "buzz_low_taper": dict(texture="straight", top_len=.006, top_thick=.0016, side_thick=.0012,
                           fade="low", skin=False, fringe=0.0, fringe_style="none", line_up=False,
                           coverage=1.0, blond_ok=True),     # opaque: gaps showed the painted scalp (blond on v4)
    # the most worn footballer cut: short textured crop, clean mid fade, short fringe just over the hairline
    "textured_crop_mid_fade": dict(texture="straight", top_len=.04, top_thick=.009, side_thick=.003,
                                   fade="mid", skin=True, fringe=.012, fringe_style="textured", line_up=False,
                                   coverage=1.0),
    # French crop: shorter top, blunt straight fringe, high skin fade
    "french_crop_high_fade": dict(texture="straight", top_len=.03, top_thick=.007, side_thick=.0025,
                                  fade="high", skin=True, fringe=.018, fringe_style="blunt", line_up=False,
                                  coverage=1.0),
    # crew cut: short top, soft taper, no fringe
    "crew_cut_taper": dict(texture="straight", top_len=.02, top_thick=.005, side_thick=.0025,
                           fade="low", skin=False, fringe=0.0, fringe_style="none", line_up=False, coverage=1.0),
    # curls on top, clean taper round the temples and neckline, lined up
    "curly_taper": dict(texture="coily", top_len=.035, top_thick=.012, side_thick=.004,
                        fade="mid", skin=False, fringe=0.0, fringe_style="none", line_up=True, coverage=1.0),
    # short coily hair brushed into 360 waves, low skin fade, lined up
    "waves_low_fade": dict(texture="waves", top_len=.012, top_thick=.004, side_thick=.0025,
                           fade="low", skin=True, fringe=0.0, fringe_style="none", line_up=True, coverage=1.0),
    # temple (Brooklyn) fade: coily top 3 cm, fade only at the temples and nape
    "temple_fade": dict(texture="coily", top_len=.03, top_thick=.010, side_thick=.0045,
                        fade="low", skin=True, fringe=0.0, fringe_style="none", line_up=True, coverage=1.0,
                        burst=True),
    # burst fade round the ear under a textured crop, length kept at the back of the neck
    "burst_fade_crop": dict(texture="straight", top_len=.04, top_thick=.009, side_thick=.0035,
                            fade="mid", skin=True, fringe=.01, fringe_style="textured", line_up=False,
                            coverage=1.0, burst=True),
    # balding: clipped short round the sides and back, nothing on top (the hairline's upper edge at `bald_above`
    # metres over the eyes, about temple height) - the horseshoe a receding head is usually cut to
    "bald_horseshoe_clipper": dict(texture="straight", top_len=.006, top_thick=.0015, side_thick=.0013,
                                   fade="low", skin=False, fringe=0.0, fringe_style="none", line_up=False,
                                   coverage=1.0, bald_above=.036),
}

# the squad's short cuts (identity -> cut); the old shell styles map onto a cut each
# owner, 15 Dec: the original MakeHuman faces (v0-v8) and v14 are replaced by clean-shaven synthetic people
# (sforge.synthpeople clean=True): every one of them wears a Sprite Forge cut on clean skin
IDENTITY_CUTS = {"v0": "textured_crop_mid_fade", "v1": "french_crop_high_fade", "v2": "buzz_low_taper",
                 "v3": "crew_cut_taper", "v4": "french_crop_high_fade", "v5": "curly_taper",
                 "v6": "textured_crop_mid_fade", "v7": "burst_fade_crop", "v8": "crew_cut_taper",
                 "v14": "waves_low_fade", "v16": "waves_low_fade"}
# a second cut per short-haired face, so players sharing a face need not share a haircut (owner, 14 Dec); the game
# picks one of the two per player (Core HairCut.UseAlternate)
IDENTITY_ALT_CUTS = {"v0": "crew_cut_taper", "v1": "textured_crop_mid_fade", "v2": "crew_cut_taper",
                     "v3": "burst_fade_crop", "v4": "buzz_low_taper", "v5": "temple_fade",
                     "v6": "french_crop_high_fade", "v7": "crew_cut_taper", "v8": "textured_crop_mid_fade",
                     "v14": "curly_taper", "v16": "curly_taper"}
STYLE_CUT = {"buzz": "buzz_low_taper", "crop": "textured_crop_mid_fade", "coils": "curly_taper"}


def cut(name_or_dict):
    """A recipe (a copy) by name, or a dict passed through with defaults filled in."""
    if isinstance(name_or_dict, dict):
        c = copy.deepcopy(name_or_dict)
    else:
        name = STYLE_CUT.get(name_or_dict, name_or_dict)
        c = copy.deepcopy(CUTS[name])
        c["name"] = name
    c.setdefault("burst", False)
    c.setdefault("bald_above", None)
    c.setdefault("name", "custom")
    return c
