# Multi-seed tackle diagnostics (#486, partial)

Run `npm run check`, then `node tools/gameplay_audit_report.mjs` from the Aussie
client. Existing seeded simulation tests write build/gameplay-audit/simulation.json.
The reporter now also writes simulation-tackle-seeds.json with schemaVersion
`aussie-tackle-seeds-v1`: seed classifications and unmodified per-seed evidence,
including missing telemetry. Duplicate seeds and empty input fail explicitly.
This additive report does not replace the existing per-seed summary.

Local three60second seed runs after a clean locked install:

| Seed | held/pressure ticks | eligible/commit-wait pair observations | attempts/misses/contacts |
|---|---|---|---|
|11|200/60|27/27|1/1/0|
|42|180/63|2/2|0/0/0|
|123|423/41|0/0|0/0/0|

Thus identical zero tackle totals have different observed funnels. These aggregates
alone do not identify a causal closing/AI defect, and proximity is not eligibility.
Do not pool ticks, defender-pair observations and events into a conversion rate.
No tackle quota, thresholds, laws, gameplay or AI changes in this slice.

Remaining #486 work includes explicit per-rejection fixture coverage and diagnosis
of commit-wait histories, plus lawful results. #481/#488/#491 still require their
continuous human visual review; this simulation report is not contact sign-off.
Initial check failed because dependencies were absent; after npm ci all five
checks passed (330tests PASS,3existing skips). Browser CI still required.

## Decision-tail follow-up

The probe now retains a separate64-observation `decisions` tail for range,
cooldown, button, eligibility and commit-wait stages. Actual pair IDs/distance
are recorded; commit-wait also records the existing accumulated timer in seconds.
The32-observation attempt/outcome/protected tail remains unchanged. Snapshots
copy both tails; tests verify bounds, separation and nonmutation. No extra RNG
or eligibility/timing changes. The existing raw per-seed tackleFunnel includes
this additive data; the compact assessment still reports counts only.

These are observation tails, NOT a complete chronological tick log or unique
opportunity history. They have no tick IDs yet; later pair observations can evict
commit waits. Do not infer commitment resets or causality from absence. Full
per-rejection fixtures and tick-keyed commitment/reset histories remain open.

## Tick-keyed commitment history

A separate128-entry `commitments` tail now records `tick` (1-based MatchSim.update
invocation, not wall/render time),reason,pair IDs and accumulated seconds. Records
observe existing accumulation/reset sites only. Reset reasons: pairChanged,
protected,noCarrier,noEligibleCpu,attempt; resets with zero accumulated time are
omitted. Existing gameplay assignments and RNG calls remain unchanged. The tail
is bounded and not a complete session log; absent rows cannot prove no earlier
commitments. Ordinary decision traffic cannot evict these records.

Local three60second fixture results:
- Seed42: ticks3542/3543 accumulate1/60 and2/60seconds;tick3544 noCarrier clears
  2/60seconds. No attempt;the0.3second threshold was never reached.
- Seed11: ticks1369–1386 reach0.3seconds and attempt;later3291–3299 build0.15s,
  cleared by noCarrier at3300.
- Seed123: no commitment observations.

The noCarrier reason describes the actual guard (ball no longer held by the
previous carrier),not why possession ended. No inference of a law/AI defect or
visual/contact acceptance. Tests assert ordering/update count,seed42's observed
sequence and independent bounds/snapshot copies. Other reset branches still need
explicit dedicated fixtures. Browser CI on the new PR remains required.
