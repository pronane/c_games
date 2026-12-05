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

## Possession/event correlation (test-only follow-up)

The seeded audit now archives `possessionTimeline`: 1-based update tick,before/
after ball mode/holder/phase,all simulation events from that update,and commitment
rows from that update. Rows are retained on state transitions or commitment
observations; this is not full per-tick capture or rendered contact evidence.

Seed42:update3541 loose→held by11;3542/3543 defender117 accumulates2/60seconds.
At3544 player11 emits stat/kick,held→loose,phase stays live;the same update records
noCarrier reset. Thus this case correlates with disposal before the0.3second
commitment threshold,not evidence by itself of broken AI. At3548 player0 holds
and at3555 emits kick. The test asserts the3544 event/state/reset combination.
No simulation,RNG,threshold,law or production telemetry changes in this follow-up.
Actual foot/ball timing and whether short possession reads well remain visual
questions;never infer contact accuracy from the kick stat event alone.

## Dedicated reset fixtures

`tackleCommitment.spec.ts` now tests real public `MatchSim.update` calls after
an isolated carrier/defender setup. It covers range loss (then re-entry with a
fresh1/60s interval),defender replacement (old-pair reset then new-pair accumulation
on the same update),protected restart,and cooldown rejection clearing CPU
commitment. Tests inspect actual generated diagnostic records and zero attempts;
they do not inject diagnostic samples or call private methods. Source simulation
and telemetry code are unchanged. Carrier replacement is not separately isolated
by these fixtures;seed42 covers disposal/noCarrier only. Visual plausibility and
lawful tackle outcomes still require separate acceptance.
