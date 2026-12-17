# #959 retrain prep — corrected GAA role mapping

**Status:** prep only, no gameplay change. Legacy inverted mapping remains active.

## Corrected mapping

`shared/gaa/gaa_role_map.h` defines the GAA-aligned roles (mirrors `gaa_player_role`):

- **Gaelic** (`gaa_corrected_role_gaelic`):
  - 0 Keeper → `KEEPER`
  - 1-6 Full back + Half back (1-3 @18, 4-6 @37) → `BACK`
  - 7-8 Midfield (@65) → `RUCK` (primary kickout contesters)
  - 9-14 Half forward + Full forward (9-11 @92, 12-14 @117) → `FORWARD`

- **Hurling** (`gaa_corrected_role_hurling`):
  - 0 Keeper → `KEEPER`
  - 1-4 Full back (+ extra) → `BACK`
  - 5-6 → `RUCK`
  - 7-10 Mid/wing → `MID`
  - 11-14 Full forward → `FORWARD`

Legacy remains:
- Gaelic 1-3 `FORWARD`, 12+ `BACK`, 4-5 `RUCK`
- Hurling 1-4 `FORWARD`, 11+ `BACK`, 5-6 `RUCK`

The corrected roles fix the inversion where defensive `x=18` was scored as `FORWARD` (LEAD) and attacking `x=117` as `BACK` (COVER). `formation_home` and `roleScore` in `ai_intent.c` both consume the role, so inversion affects both target placement and utility.

## Gating

- `Gaelic_Football_3d/src/ai_adapter.c` exposes `ga_ai_corrected_role()` only when `GAA_CORRECTED_ROLES` is defined.
- `Hurling_3d/src/ai_bridge.c` likewise `hurling_ai_corrected_role()`.
- Outcome collectors (`Gaelic_Football_3d/tests/ai_outcome_collect.c`, `Hurling_3d/tests/ai_outcome_collect.c`) accept `--corrected` to emit training data with corrected features (otherwise legacy). Build with `-DGAA_CORRECTED_ROLES` to activate.

Default builds remain legacy; no `ai_match_ab` or spacing change.

## Retraining steps (not yet executed)

1. Generate corrected dataset:
   ```
   make -C Gaelic_Football_3d sim-lib CC=gcc CFLAGS="-DGAA_CORRECTED_ROLES" \
     && cc -DGAA_CORRECTED_ROLES -std=c99 -Isrc -I../shared/gaa -I../shared/sports_core Gaelic_Football_3d/tests/ai_outcome_collect.c Gaelic_Football_3d/build/libgaelic_sim.a -lm -o /tmp/collect_corrected
   /tmp/collect_corrected --corrected --write /tmp/ai_outcome_gaelic_corrected.jsonl 50
   ```
   Same for Hurling with its collector.

2. Train new model:
   ```
   python3 shared/sports_core/train_tactical_ai.py --objective outcome --in /tmp/ai_outcome_gaelic_corrected.jsonl --out shared/sports_core/models/tactical_v2.aai
   ```

3. Evaluate paired `ai_match_ab` (4×3600, seed 3822) and 20×180s spacing/free-award fixtures for both rule and learned/hybrid, with and without `#948` guard, vs legacy.

4. Human footage review (#698) before replacing `tactical_v1.aai` / `tactical_outcome_v1.aai`. Preserve rule fallback.

## Verification

- `python3 shared/sports_core/tests/test_role_mapping.py` now checks both legacy (inverted, documented) and corrected (`gaa_role_map.h` present, gated).
- Corrected roles are not yet wired into `ga_ai_update_shared` / `hurling_ai_score`; activation requires the `GAA_CORRECTED_ROLES` build flag and retrained model.

No model files changed in this prep.
