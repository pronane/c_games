#!/usr/bin/env python3
"""The FC 25 look map step for Data/models/soccer_player.glb (Sprite Forge v11.46, #546).

Runs last in the rebuild chain (tailor_soccer_player.py --src -> add_identities.py -> add_lods.py -> clips_from ->
add_pitchside.py -> this; Tools/rebuild_soccer_player.py runs them all):

  * kit maps from Meshy Retexture (sprite_forge/library_owned/src/meshy/textures) - one recolourable set per
    garment: grey detail (in material extras for the kit shader's team tint), normal with baked folds, ORM - and
    the decal atlas, wired into the jersey / shorts / socks / boots materials with KHR_texture_transform;
  * the Meshy boot prop (library_owned/src/meshy/props/boot) in place of the tailored boots, on every identity,
    with its LODs; Data/textures/kit/kit_detail.png's boot mask (G) redrawn for its layout;
  * per identity: 2K skin albedo, its own normal and ORM (the face untouched);
  * hair cards in place of the shells (short, afro, ponytail, buzz), their LODs, the shells' LOD nodes dropped;
  * every _lod2 node on a copy of its material without the normal map;
  * the model's own clips dropped: Data/models/soccer_clips.glb holds them for every model (#557);
  * Data/models/soccer_player_web.glb, the web LOD file (LOD1 first, maps <= 512, byte weights);
  * the budgets (#546: desktop <= 120 MB, web <= 25 MB, LOD0 <= 45k triangles, hair cards <= 3k) - a breach fails;
  * the manifest: the materials list regenerated from the GLB, the LOD rows for hair / hairinner / boots, "fc25_look".

    python3 Tools/add_look_maps.py            # in place (refuses a GLB that already has the look)
    python3 Tools/add_look_maps.py --check    # budgets of the current files only
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ARENA = os.path.dirname(HERE)
SF = os.path.abspath(os.path.join(ARENA, "..", "sprite_forge"))
sys.path.insert(0, SF)

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402

from sforge import lookbuild as LB  # noqa: E402
from sforge import lookprops as LP  # noqa: E402
from sforge import tailor as T  # noqa: E402
from sforge.glbpack import read_glb  # noqa: E402

GLB = os.path.join(ARENA, "Data", "models", "soccer_player.glb")
CLIPS = os.path.join(ARENA, "Data", "models", "soccer_clips.glb")
WEB = os.path.join(ARENA, "Data", "models", "soccer_player_web.glb")
MANIFEST = os.path.join(ARENA, "Data", "soccer_player_manifest.json")
WEB_IDENTITIES = 9      # the web file ships the nine squad identities; synthetic people (v9_ ...) are desktop only (#736)
KIT_DETAIL = os.path.join(ARENA, "Data", "textures", "kit", "kit_detail.png")
SKIN_SRC = os.path.join(ARENA, "Data", "source", "young_lightskinned_male_diffuse.png")
MESHY = os.path.join(SF, "library_owned", "src", "meshy", "textures")
BOOT = os.path.join(SF, "library_owned", "src", "meshy", "props", "boot")


def has_look(path):
    j, _ = read_glb(path)
    return "look" in j.get("asset", {}).get("extras", {})


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--glb", default=GLB)
    ap.add_argument("--web", default=WEB)
    ap.add_argument("--check", action="store_true", help="report the budgets of the current files, change nothing")
    ap.add_argument("--keep-maps", help="keep the generated maps in this folder (default: a temporary one)")
    a = ap.parse_args()
    man = json.load(open(MANIFEST))
    pre = man.get("variant_prefixes", ["v0_"])
    if a.check:
        rep, fails = LB.budgets(a.glb, a.web, pre)
        print(json.dumps(rep, indent=1))
        print("budgets:", "OK" if not fails else fails)
        return 1 if fails else 0
    if has_look(a.glb):
        print("%s already has the look (asset extras 'look'); run the rebuild chain from an untailored GLB" % a.glb)
        return 1
    with tempfile.TemporaryDirectory() as td:
        look = a.keep_maps or os.path.join(td, "look")
        meta = LB.build_maps(a.glb, look, MESHY, SKIN_SRC, pre, boot_prop=BOOT if os.path.isdir(BOOT) else None)
        styles = LB.apply_look(a.glb, a.glb, look, pre)
    from sforge import clipsplit as CS
    if os.path.isfile(CLIPS) and CS.has_clips(a.glb):                 # the clips are their own file (#557)
        CS.model_glb(a.glb, a.glb)
        print("dropped the model's own clips: %s holds them" % os.path.basename(CLIPS))
    if os.path.isdir(BOOT) and os.path.isfile(KIT_DETAIL):           # the shader's boot mask for the Meshy layout
        det = np.asarray(Image.open(KIT_DETAIL).convert("RGB")).copy()
        boots = T.read_parts(a.glb, pre[0])["boots"]
        g = LP.boot_detail(boots, det.shape[0])
        x0, y0 = int(.5 * det.shape[1]), int(.75 * det.shape[0])
        det[y0:, x0:, 1] = (g[y0:, x0:] * 255).astype(np.uint8)
        Image.fromarray(det).save(KIT_DETAIL, optimize=True)
        print("wrote %s (boot mask for the Meshy boot)" % KIT_DETAIL)
    LB.web_split(a.glb, a.web, web_identities=WEB_IDENTITIES)
    rep, fails = LB.budgets(a.glb, a.web, pre)
    print("desktop %.1f MB, web %.1f MB, LOD0 max %d tris" % (rep["desktop_mb"], rep["web_mb"], max(rep["lod0_tris"].values())))
    man["materials"] = [m.get("name") for m in read_glb(a.glb)[0].get("materials", [])]
    rows = man.setdefault("lod", {}).setdefault("parts", {})
    rows.update({"hair": [1, 0], "hairinner": [1, 1], "boots": [1, 1]})   # hair cards: one reduced level (no _lod2)
    man["fc25_look"] = {"sprite_forge": "v11.46 sforge.lookmaps / haircards / lookprops / lookbuild", "issue": 546,
                        "hair_styles": {k.rstrip("_"): v for k, v in styles.items()}, "web_glb": os.path.relpath(a.web, os.path.join(ARENA, "Data")),
                        "boot_prop": "meshy" if meta.get("boot_prop") else "tailored",
                        "budgets": {"desktop_mb": round(rep["desktop_mb"], 1), "web_mb": round(rep["web_mb"], 1),
                                    "lod0_tris_max": int(max(rep["lod0_tris"].values()))}}
    with open(MANIFEST, "w") as f:
        json.dump(man, f, indent=1)
    if fails:
        print("BUDGETS FAILED:", fails)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
