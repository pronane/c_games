#!/usr/bin/env python3
"""#830 shotlist / review-packet tests.

    python tools/test_review_shotlist.py

1 the spec covers the #830 acceptance captures for every sport
2 --emit writes the skeleton: README + one sidecar per sport x shot
3 --audit flags missing shots; --require-all fails on them
4 fully captured shots audit clean (captured date in the sidecar required)
5 the packet never claims acceptance: empty verdict columns + the human-review rule
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "tools"))
R = []


def rec(name, ok, detail=""):
    R.append((name, bool(ok), detail))
    print("%-5s %-70s %s" % ("PASS" if ok else "FAIL", name, detail))


TOOL = os.path.join(HERE, "tools", "check_review_shotlist.py")


def run(*args):
    return subprocess.run([sys.executable, TOOL] + list(args), capture_output=True, text=True).returncode


def main():
    spec = json.load(open(os.path.join(HERE, "review_shotlist.json"), encoding="utf-8"))
    ids = [s["id"] for s in spec["shots"]]
    rec("1 spec covers close-up, broadcast, action, identity, faces, performance for 3 sports",
        set(ids) >= {"closeup", "broadcast", "action", "identity_sheet", "face_grid", "performance"}
        and spec["sports"] == ["gaelic", "aussie", "hurling"], str(ids))

    tmp = tempfile.mkdtemp()
    try:
        root = os.path.join(tmp, "captures")
        run("--emit", root)
        ok = os.path.isfile(os.path.join(root, "README.md"))
        n = 0
        for sport in spec["sports"]:
            for shot in spec["shots"]:
                side = os.path.join(root, sport, shot["id"] + ".meta.json")
                ok = ok and os.path.isfile(side)
                n += os.path.isfile(side)
        rec("2 emit writes README + every sport x shot sidecar", ok and n == 18, "%d sidecars" % n)

        rc_missing = run("--audit", root, "--require-all")
        rc_ok = run("--audit", root)
        rec("3 audit flags missing shots; --require-all fails on them",
            rc_missing == 1 and rc_ok == 0, "rc require-all=%s plain=%s" % (rc_missing, rc_ok))

        # capture everything for gaelic only, then everything
        def capture(sport, shot_id, ext="png"):
            with open(os.path.join(root, sport, shot_id + "." + ext), "wb") as f:
                f.write(b"\x89PNG\r\n\x1a\n" + b"\x00" * 8)
            side = os.path.join(root, sport, shot_id + ".meta.json")
            r = json.load(open(side))
            r["captured"] = "2026-12-01"
            r["device"] = "test-rig"
            r["provenance"] = "test fixture"
            json.dump(r, open(side, "w"))
        for shot in spec["shots"]:
            capture("gaelic", shot["id"], shot["accepts"][0])
        rc = run("--audit", root, "--require-all")
        rec("3b a captured sidecar without a captured date is a gap too",
            rc == 1, "rc=%s (other sports still missing)" % rc)
        for sport in ("aussie", "hurling"):
            for shot in spec["shots"]:
                capture(sport, shot["id"], shot["accepts"][0])
        rc = run("--audit", root, "--require-all")
        rec("4 fully captured shots audit clean", rc == 0, "rc=%s" % rc)

        run("--packet", root)
        pk = open(os.path.join(root, "review_packet.md"), encoding="utf-8").read()
        rec("5 packet never claims acceptance (empty verdicts + human-review rule)",
            "| gaelic | closeup | 2026-12-01 | test-rig | test fixture |  |  |  |  |" in pk
            and "never marks a shot accepted" in pk
            and "human verdict" in pk, "rows=%d" % pk.count("| gaelic |"))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    n_ok = sum(1 for _n, ok, _d in R if ok)
    print("\n%d/%d checks passed." % (n_ok, len(R)))
    return 0 if n_ok == len(R) else 1


if __name__ == "__main__":
    sys.exit(main())
