# Hurling 3D — Official GAA Rules Audit & Traceability Matrix

**Applicable Competition & Ruleset:** Gaelic Athletic Association (GAA) *Official Guide — Part 2: Playing Rules of Hurling*.
**Authoritative Rules Module:** `Hurling_3d/src/game.c` (`Hurling_3d/src/game.h`) and shared GAA primitives in `shared/gaa/` (`gaa_rules.h`, `gaa_common.{h,c}`).
**Test Suite:** `Hurling_3d/tests/core_tests.c` and `shared/gaa/tests/gaa_tests.c`.

---

## Rule Traceability Matrix

| Rule / Topic | Official GAA Hurling Source | Status | Code Symbol(s) | Test(s) |
|---|---|---|---|---|
| **Pitch dimensions & rectangles** | Rule 1.1 (130–145 m × 80–90 m; 19×13 m large rectangle, 20 m & 65 m lines, 13 m clearance) | Implemented | `GAA_PITCH_LENGTH`, `GAA_PITCH_WIDTH`, `GAA_LARGE_RECT_*`, `GAA_RESTART_LINE`, `GAME_65M_LINE`, `stadium.c` | `test_goal_chance_zone`, `gaa_tests.c` (`test_rectangles_zones_and_tackle`) |
| **Goalposts & sliotar** | Rule 1.2 & 1.3 (6.4 m × 2.44 m crossbar, posts extend upward; 7.3 cm sliotar) | Implemented | `GAME_GOAL_WIDTH`, `GAME_CROSSBAR_HEIGHT`, `GAME_BALL_REST`, `sports_goal_target_gaelic` | `test_hurling_goalpost_and_crossbar_rebound`, `test_hurling_shared_contract_adapter_parity` |
| **Scoring: goal (3) & point (1); no 2-pt arc** | Rule 3.1 (goal = 3 pts, point over bar = 1 pt; no 2-point arc in hurling) | Implemented | `update_ball` (`GAME_EVENT_GOAL`, `GAME_EVENT_POINT`), `gaa_total_score` | `test_point_scoring`, `test_goal_scoring` |
| **Hand-pass cannot score a goal** | Rule 3.1 / 4.2 (hand-pass over bar scores a point, into goal does not score a goal) | Implemented | `update_ball` (handpass goal check) | `test_handpass_cannot_score_a_goal` |
| **Hand carry limit (4 steps) & hurley solo** | Rule 4.1 & 4.2 (max 4 steps in hand; 5th step overcarry; unlimited solo balanced on hurley) | Implemented | `GAA_CARRY_STEPS`, `count_steps`, `gaa_count_steps`, `ball_on_hurley`, `start_solo`, `GAME_EVENT_FOUR_STEPS` | `test_four_step_turnover`, `test_solo_balances_ball_on_hurley`, `test_step_ring_and_overcarry`, `test_solo_resets_the_hand_carry_count` |
| **Hurley lift (no direct hand pickup off ground)** | Rule 4.2 (sliotar on the ground may be lifted with the hurley, not picked directly by hand) | Implemented | `GAME_ACT_PICKUP`, `begin_action` | `test_home_player_must_foot_lift_a_ground_ball`, `test_home_ai_performs_ground_foot_pickup` |
| **Tackle legality & hurley challenge** | Rule 4.3 & 5.x (shoulder/side-to-side legal; behind or over-shoulder illegal) | Implemented | `game_tackle_call`, `gaa_tackle_call`, `GAME_EVENT_TACKLE_BEHIND`, `GAME_EVENT_TACKLE_SHOULDER` | `test_tackle_wins_possession`, `test_cpu_tackle_from_behind_is_a_free`, `test_over_shoulder_tackle_is_a_free` |
| **Puck-out & puck-out mark** | Rule 2.7 & 2.12 (from 20 m line, must clear 20 m line before teammate touches; clean catch eligible for mark) | Implemented | `start_kickout`, `update_ball` (`GAME_EVENT_KICKOUT_SHORT`, `GAME_EVENT_KICKOUT_TOUCHED`, `GAME_EVENT_KICKOUT_MARK`) | `test_puckout_must_cross_the_twenty_metre_line`, `test_puckout_stopping_inside_twenty_metres_awards_a_free`, `test_only_puckout_team_can_take_a_long_puckout_mark` |
| **Restarts (65 m free, sideline cut, 20 m penalty, 50 m dissent)** | Rules 2.3, 2.4, 2.5, 6.4 | Implemented | `GAME_RESTART_65M`, `GAME_RESTART_SIDELINE`, `GAME_PENALTY_SPOT` (20 m), `apply_dissent`, `gaa_dissent_advance_x` | `test_sideline_out_awards_opponent_kick_in`, `test_opponent_kick_in_awarded_to_home_team`, `test_non_scoring_endline_awards_defender`, `test_dissent_moves_free_fifty_metres` |
| **Cards, sin bin & penalty** | Rules 5.x (yellow caution; black 10 min sin bin; 2nd yellow/black = red; cynical foul in goal-chance zone = black + 20 m penalty) | Implemented | `issue_card`, `gaa_apply_card_state`, `gaa_goal_chance_zone`, `commit_foul` | `test_strike_is_a_straight_red`, `test_black_card_sin_bin`, `test_black_card_denying_goal_chance_gives_penalty`, `test_yellow_then_black_is_red`, `test_goal_chance_zone` |
| **Goalkeeper saves & post/crossbar rebounds** | `shared/sports_core` (`gaelic_keeper.c`, `goal_defence.c`) | Implemented | `GAME_EVENT_KEEPER_SAVE`, `GAME_EVENT_POST_HIT` | `test_hurling_keeper_open_play_save_and_rebound`, `test_hurling_goalpost_and_crossbar_rebound` |
| **Small rectangle (4.5 m × 14 m) square ball** | Rule 4.18 (attacker already inside small rectangle before open-play sliotar enters cannot play/catch it) | Implemented | `game_in_small_rectangle`, `gaa_in_small_rectangle`, `square_ball_team`, `GAME_EVENT_SQUARE_BALL` | `test_square_ball_in_small_rectangle`, `gaa_tests.c` |
| **Referee advantage window & call-back** | Rules 6.2 / 6.3 (2.5 s play-on window after technical foul; call-back free if no ≥8 m gain or turnover) | Implemented | `advantage_enabled`, `update_advantage`, `GAME_EVENT_ADVANTAGE`, `GAME_EVENT_ADVANTAGE_CALLBACK` | `test_hurling_advantage_play_on_and_callback` |
| **Substitutions, extra time & 65 m point attempt** | Rules 1.2, 3.3, 6.1 | Intentionally simplified (fixed 15-a-side squads, continuous clock, no extra time) | `game_init`, `main.c` | — |
