# Gaelic Football 3D — Official GAA Rules Audit & Traceability Matrix

**Applicable Competition & Ruleset:** Gaelic Athletic Association (GAA) *Official Guide — Part 2: Playing Rules of Football* (2025/2026 Football Review Committee [FRC] Playing Rules Amendments, effective 2025 season onward).
**Authoritative Rules Module:** `Gaelic_Football_3d/src/game.c` (`Gaelic_Football_3d/src/game.h`).
**Test Suite:** `Gaelic_Football_3d/tests/core_tests.c`.

---

## Checked against the March 2026 Official Guide (24 Dec 2026)

The trial rules of 2025 became permanent at Special Congress in October 2025, with changes, and are in force from
1 January 2026. Source: [GAA Official Guide Part 2, March 2026](https://gaelicbreizh.bzh/site2024/wp-content/uploads/2026/09/GAA-Official-Guide-Part-2-Mars-2026.pdf).
It was read through a text extract, so check the wording before leaning on a fine point.
Where this section and the older notes below differ, this section is right.

`make rules-probe` is a second referee. It plays whole AI matches, keeps its own count of twenty rules and fails if
one is broken without a whistle. `test_rules_2026` in `tests/core_tests.c` checks the changes one at a time.

| Rule | What the game did | What it does now |
|---|---|---|
| 2.1 Throw-in | Two from each side in the middle | One each; the second men on opposite sidelines, swapping at half-time |
| 2.2 (i), (ii) Free near your own goal | At the spot, even 3 m out; a double bounce in the large rectangle was a penalty | Technical foul: penalty in the small rectangle, centre of the 13 m line in the large one, 13 m line opposite if wide of it |
| 2.3 Substitutes | Five in all | Five, and three more in extra time |
| 2.4 Penalty | Men could stand 10 m from the ball in front of the arc | Outside the 20 m line and 13 m from the ball |
| 2.8 The 45 | Kicked from the hands | Off the ground |
| 2.14, 4.35, 4.36 Men in each half | Three outfield players each way, to the centimetre | Four back, the goalkeeper counting if he is there, and three up. 4 m of leeway at halfway off the ball. Caught carrying it over: free where he crossed |
| 3.1 Two points | Lost on any touch, off the post, and from a mark | Lost only if a team-mate touches it, or from a 45 |
| 4.9 Square ball | Judged when the ball arrived; never at a set play; free on the 13 m line | Open play: in there before the last play of the ball. Set play: in there before the ball. Free where the foul was |
| 4.13 Goal from the hand | A hand-pass into the net counted | No goal, free out. Over the bar is still a point |
| 4.15 Penalty goalkeeper | Could come 3.2 m off his line before the kick | Stays on it, moving along it if he likes |
| 4.16 Fifteen seconds over a mark | Nothing happened | Free to the other side |
| 4.21 Taker plays it again | Could, once 3.5 m away | Not until somebody else has touched it |
| 1.2, 4.5 Hands on a ball on the ground (28 Dec) | Never called. Men fighting for it were drawn with their hands on it | A man bends over it with his back to them and lifts it with his toe. A hand on it is a free to the other side, a penalty against a defender in his own small rectangle. Only a goalkeeper in his own small rectangle may use his hands |
| 1.2 A bouncing ball (28 Dec) | Left until it settled, if it was low or came from a kick-out | Taken straight into the hands once it is up off the grass (25 cm). Lying or rolling, the boot lifts it: bent over it, or chipped up on the run |
| 5.5, 5.8 The man bent over the ball (28 Dec) | Nothing was called | Pushed, or held with the arms, by the man at his back: his free |
| 4.1 Surrounded (28 Dec) | A free with no reason given | If they are all round him and he hangs on to it, "Surrounded, and held it too long", free against him |
| 3.2 Goal struck in the air by hand (28 Dec) | Could not happen | Counts, with an open palm or a fist, if he never held the ball. 4.13 still stops a goal from the hand by a man who had it |
| End of a half | On the clock, even with the ball in the air | A kick in the air counts, and a free in range, 45 or penalty already given is taken |

**One rule is the owner's (24 Dec 2026).** For a kick-out everybody but the kicker is outside the 20 m line and its arc. The
guide only asks for 13 m from the ball, so this is stricter and never breaks it.

**Already right:** four steps, one bounce between solos, 13 m at frees and kick-outs, the kick-out from the 20 m line and past
the arc, sideline kicks from outside the line, both marks, the goalkeeper's back-pass, 50 m for dissent, the cards and the
sin bin, extra time and penalties.

**A man who goes down with it (1.2 (ii), 4.4).** He has it in his arms, off the grass, so the others may tackle him for it. The
guide also lets him knock it away with his hand on the ground, and even score by it. He can be whistled for lying on it.

**How 1.2 is held to.** `rules_probe` fails if anybody has the ball in his hands off the grass without lifting it with his boot,
and checks each whistle for it. `test_hand_on_the_ball_on_the_ground` covers the exceptions and the penalty.
`tests/ground_ball_hands_tests.py` checks what is drawn. The text was read from the
[March 2026 guide](https://www.gaa.ie/api/images/image/upload/t_q-best/prd/mkzhseqbcupyo3wjub3j.pdf) on 28 Dec 2026.

**Not in the game:** captain-only talk to the referee and offences by team officials (nobody speaks to him); throwing the ball,
wasting time and moving the ball at a free, because no player can do them; choosing to bring a
50 m or 2.14 free back outside the arc for two points; Rule 2.2 (iii), a free from where the ball lands when a man is
fouled after playing it away. Halves are 5 minutes of play by default, shown as 35.

---

## Discrepancies Identified & Resolved (#304)

1. **Carry step limit (`GAME_CARRY_STEPS`)**:
   - *Prior mismatch:* `README.md` stated 5 steps (6th step overcarry) in two sections while `README.md` (`T` control) and `GAME_EVENT_FOUR_STEPS` referenced 4 steps.
   - *Official GAA Rule 4.1:* A player may carry the ball in the hand(s) for a maximum of **4 consecutive steps**; taking a **5th step** without a solo or legal bounce is overcarrying.
   - *Resolution:* `GAME_CARRY_STEPS` set to `4`; step ring transitions green (1–2), orange (3), red (4), and 5th step awards `GAME_EVENT_FOUR_STEPS`. `README.md`, `main.c`, and `test_step_ring_and_overcarry` updated to match.
2. **Advanced Mark boundary (FRC 2025 Rule 2.12(ii))**:
   - *Prior mismatch:* `README.md` line 39 said "inside the 45" while `README.md` line 249 said "inside the 20 m line", and `game.c` checked `<= 45.0f`.
   - *Official FRC 2025 Rule 2.12(ii):* An Advanced Mark is awarded for a clean catch **inside the opponent's 20 m line** (`<= GAME_KICKOUT_LINE`) from a kick of at least 20 m delivered from on or outside the opponent's 45 m line.
   - *Resolution:* Updated `update_ball` (`fabsf(c->x - gx) <= GAME_KICKOUT_LINE`), `README.md`, `main.c` commentary, and `test_advanced_mark_requires_inside_20m`.
3. **Two-point scoring arc & goalpost height (`Rule 3.1`, FRC 2025)**:
   - *Prior defects:* (a) `update_ball` capped crossing height at `15.0f`, treating high points over the bar as wides; (b) `GAME_EVENT_BREAKING_BALL` did not clear `kick_clean`, allowing mid-flight deflections to remain 2-point eligible; (c) kicks taken directly from a mark did not set `kick_no_two`.
   - *Resolution:* Removed the 15 m vertical cap (goalposts extend indefinitely upward per Rule 3.1), cleared `kick_clean = 0` on `GAME_EVENT_BREAKING_BALL`, and set `kick_no_two = 1` on `GAME_RESTART_FORTY_FIVE` and mark kicks. Added `test_two_point_arc_boundary_and_deflection` and `test_high_point_above_15m_scores_point_not_wide`.
4. **Square ball (`Rule 4.18`)**:
   - *Prior status:* Absent in `game.c`.
   - *Official GAA Rule 4.18:* Small rectangle is `14.0 m x 4.5 m`. An attacking non-carrier standing inside the opponent's small rectangle when an open-play ball enters may not play the ball (`GAME_EVENT_SQUARE_BALL`, free out from 13 m line).
   - *Resolution:* Added `GAME_SMALL_RECT_DEPTH` (`4.5f`), `GAME_SMALL_RECT_HALF` (`7.0f`), `game_in_small_rectangle()`, `GAME_EVENT_SQUARE_BALL`, and `test_square_ball_in_small_rectangle`.

---

## Rule Traceability Matrix

| Rule / Topic | Official GAA Source & Article | Status | Code Symbol(s) | Test(s) |
|---|---|---|---|---|
| **Pitch dimensions & rectangles** | Rule 1.1 (130–145 m × 80–90 m; 14×4.5 m small, 19×13 m large, 40 m arc) | Implemented | `GAME_PITCH_LENGTH`, `GAME_PITCH_WIDTH`, `GAME_SMALL_RECT_*`, `GAME_LARGE_RECT_*`, `GAME_SCORING_ARC` | `test_goal_chance_zone`, `test_square_ball_in_small_rectangle` |
| **Scoring: goal, point, 2-pointer & fisted point** | Rule 3.1 & FRC 2025 (3 pts goal, 1 pt over bar including fisted/deflected/45 efforts, 2 pts direct clean kick from on/outside 40 m arc; posts extend infinitely up) | Implemented | `update_ball` (`GAME_EVENT_GOAL`, `GAME_EVENT_POINT`, `GAME_EVENT_TWO_POINT`, `kick_clean`, `kick_no_two`) | `test_point_scoring`, `test_goal_scoring`, `test_two_point_arc_boundary_and_deflection`, `test_high_point_above_15m_scores_point_not_wide`, `test_human_fisted_point_and_defender_recovery`, `test_gaelic_rules_boundary_edge_cases` |
| **Carrying, solo, bounce** | Rule 4.1 (max 4 consecutive steps; 5th step overcarry; no consecutive bounces; foot pickup off ground) | Implemented | `GAME_CARRY_STEPS`, `count_steps`, `start_solo`, `start_bounce`, `GAME_EVENT_FOUR_STEPS`, `GAME_EVENT_ILLEGAL_BOUNCE` | `test_four_step_turnover`, `test_step_ring_and_overcarry`, `test_solo_allows_next_bounce`, `test_consecutive_bounce_is_foul`, `test_home_player_must_foot_lift_a_ground_ball` |
| **Tackle legality & advantage** | Rule 4.3, 5.x & Advantage (shoulder/side-to-side legal; behind/over-shoulder foul free; advantage play-on window with referee callback) | Implemented | `game_tackle_call`, `foul_on_carrier`, `GAME_ADVANTAGE_WINDOW`, `GAME_EVENT_TACKLE_BEHIND`, `GAME_EVENT_TACKLE_SHOULDER`, `GAME_EVENT_ADVANTAGE`, `GAME_EVENT_ADVANTAGE_CALLBACK` | `test_tackle_wins_possession`, `test_cpu_tackle_from_behind_is_a_free`, `test_over_shoulder_tackle_is_a_free`, `test_advantage_play_on_and_callback` |
| **Square ball** | Rule 4.18 (attacker in small rectangle before open-play ball enters) | Implemented | `game_in_small_rectangle`, `square_ball_team`, `GAME_EVENT_SQUARE_BALL` | `test_square_ball_in_small_rectangle` |
| **Advanced mark** | FRC 2025 Rule 2.12(ii) (clean catch inside 20 m line from >= 20 m kick from >= 45 m; 15 s clock, play on allowed) | Implemented | `update_ball`, `award_mark`, `GAME_EVENT_ADVANCED_MARK` | `test_advanced_mark`, `test_advanced_mark_requires_inside_20m`, `test_gaelic_rules_boundary_edge_cases` |
| **Kick-out & kick-out mark** | FRC 2025 Rule 2.7 & 2.12(i) (from 20 m line; must clear 40 m arc; 13 m opponent clearance; mark >= 45 m) | Implemented | `start_kickout`, `update_ball` (`GAME_EVENT_KICKOUT_SHORT`, `GAME_EVENT_KICKOUT_TOUCHED`, `GAME_EVENT_KICKOUT_MARK`) | `test_tactical_kickout_clears_arc_and_press`, `test_kickout_plan_moves_a_teammate` |
| **3v3 half-field rule** | FRC 2025 (at least 3 outfield players in each half at all times) | Implemented | `game_can_cross_half`, `check_three_v_three`, `GAME_EVENT_THREE_V_THREE` | `test_tactical_ai_shape_and_support`, `test_gaelic_rules_boundary_edge_cases` |
| **Goalkeeper back-pass** | FRC 2025 Rule 1.10 (keeper may not receive teammate pass in own half outside simultaneous large rectangle) | Implemented | `back_pass_foul`, `GAME_EVENT_BACK_PASS` | `test_back_pass_to_keeper_is_a_free` |
| **Restarts (45, sideline, Solo & Go, 50 m dissent)** | Rules 2.3, 2.4, 6.4 & FRC 2025 (45 scores 1 pt; Solo & Go except inside opp 20 m; dissent +50 m to 13 m line) | Implemented | `place_restart`, `apply_dissent`, `GAME_EVENT_FORTY_FIVE`, `GAME_EVENT_SIDELINE`, `GAME_EVENT_SOLO_AND_GO`, `GAME_EVENT_DISSENT` | `test_dissent_moves_free_fifty_metres`, `test_gaelic_rules_boundary_edge_cases` |
| **Cards, sin bin & penalty** | Rules 5.19, 5.24, 5.41 (yellow caution; black 10 min sin bin; 2nd yellow/black = red; cynical foul in goal-chance zone = black + 11 m penalty) | Implemented | `issue_card`, `commit_foul`, `game_goal_chance_zone`, `update_discipline`, `enforce_penalty_positions` | `test_strike_is_a_straight_red`, `test_black_card_sin_bin`, `test_black_card_denying_goal_chance_gives_penalty`, `test_yellow_then_black_is_red`, `test_goal_chance_zone` |
| **Throw-in** | FRC 2025 Rule 2.1 (1v1/2v2 midfielders at centre, other players outside 45 m lines; early-entry infringement awards free) | Implemented | `game_start_half`, `throw_in_enforce`, `throw_in_active`, `GAME_EVENT_THROW_IN_FOUL` | `test_initial_state`, `test_gaelic_throw_in_early_entry_infringement` |
| **5-sub bench, blood & black-card subs** | Rules 1.2 / 5.x (5 tactical subs, temporary blood/concussion replacement, permanent replacement of sin-binned player) | Implemented | `GAME_MAX_SUBS`, `game_substitute`, `game_auto_substitute_tired`, `GAME_EVENT_SUBSTITUTION`, `GAME_EVENT_BLOOD_SUB` | `test_gaelic_substitutions_bench_blood_and_black_card` |
| **Extra time (2×10 min) & 11 m shootout** | Rules 3.3 / 6.1 (2×10 min extra time when level after 70 min; 11 m penalty shootout + sudden death) | Implemented | `extra_time_enabled`, `game_start_extra_time`, `game_start_shootout`, `game_shootout_advance`, `GAME_EVENT_EXTRA_TIME`, `GAME_EVENT_SHOOTOUT` | `test_gaelic_extra_time_and_11m_shootout` |

---

## Accepted Simplifications & Doc Sync (#699)

- **No Hawk-Eye / TMO overlay:** goal/point line crossings are resolved deterministically by `update_ball` against `GAME_PITCH_LENGTH`, `GAME_GOAL_WIDTH`, and `GAME_CROSSBAR_HEIGHT`.
- **45 m / sideline 2-point exclusion:** `kick_no_two = 1` prevents 2-point scoring from a `45` or mark restart per Rule 3.1; fisted points (`kick_clean = 0`) and deflected kicks also score 1 point regardless of distance.
- **`README.md` sync:** Updated `Gaelic_Football_3d/README.md` to link this audit and remove the stale note claiming throw-in early-entry offences and extra time were absent.
