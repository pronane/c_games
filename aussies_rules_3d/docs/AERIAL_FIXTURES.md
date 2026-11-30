# Aerial-entry fixture first slice (#488)

`src/sim/aerialFixture.ts` provides setup-only flight probes, currently driven
by simulation tests, not yet browser-capture query parameters. They use the
normal kick launcher and RulesEngine kick metadata, then let MatchSim update
without outcome injection. A fixed release perturbation (RNG callback 0.5)
removes kick scatter; later gameplay still uses the MatchSim seed.

At seed 42, 720 fixed ticks (12 seconds), empty human input:
- aerial-contest: receiver/defender start at/near predicted drop; first mark at
  tick 123, with no possession in the earlier sampled states.
- aerial-ground: remote roster allows the kick to bounce; no mark observed.
- boundary-kick: genuine out-on-the-full award at tick 33, then normal play-on.
  This is a boundary **free-kick** restart, not throw-in coverage.

Tests replay complete traces twice and require exact equality, finite ball
states and those outcomes. Telemetry records predicted drop, nearby player
positions/velocities, raw ball metadata and free-kick state. Action timing is
explicitly null: there is no authored contact evidence here. Predicted drop is
an approximation, not a guaranteed landing point or possession assignment.

## Still missing — do not close #488

- Spoil execution/event (not implemented in current MatchSim).
- Boundary throw-in scenario and broader seed/field-position matrix.
- Runtime browser capture hook, paired camera/footage, continuous review.
- Contact justification/action timing and plausible arrival acceptance. An
  automatic catch at the current simulation threshold is not motion sign-off.

No gameplay rules, catch radius, RNG policy, whistling or possession code is
changed by this fixture. This work does not touch arena-fc.
