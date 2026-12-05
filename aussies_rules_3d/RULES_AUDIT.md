# Aussie Rules 3D — Official AFL 2026 Laws Audit & Traceability Matrix

**Applicable Competition & Ruleset:** Australian Football League (AFL) *Laws of Australian Football 2026* (including the AFL Commission October 2025 / 2026 Season Law Changes: centre bounce abolished, 5-player interchange with 75-rotation cap, last-disposal out of bounds between the 50 m arcs, shrug = prior opportunity, 5 m stand rule, 8-second kick-in / set-kick clock, and uncontested ruck restarts).
**Effective Season:** 2026 AFL Premiership Season.
**Authoritative Rules Modules:** `src/rules/types.ts`, `src/rules/field.ts`, `src/rules/laws.ts`, `src/rules/engine.ts`.
**Live Sim & Goal-Line Wiring:** `src/sim/match.ts`, `src/sim/goalLine.ts` (detailed wiring map in [`docs/fwd-laws-audit.md`](docs/fwd-laws-audit.md)).
**Test Suite:** `tests/scoring.spec.ts`, `tests/field.spec.ts`, `tests/laws.spec.ts`, `tests/engine.spec.ts`, `tests/goalLine.spec.ts`, `tests/lawsBoundary.spec.ts`.

---

## Discrepancies Identified & Resolved (#699)

1. **Interchange rotation cap (`AFL_SETTINGS.rotationCap = 75`)**:
   - *Prior mismatch:* `RULES.md` listed `5-player interchange (2026), 75 rotations`, and `MatchState.rotations` was initialized to `[0, 0]`, but `RulesEngine` had no rotation method and never enforced `rotationCap`.
   - *Resolution:* Added `RulesEngine.interchange(team, offPlayerId, onPlayerId)` in `src/rules/engine.ts`, preserving 18 on-field players per side and rejecting rotations past `rotationCap` (`75`), plus boundary tests in `tests/lawsBoundary.spec.ts`. Live AI auto-rotation in `MatchSim` remains unimplemented (`Partial`).
2. **Set shot at the siren (`RULES.md` Law 1.3 vs `RulesEngine.endQuarter`)**:
   - *Prior mismatch:* `RULES.md` stated *"Siren ends each quarter; a set shot at the siren is completed"*, whereas `RulesEngine.endQuarter()` transitions unconditionally to `quarterBreak` at `0:00`.
   - *Resolution:* Updated `RULES.md` and documented this explicitly below as an accepted limitation (`Partial`) so documentation never overstates engine behaviour.
3. **Between-arcs corridor (`betweenArcs(x)` in `src/rules/field.ts`)**:
   - *Prior mismatch:* `betweenArcs(x)` checks `Math.abs(x) < FIELD.goalLineX - FIELD.arcRadius` (`|x| < 19.0 m`), which is exact along the centre corridor (`z = 0`) and tests cleanly against `tests/laws.spec.ts`, rather than solving the 2D intersection of the `50 m` arc circle with the superellipse boundary on the deep wings.
   - *Resolution:* Documented as an explicit geometry simplification in the matrix below and covered at the `±18.99 m` / `±19.01 m` corridor boundary in `tests/lawsBoundary.spec.ts`.
4. **Documentation links & stale README claims**:
   - *Prior mismatch:* `README.md` had `cd aussie_rules_3d`, omitted a link to a rules audit/traceability matrix, and carried an older `337` test count note; `docs/fwd-laws-audit.md` covered live-match wiring without an official AFL Law-numbered table.
   - *Resolution:* Fixed `README.md` directory path and links, added this formal traceability matrix, and cross-linked [`docs/fwd-laws-audit.md`](docs/fwd-laws-audit.md) and [`RULES.md`](RULES.md).

---

## AFL 2026 Law Traceability Matrix

| Law / Topic | Official AFL Source & 2026 Rule | Status | Code Symbol(s) | Test(s) |
|---|---|---|---|---|
| **Field dimensions & markings** | Law 1.2 / 2.1 (MCG-scale oval `171 × 146 m` boundary, `69 m` goal line, `6.4 m` goal posts, `19.2 m` outer behind posts, `9 m` goal square, `50 m` arcs, `50 × 50 m` centre square, `10 m` centre circle) | Implemented | `FIELD`, `boundaryRadiusAt`, `isOutOfBounds`, `inGoalSquare`, `inCentreSquare`, `inCentreCircle`, `insideAttackArc` | `tests/field.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Match length, quarters & clock** | Law 1.3 / 10.1 (`4 × 20 min` playing time + time on; clock stops during score celebrations, breaks, and pre/post-match; `m:ss` display) | Implemented | `AFL_SETTINGS`, `RulesEngine.step`, `formatClock` | `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Set shot at the siren** | Law 10.5.2 (player awarded a mark or free kick prior to the siren may take their kick after the siren) | Partial (`endQuarter` stops immediately at `0:00`) | `RulesEngine.endQuarter` (`src/rules/engine.ts`) | `tests/engine.spec.ts` |
| **18-a-side & 5-player interchange (75-rotation cap)** | Law 1.3 / 7.1 & 2026 Reform (`18` on-field + `5` interchange bench, max `75` rotations per team) | Partial (`RulesEngine.interchange` enforces 18-on-field & 75 cap; `MatchSim` AI auto-rotation not wired) | `AFL_SETTINGS.interchange`, `AFL_SETTINGS.rotationCap`, `RulesEngine.buildTeams`, `RulesEngine.interchange`, `MatchState.rotations` | `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Scoring: Goal (6) & Behind (1)** | Law 15.1–15.3 (untouched kick between goal posts = 6; touched/handballed/carried through goal posts or between goal & behind posts = 1) | Implemented | `scoreLineOutcome`, `applyScore`, `scoreAtCrossing`, `RulesEngine.onGoalLineCrossed`, `resolveGoalLineCrossing` | `tests/scoring.spec.ts`, `tests/goalLine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Post strikes (goal post vs behind post)** | Law 15.4 (hitting goal post = 1 behind; hitting behind post on the full = out on the full free kick; hitting behind post after bounce = throw-in) | Implemented | `scoreLineOutcome`, `postHitAt`, `resolveGoalLineCrossing` | `tests/scoring.spec.ts`, `tests/goalLine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Deliberate rushed behind** | Law 15.6 / 18.11 (1 behind + free kick to attacking team `15 m` directly in front of goal) | Implemented | `scoreLineOutcome`, `RulesEngine.onGoalLineCrossed` (`deliberateRush`) | `tests/scoring.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Marks (`>= 15 m`, untouched, on the full)** | Law 16.1–16.3 (clean catch of a kick travelling `>= 15 m` without touching ground or another player) | Implemented | `FIELD.markMinDistance`, `decideMark`, `RulesEngine.onBallCaught` | `tests/laws.spec.ts`, `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Running with the ball (15 m bounce)** | Law 18.2 (player must bounce or touch ball to ground every `15 m`; exceeding `15 m` concedes free kick) | Implemented | `FIELD.runBounceMetres`, `decideRunTooFar`, `RulesEngine.onRunMetres`, `RulesEngine.onBounce` | `tests/laws.spec.ts`, `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Tackling, Holding the Ball & Shrug prior (2026)** | Law 18.6 & 2026 Reform (prior opportunity including shrug/fend + no legal disposal = HTB; no prior locked up = ball-up; no prior + genuine spill = play on; high/push in back = free to carrier; incorrect disposal = free against) | Implemented (runtime high/back contact triggers await contact classification in `MatchSim`) | `decideTackle`, `RulesEngine.onShrugOrFend`, `RulesEngine.onTackle` | `tests/laws.spec.ts`, `tests/engine.spec.ts` |
| **Out of Bounds & 2026 Last-Disposal "Lasso"** | Law 18.10 & 2026 Reform (out on the full untouched = free kick; kick/handball crossing untouched between 50 m arcs = free kick unless smothered/deflected; inside arcs = deliberate/insufficient intent vs throw-in) | Implemented (`betweenArcs` uses 1D `|x| < 19 m` corridor) | `decideOutOfBounds`, `betweenArcs`, `boundaryCrossing`, `RulesEngine.onBoundaryCrossed` | `tests/laws.spec.ts`, `tests/field.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Kick-in after a behind (`8 s`, goal square)** | Law 17.2 & 2026 Reform (defending team kicks in from within `9 m` goal square within `8 s`; OOB untouched = free kick; timeout/outside square = `kickInNotCleared` free kick) | Implemented | `FIELD.restartSeconds`, `decideKickIn`, `RulesEngine.startKickIn`, `RulesEngine.shotClockExpired` | `tests/laws.spec.ts`, `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Centre ball-up (2026: no centre bounce), 6-6-6 & ruck circle** | Law 11 / 12 & 2026 Reform (centre bounce abolished; `6` players in each 50 m arc and `6` in middle; rucks must not cross centre circle early) | Implemented (`checkSixSixSix` + placement active; `ruckCrossedCentre` pure helper not yet polled per frame in `MatchSim`) | `RulesEngine.setupSixSixSix`, `checkSixSixSix`, `ruckCrossedCentre`, `RulesEngine.completeCelebration` | `tests/laws.spec.ts`, `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **50 m penalty & 5 m Stand Rule (2026)** | Law 19 & 2026 Stand Rule (opponents within `5 m` of the mark must stand; breach / interference advances kick `50 m` toward goal or to top of goal square) | Partial (pure functions + `onProtectedAreaBreach` wired; live `MatchSim` defender movement violation detector not wired) | `FIELD.protectedAreaMetres`, `mustStand`, `applyFiftyMetrePenalty`, `RulesEngine.onProtectedAreaBreach` | `tests/laws.spec.ts`, `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |
| **Advantage & Play On** | Law 18.1 / 19.3 (kicker playing on or teammate taking advantage clears mark/free phase) | Implemented | `RulesEngine.callPlayOn`, `RulesEngine.onKick`, `restartForTeam` | `tests/engine.spec.ts`, `tests/lawsBoundary.spec.ts` |

---

## Accepted Limitations & Non-Wired Runtime Hooks

- **Pure-rule vs live-sim hooks (`docs/fwd-laws-audit.md`)**: `mustStand()` movement breaches, `ruckCrossedCentre()` early-cross checks, and high/back tackle contact flags exist as tested pure laws in `src/rules/laws.ts`, while `MatchSim` currently delegates tackles without high/push-in-back geometry triggers and does not auto-rotate bench players during play.
- **Set shot at the siren**: `RulesEngine.endQuarter()` ends the quarter immediately when `clock.secondsRemaining <= 0` without extending play for an in-progress set shot.
- **1D `betweenArcs` corridor**: `betweenArcs(x)` tests `|x| < FIELD.goalLineX - FIELD.arcRadius` (`19.0 m`) rather than the curved 2D arc-to-boundary intersection on the deep wing pockets.
