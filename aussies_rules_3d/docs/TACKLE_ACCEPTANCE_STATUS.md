# #486 acceptance checkpoint

**Update, 24 December 2026.** The fixtures listed as missing below now exist: `tests/tackleStages.spec.ts` reaches
every stage and every rejection reason through the public match update, including no carrier and the reset after a
completed tackle. `tests/tackleLaws.spec.ts` covers what each tackle leads to. Watching it on film is still a
person's job (#481).

## Demonstrated mechanically

- Seed11/42/123 audits distinguish attempt/miss,eligibility without attempt,and
  proximity without eligibility despite identical zero tackle totals.
- Seed42's brief commitment ends at a kick/held→loose transition,not a demonstrated
  commitment bug. See TACKLE_SEEDED_REPORT.md for reproducible commands and ticks.
- Deterministic public-update fixtures cover range loss/re-entry,defender and
  carrier replacement,cooldown rejection,and protected restart. Carrier replacement
  uses the public giveBallTo test setup,not an organically won possession; it is
  an isolated reset test,not gameplay realism evidence.
- Existing pressure fixtures exercise kick,handball,tackle/contact and escape;
  probe summaries separate tick,pair and event denominators without a tackle quota.

## Remaining before closure

- Traceability matrix linking every rejection/outcome fixture and exact-head CI
  evidence,including an explicit no-carrier fixture and completed-attempt reset.
- Lawful result/infringement review coordinated with #495;aggregate contacts alone
  do not establish correct decisions. Do not guess unresolved #496 semantics.
- #481 human continuous review,not sampled stills;no contact/GPU acceptance claim.
- No general AI defect established from these three scripted60second seeds.

## Return to on-pitch priorities

#488: review continuous mark/ground/boundary branches,arrival timing and possession
at justified contact;spoil branch coverage remains a known gap,not inferred from
an aerial camera pass. #491: review centre/both wings/both ends and actual menu
histories for lost contests,stand-heavy openings and disruptive lens changes.
Retain paired raw telemetry and geometric gates,but do not equate them to visual
sign-off. Current CI pressure and strictAB pass only establish their tested gates.

This checkpoint neither closes #486 nor changes gameplay,thresholds,RNG or laws.
Finish the focused reset-test PR before a separate aerial/camera implementation.
