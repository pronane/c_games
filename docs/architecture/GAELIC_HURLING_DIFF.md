# Gaelic Football vs Hurling — File-by-File Diff Classification & Shared GAA Extraction (#404)

This document classifies every code difference between `Gaelic_Football_3d/` and `Hurling_3d/` and maps shared primitives to the shared layers (`shared/sports_core/`, `shared/arena_motion/`, `shared/gaa/`).

## 1. Layer Boundaries

1. **`shared/sports_core/` (`shared engine`):** Sport-neutral portable C99 simulation contracts (`sports_contracts.h`), deterministic RNG (`SportsRngState`), budgeted fixed-step tick (`sports_sim_step_budgeted`), snapshot validation/FNV-1a hashing/serialization (`sports_sim_adapter.{h,c}`), field/goal/post collision & rebound (`goal_defence.{h,c}`), and goalkeeper positioning/save resolution (`gaelic_keeper.{h,c}`).
2. **`shared/arena_motion/` (`shared engine`):** Portable C99 motion matching, inertialisation, two-bone IK, paired sync, LOD, and asset manifests (`arena_motion.{h,c}`).
3. **`shared/gaa/` (`shared GAA`):** Pure portable C99 GAA rules, geometry, carry-step, tackle-angle, discipline, and 15-a-side formation helpers shared verbatim by `Gaelic_Football_3d` and `Hurling_3d` (`gaa_rules.h`, `gaa_common.{h,c}`). Contains **zero** raylib, rendering, audio, or asset code.
4. **Sport modules (`Gaelic_Football_3d/` and `Hurling_3d/`):** Sport-specific rules (`Gaelic-only` vs `Hurling-only`) and raylib clients.

---

## 2. File-by-File Classification

### `src/game.h` (254 diff lines)
- **`shared engine`:** `SportsSimConfig`, `SportsRngState`, `SportsFieldContract` integration via `src/shared_adapter.h`; `GamePlayer`, `GameBall`, `GameOfficial`, `GameInput`, `GameState` core layout.
- **`shared GAA`:** `GAA_PITCH_LENGTH` (140 m), `GAA_PITCH_WIDTH` (85 m), `GAA_RESTART_LINE` (20 m), `GAA_CLEARANCE_RADIUS` (13 m), `GAA_LARGE_RECT_DEPTH/HALF` (13 m × 9.5 m), `GAA_STEP_LENGTH` (1.9 m), `GAA_CARRY_STEPS` (4), `GAA_BALL_GRAVITY` (9.8 m/s²), `GAA_TEAM_SIZE` (15), `GAA_TEAM_COUNT` (4), `GaaStepRing`, `GaaTackleCall`, `GaaCardType`, `GaaFoulType` — all now defined once in `shared/gaa/gaa_rules.h` and aliased by `game.h`.
- **`Gaelic-only`:** `GAME_GOAL_WIDTH` (6.5 m), `GAME_CROSSBAR_HEIGHT` (2.5 m), `GAME_SCORING_ARC` (40.0 m), `GAME_SMALL_RECT_DEPTH/HALF` (4.5 m × 7.0 m), `GAME_PENALTY_SPOT` (11.0 m), `GAME_BALL_REST` (0.11 m size-5 football), `GAME_EVENT_{BOUNCED,ILLEGAL_BOUNCE,TWO_POINT,FORTY_FIVE,THREE_V_THREE,ADVANCED_MARK,BACK_PASS,SQUARE_BALL}`, `GAME_ACT_BOUNCE`, `GAME_RESTART_FORTY_FIVE`, `last_was_bounce`, `kick_no_two`, `square_ball_team`.
- **`Hurling-only`:** `GAME_GOAL_WIDTH` (6.4 m), `GAME_CROSSBAR_HEIGHT` (2.44 m), `GAME_65M_LINE` (65.0 m), `GAME_PENALTY_SPOT` (20.0 m), `GAME_BALL_REST` (0.0365 m 7.3 cm sliotar), `GAME_EVENT_65M_FREE`, `GAME_RESTART_65M`, `ball_on_hurley`, `handpass_scored` / hurley-strike/lift state.

### `src/game.c` (1,795 diff lines)
- **`shared engine`:** `sports_rng_f01`, `gaelic_keeper_*`, `goal_defence` (`sports_goal_target_gaelic`, `sports_goal_resolve_shot`, `sports_goal_clamp_ball_to_field`), `sports_sim_step_budgeted` via `src/shared_adapter.c`.
- **`shared GAA` (extracted to `shared/gaa/gaa_common.c`):**
  - `gaa_team_name()` (`TEAM_NAMES`) & `gaa_player_role()`
  - `gaa_formation_position()` (`FORMATION_X` / `FORMATION_Z` 1-3-3-2-3-3)
  - `gaa_goal_x()`, `gaa_in_large_rectangle()`, `gaa_in_small_rectangle()`, `gaa_goal_chance_zone()`
  - `gaa_step_ring()`, `gaa_count_steps()` (4-step carry in hand; 5th step overcarry)
  - `gaa_tackle_call()` (behind / over-shoulder / legal side-to-side classification)
  - `gaa_bench_spot()`, `gaa_dissent_advance_x()` (+50 m clamped to 13 m line), `gaa_apply_card_state()` (yellow, 600 s black sin bin, 2nd card = red, straight red).
- **`Gaelic-only`:** Double-bounce prohibition (`start_bounce`, `GAME_EVENT_ILLEGAL_BOUNCE`), 40 m two-point arc (`kick_clean`, `kick_no_two`, `GAME_EVENT_TWO_POINT`), FRC 3v3 half-field rule (`game_can_cross_half`, `check_three_v_three`), goalkeeper back-pass rule (`back_pass_foul`), square ball in small rectangle (`game_in_small_rectangle`, `square_ball_team`), Advanced Mark inside 20 m (`award_mark`, `GAME_EVENT_ADVANCED_MARK`), Solo & Go, kick-out clearing 40 m arc, 11 m penalty, toe-lift pickup.
- **`Hurling-only`:** Unlimited carry while balancing sliotar on hurley (`ball_on_hurley` bypasses `gaa_count_steps`), hurley strike/jab-lift/roll-lift mechanics, hand-pass cannot score a goal (`GAME_EVENT_POINT` allowed, goal disallowed per Rule 3.1), 20 m puck-out clearance & puck-out mark (`GAME_EVENT_KICKOUT_MARK`), 65 m free (`GAME_RESTART_65M`), 20 m ground-struck penalty, sliotar speed/drag/restitution tuning.

### `src/shared_adapter.{h,c}`
- **`shared engine`:** Both games map `GameState` <-> `SportsFieldContract`, `SportsMatchState`, `SportsPlayerSample`, `SportsBallSample` via `shared/sports_core/sports_sim_adapter.{h,c}` (`SPORTS_ID_GAELIC_FOOTBALL` vs `SPORTS_ID_HURLING`), plus snapshot validation, FNV-1a hashing, and binary round-trip verification.

### `src/main.c` (2,875 diff lines)
- **`Gaelic-only`:** Rigged Meshy/CMU skeletal motion matcher (`motion_match.c`, `motion_cache.c`, `action_motion.c`, `release_visual.c`, `meshy_clips.h`), `gaelic_player.glb` + 97 clips, hand-grip/ball-on-toe/bounce/release visuals, shorts skinning, headless clip tests (`tools/motion_headless.c`), and Gaelic HUD/commentary strings (45, two-pointer, bounce, solo).
- **`Hurling-only`:** `src/motion_bridge.{h,c}` wrapper around `shared/arena_motion` + `hurling.manifest.json`, `assets/hurler_home.glb` / `hurler_away.glb` (with helmet & faceguard + hurley), `assets/clips.json`, and Hurling HUD/commentary strings (puck-out, 65, sliotar, hurley strike).

### `src/stadium.c` (90 diff lines)
- **`shared GAA` (client rendering):** Shared 140 m × 85 m grass pitch mesh, stands, goalposts, crowd, floodlights, shadow-map renderer.
- **`Gaelic-only`:** 40 m two-point arc, 4.5 m × 7 m small rectangle, 11 m penalty mark, procedural leather size-5 football mesh/texture.
- **`Hurling-only`:** 65 m line, 20 m penalty mark, 6.4 m × 2.44 m goalposts, `assets/sliotar.glb` loader.

### `src/pad.c` (20 diff lines), `src/sfx.c` (0 diff lines), `src/glmin.h` (0 diff lines)
- **`shared client utilities`:** `sfx.c` and `glmin.h` have **0 diff lines**; `pad.c` differs **only in its header control-scheme comment** (football solo/bounce vs hurley balance/strike). All three remain client-side (raylib/OpenGL) rather than `shared/gaa/` so `shared/gaa/` stays 100% free of rendering, raylib, and asset dependencies.
