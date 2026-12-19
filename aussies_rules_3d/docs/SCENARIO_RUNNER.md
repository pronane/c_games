# Match-quality scenario runner (#924, M0)

One deterministic, machine-readable scenario suite over the **real** MatchSim
core (`src/sim/match.ts`) — no mocks, no isolated stubs. This is the M0
foundation for the match-quality gates: fixtures, reproducibility proof,
telemetry export and fail-closed summaries.

## Commands

```sh
npm ci
npm run scenarios                 # full suite -> aussies_rules_3d/scenario-artifacts/
npm run scenarios -- --only pressure-tackle
npm run scenarios -- --manifest tools/scenarios/manifest.json --out /tmp/out
```

The CLI is `tools/scenario_runner.ts`, run through `tsx` with the raw-text
loader `tools/scenario_raw_hooks.mjs` (the sim imports `ball_aussie.txt?raw`;
the loader keeps the game sources unmodified). Node >= 20.

Exit codes: `0` suite pass, `1` any fixture fails, `2` fail-closed condition
(missing manifest, no fixtures selected, undeterminable repository SHA).

## Fixture manifest (`tools/scenarios/manifest.json`)

`schemaVersion: 1`. A fixture is:

| field | meaning |
| --- | --- |
| `id` | stable identifier (artifact filenames derive from it) |
| `group` | `match` \| `possession` \| `motion` \| `ai` |
| `seed` | sim RNG seed (MatchSim settings) |
| `matchOptions` | `quarterSeconds`, `quarters`, `interchange`, `rotationCap` |
| `difficulty` | MatchSim difficulty |
| `setup` | `default`, `capture-trace`, or a pressure fixture (`pressure-kick`, `pressure-handball`, `pressure-tackle`, `pressure-escape`) |
| `input` | `attract` (AI vs AI), `capture-trace` (scripted human trace), `pressure` (pressure-fixture intents), `script` (open-loop human-intent script below) |
| `ticks` | authoritative ticks at 60 Hz |
| `expect.minEvents` | minimum counts, keys are `MatchEventType` or `type:text` (e.g. `stat:kick`) |
| `expect.minPossessionAcquisitions` | null -> holder transitions observed in the authoritative holder stream |
| `expect.minPossessionChanges` | holder -> different holder transitions |
| `expect.tacklesMatchEvents` | `sim.diagnostics.tackles` must equal the authoritative `tackle` event count (regression for #520) |
| `script` | for `input: "script"`: cycling keyframes `{ ticks, moveX?, moveZ?, sprint?, kickHeld?, kickReleased?, handball?, tackle?, bounce? }` applied to the controlled player |
| `expect.metricBounds` | inclusive `[min, max]` per run metric: `possessionAcquisitions`, `possessionChanges`, `tackles`, `scores`, `maxControlledSpeed`, `meanControlledSpeed`, `controlledDistance` |
| `expect.crossChecks` | #520 recording-vs-events pairs pinned exactly: `tackles`==`tackle`, `frees`==`freeKick`, `ballUps`==`ballUp\|centreBallUp\|throwIn` (validated against the engine's authoritative accounting) |

**Adding a fixture = adding a manifest entry.** The runner is generic; no code
changes are needed for new scenarios that fit the schema.

## Artifacts (`--out`, one set per fixture)

- `<id>.events.jsonl` — every authoritative event, one JSON object per line, tick-prefixed.
- `<id>.telemetry.jsonl` — 10 Hz authoritative state digest records (`stateDigest`: tick, state hash, phase, holder, clock, quarter), one JSON object per line; the record shape is the shared `telemetry.schema.json` contract (#1007, `shared/acceptance/`).
- `<id>.run1.json` / `<id>.run2.json` — the two independent core runs: final state hash, metrics, diagnostics, finite-scan failures.
- `<id>.run3.presentation.json` — the presentation-enabled run (parity leg): same fields.
- `<id>.summary.json` — pass/fail, per-assertion detail, metrics, artifact paths, repo SHA, fixture copy.
- `suite.summary.json` — suite verdict, repo SHA, schema version, toolchain (node/platform), command line, start/end times.

## Shared acceptance schemas (#1007)

All artifacts validate against `shared/acceptance/schema/` (result + telemetry
schemas) via `node shared/acceptance/validate.mjs <out>`; the CI suite runs the
validator after the fixtures and fails closed on any violation. See
`shared/acceptance/README.md` for the cross-sport contract.

## Determinism contract

Every fixture runs **twice** with independent `MatchSim` instances in one
process; the run pair must produce an identical authoritative event sequence
and identical final `hashMatchState`. The same fixture at the same repository
SHA is expected to hold these hashes across processes and machines (the suite
pins Node 22 in CI (V8 ships its own deterministic math; the C-side libm
sensitivity behind #989 does not affect this TS core).

Fail-closed conditions (exit 2 or fixture fail): missing/stale SHA, missing
manifest or fixtures, NaN/Infinity anywhere in the authoritative state,
empty telemetry, a required event that never occurs, a wall-clock timeout, or
a diverged run pair.

## Presentation parity (#924)

Every fixture runs a **third**, presentation-enabled leg: the
engine-independent presentation state machine the game loop drives each tick
(`BroadcastDirector.update`) is attached and consumes `(dt, events, state)`
throughout the run. The `presentation-hash-parity` assertion requires its
final `hashMatchState` and full event sequence to be identical to the bare
core runs — proving the presentation path cannot mutate MatchCore. DOM/THREE
surfaces (Hud, cameras) are pure consumers by construction and are excluded
from the hash proof. The suite summary records `presentation:
"parity-proven"`.

## Baseline updates

Fixture expectations are behavioral contracts, not goldens: hashes are
reported (and compared across the run pair) but not pinned. If a deliberate
gameplay change moves an outcome past an `expect` bound, update the bound in
the same PR as the change and say why in the PR description. Never weaken a
bound to make a red fixture green without that story.
