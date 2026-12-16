# Learned motion matching (#831)

The gait transition search can use the shared learned metric
(`shared/arena_motion/models/gait_v1.amlm`, shipped here as
`public/assets/gait_v1.amlm`) instead of the hand-tuned weighted metric.

## Switch

    ?matchmode=database   (default) legacy weighted-metric search — bit-identical
    ?matchmode=learned    learned Mahalanobis metric over the same 24-dim features
    ?matchmode=hybrid     learned metric restricted to the 8 rows with the lowest
                          database cost (cheap + close to full learned)

The mode is read once when the baked motion assets load
(`src/render/motionBinding.ts`). Any other value falls back to `database`.

## Fallback contract

- No model file, or a model that refuses to load (bad format, missing trainer
  provenance, or training data without a `CLEARED:` licence prefix) → warning
  in the console and database matching, in every mode. The simulation cannot
  observe which matcher ran: the scorer only picks presentation rows.
- With no model registered, all three modes select identical rows at identical
  costs (pinned by `tests/learnedMatch.spec.ts`).

## Semantics

`src/motion/learnedMatch.ts` is a TS port of the shared C scorer
(`shared/arena_motion/learned_match.c`): quantised Mahalanobis cost over the
same 24-dim feature layout, Q15 lower-triangular factor, halves-away-from-zero
rounding and floor-shifts matching `am_match_cost`. Learned/hybrid replace the
pose-metric term of the locomotion cost; the switch/temporal continuity
penalties stay in every mode. Action-entry and forced-clip searches always use
database costs (the gait model does not cover action clips).

Determinism: fixed op order in IEEE-754 float64 gives bit-identical results
inside this engine; cross-runtime bit-equality with the C engine is not
claimed. The measured A/B evidence lives in
`shared/arena_motion/LEARNED_MATCH.md`.
