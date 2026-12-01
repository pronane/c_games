# Performance Budgets, Real-Device Acceptance & Agent CI Evidence Contract (#641)

This contract governs performance, geometry, texture/VRAM, animation-library budgets, real-device verification, and machine-readable CI evidence across `Gaelic_Football_3d`, `Hurling_3d`, `aussies_rules_3d`, and `shared/arena_motion/`.

## 1. Quality-Tier & Asset Budgets

Machine-readable targets live in [`shared/arena_motion/budget_targets.json`](../../shared/arena_motion/budget_targets.json) and are aligned with:
- [`shared/gaa/gaa_render_tier.h`](../../shared/gaa/gaa_render_tier.h) (`GAA_RENDER_TIER_LAPTOP` and `GAA_RENDER_TIER_BROADCAST`)
- [`sprite_forge/schemas/asset_budgets.json`](../../sprite_forge/schemas/asset_budgets.json) (`web`, `desktop`, `mobile`)
- [`arena-fc/Tools/benchmark_targets.json`](../../arena-fc/Tools/benchmark_targets.json) (reference regression model)

| Tier / Client | Target FPS / Frame Budget | Render Scale | Shadow Map Max | LOD1 / LOD2 (m) | Per-Player LOD0 Max Tris | GLB Max (MB) | Anim Buffer Max (MB) | VRAM / Textures Ceiling |
|---|---|---|---|---|---|---|---|---|
| `laptop` (`Gaelic` / `Hurling`) | 60 FPS / 16.67 ms | 0.85x | 0 (contact) | 20 / 36 | 45,000 / 15,000 | 36.0 / 4.0 | 8.0 / 2.0 | 128 MB VRAM (`runtime_textures <= 4.0 MB`) |
| `broadcast` (`Gaelic` / `Hurling`) | 60 FPS / 16.67 ms | 1.00x | 4096 | 42 / 68 | 45,000 / 15,000 | 36.0 / 4.0 | 8.0 / 2.0 | 256 MB VRAM (`runtime_textures <= 4.0 MB`) |
| `web` (`aussies_rules_3d`) | 60 FPS / 16.67 ms | 1.00x | WebGL2 | — | 45,000 | 20.5 | 4.0 | 64 MB VRAM (`<= 12 MB` embedded images) |

Motion search CPU budgets:
- C99 `AMDatabase` 24-dim query (`30` players): `<= 0.15 ms` per frame (`motion_headless`).
- TypeScript / WASM motion search (`36` players): `<= 1.0 ms` per frame (`motionRuntimeBenchmark.spec.ts`).

Validate all shipped GLBs, animation payloads, variant triangle counts, runtime texture budgets, and `gaa_render_tier.h` tier parameters locally or in CI with:

```bash
python3 shared/arena_motion/tests/test_budget_audit.py
python3 shared/arena_motion/budget_audit.py --json
```

## 2. Real-Device vs CI Proxy Acceptance

Software rasterizers and headless capture environments (`SwiftShader`, `llvmpipe`, `lavapipe`, `Mesa Offscreen`, `Xvfb`) are valid **CI proxies** (`acceptance_scope: "ci_proxy_verified"`) for:
- Rules/simulation determinism and trace parity (`core_tests`, `gaelic_trace.sh`, `deterministicBaseline.spec.ts`).
- Headless pose, two-bone IK, inertial smoothing, paired contact, and motion search latency (`motion_headless`, `test-motion-model`).
- Asset provenance, manifest/rig/corpus/budget gates (`manifest.py`, `rig_audit.py`, `corpus_audit.py`, `budget_audit.py`).
- Static shader wiring and software pixel-diff regression checks (`pbr_render_tests.py`, `squad_model_tests.py`).

Software rasterizers **must not** be used to declare real-device GPU FPS, continuous-footage smoothness, LOD pop-in absence, shadow quality, or PBR look-dev sign-off. Those require `acceptance_scope: "gpu_real_device_verified"` with an explicit `human_gpu_signoff` (`approved: true`, named `device`, e.g., desktop GPU or laptop iGPU) and continuous gameplay capture or `--bench` frame-time percentiles on that device.

## 3. Agent PR Evidence Contract

Every PR that claims a motion, visual, or performance improvement must include on the **exact PR head SHA**:
1. **Exact 40-char `head_sha`** tested.
2. **Exact `commands`** executed locally and in CI.
3. **CI job URLs / check names** and uploaded **`artifacts`** (logs, traces, captures).
4. **Machine-readable `metrics` and `before_after`** numbers (e.g., `ms_per_iteration`, `max_variant_lod0_tris`, frame-time percentiles, contact distances).
5. **Honest `acceptance_scope`** (`ci_proxy_verified` vs `gpu_real_device_verified`) and `human_gpu_signoff`.

Validate a JSON evidence payload with:

```bash
python3 shared/arena_motion/budget_audit.py --validate-evidence path/to/evidence.json
```
