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
| Gaelic | `sports_sim_step_ball_flight` (gravity, curve-as-lateral-accel, land and roll) plus a byte-for-byte inline copy in `game.c` behind `use_shared_contracts` | `sports_ball_step` with the shipped parameters: Cd 0.20 drag and a 0.62/0.65 bounce (S2, decided 2026-11-29; grass set again 2026-12-29) |
| Hurling | the same function, called directly | the same function, still called directly — it forwards to the shared step |
| Aussie | its own TS model in `src/sim/ball.ts` (linear drag, restitution bounce, spin) | the same core as a TS port, checked frame for frame against the same vectors; shipped since 2026-11-29 (S3), with `setBallModel('legacy')` as the way back |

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
60 Hz — through the models and prints two distances, because the shipped ball
both flies through air and bounces. `touch_*` is the first ground contact, which
is what the air knobs own; `rest_*` is where the ball finally stops, which is
what the ground knobs own. Collapsing them into one column is how a drag change
gets credited to the bounce.

```
model               touch_m  touch_s   apex_m   rest_m   rest_s  drift_m
shipped               42.11     2.65     8.76    61.69     6.00     0.00
Cd 0.25               39.44     2.60     8.42    56.78     6.00     0.00
Cd 0.25 spin 30       39.39     2.60     8.42    56.65     6.00     3.36
Cd 0.25 spin -30      39.39     2.60     8.42    56.65     6.00    -3.36
vacuum (pre-S2)       60.07     2.93    10.69    60.07     2.93     0.00
```

Read it as a knob, not a verdict. A 25 m/s kick with no air is first touched at
60 m and stops there; the shipped ball is first touched at 42 m (−30 %) and runs
on another 20 m because it bounces and rolls (the run stops at 6 s, when it is all but still). Cd 0.25 takes 3 m more off the flight than
the shipped Cd 0.20, which is the whole reason the decision was Cd 0.20: at 0.25
the ball lands a third shorter than it used to, at 0.20 a little over a quarter.
The spin rows say 30 rad/s of side spin moves the ball 3.4 m off the straight
line over the full run — the same order as a real curling free kick. The game
does not feed rad/s yet (see "what spin is"), so those rows are the physical
scale, not the shipped curve.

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
BALL_PHYSICS model=3 gravity=9.800 radius=0.110 drag_linear=0.0000 drag_quadratic=0.000000 magnus=6.000000 speed_gain=0.0 restitution=(0.00,0.00) variation=0.00
```

JSON was the obvious alternative and was rejected for the C side: the games have
no JSON parser, adding one to read sixteen floats is a dependency for nothing,
and `key = value` diffs readably in review.

## What is deliberately not here yet

- **Spin, as a physical quantity.** Drag and bounce are shipped (S2, below); the
  shipped Magnus is still the game's normalised `curve * 6` nudge rather than an
  angular velocity, so a curling ball is tuned by feel and not by rad/s. That is
  a decision of its own, and it needs footage to judge.
- **Drag and bounce in the shipped Hurling file.** The sliotar still uses the
  legacy flight (no drag, no bounce). A physical candidate exists (§"The
  sliotar", #704) and the model can fly it; nothing reads it yet, because
  switching the hurling ball is an owner decision and needs the report below.
- **Oval flight and tumble.** The model can fly one (`params/ball_aussie_oval.txt`,
  §"The oval", model v3), but the shipped Aussie ball is still the sphere in
  `params/ball_aussie.txt`: switching is a change to every bounce height, so it
  waits for a capture.
- **Contest impulses.** Shoulder and high-ball separation impulses are S4, and
  they live next door in `CONTEST_PHYSICS.md` rather than here: the ball model
  never decides possession, and neither does the contest solver.

## S2: decided — Cd 0.20 and a bounce

**The decision (2026-11-29): the shipped Gaelic ball has real air at Cd 0.20 and
a bounce.** `sports_ball_params_gaelic()` and `params/ball_gaelic.txt` are the
same numbers, and `ball_physics_tests --params` fails if they drift apart.

| knob | shipped | why that value |
|---|---|---|
| `drag_quadratic` | `0.0105832` (Cd 0.20) | Cd for a size-5 ball is ~0.25 below 12 m/s and falls towards ~0.15 at 25 m/s; 0.20 is the middle of what a kicked ball sees |
| `restitution_grass` | `0.62` (was `0.5` until 2026-12-29) | from 2 m it comes back 0.77 m; FIFA rates natural pitches that give 0.60 to 1.00 m best |
| `roll_drag` | `0.8` (was `1.8` until 2026-12-29) | let go at about 3.2 m/s it rolls 4 m; FIFA rates 4 to 10 m best and under 3 m unacceptable |
| `restitution_hard` | `0.65` | boards, posts and the hard standing still give the ball back |
| `friction_grass` / `_hard` | `0.7` / `0.86` | tangential loss on each surface |
| `spin_bounce` | `0.7` | most of the spin survives contact, so a spinning ball keeps curving after it lands |
| `min_bounce_speed` | `0.6` | below this the impact is absorbed: a rolling ball never starts hopping |
| `bounce_variation` | `0` | variation draws from the game RNG; bounces stay deterministic until that is a decision of its own |

What it costs, on the 25 m/s kick: first touch moves from 60.1 m to 42.1 m, and
the ball then runs on to 62.2 m, bouncing and then rolling. A point attempt from 35 m
takes 1.72 s to reach the goal line instead of 1.60 s.

**The AI had to be told.** The rules engine aimed with the closed form
`(h - h0 + g t^2 / 2) / t` and `t = d / v`, which assumes the horizontal speed
never decays. Under that assumption a dragged shot arrived low: the point attempt
in `core_tests` stopped going over the bar and went in under it. `lift_for` now
solves the loft against the model the ball flies in
(`sports_ball_launch_speed_for`, a bisection over the step function itself, about
50 µs a solve with the last four answers memoised), so the shot that used to sail
over the bar still sails over the bar. Nothing about possession or scoring
changed; the AI simply learned what the ball does.

### The candidate files, and how to review them

The alternative balls are still in `params/`, one change each, so a difference in
the capture can be attributed to a named term instead of to "the new ball":

| file | changes | leaves alone |
|---|---|---|
| `ball_gaelic.txt` | the shipped ball: Cd 0.20, bounce 0.5/0.65 | — |
| `ball_gaelic_vacuum.txt` | the ball shipped before S2: no drag, no bounce | — |
| `ball_gaelic_drag.txt` | Cd 0.25 instead of 0.20 | bounce |
| `ball_gaelic_bounce.txt` | the bounce without any air | drag |
| `ball_gaelic_drag_bounce.txt` | Cd 0.25 with the bounce | — |

`ball_gaelic_drag_cd020.txt` is kept as well: it is the air half of the shipped
ball with the bounce off, which is how the two knobs were judged separately.

The vacuum file is not vestigial. It is the "before" half of the capture, the
parameter set `test_legacy_equivalence` proves the shared step reproduces the old
closed-form arithmetic with, and a column in `--params` so it cannot drift while
the shipped ball is tuned.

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
play, high field, tackle and a shot at goal) for six balls — the shipped one, the
pre-S2 vacuum one and the four alternatives — checks each cell is deterministic
over three runs, and writes `ball-ab.md` plus `ball-ab.png`: side and top views of
the longest strike in each scenario, one colour per ball.
`python3 docs/architecture/baselines/test_ball_ab.py` asserts the properties the
comparison rests on: drag shortens the kick measured against the vacuum ball,
less drag shortens it less, bounce bounces without moving the point of first
contact, every candidate is deterministic, `ball_gaelic.txt` reproduces the
default trace exactly, and the shipped file really is the decided ball (Cd 0.20,
e 0.5) rather than a stale one.

Measured on the strike (25 m/s at 35°, 60 Hz) before the decision, first touch,
with the shipped ball of the day being the vacuum one:

```
vacuum (was shipped)  59.4 m          0 bounces       59.4 m travelled
drag Cd 0.25          38.9 m  (-34%)  0 bounces       38.9 m
drag Cd 0.20          41.6 m  (-30%)  0 bounces       41.6 m
bounce only           59.4 m          5 bounces       92.5 m
drag Cd 0.25 + bounce 38.9 m          5 bounces       52.0 m
```

The bounce column is the interesting one: it does not change where the kick
lands, it changes what happens afterwards — 33 m of skips and roll on a firm
pitch, which is the difference between a ball a defender can settle under and a
ball that runs away from everybody. Those are the numbers the decision was made
on; the shipped ball is now the Cd 0.20 row plus the bounce, and the calibration
table above is the same kick measured through the shipped model.

## S3: the Aussie adapter, and a defect the port exposed

Aussie rules ran its own integrator in `aussies_rules_3d/src/sim/ball.ts`. S3 is
that game consuming the same core as Gaelic. `src/sim/sharedBall.ts` is the
transcription — every operation rounded to binary32, no invented step — and
`tests/sharedBallVectors.spec.ts` runs every recorded case in vitest and
requires **every frame to match exactly** (twelve cases and 600 frames when S3
landed; fifteen cases since the oval). Not "close enough for a game":
identical, the same standard `test_ball_physics_vectors.py` is held to. So the
claim that both adapters consume the same core is a test, not an assertion.

`stepBall()` remains the single entry point the rules engine calls.
`activeBallModel()` reports which integrator is behind it. It is **`shared`
since 2026-11-29**: the Aussie game now runs the same arithmetic as Gaelic, and
`setBallModel('legacy')` puts the old one back in one call. The 416-test suite
passes on the new default.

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

### What shipping it changed

The decision was taken on 2026-11-29, together with the drop-prediction one
below. The two interact, and the interaction caught a bug:

- **The ball runs.** Handballs finish ~30 % further and a landed kick keeps
  going, because the ground contact is now friction over time rather than a
  per-frame 0.8 multiply. That is the fix, and it is also new chase behaviour.
- **The exact predictor had a hole, and the capture harness found it.** A ball
  that leaves the boot below catching height and is still *climbing* was reported
  as already landing (the early return checked height, not direction). Every chase
  therefore ran at the kicker for the first half-second of the flight, and
  `aerialFixture` — which places the contest where `predictDrop` says the ball
  will fall — put both players at the kicker's feet. The mark disappeared, the
  AI looked worse, and the first measurement of these decisions said so. It was
  the predictor, not the model: `predictDrop` now accepts a crossing only when the
  ball is descending through the target, and the aerial contest marks again at
  tick 127 (seed 42) and 125 (`0x5eed5eed`) instead of the tick 123 the drag
  fudge produced.
- **The attract-mode framing barely moved.** The 20 s menu coverage peaks went
  0.158 → 0.164 (16:9) and 0.189 → 0.194 (4:3), inside the existing budgets, so
  those budgets were left alone. (Before the predictor fix they were 0.229 and
  0.266, which is how the bug announced itself.)
- **Play is more continuous, not less.** 60 s of seeded attract play:

  | combination | loose ticks | longest loose spell | disposals | marks |
  |---|---|---|---|---|
  | old ball, old prediction | 55 % | 8.0 s | 12 | 4 |
  | shared ball, old prediction | 50 % | 3.1 s | 14 | 6 |
  | old ball, exact prediction | 43 % | 5.6 s | 12 | 4 |
  | **shipped (both)** | **43 %** | **3.0 s** | **23** | **10** |

  Nearly twice the disposals and two and a half times the marks in the same
  minute of play, because the AI is chasing the ball instead of a guess.

S3 only needed the sphere. The oval is in the model now - see §"The oval" below -
but the game still plays the sphere, so none of these numbers moved.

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

It **ships since 2026-11-29** as `setDropModel('exact')` being the default,
because aiming at the ball rather than at a drag fudge is the point of having the
model. `setDropModel('legacy')` restores the old prediction, so the comparison in
`dropPrediction.spec.ts` keeps measuring two live paths.

The cost turned out to be smaller than the first measurement said. Under `exact`
the aerial-contest replay stopped producing its mark at tick 123 — which read as
the price of aiming properly — but the cause was a bug in the exact path: a ball
below catching height *while still rising* was answered with its current position,
so the AI chased the kicker's boot. It now marks at tick 127/125, and the
regression test for it is the one that starts from 1.1 m going up at 11 m/s. The
recording of that mistake, and what caught it, is in §S3.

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
| `TypeScript port against the same vectors` | every frame of all fifteen cases through the port, the parameter loader, drop prediction, the legacy/shared A/B, plus `tsc --noEmit` and a production build |

A parity claim that is not run is a claim. Three implementations now have one job
whose only purpose is that they agree.

### Still open

- Hurling still ships `restitution = 0`, `drag_quadratic = 0` and the constant
  Magnus (Gaelic's decision does not travel to the sliotar). #704 has a
  candidate — `params/ball_hurling_sliotar.txt` — and a report to judge it by.
- The Aussie ground behaviour and the exact drop point were decided in favour of
  the shared model on 2026-11-29; §S3 records what that cost.
- The oval's geometry is in the model (§"The oval", v3); what is left of #694 is
  the mesh, the material and the before/after video, which is renderer work.

## The oval: geometry the model can actually fly (#694, model v3)

A Sherrin is not a sphere, and the two things that make it not one - it tumbles,
and it is longer than it is wide - are the two things the v2 model had no state
for. Model v3 adds one number to the state and three to the parameters, and
nothing else:

| field | what it is | sphere default |
|---|---|---|
| `SportsBallState.tumble` | angle between the long axis and the vertical, radians in `[0, 2pi)` | 0, and never written |
| `axis_ratio` | long:short semi-axis ratio | `1` |
| `tumble_rate` | radians of tumble per metre travelled | `0` |
| `point_bounce` | radians the ground impulse tilts by at a shoulder-first landing | `0` |

**Every rule is gated on `axis_ratio > 1` and nothing else.** With the default 1
the step executes the v2 arithmetic, instruction for instruction: the first
twelve recorded cases reproduce their v2 frames to the bit, with a zero tumble
column, and `ball_physics_tests --write` proves it on every run. That is the whole
compatibility claim, and it is the reason the version went up rather than the
layout being made "more general".

### The three rules

1. **Tumble advances with distance, not with time** - `tumble += tumble_rate *
   |v_horizontal| * dt`, wrapped by *subtraction* rather than `fmod`, because
   three implementations have to land on the same bits. A tumbling oval turns once
   per so many metres; it does not turn once per so many seconds.
2. **The frontal area breathes** - `area = sqrt(cos^2(t) + r^2 sin^2(t))`, from 1
   end-on to `r` side-on, scaling the *quadratic* drag term only. The linear term
   is the legacy feel knob and not aerodynamics; no shipped ball uses both.
3. **A shoulder-first landing peels** - the ground supplies the same normal
   impulse `J = -vy_impact * e` it would have supplied to a point landing, but
   tilts the direction it acts in by `phi = point_bounce * sin(2*tumble)`, so the
   ball kicks on when one end catches it and checks back when the other does, and
   peels by nothing at a flat or nose-first landing. Vertical rebound `J cos(phi)`
   is never greater than the unpeeled one, and the ball still comes to rest.

### The numbers, and where they come from

`params/ball_aussie_oval.txt` (`sports_ball_params_aussie_oval()` in C,
`AUSSIE_OVAL_BALL_PARAMS` in TypeScript) is a layer over `ball_aussie.txt`:

| knob | value | law trace |
|---|---|---|
| `radius` | `0.0875` | a Sherrin is ~280 mm long, ~175 mm across: the short semi-axis is the height it rests at, and the height the ground solve uses |
| `axis_ratio` | `1.6` | 280 / 175 |
| `tumble_rate` | `1.4` rad/m | a drop punt leaves the boot at 200-400 rpm; at the 15-25 m/s it flies, that is one turn every 3-6 m |
| `point_bounce` | `0.30` rad | ~17 degrees of peel off a shoulder |

Everything else is inherited from `ball_aussie.txt`, which is unchanged.

### What is deliberately *not* switched on

**The game still plays the sphere.** `ball_aussie.txt` names none of the three
keys, so the shipped Aussie ball is the same ball it was; `ball_aussie_oval.txt`
is a profile the vectors are recorded on and a renderer can draw from. Moving the
game onto it changes the resting height from 0.15 m to 0.0875 m, and with it every
bounce, every roll and every pickup - which is a capture-first change, not a
number edit.

The vectors grew three cases (12 -> 15) and one column per frame: `tumble`, between
`in_flight` and the two flags. `aussie_oval_drop_punt_grass`,
`aussie_oval_drop_punt_hard` and `aussie_oval_tumble_no_peel` are the same kick on
the two surfaces, plus one with the peel switched off so step 1a and the drag can
be read on their own. All three are reproduced exactly by the C, the Python
transcription and the TypeScript port - the same three-way gate the sphere
already had.

## The sliotar: a physical candidate, and a report to judge it (#704)

Hurling's ball is still the legacy flight: `params/ball_hurling.txt` is a small
football with no air and no bounce. That is not a tuning choice, it is the model
the game had before `sports_core`, and the honest fix is the same shape of change
Gaelic got in S2 — a physical ball, a profile, and a measurement.

What is in the model now is the **candidate**, not the shipped ball:

- `sports_ball_shape_hurling()` — 110 g, 72 mm (regulation is 69–72 mm and
  100–130 g, so this is a real sliotar at the big end of both), Cd 0.35, lift
  slope 0.22.
- `sports_ball_params_hurling_sliotar()` — the coefficients
  `sports_ball_params_physical()` derives from that shape, plus a bounce:
  e 0.45 on turf, 0.60 off the hard standing, 0.7 of the spin kept, minimum
  bounce 0.5 m/s, roll decay 1.6.
- `params/ball_hurling_sliotar.txt` — the same numbers as a data file, pinned
  against the constructor by `ball_physics_tests --params`.

**Cd 0.35 rather than 0.5.** A sliotar is a sphere with a prominent raised seam.
The seam trips the boundary layer earlier than a smooth ball's critical Reynolds
number of about 3.7 × 10^5; at the 40–70 m/s a struck sliotar sees (Re 1.9–3.4 ×
10^5) it sits at and just past transition, where a seamed ball measures about 0.35
instead of the 0.5 of a smooth subcritical sphere. That is an estimate from the
seam's effect, not a wind-tunnel number for this ball — which is exactly why the
report exists rather than an argument.

### The report: `ball_physics_tests --hurling`

Measured, 60 Hz, struck from 1.0 m, on turf:

| strike | ball | touch_m | touch_s | apex_m | bounces | run_m | rest_s |
|---|---|---|---|---|---|---|---|
| 30 m/s, 20° | legacy | 62.01 | 2.20 | 6.37 | 0 | 62.01 | 2.20 |
| 30 m/s, 20° | candidate | 47.34 | 2.05 | 5.65 | 4 | 63.59 | 3.62 |
| 45 m/s, 20° | legacy | 136.01 | 3.22 | 13.09 | 0 | 136.01 | 3.22 |
| 45 m/s, 20° | candidate | 82.76 | 2.80 | 10.10 | 4 | 105.21 | 4.78 |
| 60 m/s, 20° | legacy | 239.61 | 4.25 | 22.49 | 0 | 239.61 | 4.25 |
| 60 m/s, 20° | candidate | 115.08 | 3.40 | 14.91 | 5 | 141.71 | 5.82 |
| 45 m/s, 35° | legacy | 195.98 | 5.32 | 34.99 | 0 | 195.98 | 5.32 |
| 45 m/s, 35° | candidate | 99.78 | 4.33 | 23.69 | 5 | 122.76 | 7.30 |

The far column is the point: the legacy sliotar is a vacuum ball, and a 60 m/s
strike carrying 240 m is the model saying so. The candidate carries about half
that, sits down in four or five bounces instead of never, and keeps rolling
another 25 m. Whether that is the right hurling ball is a judgement about the
game, not about the maths — which is why it stays a candidate until the owner
takes the decision, the way S2 was taken for Gaelic.

Vectors grew two cases (`sliotar_profile_grass`, `sliotar_profile_hard`) so the
candidate is covered by the same three-way gate as everything else, and
`sliotar_drag_and_spin` now derives its coefficients from
`sports_ball_shape_hurling()` rather than an inline copy of the numbers.

### What the games draw, and what it must measure (#694)

The physics here describes a ball. Two GLBs draw it, and until this section existed
nothing in the repository read either one: the AFL Sherrin could have been replaced by
a sphere — which is exactly the bug that opened #694 — and every test would still have
passed, because the shape lived in a mesh nobody measured and a scale constant in
`aussies_rules_3d/src/main.ts`.

`shared/sports_capture/ball_assets.py` reads both shipped GLBs with no dependencies and
checks the drawn ball against the simulated one. It measures the **body primitive** —
the largest by bounding volume — so a seam band standing proud of the leather is a
surface feature and not a fourth dimension of the ball. Measured today:

| | drawn | profile | source of the profile |
|---|---|---|---|
| AFL Sherrin, long axis | 0.2800 m | 0.2800 m | `params/ball_aussie_oval.txt`, `radius` x `axis_ratio` |
| AFL Sherrin, minor axis | 0.1750 m | 0.1750 m | `params/ball_aussie_oval.txt`, `radius` |
| AFL Sherrin, long:short | 1.600 | 1.600 | `axis_ratio` |
| Gaelic ball, diameter | 0.2200 m | 0.2200 m | `GAME_BALL_REST` in `Gaelic_Football_3d/src/game.h` |
| Gaelic ball, bounding ratio | 1.000 | 1.05 or under | it must be a sphere |
| Hurling sliotar, diameter | 0.0730 m | 0.0730 m | `GAME_BALL_REST` in `Hurling_3d/src/game.h` |
| Hurling sliotar, seam | 5.2 mm wide, 1.071x proud | red against white leather | it must read as stitching, not a painted line |

The drawn Sherrin is the profile size. `tools/build_sherrin.py` models the ellipsoid
at 280 × 175 mm (long circumference about 724 mm, short about 550 mm) and
`ballRender.json` scale is 1, so the contract reads the same size the game draws.
Day leather is the red match ball; dusk uses the yellow night colour in that same
file. The mesh is four point-to-point seams plus a lace, not the old tip hoops.

Three further checks make "distinct" testable rather than a claim: the oval's ratio
must be 1.35 or more, the round ball's 1.05 or less, and the two must stay 0.40 apart;
and each ball must be more than one flat colour — an accent material that differs from
the body by 0.20 in some channel, or a texture. The Sherrin's four seams and the lace
stand proud of the leather, and the Gaelic ball carries a panel texture.

`python3 shared/sports_capture/ball_assets.py` prints the table and exits non-zero on
any violation; `sports-ball-parity.yml` runs it with its tests, and the tests include
the negative cases — a sphere offered as the Sherrin, the Sherrin offered as the Gaelic
ball, and a ball drawn at twice its size all have to fail.

**The sliotar was the same bug, one game further out (#704).** `Hurling_3d` has looked
for `assets/sliotar.glb` since it was written and fallen back to a bare sphere when the
file was not there — and it never was, so the hurling ball has always been a beige ball
with a faint wireframe over it, while `Hurling_3d/README.md` claimed a raised seam. The
asset now exists, built by `Hurling_3d/tools/build_sliotar.py` (a 73 mm sphere of
leather plus one raised seam, as a glTF binary, no dependencies) and measured by the
same contract: 0.0730 m across, round to 1.000, seam 5.2 mm wide standing 1.071x proud,
red thread against white leather at 0.31 of a channel. The game loads it through the
hole it already had; the faint wireframe is now drawn only by the fallback.

**Where it can be looked at (#704).** `./hurling_3d --shot-ball DIR` is a capture mode,
not a game mode: it parks the ball, puts a 24° lens 0.38 m away and writes four PNGs with
the seam turned to four angles, through the same renderer the game uses. Frames from CI
travel back as check-run annotations, the same transport the AFL captures use, because
the artifact host is unreachable from where the review happens. The game itself still
does not spin its ball — that drawing is unchanged — so this is evidence about the
asset, not a change to how play looks.

The seam's readability is reported rather than asserted, because it cannot be asserted
honestly: 5.2 mm on a 720-line frame at 36 degrees is **1.92 px at 3 m** and **0.58 px
at 10 m**, so it reads to about 3.8 m. In normal play a hurling ball is ten or fifteen
metres away, where what reads is the silhouette — a 73 mm sphere is 9 px there — and the
seam is a close-range detail. Making it read at distance would mean a seam wide enough
to be wrong, so the honest answer is that the asset gives the ball stitching and gives a
reviewer somewhere to look at it from. That, too, is arithmetic on geometry: it says
nothing about whether the result looks like a sliotar.

What this does **not** prove: that either ball looks good. It is arithmetic on the
shipped geometry and materials. Shading, small-scale detail, and whether the seam reads
at broadcast distance are visual questions, and the evidence for them is a captured
frame — `aussies_rules_3d/docs/CAMERA_FRAMING.md` describes the close-up leg that now
puts the ball at a tenth of the frame height instead of two pixels.

### What the renderer does with it (#694, part 2)

The model can say what a ball's orientation is; the Aussie renderer now asks it
rather than inventing a rate. `advanceTumble()` is exported from the TypeScript
port as step 1a on its own, and `sharedBallVectors.spec.ts` recomputes every
recorded `tumble` column through it, so the drawn orientation and the simulated
one cannot drift.

The drawn ball is a real Sherrin, so it is drawn with the Sherrin's numbers from
`params/ball_aussie_oval.txt`: one turn per 4.5 m in flight (1.4 rad/m, the
200-400 rpm a drop punt leaves the boot with) and, on the ground, one turn per
circumference of the short axis it rolls on. Both replace constants that had been
tuned to look busy - `(horiz/0.15)*0.45 + |vy|*0.7` capped at 28 rad/s, and
`horiz/0.15` for the roll. The readability policy's 167 mm "minor diameter" came
from the same place and is now the profile's 175 mm.

The physics still runs the shipped sphere, which has no orientation at all. That
is the one number that differs and it differs on purpose: switching the ball moves
every bounce, drawing it moves nothing.

**Part 3: the orientation is state, not a renderer variable (#694).** `tumble` now
lives on the game's own `BallState` next to `spin`, is carried into the shared step
and copied back out. Two things were wrong before and neither showed while the ball
is a sphere:

- the game rebuilt the shared state with `tumble: 0` on every step, so the oval's
  frontal area and its peel would have restarted every frame the moment the profile
  changed. `tests/ballTumble.spec.ts` steps the same ball twice and requires the
  second step to continue rather than repeat.
- the renderer kept its own angle, so the drawn ball would have been a lookalike of
  the simulated one. With an oval profile in flight the drawn angle is now
  `ball.tumble` exactly - the same test asserts equality, not closeness, across a
  30-step flight.

The renderer integrates in exactly two cases, both deliberate: a *sphere* profile,
where the simulation has no long axis to turn (this is what draws the shipped game,
unchanged), and a ball **rolling**, because the shared model advances the tumble only
in flight. That second one is a gap in the model rather than a drawing choice, and it
is recorded here so the next slice starts from a known place rather than a surprise.

The captured frame now carries it: `state-NNN.json` and the `GAMEPLAY_STATE_NNN`
annotation gain `tumble` and `ballSpin`, so a reviewer can tell a still ball from a
spinning one instead of inferring it from two frames that happen to look different.

**The peel is now captured, not just modelled (#694).** `phi = point_bounce *
sin(2 * tumble)` is zero for a flat landing, zero nose-first, and largest at
`tumble = pi/4` — so a fixture that drops the ball at that angle is the only one
that shows anything. The `ball-peel` capture leg does exactly that on the oval
profile, publishes four consecutive close-up frames chosen from the contact - two
simulation ticks apart, so the bounce is bracketed to within one frame - and
`tools/peel_report.mjs` prints the tumble at contact, the angle the model derives from
it, and the position and velocity of every frame in that window, so the deflection can
be told apart from an ordinary bounce and the path it leaves can be read off the
numbers. What the frames settle is *which* frame is the bounce and that the ball was
falling rather than placed; how far it was pushed is a number, because a 12-degree
peel on a ball doing 5 m/s is not something a still picture can carry on its own. The
shipped ball is still a sphere and still does not peel.

**The path, since the pose will not carry it (#694).** The capture window is tight
enough to say which frame is the bounce, but a 0.30 rad peel on a ball doing 5 m/s
moves it about 4 cm across that window - a still cannot show it, and more stills will
not make it so. The `ball-peel` leg now draws the ball's recent path as a dotted trail
(`?trace=1`, `src/render/ballTrace.ts`), sampled once per simulated tick from the drawn
position. That is the one thing the peel changes: a straight line becomes a line with a
kink at the floor. The trail is a capture instrument and is off in the shipped game.
