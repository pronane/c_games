# Decisions for the owner

Written 24 December 2026. Nothing here is built. Each needs a yes, a no or a change before anyone starts.
Law numbers are from the published 2026 Laws; see [RULES_AUDIT.md](../RULES_AUDIT.md).

## Umpiring that is not in the game yet (#496)

| | Law | Recommended meaning | How it would be tested |
|---|---|---|---|
| **Advantage** | 21.2 | Yes. If the side that is owed the free kick already has the ball and runs on within half a second, play goes on. Otherwise it stops as now. | Taker's side has the ball, the other side has it, nobody has it; a goal kicked on advantage counts; no whistle and no pause when it is played |
| **Stand the mark** | 20.1, 2026 change | Yes, for the man on the mark only. A step of more than 1 m off his spot, forwards or sideways, before the kick or "play on" costs 50 m. Never for simply being inside 5 m. | Standing still, turning, stepping back, a late arrival still running in, "play on" already called |
| **Ruck crossing early** | 13.2, 2026 change | Yes, at centre ball-ups only: over the middle line before the ball leaves the umpire's hands is a free kick. The computer never does it, so it would only affect a player who runs in early. | Both feet behind, over by a step before and after the throw, other ball-ups |
| **Kick-in** | 17.1 | Leave it. The law lets him run out of the square; the game always has him kick. Letting the player run out is a small extra. | - |

Order: advantage first, because it is the one a watcher notices.

## Where the goals stand

The goal line is 69 m from the middle and the boundary is 85.5 m, so there are 16 m of field behind each goal.
On a real ground the goals are on the boundary. Moving them to about 85 m would make the ground 170 m from goal
to goal, close to the MCG, with more kicks between goals and fewer goals. It moves every position, the camera and
the match balance, so it is a piece of work of its own.

**Recommended:** yes, next, before any more tuning of scoring.

## Changing ends (Law 12.1)

Teams attack the same end all match. **Recommended:** yes, together with the goals, since both touch the same code.

## The shape of the ball in the physics (#677, #694)

It is drawn as an oval, but bounces and rolls as a round ball. An oval version exists behind a switch and has been
measured. **Recommended:** turn it on for the match. It will bounce less predictably, as a real one does, and
clean pick-ups will drop.

## How the simulation is built, and online play (#501, #405)

The match runs in TypeScript, is the same from the same seed in Node and Chrome, and is played on one machine.
[#405](https://github.com/pronane/c_games/issues/405) measured a C version of the motion search in the browser and
found no reason to switch.

- What online play would need: one machine that decides the match, players' inputs numbered by tick, and a full
  state to send to someone who reconnects. The simulation already steps in fixed ticks from inputs and a seed.
- What is missing: match state cannot yet be saved and restored part-way, and nothing has been tested between
  different makes of phone and computer. `shared/netplay` has never been tried with this game.

**Recommended:** keep TypeScript, and leave online play until the match itself is accepted. Close #405 on its
recorded result.

## Training, seasons and saving (#507)

There is already a season with a ladder and finals, a knock-out cup, a club maker, saving in the browser, and now
a practice mode. **Recommended:** stop there. Add only the ability to export and import a save. No transfers,
contracts or careers until the match is accepted.

## Clubs, players and art (#508)

Every club, player, sponsor and kit in the game is invented. Moves come from Meshy captures the project owns, and
their licences are recorded with the files. **Recommended:** stay with invented clubs for good; the real ones need
licences. Spend the next art effort on faces and hair at close range, now that goals and set shots show players
up close.
