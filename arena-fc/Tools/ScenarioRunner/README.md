# Arena FC deterministic scenario runner

This is the first implementation slice for [#924](https://github.com/pronane/c_games/issues/924).
It executes the real, engine-independent `MatchEngine` from MatchCore; it does not use a mock. It replaces `CharacterSpec`'s random GUID defaults with seed-derived IDs before the first simulation tick, so identity metadata cannot create false replay-hash failures.

## Run

From `arena-fc/`:

```sh
GITHUB_SHA="$(git rev-parse HEAD)" dotnet run --project Tools/ScenarioRunner/ScenarioRunner.csproj -c Release -- Tools/ScenarioRunner/scenarios.json scenario-results.json
```

The runner requires an exact 40-character candidate SHA in `GITHUB_SHA` or `ARENA_FC_SHA`.
It runs each manifest fixture twice and compares the complete serialized authoritative state hash
and ordered event-kind sequence. The JSON report records the SHA, platform, runtime, fixture inputs,
hashes, possession counters, per-tick canonical input logs, per-tick authoritative telemetry (ball, phase, possession, score, every player's position, velocity, facing, animation phase, role, stamina/action and tick-local event kinds), 10 Hz team/player match-stat telemetry (shots, possession time, passes and fouls), and assertions. Repeat runs compare the full state snapshot, event sequence, input log, 10 Hz telemetry and every authoritative tick. A missing SHA, malformed manifest, invalid fixture,
non-finite state or non-deterministic repeat fails closed.

## Manifest schema v1

Each item in `scenarios` currently requires:

- `name`: stable fixture identifier;
- `seed`: deterministic MatchCore seed;
- `teamSize`: 5, 7 or 11;
- `expectedPlayers`: twice the team size;
- `durationSeconds`: simulated wall-clock seconds (fixed 60 Hz);
- `timeSpeed`: optional in-game clock multiplier.

## Current scope and next slices

The initial fixtures include a scripted one-tick kickoff pass assertion in the 11v11 case plus 5v5/7v7/11v11 repeatability smoke coverage. Action segments use `startTick` (inclusive), `endTick` (exclusive), optional `moveX`/`moveY`, and boolean `sprint`, `pass`, `shoot`, `through`, `tackle`, `shield`, or `dribble`; `requiredEventKinds` and `minimumPossessionAcquisitions` / `minimumOwnerChanges` make possession outcomes fail closed. They do **not** yet satisfy the full #924 acceptance criteria:
scripted pass/receive/shot/tackle/restart scenarios, positive possession-acquisition/change assertions,
per-tick telemetry, canonical replay playback, presentation-on/off parity, Godot capture,
artifact publication, and CI required-job enforcement remain to be implemented. Do not mark Gates 0–3
complete based on this runner's initial state.
