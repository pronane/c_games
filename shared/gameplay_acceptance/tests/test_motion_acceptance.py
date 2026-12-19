"""Contract tests for motion capture provenance and fail-closed analysis.

The executable and traces here are synthetic software fixtures, not reviewed
positive/negative gameplay examples and not motion threshold calibration.
"""
from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

from shared.gameplay_acceptance import motion_acceptance, motion_capture


COMMIT = "a" * 40


FAKE_CAPTURE = r'''#!/usr/bin/env python3
import json, sys
from pathlib import Path

def arg(name):
    return sys.argv[sys.argv.index(name) + 1]
scenario, mode = arg('--scenario'), arg('--mode')
trace_path, artifact_dir = Path(arg('--trace')), Path(arg('--artifacts'))
samples = []
for tick in range(1, 11):
    x = tick * 0.1
    samples.append({
        'sample_id': tick - 1, 'sim_tick': tick, 'sim_time': round(tick / 30, 6),
        'pose_drawn': True, 'clip': 2, 'clip_time': round(tick / 30, 6),
        'actor_pos': [x, 0.0, 0.0], 'prop_pos': [x, 0.92 if tick == 5 else 1.35, 0.0],
        'joints': {'right_wrist': [x, 0.9, 0.0]},
    })
trace = {
    'schema_version': 'am-sync-trace-v1', 'client': 'gaelic_football',
    'scenario': scenario, 'mode': mode, 'sim_hz': 30, 'render_hz': 30,
    'coordinate_spaces': {'actor_pos': 'test_world', 'prop_pos': 'test_world',
                          'joints': 'test_world', 'units': 'm',
                          'origin': 'test_origin', 'up_axis': 'y',
                          'actor_pos_role': 'simulation_root_transformed',
                          'prop_pos_role': 'rendered_prop',
                          'joints_role': 'rendered_joints'},
    'expectations': {
        'max_tick_gap': 1, 'max_time_skew_s': 0.0025,
        'require_unique_sample_ids': True, 'require_unique_sim_ticks': True,
        'min_pose_drawn_ratio': 1.0,
        'required_events': [{'event_type': 'contact', 'action': 'bounce',
                             'min_count': 1, 'max_count': 1}],
        'contact_windows': [{'event_type': 'contact', 'action': 'bounce',
                             'joint': 'right_wrist', 'min_offset_s': -0.02,
                             'max_offset_s': 0.02, 'max_dist_m': 0.05,
                             'require_sample_in_window': True}],
    },
    'client_events': [{'event_id': 0, 'sim_tick': 5, 'sim_time': round(5 / 30, 6),
                       'event_type': 'contact', 'action': 'bounce',
                       'actor': {'team': 0, 'player': 9}, 'meta': {}}],
    'render_samples': samples,
}
trace_path.write_text(json.dumps(trace))
manifest = {
    'schema_version': 'am-capture-manifest-v1', 'client': 'gaelic_football',
    'scenario': scenario, 'mode': mode, 'fps': 30, 'total_frames': 10,
    'frames_executed': 10, 'sim_ticks': 10, 'pose_samples': 10,
    'client_events_logged': 1, 'acceptance_passed': True,
    'video_path': '', 'trace_path': str(trace_path), 'camera': {},
}
(artifact_dir / 'capture_manifest.json').write_text(json.dumps(manifest))
'''


class MotionAcceptanceTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory(prefix="motion-acceptance-")
        self.root = Path(self.temporary.name)
        (self.root / "Gaelic_Football_3d").mkdir()
        self.binary = self.root / "fake_capture.py"
        self.binary.write_text(FAKE_CAPTURE)
        self.binary.chmod(0o755)
        self.model = self.root / "model.glb"
        self.model.write_bytes(b"synthetic model fixture")
        self.sidecar = self.model.with_suffix(".motion.json")
        self.sidecar.write_text('{"synthetic":true}\n')
        self.artifacts = self.root / "bundle"
        self.trace = self.artifacts / "trace.json"
        self.provenance = self.artifacts / "provenance.json"
        clean = {"head": COMMIT, "dirty": False, "status": ""}
        with mock.patch.object(motion_capture, "source_state", return_value=clean):
            self.manifest = motion_capture.run_native_capture(
                sport="gaelic", scenario="moving_bounce", mode="default",
                binary=self.binary, models=[self.model], artifact_dir=self.artifacts,
                trace_path=self.trace, provenance_path=self.provenance,
                commit=COMMIT, allow_dirty_diagnostic=False, root=self.root,
            )

    def tearDown(self) -> None:
        self.temporary.cleanup()

    def analyze(self) -> dict:
        report = motion_acceptance.analyze_bundles([self.provenance], sport="gaelic", commit=COMMIT)
        json.dumps(report, allow_nan=False)
        return report

    def read_manifest(self) -> dict:
        return json.loads(self.provenance.read_text())

    def write_manifest(self, manifest: dict) -> None:
        self.provenance.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")

    def rewrite_trace(self, mutate) -> None:
        trace = json.loads(self.trace.read_text())
        mutate(trace)
        self.trace.write_text(json.dumps(trace))
        digest = motion_acceptance.sha256_file(self.trace)
        manifest = self.read_manifest()
        manifest["artifact_hashes"]["trace"] = digest
        for record in manifest["artifacts"]:
            if record["role"] == "trace":
                record["sha256"] = digest
        self.write_manifest(manifest)

    def rewrite_capture_manifest(self, mutate) -> None:
        path = self.artifacts / "capture_manifest.json"
        capture = json.loads(path.read_text())
        mutate(capture)
        path.write_text(json.dumps(capture))
        digest = motion_acceptance.sha256_file(path)
        manifest = self.read_manifest()
        manifest["capture_manifest"] = capture
        manifest["artifact_hashes"]["capture_manifest"] = digest
        for record in manifest["artifacts"]:
            if record["role"] == "capture_manifest":
                record["sha256"] = digest
        self.write_manifest(manifest)

    def test_valid_smoke_is_measured_but_not_full_acceptance(self) -> None:
        self.assertEqual(self.manifest["capture_status"], "pass")
        self.assertFalse(self.manifest["diagnostic_only"])
        self.assertIn("sidecar:0:model.motion.json", self.manifest["artifact_hashes"])
        self.assertTrue(any(asset["role"] == "sidecar:0:model.motion.json" and asset["present"]
                            and not asset["application_verified"]
                            for asset in self.manifest["derived_assets"]))
        report = self.analyze()
        self.assertEqual(report["status"], "incomplete")
        self.assertEqual(report["metrics"]["trace_integrity"]["status"], "pass")
        self.assertEqual(report["metrics"]["input_provenance"]["status"], "pass")
        self.assertEqual(report["metrics"]["coordinate_frames"]["status"], "pass")
        self.assertEqual(report["metrics"]["socket_contact"]["status"], "pass")
        self.assertFalse(report["metrics"]["socket_contact"]["gate"])
        self.assertEqual(report["metrics"]["socket_contact"]["values"]["windows"][0]["min_dist_m"], 0.02)
        window = report["metrics"]["socket_contact"]["values"]["windows"][0]
        self.assertTrue(window["contact_geometry_eligible"])
        self.assertFalse(window["contact_acceptance_eligible"])
        self.assertEqual(report["traces"][0]["position_roles"]["actor_pos_role"],
                         "simulation_root_transformed")
        for name in ("threshold_calibration", "root_trajectory", "foot_plant",
                     "pose_integrity", "action_contact_timing", "coverage"):
            self.assertEqual(report["metrics"][name]["status"], "unmeasurable", name)
        self.assertIn("full_acceptance scope", report["missing_requirements"])
        for gap in ("exact_seed", "reproducible_build_recipe", "applied_sidecar_identity"):
            self.assertIn(gap, report["missing_requirements"])

    def test_trace_hash_mismatch_fails_closed(self) -> None:
        trace = json.loads(self.trace.read_text())
        trace["render_samples"][0]["actor_pos"][0] += 1.0
        self.trace.write_text(json.dumps(trace))  # deliberately stale provenance
        report = self.analyze()
        self.assertEqual(report["status"], "fail")
        self.assertEqual(report["metrics"]["trace_integrity"]["status"], "fail")
        self.assertTrue(any("hash" in failure["message"]
                            for failure in report["metrics"]["trace_integrity"]["failures"]))

    def test_capture_count_lie_fails_even_with_updated_hashes(self) -> None:
        self.rewrite_capture_manifest(lambda capture: capture.__setitem__("client_events_logged", 0))
        report = self.analyze()
        self.assertEqual(report["status"], "fail")
        self.assertTrue(any("client_events_logged" in failure.get("field", "")
                            for failure in report["metrics"]["trace_integrity"]["failures"]))

    def test_external_binary_mutation_fails_input_provenance(self) -> None:
        self.binary.write_text(FAKE_CAPTURE + "\n# hostile mutation\n")
        report = self.analyze()
        self.assertEqual(report["metrics"]["trace_integrity"]["status"], "pass")
        self.assertEqual(report["metrics"]["input_provenance"]["status"], "fail")
        self.assertEqual(report["status"], "fail")

    def test_missing_external_input_is_unmeasurable_not_pass(self) -> None:
        self.model.unlink()
        report = self.analyze()
        self.assertEqual(report["metrics"]["input_provenance"]["status"], "unmeasurable")
        self.assertEqual(report["status"], "incomplete")
        self.assertIn("input_provenance", report["missing_requirements"])

    def test_observed_contact_failure_remains_visible(self) -> None:
        def mutate(trace: dict) -> None:
            trace["render_samples"][4]["prop_pos"][1] = 1.6
        self.rewrite_trace(mutate)
        report = self.analyze()
        self.assertEqual(report["metrics"]["socket_contact"]["status"], "fail")
        self.assertEqual(report["status"], "fail")

    def test_undeclared_coordinates_withhold_geometric_pass(self) -> None:
        self.rewrite_trace(lambda trace: trace.pop("coordinate_spaces"))
        report = self.analyze()
        self.assertEqual(report["metrics"]["trace_integrity"]["status"], "pass")
        self.assertEqual(report["metrics"]["coordinate_frames"]["status"], "unmeasurable")
        self.assertEqual(report["metrics"]["socket_contact"]["status"], "unmeasurable")
        self.assertEqual(report["status"], "incomplete")

    def test_mixed_prop_roles_withhold_contact_pass(self) -> None:
        def mutate(trace: dict) -> None:
            trace["coordinate_spaces"]["prop_pos_role"] = (
                "mixed_carried_presentation_and_loose_simulation"
            )
        self.rewrite_trace(mutate)
        report = self.analyze()
        self.assertEqual(report["metrics"]["trace_integrity"]["status"], "pass")
        self.assertEqual(report["metrics"]["coordinate_frames"]["status"], "pass")
        self.assertEqual(report["metrics"]["socket_contact"]["status"], "unmeasurable")
        self.assertEqual(report["status"], "incomplete")
        window = report["metrics"]["socket_contact"]["values"]["windows"][0]
        self.assertFalse(window["contact_geometry_eligible"])
        self.assertFalse(window["contact_acceptance_eligible"])
        self.assertEqual(window["min_dist_m"], 0.02)  # observed arithmetic is retained
        self.assertTrue(any("prop_pos_role" in reason
                            for reason in window["geometry_ineligible_reasons"]))

    def test_mixed_prop_observed_failure_remains_distinct(self) -> None:
        def mutate(trace: dict) -> None:
            trace["coordinate_spaces"]["prop_pos_role"] = (
                "mixed_carried_presentation_and_loose_simulation"
            )
            trace["render_samples"][4]["prop_pos"][1] = 1.6
        self.rewrite_trace(mutate)
        report = self.analyze()
        contact = report["metrics"]["socket_contact"]
        self.assertEqual(contact["status"], "fail")
        self.assertEqual(contact["values"]["diagnostic_failure_count"], 1)
        self.assertEqual(report["metrics"]["trace_integrity"]["status"], "fail")
        self.assertEqual(report["status"], "fail")
        self.assertIn("socket_contact", report["failed_requirements"])
        window = contact["values"]["windows"][0]
        self.assertFalse(window["contact_geometry_eligible"])
        self.assertFalse(window["contact_acceptance_eligible"])
        self.assertTrue(contact["failures"][0]["diagnostic_only"])

    def test_missing_position_role_fails_closed(self) -> None:
        self.rewrite_trace(lambda trace: trace["coordinate_spaces"].pop("joints_role"))
        report = self.analyze()
        self.assertEqual(report["metrics"]["trace_integrity"]["status"], "fail")
        self.assertEqual(report["metrics"]["coordinate_frames"]["status"], "fail")
        self.assertEqual(report["metrics"]["socket_contact"]["status"], "unmeasurable")
        self.assertEqual(report["status"], "fail")

    def test_dirty_capture_requires_explicit_diagnostic(self) -> None:
        dirty = {"head": COMMIT, "dirty": True, "status": " M fake"}
        with mock.patch.object(motion_capture, "source_state", return_value=dirty):
            with self.assertRaisesRegex(ValueError, "dirty"):
                motion_capture.run_native_capture(
                    sport="gaelic", scenario="moving_bounce", mode="default",
                    binary=self.binary, models=[self.model], artifact_dir=self.root / "dirty-rejected",
                    trace_path=self.root / "dirty-rejected" / "trace.json",
                    provenance_path=self.root / "dirty-rejected" / "provenance.json",
                    commit=COMMIT, allow_dirty_diagnostic=False, root=self.root,
                )
            manifest = motion_capture.run_native_capture(
                sport="gaelic", scenario="moving_bounce", mode="default",
                binary=self.binary, models=[self.model], artifact_dir=self.root / "dirty-allowed",
                trace_path=self.root / "dirty-allowed" / "trace.json",
                provenance_path=self.root / "dirty-allowed" / "provenance.json",
                commit=COMMIT, allow_dirty_diagnostic=True, root=self.root,
            )
        self.assertTrue(manifest["diagnostic_only"])
        self.assertFalse(manifest["worktree_verified_clean"])

    def test_stale_capture_artifacts_are_rejected(self) -> None:
        with self.assertRaisesRegex(ValueError, "fresh"):
            motion_capture.run_native_capture(
                sport="gaelic", scenario="moving_bounce", mode="default",
                binary=self.binary, models=[self.model], artifact_dir=self.artifacts,
                trace_path=self.trace, provenance_path=self.provenance,
                commit=COMMIT, allow_dirty_diagnostic=False, root=self.root,
            )


if __name__ == "__main__":
    unittest.main()
