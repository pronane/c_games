# Arena FC deterministic scenario runner

This runner executes the real, engine-independent `MatchEngine` from MatchCore; it does not use a mock. It is the first implementation slice for [issue #924](https://github.com/pronane/c_games/issues/924).

## Run

From `arena-fc/`:

```sh
GITHUB_SHA="$(git rev-parse HEAD)" dotnet run --project Tools/ScenarioRunner/ScenarioRunner.csproj -c Release -- Tools/ScenarioRunner/scenarios.json scenario-results.json
```

The runner requires the exact 40-character candidate SHA in `GITHUB_SHA` or `ARENA_FC_SHA`. The CI workflow checks out and verifies the PR head SHA, then uploads the machine-readable JSON report.

Every fixture runs twice from the same seed. The runner compares the complete authoritative state snapshot, ordered event kinds, per-tick canonical input logs, per-tick authoritative telemetry (including tactical role, role-hold, pressing and off-ball run intent), and 10 Hz match-stat telemetry. The full-duration open-play AI fixture asserts passes, tackles, shots, a save-or-goal outcome, successful first-touch reception and receive quality, distinct supporting-run players, active pressing players, tactical role changes, press assignments and cover assignments. It also requires the ordered event subsequence Pass → Tackle → Pass → Shot → Save-or-Goal. It also serializes inputs through the production `Replay` / `CommandDto` format, deserializes them, plays them through `Replay.Play` on a fresh engine, and compares the replayed final state to the original. A second pass captures an `EngineCheckpoint` at the midpoint, restores it into a clean engine, replays the remaining frames and checks final-state parity. A third replay pass runs with deliberately different quality, lighting and camera options; the authoritative state and event stream must remain identical, proving those presentation settings do not affect MatchCore. Player IDs are normalized to seed-derived values before the first tick because `CharacterSpec` otherwise creates random GUIDs.

Per-tick telemetry includes ball position, phase, possession, score and every player's position, velocity, facing, animation phase, role, stamina, first-touch quality, dribble momentum/state, shielding and action, plus events emitted during that tick. Ball telemetry includes pass origin/receiver, last touch, pending-touch state, touch timing and carry lead/gap. The 10 Hz samples include shots, possession time, passes and fouls.

The Godot gameplay recording report now carries the candidate SHA and seed, a timestamped event ledger, and 4 Hz possession/support/press/team-shape telemetry from the same process that renders the video. `check_recording.py` cross-checks event counts against that ledger, validates monotonic samples, requires the same ordered Pass → Tackle → Pass → Shot → Save-or-Goal sequence, and measures defensive distance from home shape in the post-outcome samples. These checks are machine gates; the video is linked evidence, not a human sign-off requirement.

## Fixture coverage

The current v1 manifest covers:

- 5v5, 7v7 and 11v11 repeatability smoke tests;
- kickoff pass and possession acquisition;
- isolated pass/receive with an assertion that the intended pass receiver actually takes control with a minimum first-touch quality threshold, and shot actions; a pass-triggered offside whistle; a keeper save-or-goal outcome and an empty-goal scoring outcome;
- standing tackle contact;
- free-kick, throw-in, corner and goal-kick restart passes, plus a penalty shot;
- a pass-triggered offside whistle, plus direct Law 11 checks for both the second-last-opponent line and the ball line;
- a full-duration 11v11 open-play AI match (360 real-time simulation seconds at 15x match speed) with minimum pass, tackle and shot activity, at least one controlled reception, distinct support runners, pressing players, tactical role/press/cover activity, and a save-or-goal outcome;
- a goalkeeper goal-kick distribution that must be completed by an outfield receiver with a minimum first-touch quality;
- deterministic referee decision unit tests for advantage, penalty awards, repeat-foul yellow cards, dangerous last-man red cards, VAR goal disallow/award and VAR-unavailable fallback (in the core test suite);
- a shot outcome that must resolve as either a save or a goal;
- an empty-goal scoring case to exercise goal-line and score updates.

The offside predicate check is deliberately separate from the pass-triggered whistle fixture. It verifies the rule calculation directly; the latter checks the event path through the live match simulation.

## Manifest schema v1

Each scenario requires `name`, `seed`, `teamSize` (5, 7 or 11), `expectedPlayers` and `durationSeconds`. Optional fields include:

- `timeSpeed`: in-game clock multiplier;
- `setup.kind`: `playable`, `defending`, `restart`, `keeper-distribution`, `offside-pass`, `shot-on-target` or `empty-goal-shot`; restart setups accept `phase` values `FreeKick`, `ThrowIn`, `Corner`, `GoalKick` or `Penalty`;
- `actions`: tick intervals with optional player index, movement, sprint, pass, shoot, through, tackle, slide, lob, shield, dribble and contain inputs;
- `requiredEventKinds`, `requiredAnyEventKinds` and `requiredEventSequence` (ordered subsequence; use `Save|Goal` for alternatives);
- minimum possession acquisitions/owner changes, successful receives and receive-quality floor, passes, shots, tackles, goals, tactical role changes, press assignments and cover assignments.

Intervals are start-inclusive/end-exclusive. Different players may receive simultaneous commands; overlapping command intervals for the same player are rejected. Invalid player indexes, movement components, charge values, intervals, fixture dimensions, malformed manifests, non-finite state and non-deterministic repeats fail closed.

## Still outstanding under #924

This is meaningful first coverage, not completion of the full match-quality runner. Remaining work includes first-touch quality distributions across pressure/distance/skill bands; additional foul, card, advantage and VAR paths; keeper save-type and distribution variants; richer tactical quality metrics for support-lane value, cover distance, width and recovery shape; motion-quality envelopes for acceleration/braking, planted contacts and animation continuity; validation and tuning of the new continuous-recording event-sequence and defensive-recovery gate on the exact candidate SHA; replay seek/branching and explicit reconnect/rollback playback; true rendered presentation-on/off parity; and required-job enforcement. Existing Godot recording and rig evidence jobs remain separate from the headless MatchCore scenario runner. No manual review gate is required; completion must be demonstrated by machine-verifiable evidence.
