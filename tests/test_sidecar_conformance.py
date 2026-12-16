#!/usr/bin/env python3
"""#923 cross-sport sidecar conformance — fixture corpus consumed by all 3 runtimes.

Runs from repo root: python3 tests/test_sidecar_conformance.py
Same 5 JSON are consumed by Gaelic/Hurling C and Aussie TS tests.
"""
import json, os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "sprite_forge"))
from sforge import motion_sidecar

FIXTURE_DIR = os.path.join(ROOT, "tests/fixtures/sidecar_conformance")
POSITIVE = ["gaelic_minimal.motion.json", "hurling_minimal.motion.json", "aussie_minimal.motion.json"]
NEGATIVE_MALFORMED = "malformed.json"
NEGATIVE_BAD_HASH = "bad_hash.json"
TOLS = {"radius_m": 0.0001, "clearance_m": 0.0001, "stride_m": 0.001, "cadence_spm": 0.5, "contact_time_s": 0.01}

FAILS = []
def check(cond, msg):
    if not cond:
        FAILS.append(msg); print("  FAIL", msg)
    else:
        print("  ok  ", msg)

def main():
    # 1. positives validate + tolerances
    for name in POSITIVE:
        path = os.path.join(FIXTURE_DIR, name)
        d = json.load(open(path, encoding="utf-8"))
        errs = motion_sidecar.validate(d)
        check(not errs, f"{name} validates: {errs[:2] if errs else 'ok'}")
        check(d.get("schema") == "sforge.motion_sidecar/1", f"{name} schema")
        # hash
        check(d.get("content_sha256") == motion_sidecar.content_hash({k:v for k,v in d.items() if k!="content_sha256"}), f"{name} hash")
        # tolerances example
        check(abs(d["ball"]["radius_m"] - (0.0365 if "hurling" in name else 0.11)) < TOLS["radius_m"], f"{name} ball radius within tol")
        check(0.012 - TOLS["clearance_m"] <= d["ball"]["clearance_m"] <= 0.06 + TOLS["clearance_m"], f"{name} clearance in range")
        for act, e in d["actions"].items():
            cm = d["clips"][e["clip"]]
            check(0 <= e["contact_frame"] < cm["frames"], f"{name} {act} contact_frame in range")

    # 2. negatives
    mal = open(os.path.join(FIXTURE_DIR, NEGATIVE_MALFORMED), encoding="utf-8").read()
    try:
        json.loads(mal)
        check(False, "malformed.json should not parse")
    except: check(True, "malformed.json not parseable (negative)")
    bad = json.load(open(os.path.join(FIXTURE_DIR, NEGATIVE_BAD_HASH), encoding="utf-8"))
    check(bad.get("content_sha256") != motion_sidecar.content_hash({k:v for k,v in bad.items() if k!="content_sha256"}), "bad_hash.json hash mismatch (negative)")

    # 3. provenance exact-match
    for name in POSITIVE:
        d = json.load(open(os.path.join(FIXTURE_DIR, name), encoding="utf-8"))
        check(d["provenance"]["profile"] in ("gaelic","hurling","aussie"), f"{name} profile exact-match")
        check(d["provenance"]["source_glb"].endswith(".glb"), f"{name} source_glb basename")

    if FAILS: print(f"conformance FAILED ({len(FAILS)})"); return 1
    print("sidecar conformance (Python) passed.")
    return 0
if __name__ == "__main__": sys.exit(main())
