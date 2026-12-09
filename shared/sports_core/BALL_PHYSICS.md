# Shared ball physics (#781)

One ball model for every game that links `shared/sports_core`. Pure C99, no
engine types, no allocation, no randomness of its own. Gaelic, Hurling and (at
S3) Aussie Rules all step the same code, and the parameters — not the source —
decide how the ball behaves.

- Header and specification: [`ball_physics.h`](ball_physics.h)
- Implementation: [`ball_physics.c`](ball_physics.c)
- Recorded behaviour: [`contracts/ball_physics_vectors.json`](contracts/ball_physics_vectors.json)
- Tuning data: [`params/ball_gaelic.txt`](params/ball_gaelic.txt), `ball_hurling.txt`, `ball_aussie.txt`

## What it replaces

| game | before | now |
|---|---|---|
| Gaelic | `sports_sim_step_ball_flight` (gravity, curve-as-lateral-accel, land and roll) plus a byte-for-byte inline copy in `game.c` behind `use_shared_contracts` | `sports_ball_step` with the parameter set that reproduces the old flight exactly |
| Hurling | the same function, called directly | the same function, still called directly — it forwards to the shared step |
| Aussie | its own TS model in `src/sim/ball.ts` (linear drag, restitution bounce, spin) | not yet: S3 ports it and validates against the same vectors |

The compatibility entry point `sports_sim_step_ball_flight(dt, gravity, ground_y, …)`
still exists and still means "the shipped flight", because callers speak in
gravity and ground height, not in a parameter struct. It is a wrapper now; the
arithmetic is in one place.

## The contract

`SPORTS_BALL_MODEL_VERSION` changes whenever a step of the specification changes
meaning. Recorded vectors carry the version, and the Python parity test refuses
to run against a mismatch instead of quietly comparing two different models.

The specification is the numbered list in `ball_physics.h` (steps 1–8 inside one
`dt`): snapshot, Magnus, drag, horizontal integration, vertical integration,
ground contact solved inside the step, bounce-or-absorb, rolling. **The order
matters**, and so does the arithmetic: the shipped integration uses the average
of pre- and post-impulse velocity, so drag and Magnus are applied *before* the
position update, not after.

## Two implementations, on purpose

`tests/test_ball_physics_vectors.py` is a second implementation, written from the
header rather than from the C, with every intermediate value rounded to
IEEE-754 binary32. It reproduces all 600 recorded frames **exactly** — no
epsilon. That is how "language-agnostic" gets checked here: if the spec were
vague, or the port sloppy, the vectors diverge in the first few frames.

```
make -C Gaelic_Football_3d test          # runs both, plus the C invariants
```

To regenerate after an intended model change:

```sh
cc -std=c99 -Ishared/sports_core shared/sports_core/tests/ball_physics_tests.c \
   shared/sports_core/ball_physics.c -lm -o /tmp/ball_physics_tests
/tmp/ball_physics_tests --write shared/sports_core/contracts/ball_physics_vectors.json
python3 shared/sports_core/tests/test_ball_physics_vectors.py --rewrite-hint
```

Regenerating is not a fix for a failing parity test. The test failing means the C
changed, or the spec changed, or the port changed — decide which first.

## Data, not a rebuild

`GF_BALL_PARAMS=<path>` loads a `key = value` file at startup (format documented
in the header next to `sports_ball_params_parse`). Blank lines and `#` comments
are ignored; **an unknown key is an error**, so a typo cannot silently leave a
default in place, and a rejected file leaves the previous parameters untouched.
The game prints one line either way:

```
BALL_PHYSICS source=default
BALL_PHYSICS source=params/ball_gaelic.txt keys=14
BALL_PHYSICS model=1 gravity=9.810 radius=0.110 drag=0.0000 magnus=6.00 restitution=(0.00,0.00) variation=0.00
```

JSON was the obvious alternative and was rejected for the C side: the games have
no JSON parser, adding one to read fourteen floats is a dependency for nothing,
and `key = value` diffs readably in review.

## What is deliberately not here yet

- **Bounce in Gaelic.** The model supports it; Gaelic ships `restitution = 0`
  and still lands-and-rolls. Turning it on changes where a loose ball ends up,
  which is gameplay, so it lands as an owner decision with an A/B capture
  (S2), not as a default.
- **Oval flight and tumble.** The Aussie parameters exist so the port has a
  target; the oval's axis ratio and tumble-dependent bounce are S3.
- **Contest impulses.** Shoulder and high-ball separation impulses are S4. The
  model above never decides possession; the rules engine still does.
