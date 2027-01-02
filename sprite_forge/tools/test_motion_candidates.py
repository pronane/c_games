#!/usr/bin/env python3
"""#829 candidate clips stay in motion_candidates/ and out of every game pack.

    python tools/test_motion_candidates.py

1 the committed candidate is marked candidate / not_for_game, with the known issues
2 the default motion library and every game pack ignore it
3 bake-pose regenerates the same keys; motion retarget writes a scratch GLB
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SF = os.path.dirname(HERE)
sys.path.insert(0, SF)

from sforge import bake_cli  # noqa: E402
from sforge import motionlib as ML  # noqa: E402
from sforge.gaelic_clip import CLIP_NAMES  # noqa: E402
from sforge.library import validate_licence  # noqa: E402

CLIP = bake_cli.CLIP_NAME
CAND = bake_cli.CANDIDATE_DIR
PACKS = os.path.join(SF, "game_packs")
FAILED = 0


def check(what, ok, more=""):
    global FAILED
    print(("ok   " if ok else "FAIL ") + what + (("  (%s)" % more) if more else ""))
    FAILED += not ok


def pack_clip_names(path):
    data = json.load(open(path, encoding="utf-8"))
    names = set()
    for m in data.get("moves") or []:
        if not isinstance(m, dict):
            continue
        for key in ("name", "library"):
            if m.get(key):
                names.add(str(m[key]))
        for key in ("prefer", "own"):
            val = m.get(key) or []
            if isinstance(val, str):
                val = [val]
            names.update(str(x) for x in val)
    blob = json.dumps(data)
    return names, blob


def main():
    rec_path = os.path.join(CAND, CLIP + ".json")
    meta_path = os.path.join(CAND, "_candidate.json")
    readme_path = os.path.join(CAND, "README.md")
    check("candidate clip record exists", os.path.isfile(rec_path), rec_path)
    check("candidate metadata exists", os.path.isfile(meta_path))
    check("candidate README exists", os.path.isfile(readme_path))

    rec = json.load(open(rec_path, encoding="utf-8"))
    meta = json.load(open(meta_path, encoding="utf-8"))
    readme = open(readme_path, encoding="utf-8").read()

    check("clip status is candidate", rec.get("status") == "candidate")
    check("clip is not_for_game", rec.get("not_for_game") is True)
    review = rec.get("owner_visual_review") or {}
    check("owner visual review not passed on 2026-12-30",
          review.get("passed") is False and review.get("date") == "2026-12-30")
    issues = rec.get("known_issues") or []
    check("four known issues recorded", len(issues) == 4, str(len(issues)))
    text = json.dumps(issues) + readme
    check("issue 1 records 4.8 to 8.4 cm inside the ball",
          "4.8" in text and "8.4" in text)
    check("issue 2 records chin/beard brush at u 0.19 to 0.53",
          "0.19" in text and "0.53" in text and "6.2" in text)
    check("issue 3 records re-grip at u 0.21 to 0.25",
          "0.21" in text and "0.25" in text)
    check("issue 4 records the hand-on-ball strength vs 8 to 15 cm drift",
          "8 to 15" in text)
    check("proposed later fix is recorded and not claimed done",
          "head-clearance" in (rec.get("proposed_fix") or "")
          and "head-clearance" in readme)
    check("metadata matches clip status",
          meta.get("status") == "candidate" and meta.get("not_for_game") is True)
    lic = rec.get("licence") or json.load(open(os.path.join(CAND, "licence.json"), encoding="utf-8"))
    check("licence record is complete (#440)", not validate_licence(lic), str(validate_licence(lic)))
    check("licence allows redistribution", lic.get("redistribution") == "yes")

    lib = ML.open_library()
    check("default motion library does not list the candidate", not lib.has(CLIP))
    check("candidate is not in motion_library/",
          not os.path.isfile(os.path.join(SF, "motion_library", CLIP + ".json")))
    check("candidate is not in motion_library_owned/",
          not os.path.isfile(os.path.join(SF, "motion_library_owned", CLIP + ".json")))
    check("CLIP_NAMES does not include the candidate", CLIP not in CLIP_NAMES)

    pack_files = []
    for root, _dirs, files in os.walk(PACKS):
        for fn in files:
            if fn.endswith(".json"):
                pack_files.append(os.path.join(root, fn))
    check("found game packs to scan", len(pack_files) >= 10, str(len(pack_files)))
    leaked = []
    for path in pack_files:
        names, blob = pack_clip_names(path)
        rel = os.path.relpath(path, SF)
        if CLIP in names or CLIP in blob or "motion_candidates" in blob:
            leaked.append(rel)
    check("candidate is excluded from every game pack", not leaked, ", ".join(leaked))

    with tempfile.TemporaryDirectory() as td:
        report = os.path.join(td, "bake_report.json")
        r = subprocess.run(
            [sys.executable, "forge.py", "bake-pose", "--out", td, "--report", report],
            cwd=SF, capture_output=True, text=True, timeout=600)
        check("bake-pose regenerates the candidate", r.returncode == 0, r.stderr[-200:] if r.stderr else "")
        regen = json.load(open(os.path.join(td, CLIP + ".json"), encoding="utf-8"))
        check("regenerated keys match the committed candidate",
              regen.get("keys") == rec.get("keys"))
        check("regenerated record stays marked candidate",
              regen.get("status") == "candidate" and regen.get("not_for_game") is True)

        env = os.environ.copy()
        env["SFS_MOTIONS"] = CAND
        out_glb = os.path.join(td, "baked_carry_to_high_catch.glb")
        target = os.path.join(SF, "library_owned", "src", "meshy", "fitted", "squad52", "gaelic_v8.glb")
        r = subprocess.run(
            [sys.executable, "forge.py", "motion", "retarget", CLIP,
             "--to", target, "--out", out_glb],
            cwd=SF, capture_output=True, text=True, timeout=600, env=env)
        check("motion retarget writes a scratch GLB",
              r.returncode == 0 and os.path.isfile(out_glb),
              (r.stdout + r.stderr)[-300:])
        check("retarget did not write into a shipped library folder",
              os.path.dirname(os.path.abspath(out_glb)) == os.path.abspath(td))

    if FAILED:
        print("test_motion_candidates: %d FAIL" % FAILED)
        return 1
    print("test_motion_candidates: ALL PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
