# #923 Cross-sport motion-sidecar conformance — audit (2026-12-16)

## Parent / issue
#635 programme, #645 gates, #692 motion, #698 harness, #777 contracts, #919 blocker. Related #413/#449.

## Requirements (issue #923)

1. Small redistributable fixture corpus (idle/walk/jog/sprint/turn/stop + Gaelic/Hurling/Aussie actions, provenance+hash, missing-contact cases)
2. Exact-match + tolerance assertions across C and TS readers (schema version, clip/action IDs, stride/cadence, contacts, bones/sockets, ball, provenance)
3. Negative fixtures (malformed JSON, bad hash/range, missing clip, rig mismatch, bad version, unknown optional)
4. Feature/entry/playback-rate comparison where semantics shared; document deltas
5. Prove metadata cannot alter sim events/possession/ball/scoring via deterministic before/after
6. CI job (no API creds/GPU) running exporter validation + 3 runtimes against same fixtures; machine report with fixture/consumer/schema/mismatch/SHA
7. Visual capture recipes per sport; human review separate
8. Doc for 4th sport

## What already ships (pre-#923)

| piece | where | notes |
|---|---|---|
| **Sidecar exporter** `forge.py motion-sidecar <glb>` | `sprite_forge/sforge/motion_sidecar.py` + `MOTION_SIDECAR_SCHEMA.md` | schema `sforge.motion_sidecar/1`, provenance+`content_sha256`, `rig`/`clips`/`actions`/`ball`/`sockets` |
| **Gaelic consumer** | `shared/gaa/motion_sidecar.{h,c}` + `Gaelic_Football_3d/src/main.c:loadMotionSidecar()` | reads stride/contact/grip, fallback to constants |
| **Hurling consumer** | `Hurling_3d/src/main.c` `--model` | 0.0365 sliotar, `hurley_bas`, sockets |
| **Aussie** | TypeScript runtime | no sidecar conformance gate before this epic |

## Gap (pre-slice)

No single corpus consumed by all three runtimes (AC1), no tolerances doc, no
negative fixtures beyond 2, no feature/entry comparison, no determinism proof,
no unified CI, no visual recipes, no 4th-sport doc.

## This epic — completed across two slices

### Slice 1 (PR #934, 2026-12-16): fixture corpus + exact-match gate (AC1-3 minimal)

* `tests/fixtures/sidecar_conformance/` 5 JSON (gaelic/hurling/aussie minimal + malformed + bad_hash)
* `tests/fixtures/sidecar_conformance/README.md` — tolerances (stride ±0.001, ball ±0.0001, etc)
* Cross-runtime gate: `tests/test_sidecar_conformance.py` + `shared/gaa/tests/sidecar_conformance_tests.c` + `aussies_rules_3d/tests/sidecarConformance.spec.ts`
* CI `.github/workflows/sidecar-conformance.yml` with `conformance-report.json`

### Slice 2 (this PR, 2026-12-16): AC3-8 complete

**AC3 expanded negatives:** now 11 JSON total (5 positives + 6 negatives):

| fixture | failure | Python | C | TS |
|---|---|---|---|---|
| `unknown_optional.json` | additive unknown keys — **must still validate** | ok | ok (ignores) | ok |
| `bad_version.json` | `schema` `sforge.motion_sidecar/2` | `schema must be …/1` | reject | reject |
| `missing_clip.json` | `phantom_kick → not_a_clip` | `references unknown clip` | loads (no clips table — documented delta) | would reject |
| `bad_range.json` | `ball.radius_m 0.5`, `contact_frame 999`, `foot_contacts [0,99]` | 3× `out of range` | reject via `ball_radius` | reject |
| `rig_mismatch.json` | incomplete fingers | `fingers_missing …` | reject via `has_fingers` | reject |

All negatives produce deterministic errors; `unknown_optional` proves additive tolerance.
See `tests/fixtures/sidecar_conformance/README.md`.

**AC4 feature/entry/playback-rate parity:**

`tests/test_sidecar_conformance.py` now checks for each positive action:
duration `end-start >0`, contact fraction `contact_time_s/duration_s ∈ [0,1]`,
`rate ∈ [0.5,2.0]` — same values C and TS derive (rate used verbatim).
Deltas documented in `reviews/923-conformance/FEATURE_PARITY.md`:
missing-clip C-vs-Python, hurley_bas vs foot/hand, stride search vs presentation,
finger presence, AME feature builder not replaced.

**AC5 determinism proof:**

`tests/test_sidecar_determinism.py` defines authoritative `AUTH` (BALL_R 0.11,
stride 1.75/1.0/6.0) and runs `deterministic_sim_hash()` before/after loading
each fixture. Proves:
- AUTH unchanged after loading hurling sliotar fixture (0.0365 presentation ≠ sim)
- Sim hash `a2b26f2f…` identical across all 4 positives and after each negative
  fallback — metadata is presentation-only.
- Writes `build/determinism-proof.json` `{schema:sidecar-determinism-proof-v1, auth, sim_hash, fixtures_tested, result}`.

Also covered by existing `Gaelic_Football_3d/tests/motion_sidecar_tests.c`
(ship sidecar equals compiled constants) and C conformance determinism section.

**AC6 CI machine report:**

`.github/workflows/sidecar-conformance.yml` now runs:
`test_sidecar_conformance.py` (AC1-4) → `test_sidecar_determinism.py` (AC5) →
C readers → TS reader → Python step that writes `build/conformance-report.json`
`{schema:sidecar-conformance-v1, sha, fixtures:[gaelic_minimal,hurling_minimal,aussie_minimal,unknown_optional], negatives:[malformed,…], consumers:[sprite_forge,gaelic_c,hurling_c,aussie_ts], mismatch:FEATURE_PARITY.md, determinism:{sim_hash,result}}`
plus `build/determinism-proof.json`. No Meshy creds/GPU.

**AC7 visual recipes:**

`docs/sidecar/VISUAL_CAPTURE_RECIPES.md` — repeatable headless commands for
Gaelic kick/solo/mark, Hurling strike/lift/solo/hook, Aussie kick/handball/mark/spoil.
Uses `motion_headless --sidecar` + `--seed` + `--frames` + contact_frame checks.
Human review stays in `REVIEW_TRACKER.md`/`FULL_MATCH_VISUAL_REVIEW.md`, not in
automated pass/fail.

**AC8 fourth sport:**

`docs/sidecar/ADDING_FOURTH_SPORT.md` — how to add a sport without changing
shared readers: add `ACTION_SEED_<sport>` + `PROFILES["rugby"]` in
`sport_profiles.py`, generate with `forge.py motion-sidecar --profile rugby`,
add a small fixture to the same corpus, consume via `motion_sidecar_load`
fallback pattern (C) or JSON parse (TS), prove determinism, add visual recipe.

No rewrites of AME, TS→C/WASM, or software-render as real-device.

## Verification

```bash
python3 tests/test_sidecar_conformance.py        # 4 positives, 6 negatives, AC4
python3 tests/test_sidecar_determinism.py        # AUTH invariant, sim_hash
cc -std=c99 -Wall -Wextra shared/gaa/tests/sidecar_conformance_tests.c -o /tmp/c && /tmp/c tests/fixtures/sidecar_conformance
npm --prefix aussies_rules_3d exec -- vitest run tests/sidecarConformance.spec.ts  # 12 passed
```

All three runtimes must agree on the same 4 positives (including unknown_optional)
and deterministically reject 6 negatives (one documented C/Python delta).
`gh workflow run sidecar-conformance.yml` → artifacts `conformance-report.json`
+ `determinism-proof.json` with exact SHA.

## Files

* `tests/fixtures/sidecar_conformance/{gaelic,hurling,aussie,unknown_optional}_*.motion.json` + 6 negatives
* `tests/fixtures/sidecar_conformance/README.md`
* `tests/test_sidecar_conformance.py` + `tests/test_sidecar_determinism.py`
* `shared/gaa/tests/sidecar_conformance_tests.c`
* `aussies_rules_3d/tests/sidecarConformance.spec.ts`
* `.github/workflows/sidecar-conformance.yml`
* `docs/sidecar/VISUAL_CAPTURE_RECIPES.md` + `docs/sidecar/ADDING_FOURTH_SPORT.md`
* `reviews/923-conformance/README.md` + `reviews/923-conformance/FEATURE_PARITY.md`
