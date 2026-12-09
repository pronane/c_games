# Contest impulses (#781 S4)

Two players arrive at the ball together, or one arrives at the other. The ball
model says where the ball goes; this says what happens to the players. It is
`shared/sports_core/contest_impulse.{h,c}` — pure C99, no engine types, no
allocation, no randomness, and one call:

```c
int sports_contest_solve(const SportsContestParams *params,
                         const SportsContestState *state,
                         SportsContestResult *out);
```

## What it is not

Not a rigid-body solver, and not a replacement for one. No contact manifold, no
constraint iteration, no ragdoll, no joint limits. It answers one question about
one pair at one instant: given two bodies that are already touching and how fast
they are closing, what velocity change does each take away, and how badly is the
loser disturbed?

That question is deliberately small. The alternative — dropping a physics engine
in — would put contact resolution, and therefore possession, in the hands of a
solver that does not know the rules.

## The rule this keeps

**The solver never decides whether a contest is legal.** It has no notion of a
foul, a card, shielding as a rule, or possession. The rules engine decides
*whether* contact happens and *whether* it is an offence; the solver turns "it
happened" into "this is how hard". The engine reads the suggestion, applies what
it wants and ignores the rest, which is why nothing here can take the rules
engine out of authority.

`Gaelic_Football_3d/tests/docs_contract_tests.py` enforces that in `test_the_rules_engine_keeps_the_decision`:
the solver's source must not contain the words it would need in order to have an
opinion.

## The model

Six steps, in this order — `contest_impulse.h` is the specification and states
each one with its formula. In short:

1. **Closing speed** along the contact normal. Below `min_closing_speed` there is
   no impulse: two players leaning on each other are not contesting anything.
2. **Apparent mass.** Bracing multiplies mass; it does not scale the impulse.
3. **Normal impulse**, equal and opposite, with restitution and a `max_impulse`
   clamp. Restitution 0 leaves no relative normal velocity; restitution 1
   separates as fast as it closed.
4. **Tangential impulse**, capped at `friction * j`. When the cap bites the
   contact slips, and `slipped` is set — the difference between a hit taken
   cleanly and a foot that gave way.
5. **Velocity change**, against the apparent masses. With nobody braced,
   momentum is conserved exactly. With a braced player it is not, and that is
   the point: the missing share is the ground reaction they are leaning into.
   Dividing by the true mass instead would make bracing *increase* the knock on
   the braced player, which is backwards. `test_brace_is_a_ground_reaction` holds
   that line.
6. **Disturbance**, `|dv| / stumble_speed_ref` clamped to 0..1. Callers multiply
   their own consequence — a stumble timer, a lost step — by this rather than
   inventing a constant.

### What the numbers look like

Shoulder, 80 kg into a 50 kg runner, shipped parameters:

| contact | closing | impulse | Δv self | Δv runner | stumbled |
|---|---|---|---|---|---|
| shoulder, both open | 3.0 m/s | 101 kg·m/s | 1.27 m/s | 2.03 m/s | 0.63 |
| shoulder, both open | 5.0 m/s | 169 | 2.12 | 3.38 | 1.00 |
| shoulder, both open | 7.0 m/s | 237 | 2.96 | 4.74 | 1.00 |
| shoulder, carrier shielding | 5.0 m/s | 220 | 1.10 | 4.40 | 0.55 |
| tackle, sprint | 7.0 m/s | 226 | 2.83 | 4.52 | 0.94 |
| high ball, jump | 3.0 m/s | 97 | 1.21 | 1.94 | 0.48 |

The shielding row is the interesting one: the carrier takes less than half the
knock they would take open, and the runner takes 30% more. That is what shielding
is for, and nothing in the solver knows the word.

## Where Gaelic uses it

Behind a toggle, like every other physics slice: **nothing changes until someone
asks for it.**

| flag | effect |
|---|---|
| `GF_CONTEST_PHYSICS=1` | barge and high-ball strength come from the solver |
| `GF_CONTEST_PARAMS=<path>` | loads a parameter file; loading one is itself an opt-in |

The shipped file is `shared/sports_core/params/contest_gaelic.txt`, and the
`--params` check in the test target fails if the file and the compiled defaults
ever disagree — so a file cannot claim to be the shipped feel while the code
ships something else.

Three call sites:

- **shoulder barge, both branches** (`game.c`, the in-match tackle and the
  player-controlled barge). The rules still decide legality with their `roll`;
  the solver now decides how hard. A barge from a standing start spills the ball
  at about 35% of the old fixed speed, one at full pace at 130%.
- **high-ball spill** (`game.c`, the mistimed or 2v2 contested catch). The ball
  used to leave at a constant 6.5 m/s and 3.4 m/s of lift; now that is scaled by
  how hard the catcher and the nearest opponent actually arrived.
- **stumble window.** `stumble_time` was a constant 0.42 s. It is now
  `0.42 * stumble`, so a soft contact is a short stumble instead of the same one
  as a full-pace hit.

Nothing else in the rules engine changed: possession, fouls, cards and the mark
are untouched, and the deterministic baseline runs with the flag off.

## Reviewing it

```sh
make -C Gaelic_Football_3d test
```

builds and runs `contest_impulse_tests`, which checks momentum conservation,
separating pairs, restitution, mass and bracing, swap symmetry, the friction cap,
that a contest never adds kinetic energy, that stumble rises with closing speed,
degenerate inputs (zero normal, NaN, 40 m/s), determinism, and the parameter
loader. It then recomputes `contracts/contest_impulse_vectors.json` and compares
it bit for bit, and checks the shipped parameter file against the compiled
defaults.

To look at it in the game:

```sh
GF_CONTEST_PHYSICS=1 ./egyptian_fighter
GF_CONTEST_PHYSICS=1 GF_CONTEST_PARAMS=../shared/sports_core/params/contest_gaelic.txt ./egyptian_fighter
```

Both print `CONTEST_PHYSICS model=1 enabled=…` at start-up, so a capture can say
which model produced it.

## What is deliberately not here

- **Ragdolls and falls.** The solver produces a stumble magnitude, not a body
  state. Falling is animation, and the animation layer already has clips for it.
- **Blocking and screening as a physical thing.** A screen is a rule about
  obstruction, not a contact impulse.
- **Ball-carrier knock-off physics.** When a barge jars the ball loose, the ball's
  spill velocity comes from the same impulse, but whether the ball is *spilled at
  all* remains a rules decision (the `roll`, the shielding check, the foul check).
- **Per-player attributes.** Mass and bracing exist as parameters; the game does
  not yet set them from role profiles. That is a data question, and the model is
  ready for it.
- **Aussie.** Consuming this from `aussies_rules_3d` needs the Aussie contact code
  (which is rules-driven, not physical) to be moved onto the same split first.
  Not in S4.
