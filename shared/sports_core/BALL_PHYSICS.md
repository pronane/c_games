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

## v2: drag that means something, and a Magnus that scales

v1 had one `drag` coefficient and applied `v -= v*k*dt`, which is **linear** drag,
while the header called it quadratic. That was wrong, and both games had shipped
linear drag, so v2 names both terms and applies neither unless asked:

| term | units | formula | where it came from |
|---|---|---|---|
| `drag_linear` | 1/s | `v -= v*k*dt` | what Gaelic, Hurling and the Aussie TS model all shipped |
| `drag_quadratic` | 1/m | `v -= v*(k*|v|)*dt` | real air, derived from the ball |
| `magnus` with `magnus_speed_gain = 0` | m/s^2 per spin | `a = spin*magnus` | the shipped `curve * 6.0f` |
| `magnus` with `magnus_speed_gain = 1` | — | `a = magnus*spin*|v|` | a spinning sphere: F ~ omega*v |

`SPORTS_BALL_MODEL_VERSION` is 2. **v1 behaviour is exactly v2 with
`drag_quadratic = 0` and `magnus_speed_gain = 0`**, so the eight v1 cases in the
vectors reproduce frame for frame — checked by diffing the recorded file, not
assumed.

### Coefficients derived from the ball

`sports_ball_params_physical(shape)` takes what a ball *is* — mass, radius, `Cd`,
lift slope, air density — and produces the coefficients:

```
A              = pi * r^2
drag_quadratic = 0.5 * rho * Cd * A / m         (1/m)
magnus         = 0.5 * rho * A * r * C_L' / m   (a = magnus * spin * |v|)
```

For a size-5 football (0.44 kg, r 0.11 m, Cd 0.25, C_L' 0.25, 1.225 kg/m^3):
`drag_quadratic = 0.013229 1/m`, `magnus = 0.0014552`. Those are the numbers in
[`params/ball_gaelic_drag.txt`](params/ball_gaelic_drag.txt), which is a
**candidate**, not the default.

### Calibration

`ball_physics_tests --calibration` runs one kick — 25 m/s at 35°, from 0.2 m, at
60 Hz — through the models and prints:

```
model             range_m   apex_m flight_s  drift_m
vacuum (shipped)    60.07    10.69     2.93     0.00
drag only           39.44     8.42     2.60     0.00
drag + spin 30      39.39     8.42     2.60     1.71
drag + spin -30     39.39     8.42     2.60    -1.71
drag Cd 0.20        42.11     8.76     2.65     0.00
```

Read it as a knob, not a verdict. A 25 m/s kick with no air travels 60 m; with
Cd 0.25 it travels 39 m (−34 %); at Cd 0.20, 42 m. `Cd` is the parameter that
decides how much shorter kicks get, and that is a gameplay decision (S2), not
something to pick here. The spin rows say 30 rad/s of side spin moves the ball
1.7 m off the straight line over that flight — the same order as a real curling
free kick, and it will need its own tuning against footage once the game uses it.

## Two implementations, on purpose

`tests/test_ball_physics_vectors.py` is a second implementation, written from the
header rather than from the C, with every intermediate value rounded to
IEEE-754 binary32. It reproduces all 600 recorded frames **exactly** — no
epsilon. That is how "language-agnostic" gets checked here: if the spec were
vague, or the port sloppy, the vectors diverge in the first few frames.

```
make -C Gaelic_Football_3d test          # runs both, plus the C invariants
/tmp/ball_physics_tests --calibration    # the table above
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

- **Drag and spin in Gaelic.** Both exist and are calibrated, but the game still
  ships `drag_quadratic = 0` and the constant-acceleration Magnus. Turning
  either on shortens kicks and curves them — gameplay, so S2.
- **Bounce in Gaelic.** The model supports it; Gaelic ships `restitution = 0`
  and still lands-and-rolls. Turning it on changes where a loose ball ends up,
  which is gameplay, so it lands as an owner decision with an A/B capture
  (S2), not as a default.
- **Oval flight and tumble.** The Aussie parameters exist so the port has a
  target; the oval's axis ratio and tumble-dependent bounce are S3.
- **Contest impulses.** Shoulder and high-ball separation impulses are S4. The
  model above never decides possession; the rules engine still does.
