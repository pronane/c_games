# Laws audit and traceability

Checked on 24 December 2026 against the published
[Laws of Australian Football 2026 (PDF)](https://play.afl/sites/default/files/2026-02/Laws%20of%20Australian%20Football%202026.pdf)
and, for AFL-only changes, the AFL's
[explainer on the seven 2026 changes](https://www.afl.com.au/news/1464391/explainer-the-seven-afl-rule-changes-coming-in-for-2026).
Law numbers below are the ones in that PDF. Earlier versions of this page used numbers that do not match it.

The AFL says there are [no major changes for 2027](https://www.afl.com.au/news/1641535/updates-to-laws-of-australian-football-for-2027-season).
None of its small ones is in the game yet.

**Status:** *Yes* - played in the match and tested. *Part* - see the note. *No* - not in the game.

## Law by law

| Law | What it says, in short | Status | Code | Tests |
|---|---|---|---|---|
| 5.5.2 | 18 a side on the field | Yes | `RulesEngine.buildTeams` | `engine`, `restartPaths` |
| 7.2, AFL 2026 | Five on the bench, 75 rotations | Yes: tired players are changed after goals and at the breaks, not while the ball is live | `RulesEngine.interchange`, `planChanges` | `interchange`, `lawsBoundary` |
| 10.3 | Four quarters of 20 minutes, clock stopped for scores | Yes | `AFL_SETTINGS`, `RulesEngine.step` | `engine` |
| 10.5, 16.5 | A kick on its way, or a mark or free kick given before the siren, still counts | Yes | `RulesEngine.kickStillToSettle` | `restartPaths` |
| 12.1(d) | Teams change ends each quarter | **No** | teams always attack the same end | - |
| 12.2.2 | Start and restart after a goal with a ball thrown up in the middle | Yes | `completeCelebration`, `RuckContest` | `restartPaths`, `ruckContest` |
| 13.1 | 6-6-6 starting positions | Yes | `setupSixSixSix`, `checkSixSixSix` | `engine`, `lawsBoundary` |
| 13.2, AFL 2026 | Only the ruckmen contest it, and may not cross early | Part: only the two go up, but an early crossing is not penalised (#496) | `RuckContest`, `ruckCrossedCentre` | `ruckContest`, `lawsBoundary` |
| 15.1 | A mark: a kick of 15 m or more, caught clean on the full | Yes | `decideMark` | `laws`, `engine` |
| 16.1.1 | Goal: kicked over the line by an attacker, untouched; it may bounce | Yes | `scoreLineOutcome` | `scoring`, `restartPaths` |
| 16.1.2 | Behind: between the outer posts, touched, off a goal post, carried or handballed over, or put over by a defender | Yes | `scoreLineOutcome`, `MatchSim.carriedOver` | `scoring`, `restartPaths` |
| 16.1.4 | Hitting a behind post is out of bounds, on the full if it has not bounced | Yes | `scoreLineOutcome` | `scoring`, `restartPaths` |
| 17.1, AFL 2026 | Kick-in from the goal square within 8 seconds | Yes: he always kicks, and does not run out of the square | `startKickIn`, `shotClockExpired` | `restartPaths`, `lawsBoundary` |
| 1.1, 18.6, AFL 2026 | Holding the ball: tackled after a fair chance to dispose, which includes playing on from a mark and shrugging a tackle | Yes: nobody shrugs or fends in the match yet | `decideTackle`, `callPlayOn` | `tackleLaws`, `laws` |
| 18.3.2 | High contact and a push in the back | Part: the rule is there, but the match only makes fair tackles | `decideTackle` | `laws` |
| 18.10.2(a) | Out on the full: free kick | Yes | `decideOutOfBounds` | `restartPaths`, `laws` |
| 18.10.2(b) | Not enough intent to keep it in, inside the arcs | Part: the rule is there, but nothing in the match judges intent | `decideOutOfBounds` | `laws` |
| AFL 2026 | Last disposal over the line between the arcs: free kick, unless touched | Yes | `betweenArcs`, `decideOutOfBounds` | `lawsBoundary`, `restartPaths` |
| 18.11 | Deliberately rushed behind: a behind and a free kick from the goal line, if he was over 9 m out or not under pressure | Yes | `isDeliberateRush` | `restartPaths`, `lawsBoundary` |
| 18.13(c) | Bounce or touch it down every 15 m | Yes | `decideRunTooFar` | `laws`, `engine` |
| 19 | 50 metre penalty | Part: the penalty works, but nothing in the match earns one | `applyFiftyMetrePenalty` | `restartPaths`, `laws` |
| 20.1, AFL 2026 | Protected area: within 5 m, stand | Part: not policed (#496) | `mustStand` | `laws` |
| 21.1 | Play on | Yes | `callPlayOn` | `tackleLaws` |
| 21.2 | Advantage | **No** (#496) | - | - |
| 8.2.2 | Boundary throw-in, over the umpire's head | Yes | `startBallUp` | `restartPaths`, `officials` |

Reports, order-offs, blood rules and tribunal matters (Laws 22 to 24) are out of scope.

## Corrected on 24 December 2026

| Was | Now |
|---|---|
| The last-disposal law stopped 19 m from the middle of the ground. | It runs to the 50 m arcs. On this ground they meet the boundary level with the goals, so it covers the whole side of the field. |
| A defender's kick through his own goals scored a **goal**. | A behind (16.1.2(e)). |
| Running the ball over the goal line did nothing. | A behind (16.1.2(d)). |
| The siren cut off a set shot, or a kick in the air. | It is settled first (16.5). |
| Any handball by a defender over his own line was "deliberate", kicked from 15 m out. | Only with time to spare or from over 9 m, and kicked from the goal line (18.11). |
| A ball knocked loose in a tackle could be called deliberately out of bounds against a man who had it earlier. | Nobody disposed of it, so it is a throw-in. |
| Running too far and a 50 m penalty were each announced twice. | Once. |

## The ground

The goal line is 69 m from the middle, but the oval runs to 85.5 m, so there are 16 m of field behind
each goal. On a real ground the goal line is on the boundary, and a ball past it outside the behind posts is
out. Here play goes on. Moving the goals changes every distance in the game, so it is the owner's decision.
