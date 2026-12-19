#!/usr/bin/env python3
"""Mutation tests for shared/arena_motion/corpus_audit.py (#634)."""
from __future__ import annotations

import json
import shutil
import struct
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "shared" / "arena_motion"))

import corpus_audit as C  # noqa: E402


def _write_glb(path: Path, gltf: dict, bin_chunk: bytes) -> None:
    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    while len(json_bytes) % 4:
        json_bytes += b" "
    while len(bin_chunk) % 4:
        bin_chunk += b"\x00"
    total = 12 + 8 + len(json_bytes) + 8 + len(bin_chunk)
    out = bytearray()
    out += struct.pack("<4sII", b"glTF", 2, total)
    out += struct.pack("<II", len(json_bytes), 0x4E4F534A)
    out += json_bytes
    out += struct.pack("<II", len(bin_chunk), 0x004E4942)
    out += bin_chunk
    path.write_bytes(bytes(out))


def test_real_repo_corpus_passes() -> None:
    summary = C.audit_all(REPO_ROOT)
    assert summary["gaelic_glb"]["clips"] >= 97
    assert summary["hurling_glb"]["clips"] >= 16
    assert summary["afl_glb"]["clips"] >= 49
    assert summary["afl_corpus"]["feature_rows"] > 1000
    assert summary["gaelic_meshy_clips"] >= 65
    assert summary["manifests"]["gaelic"]["owned_meshy"] >= 27
    assert "gaelic" in summary["budgets"]["clients"]
    assert "coverage_summary" in summary
    assert C.main(["--json"]) == 0
    assert C.main(["--coverage"]) == 0
    cov = C.build_coverage_report(REPO_ROOT)
    assert cov["manifests"]["gaelic"]["total_clips"] == 36
    assert cov["manifests"]["aussie_rules"]["total_clips"] == 21
    assert cov["aussie_runtime_clips"]["total_clips"] == 49
    assert cov["gaelic_meshy_clips"]["total_clips"] >= 65
    # Verify missing items are explicitly listed rather than silently omitted or fabricated.
    mz_drop = next(r for r in cov["aussie_runtime_clips"]["clips"] if r["id"] == "mz_aussie_drop_punt")
    assert "runtime_contact_unverified" in mz_drop["missing"]
    idle_ga = next(r for r in cov["manifests"]["gaelic"]["clips"] if r["id"] == "idle")
    assert idle_ga["missing"] == []


def test_glb_mutation_gates() -> None:
    src = REPO_ROOT / "Gaelic_Football_3d" / "assets" / "models" / "gaelic_player.glb"
    with TemporaryDirectory() as tmp:
        copy_path = Path(tmp) / "player.glb"
        shutil.copy2(src, copy_path)
        gltf, bin_chunk = C._load_glb_with_bin(copy_path)
        nodes = gltf["nodes"]
        pelvis_idx = next(i for i, n in enumerate(nodes) if n.get("name") == "pelvis")
        run_anim = next(a for a in gltf["animations"] if a.get("name") == "run")
        ch = next(c for c in run_anim["channels"] if c["target"]["node"] == pelvis_idx and c["target"]["path"] == "translation")
        acc = gltf["accessors"][run_anim["samplers"][ch["sampler"]]["output"]]
        bv = gltf["bufferViews"][acc["bufferView"]]
        off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
        stride = bv.get("byteStride") or 12
        last_off = off + (acc["count"] - 1) * stride

        # 1) Fabricated root motion >= 0.05m on in_place "run" must fail
        mut_bin = bytearray(bin_chunk)
        struct.pack_into("<fff", mut_bin, last_off, 0.25, 0.0, 0.0)
        _write_glb(copy_path, gltf, bytes(mut_bin))
        try:
            C.audit_glb_animations(copy_path)
            raise AssertionError("Expected fabricated in_place GLB displacement to fail")
        except C.CorpusAuditError as exc:
            assert "fabricated planar displacement" in str(exc)

        # 2) NaN in GLB animation output must fail
        mut_nan = bytearray(bin_chunk)
        struct.pack_into("<f", mut_nan, off, float("nan"))
        _write_glb(copy_path, gltf, bytes(mut_nan))
        try:
            C.audit_glb_animations(copy_path)
            raise AssertionError("Expected NaN GLB transform to fail")
        except C.CorpusAuditError as exc:
            assert "non-finite" in str(exc)


def test_afl_corpus_mutation_gates() -> None:
    src_dir = REPO_ROOT / "aussies_rules_3d" / "public" / "assets"
    with TemporaryDirectory() as tmp:
        dst = Path(tmp) / "assets"
        dst.mkdir()
        for name in ("afl_motion.json", "afl_motion_features.json", "afl_owned_motion_sources.json"):
            shutil.copy2(src_dir / name, dst / name)

        # 1) Out-of-bounds contactFraction fails
        motion = json.loads((dst / "afl_motion.json").read_text())
        motion["clips"][0]["contactFraction"] = 1.4
        (dst / "afl_motion.json").write_text(json.dumps(motion))
        try:
            C.audit_afl_corpus(dst)
            raise AssertionError("Expected out-of-bounds contactFraction to fail")
        except C.CorpusAuditError as exc:
            assert "contactFraction" in str(exc)
        shutil.copy2(src_dir / "afl_motion.json", dst / "afl_motion.json")

        # 2) Missing redistribution='yes' on owned clip fails
        owned = json.loads((dst / "afl_owned_motion_sources.json").read_text())
        first_key = next(iter(owned))
        owned[first_key]["licence"]["redistribution"] = "no"
        (dst / "afl_owned_motion_sources.json").write_text(json.dumps(owned))
        try:
            C.audit_afl_corpus(dst)
            raise AssertionError("Expected non-redistributable owned clip to fail")
        except C.CorpusAuditError as exc:
            assert "redistribution" in str(exc)
        shutil.copy2(src_dir / "afl_owned_motion_sources.json", dst / "afl_owned_motion_sources.json")

        # 3) Corrupt trajectory direction norm in afl_motion_features.json fails
        feat = json.loads((dst / "afl_motion_features.json").read_text())
        feat["rows"][0]["features"][17] = 0.0
        feat["rows"][0]["features"][18] = 0.0
        (dst / "afl_motion_features.json").write_text(json.dumps(feat))
        try:
            C.audit_afl_corpus(dst)
            raise AssertionError("Expected zero trajectory direction vector to fail")
        except C.CorpusAuditError as exc:
            assert "non-unit trajectory direction" in str(exc)
        shutil.copy2(src_dir / "afl_motion_features.json", dst / "afl_motion_features.json")

        # 4) Duplicate row key under the same filter set fails
        dup = json.loads((dst / "afl_motion_features.json").read_text())
        dup["rows"].append(dict(dup["rows"][0]))
        (dst / "afl_motion_features.json").write_text(json.dumps(dup))
        try:
            C.audit_afl_corpus(dst)
            raise AssertionError("Expected duplicate row key to fail")
        except C.CorpusAuditError as exc:
            assert "duplicate row key" in str(exc)


def _synthetic_clip() -> dict:
    """A minimal contract-valid clip for trajectory/contact gate tests."""
    return {
        "id": "kick",
        "clip_id": "t_kick",
        "category": "Kicking",
        "loop": False,
        "frames": 24,
        "fps": 24.0,
        "duration_s": 1.0,
        "root_motion": "authored_planar",
        "root_displacement_m": 0.6,
        "root_trajectory": {
            "space": "facing_root_xz",
            "times_s": [0.2, 0.4, 0.6],
            "samples": [
                {
                    "sample_u": 0.0,
                    "offsets_xz": [[0.0, 0.1], [0.0, 0.2], [0.0, 0.3]],
                    "facings_xz": [[0.0, 1.0], [0.0, 1.0], [0.1, 0.995]],
                },
                {
                    "sample_u": 0.5,
                    "offsets_xz": [[0.0, 0.1], [0.0, 0.2], [0.0, 0.3]],
                    "facings_xz": [[0.0, 1.0], [0.0, 1.0], [0.0, 1.0]],
                },
            ],
        },
        "events": {
            "ball_contact_frac": 0.5,
            "hit_start_frac": -1.0,
            "hit_end_frac": -1.0,
            "footsteps_frac": [0.1, 0.6],
        },
        "seconds_until_contact": 0.5,
        "clip_path": "",
        "clip_sha256": "",
        "meshy": None,
    }


def _mutated(mutate) -> dict:
    clip = json.loads(json.dumps(_synthetic_clip()))
    mutate(clip)
    return {"clips": [clip]}


def test_trajectory_contact_gates() -> None:
    # Baseline passes and counts.
    counts = C.audit_trajectory_contact({"clips": [json.loads(json.dumps(_synthetic_clip()))]}, "t")
    assert counts == {"clips": 1, "authored_planar": 1, "in_place": 0}

    def bad_root_motion(c):
        c["root_motion"] = "sideways"

    def empty_samples(c):
        c["root_trajectory"]["samples"] = []

    def times_drift(c):
        c["root_trajectory"]["times_s"] = [0.2, 0.4, 0.7]

    def space_drift(c):
        c["root_trajectory"]["space"] = "world"

    def bad_sample_u(c):
        c["root_trajectory"]["samples"][1]["sample_u"] = 0.0

    def in_place_multi_sample(c):
        c["root_motion"] = "in_place"
        c["root_displacement_m"] = 0.02

    def in_place_nonzero(c):
        c["root_motion"] = "in_place"
        c["root_displacement_m"] = 0.02
        del c["root_trajectory"]["samples"][1]
        c["root_trajectory"]["samples"][0]["offsets_xz"][1] = [0.0, 0.05]

    def authored_small_disp(c):
        c["root_displacement_m"] = 0.03

    def authored_all_zero(c):
        for s in c["root_trajectory"]["samples"]:
            s["offsets_xz"] = [[0.0, 0.0], [0.0, 0.0], [0.0, 0.0]]

    def non_unit_facing(c):
        c["root_trajectory"]["samples"][0]["facings_xz"][0] = [3.0, 4.0]

    def missing_event_key(c):
        del c["events"]["hit_end_frac"]

    def frac_out_of_range(c):
        c["events"]["ball_contact_frac"] = 1.4

    def reversed_hit_window(c):
        c["events"]["hit_start_frac"] = 0.8
        c["events"]["hit_end_frac"] = 0.2
        c["seconds_until_contact"] = 0.8

    def bad_footsteps(c):
        c["events"]["footsteps_frac"] = [1.2]

    def sentinel_mismatch(c):
        c["events"]["ball_contact_frac"] = -1.0
        c["seconds_until_contact"] = 0.7

    def pairing_mismatch(c):
        c["seconds_until_contact"] = 0.4

    cases = [
        (bad_root_motion, "unknown root_motion"),
        (empty_samples, "samples missing or empty"),
        (times_drift, "times_s"),
        (space_drift, "space"),
        (bad_sample_u, "strictly ascending"),
        (in_place_multi_sample, "in_place clips must carry exactly one strictly-zero"),
        (in_place_nonzero, "in_place clips must carry exactly one strictly-zero"),
        (authored_small_disp, "below the 0.05 m threshold"),
        (authored_all_zero, "all-zero root_trajectory"),
        (non_unit_facing, "unit facing"),
        (missing_event_key, "events.hit_end_frac missing"),
        (frac_out_of_range, "out of [-1, 1]"),
        (reversed_hit_window, "hit window reversed"),
        (bad_footsteps, "footsteps_frac entry out of [0, 1]"),
        (sentinel_mismatch, "inconsistent with events (expected 1.5)"),
        (pairing_mismatch, "inconsistent with events"),
    ]
    for mutate, want in cases:
        try:
            C.audit_trajectory_contact(_mutated(mutate), "t")
            raise AssertionError(f"expected failure containing {want!r}")
        except C.CorpusAuditError as exc:
            assert want in str(exc), f"{want!r} not in {exc!r}"

    # Declared-missing contact (all -1 + 1.5 sentinel) is valid, not a gap.
    def declared_missing(c):
        c["events"]["ball_contact_frac"] = -1.0
        c["events"]["hit_start_frac"] = -1.0
        c["events"]["hit_end_frac"] = -1.0
        c["events"]["footsteps_frac"] = []
        c["seconds_until_contact"] = 1.5

    C.audit_trajectory_contact(_mutated(declared_missing), "t")


def test_manifest_gap_gate_fails_closed() -> None:
    def coverage_with(kind: str) -> dict:
        return {"manifests": {"hurling": {"missing_counts": {kind: 1}}}}

    for kind in C._MANIFEST_GAP_FAIL_KINDS:
        try:
            C.fail_on_manifest_metadata_gaps(coverage_with(kind))
            raise AssertionError(f"expected {kind} to fail")
        except C.CorpusAuditError as exc:
            assert kind in str(exc)
    # GLB bake-in coverage and fallback-table gaps stay report-only.
    C.fail_on_manifest_metadata_gaps({"manifests": {"hurling": {"missing_counts": {"missing_in_glb": 17}}}})
    C.fail_on_manifest_metadata_gaps({"manifests": {"hurling": {"missing_counts": {}}}})


def test_report_includes_git_commit() -> None:
    with TemporaryDirectory() as td:
        out = Path(td) / "corpus_quality_report.json"
        assert C.main(["--report", str(out)]) == 0
        rep = json.loads(out.read_text())
        assert rep["report_version"] == 1
        assert rep["git_commit"] and rep["git_commit"] != "unknown"
        assert rep["coverage"]["manifests"]["gaelic"]["total_clips"] == 36
        assert rep["gates"]["manifests"]["gaelic"]["trajectory_gated"] == 36


if __name__ == "__main__":
    test_real_repo_corpus_passes()
    test_glb_mutation_gates()
    test_afl_corpus_mutation_gates()
    test_trajectory_contact_gates()
    test_manifest_gap_gate_fails_closed()
    test_report_includes_git_commit()
    print("Shared corpus_audit tests passed.")
