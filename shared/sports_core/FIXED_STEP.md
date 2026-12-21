# Fixed-step simulation policy

Gaelic Football 3D, Hurling 3D and Aussie Rules 3D share one match clock.
The constants live in `sports_contracts.h`. The C entry point is
`sports_sim_frame()` in `sports_sim_adapter.h`. Aussie Rules mirrors the same
numbers and the same accumulator in `aussies_rules_3d/src/sim/fixedStep.ts`.

Arena FC is a different simulation and does not use this clock.

## Tick

* Simulation time advances only in steps of `SPORTS_FIXED_DT` (`1/60` s, 60 Hz).
* Wall time and render time never enter the sport rules. A frame only asks how
  many 60 Hz ticks are due.
* Rendering may interpolate the leftover accumulator fraction. It must not
  write authoritative state.

## Catch-up and overload

Each frame runs at most `SPORTS_MAX_CATCHUP_STEPS` (4) ticks, which is
`4/60` s ≈ 66.7 ms.

Time beyond that cap is dropped: the accumulator is reduced by whole ticks
until it holds less than one tick, those ticks are not simulated, and
`SportsStepReport.dropped_steps` / `dropped_seconds` record them. The next
frame starts from that remainder, so a long stall cannot spiral into an
ever-growing backlog.

A 500 ms stall therefore runs 4 ticks and drops the rest. It is logged with
`sports_sim_overload_line()` (C: `TraceLog` from the live loop; TypeScript:
`console.warn` plus the HUD `#simDebug` line).

Zero, negative and non-finite frame deltas run zero ticks and leave a finite
accumulator unchanged. A non-finite accumulator is reset to 0.

## Pause and resume

While paused, the frame delta is discarded. The accumulator is not increased,
so resume does not inherit the time spent paused. The following unpaused frame
is an ordinary frame (one tick at 60 Hz, never the whole pause).

The C live loops also skip `game_step_fixed` while pause, full time or the
controller-test screen is up, and they keep sampling the clock so a paused
window does not store a giant delta. Aussie sets the resume frame's delta to
one tick for the same reason.

## Who calls it

* Gaelic and Hurling live play pass `GetFrameTime()` straight into
  `game_step_fixed()`, which calls `sports_sim_frame`. There is no extra
  `1/30` pre-clamp. Bench mode passes a fixed `1/60` frame clock, which is
  exactly one tick.
* Scripted capture (`--shots`, `--record`, motion reviews) still calls
  `game_update` once per capture frame with a fixed `1/60` or `1/30` clock.
  That path is frame-locked image review, not the match loop. A capture frame
  of `1/60` is one sim tick. Reviews that pass `1/30` are intentionally one
  integration of that capture clock and are not the conformance scenario.
* Online play in the C games is already tick-locked: the net layer hands the
  sim one `1/60` step per agreed frame.
* Aussie live play and the menu attract sim both use `sportsSimFrame`.
  `AB_MATCH` capture feeds a fixed `1/30` frame clock through that same
  function, so each capture frame is two 60 Hz ticks and still obeys the cap.

## Render-rate invariance

The same seeded per-tick input stream, stepped with frame deltas of 30 Hz,
60 Hz, 120 Hz, an uncapped mix that stays inside the 4-tick budget, and a
±1 ms jitter around 60 Hz, produces the same per-tick state hashes. Schedules
that stay inside the catch-up cap drop nothing, so they cover the same 60 s
of ticks. Inputs are applied once per tick, not once per render frame.

The conformance run prints `game_state_hash <sport> schedule=<name> tick=<n> hash=<8 hex>`
every 600 ticks. `--sim-hash` on the Gaelic and Hurling exes prints the same
shape for a shorter headless run (seed `0x827`, no window). Linux and the
Windows MSYS2 UCRT64 builds compare those lines exactly. Both compile the sim
with `-ffp-contract=off` and without `-ffast-math`.

## Randomness

Authoritative Aussie simulation (`src/sim`, `src/rules`) takes its samples from
the match's seeded generator. `stepBall` has no `Math.random` default. A new
live match stores one seed from Web Crypto (or a non-`Math.random` mix if that
API is missing) and the sim then only reads that seed. Menu attract mode uses
a fixed seed. Audio noise and pitch-texture grain may still call `Math.random`;
they do not write sim state.
