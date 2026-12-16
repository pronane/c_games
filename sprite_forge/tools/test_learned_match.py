#!/usr/bin/env python3
"""Contract tests for the #831 learned motion-matching artifacts.

Validates the checked-in model file (format, provenance, licence gate, weights
sha record), the pinned A/B scenario set and report, and the training report's
provenance. Does not retrain (the trainer is deterministic; see
shared/arena_motion/LEARNED_MATCH.md for the recipe).
"""
import hashlib
import json
import os
import struct
import sys

FAILS = []

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
MODEL = os.path.join(REPO, "shared", "arena_motion", "models", "gait_v1.amlm")
SCEN = os.path.join(REPO, "shared", "arena_motion", "tests", "data", "mm_scenarios.amsc")
AB = os.path.join(REPO, "shared", "arena_motion", "tests", "data", "ab_report.json")
REPORT = os.path.join(REPO, "shared", "arena_motion", "tests", "data", "training_report.json")


def check(cond, what):
    if not cond:
        FAILS.append(what)
        print("  FAIL %s" % what)
    else:
        print("  ok   %s" % what)


def main():
    # 1. model format + provenance + licence gate
    data = open(MODEL, "rb").read()
    magic, version, dims, _res = struct.unpack_from("<IIII", data, 0)
    check(magic == 0x314D4C41 and version == 1 and dims == 24, "model magic/version/dims")
    p = 16
    scales = struct.unpack_from("<24i", data, p); p += 96
    check(all(s > 0 for s in scales), "quantization scales positive")
    L = struct.unpack_from("<576i", data, p); p += 2304
    check(all(abs(v) <= 32767 for v in L), "L within Q15 range")
    weights_sha = data[p:p + 32]; p += 32
    body = data[16:p - 32]
    check(hashlib.sha256(body).digest() == weights_sha, "weights sha record matches bytes")
    trainer = data[p:p + 64].rstrip(b"\0").decode(); p += 64
    tdata = data[p:p + 256].rstrip(b"\0").decode(); p += 256
    licence = data[p:p + 128].rstrip(b"\0").decode(); p += 128
    created = data[p:p + 32].rstrip(b"\0").decode()
    check(trainer.startswith("sprite_forge train_learned_match.py"), "trainer field")
    check("gaelic_player.glb" in tdata and "hurler_home.glb" in tdata and "sha256:" in tdata,
          "training_data names both shipped GLBs with shas")
    check(licence.startswith("CLEARED:"), "licence gate field is CLEARED")
    check(created.endswith("Z"), "created_utc recorded")
    check(len(data) == p + 32, "no trailing bytes")

    # 2. scenario fixture header
    sd = open(SCEN, "rb").read()
    magic, version, dims, n_rows, n_q, n_cl = struct.unpack_from("<IIIIII", sd, 0)
    check(magic == 0x43534D41 and version == 1 and dims == 24, "scenario magic/version/dims")
    check(0 < n_rows <= 4096 and n_q > 100, "scenario sizes within core limits (%d rows, %d queries)" % (n_rows, n_q))

    # 3. A/B report present and honest
    ab = json.load(open(AB))
    check(ab.get("model_loaded") is True, "A/B ran with the model loaded")
    check(set(ab.get("modes", {})) == {"database", "learned", "hybrid"}, "all three modes measured")
    for mode, x in ab["modes"].items():
        check(all(k in x for k in ("pose_err_rms", "foot_speed_mae", "slide_excess_mps",
                                   "discontinuity_rms", "distinct_clips", "entropy_bits",
                                   "cpu_us_median")), "%s metrics complete" % mode)
    check(ab["modes"]["hybrid"]["distinct_clips"] >= ab["modes"]["database"]["distinct_clips"],
          "hybrid variety >= database (measured claim)")
    check(ab["modes"]["hybrid"]["pose_err_rms"] <= ab["modes"]["database"]["pose_err_rms"] + 1e-9,
          "hybrid pose error <= database (measured claim)")
    check(0.0 <= ab.get("agreement_db_learned", -1) <= 1.0, "agreement fraction in range")

    # 4. training report provenance
    tr = json.load(open(REPORT))
    check("CLEARED" in tr.get("licence", ""), "training report licence")
    check(tr.get("rows_bank", 0) == n_rows, "training report bank size matches fixture")
    check(tr.get("queries", 0) == n_q, "training report query count matches fixture")
    check(tr.get("model_sha256") == hashlib.sha256(data).hexdigest(),
          "training report model sha matches file")
    check(len(tr.get("held_out_clips", [])) > 5, "held-out clips recorded")
    check(all("gaelic_player" in s or "hurler_home" in s for s in [tr.get("training_data", "")]),
          "training data is the shipped clip set")

    # 5. inventory registration
    inv = json.load(open(os.path.join(REPO, "shared", "arena_motion", "runtime_inventory.json")))
    entry = inv["assets"].get("shared/arena_motion/models/gait_v1.amlm")
    check(entry is not None and entry["sha256"] == hashlib.sha256(data).hexdigest(),
          "runtime inventory pins the model sha")

    if FAILS:
        print("learned-match tests FAILED (%d)" % len(FAILS))
        return 1
    print("learned-match tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
