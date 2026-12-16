# #923 Cross-sport motion-sidecar conformance — audit (2026-12-16)

## Parent / issue
#635 programme, #645 gates, #692 motion, #698 harness, #777 contracts, #919 blocker (self-containment). Related #413/#449.

## Requirements (issue #923)

1. Small redistributable fixture corpus (idle/walk/jog/sprint/turn/stop + Gaelic/Hurling/Aussie actions, provenance+hash, missing-contact cases)
2. Exact-match + tolerance assertions across C and TS readers (schema version, clip/action IDs, stride/cadence, contacts, bones/sockets, ball, provenance)
3. Negative fixtures (malformed JSON, bad hash/range, missing clip, rig mismatch, bad version, unknown optional)
4. Feature/entry/playback-rate comparison where semantics shared; document deltas
5. Prove metadata cannot alter sim events/possession/ball/scoring via deterministic before/after
6. CI job (no API creds/GPU) running exporter validation + 3 runtimes against same fixtures; machine report with fixture/consumer/schema/mismatch/SHA
7. Visual capture recipes per sport; human review separate
8. Doc for 4th sport

## What already ships

| piece | where | notes |
|---|---|---|
| **Sidecar exporter** `forge.py motion-sidecar <glb>` | `sprite_forge/sforge/motion_sidecar.py` + `MOTION_SIDECAR_SCHEMA.md` | schema `sforge.motion_sidecar/1`, provenanc e+`content_sha256`, `rig`/`clips`/`actions`/`ball`/`sockets`, `forge.py motion-sidecar --check` |
| **Gaelic consumer** | `shared/gaa/motion_sidecar.{h,c}` + `Gaelic_Football_3d/src/main.c:loadMotionSidecar()` | reads stride/contact/grip, fallback to C constants, `tests/motion_sidecar_tests.c` parity |
| **Hurling consumer** | `Hurling_3d/src/main.c` `--model` + `Hurling_3d/tests/motion_sidecar_tests.c` | 0.0365 sliotar, `hurley_bas`, sockets |
| **Aussie** | TypeScript runtime (no sidecar yet) | existing `ballFidelity`, `teamSpacing` etc but no sidecar conformance |
| **Individual tests** | `sprite_forge/tools/test_motion_sidecar.py`, `test_sport_profiles.py`, `test_studio_parity.py` | per-exporter/per-reader pass; no cross-runtime same-fixture gate |

## Gap

No single corpus is consumed by Sprite Forge + all three runtimes (AC 1), no tolerances doc (AC 3), no negative fixtures (AC 4), no cross-runtime feature/entry comparison (AC 5), no proof that metadata cannot alter sim (AC 6), no unified CI job (AC 7), no visual recipes corpus (AC 8).

## This slice — fixture corpus + exact-match gate (AC 1-3 minimal, #783 P5 first step)

1. **Fixture corpus** `tests/fixtures/sidecar_conformance/` (5 JSON, redistributable, no GLB, no Meshy creds):
   * `gaelic_minimal.motion.json` — 2 locomotion clips (idle, jog) + 2 actions (kick, handpass), all required keys, valid hash
   * `hurling_minimal.motion.json` — 1 locomotion + 1 action (strike_overhead→kick, `hurley_bas`), hurling `ball`/`sockets`, no fingers/stride
   * `aussie_minimal.motion.json` — 2 locomotion + 1 action (kick, `foot`), oval-ball carry socket
   * `malformed.json` — truncated JSON (negative: exporter rejects)
   * `bad_hash.json` — valid JSON with `content_sha256` mismatch (negative: both C readers reject)

2. **Tolerances doc** `tests/fixtures/sidecar_conformance/README.md` — exact-match fields (schema, clip/action IDs, bone names, provenance) vs numeric tolerances (stride ±0.001 m, cadence ±0.5 spm, ball ±0.0001 m, clearance ±0.0001 m)

3. **Cross-runtime gate** `tests/test_sidecar_conformance.py` + `shared/gaa/tests/sidecar_conformance_tests.c` + `aussies_rules_3d/tests/sidecarConformance.spec.ts`:
   * Python re-validates exporter output via `motion_sidecar.validate`
   * C readers (`gaelic`, `hurling`) load each fixture, assert exact-match + tolerances, assert negative fixtures are rejected/fallback, assert no sim-state mutation after load
   * TS reader loads Aussie fixture and asserts same keys within tolerances

4. **CI** `.github/workflows/sidecar-conformance.yml` — exporter validation + 3 runtimes on same fixtures, publishes `conformance-report.json` with fixture/consumer/schema/mismatch/SHA

No visual recipes / 4th-sport doc in this slice (next slice). No rewrites of AME/TS runtime.

## Verification

```
python3 tests/test_sidecar_conformance.py
cc … shared/gaa/tests/sidecar_conformance_tests.c … && ./a.out
npm --prefix aussies_rules_3d exec vitest run tests/sidecarConformance.spec.ts
```

All three must agree on the same 3 positive fixtures and reject the 2 negatives. `gh workflow run sidecar-conformance.yml`.

## Files

* `tests/fixtures/sidecar_conformance/{gaelic,hurling,aussie}_minimal.motion.json` + `malformed.json` + `bad_hash.json`
* `tests/fixtures/sidecar_conformance/README.md`
* `tests/test_sidecar_conformance.py`
* `shared/gaa/tests/sidecar_conformance_tests.c`
* `aussies_rules_3d/tests/sidecarConformance.spec.ts`
* `.github/workflows/sidecar-conformance.yml`
* `reviews/923-conformance/README.md` (this audit)
