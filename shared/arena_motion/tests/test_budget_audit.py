#!/usr/bin/env python3
"""Unit and mutation tests for shared sports performance budgets & CI evidence contract (#641)."""
from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
MOTION_DIR = HERE.parent
if str(MOTION_DIR) not in sys.path:
    sys.path.insert(0, str(MOTION_DIR))

import budget_audit as B  # noqa: E402


def _sample_evidence(**overrides: object) -> dict[str, object]:
    payload: dict[str, object] = {
        "schema_version": "1.0.0",
        "head_sha": "a" * 40,
        "sport": "gaelic",
        "renderer_backend": "SwiftShader / Xvfb headless",
        "hardware_tier": "laptop",
        "acceptance_scope": "ci_proxy_verified",
        "commands": ["make -C Gaelic_Football_3d test", "make -C Gaelic_Football_3d test-motion-model"],
        "ci_jobs": ["https://github.com/pronane/c_games/actions/runs/1"],
        "artifacts": ["gaelic-motion-ab"],
        "metrics": {"motion_search_ms": 0.0262, "per_player_lod0_tris": 41437},
        "before_after": {"motion_search_ms": {"before": 0.025, "after": 0.0262}},
        "human_gpu_signoff": {"approved": False, "device": None},
    }
    payload.update(overrides)
    return payload


class BudgetAuditTests(unittest.TestCase):
    def test_live_repo_budgets_pass(self) -> None:
        summary = B.verify_all()
        self.assertEqual(set(summary["clients"].keys()), {"gaelic", "hurling", "aussie_rules"})
        self.assertLessEqual(summary["clients"]["gaelic"]["max_variant_lod0_tris"], 45000)
        self.assertLessEqual(summary["clients"]["hurling"]["max_variant_lod0_tris"], 15000)
        self.assertLessEqual(summary["clients"]["aussie_rules"]["glb_mb"], 20.5)

    def test_triangle_budget_overflow_fails(self) -> None:
        targets = json.loads(B.DEFAULT_TARGETS.read_text(encoding="utf-8"))
        targets["clients"]["gaelic"]["per_player_lod0_max_tris"] = 1000
        with tempfile.TemporaryDirectory() as tmp:
            tpath = Path(tmp) / "targets.json"
            tpath.write_text(json.dumps(targets), encoding="utf-8")
            with self.assertRaises(B.BudgetAuditError):
                B.verify_all(targets_path=tpath)

    def test_glb_and_animation_budget_overflow_fails(self) -> None:
        targets = json.loads(B.DEFAULT_TARGETS.read_text(encoding="utf-8"))
        targets["clients"]["aussie_rules"]["animation_buffer_max_mb"] = 0.5
        with tempfile.TemporaryDirectory() as tmp:
            tpath = Path(tmp) / "targets.json"
            tpath.write_text(json.dumps(targets), encoding="utf-8")
            with self.assertRaises(B.BudgetAuditError):
                B.verify_all(targets_path=tpath)

    def test_evidence_contract_accepts_proxy_and_real_gpu(self) -> None:
        B.validate_evidence_report(_sample_evidence())
        B.validate_evidence_report(
            _sample_evidence(
                renderer_backend="OpenGL 4.6 (RTX 3060)",
                acceptance_scope="gpu_real_device_verified",
                human_gpu_signoff={"approved": True, "device": "RTX 3060 Desktop"},
            )
        )

    def test_evidence_contract_rejects_swiftshader_real_device_claim(self) -> None:
        with self.assertRaises(B.BudgetAuditError):
            B.validate_evidence_report(
                _sample_evidence(
                    renderer_backend="Google SwiftShader",
                    acceptance_scope="gpu_real_device_verified",
                    human_gpu_signoff={"approved": True, "device": "CI"},
                )
            )

    def test_evidence_contract_rejects_short_sha_and_missing_signoff(self) -> None:
        with self.assertRaises(B.BudgetAuditError):
            B.validate_evidence_report(_sample_evidence(head_sha="abc123"))
        with self.assertRaises(B.BudgetAuditError):
            B.validate_evidence_report(
                _sample_evidence(
                    renderer_backend="Vulkan 1.3 (RDNA3)",
                    acceptance_scope="gpu_real_device_verified",
                    human_gpu_signoff={"approved": False, "device": ""},
                )
            )


if __name__ == "__main__":
    unittest.main()
