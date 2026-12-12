# GAA simulation kernel inventory (#824)

Measured on `main` at `ef88d54` (2026-12-11), before this extraction, by comparing every top-level function in `Gaelic_Football_3d/src/game.c` and `Hurling_3d/src/game.c`. Bodies were classified after stripping comments and whitespace. A ratio is `difflib` similarity of those bodies. "Source-identical" functions can still expand different sport macros (`GAME_BALL_REST`, `GAME_PENALTY_SPOT`, `GAME_GOAL_WIDTH`).

## Rule for new work

Shared behaviour goes in `shared/gaa` first. `Gaelic_Football_3d` and `Hurling_3d` only add the sport delta. Sport differences are fields on `GaaSportProfile` in `gaa_kernel.h`, not `#ifdef`. Arena FC is a separate sim and does not call this kernel.

Sport-owned, and left in the sport file: Gaelic hop, solo, bounce, mark, two-point arc, back-pass, and the tactical-intent enum; Hurling hook, block, lift, and strike. The 60 Hz step stays the #822 `sports_sim_frame` policy.

## Line counts

| File | Before | After | Change |
| --- | ---: | ---: | ---: |
| `Gaelic_Football_3d/src/game.c` | 4366 | 4256 | −110 |
| `Hurling_3d/src/game.c` | 3702 | 3593 | −109 |
| Both `game.c` files | 8068 | 7849 | **−219** |

`git diff --numstat` deletes 327 lines from Gaelic `game.c` and 323 from Hurling `game.c` (650 lines of duplicated bodies) and puts 431 lines of calls back. The single copy is `shared/gaa/gaa_kernel.c` (640 lines) plus `gaa_kernel.h` (284).

## Tranches now in `shared/gaa/gaa_kernel.c`

Both games call these. Each function is tested for the Gaelic profile and the Hurling profile in `shared/gaa/tests/gaa_tests.c`.

1. **Restart and kick-out geometry.** `gaa_kickout_origin`, `gaa_kickout_spot`, `gaa_penalty_spot_x` (11 m vs 20 m), `gaa_clearance_push`, `gaa_penalty_keeper_pose` (Gaelic rush 3.2 m and guess scale; Hurling stays on the line), `gaa_penalty_hold_line_x`.
2. **Free and advantage bookkeeping.** `gaa_decide_foul` (keeper downgrade, persistent yellow, black card, large-rectangle penalty, advantage window), `gaa_advantage_tick`, `gaa_cynical_foul`.
3. **Referee, cards, and the sin bin.** `gaa_card_notice`, `gaa_pull_official`, `gaa_referee_step`, `gaa_bench_step`. Signal enum numbers stay in the sport file because Gaelic inserts a two-point signal.
4. **Substitution, stamina, scoring, possession, shootout, clock, fixed step.** `gaa_plan_substitution`, `gaa_pick_tired`, `gaa_stamina_scale`, `gaa_stamina_step`, `gaa_scores_level`, `gaa_extra_time_stamina_floor`, `gaa_possession_tick`, `gaa_shootout_tick`, `gaa_period_seconds`, `gaa_match_minute`, `gaa_sin_bin_real_seconds`, `gaa_sin_bin_match_seconds`, `gaa_drive_fixed_step` (the #822 60 Hz driver). Pitch utilities in the same module: `gaa_clampf`, `gaa_distance_squared`, `gaa_segment_closest_fraction`, `gaa_distance_to_goal`, `gaa_ball_landing`, `gaa_lcg01`, `gaa_goalside_point`.

Gaelic still clears `stumble_time` on a substitution that restores stamina. That write is the sport delta around `gaa_plan_substitution`. Hurling `game_in_small_rectangle` now calls `gaa_in_small_rectangle` instead of a second copy of the 4.5 m × 14 m test.

## Seeded `game_state_hash` (unchanged)

AI-vs-AI, `game_update_two(..., 1/60)`, same setup as `test_gaelic_seeded_ai_match_pacing` (rng 4242) and `test_hurling_seeded_ai_match_pacing` (rng 777).

| Scenario | Hash |
| --- | --- |
| Gaelic throw-in | `4288896777` (`0xffa35f09`) |
| Gaelic 600 ticks | `2347127969` (`0x8be654a1`) |
| Gaelic 28800 ticks | `4058196975` (`0xf1e32bef`), 0-0 goals, 11-7 points, 0-6 wides |
| Hurling throw-in | `2365334968` (`0x8cfc25b8`) |
| Hurling 600 ticks | `1985129806` (`0x7652ad4e`) |
| Hurling 28800 ticks | `549108024` (`0x20bab938`), 0-1 goals, 2-5 points, 0-1 wides |

Fixed-step conformance (30/60/120/uncapped/jitter, 3600 ticks) still agrees with itself: Gaelic `0xba8aa78b`, Hurling `0xc7ad1bb3`.

## Classification of every function (before extraction)

`G` and `H` are line counts of the definition. A blank side means the name exists in only one sport.

### Identical (56)

`ai_move_to` (16/16), `apply_dissent` (11/11), `assist_valid` (8/8), `award_free` (11/11), `award_penalty` (10/10), `ball_landing_position` (14/14), `begin_action` (6/6), `bench_spot` (4/4), `clampf` (6/6), `clear_radius` (25/25), `commit_foul` (49/49), `cpu_release_toward_team` (12/12), `distance_squared` (6/6), `frand01` (6/6), `game_action_contact` (5/5), `game_action_duration` (6/6), `game_auto_substitute_tired` (20/20), `game_carrier_steps` (1/1), `game_distance_to_goal` (4/4), `game_force_foul` (9/9), `game_goal_chance_zone` (4/4), `game_is_level` (5/5), `game_players_on` (6/6), `game_select_nearest_player` (25/25), `game_select_next_player` (11/11), `game_select_player` (7/7), `game_set_action_timing` (6/6), `game_set_teams` (14/14), `game_shootout_advance` (42/42), `game_start_extra_time` (18/18), `game_start_shootout` (15/15), `game_step_fixed` (21/21), `game_step_ring` (4/4), `game_tackle_call` (5/5), `game_total_score` (5/5), `game_update` (4/4), `goal_x_of` (4/4), `in_large_rectangle` (4/4), `is_kick_action` (5/5), `issue_card` (37/37), `kickout_spot` (10/10), `nearest_defender_distance` (13/13), `nearest_player_of` (13/13), `pick_cynical_foul` (5/5), `queue_release` (26/26), `refresh_late_lock` (21/21), `resolve_strike` (16/16), `restart_kick_action` (8/8), `role_speed_scale` (7/7), `segment_closest_fraction` (10/10), `stamina_scale` (5/5), `start_kickout` (7/7), `sync_selected_player` (16/16), `update_advantage` (31/29, same after comments), `update_discipline` (43/43), `update_referee` (43/43).

`ball_landing_position` and `award_penalty` are source-identical and macro-parameterised (ball rest, penalty distance). They now read `GaaSportProfile`.

### Same shape, different constants or a small delta (23)

`ai_free` 0.881, `count_steps` 0.893 (Hurling skips the count while the sliotar is on the hurley), `cpu_kick_in` 0.784, `enforce_penalty_positions` 0.773 (Gaelic keeper rush), `fill_keeper_defence_input` 0.999, `game_build_render_snapshot` 0.986, `game_county_profile` 0.997, `game_role_profile` 0.960, `game_set_tactical_shape` 0.990, `game_state_hash` 0.942, `game_substitute` 0.977 (Gaelic also clears `stumble_time`), `game_update_two` 0.898, `perform_release` 0.862, `place_restart` 0.840, `player_busy` 0.873, `reset_ball` 0.917, `reset_positions` 0.939, `setup_shootout_kick` 0.951 (11 m vs 65 m), `start_solo` 0.937, `step_human_actions` 0.778, `step_human_move` 0.816, `update_actions` 0.892, `update_stamina` 0.862 (Gaelic stumble, give-and-go, shield).

### Sport-specific shared names (13)

`award_mark` 0.638, `game_in_small_rectangle` 0.602 (Hurling had re-inlined the shared rectangle; it now calls `gaa_in_small_rectangle`), `game_init` 0.709, `lift_for` 0.301, `release_ball_team` 0.659, `set_event` 0.415, `shape_kickout` 0.637, `update_ball` 0.588, `update_cpu_carrier_team` 0.205, `update_cpu_players` 0.617, `update_formation` 0.270, `update_support_and_marking` 0.482.

### Gaelic only (19)

`back_pass_foul`, `check_three_v_three`, `enforce_three_v_three_cover`, `foul_on_carrier`, `gaelic_contest_impulse`, `game_apply_canonical_action_timing`, `game_can_cross_half`, `game_measure_spacing`, `game_radar_point`, `game_set_ball_params_from_text`, `game_set_contest_params_from_text`, `game_set_wind`, `game_solo_rhythm_due`, `resolve_player_collisions`, `role_kick_scale`, `separate_contact_pair`, `set_ai_intent`, `smart_kickout_target`, `start_bounce`.

### Hurling only (4)

`attempt_air_or_ground_strike`, `attempt_hook_or_block`, `role_strike_scale`, `smart_puckout_target`.

## Still duplicated on purpose

Identical helpers that still sit in both `game.c` files, and are the next extraction if a later change touches them: `ai_move_to`, `award_free`, `cpu_release_toward_team`, `game_force_foul`, `nearest_player_of`, `nearest_defender_distance`, `queue_release`, `refresh_late_lock`, `resolve_strike`, `sync_selected_player`, and the player-select trio. Moving them means a player-view struct, because `GamePlayer` is not the same type in the two sports. This change does not retune AI or alter a rule.
