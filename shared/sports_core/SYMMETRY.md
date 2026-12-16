# Engine symmetry gate (#823)

Home attacks +x. Away is the half-turn of home: `x -> length - x`, `z -> width - z`, teams swapped, vectors negated. Spin is unchanged, because a half-turn keeps chirality. Left/right is the reflection `z -> width - z` (Aussie: negate `z` about the origin). Spin and lateral aim flip. A centred dead heat has no reflection-invariant winner, so the gate does not award those by team index.

Arena FC is out of scope.

## What the gate runs

Shared fixtures live in `contracts/symmetry_fixtures.txt` (200 seeds, 90 ticks, 1 mm for scripted scenarios).

Gaelic and Hurling (`tests/core_tests.c`, via `tests/gaa_symmetry_gate.h`):

- Spawn and throw-in placement: away is the half-turn of home.
- Home/away and left/right for a loose contest, the throw-in, kick-out / puck-out, free, sideline, penalty, score, and wind (Gaelic; Hurling checks the same flight with no wind model).
- Left/right kick and solo / hurley balance: mirrored curve, same release tick.
- 200 seeded CPU-vs-CPU throw-ins, each played and then played mirrored. Mean absolute paired difference of possession ticks, score and fouls must stay inside 8 ticks, 0.35 points and 0.35 fouls. On this tree every seed matches (mean 0). A failure prints the metric and the worst seed.

Aussie (`tests/symmetryGate.spec.ts`):

- Centre 6-6-6: away is the negation of home, including the opening jitter.
- Kick and handball aimed to `-z` are the reflection of the same kick aimed to `+z`, including spin.
- 200 seeded attract matches: mean |home possession − away possession| stays inside 35% of the window, and the score split inside 1 point. The log prints the worst seed.

`python3 shared/sports_core/tests/audit_side_checks.py` classifies every literal `team == 0` / `team == 1` check in the three sports. It fails if a new one is not covered.

## Asymmetries the gate found, and the fix

These were team-index or world-side biases. Team 0's previous behaviour is unchanged unless the note says otherwise.

| Bug | Fix |
| --- | --- |
| Away formation used home's `z` | `gaa_team_formation` reflects `z` as well as `x`. Hurling's formation drift and kick-out press now call it. |
| Throw-in jump was 0.25 for team 0 and 0.20 for team 1, and each side drew its own random | Both sides use 0.25, and one roll per shirt is shared so the mirror jumps together. |
| A tied pickup or mark went to whichever team the loop reached last (or first) | A stricter nearer-player test. An opposite player within a few centimetres is a dead heat and nobody is awarded the ball. A high catch within 2 cm of score is the same. |
| A centred throw-in was that dead heat on every restart | The toss has `velocity_x = 0.8`. The gate mirrors the velocity, so the other side wins the mirrored break. |
| Kick-out / puck-out wings were fixed world `z` for both teams, and a tied wing preferred one sideline | Spots are the half-turn of team 0. A tied wing follows the ball, then attack-left. A long kick goes down the middle when the wings are equal, and toward the open wing otherwise. |
| Shot, penalty and keeper-guess lateral draws were in world `z` | `gaa_lateral_offset` negates them for team 1. Each team's own distribution is unchanged. |
| Defenders slowed only when team 1 chased team 0 | They slow only when the team in possession is human. |
| Team 0's restart taker, catcher and pickup became the selected player even with no human | Selection follows `human_team`. |
| The shared tackle plan was one slot for both teams | With tactical AI each team keeps `team_tackle_plan[team]`. |
| Kick-out receivers were offset by a fixed `+6 / -4` in world `z` | The offset is equal on both sides of the target and follows which wing the kick is aimed at. |
| Hurling's sweeper full-forwards stood on the same world wings as home | Team 1 takes the reflected wings. |
| Aussie centre slots and home positions kept a world `z` for both teams | Role offsets are multiplied by the attack direction. Team 0 is unchanged. After the 6-6-6 draw, team 1 is placed on the negation of team 0 (the away random draws are still consumed). |
| A kick aimed to `-z` kept the same world spin as a kick aimed to `+z` | Angle noise and spin flip when `dirZ < 0`. Straight and `+z` kicks are unchanged. |

The seeded 8-minute pacing checks still require scores. They no longer require a wide on that one seed: mirrored shot spread scored without missing.

## Sanctioned, and left as they are

- The human is home. `selected_player`, pass assist and `game_update` (which passes a home input) stay home-sided. CPU-vs-CPU uses `game_update_two(NULL, NULL)` or Aussie attract mode.
- `cpu_possession_time` is the legacy "only the away side is CPU" clock. Tactical AI uses `team_possession_time[team]`.
- County ids (`home_team` / `away_team`) are identity, not geometry.
- The bench is along one touchline (`gaa_bench_spot` writes a negative `z`). It is not on the pitch.
- The referee of a centred restart stands slightly to `+z`, and a throw-in steps further that way only when already on that side. The step rule is equivariant; the default spot is not centred.
- A perfectly centred tie still has no left/right-invariant wing. The kick-out gate crowds one wing so the choice is forced by space. Attack-left breaks a centred tie for the half-turn only.

## Commands

```bash
make -C Gaelic_Football_3d core-tests
make -C Hurling_3d core-tests
python3 shared/sports_core/tests/audit_side_checks.py
cd aussies_rules_3d && npx tsc --noEmit && npx vitest run tests/symmetryGate.spec.ts
```
