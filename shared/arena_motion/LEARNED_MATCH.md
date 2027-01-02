# Learned motion matching (shared engine, #831)

`learned_match.{c,h}` adds a **learned transition cost** beside the hand-tuned
weighted L2 of `am_search` in `shared/arena_motion`. The scorer is a learned
lower-triangular metric `L` (Q15, 24x24) over the same `AMRow` features:
`cost = ||L (q - r)||^2`, evaluated entirely in integer arithmetic after a
fixed-point quantization step, so selections are **bit-stable across platforms
and optimisation levels** (verified -O0 vs -O2).
Finite feature deltas are saturated to the supported Q22 range before rounding,
avoiding out-of-range `lround` conversions for extreme inputs.

## Runtime

- `am_match_set_mode(AM_MATCH_DATABASE | AM_MATCH_LEARNED | AM_MATCH_HYBRID)`
- `am_search_ex(model, mode, db, query, predicate, context)` — same hard
  filters, predicates and insertion-order tie-breaks as `am_search_if`.
  DATABASE mode is byte-identical to `am_search_if`.
- **HYBRID** keeps the database top-8 candidates (O(n*K) partial selection)
  and re-ranks them with the learned cost — the practical mode: database CPU
  cost, learned selection quality.
- A missing, corrupt or licence-refused model silently falls back to DATABASE
  behaviour (`am_match_using_model()` reports it). Database matching and the
  rule-based AI remain available as fallbacks and runtime switches (#831).

## Model format (`.amlm`, version 1)

Little-endian: magic "AML1", version, dims=24, Q16 quantization multipliers,
Q15 lower-triangular `L`, a sha256 record of the weights block, and fixed
provenance fields (`trainer`, `training_data`, `training_licence`,
`created_utc`). `am_match_load` enforces a **licence gate**: models whose
`training_licence` does not start with `CLEARED:` are refused.

## Training (`sprite_forge/tools/train_learned_match.py`)

Self-supervised contrastive metric learning on the **shipped, licence-clean
clip set** (`gaelic_player.glb`, `hurler_home.glb` — generated in Sprite Forge;
provenance in `shared/arena_motion/runtime_inventory.json`). LaFAN1, Bandai
Namco and reference footage are **not** trained on (see `RESEARCH.md`).
Query = half-step sample with near-future intent; positive = the true
continuation bank row 0.2 s ahead; 32 random bank rows are negatives.
Eval split holds out every 5th clip by name — queries and truths come only
from clips never seen in training. Deterministic seed; emits the model,
the pinned A/B scenario set, and a training report.

## A/B evidence (`tests/learned_match_ab.c`)

Held-out scenarios (`tests/data/mm_scenarios.amsc`, 2718 rows / 545 queries).
Metric definitions:

| metric | meaning |
|---|---|
| `pose_err_rms` | db-metric distance selected -> true continuation row |
| `foot_speed_mae` | mean abs error of foot-velocity dims (2,3,6,7) vs truth |
| `slide_excess_mps` | slower-foot speed of selected minus truth (feature-space proxy for foot slide; negative = more planted than the true motion) |
| `discontinuity_rms` | db-metric distance query -> selected entry |
| `distinct_clips` / `entropy_bits` | variety of the selection distribution |
| `cpu_us_median` | median wall time per search (3 passes) |

Measured on the pinned set (see `tests/data/ab_report.json`):

| mode | pose_err | foot_mae | slide_ex | disc_rms | clips | entropy | cpu_us |
|---|---|---|---|---|---|---|---|
| database | 4.9550 | 1.0526 | -0.0335 | 1.2556 | 45 | 4.470 | 104 |
| learned | 4.9383 | 1.0569 | -0.0802 | 1.3676 | 59 | 4.697 | 843 |
| hybrid | 4.9355 | 1.0539 | -0.0722 | 1.3462 | 60 | 4.689 | 105 |

Hybrid matches the database CPU cost while improving pose error, foot-slide
proxy and variety (33% more distinct clips); entry discontinuity is slightly
worse (better continuations sit a little further from the current state).
These are feature-space measurements, not rendered footage.

## Not claimed here (#831 acceptance still open)

- Per-sport integration is landed for **Gaelic Football, Hurling and Aussie
  Rules** (the C sports pin identical per-tick `game_state_hash` streams with
  matcher modes flipped every tick via their `tests/matcher_sim_tests.c`; the
  Aussie TS engine pins fallback parity, hybrid top-8 semantics and
  deterministic repeat selection in `tests/learnedMatch.spec.ts`).
- Cross-platform (Windows/Shield) hash runs and Shield frame times — owner
  hardware.
- Owner footage review and the ML tactical/decision AI programme.
