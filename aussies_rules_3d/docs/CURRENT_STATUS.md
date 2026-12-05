# Aussie Rules 3D — Current Status & Dependency Audit (#505)

This is the authoritative status page for `aussies_rules_3d/`. Earlier point-in-time reviews that still describe the pre-installation 32-clip baseline, `86` / `190` / `193` tests, or the five prior `npm audit` findings are retained as historical records with superseded notices below.

## 1. Current Runtime & Asset Contract

| Area | Current verified state | Source / gate |
|---|---|---|
| Squad GLB (`public/assets/gaelic_player.glb`) | **52 joints**, **49 clips** (`32` base clips + **`17` installed owned `mz_aussie_*` clips**), **9 looks** (`v0_`..`v8_`) | `scripts/check.mjs` (`5/5`), `tests/ownedClips.spec.ts` |
| Owned motion provenance | All `17` `mz_aussie_*` clips carry `LicenseRef-Owned-Meshy`, `redistribution: "yes"`, and `contactFraction: -1` (no fabricated contact frames) | `public/assets/afl_owned_motion_sources.json`, `shared/arena_motion/corpus_audit.py` |
| Motion database (`public/assets/afl_motion.json`, `afl_motion_features.json`) | **49 clips**, **1,707 × 24-dim** feature rows (`facing_root_xz`, `0.2`/`0.4`/`0.6` s horizons) | `tests/ownedClips.spec.ts`, `tests/motion.spec.ts`, `tests/motionParity.spec.ts` |
| Runtime kit & guernseys | 12 procedural club guernsey patterns + squad numbers via `src/render/guernsey.ts`; `afl_player.glb` optional override falls back cleanly to `gaelic_player.glb` | `tests/guernsey.spec.ts`, `tests/jerseyUvs.spec.ts` |
| Optional LOD candidate (`tools/out/gaelic_player.lod.glb`) | Not shipped in `public/assets/`; runtime LOD pruning (`src/render/lod.ts`) stays inert until an owner-approved visual/GPU swap | `docs/LOD_CANDIDATE.md`, `.github/workflows/aussies-rules-motion-ab.yml` |
| Verification harness (`node scripts/check.mjs`) | **5/5 checks**: TypeScript (`tsc --noEmit`), Vitest suite (**334 passed \| 3 skipped (337)** default; the 3 skipped tests are optional native C/WASM probes run in CI), Vite production build (`dist/`), glTF binary validity, 52-joint / 49-clip / 9-look squad contract | `scripts/check.mjs`, `.github/workflows/sports-baseline-traces.yml`, `.github/workflows/motion-runtime-benchmark.yml` |

## 2. NPM Dependency Security Audit & Disposition

### Production runtime exposure

- **`dependencies`**: only `three@^0.187.0` is shipped in the browser/PWA runtime bundle (`dist/`). **`npm audit` reports 0 vulnerabilities in production runtime dependencies.**
- **`devDependencies`**: `typescript`, `vite`, `vitest`, and `electron` are developer/CI tooling only. Note that `electron` (`electron/main.cjs`) is an optional desktop wrapper (`npm run desktop`) loading the local `dist/index.html` with `contextIsolation: true`, `nodeIntegration: false`, `sandbox: true`, and external links routed via `setWindowOpenHandler`.

### Triage & remediation of the 5 baseline findings

| Finding / package | Baseline severity | Exposure & exploitability in `aussies_rules_3d` | Disposition |
|---|---|---|---|
| `tinypool` (`<=2.1.1`, GHSA-5gmw-xhrv-c9v3 / GHSA-85c8-ppgw-ccpr) | Critical | Transitive test-runner dependency of `vitest@^3.2.4`. Dev/CI only; never bundled into `dist/` or shipped to browsers. | **Remediated**: upgraded `vitest` to `^5.1.2` (pulls patched `tinypool`). |
| `@vitest/mocker` (`<=4.1.11`, GHSA-82fw-gwwq-j7x9 / GHSA-qxg6-89mg-rqv8) | Moderate | Transitive test-runner dependency of `vitest@^3.2.4` (dev/CI test server only; not bundled). | **Remediated**: upgraded `vitest` to `^5.1.2` (pulls `@vitest/mocker` `>=4.1.12`). |
| `electron` (`<=42.11.15`, multiple Chromium/Electron advisories) | High | Direct `devDependency` (`^33.4.11`) for optional offline desktop shell (`electron/main.cjs`) and CI capture scripts (`tools/ci_capture.cjs`, `tools/live_timing.cjs`, `tools/motion-browser/measure.cjs`); never in web/PWA `dist/`. | **Remediated**: upgraded `electron` to `^45.6.0` and updated `console-message` handlers in `ci_capture.cjs` and `live_timing.cjs` to support Electron 35+ `Event.message` details alongside positional args. |
| `extract-zip` (`*`, GHSA-jmr9-qjv8-65gv / GHSA-7pqw-9j4j-h8q3) | High | Transitive install-time dependency of `electron@^33.4.11` (`@electron/get`); dev/CI install only. | **Remediated**: `electron@^45.6.0` replaces `extract-zip` with `@electron-internal/extract-zip`. |

Post-remediation `npm audit` result on `package-lock.json`: **0 vulnerabilities** (`0` critical, `0` high, `0` moderate, `0` low).

## 3. Reproducible Clean Install & Verification

```bash
cd aussies_rules_3d
ELECTRON_SKIP_BINARY_DOWNLOAD=1 npm ci   # omit env var if Electron desktop binary is needed
npm audit
node scripts/check.mjs
```

- Use `ELECTRON_SKIP_BINARY_DOWNLOAD=1` in sandboxed environments where GitHub release asset downloads are restricted; Electron binary runtime scripts (`tools/ci_capture.cjs`, `tools/live_timing.cjs`, `tools/motion-browser/measure.cjs`) are exercised on GitHub Actions (`ubuntu-latest`) in `.github/workflows/aussies-rules-motion-ab.yml`, `.github/workflows/aussie-live-timing.yml`, and `.github/workflows/motion-browser-benchmark.yml`.
- The 3 skipped tests under bare `npx vitest run` (`tests/motionParity.spec.ts`, `tests/authoredMotionBenchmark.spec.ts`, `tests/motionRuntimeBenchmark.spec.ts`) require compiled native/WASM motion probes (`MOTION_CONTRACT_PROBE` / `MOTION_NATIVE_PROBE`) and execute in `.github/workflows/sports-baseline-traces.yml` and `.github/workflows/motion-runtime-benchmark.yml`.

## 4. Honest Acceptance Status & Remaining Limitations

- **No real-GPU / real-device FPS or visual sign-off**: desktop/mobile frame times, draw calls, and visual clip fidelity remain unverified on physical hardware; CI visual captures use SwiftShader software WebGL (proxy only).
- **MakeHuman `afl_player.glb` rebuild**: `tools/build_afl_player.py` remains unexecuted in CI/sandbox because MakeHuman CC0 packs download from `files.makehumancommunity.org`; `gaelic_player.glb` remains the shipped squad asset.
- **Cross-language motion & diagnostics contract (#499)**: canonical TS/C/Python interface inventory, schema/API version table, unknown-metadata rules, shared parity fixtures (`../shared/arena_motion/contracts/parity_vectors.json`), and explicit C-helper-vs-browser non-integration boundary live in [`../docs/architecture/CROSS_LANGUAGE_MOTION_CONTRACT.md`](../../docs/architecture/CROSS_LANGUAGE_MOTION_CONTRACT.md).
- **Gameplay & motion follow-ups**: tackle/possession correlation (#486), aerial/boundary/spoil coverage (#488), camera/contest visual acceptance (#491), reproducible owned-motion/LOD builds (#500), and real-device perf budgets (#503) remain tracked separately under programme #479 / #635.

## 5. Historical Snapshots (Archived / Superseded Baseline Statements)

The documents below capture earlier engineering milestones and still contain historical counts (`32` clips, `86`/`190`/`193` tests, un-installed 17 owned clips, or 5 `npm audit` findings). Read them as historical context alongside this status page:

- `docs/DEPENDENCY_REBUILD.md` — historical Sprite Forge refresh & initial 17-clip installation handover (`190` / `193` tests, pre-remediation `5` audit findings).
- `docs/AFL_PLAYER.md` — historical guernsey runtime & pending `afl_player.glb` note (`32`-clip reference).
- `docs/LOD_CANDIDATE.md` — historical LOD candidate bake note (`32`-clip reference).
- `docs/MOTION_GRAPHICS_REVIEW.md` — 2026-11-07 Phase 0–4 engineering review (`32`-clip / `1,273`-row / `105`-test snapshot).
- `docs/GAP_ANALYSIS_PS5.md` — 2026-11-06 PS5-era gap analysis (`32`-clip / `1,273`-row snapshot).
- `docs/GAMEPLAY_RECOVERY.md` & `docs/DESIGN_REVIEW.md` — historical gameplay recovery (`190` tests) and initial design review (`86` tests).
