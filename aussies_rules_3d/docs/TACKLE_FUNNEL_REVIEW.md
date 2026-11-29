# Multi-seed tackle funnel diagnosis (#486)

Run `npm run check --prefix aussies_rules_3d`, then from that directory run
`node tools/gameplay_audit_report.mjs`. The seeded 60-second simulation audit
writes ignored `build/gameplay-audit/simulation.json`; the reporter adds
`simulation-summary.json`, workflow annotations and the CI step summary.

Local observations (seeds 11/42/123, 3600 ticks each):

| Seed | Held ticks | Within-5m ticks | Eligible observations | Attempts/misses/contacts |
|---|---:|---:|---:|---|
|11|200|60|27|1/1/0|
|42|180|63|2|0/0/0|
|123|423|41|0|0/0/0|

Zero contacts can mean an attempted miss, eligibility without commitment, or
proximity without eligibility. These are observations, not causal diagnoses.
Protected counts are 123/123/316; proximity includes protected phases.

Held/pressure/protected counters are tick observations; eligibility/rejection
counts observe defender pairs, while attempts/misses/contacts are events.
These are NOT independent opportunities or interchangeable denominators.
Rejections can coexist in a tick. Do not sum them as opportunities, infer a
conversion probability, or tune toward a tackle quota. Missing telemetry and
malformed counters/outcomes are explicit, not replaced with fabricated zeros.

Next: inspect live/protected opportunity episodes, carrier/defender identity,
commit-window continuity and lawful outcomes before tuning (#487/#495).
Continuous footage review remains required. No rule or simulation changes.
