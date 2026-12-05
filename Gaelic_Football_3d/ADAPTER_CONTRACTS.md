# Shared C Engine Adapter Contracts (#310)

This document defines the ownership boundaries and migration status between `Gaelic_Football_3d` and `shared/sports_core/`.

## Ownership & Isolation Rules
- **Authoritative GAA rules & state:** `Gaelic_Football_3d/src/game.c` (`GameState`) owns GAA rules, possession (`ball_team`, `ball_player`), restarts, cards, and scoring. There is never a duplicate possession source of truth.
- **Portable shared core (`shared/sports_core/`):** Zero `raylib.h` or platform/graphics dependencies. Provides:
  - `sports_contracts.h`: versioned `SPORTS_CONTRACTS_VERSION`, SI units (m, s, rad), right-handed coordinates (`+X` team 0 attack, `+Y` up, `+Z` across pitch), `SportsFieldContract`, and deterministic PRNG (`sports_rng_next` / `sports_rng_f01`).
  - `goal_defence.h` & `gaelic_keeper.h`: validated `SportsGoalTarget`, ballistic shot prediction, goalpost/crossbar collision, and deterministic goalkeeper decisions.
  - `sports_sim_adapter.h`: `SportsSimSnapshot` read-only state view, fixed-step accumulator helper, and shared ballistic flight step (`sports_sim_step_ball_flight`).
- **One-way rendering isolation:** `gaelic_export_shared_snapshot(const GameState *, SportsSimSnapshot *)` exports a read-only `const GameState *` snapshot; rendering and animation systems never mutate `GameState`.

## Rollback Switch
- `GameState.use_shared_contracts` (default `1`) toggles between the shared `sports_sim_step_ball_flight` / `sports_rng_f01` contract path and the legacy inline path in `src/game.c`.
- `test_shared_contract_adapter_parity` in `tests/core_tests.c` verifies deterministic match parity across both paths for identical seeds and inputs.
