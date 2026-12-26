# Hurling 3D: rules audit against the GAA Official Guide

**Source.** GAA *Official Guide, Part 2* (rules of specification, rules of control and the Playing Rules of Hurling), text effective 10 March 2025, as published by [Galway GAA in February 2026](https://www.galwaygaa.ie/wp-content/uploads/2026/02/Official-Guide-Part-2.pdf). Cross-checked with the [January 2025 edition](https://kilkennygaa.ie/wp-content/uploads/2025/01/Official-Guide-Part-2-27.01.2025.pdf). "S" is a rule of specification, "C" a rule of control; plain numbers are playing rules of hurling.
**2026 changes.** GAA, [*Guidance to Referee's New Hurling Rules 2026*](https://d1cnc2w242mbew.cloudfront.net/f/311724/x/8559f2ddf6/guidance-document-new-hurling-rules.pdf) and [*Hurling - New Rules*](https://www.gaa.ie/api/images/image/upload/prd/ttlaascukdwxoa3i1cq3.pdf), in force from 28 March 2026. They change dissent only.
**Read on:** 24 December 2026, by Claude, rule by rule from the text of the guide itself (rules of specification 1 to 4, control 1, playing rules 1 to 6, and the definitions). An earlier pass the same day used a machine summary and missed the rows marked **second pass**. The wording is paraphrased. Re-check when a new edition appears; Congress changes the rules most springs.
**Code:** `src/game.c`, `src/game.h`, and the hurling profile in `shared/gaa/gaa_kernel.c`. **Tests:** `tests/core_tests.c` unless named.

Gaelic football has its own audit and its own profile. Eight of football's rules had been carried into hurling by mistake; they are marked **corrected** and were put right on 24 December 2026.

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
| 1.7 (a), 4.1 | Nor held in the hand longer than four steps take | **Corrected, second pass:** he could stand holding it for ever. Now a free after 3 s; the guide gives no number of seconds | `GAME_HOLD_SECONDS` | `test_the_ball_cannot_be_held_for_ever` |
| 1.9, 5.13 (a) | The goalkeeper may not be charged in his small rectangle | **Corrected, second pass** | `alongside` | `test_charges_keeper_and_extra_time_subs` |
| 5.11 | A charge into the back or front: a free, and a caution the second time | **Corrected, second pass:** was the third foul of any kind | `commit_foul` | `test_charges_keeper_and_extra_time_subs` |
| C1.3 (iii), definition 24 | The throw-in goes along the ground between the players. Up over their heads is football's | **Corrected, second pass:** it was thrown up | `roll_it_in` | `test_the_throw_in_goes_along_the_ground` |
| 2.1 throw-in | Two from each side, one behind the other in their own half; the rest behind the 45 m lines | **Corrected:** was football's one against one | `game_start_half` | `test_hurling_throw_in_early_entry_infringement` |
| 2.2 (a), (b) | A defender's foul inside his 20 m line: penalty or free from the middle of the 20 m line in the large rectangle, otherwise out to the 20 m line opposite the foul | **Corrected:** frees were taken where the foul was | `award_free`, `award_penalty` | `test_defenders_foul_near_goal_comes_out_to_the_twenty` |
| 2.4 (a), 4.17 | 20 m from a free, 13 m from a sideline cut | **Corrected:** was 13 m for both | `game_restart_ring` | `test_everyone_stands_off_a_free` |
| 2.4 (b) | Penalty from the middle of the 20 m line, one man on the goal line, the rest outside the line and the arc | Met. **Corrected, second pass:** men could stand in the arc | `enforce_penalty_positions` | `test_black_card_denying_goal_chance_gives_penalty` |
| 2.4 (c) | A technical foul by the defence in the large rectangle: up to five of them on the goal line, everybody else outside the 20 m line | **Corrected, second pass** | `clear_the_twenty` | `test_five_on_the_line_for_a_technical_free` |
| 2.6 | Puck-out from the small rectangle, everybody else outside the 20 m line | **Corrected, second pass:** a man out by the sideline could be inside it | `clear_the_twenty` | `test_puckouts_wait_for_the_twenty_to_clear` |
| 2.6, 4.28 | 13 m before a team-mate plays it; if he does, the puck-out is cancelled and the ball thrown in on the 20 m line in front of that goal | **Corrected, second pass:** it was a free, and so was a puck-out that only stopped short, which is no foul | `cancel_puckout`, `throw_in_between` | `test_a_puckout_played_short_is_thrown_in`, `test_puckout_must_go_thirteen_metres` |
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
| 6.4, as changed for 28 March 2026 | Dissent moves a free 30 m, once, no nearer than the 20 m line; more of it is a caution | **Corrected, second pass:** was 13 m, the rule until then | `apply_dissent` | `test_dissent_moves_free_thirty_metres` |
| S2.3 (ii) | Three more substitutes in extra time | **Corrected, second pass:** five for the whole match | `game_start_extra_time` | `test_charges_keeper_and_extra_time_subs` |

## Known differences

| Rule | Guide | Game |
|---|---|---|
| 4.20 to 4.26 | Fouls at frees, cuts and puck-outs: a second attempt, a second touch, time wasting | Cannot be committed: the game takes one stroke |
| 1.10, 4.31, 4.32 | Leaving the pitch for advantage, interfering with the posts | Cannot be committed |
| 5.44 | The referee may play advantage for any aggressive foul | Played for holding, pushing and mistimed tackles, when the man is running clear with nobody within 12 m ahead; otherwise the free is given at once. A pull-down or trip is always whistled |
| 5.45 | A black card can be shown to anybody | A goalkeeper gets a free or penalty against him, not a card: the game has nobody to put in goal |
| 2.2 (c) | A man fouled just after he plays the ball: the free may be taken where the ball landed | Always from where the foul was |
| 2.8 | If both sides put it over the sideline together, a throw-in 13 m in | The last man to touch it always gives away the cut |
| 2.4 (b) (ii) | The penalty taker may bring the ball back 7 m and strike it in the arc | Struck from the 20 m line |
| 2.9, 2.10 | Stoppages for serious injury; the ball hitting the referee | Do not happen in the game |
| 4.30, 5.42 | Both sides foul at once: a throw-in | Fouls are never simultaneous |
| 6.4, 6.7 (2026) | Under-18 dissent is ten minutes in the sin bin; dissent by team officials is a free on the 20 m line | Adult matches only, and there are no team officials |
| 5 | Three ordinary fouls by one man bring a caution | The game's own reading of persistent fouling |
| 3.5 | How a level match is settled is left to the competition | Five frees each from the 65, then sudden death |

`make test` runs every test named here. The match numbers with these rules are in the pull request that made the change.
