# Full-Match Human Acceptance Harness & Continuous Footage Protocol (#698)

This document defines the unified deterministic acceptance harness, continuous-footage capture protocol, real-device GPU performance gate, and 6-pillar human sign-off checklist across **Gaelic Football 3D** and **Aussie Rules 3D**. It extends [`CI_EVIDENCE_CONTRACT.md`](CI_EVIDENCE_CONTRACT.md).

---

## 1. Local & CI Commands

Run the unified deterministic full-match/long-passage runner from the repository root:

```bash
python3 docs/architecture/baselines/full_match_acceptance.py --out /tmp/acceptance-report.json
```

The JSON separates `automation_status` from `overall_acceptance`. Exit `1` denotes an observed automation failure or malformed report; exit `2` denotes incomplete evidence; exit `0` is reserved for a report with no failed or missing requirements. This deterministic proxy does not capture continuous video, named-device performance, a pinned before/after comparison, or human approval, so its standalone report remains incomplete even when every automated check passes. `--skip-aussie` records that skip and also returns `2`; it is not a passing shortcut.

This executes:
1. **Gaelic Football 3D (`Gaelic_Football_3d`)**: `docs/architecture/baselines/gaelic_trace.sh` (10-run SHA-256 repeatability across `kickout`, `open-play`, `high-field`, `tackle`, `goal`).
2. **Aussie Rules 3D (`aussies_rules_3d`)**: Vitest deterministic baseline & spacing telemetry (`tests/deterministicBaseline.spec.ts`, `tests/teamSpacing.spec.ts`, `tests/ballFidelity.spec.ts`, `tests/locomotionDirection.spec.ts`).
3. **Budget & contract gate**: `python3 shared/arena_motion/budget_audit.py --json`.
4. **Headless AME parity (#777, #698 req 7)**: `python3 shared/arena_motion/tests/test_parity_vectors.py` + `python3 shared/arena_motion/tests/test_python_parity.py` (C↔Python same feature vector/selected pose; fails closed).

For continuous visual captures in CI (software WebGL / Xvfb proxy):
- **Aussie Rules 3D**: `.github/workflows/aussies-rules-motion-ab.yml` (`tools/ci_capture.cjs` + `tools/capture_review.mjs`) and `.github/workflows/aussies-rules-pressure-baseline.yml` (`tools/pressure_review.mjs`).
- **Gaelic Football 3D**: `Gaelic_Football_3d/gaelic_football --screenshots` / `--demo` under a display or Xvfb.

---

## 2. Guardrail: CI Proxy vs Real-Device GPU

- Software renderers (`SwiftShader`, `llvmpipe`, `lavapipe`, `Xvfb`) are **regression tripwires only** (`acceptance_scope: "ci_proxy_verified"`).
- **No graphics, LOD, animation, or playability issue may be closed from numeric counters or sparse stills alone.**
- Graphics and final playability claims require `acceptance_scope: "gpu_real_device_verified"` with real-device frame-time percentiles (`p50`, `p95`, `p99` ms) measured against [`shared/arena_motion/budget_targets.json`](../../shared/arena_motion/budget_targets.json) and continuous gameplay footage linked on the issue/PR.

---

## 3. Before / After Comparison Protocol

Every PR claiming a visual, motion, camera, ball, or AI improvement must attach or link:
1. Exact **40-character `head_sha`** and baseline revision SHA.
2. Matched **BEFORE** and **AFTER** continuous video + stills captured on the **same seeded scenario, camera angle, resolution, and simulation timestamp/tick**.
3. Machine-readable telemetry (`playersWithin5mOfBall`, `meanNearestNeighbourMetres`, `maxBackwardsSeconds`, `ballOutOfFrameSamples`, `rotations`, scores).
4. Explicit statement of what is visibly resolved vs what remains open.

---

## 4. Six-Pillar Human Acceptance Checklist

| Pillar | What the human reviewer verifies on continuous footage | Automated pre-check |
|---|---|---|
| **1. Purposeful positioning & spacing** | Distinct attack/defence shape, support lanes, goal-side marking; no full-team swarming around the ball | `tests/teamSpacing.spec.ts`, `tests/tactical_ai_*` |
| **2. Contest & rule readability** | Tackles, marks, kick-ins/kick-outs, frees, 50 m / dissent penalties, and score restarts read cleanly | `tests/lawsBoundary.spec.ts`, `core_tests` |
| **3. Ball fidelity** | AFL oval Sherrin (no round sprite obscuring close/medium views; clean drop-punt tumble/roll/carry) & Gaelic size-5 round ball | `tests/ballFidelity.spec.ts`, `core_tests` |
| **4. Motion coherence** | Zero sustained backwards running, coherent kick/handpass release frames, clean foot contact without skate | `tests/locomotionDirection.spec.ts`, `test-motion-model` |
| **5. Broadcast presentation** | Unoccluded camera framing, legible HUD/scorebug, set-piece framing, no stadium canopy clipping | `tests/canopyCapture.spec.ts`, `tools/capture_review.mjs` |
| **6. Real-device performance** | `<= 16.67 ms` (60 FPS) P95 on target desktop/laptop GPU with zero LOD pop-in regressions | `budget_audit.py` + device `--bench` / `live_timing` |
