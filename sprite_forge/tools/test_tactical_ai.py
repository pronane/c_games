#!/usr/bin/env python3
"""Pins for the shared tactical intent scorer (#831 ML tactical AI).

Asserts the shipped model's format/provenance/licence gate and the pinned
measured A/B claims in shared/sports_core/tests/data/ai_ab_report.json, so a
regeneration can never silently weaken the evidence discipline: no tactical
quality claim without measured A/B numbers.
"""
import hashlib
import json
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
MODEL = os.path.join(ROOT, "shared", "sports_core", "models", "tactical_v1.aai")
REPORT = os.path.join(ROOT, "shared", "sports_core", "tests", "data", "ai_ab_report.json")
TRAINING = os.path.join(ROOT, "shared", "sports_core", "tests", "data", "tactical_report.json")
INVENTORY = os.path.join(ROOT, "shared", "arena_motion", "runtime_inventory.json")

IN_DIMS, HIDDEN, OUT_DIMS = 12, 16, 7


def main():
    blob = open(MODEL, "rb").read()
    assert len(blob) == 16 + HIDDEN * IN_DIMS * 4 + HIDDEN * 4 + OUT_DIMS * HIDDEN * 4 + OUT_DIMS * 4 + 512, \
        f".aai size changed: {len(blob)}"
    magic, ver, dims, hidden = struct.unpack("<4I", blob[:16])
    assert magic == 0x31494141 and ver == 1 and dims == IN_DIMS and hidden == HIDDEN, "header changed"
    prov = 16 + HIDDEN * IN_DIMS * 4 + HIDDEN * 4 + OUT_DIMS * HIDDEN * 4 + OUT_DIMS * 4
    weights_sha = blob[prov:prov + 32]
    trainer = blob[prov + 32:prov + 96].rstrip(b"\0").decode()
    licence = blob[prov + 96 + 256:prov + 96 + 256 + 128].rstrip(b"\0").decode()
    assert licence.startswith("CLEARED:"), "model must carry a cleared licence"
    assert "train_tactical_ai.py" in trainer, "trainer provenance changed"
    assert hashlib.sha256(blob[prov - (HIDDEN * IN_DIMS * 4 + HIDDEN * 4 + OUT_DIMS * HIDDEN * 4 + OUT_DIMS * 4):prov]).digest() == weights_sha, \
        "weights_sha256 must pin the weight bytes"

    training = json.load(open(TRAINING))
    assert training["model_sha256"] == hashlib.sha256(blob).hexdigest(), "model sha drifted from training report"
    assert training["training_licence"].startswith("CLEARED:"), "training licence must be cleared"
    assert "synthetic" in training["training_data"], "training data must be synthetic (licence-clean)"

    ab = json.load(open(REPORT))
    assert ab["harness"] == "shared/sports_core/tests/ai_intent_ml_ab.c", "evidence must come from the C harness"
    assert ab["states"] >= 5000, "A/B sample too small"
    # pinned measured claims (AI_INTENT_ML.md table)
    assert ab["rule_winner_agreement_learned"] >= 0.98, "learned agreement regressed below the documented floor"
    assert ab["rule_winner_agreement_hybrid"] >= 0.9999, "hybrid must match the rule by construction"
    assert ab["utility_mae"] <= 0.05, "utility MAE regressed beyond the documented bound"
    assert "No tactical quality claim" in ab["claims"], "the equivalence-only claim text must be preserved"
    buckets = {b["margin"]: b for b in ab["margin_buckets"]}
    for key in ("[0.05,0.10)", "[0.10,1.00)"):
        assert buckets[key]["agreement"] == 1.0, f"confident-decision agreement regressed in {key}"

    inv = json.load(open(INVENTORY))
    entry = inv["assets"].get("shared/sports_core/models/tactical_v1.aai")
    assert entry, "model must be registered in the runtime inventory"
    assert entry["sha256"] == hashlib.sha256(blob).hexdigest(), "inventory sha drifted"
    print("tactical-ai tests passed.")


if __name__ == "__main__":
    main()
