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
