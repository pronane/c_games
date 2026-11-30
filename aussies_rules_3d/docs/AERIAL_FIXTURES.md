# Aerial-entry fixture first slice (#488)

`src/sim/aerialFixture.ts` provides setup-only probes shared by simulation
tests and browser capture. Kicked scenarios use the normal kick launcher and
RulesEngine kick metadata, then let MatchSim update without outcome injection. A fixed release perturbation (RNG callback 0.5)
removes kick scatter; later gameplay still uses the MatchSim seed.

At seed 42, 720 fixed ticks (12 seconds), empty human input:
- aerial-contest: receiver/defender start at/near predicted drop; first mark at
  tick 123, with no possession in the earlier sampled states.
- aerial-ground: remote roster allows the kick to bounce; no mark observed.
- boundary-kick: genuine out-on-the-full award at tick 33, then normal play-on.
  This is a boundary **free-kick** restart, not throw-in coverage.
- boundary-throw-in: fresh unattributed loose ball at (0, 0.15, 72.7), moving
  toward the boundary at 12 m/s; actual throw-in at tick 3, then normal live play.
  This is not a fabricated deflection of a kick. Its lack of disposal provenance
  is checked at setup; no touch/bounce or possession outcome is injected.

Tests replay complete traces twice and require exact equality, finite ball
states and those outcomes. Telemetry records predicted drop, nearby player
positions/velocities, raw ball metadata and free-kick state. Action timing is
explicitly null: there is no authored contact evidence here. Predicted drop is
an approximation, not a guaranteed landing point or possession assignment.

## Browser pairing

Use `?ab=1&scenario=match&drive=manual&fixture=NAME` with any of the four names
above. Each explicit capture has `aerial` raw telemetry alongside the existing
camera pose, projected ball/ground, motion and event records at the same tick.
The pressure-baseline CI matrix captures all four at 180 paired frames, ticks
2–360, six simulated seconds, 30fps simulation-time playback. It retains the
original four pressure fixtures. The scenario reviewer rejects absent/misaligned
telemetry or missing branch outcomes. Operational capture is not visual sign-off.

For runner-side recovery of new aerial artifacts use `review_run=RUN_ID` and
`review_aerial=true`. Default recovery still selects the four legacy pressure
artifacts, so older source runs remain recoverable.

## Still missing — do not close #488

- Spoil execution/event (not implemented in current MatchSim).
- Broader seed/field-position matrix.
- Successful exact-head browser capture and continuous footage review.
- Contact justification/action timing and plausible arrival acceptance. An
  automatic catch at the current simulation threshold is not motion sign-off.

No gameplay rules, catch radius, RNG policy, whistling or possession code is
changed by this fixture. This work does not touch arena-fc.
