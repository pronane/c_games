#!/usr/bin/env python3
"""Tests for shared/arena_motion/trace_validator.py (#623)."""
from __future__ import annotations

import copy
import json
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "shared" / "arena_motion"))

import trace_validator as TV  # noqa: E402


def _make_valid_trace(mode: str = "default") -> dict:
    samples = []
    for t in range(1, 11):
        # At tick 5 (t = 5/30s), ball touches right_wrist cleanly
        wrist = [float(t) * 0.1, 0.9, 0.0]
        prop = [float(t) * 0.1, 0.92 if t == 5 else 1.35, 0.0]
        samples.append({
            "sample_id": t,
            "sim_tick": t,
            "sim_time": round(t / 30.0, 6),
            "pose_drawn": True,
            "clip": 2,
            "clip_time": round(t / 30.0, 4),
            "actor_pos": [float(t) * 0.1, 0.0, 0.0],
            "prop_pos": prop,
            "joints": {"right_wrist": wrist},
        })
    return {
        "schema_version": "am-sync-trace-v1",
        "client": "gaelic_football",
        "scenario": "moving_bounce",
        "mode": mode,
        "sim_hz": 30,
        "render_hz": 30,
        "coordinate_spaces": {
            "actor_pos": "test_world", "prop_pos": "test_world", "joints": "test_world",
            "units": "m", "origin": "test_origin", "up_axis": "y",
            "actor_pos_role": "rendered_root", "prop_pos_role": "rendered_prop",
            "joints_role": "rendered_joints",
        },
        "expectations": {
            "max_tick_gap": 1,
            "max_time_skew_s": 0.0025,
            "require_unique_sample_ids": True,
            "require_unique_sim_ticks": True,
            "min_pose_drawn_ratio": 1.0,
            "required_events": [
                {"event_type": "contact", "action": "bounce", "min_count": 1, "max_count": 1}
            ],
            "contact_windows": [
                {
                    "event_type": "contact",
                    "action": "bounce",
                    "joint": "right_wrist",
                    "min_offset_s": -0.02,
                    "max_offset_s": 0.02,
                    "max_dist_m": 0.05,
                    "require_sample_in_window": True,
                }
            ],
        },
        "client_events": [
            {
                "event_id": 1,
                "sim_tick": 5,
                "sim_time": round(5 / 30.0, 6),
                "event_type": "contact",
                "action": "bounce",
                "actor": {"team": 0, "player": 9},
                "meta": {"holder_team": 0},
            }
        ],
        "render_samples": samples,
    }


def test_valid_trace_passes() -> None:
    rep = TV.validate_trace(_make_valid_trace("default"))
    assert rep["valid"] is True, rep["errors"]
    assert rep["metrics"]["dropped_ticks"] == 0
    assert rep["metrics"]["duplicate_samples"] == 0
    assert rep["metrics"]["contact_windows"][0]["passed"] is True


def test_boundary_separation_enforced() -> None:
    bad_ev = _make_valid_trace()
    bad_ev["client_events"][0]["joints"] = {"right_wrist": [0.0, 1.0, 0.0]}
    rep = TV.validate_trace(bad_ev)
    assert rep["valid"] is False
    assert any("render-only keys" in e for e in rep["errors"])

    bad_samp = _make_valid_trace()
    bad_samp["render_samples"][0]["event_type"] = "contact"
    rep2 = TV.validate_trace(bad_samp)
    assert rep2["valid"] is False
    assert any("authoritative event-only keys" in e for e in rep2["errors"])


def test_alignment_dropped_and_duplicate_samples() -> None:
    # Time skew alignment failure
    skew = _make_valid_trace()
    skew["render_samples"][2]["sim_time"] += 0.05
    rep_skew = TV.validate_trace(skew)
    assert rep_skew["valid"] is False
    assert any("misaligned with sim_tick" in e for e in rep_skew["errors"])

    # Dropped sample gap
    dropped = _make_valid_trace()
    del dropped["render_samples"][3]  # removes tick 4
    rep_drop = TV.validate_trace(dropped)
    assert rep_drop["valid"] is False
    assert rep_drop["metrics"]["dropped_ticks"] >= 1
    assert any("dropped render" in e for e in rep_drop["errors"])

    # Duplicate sample (same sample_id and sim_tick)
    dup = _make_valid_trace()
    dup["render_samples"].insert(2, copy.deepcopy(dup["render_samples"][2]))
    rep_dup = TV.validate_trace(dup)
    assert rep_dup["valid"] is False
    assert rep_dup["metrics"]["duplicate_samples"] >= 1
    assert any("duplicate render" in e for e in rep_dup["errors"])

    # Undrawn pose sample
    undrawn = _make_valid_trace()
    undrawn["render_samples"][1]["pose_drawn"] = False
    rep_un = TV.validate_trace(undrawn)
    assert rep_un["valid"] is False
    assert any("pose_drawn ratio" in e for e in rep_un["errors"])


def test_contact_timing_and_client_expectations() -> None:
    # Contact distance exceeded
    bad_dist = _make_valid_trace()
    bad_dist["render_samples"][4]["prop_pos"][1] = 1.6  # 0.7m away from wrist
    rep_dist = TV.validate_trace(bad_dist)
    assert rep_dist["valid"] is False
    assert any("min_dist=" in e for e in rep_dist["errors"])

    # No drawn sample inside event-relative window
    no_win = _make_valid_trace()
    no_win["render_samples"][4]["pose_drawn"] = False
    rep_nowin = TV.validate_trace(no_win)
    assert rep_nowin["valid"] is False
    assert any("no drawn render sample in" in e for e in rep_nowin["errors"])

    # Missing required event
    no_ev = _make_valid_trace()
    no_ev["client_events"] = []
    rep_noev = TV.validate_trace(no_ev)
    assert rep_noev["valid"] is False
    assert any("required_event" in e for e in rep_noev["errors"])


def test_separate_default_and_fallback_reports() -> None:
    with TemporaryDirectory() as tmp:
        t_def = Path(tmp) / "def.json"
        t_fb = Path(tmp) / "fb.json"
        rdir = Path(tmp) / "reports"
        t_def.write_text(json.dumps(_make_valid_trace("default")))
        t_fb.write_text(json.dumps(_make_valid_trace("fallback")))
        proc = subprocess.run(
            [sys.executable, str(REPO_ROOT / "shared" / "arena_motion" / "trace_validator.py"),
             str(t_def), str(t_fb), "--report-dir", str(rdir)],
            capture_output=True, text=True,
        )
        assert proc.returncode == 0, proc.stdout + proc.stderr
        r_def = rdir / "trace_report_gaelic_football_moving_bounce_default.json"
        r_fb = rdir / "trace_report_gaelic_football_moving_bounce_fallback.json"
        assert r_def.is_file() and r_fb.is_file()
        assert json.loads(r_def.read_text())["mode"] == "default"
        assert json.loads(r_fb.read_text())["mode"] == "fallback"


def test_coordinate_spaces_gate_geometric_acceptance() -> None:
    declared = _make_valid_trace()
    report = TV.validate_trace(declared)
    assert report["valid"] is True, report["errors"]
    geometry = report["metrics"]["geometry"]
    assert geometry["coordinate_status"] == "declared_shared_frame"
    assert geometry["contact_geometry_eligible"] is True
    assert geometry["contact_geometry_ineligible_reasons"] == []
    assert geometry["roles"]["actor_pos_role"] == "rendered_root"
    assert geometry["joint_sample_counts"] == {"right_wrist": 10}

    mixed = _make_valid_trace()
    mixed["coordinate_spaces"]["prop_pos_role"] = "mixed_carried_presentation_and_loose_simulation"
    report = TV.validate_trace(mixed)
    assert report["valid"] is True, report["errors"]  # raw diagnostic arithmetic remains readable
    geometry = report["metrics"]["geometry"]
    assert geometry["contact_geometry_eligible"] is False
    assert any("prop_pos_role" in reason for reason in geometry["contact_geometry_ineligible_reasons"])

    legacy = _make_valid_trace()
    del legacy["coordinate_spaces"]
    report = TV.validate_trace(legacy)
    assert report["valid"] is True  # legacy structural/contact diagnosis remains readable
    assert report["metrics"]["geometry"]["coordinate_status"] == "undeclared"
    assert report["metrics"]["geometry"]["contact_geometry_eligible"] is False
    assert any("geometric acceptance" in warning for warning in report["warnings"])

    for field, value in (("prop_pos", "another_world"), ("units", "cm"), ("up_axis", "z"),
                         ("actor_pos_role", ""), ("actor_pos_role", "unreviewed_role")):
        mismatched = _make_valid_trace()
        mismatched["coordinate_spaces"][field] = value
        report = TV.validate_trace(mismatched)
        assert report["valid"] is False
        assert report["metrics"]["geometry"]["contact_geometry_eligible"] is False

    for field in ("actor_pos_role", "prop_pos_role", "joints_role"):
        incomplete = _make_valid_trace()
        del incomplete["coordinate_spaces"][field]
        report = TV.validate_trace(incomplete)
        assert report["valid"] is False, field
        assert report["metrics"]["geometry"]["contact_geometry_eligible"] is False

    root_only = _make_valid_trace()
    root_only["expectations"]["contact_windows"] = []
    for sample in root_only["render_samples"]:
        sample["joints"] = {}
    report = TV.validate_trace(root_only)
    assert report["valid"] is True
    assert report["metrics"]["geometry"]["contact_geometry_eligible"] is False

    for bad in ([0.0, 1.0], [0.0, True, 2.0], [0.0, 1.0, "2"]):
        malformed = _make_valid_trace()
        malformed["render_samples"][0]["joints"]["right_wrist"] = bad
        report = TV.validate_trace(malformed)
        assert report["valid"] is False
        assert any("invalid joint" in error for error in report["errors"])


def test_nonfinite_values_fail_closed() -> None:
    for value in (float('nan'), float('inf'), float('-inf')):
        for stream in ('client_events', 'render_samples'):
            trace = _make_valid_trace()
            trace[stream][0]['sim_time'] = value
            report = TV.validate_trace(trace)
            assert not report['valid']
            assert any('non-finite' in error for error in report['errors'])
            json.dumps(report, allow_nan=False)
        for key in ('actor_pos', 'prop_pos'):
            trace = _make_valid_trace()
            trace['render_samples'][0][key][0] = value
            assert not TV.validate_trace(trace)['valid']
        trace = _make_valid_trace()
        trace['render_samples'][0]['joints']['right_wrist'][0] = value
        assert not TV.validate_trace(trace)['valid']
        trace = _make_valid_trace()
        trace['expectations']['max_time_skew_s'] = value
        assert not TV.validate_trace(trace)['valid']
        trace = _make_valid_trace()
        trace['expectations']['contact_windows'][0]['max_dist_m'] = value
        assert not TV.validate_trace(trace)['valid']


if __name__ == "__main__":
    test_nonfinite_values_fail_closed()
    test_valid_trace_passes()
    test_boundary_separation_enforced()
    test_alignment_dropped_and_duplicate_samples()
    test_contact_timing_and_client_expectations()
    test_separate_default_and_fallback_reports()
    test_coordinate_spaces_gate_geometric_acceptance()
    print("Shared trace_validator tests passed.")
