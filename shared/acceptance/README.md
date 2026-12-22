# Shared acceptance schemas (#1007, slice 1)

Machine-readable contracts for the gameplay-realism acceptance system across
**Gaelic Football 3D**, **Hurling 3D** and **Aussie Rules 3D**. The schemas
are the shared layer; each sport's evidence producers validate against them.

## Schemas (`schema/`)

| schema | covers | produced by today |
|---|---|---|
| `telemetry.schema.json` | line-delimited telemetry records: `stateDigest` (authoritative MatchCore state digests), `teamShape` (family B tactical observations), `motionContact` (family C/D motion, pose and contact observations joined to the authoritative event stream) | Aussie scenario runner emits all three families (`<fixture>.telemetry.jsonl`; slice 2: `teamShape`/`motionContact` via `tools/acceptance_telemetry.ts`, render-side fields listed in `missing`) |
| `result.schema.json` | `FixtureSummary` and `ScenarioSuiteSummary` (the scenario-suite artifacts) and `AcceptanceReport` (per-family verdicts A–F, explicit `skippedChecks`, suites bundle, baseline comparison, human-review record) | scenario runner emits the two summary shapes; `AcceptanceReport` is the per-sport acceptance-run envelope |
| `capture.schema.json` | rendered capture metadata (family E): scenario/camera-path ids, artifacts with sha256, visibility metrics, renderer mode (software vs GPU), explicit `missing` accounting | graphics shots / gameplay recording jobs (arena-fc-quality) map onto this shape |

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
