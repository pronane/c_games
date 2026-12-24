# Hurling 3D: rules audit against the GAA Official Guide

**Source.** GAA *Official Guide, Part 2* (rules of specification, rules of control and the Playing Rules of Hurling), text effective 10 March 2025, as published by [Galway GAA in February 2026](https://www.galwaygaa.ie/wp-content/uploads/2026/02/Official-Guide-Part-2.pdf). Cross-checked with the [January 2025 edition](https://kilkennygaa.ie/wp-content/uploads/2025/01/Official-Guide-Part-2-27.01.2025.pdf). "S" is a rule of specification, "C" a rule of control; plain numbers are playing rules of hurling.
**Read on:** 24 December 2026, by Claude, from a machine summary of the PDF text rather than a page-by-page read. The wording is paraphrased. Re-check when a new edition appears; Congress changes the rules most springs.
**Code:** `src/game.c`, `src/game.h`, and the hurling profile in `shared/gaa/gaa_kernel.c`. **Tests:** `tests/core_tests.c` unless named.

Gaelic football has its own audit and its own profile. Seven of football's rules had been carried into hurling by mistake; they are marked **corrected** and were put right on 24 December 2026.

## Rules in the game

| Rule | What the guide says | State | Code | Test |
|---|---|---|---|---|
| S1 pitch | 130-145 m by 80-90 m; lines at 13, 20, 45 and 65 m; small rectangle 14 x 4.5 m, large 19 x 13 m; 13 m arc outside the 20 m line | Met (140 x 85). **Corrected:** the 45 m lines were missing | `stadium.c`, `tactical_map.h` | `tactical_map_camera_tests.c`, `gaa_tests.c` |
| S1 goals | 6.5 m wide, crossbar 2.5 m, posts at least 7 m high | **Corrected:** was 6.4 x 2.44 m, which is soccer's height | `GAME_GOAL_WIDTH`, `GAME_CROSSBAR_HEIGHT` | `test_official_guide_numbers` |
| S sliotar | 69-72 mm across, not counting the rim | Met: 73 mm over the rim | `GAME_BALL_REST` | `test_official_guide_numbers` |
| S2.3 substitutes | Five in normal time, in a break in play | **Corrected:** computer teams changed men in open play | `game_auto_substitute_tired` | `test_substitutes_wait_for_a_break` |
| C1.5 blood | A temporary replacement does not count towards the five | Met | `game_substitute` | `test_hurling_substitutions_bench_blood_and_black_card` |
| C3.4 extra time | Two periods of ten minutes | Met | `game_start_extra_time` | `test_hurling_extra_time_and_65m_shootout` |
| 1.3 | Run with the ball balanced on, or hopping on, the hurley | Met, no step limit | `start_solo`, `ball_on_hurley` | `test_solo_balances_ball_on_hurley` |
| 1.4, 4.6 | The ball may be taken into the hand twice: caught and once back from the hurley, or twice from the hurley if it was not caught | Met, and cannot be broken: in the game the ball leaves the hurley only to be passed or struck, so it is in the hand twice at most | `start_solo`, `perform_release` | `test_the_ball_goes_back_to_the_hand_only_to_be_played` |
| 1.6, 4.5 | The hand may not touch the ball on the ground | Met: lifted with the hurley | `GAME_ACT_PICKUP` | `test_home_player_must_foot_lift_a_ground_ball` |
| 1.7, 4.1 | Four steps in the hand | Met: the fifth is a free | `count_steps` | `test_four_step_turnover`, `test_step_ring_and_overcarry` |
| 1.7, 4.2 | A hand pass needs a definite striking action | Met: slapped with the open hand | `GAME_ACT_HANDPASS` | `test-motion-model` |
| 1.9 | Shoulder to shoulder, a foot on the ground | Met; from behind or over the shoulder is a free | `game_tackle_call` | `test_cpu_tackle_from_behind_is_a_free`, `test_over_shoulder_tackle_is_a_free` |
| 2.1 throw-in | Two from each side, one behind the other in their own half; the rest behind the 45 m lines | **Corrected:** was football's one against one | `game_start_half` | `test_hurling_throw_in_early_entry_infringement` |
| 2.2 (a), (b) | A defender's foul inside his 20 m line: penalty or free from the middle of the 20 m line in the large rectangle, otherwise out to the 20 m line opposite the foul | **Corrected:** frees were taken where the foul was | `award_free`, `award_penalty` | `test_defenders_foul_near_goal_comes_out_to_the_twenty` |
| 2.4 (a), 4.17 | 20 m from a free, 13 m from a sideline cut | **Corrected:** was 13 m for both | `game_restart_ring` | `test_everyone_stands_off_a_free` |
| 2.4 (b) | Penalty from the middle of the 20 m line, one man on the goal line | Met | `enforce_penalty_positions` | `test_black_card_denying_goal_chance_gives_penalty` |
| 2.6, 4.28 | Puck-out from the small rectangle, others outside the 20 m line, 13 m before a team-mate plays it | **Corrected:** had to pass the 20 m line, as football's kick-out does | `start_kickout`, `puckout_travel` | `test_puckout_must_go_thirteen_metres` |
| (none) | Hurling has no mark | **Corrected:** a long puck-out caught cleanly gave football's kick-out mark | removed | `test_a_puckout_catch_is_played_on` |
| 2.7 | Defender puts it over the end line: a 65 | Met | `GAME_RESTART_65M` | `test_non_scoring_endline_awards_defender` |
| 2.8 | Sideline cut where it crossed | Met | `GAME_RESTART_SIDELINE` | `test_sideline_out_awards_opponent_kick_in` |
| 3.1, 3.2 | Goal 3, point 1 | Met | `update_ball` | `test_point_scoring`, `test_goal_scoring` |
| 3.1, 4.13 | A man in possession may not score with the hand, a goal or a point | **Corrected:** a hand-passed point counted, and a hand-passed goal was a wide. Now a free out | `GAME_EVENT_HAND_SCORE` | `test_no_score_with_the_hand` |
| 3.4 | A defender who plays it through his own goal gives away the score | **Corrected** for a hand pass | `update_ball` | `test_no_score_with_the_hand` |
| 4.10 | No attacker in the small rectangle before the ball | Met. **Corrected:** the free is where he was, not at 13 m | `square_ball_team` | `test_square_ball_in_small_rectangle` |
| 4.21 | A free is struck: not hopped on the hurley or taken in the hand | **Corrected:** football's tap-and-go was allowed, and the computer took four frees in ten that way | `step_human_actions` | `test_a_free_cannot_be_tapped_and_run` |
| 5.44 | Advantage for up to five seconds | **Corrected:** was 2.5 s | hurling profile | `test_hurling_advantage_play_on_and_callback` |
| 5.45, definition 9 | Black card, ten minutes and a penalty only for denying a goal chance (within the 20 m line and 25 m or more from the sidelines, or in the arc) | **Corrected:** any pull-down or trip was a black card. Elsewhere it is now a caution | `commit_foul` | `test_black_card_sin_bin`, `test_goal_chance_zone` |
| 5 cautions | A second caution is a red card | Met | `issue_card` | `test_yellow_then_black_is_red`, `test_strike_is_a_straight_red` |
| 6.4 | Dissent moves a free 13 m, up to the 20 m line | **Corrected:** was football's 50 m | `apply_dissent` | `test_dissent_moves_free_thirteen_metres` |

## Known differences

| Rule | Guide | Game |
|---|---|---|
| 2.4 (c) | Up to five defenders on the line for a technical free from the middle of the 20 m line | They stand 20 m off, which leaves only the end line |
| 2.6 | Everyone outside the 20 m line at a puck-out | Everyone is kept 17 m from the ball, so a man out by the sideline can be inside the line |
| 4.15, 4.28, 4.29 | A bad puck-out is cancelled and thrown in on the 20 m line | A free to the other side |
| 4.20 to 4.26 | Fouls at frees, cuts and puck-outs: a second attempt, a second touch, time wasting | Cannot be committed: the game takes one stroke |
| 1.10, 4.31, 4.32 | Leaving the pitch for advantage, interfering with the posts | Cannot be committed |
| S2.3 | Three more substitutes in extra time | Five for the whole match |
| 5.44 | Advantage is for aggressive fouls | Played for ordinary frees, not for pull-downs or trips |
| 5 | Three ordinary fouls by one man bring a caution | The game's own reading of persistent fouling |
| 3.5 | How a level match is settled is left to the competition | Five frees each from the 65, then sudden death |

`make test` runs every test named here. The match numbers with these rules are in the pull request that made the change.
