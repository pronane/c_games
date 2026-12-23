"""Compiled contracts for the shared native telemetry adapter."""
from __future__ import annotations

import json
from pathlib import Path
import subprocess
import tempfile
import unittest

from shared.gameplay_acceptance import cli, native_cflags
from shared.gameplay_acceptance.metrics import analyze_trace
from shared.gameplay_acceptance.telemetry import load_trace


ROOT = Path(__file__).resolve().parents[3]
SPORTS = {
    "gaelic": ("Gaelic_Football_3d", "SPORT_GAELIC", "libgaelic_sim.a"),
    "hurling": ("Hurling_3d", "SPORT_HURLING", "libhurling_sim.a"),
}


class NativeExporterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.temporary = tempfile.TemporaryDirectory(prefix="tactical-native-contracts-")
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.out = Path(cls.temporary.name)
        cls.cflags = {}
        for directory, _, _ in SPORTS.values():
            source_dir = ROOT / directory
            cls.cflags[directory] = native_cflags.strict_sim_cflags(source_dir)
            cls.run_command(["make", "-B", "-C", str(source_dir), "CC=gcc",
                             native_cflags.sim_cflags_assignment(cls.cflags[directory]),
                             "sim-lib"])

    @classmethod
    def run_command(cls, command: list[str], cwd: Path = ROOT) -> subprocess.CompletedProcess[str]:
        result = subprocess.run(command, cwd=cwd, capture_output=True, text=True,
                                timeout=300, check=False)
        if result.returncode:
            raise AssertionError(f"command exited {result.returncode}: {command}\n"
                                 f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}")
        return result

    def test_no_opponent_support_geometry_is_null_not_a_sentinel(self) -> None:
        harness = ROOT / "shared/gameplay_acceptance/tests/native_support_harness.c"
        runner = ROOT / "shared/gameplay_acceptance/c_telemetry_runner.c"
        self.assertTrue(harness.is_file())
        self.assertTrue(runner.is_file())
        for sport, (directory, macro, library) in SPORTS.items():
            with self.subTest(sport=sport):
                source_dir = ROOT / directory
                binary = self.out / f"{sport}-support-contract"
                self.run_command([
                    "gcc", *self.cflags[directory], f"-D{macro}",
                    f"-I{source_dir / 'src'}", f"-I{ROOT / 'shared/gaa'}",
                    f"-I{ROOT / 'shared/sports_core'}", f"-I{ROOT / 'shared/arena_motion'}",
                    f"-I{ROOT / 'shared/netplay/c'}", str(harness),
                    str(source_dir / "build" / library), "-lm", "-o", str(binary),
                ])
                result = self.run_command([str(binary)])
                fragment = result.stdout.strip()
                value = json.loads("{" + fragment + "}")
                self.assertEqual(value["support_options_status"], "observed")
                self.assertEqual(len(value["support_options"]), 1)
                option = value["support_options"][0]
                self.assertEqual(option["distance_m"], 10)
                self.assertIsNone(option["lane_clearance_m"])
                self.assertIsNone(option["receiver_space_m"])
                self.assertIs(option["unopposed"], True)
                self.assertIs(option["useful"], False)
                self.assertNotIn("1e+09", fragment)
                self.assertNotIn("1000000000", fragment)

    def test_update_entry_points_finalize_started_ticks_and_ignore_nonpositive_dt(self) -> None:
        harness = ROOT / "shared/gameplay_acceptance/tests/native_tick_lifecycle_harness.c"
        self.assertTrue(harness.is_file())
        for sport, (directory, macro, library) in SPORTS.items():
            with self.subTest(sport=sport):
                source_dir = ROOT / directory
                binary = self.out / f"{sport}-tick-lifecycle-contract"
                self.run_command([
                    "gcc", *self.cflags[directory], f"-D{macro}",
                    f"-I{source_dir / 'src'}", f"-I{ROOT / 'shared/gaa'}",
                    f"-I{ROOT / 'shared/sports_core'}", f"-I{ROOT / 'shared/arena_motion'}",
                    f"-I{ROOT / 'shared/netplay/c'}", str(harness),
                    str(source_dir / "build" / library), "-lm", "-o", str(binary),
                ])
                result = self.run_command([str(binary)])
                self.assertIn("native_tick_lifecycle_ok tactical_tick=3 fixed_steps=1",
                              result.stdout)

    def test_native_planner_ownership_regressions(self) -> None:
        harness = ROOT / "shared/gameplay_acceptance/tests/native_ownership_regression_harness.c"
        self.assertTrue(harness.is_file())
        for sport, (directory, macro, library) in SPORTS.items():
            with self.subTest(sport=sport):
                source_dir = ROOT / directory
                binary = self.out / f"{sport}-ownership-regression"
                self.run_command([
                    "gcc", *self.cflags[directory], f"-D{macro}",
                    f"-I{source_dir / 'src'}", f"-I{ROOT / 'shared/gaa'}",
                    f"-I{ROOT / 'shared/sports_core'}", f"-I{ROOT / 'shared/arena_motion'}",
                    f"-I{ROOT / 'shared/netplay/c'}", str(harness),
                    str(source_dir / "build" / library), "-lm", "-o", str(binary),
                ])
                result = self.run_command([str(binary)])
                self.assertIn("native_ownership_regression_ok carrier_decisions=1",
                              result.stdout)

    def test_native_overcarry_early_return_is_explicitly_unmeasurable(self) -> None:
        commit = self.run_command(["git", "rev-parse", "HEAD"]).stdout.strip()
        thresholds, thresholds_hash = cli.load_thresholds()
        runner = ROOT / "shared/gameplay_acceptance/c_telemetry_runner.c"
        # The tick on which the scripted runner is whistled for a fifth step. In Gaelic he rides a
        # tackle on the way since #1050, which slows him, so the same whistle comes a few ticks later.
        whistle_tick = {"gaelic": 38}
        for sport, (directory, macro, library) in SPORTS.items():
            whistle = whistle_tick.get(sport, 34)
            with self.subTest(sport=sport):
                source_dir = ROOT / directory
                binary = self.out / f"{sport}-telemetry-runner"
                trace_path = self.out / f"{sport}-early-return.jsonl"
                self.run_command([
                    "gcc", *self.cflags[directory], f"-D{macro}",
                    f"-I{source_dir / 'src'}", f"-I{ROOT / 'shared/gaa'}",
                    f"-I{ROOT / 'shared/sports_core'}", f"-I{ROOT / 'shared/arena_motion'}",
                    f"-I{ROOT / 'shared/netplay/c'}", str(runner),
                    str(source_dir / "build" / library), "-lm", "-o", str(binary),
                ])
                self.run_command([
                    str(binary), "--seed", "11", "--ticks", str(whistle), "--hz", "30",
                    "--sample-every", "1", "--scenario", "scripted-human",
                    "--commit", commit, "--allow-dirty-diagnostic",
                    "--out", str(trace_path),
                ])
                trace = load_trace(trace_path)
                self.assertEqual(trace.errors, [])
                audit = trace.header["ownership_audit"]
                self.assertEqual(audit["ticks_evaluated"], whistle)
                self.assertEqual(audit["evaluated_player_ticks"], whistle * 30)
                self.assertEqual(audit["early_return_owner_samples"], 29)
                for field in ("missing_owner_samples", "pending_observation_samples",
                              "invalid_observation_status_samples", "multiple_owner_samples",
                              "multiple_decision_samples"):
                    self.assertEqual(audit[field], 0, field)
                frame = trace.frames[-1]
                self.assertEqual(frame["tick"], whistle)
                active = [player for player in frame["players"] if player["active"]]
                early = [player for player in active
                         if player["movement_observation_status"] == "not_reached_early_return"]
                recorded = [player for player in active
                            if player["movement_observation_status"] == "recorded"]
                self.assertEqual(len(early), 29)
                self.assertEqual([player["id"] for player in recorded], ["0-9"])
                self.assertEqual({player["movement_observation_reason"] for player in active}, {
                    "home step_human_move returned early; remaining planners not run",
                })
                self.assertTrue(all(player["decision_tick"] == whistle - 1 for player in early))
                report = analyze_trace(trace, thresholds, thresholds_sha256=thresholds_hash)
                ownership = report["metrics"]["movement_ownership"]
                self.assertEqual(report["metrics"]["telemetry"]["status"], "pass")
                self.assertEqual(ownership["status"], "unmeasurable")
                self.assertEqual(ownership["failure_count"], 0)
                self.assertEqual(ownership["values"]["sampled_early_return_owner_samples"], 29)
                self.assertEqual(ownership["values"]["sampled_missing_owner_samples"], 0)
                self.assertFalse(report["overall_acceptance"]["accepted"])


if __name__ == "__main__":
    unittest.main()
