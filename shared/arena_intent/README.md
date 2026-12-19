# shared/arena_intent — portable team intent layer (#782)

A deterministic, engine-free decision/intent layer for field-sport team
play.  It produces high-level per-player intents that the motion system
(`shared/arena_motion`) and player controllers consume; it never touches
rendering or game-engine types.

| file | what it is |
|---|---|
| `intent_core.h` | the generator: roles, intent kinds, `ai_step()`, `ai_hash_frame()` (header-only, C99, no deps) |
| `formations_gaelic.h` | Gaelic football data pack: 15 slots, pitch shape, tuning |
| `formations_aussie.h` | Aussie rules data pack: 18 slots, pitch shape, tuning |
| `test_intent_core.c` | headless fixtures + kinematic harness + evidence JSON (`--write`) |
| `Makefile` | `make test` / `make test-write` |

## Intents

`MOVE_TO`, `SUPPORT`, `PRESS`, `MARK_SPACE`, `COVER`, `CHASE_LOOSE`, `HOLD`,
each with a world target and an urgency hint.  The core handles:
role/formation awareness (anchors from the data pack), support runs
(designated supporters offer spaced options near the ball), pressing
triggers and defensive cover (nearest defenders press, the next band
covers), transition responses (possession flip switches attack/defence
roles immediately) and anti-swarm spacing (teammates near the ball who are
not designated spread to open space).

## Principles (from #782)

- **Portable**: pure C, plain data packs, no rendering or engine types.
- **Sport tuning in data**: formations/thresholds live in
  `formations_*.h`; the core knows no GAA or AFL law.  A thin per-sport
  adapter maps slots to engine positions and intents to engine actions
  (integration PRs are separate from this shared layer).
- **Deterministic**: fixed step, stable iteration order, seeded jitter
  drawn in stable order, and `ai_hash_frame()` quantises to 1e-3 before
  hashing, so intent streams are byte-exact across platforms (the #989
  policy; `-ffp-contract=off` in the test build).  CI runs the fixtures on
  Linux, macOS and Windows and compares every per-seed hash.
- **Testable in isolation**: `test_intent_core.c` drives the generator
  headless through a kinematic follower and asserts measured outcomes —
  shape holds, anti-clustering, support options near the ball, press/cover
  after a turnover, deterministic replay, multi-seed variety, and the
  30–40 agent tick budget (36 agents currently run at ~2.5 µs/tick
  against a 16,667 µs 60 Hz budget).

## Evidence

`make test-write` writes `intent-evidence.json`: the exact
`intent_core.h` SHA-256, per-fixture measurements and the per-seed
intent-stream hashes.  CI uploads it per platform and the compare job
fails on any cross-platform hash difference.

## Integration (follow-on, per #782 scope)

1. Gaelic adapter: map `ai_intent` onto the C engine's `arena_ai_*`
   intents (positions in the engine's frame).
2. Aussie adapter: map onto the runtime `HumanIntent`
   (`aussies_rules_3d/src/sim/match.ts`) alongside the existing aibots.
3. Anti-swarm/role-occupancy/support telemetry producers feed the #1007
   AcceptanceReports; the full-match "significantly reduced swarming"
   claim needs continuous footage and owner review (human-gated, never
   self-approved).
