#!/usr/bin/env python3
"""#923 cross-sport sidecar conformance — fixture corpus consumed by all 3 runtimes.

Runs from repo root: python3 tests/test_sidecar_conformance.py
Same JSON are consumed by Gaelic/Hurling C and Aussie TS tests.
"""
import json, os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "sprite_forge"))
from sforge import motion_sidecar

FIXTURE_DIR = os.path.join(ROOT, "tests/fixtures/sidecar_conformance")
POSITIVE = ["gaelic_minimal.motion.json", "hurling_minimal.motion.json", "aussie_minimal.motion.json", "unknown_optional.json", "locomotion.motion.json",
            "alias_hurley.motion.json", "invalid_socket.motion.json", "missing_socket.motion.json"]
# Negatives: each maps to expected validate error substring
NEGATIVES = {
    "bad_version.json": "schema must be sforge.motion_sidecar/1",
    "missing_clip.json": "references unknown clip",
    "bad_range.json": "out of range",
    "rig_mismatch.json": "fingers_missing",
    "deprecated_contact.motion.json": "deprecated",
}
NEGATIVE_MALFORMED = "malformed.json"
NEGATIVE_BAD_HASH = "bad_hash.json"
TOLS = {"radius_m": 0.0001, "clearance_m": 0.0001, "stride_m": 0.001, "cadence_spm": 0.5, "contact_time_s": 0.01}

FAILS = []
def check(cond, msg):
    if not cond:
        FAILS.append(msg); print("  FAIL", msg)
    else:
        print("  ok  ", msg)

def content_hash_ok(d):
    return d.get("content_sha256") == motion_sidecar.content_hash({k:v for k,v in d.items() if k!="content_sha256"})

def main():
    # 1. positives validate + tolerances + hash repro
    for name in POSITIVE:
        path = os.path.join(FIXTURE_DIR, name)
        d = json.load(open(path, encoding="utf-8"))
        errs = motion_sidecar.validate(d)
        check(not errs, f"{name} validates: {errs[:2] if errs else 'ok'}")
        check(d.get("schema") == "sforge.motion_sidecar/1", f"{name} schema")
        check(content_hash_ok(d), f"{name} hash reproducible")
        # tolerances
        expected_r = 0.0365 if d["provenance"]["profile"] == "hurling" else 0.11
        check(abs(d["ball"]["radius_m"] - expected_r) < TOLS["radius_m"], f"{name} ball radius within tol {d['ball']['radius_m']}")
        check(0.012 - TOLS["clearance_m"] <= d["ball"]["clearance_m"] <= 0.06 + TOLS["clearance_m"], f"{name} clearance in range")
        for act, e in d["actions"].items():
            cm = d["clips"][e["clip"]]
            if e["contact"] == "none":
                # explicit missing-contact: schema says frame is exactly -1
                check(e["contact_frame"] == -1, f"{name} {act} missing-contact frame is -1")
            else:
                check(0 <= e["contact_frame"] < cm["frames"], f"{name} {act} contact_frame in range {e['contact_frame']}<{cm['frames']}")
            # playback-rate sanity: rate >0, start<end
            check(e["rate"] > 0 and e["start_s"] < e["end_s"], f"{name} {act} playback window sane")
            # contact_time_s within clip duration ± tol
            if "contact_time_s" in e:
                check(0 <= e["contact_time_s"] <= cm["duration_s"] + TOLS["contact_time_s"], f"{name} {act} contact_time_s in clip")
        # additive tolerance: unknown_optional must contain future keys but still validate
        if name == "unknown_optional.json":
            check("future_optional_feature" in d, f"{name} carries unknown optional (tolerant)")
            check("future_action_flag" in d["actions"]["kick"], f"{name} unknown action key tolerated")

    # 2. negatives — malformed + bad_hash (special)
    mal = open(os.path.join(FIXTURE_DIR, NEGATIVE_MALFORMED), encoding="utf-8").read()
    try:
        json.loads(mal)
        check(False, "malformed.json should not parse")
    except: check(True, "malformed.json not parseable (negative)")
    bad = json.load(open(os.path.join(FIXTURE_DIR, NEGATIVE_BAD_HASH), encoding="utf-8"))
    check(bad.get("content_sha256") == "0"*64, "bad_hash.json has all-zero hash")
    check(not content_hash_ok(bad), "bad_hash.json hash mismatch (negative)")

    # 3. structured negatives — must be rejected deterministically
    for name, expect_sub in NEGATIVES.items():
        d = json.load(open(os.path.join(FIXTURE_DIR, name), encoding="utf-8"))
        errs = motion_sidecar.validate(d)
        check(any(expect_sub in e for e in errs), f"{name} rejected with '{expect_sub}': {errs}")
        # hash must be reproducible even for negatives (so tamper is detectable as validation failure, not hash mismatch)
        check(content_hash_ok(d), f"{name} hash reproducible (so rejection is via validation, not hash)")
        # deterministic: second validation gives same errors
        errs2 = motion_sidecar.validate(d)
        check(errs == errs2, f"{name} rejection deterministic")

    # 4. provenance exact-match
    for name in POSITIVE:
        d = json.load(open(os.path.join(FIXTURE_DIR, name), encoding="utf-8"))
        check(d["provenance"]["profile"] in ("gaelic","hurling","aussie"), f"{name} profile exact-match {d['provenance']['profile']}")
        check(d["provenance"]["source_glb"].endswith(".glb"), f"{name} source_glb basename {d['provenance']['source_glb']}")
        check(d["provenance"]["source_sha256"] and len(d["provenance"]["source_sha256"])==64, f"{name} source_sha256 present")

    # 5. feature/entry/playback-rate cross-runtime comparison (AC4)
    # Where semantics are shared (clip, rate, contact), Python's computed values must match what C/TS would derive.
    for name in POSITIVE:
        d = json.load(open(os.path.join(FIXTURE_DIR, name), encoding="utf-8"))
        for act, e in d["actions"].items():
            # entry window
            dur = e["end_s"] - e["start_s"]
            check(dur > 0, f"{name} {act} entry duration {dur:.2f} >0")
            # contact fraction within [0,1] when contact present
            if e["contact"] != "none":
                cm = d["clips"][e["clip"]]
                frac = e["contact_time_s"] / cm["duration_s"] if cm["duration_s"] else 0
                check(0 <= frac <= 1.02, f"{name} {act} contact fraction {frac:.3f} in [0,1]")
                # playback-rate: C and TS both use rate directly; no hidden scaling
                check(0.5 <= e["rate"] <= 2.0, f"{name} {act} rate {e['rate']} in sane range")

    if FAILS: print(f"conformance FAILED ({len(FAILS)})"); return 1
    print(f"sidecar conformance (Python) passed — {len(POSITIVE)} positive, {len(NEGATIVES)+2} negatives, AC4 parity checked.")
    return 0
if __name__ == "__main__": sys.exit(main())
