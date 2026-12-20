#!/usr/bin/env python3
"""Fixture-level regression for tools/check_library_provenance.py (#830).

test_library_provenance.py pins the manifest/roster rules by importing the
audit module; this suite drives the tool end-to-end on throwaway libraries
so the library walk itself cannot drift:

* ingested asset with generator + prompt        -> ok
* ingested asset with generator, no prompt      -> GAP (#830 provenance rule)
* authored sample name (old exemption rule)     -> ok
* resolvable native asset (name in a builder)   -> ok
* non-sample asset with no records at all       -> GAP "unknown origin"
* missing library.json                          -> GAP (fail-closed)
* the shipped library                           -> exit 0
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(HERE, "check_library_provenance.py")
SF_ROOT = os.path.dirname(HERE)

LIC = dict(spdx="CC0-1.0", custom_text="", author="test", source_url="",
           redistribution="unknown", attribution="", notes="")


def _write(path, obj):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(obj, f)


def _run(library_root, *extra):
    r = subprocess.run([sys.executable, CHECK, "--library", library_root, *extra],
                       capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def _fixture_library(tmp, assets):
    root = os.path.join(tmp, "library")
    manifest = []
    for kind, name, rig, source in assets:
        if kind == "kits":
            base = os.path.join(root, "kits")
            os.makedirs(base, exist_ok=True)
            _write(os.path.join(base, name + ".json"),
                   dict(rig, name=name, kind="kits", licence=LIC))
            manifest.append(dict(kind=kind, name=name,
                                 path=os.path.join("kits", name + ".json")))
        else:
            d = os.path.join(root, kind, name)
            _write(os.path.join(d, "rig.json"), rig)
            _write(os.path.join(d, "licence.json"), LIC)
            if source is not None:
                _write(os.path.join(d, "source.json"), source)
            manifest.append(dict(kind=kind, name=name, path=os.path.join(kind, name)))
    _write(os.path.join(root, "library.json"),
           dict(format="library", version=2, assets=manifest))
    return root


def main():
    fails = 0
    tmp = tempfile.mkdtemp(prefix="prov_audit_")

    def expect(label, cond, detail=""):
        nonlocal fails
        if not cond:
            fails += 1
            print("FAIL: %s %s" % (label, detail))

    try:
        # 1. ingested with generator + prompt -> ok
        ok_lib = _fixture_library(tmp, [("rigs", "prov_striker", {"meta": {}}, {
            "sha256": "0" * 64, "imported": "2026-12-19T00:00:00Z",
            "generator": "meshy", "prompt": "footballer, kit"})])
        rc, out = _run(ok_lib)
        expect("ingested-with-prompt should pass", rc == 0, "rc=%d\n%s" % (rc, out))

        # 2. ingested with generator but no prompt/reference -> GAP (#830 rule)
        bad_lib = _fixture_library(tmp, [("rigs", "prov_striker2", {"meta": {}}, {
            "sha256": "0" * 64, "imported": "2026-12-19T00:00:00Z", "generator": "meshy"})])
        rc, out = _run(bad_lib)
        expect("generator-without-prompt must be a gap",
               rc == 1 and "without prompt" in out, "rc=%d\n%s" % (rc, out))

        # 3. authored sample name -> ok (pinned old exemption rule)
        nat_lib = _fixture_library(tmp, [("rigs", "sample_provtest", {"meta": {}}, None)])
        rc, out = _run(nat_lib)
        expect("authored sample name should pass", rc == 0, "rc=%d\n%s" % (rc, out))

        # 4. non-sample name referenced by an in-repo builder -> ok (native origin)
        res_lib = _fixture_library(tmp, [("props", "sport_hurley",
                                          {"meta": {"source_file": "sport_hurley.glb"}}, None)])
        rc, out = _run(res_lib)
        expect("name resolvable to a builder should pass", rc == 0, "rc=%d\n%s" % (rc, out))

        # 5. non-sample asset with no records at all -> GAP "unknown origin"
        unk_lib = _fixture_library(tmp, [("rigs", "zz_unsourced_asset_99", {"meta": {}}, None)])
        rc, out = _run(unk_lib)
        expect("unknown origin must be a gap",
               rc == 1 and "unknown origin" in out, "rc=%d\n%s" % (rc, out))

        # 6. missing manifest -> fail-closed gap, not a silent pass
        rc, out = _run(os.path.join(tmp, "nope"))
        expect("missing manifest must fail", rc != 0 and "missing" in out,
               "rc=%d\n%s" % (rc, out))

        # 7. the shipped library audits clean (current state pinned)
        rc, out = _run(os.path.join(SF_ROOT, "library"))
        expect("shipped library must pass", rc == 0, "rc=%d\n%s" % (rc, out))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    if fails:
        print("library provenance fixture tests FAILED (%d)" % fails)
        return 1
    print("library provenance fixture tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
