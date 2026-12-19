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
| `input` | `attract` (AI vs AI), `capture-trace` (scripted human trace), `pressure` (pressure-fixture intents) |
| `ticks` | authoritative ticks at 60 Hz |
| `expect.minEvents` | minimum counts, keys are `MatchEventType` or `type:text` (e.g. `stat:kick`) |
| `expect.minPossessionAcquisitions` | null -> holder transitions observed in the authoritative holder stream |
| `expect.minPossessionChanges` | holder -> different holder transitions |
| `expect.tacklesMatchEvents` | `sim.diagnostics.tackles` must equal the authoritative `tackle` event count (regression for #520) |

**Adding a fixture = adding a manifest entry.** The runner is generic; no code
changes are needed for new scenarios that fit the schema.

## Artifacts (`--out`, one set per fixture)

- `<id>.events.jsonl` — every authoritative event, one JSON object per line, tick-prefixed.
- `<id>.telemetry.jsonl` — 10 Hz authoritative state digest (tick, state hash, phase, holder).
- `<id>.run1.json` / `<id>.run2.json` — the two independent runs: final state hash, metrics, finite-scan failures.
- `<id>.summary.json` — pass/fail, per-assertion detail, metrics, artifact paths, repo SHA, fixture copy.
- `suite.summary.json` — suite verdict, repo SHA, schema version, toolchain (node/platform), command line, start/end times.

## Determinism contract

Every fixture runs **twice** with independent `MatchSim` instances in one
process; the run pair must produce an identical authoritative event sequence
and identical final `hashMatchState`. The same fixture at the same repository
SHA is expected to hold these hashes across processes and machines (the suite
pins `ubuntu-24.04` in CI — see #989 for the known libm sensitivity of the
hybrid AI mode; fixtures run the default rule-driven modes).

Fail-closed conditions (exit 2 or fixture fail): missing/stale SHA, missing
manifest or fixtures, NaN/Infinity anywhere in the authoritative state,
empty telemetry, a required event that never occurs, a wall-clock timeout, or
a diverged run pair.

## Presentation parity (post-M0)

M0 runs are core-only (`presentation: "disabled"` in the summary). The
rendered-capture leg must later prove presentation-enabled vs
presentation-disabled runs produce identical authoritative hashes; the summary
field exists so that evidence can be joined without changing the fixture
format.

## Baseline updates

Fixture expectations are behavioral contracts, not goldens: hashes are
reported (and compared across the run pair) but not pinned. If a deliberate
gameplay change moves an outcome past an `expect` bound, update the bound in
the same PR as the change and say why in the PR description. Never weaken a
bound to make a red fixture green without that story.
