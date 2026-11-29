# First gameplay backlog batch: #481 / #486 / #491

## Implemented

- Four opt-in deterministic fixtures: `pressure-kick`, `pressure-handball`,
  `pressure-tackle`, `pressure-escape`. Normal matches never use fixture setup.
  Example query: `?ab=1&scenario=match&drive=manual&fixture=pressure-kick`.
- Capture states pair possession, selected clip/heading, recent authoritative
  events, simulation seconds, tackle funnel and camera context diagnostics.
- Capture harness supports `--ticks-per-frame 2`. Proposed pressure workflow
  saves 180 paired frames/states (six simulation seconds), encodes at 30 FPS,
  checks integrity and expected scenario outcomes. Capture wall time is separate.
  This is sampled fixed-tick footage, not evidence of real-time GPU performance.
- Tackle instrumentation reports held/pressure ticks, distance, protected state,
  out-of-range, cooldown, missing human button, eligible observations, commit
  wait, attempt, miss and contact. No RNG/eligibility/timing changes.
  Counts are tick observations, NOT independent opportunities. `noCarrier` means
  no eligible pre-existing held carrier at the tackle stage, not exact loose-ball
  duration. Protected held ticks count toward held/pressure totals.
- Camera planning includes up to four immediate participants within 18 m of a
  bounded predicted landing anchor. Remote selection cannot pull in the roster.
  Context/landing visibility is measured separately from ball-centre projection.
  Five settled centre/wing/end geometry regressions are not continuous review.

## First evidence (same seeded input trace, 60 s each)

| Seed | Held-stage seconds | Pressure-stage seconds | Eligible opponent ticks | Attempts | Misses | Contacts |
|---|---:|---:|---:|---:|---:|---:|
| 11 | 3.33 | 1.00 | 27 | 1 | 1 | 0 |
| 42 | 3.00 | 1.05 | 2 | 0 | 0 | 0 |
| 123 | 7.05 | 0.68 | 0 | 0 | 0 | 0 |

This narrows the investigation: seed 11 had an attempt/miss; other seeds had
very little/no eligible proximity. It does not prove closing is the sole cause
or justify widening tackle radii. Follow possession duration, acquisition and
carrier disposal opportunities next. No gameplay balance change in this batch.

## Verification and outstanding acceptance

204 tests and all five local checks pass. Fixtures assert deterministic replay,
kick/handball events and a human tackle contact; diagnostics cover rejection
stages and camera tests cover bounded local context. Full branch capture has
NOT run; no new continuous visual sign-off or real-device performance claim.
The escape fixture drives escape inputs; it does not guarantee/force an escape.
CPU commit/miss outcome fixtures, continuous camera transitions and human review
remain additional acceptance coverage. The new capture workflow requires its own branch CI run; local checks must not be mistaken for CI evidence.

## Shared contribution / PR isolation

PR #509 contains only `shared/sports_capture/`: a dependency-free Python
image/state checksum and fixed-tick cadence validator (five passing tests).
Commit `d283302` was isolated and PR #509 merged before this Aussie integration
was published. The Aussie changes are submitted separately, with their own
capture workflow and remaining acceptance gaps.

Do not close #481/#486/#491 from local tests alone. Do not apply older restored
session stashes over this integrated baseline.
