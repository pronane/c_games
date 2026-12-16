# #698 Full-match human acceptance harness — audit (2026-12-16)

## Parent / issue
#690 AAA parity, #698 harness + continuous footage gates. Depends on #777 contracts, #692 motion, #781 physics, #695 broadcast.

## Requirements (issue #698)

1. Deterministic full-match/long-passage runners with fixed seeds
2. Capture pipeline: continuous video + telemetry at known revisions
3. Explicit 6-pillar checklist: positioning, contest, ball, motion, presentation, performance
4. Before/after protocol for every visual/AI change
5. Real-device performance capture as required gate
6. Issues open until human review of footage
7. Headless core (sim + AME) runnable via #777 contracts for CI + cross-lang parity

AC: harness documented + runnable from CI/local; at least one full-match artifact per baseline/milestone; checklist used per PR; no closure on counters; headless exercises #777.

## What already ships

| piece | where | notes |
|---|---|---|
| **Deterministic runners** — Gaelic 5×10 identical SHA-256 traces; Aussie 5 seeded pressure traces | `docs/architecture/baselines/gaelic_trace.sh` + `gaelic_trace.c` (60 Hz fixed-step) and `aussies_rules_3d/tests/deterministicBaseline.spec.ts` | `full_match_acceptance.py` runs both; hashes are `commit`+`tick` deterministic |
| **Capture pipeline** — Aussie `ci_capture.cjs` + `capture_review.mjs` + `pressure_review.mjs`; Gaelic `--screenshots`/`--demo`/`--broadcast-demo`/`--shot-director` | `.github/workflows/aussies-rules-motion-ab.yml`, `gaelic-frontend-baseline.yml`, `gaelic-motion.yml` | continuous video + stills + telemetry at pinned SHAs |
| **Checklist** — 6 pillars in `FULL_MATCH_ACCEPTANCE.md` §4 | `docs/architecture/FULL_MATCH_ACCEPTANCE.md` | `purposeful_positioning_and_spacing` … `real_device_performance`, `pending_human_review` until footage sign-off |
| **Before/after** — 40-char `head_sha`+`baseline_sha`, same seed/camera/res/tick, machine telemetry, “what is visible” statement | `CI_EVIDENCE_CONTRACT.md` + `FULL_MATCH_ACCEPTANCE.md` §3 | enforced per PR by reviewer |
| **Performance** — `budget_audit.py` + `--bench` | `shared/arena_motion/budget_audit.py`, `docs/architecture/baselines/motion_runtime.c` | `acceptance_scope: ci_proxy_verified` until `gpu_real_device_verified` with p50/p95/p99 |
| **Headless AME** — `arena_motion` pure C99, no engine types, `am_build_features` + `am_search` deterministic | `shared/arena_motion/arena_motion.{h,c}`, `tests/test_parity_vectors.py`, `tests/test_python_parity.py` | parity vectors prove C↔Python same `selected row` within epsilon |
| **Harness doc** — `docs/architecture/FULL_MATCH_ACCEPTANCE.md` + `docs/architecture/baselines/full_match_acceptance.py` | this file | `python3 docs/architecture/baselines/full_match_acceptance.py --out report.json` runnable CI/local |

## Gap closed by this slice

`full_match_acceptance.py` ran Gaelic + Aussie + `budget_audit` but did **not** explicitly exercise the headless AME contract that makes requirement 7 machine-checked. A PR could green the harness while AME parity silently drifted.

This slice wires the two existing parity suites into the harness report so requirement 7 is a gate, not just a doc note:

* `shared/arena_motion/tests/test_parity_vectors.py` — C parity vectors (feature layout, distance metric, selected pose)
* `shared/arena_motion/tests/test_python_parity.py` — Python re-implementation vs same vectors
* harness emits `ame_parity: {c_vectors, python_parity, status}` in `report.json` and fails closed (`exit 2`) if either suite fails, matching the deterministic-runner failure mode

No new workflow, no new binary — reuses the two suites already in CI via `make test` and `sprite-forge-tests.yml`. The one-line doc fix in `FULL_MATCH_ACCEPTANCE.md` makes the three-stage command the canonical one.

## Verification

```
python3 docs/architecture/baselines/full_match_acceptance.py --out /tmp/report.json
jq .ame_parity /tmp/report.json   # {c_vectors: "pass", python_parity: "pass", status: "pass"}
python3 docs/architecture/baselines/full_match_acceptance.py --out /tmp/report.json --skip-aussie  # still gates AME
```

Deterministic, headless, no display/GPU/Meshy creds — same `ci_proxy_verified` scope; `human_gpu_signoff.pending` until real-device footage remains.

## What remains for human acceptance

* At least one published full-match artifact set per sport per milestone (req 2) — CI already publishes `gaelic-frontend-baseline` + `aussies-rules-motion-ab` artifacts; needs curated baseline SHA + checklist sign-off per `FULL_MATCH_ACCEPTANCE.md` §4.
* Real-device p95 <=16.67 ms sign-off (req 5) — `gpu_real_device_verified` scope.
* No visual/AI issue closed on counters alone (req 6) — reviewer process.

## Files

* `docs/architecture/baselines/full_match_acceptance.py` — gate AME parity
* `docs/architecture/FULL_MATCH_ACCEPTANCE.md` — canonical 3-stage command
* `reviews/698-harness/README.md` — this audit
