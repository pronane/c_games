"""Paint the kits of generated heroes flat (sforge.kit_clean.blank_kit) and refresh their provenance.  No credits.

    python tools/blank_kits.py --sport soccer
"""
import argparse
import hashlib
import json
import os
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, HERE)
from sforge import headfit as HF  # noqa: E402
from sforge import kit_clean as KC  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0]); ap.add_argument("--sport", default="soccer"); a = ap.parse_args()
    marks = json.load(open(os.path.join(HERE, "game_packs", "meshy", "head_marks_%s.json" % a.sport)))["marks"]
    for i, m in marks.items():
        d = os.path.join(HERE, "library_owned", "src", "meshy", "hero", a.sport, i)
        chin = HF.HERO_H - .14 + (HF.FACE_PX / 2 - m["chin_px"]) * HF.FACE_WORLD / HF.FACE_PX
        rec = KC.blank_kit(d, chin); p = os.path.join(d, "provenance.json"); j = json.load(open(p))
        j["kit_blank"] = rec; j.pop("kit_clean", None)
        j["files"] = {f: hashlib.sha256(open(os.path.join(d, f), "rb").read()).hexdigest() for f in sorted(os.listdir(d)) if f not in ("provenance.json", "prompts.json", "review_sheet.png")}
        json.dump(j, open(p, "w"), indent=1); print(i, rec["texels_flattened"], rec["glb_images"])


if __name__ == "__main__":
    main()
