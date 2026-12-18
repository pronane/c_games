# #923 AC4 — Feature / Entry / Playback-Rate Parity & Deltas

Where semantics are shared between C (Gaelic/Hurling, `shared/gaa/motion_sidecar.c`)
and TypeScript (Aussie `aussies_rules_3d/`), the same sidecar fixture must yield
the same presentation values within tolerances. Where they diverge, deltas are
explicit.

## Shared semantics (must match within tolerances)

| Field | Source | Comparison | Tolerance | Status |
|---|---|---|---|---|
| `schema` | `sforge.motion_sidecar/1` | exact string | — | **match** on all 5 positives |
| `provenance.profile` | `gaelic`/`hurling`/`aussie` | exact | — | match |
| `ball.radius_m` | 0.11 gaelic/aussie, 0.0365 hurling | numeric | ±0.0001 | match |
| `ball.clearance_m` | 0.012 | numeric | ±0.0001 | match |
| `stride_limit.scale_max` | 1.75 gaelic/aussie, absent hurling | numeric | ±0.001 | match / absent-is-ok |
| `action.clip` | e.g. `kick_run` | exact | — | match |
| `action.start_s` / `end_s` | entry window | numeric | ±0.0001 s | match |
| `action.rate` (playback-rate) | 1.12 etc | numeric | ±0.001 | match — C and TS both use `rate` verbatim; no hidden scaling |
| `action.contact` kind | `foot`/`hand`/`hurley_bas`/`none` | exact enum | — | match |
| `action.contact_frame` | frame index, or `-1` | exact | — | in range `0..frames-1`; **exactly `-1` iff kind `none`** (explicit missing-contact; `none` with any other frame rejects) — match on all 5 positives |
| `action.contact_frame` | measured peak | exact int | 0..frames-1 | match |
| `action.contact_time_s` | peak time | numeric | ±0.01 s | match |
| `clips[].frames` / `duration_s` / `fps` | measured | numeric | frames exact, duration ±0.0001 | match |
| `contact_time_s` contact fraction | `contact_time_s / duration_s` | derived | ±0.02 | match (0..1 for contact actions, ignored for `none`) |

Verified by `tests/test_sidecar_conformance.py` (AC4 section), `shared/gaa/tests/sidecar_conformance_tests.c`
and `aussies_rules_3d/tests/sidecarConformance.spec.ts` on the same 5 positives
(`gaelic_minimal`, `hurling_minimal`, `aussie_minimal`, `unknown_optional`).

Example (gaelic kick):
```
clip=kick_run frames=40 duration_s=1.15
action kick start=0.10 end=1.15 rate=1.12 contact=foot frame=20 time=0.57 bone=foot_r
contact fraction = 0.57/1.15 = 0.496 ∈ [0,1] ✓
```
All fixtures satisfy `0.5 ≤ rate ≤ 2.0` and `contact fraction ∈ [0,1.02]` for
`contact != none`.

## Intentional deltas (documented, not bugs)

| Delta | C (Gaelic/Hurling) | TypeScript (Aussie) | Why |
|---|---|---|---|
| **Missing-clip action** | Loads — `motion_sidecar.c` does not parse `clips`, only `actions`/`ball`/rig. `missing_clip.json` (`phantom_kick → not_a_clip`) **loads** and falls back per action. | Python `validate()` rejects `references unknown clip`; TS parity check would reject if it validated clips. | C never fabricates clips; it only needs presentation for known actions. Python gate is stricter for corpus quality. |
| **Contact kind enum** | Knows `hurley_bas` (5) for hurling `hurley_speed_peak`; finger map `has_fingers==0` for hurling. | Knows `foot`/`hand`/`none`; no hurley. Aussie fixture uses `foot` only. | Sport-specific presentation; no shared logic to harmonize. |
| **Stride / cadence** | Uses `stride_m` + `cadence_spm` + `foot_contacts` for IK/stride scaling when `has_stride`; hurling omits `stride_limit` entirely. | Aussie `MotionDatabase` uses baked `afl_motion_features.json` for search; sidecar `stride_m` is advisory for playback, not search. | Different engine architectures (`AMDatabase` vs `MotionDatabase`); sidecar does not unify search. |
| **Rig / fingers** | Expects `fingers_named` + `fingers_indexes` for Gaelic/Aussie (5×3 per hand); hurling has none and checks `has_fingers==0`. `rig_mismatch.json` rejected by both (missing thumb). | Same — parses but does not drive Three.js fingers in current `aussies_rules_3d` (render path unwired, see `CROSS_LANGUAGE_MOTION_CONTRACT.md`). | Presentation-only; missing fingers is valid for hurling, invalid for gaelic. |
| **Feature construction** | `am_build_features` (C) builds 24-dim query features from `shared/arena_motion`; sidecar does not replace that. | `buildFeatures` (TS) builds 24-dim features from `motionFeatureLayout.ts`; baking differs (z-score vs raw+variance). Sidecar is **not** feature builder input. | AC4 here covers *sidecar* entry/playback-rate only, not AME feature parity (covered by `parity_vectors.json` elsewhere). |
| **Ball radius vs sim** | `BALL_R` (0.11) is sim-authoritative; `sidecar ball.radius_m` is presentation clearance source but C explicitly keeps `BALL_R` for physics (Hurling even rejects mismatched `ball_radius` and retains defaults). | Same — physics not driven by sidecar `ball.radius_m`. | Proves AC5: metadata cannot change sim (see `tests/test_sidecar_determinism.py`). |

## What AC4 does *not* claim

* No claim that C `am_search` and TS `MotionDatabase.trySearch` return identical
  clip IDs for the same query — they have different databases and policies.
* No claim that software-render frame `N` is pixel-identical across GL/Three.js.
  That is visual recipe (AC7), not numeric parity.

## How to verify

```bash
python3 tests/test_sidecar_conformance.py   # AC4 parity section at end
python3 tests/test_sidecar_determinism.py   # proves no sim change from presentation
cc shared/gaa/tests/sidecar_conformance_tests.c -o /tmp/c && /tmp/c
npm --prefix aussies_rules_3d exec -- vitest run tests/sidecarConformance.spec.ts
```

All three must agree on the 5 positives and deterministically reject the 6
negatives (except the one documented delta above).
