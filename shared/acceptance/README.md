# Shared acceptance schemas (#1007, slice 1)

Machine-readable contracts for the gameplay-realism acceptance system across
**Gaelic Football 3D**, **Hurling 3D** and **Aussie Rules 3D**. The schemas
are the shared layer; each sport's evidence producers validate against them.

## Schemas (`schema/`)

| schema | covers | produced by today |
|---|---|---|
| `telemetry.schema.json` | line-delimited telemetry records: `stateDigest` (authoritative MatchCore state digests), `teamShape` (family B tactical observations), `motionContact` (family C/D motion, pose and contact observations joined to the authoritative event stream) | Aussie scenario runner emits all three families (`<fixture>.telemetry.jsonl`; slice 2: `teamShape`/`motionContact` via `tools/acceptance_telemetry.ts`, render-side fields listed in `missing`) |
| `result.schema.json` | `FixtureSummary` and `ScenarioSuiteSummary` (the scenario-suite artifacts) and `AcceptanceReport` (per-family verdicts A–F, explicit `skippedChecks`, suites bundle, baseline comparison, human-review record) | scenario runner emits the two summary shapes; `AcceptanceReport` is the per-sport acceptance-run envelope |
| `capture.schema.json` | rendered capture metadata (family E): scenario/camera-path ids, artifacts with sha256, visibility metrics, renderer mode (software vs GPU), explicit `missing` accounting | the #1030 match recording (`docs/MATCH_RECORDING.md`) emits these manifests for all three sports; `validate_capture_manifest.mjs` checks them in `match-recording.yml` |
| `capture-report.schema.json` | annotated capture regression report (slice 3): per-check verdicts with frame/tick/time annotations, `skippedChecks`, `missing`, fail-closed `pass` | `capture_report.mjs` emits one per recorded capture in `match-recording.yml`, matched against the pinned scenario matrix (`capture_scenarios.json`, versioned thresholds) |

## Design rules (from #1007)

1. **Layers do not substitute for each other.** Family verdicts A–F are
   recorded separately in `AcceptanceReport.families`; a pass in one family
   never masks another.
2. **Missing evidence is never a pass.** Every record family carries an
   explicit `missing` list (telemetry/capture) and every report carries
   `skippedChecks`; an overall pass requires `skippedChecks` to be empty and
   every family to be `pass` or deliberately `not-run` with a listed reason.
3. **Provenance is exact.** Every artifact carries the repository SHA; suite
   summaries carry command, toolchain and presentation mode. Seeds, rulesets
   and asset hashes belong in the fixture/report payloads.
4. **Software rendering is a tripwire.** `capture.schema.json` requires
   `mode: "software" | "gpu"` and named `device` for performance-class
   claims.
5. **Human review stays human.** `AcceptanceReport.humanReview` records the
   rubric/reviewer/verdict; automated scores never silently close an issue.
6. **No weakening.** Threshold changes ship in the same PR as the change and
   say why; gates are never lowered only to make a build green.

## Validation (fail closed)

```sh
# after any suite run:
node shared/acceptance/validate.mjs <artifacts-dir>
# e.g. (Aussie Rules 3D):
node shared/acceptance/validate.mjs scenario-artifacts
```

## Capture regression reports (slice 3)

`capture_report.mjs` turns one rendered capture (manifest + frame-trace
sidecar + optional pinned baseline) into an annotated regression report:

```bash
node shared/acceptance/capture_report.mjs --manifest <out.mp4.manifest.json> \
  [--baseline <pinned-manifest.json>] [--registry shared/acceptance/capture_scenarios.json] \
  --out <out.capture-report.json> [--gate]
```

- Checks: manifest contract, artifact/trace sha256 on disk, frame accounting
  (unique+duplicate == decoded; complete captures decode back exactly),
  cadence and duplicate mass against `capture_scenarios.json` thresholds,
  per-frame tick cadence with frame/tick/time annotations, camera-jump /
  ball-visibility / target-loss / player-visibility screening (slice 4,
  NDC safe-region rule `|x|,|y| <= 0.78` from `captureVisibility.ts`), the
  landing-context switch defect class (slice 4, BroadcastCamera rig
  diagnostics per frame — mirrors the `cameraMotion.spec` gates of
  #491/#672), pinned-scenario identity (sport/scenarioId/cameraPathId/seed
  + variant), and same-seed sim-trace determinism against a pinned baseline.
  Required-check sets are declared per pinned scenario in the registry
  (`checks`), so sport-specific applicability is explicit (e.g.
  landing-context is Aussie-only).
- Fail-closed: `pass` requires every required check green **and** an empty
  `missing` list — missing evidence is never a pass. Out-of-scope checks
  (e.g. baseline comparison before slice 5 pins baselines) land in
  `skippedChecks` with a reason.
- `--gate` exits 1 on findings for CI gating; default mode is evidence-only.
- Tests: `node shared/acceptance/tests/test_capture_report.mjs` (synthetic
  fixtures; no renders required).

Exit codes: `0` valid, `2` violations or missing artifacts (fail closed),
`3` usage. `arena-fc-scenarios.yml` runs the validator as a required step.

## Cross-sport mapping (existing evidence)

| sport | family A evidence | family B/C/D hooks |
|---|---|---|
| Aussie Rules 3D | scenario suite (19 fixtures, run-pair + presentation parity, multi-seed) | `teamShape`/`motionContact` records slot into the runner's telemetry; metric bands already in the manifest |
| Gaelic Football 3D | `make test-full-match` trace fixture (seeded, byte-stable) + `ai_match_ab` goldens (rule/learned/hybrid rows, byte-exact since #989) | AME pose-parity suites (`tests/ame_pose_parity_tests.py`), motion sidecar tests |
| Hurling 3D | `make test-full-match` (252k-tick trace fixture, byte-stable) + `ai_match_ab` goldens | AME/squad model tests, hurling rules traceability (#709) |

Later slices attach per-sport `AcceptanceReport` files that bundle these
suites with family verdicts and baseline comparisons.
