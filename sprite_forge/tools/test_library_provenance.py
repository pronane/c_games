#!/usr/bin/env python3
"""#830 provenance tests: prompts and face provenance recorded in the library manifest.

    python tools/test_library_provenance.py

1 the shipped tree audits clean (library licences, Meshy prompts manifest, ingests)
2 the prompts manifest covers every Meshy clip and matches the prompt catalogues
3 a clip with no prompt record is a gap; drifted prompt text is a gap
4 a roster player without face provenance is a gap; a full one passes
5 default rosters carry synthetic look keys for every player (the face data
  the provenance record points at)
"""
from __future__ import annotations

import json
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))
R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-70s %s" % ("PASS" if ok else "FAIL", name, detail))


import check_library_provenance as CLP  # noqa: E402
from sforge import roster as RS  # noqa: E402


def main():
    gaps = []
    CLP.check_library(gaps)
    n = CLP.check_owned_clips(gaps)
    CLP.check_ingested(gaps)
    rec("1 the shipped tree audits clean (0 gaps)", not gaps, "; ".join(gaps[:3]))
    rec("2 prompts manifest covers every Meshy clip (%d)" % n, n >= 300 and not gaps)

    tmp = tempfile.mkdtemp()
    try:
        man = json.load(open(CLP.MANIFEST))
        name = sorted(man["clips"])[0]
        # drift: same file, different prompt text
        drift = os.path.join(tmp, "prompts_manifest.json")
        m2 = json.loads(json.dumps(man))
        m2["clips"][name]["prompt"] = "DRIFTED"
        json.dump(m2, open(drift, "w"))
        old = CLP.MANIFEST
        CLP.MANIFEST = drift
        g = []
        CLP.check_owned_clips(g)
        CLP.MANIFEST = old
        rec("3a drifted prompt text is a gap", any("drifted" in x for x in g), str(g[:2]))
        # missing record
        m3 = json.loads(json.dumps(man))
        del m3["clips"][name]
        json.dump(m3, open(drift, "w"))
        CLP.MANIFEST = drift
        g = []
        CLP.check_owned_clips(g)
        CLP.MANIFEST = old
        rec("3b a clip with no prompt record is a gap", any("no prompt record" in x for x in g), str(g[:2]))

        good_player = dict(name="home_1", look=dict(hair_style="short01", nose_size=0.2),
                           face_provenance=dict(generator="sprite_forge roster look_for (parametric MakeHuman keys)",
                                                look=dict(hair_style="short01", nose_size=0.2),
                                                synthetic=True, no_real_likeness=True))
        doc = dict(players=[good_player], face_notice="Every face is synthetic.")
        p = os.path.join(tmp, "roster_good.json")
        json.dump(doc, open(p, "w"))
        g = []
        CLP.check_roster(p, g)
        rec("4a a roster with face provenance passes", not g, str(g))
        doc = dict(players=[dict(name="home_1", look=dict(hair_style="short01"))])
        p = os.path.join(tmp, "roster_bad.json")
        json.dump(doc, open(p, "w"))
        g = []
        CLP.check_roster(p, g)
        rec("4b a roster without face provenance is a gap", len(g) >= 2, str(g))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    r = RS.default_roster("aussie_rules")
    looks = [p.get("look") for p in r["players"]]
    rec("5 every default-roster player carries synthetic look keys",
        bool(looks) and all(looks) and all("nose_size" in (lk or {}) for lk in looks),
        "%d players" % len(looks))

    # 6 ingestion provenance round-trip on a tmp library
    from sforge.library import Library
    tmp = tempfile.mkdtemp()
    try:
        img = os.path.join(tmp, "ref.png")
        with open(img, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + b"\x00" * 16)
        lib = Library(os.path.join(tmp, "lib"))
        k, n, _rec, _rep = lib.add_file(os.path.join(HERE, "testdata", "gaelic_squad_skintight.glb"),
                                        "ingest_probe", kind="rigs",
                                        licence=dict(spdx="CC0-1.0", custom_text="", author="Sprite Forge tests",
                                                     source_url="", redistribution="yes", attribution="",
                                                     notes="test fixture", ml_training="unknown"),
                                        tool="Meshy Image-to-3D", prompt="a test athlete",
                                        source_images=[img])
        lib.scan(import_inbox=False)
        src = json.load(open(os.path.join(lib.dir, k, n, "source.json")))
        rec("6a ingested asset records generator + prompt + reference images",
            src.get("generator") == "Meshy Image-to-3D" and src.get("prompt") == "a test athlete"
            and [r["name"] for r in src.get("reference_images", [])] == ["ref.png"]
            and os.path.isfile(os.path.join(lib.dir, k, n, "reference", "ref.png")), str(sorted(src)))
        g = []
        CLP.check_library(g, lib_root=lib.dir)
        rec("6b a recorded ingestion audits clean", not g, "; ".join(g[:3]))
        try:
            lib.add_file(os.path.join(HERE, "testdata", "gaelic_squad_skintight.glb"),
                         "tool_only", kind="rigs", tool="Rodin")
            rec("6c a generator without prompt or reference images is refused", False, "no error raised")
        except ValueError as e:
            rec("6c a generator without prompt or reference images is refused", "prompt" in str(e), str(e))
        # generator without prompt: hand-edit the record, expect a gap
        src.pop("prompt")
        src.pop("reference_images")
        json.dump(src, open(os.path.join(lib.dir, k, n, "source.json"), "w"))
        g = []
        CLP.check_library(g, lib_root=lib.dir)
        rec("6d the audit flags a generator record with no prompt", any("without prompt" in x for x in g), str(g[:2]))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    n_ok = sum(1 for _n, ok, _d in R if ok)
    print("\n%d/%d checks passed." % (n_ok, len(R)))
    return 0 if n_ok == len(R) else 1


if __name__ == "__main__":
    sys.exit(main())
