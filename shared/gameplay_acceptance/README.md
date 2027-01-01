# Shared tactical telemetry and acceptance screening (#1007)

This directory contains the **deterministic tactical screening** slice for
Gaelic Football 3D, Hurling 3D, and Aussie Rules 3D. It does not by itself
establish sport authenticity, visual quality, device performance, or overall
acceptance.

## Evidence and approval boundaries

- `APPROVAL.md` records the owner’s #329 approval for the measurement framework
  only. Numerical thresholds remain provisional until calibrated against
  reviewed positive/negative examples and separately approved.
- Synthetic files under `tests/fixtures/` test schema and analyzer contracts.
  They are not gameplay calibration evidence and are never a passing baseline.
- A dirty worktree, missing provenance, or `diagnostic_only` evidence cannot
  pass a baseline comparison. `--allow-dirty-diagnostic` is exclusively for
  clearly labelled diagnostics.
- Missing, malformed, unmeasurable, or skipped evidence is not a pass. Wind-up
  observations and event text are not completed disposals.
- Overall acceptance remains incomplete while continuous video, motion/contact,
  ball physics, camera/readability, named-device performance, or human review
  evidence is absent. Automated layers do not substitute for one another. An
  automated `pass` also requires a schema, matching sport and exact source commit,
  `required=true`, `diagnostic_only=false`, `acceptance_scope=full_acceptance`,
  and non-empty SHA-256 artifact hashes; a bare `{"status":"pass"}` is not
  evidence. A human approval additionally requires reviewer, ISO date, approving
  verdict, sport-specific rubric, and linked evidence; an `approved` boolean by
  itself is insufficient.
- Ownership auditing is strict: more than one recorded authoritative decision in
  a player/tick fails even when every callback names the same owner. Superseded
  restart-planner decisions are not hidden to make a report pass.
- A planner early return or skipped formation is not itself proof of a hold.
  Generic post-tick hold annotations are forbidden. Native ticks now distinguish
  an explicit `not_reached_early_return` gap (ownership `unmeasurable`, hence
  incomplete) from `missing_after_full_tick`, pending/finalization, contradictory,
  and invalid statuses (hard failures). Legacy traces without this branch
  metadata retain fail-closed missing-owner behavior; an early return must never
  be inferred from stale intent, restart phase, or event text.
- One restart role may own several waypoints only when the planner genuinely
  skips the later formation write and records an explicit composite reason.
  Filtering superseded annotations is not single-writer arbitration.
- Movement-preserving changes require normalized whole-state A/B equality,
  including scalar player `movement`. The legacy `game_state_hash` excludes some
  authoritative fields and cannot provide that proof by itself.

## Schemas

`arena-match-telemetry-v1` is a JSONL container: the first line is a header and
subsequent lines are sampled frames. The header records the exact source commit,
seed, ruleset, tick/sample rates, scenario/configuration, platform/tool
identity, artifact/tool hashes where supplied, provenance, and an
`arena-tactical-ownership-audit-v1` all-tick audit. The acceptance report
preserves supplied artifact/tool hashes under `artifacts`; the matrix also
writes a complete artifact manifest. Frames carry authoritative
player role/intent/target/assignment/owner observations, positions and velocity,
possession, nearest opponent, pressure, support options, and transition phase.
Active native players also carry `movement_observation_status` and a located
reason. The audit independently reconciles missing-owner, early-return,
pending-status, invalid-status, multiple-owner, and multiple-decision counts,
with bounded per-kind examples and explicit truncation. Sampled values cannot
contradict those all-tick counts or examples. When no opponent is active,
support geometry is explicitly `unopposed: true` with null lane/receiver-space
values and `useful: false`; large sentinel distances are invalid. The analyzer
independently checks geometry and consistency; it does not infer intent from
displacement.

For native observation lifecycle coverage, every positive-`delta_time` tick is
begun once and finalized on normal completion and every post-begin return.
Zero/negative `delta_time` returns before the tick begins and creates no
observation gap. `game_update`, `game_update_two`, and `game_step_fixed` share
this path (the latter through its callback); the compiled lifecycle contract
exercises all three public entry points. A recorded decision before an early
return remains recorded, while players whose planners were not reached are
explicitly unmeasurable.

`arena-tactical-acceptance-report-v1` contains per-family status, gate/provisional
classification, values, located failure examples, unmeasurable/skip reasons,
tactical screening status, and a separate overall-acceptance status.
`arena-tactical-matrix-v1` aggregates run-level exporter/analyzer statuses,
repeatability, infrastructure failures, artifact paths, and the same layered
acceptance boundary. `arena-tactical-artifact-manifest-v1` records artifact
sizes and SHA-256 hashes.

`arena-motion-capture-provenance-v1` links a short native capture to its exact
HEAD/dirty state, command, binary/model/log/trace/capture-manifest hashes, and
client-owned smoke manifest. Available derived `.motion.json`, `.grip`, and
`.parts` siblings are hashed without assuming they were applied. Exact seed,
reproducible compiler/build recipe, and applied-sidecar/fallback identity remain
explicit provenance gaps. `arena-motion-contact-evidence-v1` independently
verifies portable trace/manifest hashes and counts, re-hashes available external
inputs, and reports coordinate/contact observations separately from unmeasured
root/plant/pose/timing/calibration/coverage gates. The synchronized pose schema
and its explicit coordinate-frame and simulation-versus-rendered position-role
rules are in `../arena_motion/TRACE_SCHEMA.md`; one root role is not a root-error
comparison, and coordinate eligibility alone does not prove visual contact.
Native headless prop streams declare mixed carried-presentation/loose-simulation
semantics, so their raw contact windows remain diagnostic but are ineligible for
a contact-geometry pass. Every reported window has
`contact_acceptance_eligible=false` regardless of its provisional numeric result.
Rendered-capture, camera, device-performance, and human-review evidence remain
separate required layers; their absence is reported rather than silently treated
as successful coverage.

## Motion/contact smoke captures (not full-match acceptance)

Build the existing native headless targets, then run fresh artifact directories.
The following captures Gaelic bounce/handpass and Hurling solo/strike in default
and fallback modes. Use exact asset paths; the Hurling fallback intentionally uses
the home rig while default uses the squad rig.

```sh
make -C Gaelic_Football_3d -j2 motion_headless
make -C Hurling_3d -j2 motion_headless
COMMIT=$(git rev-parse HEAD)
for MODE in default fallback; do
  python3 -m shared.gameplay_acceptance.motion_capture run-native \
    --sport gaelic --scenario moving_bounce --mode "$MODE" \
    --binary Gaelic_Football_3d/motion_headless \
    --model Gaelic_Football_3d/assets/models/gaelic_player.glb \
    --artifact-dir "/tmp/motion/gaelic-bounce-$MODE" --commit "$COMMIT"
  python3 -m shared.gameplay_acceptance.motion_capture run-native \
    --sport gaelic --scenario carry_handpass --mode "$MODE" \
    --binary Gaelic_Football_3d/motion_headless \
    --model Gaelic_Football_3d/assets/models/gaelic_player.glb \
    --artifact-dir "/tmp/motion/gaelic-handpass-$MODE" --commit "$COMMIT"
  HURLER=Hurling_3d/assets/hurler_squad.glb
  if [ "$MODE" = fallback ]; then HURLER=Hurling_3d/assets/hurler_home.glb; fi
  python3 -m shared.gameplay_acceptance.motion_capture run-native \
    --sport hurling --scenario solo_carry --mode "$MODE" \
    --binary Hurling_3d/motion_headless --model "$HURLER" \
    --artifact-dir "/tmp/motion/hurling-solo-$MODE" --commit "$COMMIT"
  python3 -m shared.gameplay_acceptance.motion_capture run-native \
    --sport hurling --scenario strike --mode "$MODE" \
    --binary Hurling_3d/motion_headless --model "$HURLER" \
    --artifact-dir "/tmp/motion/hurling-strike-$MODE" --commit "$COMMIT"
done
```

On a dirty worktree, add `--allow-dirty-diagnostic` to each capture command. The
result is explicitly diagnostic and cannot satisfy acceptance. Output paths must
be fresh, and the trace/provenance must be inside the artifact directory. The
runner hashes inputs before and after execution and rejects changes. It records
available derived asset siblings, but does not invent the unexported seed,
compiler/build recipe, or applied-sidecar/fallback identity; those gaps remain in
`provenance_gaps` and `missing_requirements`.

Analyze each sport's four linked manifests (the analyzer exits zero only for a
pass; the current smoke scope is expected to return `incomplete` and exit `2`):

```sh
python3 -m shared.gameplay_acceptance.motion_acceptance \
  /tmp/motion/gaelic-*/motion-provenance-*.json \
  --sport gaelic --commit "$COMMIT" --out /tmp/motion/gaelic-motion-contact.json
python3 -m shared.gameplay_acceptance.motion_acceptance \
  /tmp/motion/hurling-*/motion-provenance-*.json \
  --sport hurling --commit "$COMMIT" --out /tmp/motion/hurling-motion-contact.json
```

Inspect `failed_requirements` as well as `missing_requirements`: exit `2` can mean
an observed failure or incomplete evidence. Client-supplied contact windows are
reported as provisional screening, not independently calibrated thresholds. The
current analyzer does **not** claim root-versus-simulation trajectory, foot plant,
knee/ground/joint-limit integrity, authored contact-frame error, continuous-video,
or full sport-action coverage. External binary/model/log inputs must remain
available at their recorded paths for re-hashing; relocated bundles with missing
inputs are explicitly unverified. Aussie’s existing adapter currently supplies
rendered root/prop positions with empty joints declared as `not_captured`, so it
has no contact-geometry eligibility; `run-native` does not fabricate an Aussie
capture. Native headless mixed-prop windows likewise remain visible but
unmeasurable for contact interpretation. A same-frame diagnostic threshold
violation remains a distinct contact failure even when acceptance is ineligible.

Attach a matching motion report to a tactical report with:

```sh
python3 -m shared.gameplay_acceptance.cli TRACE.jsonl --commit "$COMMIT" \
  --motion-evidence /tmp/motion/gaelic-motion-contact.json --out COMBINED.json
```

Sport/commit mismatches are rejected. Supplied motion failure makes the CLI
nonzero; incomplete motion keeps overall acceptance incomplete. This attachment
does not make the short motion scenarios into the tactical trace's scenarios or
substitute for continuous full-match evidence.

## Run the matrix

From the repository root, with a clean worktree and Node dependencies installed
for Aussie Rules:

```sh
ELECTRON_SKIP_BINARY_DOWNLOAD=1 npm ci --prefix aussies_rules_3d
python3 -m shared.gameplay_acceptance.matrix \
  --out /tmp/tactical-matrix --commit "$(git rev-parse HEAD)"
```

The default matrix runs open-play seeds 11, 42, and 123 for each sport, Aussie
seed `0x5eed5eed` (1592614637), and one scripted-human case per sport. Native
runs use 1,350 ticks at 30 Hz with samples every 15 ticks; Aussie runs use 3,600
ticks at 60 Hz with samples every 30 ticks. Dense native diagnostics can use
`--sample-every 1`; the all-tick audit remains distinct from sampled frames, so
a dense export is not required to detect between-sample conflicts. Use
`--ticks`, `--sample-every`, `--aussie-ticks`, and `--aussie-sample-every` only
for explicitly labelled
smoke/diagnostic runs; short traces do not satisfy calibrated presets.

The matrix builds both native simulation libraries and exporters with strict
C99 warnings. It queries each Makefile's effective `SIM_CFLAGS`, appends only
`-Werror -pedantic` rather than replacing arithmetic policy, records the expanded
flags, and forces a fresh build so earlier objects cannot leak into the matrix.
The compiled native contracts use the same flag helper. The matrix runs each
capture twice, compares native per-tick diagnostic
hash streams with observations enabled and disabled, and checks Aussie’s two
captured runs plus uncaptured authoritative `MatchState` comparison. Aussie’s
exporter performs its own captured/uncaptured A/B on every invocation. Native
disabled traces must also prove `observations_enabled: false`, an
`observations_disabled` unmeasured audit, empty active-player decision/owner
fields, and explicit disabled statuses; matching hashes alone are not
observation-independence proof. Native
`game_state_hash` is the existing fixed-step diagnostic hash, not a claim that
every authoritative field is covered; this limitation remains visible in the
report.

For native code, `game_set_tactical_observations_enabled(game, 0)` is the A/B
control. It clears every player's decision/owner record; observation callbacks
become no-ops and lifecycle helpers retain an explicit `disabled` status/reason.
Observation fields are never gameplay inputs—the few simulation reads only
suppress duplicate observation callbacks. Re-enabling observations does not
retroactively reconstruct missed ticks. Disabled-proof requires empty exported
decision/owner/target fields, the explicit disabled status, an
`observations_disabled` unmeasured audit, and equal normalized whole-gameplay
state, not merely equal legacy hashes. The default native preset uses
`tactical_ai=true` and `ai_support=true`; early-return gaps remain explicit
coverage boundaries, not silently assumed to be clean. The Gaelic
shared-adapter configuration is explicitly selectable and remains fail-closed:

```sh
python3 -m shared.gameplay_acceptance.matrix \
  --out /tmp/tactical-adapter-only --commit "$(git rev-parse HEAD)" \
  --sports gaelic --scenario adapter-only --seeds 11 42 123
```

This sets `ai_support=false` without changing gameplay code. Diagnostic runs of
this configuration have recorded both `shared_ai` and `formation` decisions for
the same player/tick; those traces are failures, not evidence that the adapter
path is clean. Suppressing either writer merely to make the metric pass would
change gameplay and is outside the measurement-only approval.

The process exit status covers **tactical screening and infrastructure only**.
It is nonzero for exporter/analyzer infrastructure errors, repeatability
mismatches, failed or non-pass tactical reports, and failed required baseline
comparisons. A tactical pass can therefore exit zero while
`overall_acceptance.status` remains `incomplete`; it never exits as an overall
authenticity pass.

For a diagnostic run on a dirty worktree, add `--allow-dirty-diagnostic` and
keep the output outside the repository. The resulting reports remain
non-acceptance evidence.

## Analyze one trace and compare a baseline

```sh
python3 -m shared.gameplay_acceptance.cli TRACE.jsonl \
  --commit EXACT_40_CHARACTER_SHA --out REPORT.json
python3 -m shared.gameplay_acceptance.cli CURRENT.jsonl \
  --commit EXACT_40_CHARACTER_SHA --baseline PINNED_REPORT.json \
  --out CURRENT_REPORT.json
```

The comparator requires matching sport/scenario/seed/ruleset/scope and stable
configuration (only run provenance is excluded), the same approved calibrated
threshold hash/version, clean verified provenance on both sides, and no gated
regression. Trace-hash and artifact/tool-hash changes alone are informational
and remain visible for review. Numeric deltas are `current - baseline`;
provisional regressions are listed separately and are not
silently promoted to hard gates. Missing families and unknown statuses fail
closed.

For matrix baseline comparison, pass `--baseline-dir DIR` containing one pinned
`RUN_ID.report.json` per run. The matrix writes traces, repeat traces, hash
streams, analyzer reports/logs, `matrix.json`, and `artifact-manifest.json` even
when a run fails. A missing pinned report or failed comparison is nonzero.

## Sport-specific descriptive match scorecards

The three sport-owned match-stat runners export per-match JSON using
`arena-sport-match-stats-v1`; this descriptive summarizer preserves each seed
and computes per-metric sample size, mean, sample spread, p05/p50/p95, and a
normal-approximate interval for the configured simulation sample:

```sh
python3 -m shared.gameplay_acceptance.scorecard \
  --input MATCHES.json --sport aussie \
  --commit EXACT_40_CHARACTER_SHA --out SCORECARD.json
```

Use `--sport gaelic` or `--sport hurling` for those sports. These reports do not
replace the tactical telemetry analyzer or its schema. They summarize only
metrics emitted by the existing sport match-stat tools. Reports are always
`diagnostic_only`, preserve denominator-based nulls as missing, and list
unsupported metrics under `unmeasured_metrics`. They do not evaluate target
bands or claim authenticity. Intervals describe only the configured seed
sample, not the distribution of real competition matches. The match-stat
runners do not independently verify worktree cleanliness, so the exact source
SHA must be paired with a clean-tree check before any future acceptance use.
Each report also links measured/missing metric paths to sport-specific,
viewer-facing questions. This is an editorial relevance index, not an audit of
what a particular broadcaster displays.

Sport-specific definitions, cited competition datasets, and broadcast-facing
context are maintained with each owner:
[Aussie Rules](../../aussies_rules_3d/docs/AFL_NUMBERS.md),
[Gaelic football](../../Gaelic_Football_3d/REAL_MATCH_STATS.md), and
[Hurling](../../Hurling_3d/REAL_MATCH_STATS.md).

## Contract tests

```sh
python3 -m unittest \
  shared.gameplay_acceptance.tests.test_acceptance \
  shared.gameplay_acceptance.tests.test_baseline \
  shared.gameplay_acceptance.tests.test_matrix \
  shared.gameplay_acceptance.tests.test_native_exporter \
  shared.gameplay_acceptance.tests.test_motion_acceptance -v
python3 shared/arena_motion/tests/test_trace_validator.py
python3 shared/arena_motion/tests/test_capture_harness.py
```

These tests validate fail-closed software behavior only. The native exporter
contract builds both simulation libraries, compiles the C support-geometry and
observation-lifecycle harnesses, and runs dense early-return exporter contracts,
so it requires a C99 compiler and `make`. The lifecycle harness checks
whole-state equality for nonpositive direct updates, unchanged player/
observation/accumulator state for nonpositive fixed-step frames, and
begin/finish pairing through every public update entry point. Live capture smoke requires both
`motion_headless` binaries; set `AM_CAPTURE_REQUIRE_LIVE=1` to forbid a
silent skip and `AM_CAPTURE_TEST_OUTPUT` to retain a fresh eight-run bundle.
Synthetic motion fixtures do not calibrate thresholds or approve gameplay.
