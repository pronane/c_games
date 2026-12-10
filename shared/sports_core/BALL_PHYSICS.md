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
BALL_PHYSICS source=params/ball_gaelic.txt keys=16
BALL_PHYSICS model=2 gravity=9.800 radius=0.110 drag_linear=0.0000 drag_quadratic=0.000000 magnus=6.000000 speed_gain=0.0 restitution=(0.00,0.00) variation=0.00
```

JSON was the obvious alternative and was rejected for the C side: the games have
no JSON parser, adding one to read sixteen floats is a dependency for nothing,
and `key = value` diffs readably in review.

## What is deliberately not here yet

- **Drag, spin and bounce in the shipped Gaelic file.** All three exist and are
  calibrated, and Gaelic still ships `drag_quadratic = 0`, the
  constant-acceleration Magnus and `restitution = 0`. Turning any of them on
  changes how the game plays, so they are candidates with a capture rather than
  defaults — see "S2: the candidate files" below.
- **Oval flight and tumble.** The Aussie parameters are now loaded from
  `params/ball_aussie.txt` (S5); the oval's axis ratio and tumble-dependent
  bounce are still absent, and are #694's problem rather than this issue's.
- **Contest impulses.** Shoulder and high-ball separation impulses are S4, and
  they live next door in `CONTEST_PHYSICS.md` rather than here: the ball model
  never decides possession, and neither does the contest solver.

## S2: the candidate files, and how to review them

These are candidates, not defaults: choosing between them is an owner decision
about how the game feels, and the job of S2 is to make that choice legible, not
to make it. Five files in `params/`, one change each, so a difference in the
capture can be attributed to a named term instead of to "the new ball":

| file | changes | leaves alone |
|---|---|---|
| `ball_gaelic.txt` | nothing — the shipped file | — |
| `ball_gaelic_drag.txt` | `drag_quadratic = 0.013229` (Cd 0.25) | spin, bounce |
| `ball_gaelic_drag_cd020.txt` | `drag_quadratic = 0.0105832` (Cd 0.20) | spin, bounce |
| `ball_gaelic_bounce.txt` | `restitution_grass = 0.5`, `friction_grass = 0.7`, `spin_bounce = 0.7`, `min_bounce_speed = 0.6` | flight |
| `ball_gaelic_drag_bounce.txt` | both of the above | — |

`bounce_variation` stays 0 in all of them. Variation draws from the game RNG, so
switching it on makes each bounce slightly different; that is a separate
decision about whether bounces should be deterministic, and mixing it into this
capture would make the numbers unrepeatable.

### What spin is (and why it is not in these files)

The game's `curve` is a normalised -1..+1 nudge: `game.c` clamps
`player->release_curve` into `ball.curve`, and the shipped `magnus = 6` turns it
into up to 6 m/s² of sideways acceleration. The physical Magnus in this model is
`a = magnus * spin * |v|` with `spin` in rad/s — a different quantity.

That distinction cost a draft of `ball_gaelic_drag.txt`: it carried the derived
`magnus = 0.0014552` with `magnus_speed_gain = 1`, which — fed the game's ±1
curve — would have cut the sideways force from 6 m/s² to 0.04 m/s², i.e. deleted
curve from the game through a parameter file. The candidates now keep the shipped
spin and change only the drag. Using the physical Magnus needs a decision about
what a full-curve kick actually spins at; at |v| = 20 m/s, the shipped 6 m/s² is
what 206 rad/s would produce, which is a number worth looking at before it is
adopted rather than after.

### Reviewing it

```
bash docs/architecture/baselines/gaelic_ball_ab.sh build/ball-ab
```

Runs the seven baseline scenarios (two isolated strikes, then kick-out, open
play, high field, tackle and a shot at goal) for all five balls, checks each cell
is deterministic over three runs, and writes `ball-ab.md` plus `ball-ab.png` —
side and top views of the longest strike in each scenario, one colour per ball.
`python3 docs/architecture/baselines/test_ball_ab.py` asserts the properties the
comparison rests on: drag shortens the kick, less drag shortens it less, bounce
bounces without moving the point of first contact, every candidate is
deterministic, and `ball_gaelic.txt` still reproduces the default trace exactly.

Measured on the strike (25 m/s at 35°, 60 Hz), first touch:

```
shipped            59.4 m          0 bounces       59.4 m travelled
drag Cd 0.25       38.9 m  (-34%)  0 bounces       38.9 m
drag Cd 0.20       41.6 m  (-30%)  0 bounces       41.6 m
bounce             59.4 m          5 bounces       92.5 m
drag + bounce      38.9 m          5 bounces       52.0 m
```

The bounce column is the interesting one: it does not change where the kick
lands, it changes what happens afterwards — 33 m of skips and roll on a firm
pitch, which is the difference between a ball a defender can settle under and a
ball that runs away from everybody.

## S3: the Aussie adapter, and a defect the port exposed

Aussie rules ran its own integrator in `aussies_rules_3d/src/sim/ball.ts`. S3 is
that game consuming the same core as Gaelic. `src/sim/sharedBall.ts` is the
transcription — every operation rounded to binary32, no invented step — and
`tests/sharedBallVectors.spec.ts` runs all twelve recorded cases in vitest and
requires **all 600 frames to match exactly**. Not "close enough for a game":
identical, the same standard `test_ball_physics_vectors.py` is held to. So the
claim that both adapters consume the same core is a test, not an assertion.

`stepBall()` remains the single entry point the rules engine calls.
`activeBallModel()` reports which integrator is behind it, and it is `legacy`
until the decision below is taken — the shipped game is unchanged, and the
396-test Aussie suite plus the deterministic match baseline still pass.

### What switching would change

`tests/ballModelAb.spec.ts` measures it. Straight kick and handball from the
goal square, 60 Hz:

| | first touch (legacy → shared) | rest (legacy → shared) |
|---|---|---|
| kick 0.4 | 37.54 → 37.89 m | 64.47 → 68.87 m |
| kick 1.0 | 71.63 → 71.98 m | 118.09 → 117.00 m |
| handball 0.4 | 8.58 → 8.58 m | 14.81 → 19.54 m |
| handball 1.0 | 17.40 → 17.73 m | 30.05 → 38.14 m |

The flight barely moves — at most 0.36 m to first contact over those kicks. The
two integrators are solving the same equations; Euler versus the average of
pre- and post-impulse velocity is a 0.1% difference at 60 Hz, and spin, which is
what genuinely differs (perpendicular to travel instead of always towards +z),
is small on a straight kick.

The rest position is another matter, and it is not integration error. **The
shipped integrator's ground bounce fires on every frame the ball spends on the
ground.** Gravity puts `vy` below zero each frame, `ball.y <= BALL_RADIUS` holds,
so the bounce branch runs again and multiplies `vx` and `vz` by
`GROUND_FRICTION = 0.8` *per frame*. The rolling branch underneath it is
unreachable for any ball that has already landed. Measured on a ball rolling at
10 m/s:

| | speed decay | frames to 0.5 m/s |
|---|---|---|
| legacy | 0.799 per frame | 14 (0.23 s) |
| shared | 0.977 per frame (1.4/s) | 127 (2.1 s) |

That is why handballs finish ~30% further under the shared model: they always
travelled that far, they just used to stop dead on the first frame of contact.
The same defect is behind the bounce counter reading 27 on a single kick — the
rules engine's `onBallBounced()` is called on every resting frame, clearing
`kickDistance` each time.

This is a real finding, not a preference: a ball that stops 0.23 s after it lands
is not what anyone would describe as Aussie rules. But it also means the ground
game changes — balls run, players have to chase — so it is a gameplay decision,
which is why the default is unchanged and the A/B exists.

### Still to do before Aussie ships it

- The owner's decision on the ground behaviour above, with a match capture
  rather than a table, since chase behaviour is what it changes.
- `predictDrop()` still applies its own `1 - min(0.18, 0.06t)` drag fudge for
  the AI to aim at. It should ask the shared model for the trajectory instead.
- The oval itself: axis ratio and tumble-dependent bounce are still not in the
  model. That is #694 (ball geometry) territory, and S3 only needs the sphere.

## S5: the numbers live in the file, and the gates now exist

S0 to S4 built the model, calibrated it, ported it to TypeScript and put contests
next door. S5 is the part that decides whether any of that stays true: the data
loading, the documentation contracts, and a CI job that runs the three
implementations against each other.

### One file, two loaders, and a test that says so

`params/*.txt` was already the source of truth for the C games. The Aussie game
kept its numbers in TypeScript, which meant "data, not a rebuild" was true for one
adapter and a claim for the other. Now:

- `aussies_rules_3d/src/sim/ballParams.ts` is a mirror of `sports_ball_params_parse()`:
  `key = value`, `#` comments, unknown key is an error, non-finite value is an
  error, nothing is written unless the whole file parses.
- `aussies_rules_3d/src/sim/sharedBall.ts` imports `params/ball_aussie.txt`
  through Vite's `?raw` and parses it, so the TypeScript model and the C model
  read the same bytes from the same file. There is no second copy to drift.
- `ball_physics_tests --params params/` parses each shipped file and compares it
  with the constructor the games build in code (`sports_ball_params_gaelic()`,
  `_hurling()`, `_aussie()`), field by field. Tuning the file and not the code, or
  the other way round, fails the build.
- `aussies_rules_3d/tests/ballParams.spec.ts` holds the TypeScript loader to the
  same strictness, and parses every shipped `ball_*.txt` so adding one cannot
  break the other game.

`predictDrop()` is the other half of "the numbers are the model". It was the
vacuum parabola with a `1 - min(0.18, 0.06t)` fudge for drag, computed by code
that could not see the ball model at all - so the AI chased an approximation of
the ball rather than the ball. Step the real model instead and the prediction
lands within 0.25 m of a 600 Hz integration where the old formula was 1.5 m out
on a long kick.

It is available as `setDropModel('exact')` and **off by default**, because it is
not a refactor: aiming at the true drop point moves players. `aerialFixture.spec.ts`
records a mark at tick 123 in the aerial-contest replay; under `exact` that contest
never produces a mark, because the chaser goes where the ball is going. Whether
that is better football is a judgement about the game, so it is a switch and a
measured difference rather than a default changed on the way past.

Writing the test also caught the cache answering with the wrong model's number
after a `setBallModel()` switch, which is why the active model is part of the key.

### The gates

`make -C Gaelic_Football_3d test` already ran the C model, the Python
transcription and the docs contracts. What was missing was the TypeScript port:
the code the Aussie game actually runs was checked only on the machine that wrote
it. `.github/workflows/sports-ball-parity.yml` closes that:

| job | proves |
|---|---|
| `C model, vectors and parameter files` | the C invariants, the recorded vectors, every shipped parameter file against its constructor, the float32 Python transcription, and the docs contracts |
| `TypeScript port against the same vectors` | all 600 frames of all twelve cases through the port, the parameter loader, drop prediction, the legacy/shared A/B, plus `tsc --noEmit` and a production build |

A parity claim that is not run is a claim. Three implementations now have one job
whose only purpose is that they agree.

### Still open

- Gaelic and Hurling keep `restitution = 0`, `drag_quadratic = 0` and the
  constant Magnus. Those are S2's candidates, waiting on a decision.
- Aussie runs its own integrator until the S3 ground-behaviour decision is taken;
  the shared one is one `setBallModel()` call away and measured in
  `tests/ballModelAb.spec.ts`.
- The oval's axis ratio and tumble-dependent bounce are #694, not this issue.
