#include "game.h"
#include "pass_choice.h"
#include "gaa_kernel.h"
#include "shared_adapter.h"
#include "motion_bridge.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

static void test_initial_state(void)
{
    GameState game;
    game_init(&game);
    assert(game.has_ball);
    assert(game.goals == 0);
    assert(game.points == 0);
    assert(game.home_team != game.away_team);
    assert(game.ball_team == 0);
    assert(game.ball_player == game.selected_player);
    assert(game.players[0][0].x != game.players[0][14].x);
    assert(GAME_PITCH_LENGTH == 140.0f);
    assert(GAME_PITCH_WIDTH == 85.0f);
}

static void test_point_scoring(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.has_ball = 0;
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 0.1f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 3.0f;
    game.ball.velocity_x = 5.0f;
    game.ball.in_flight = 1;
    game.last_release_action = GAME_ACT_HANDPASS;

    game_update(&game, input, 0.05f);

    assert(game.points == 1);
    assert(game.goals == 0);
    assert(game.event == GAME_EVENT_POINT);
}

static void test_goal_scoring(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.has_ball = 0;
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 0.1f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 1.0f;
    game.ball.velocity_x = 5.0f;
    game.ball.in_flight = 1;

    game_update(&game, input, 0.05f);

    assert(game.goals == 1);
    assert(game.points == 0);
    assert(game.event == GAME_EVENT_GOAL);
}

/* Rules 3.1 and 4.13: a man in possession may not score with the hand, over the bar or under it. */
static void test_no_score_with_the_hand(void)
{
    int over;
    for (over = 0; over < 2; over++) {
        GameState game;
        GameInput input = {0};
        game_init(&game);
        game.has_ball = 0;
        game.ball_team = -1;
        game.ball_player = -1;
        game.players[0][11].x = GAME_PITCH_LENGTH - 9.0f;
        game.players[0][11].z = GAME_PITCH_WIDTH * 0.5f + 3.0f;
        game.ball.x = GAME_PITCH_LENGTH - 0.1f;
        game.ball.z = GAME_PITCH_WIDTH * 0.5f;
        game.ball.height = over ? GAME_CROSSBAR_HEIGHT + 0.6f : 1.0f;
        game.ball.velocity_x = 5.0f;
        game.ball.in_flight = 1;
        game.last_release_team = 0;
        game.last_release_player = 11;
        game.last_release_action = GAME_ACT_HANDPASS;

        game_update(&game, input, 0.05f);

        assert(game.goals == 0 && game.points == 0);
        assert(game.event == GAME_EVENT_HAND_SCORE);
        assert(game.restart_type == GAME_RESTART_FREE && game.ball_team == 1);
        assert(fabsf(game.ball.x - (GAME_PITCH_LENGTH - 9.0f)) < 1.0f);        /* where it was struck */
    }
    {   /* Rule 3.4: a defender who hand-passes it through his own goal gives away the score */
        GameState game;
        GameInput input = {0};
        game_init(&game);
        game.ball_team = game.ball_player = -1;
        game.ball.x = GAME_PITCH_LENGTH - 0.1f;
        game.ball.z = GAME_PITCH_WIDTH * 0.5f;
        game.ball.height = 1.0f;
        game.ball.velocity_x = 5.0f;
        game.ball.in_flight = 1;
        game.last_release_team = 1;
        game.last_release_player = 3;
        game.last_release_action = GAME_ACT_HANDPASS;
        game_update(&game, input, 0.05f);
        assert(game.goals == 1 && game.event == GAME_EVENT_GOAL);
    }
}

/* Official Guide Part 2, hurling: the distances and sizes the engine plays to. */
static void test_official_guide_numbers(void)
{
    const GaaSportProfile *p = gaa_profile_hurling();
    assert(GAME_GOAL_WIDTH == 6.5f && GAME_CROSSBAR_HEIGHT == 2.5f);        /* specification 1 */
    assert(p->goal_width == GAME_GOAL_WIDTH && p->crossbar_height == GAME_CROSSBAR_HEIGHT);
    assert(GAME_BALL_REST * 2.0f >= 0.069f && GAME_BALL_REST * 2.0f <= 0.0745f);        /* 69-72 mm and the rim */
    assert(GAME_PENALTY_SPOT == 20.0f);                                     /* 2.4 (b) */
    assert(GAME_FREE_RADIUS == 20.0f && GAME_KICKOUT_ARC_RADIUS == 13.0f);  /* 2.4 (a), 4.17 */
    assert(GAME_PUCKOUT_TRAVEL == 13.0f);                                   /* 2.6, 4.28 */
    assert(GAME_PUCKOUT_SPOT < GAA_SMALL_RECT_DEPTH);                       /* 2.6 */
    assert(GAME_DISSENT_ADVANCE == 30.0f && p->dissent_metres == 30.0f);    /* 6.4, as changed for 28 March 2026 */
    assert(p->advantage_window == 5.0f);                                    /* 5.44 */
    assert(GAME_CARRY_STEPS == 4 && GAME_MAX_SUBS == 5);                    /* 1.7; control 2.4 */
    assert(p->sin_bin_match_seconds == 600.0f);                             /* 5.45 */
}

/* Rule 2.4 (a): 20 m from a free and a 65, 13 m from a sideline cut (2.8). */
static void test_everyone_stands_off_a_free(void)
{
    static const struct { int type; float ring; } CASE[] = {
        { GAME_RESTART_FREE, 20.0f }, { GAME_RESTART_65M, 20.0f }, { GAME_RESTART_SIDELINE, 13.0f } };
    int c, t, p;
    for (c = 0; c < 3; c++) {
        GameState game;
        GameInput input = {0};
        game_init(&game);
        game.ball_team = 0; game.ball_player = 9;
        game.ball.x = 70.0f; game.ball.z = 40.0f;
        game.players[0][9].x = 70.0f; game.players[0][9].z = 40.0f;
        for (p = 1; p < GAME_TEAM_SIZE; p++) { game.players[1][p].x = 66.0f + (float)p; game.players[1][p].z = 45.0f; }
        game.restart_pending = 1;
        game.restart_type = CASE[c].type;
        game_update(&game, input, 1.0f / 60.0f);
        assert(game_restart_ring(&game) == CASE[c].ring);
        for (t = 0; t < 2; t++) for (p = 0; p < GAME_TEAM_SIZE; p++) {
            float dx = game.players[t][p].x - game.ball.x, dz = game.players[t][p].z - game.ball.z;
            if (t == game.ball_team && p == game.ball_player) continue;
            assert(sqrtf(dx * dx + dz * dz) >= CASE[c].ring - 0.05f);
        }
    }
}

/* Rule 2.2 (a) and (b): a defender's foul inside his own 20 m line comes out to that line. */
static void test_defenders_foul_near_goal_comes_out_to_the_twenty(void)
{
    GameState game;
    game_init(&game);
    game.players[0][3].x = 15.0f; game.players[0][3].z = 20.0f;             /* outside the large rectangle */
    game.players[1][12].x = 15.0f; game.players[1][12].z = 20.0f;
    game.ball_team = 1; game.ball_player = 12;
    game.ball.x = 15.0f; game.ball.z = 20.0f;
    game_force_foul(&game, 0, 3, GAME_FOUL_TECHNICAL);
    assert(game.restart_type == GAME_RESTART_FREE && game.ball_team == 1);
    assert(fabsf(game.ball.x - 20.0f) < 0.01f && fabsf(game.ball.z - game.players[1][12].z) < 6.0f);
}

/* Rule 4.21: a free is struck. A human's "play on" tap leaves it where it is. */
static void test_a_free_cannot_be_tapped_and_run(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.ball_team = 0; game.ball_player = game.selected_player;
    game.ball.x = game.players[0][game.selected_player].x = 60.0f;
    game.ball.z = game.players[0][game.selected_player].z = 40.0f;
    game.restart_pending = 1;
    game.restart_type = GAME_RESTART_FREE;
    input.solo = 1;
    game_update(&game, input, 1.0f / 60.0f);
    assert(game.restart_pending && game.restart_type == GAME_RESTART_FREE);
    assert(!game.ball_on_hurley);
}

static void test_four_step_turnover(void)
{
    GameState game;
    GameInput input = {0};
    int i;
    game_init(&game);
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[1][i].x = GAME_PITCH_LENGTH - 5.0f;
        game.players[1][i].z = GAME_PITCH_WIDTH - 5.0f;
    }
    input.move_x = 1.0f;

    for (i = 0; i < 40 && game.fouls == 0; i++) game_update(&game, input, 0.1f);

    /* Hurling overcarrying gives a free to the opposition. */
    assert(!game.has_ball);
    assert(game.fouls == 1);
    assert(game.event == GAME_EVENT_FOUR_STEPS);
    assert(game.ball_team == 1 && game.restart_pending);
}

static void test_player_movement_anim_state(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    input.move_x = 1.0f;

    game_update(&game, input, 0.05f);
    assert(game.players[0][game.selected_player].movement == 1.0f);

    input.move_x = 0.0f;
    game_update(&game, input, 0.05f);
    assert(game.players[0][game.selected_player].movement < 1.0f);
}

static void test_solo_balances_ball_on_hurley(void)
{
    GameState game;
    GameInput input = {0};
    int frame;
    game_init(&game);
    input.solo = 1;
    game_update(&game, input, 0.05f);
    assert(game.ball_on_hurley);
    assert(game.event == GAME_EVENT_SOLOED);

    input.solo = 0;
    input.move_x = 1.0f;
    for (frame = 0; frame < 20; frame++)
        game_update(&game, input, 0.05f);
    assert(game.ball_on_hurley);
    assert(game.steps_carried == 0);
    assert(game.has_ball);
}

static void test_team_and_player_selection(void)
{
    GameState game;
    game_init(&game);
    game_set_teams(&game, 2, 3, 4);

    assert(game.home_team == 2);
    assert(game.away_team == 3);
    assert(game.selected_player == 4);
    assert(game.ball_player == 4);

    game_select_next_player(&game, 1);
    assert(game.selected_player == 5);
    game_select_next_player(&game, -1);
    assert(game.selected_player == 4);
}

static void test_nearest_player_selection_tracks_the_ball(void)
{
    GameState game;
    game_init(&game);
    game.ball.x = game.players[0][4].x;
    game.ball.z = game.players[0][4].z;

    game_select_nearest_player(&game);

    assert(game.selected_player == 4);
}

static void test_opponent_can_pick_up_a_loose_ball(void)
{
    GameState game;
    GameInput input = {0};
    int opponent_player = 14;
    int frame;
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = game.players[1][opponent_player].x;
    game.ball.z = game.players[1][opponent_player].z;
    game.ball.height = GAME_BALL_REST;
    game.ball.in_flight = 0;
    game.pickup_delay = 0.0f;

    game_update(&game, input, 0.01f);
    assert(game.ball_team == -1);
    assert(game.pickup_team == 1);

    for (frame = 0; frame < 5; frame++)
        game_update(&game, input, 0.1f);
    assert(game.ball_team == 1);
    assert(game.ball_player == opponent_player);
    assert(game.event == GAME_EVENT_PICKUP);
}

static void test_home_player_must_foot_lift_a_ground_ball(void)
{
    GameState game;
    GameInput input = {0};
    int player;
    int frame;
    game_init(&game);
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (player != game.selected_player) {
            game.players[0][player].x = 5.0f;
            game.players[0][player].z = 80.0f;
        }
        game.players[1][player].x = 135.0f;
        game.players[1][player].z = 80.0f;
    }
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = game.players[0][game.selected_player].x;
    game.ball.z = game.players[0][game.selected_player].z;
    game.ball.height = GAME_BALL_REST;
    game.ball.in_flight = 0;
    game.has_ball = 0;

    game_update(&game, input, 0.05f);
    assert(game.ball_team == -1);
    assert(game.pickup_team == -1);

    input.pickup = 1;
    game_update(&game, input, 0.05f);
    assert(game.ball_team == -1);
    assert(game.pickup_team == 0);
    assert(game.pickup_player == game.selected_player);
    assert(game.ball.height >= GAME_BALL_REST && game.ball.height < 1.05f);

    input.pickup = 0;
    for (frame = 0; frame < 5; frame++)
        game_update(&game, input, 0.1f);
    assert(game.ball_team == 0);
    assert(game.ball_player == game.selected_player);
    assert(game.has_ball);
    assert(game.event == GAME_EVENT_PICKUP);
}

static void test_home_ai_performs_ground_foot_pickup(void)
{
    GameState game;
    GameInput input = {0};
    int player;
    game_init(&game);
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        game.players[0][player].x = 5.0f + (float)player * 4.0f;
        game.players[0][player].z = 80.0f;
        game.players[1][player].x = 135.0f;
        game.players[1][player].z = 80.0f;
    }
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = game.players[0][3].x;
    game.ball.z = game.players[0][3].z;
    game.ball.height = GAME_BALL_REST;
    game.ball.in_flight = 0;
    game.has_ball = 0;

    game_update(&game, input, 0.05f);
    assert(game.pickup_team == 0);
    assert(game.pickup_player == 3);
    assert(game.ball_team == -1);
}

static void test_high_field_catches_a_high_ball(void)
{
    GameState game;
    GameInput input = {0};
    GamePlayer *selected;
    game_init(&game);
    selected = &game.players[0][game.selected_player];
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = selected->x - 1.0f;
    game.ball.z = selected->z;
    game.ball.height = 2.0f;
    game.ball.velocity_x = 10.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;
    input.high_field = 1;

    game_update(&game, input, 0.05f);

    assert(game.ball_team == 0);
    assert(game.ball_player == game.selected_player);
    assert(!game.ball.in_flight);
    assert(game.event == GAME_EVENT_HIGH_FIELD);
}

static void test_cpu_opponent_jumps_for_a_high_ball(void)
{
    GameState game;
    GameInput input = {0};
    int opponent = 14;
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = game.players[1][opponent].x;
    game.ball.z = game.players[1][opponent].z;
    game.ball.height = 2.0f;
    game.ball.velocity_x = 0.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;

    game_update(&game, input, 0.05f);

    assert(game.ball_team == 1);
    assert(game.ball_player == opponent);
    assert(game.event == GAME_EVENT_HIGH_FIELD);
}

static void test_cpu_carrier_looks_for_forward_pass_under_pressure(void)
{
    GameState game;
    GameInput input = {0};
    int i;
    int carrier = 10;
    int receiver = 9;
    game_init(&game);
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[0][i].x = 130.0f;
        game.players[0][i].z = 80.0f;
        game.players[1][i].x = 115.0f;
        game.players[1][i].z = 78.0f;
    }
    game.players[1][carrier].x = 80.0f;
    game.players[1][carrier].z = 42.5f;
    game.players[1][receiver].x = 72.0f;
    game.players[1][receiver].z = 42.5f;
    game.players[0][0].x = 81.0f;
    game.players[0][0].z = 42.5f;
    game.ball_team = 1;
    game.ball_player = carrier;
    game.ball.x = game.players[1][carrier].x;
    game.ball.z = game.players[1][carrier].z;
    game.has_ball = 0;

    /* the CPU now takes a short decision time before releasing */
    { int k; for (k = 0; k < 20 && game.ball_team == 1; k++) game_update(&game, input, 0.05f); }

    assert(game.ball_team == -1);
    assert(game.ball.in_flight);
    assert(game.event == GAME_EVENT_HANDPASSED ||
           game.event == GAME_EVENT_KICKED);
    assert(game.last_touch_team == 1);
}

static void test_cpu_takes_goal_opportunity(void)
{
    GameState game;
    GameInput input = {0};
    int carrier = 10;
    int frame;
    game_init(&game);
    for (frame = 0; frame < GAME_TEAM_SIZE; frame++) {
        game.players[0][frame].x = 1.0f;
        game.players[0][frame].z = 1.0f;
        game.players[1][frame].x = 135.0f;
        game.players[1][frame].z = 80.0f;
    }
    game.players[1][carrier].x = 20.0f;
    game.players[1][carrier].z = GAME_PITCH_WIDTH * 0.5f;
    game.ball_team = 1;
    game.ball_player = carrier;
    game.ball.x = game.players[1][carrier].x;
    game.ball.z = game.players[1][carrier].z;
    game.has_ball = 0;

    /* the CPU now takes a short decision time before releasing */
    { int k; for (k = 0; k < 20 && game.ball_team == 1; k++) game_update(&game, input, 0.05f); }

    assert(game.ball_team == -1);
    assert(game.ball.in_flight);
    assert(game.ball.velocity_x < 0.0f);
    assert(game.event == GAME_EVENT_KICKED);
    for (frame = 0; frame < 30 && game.team_goals[1] == 0; frame++)
        game_update(&game, input, 0.05f);
    assert(game.team_goals[1] == 1);
}

static void test_cpu_can_take_a_point_attempt(void)
{
    GameState game;
    GameInput input = {0};
    int carrier = 10;
    int frame;
    game_init(&game);
    for (frame = 0; frame < GAME_TEAM_SIZE; frame++) {
        game.players[0][frame].x = 1.0f;
        game.players[0][frame].z = 1.0f;
        game.players[1][frame].x = 135.0f;
        game.players[1][frame].z = 80.0f;
    }
    game.players[1][carrier].x = 35.0f;
    game.players[1][carrier].z = GAME_PITCH_WIDTH * 0.5f;
    game.ball_team = 1;
    game.ball_player = carrier;
    game.ball.x = game.players[1][carrier].x;
    game.ball.z = game.players[1][carrier].z;
    game.has_ball = 0;

    for (frame = 0; frame < 35 && game.team_points[1] == 0 &&
         game.team_goals[1] == 0; frame++)
        game_update(&game, input, 0.05f);

    assert(game.team_points[1] == 1);
    assert(game.team_goals[1] == 0);
}

/* #1045: off the ball, nobody goes from standing to a sprint or turns about between two ticks. */
static void test_runners_have_inertia(void)
{
    static GameState g;
    int t, k, sudden = 0, steps = 0, quick = 0;
    game_init(&g);
    g.rng = 424242u;
    g.tactical_ai = 1;
    for (t = 0; t < 3600; t++) {
        float vx[2 * GAME_TEAM_SIZE], vz[2 * GAME_TEAM_SIZE];
        int free_before[2 * GAME_TEAM_SIZE];
        for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
            const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
            vx[k] = p->vel_x;
            vz[k] = p->vel_z;
            free_before[k] = !p->off && p->action == GAME_ACT_NONE && !g.restart_pending &&
                             !(g.ball_team == k / GAME_TEAM_SIZE && g.ball_player == k % GAME_TEAM_SIZE);
        }
        game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
        for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
            const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
            float dx = p->vel_x - vx[k], dz = p->vel_z - vz[k];
            if (!free_before[k] || p->action != GAME_ACT_NONE) continue;
            steps++;
            if (p->vel_x * p->vel_x + p->vel_z * p->vel_z > 49.0f) quick++;
            if (dx * dx + dz * dz > 1.0f) sudden++;     /* 1 m/s in a sixtieth: 60 m/s^2 */
        }
    }
    printf("inertia: %d sudden changes in %d player-ticks, %d of them above 7 m/s\n", sudden, steps, quick);
    assert(steps > 20000 && quick > steps / 50);
    assert(sudden * 500 < steps);
}

static void test_tackle_wins_possession(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.ball_team = 1;
    game.ball_player = 0;
    game.ball.x = game.players[0][game.selected_player].x;
    game.ball.z = game.players[0][game.selected_player].z;
    input.tackle = 1;

    game_update(&game, input, 0.05f);

    assert(game.ball_team == 0);
    assert(game.ball_player == game.selected_player);
    assert(game.has_ball);
    assert(game.event == GAME_EVENT_TACKLE);
}

static void test_cpu_tackles_home_carrier_after_closing_down(void)
{
    GameState game;
    GameInput input = {0};
    int frame;
    int tackler = 4;
    game_init(&game);
    game.players[0][game.selected_player].x = 70.0f;
    game.players[0][game.selected_player].z = 42.5f;
    for (frame = 0; frame < GAME_TEAM_SIZE; frame++) {
        game.players[1][frame].x = GAME_PITCH_LENGTH - 5.0f;
        game.players[1][frame].z = GAME_PITCH_WIDTH - 5.0f;
    }
    game.players[1][tackler].x = 71.0f;
    game.players[1][tackler].z = 42.5f;
    game.ball_team = 0;
    game.ball_player = game.selected_player;
    game.ball.x = game.players[0][game.selected_player].x;
    game.ball.z = game.players[0][game.selected_player].z;
    game.has_ball = 1;

    /* v3.4: the CPU waits longer before committing, so the close-down takes about 0.7 s */
    for (frame = 0; frame < 24 && game.ball_team == 0; frame++)
        game_update(&game, input, 0.05f);

    assert(game.ball_team == 1);
    assert(game.ball_player == tackler);
    assert(game.event == GAME_EVENT_TACKLE);
}

static void test_kick_curve_changes_ball_lateral_path(void)
{
    GameState left;
    GameState right;
    GameInput input = {0};
    int team;
    int player;
    int frame;

    game_init(&left);
    right = left;
    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            left.players[team][player].x = team == 0 ? 5.0f : 135.0f;
            left.players[team][player].z = team == 0 ? 5.0f : 80.0f;
            right.players[team][player] = left.players[team][player];
        }
    }
    left.ball_team = -1;
    left.ball_player = -1;
    left.ball.x = 70.0f;
    left.ball.z = 42.5f;
    left.ball.height = 8.0f;
    left.ball.velocity_x = 25.0f;
    left.ball.velocity_y = 5.0f;
    left.ball.curve = -1.0f;
    left.ball.in_flight = 1;
    left.pickup_delay = 2.0f;
    right = left;
    right.ball.curve = 1.0f;

    for (frame = 0; frame < 10; frame++) {
        game_update(&left, input, 0.05f);
        game_update(&right, input, 0.05f);
    }

    assert(left.ball.z < 42.5f);
    assert(right.ball.z > 42.5f);
}

static void test_kicker_does_not_immediately_reclaim_own_kick(void)
{
    GameState game;
    GameInput input = {0};
    int player;
    int frame;
    game_init(&game);
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        if (player != game.selected_player) {
            game.players[0][player].x = 5.0f;
            game.players[0][player].z = 80.0f;
        }
        game.players[1][player].x = 135.0f;
        game.players[1][player].z = 80.0f;
    }
    input.kick = 1;
    game_update(&game, input, 0.01f);
    input.kick = 0;

    for (frame = 0; frame < 8; frame++)
        game_update(&game, input, 0.05f);

    assert(game.ball_team == -1);
    assert(game.last_release_team == 0);
}

static void test_kick_types_have_distinct_trajectories(void)
{
    GameState game;
    GameInput input = {0};

    game_init(&game);
    input.kick = 1;
    game_update(&game, input, 0.01f);
    assert(game.ball.in_flight);
    assert(game.ball.velocity_x > 29.0f && game.ball.velocity_x < 31.0f);
    assert(game.ball.velocity_y > 2.8f && game.ball.velocity_y < 3.0f);

    game_init(&game);
    input = (GameInput){0};
    input.kick_high = 1;
    game_update(&game, input, 0.01f);
    assert(game.ball.in_flight);
    assert(game.ball.velocity_x > 19.0f && game.ball.velocity_x < 21.0f);
    assert(game.ball.velocity_y > 8.8f && game.ball.velocity_y < 9.0f);

    game_init(&game);
    input = (GameInput){0};
    input.kick_low = 1;
    game_update(&game, input, 0.01f);
    assert(game.ball.in_flight);
    assert(game.ball.velocity_x > 33.0f && game.ball.velocity_x < 35.0f);
    assert(game.ball.velocity_y < -0.9f && game.ball.velocity_y > -1.1f);

    game_init(&game);
    input = (GameInput){0};
    input.kick_long = 1;
    game_update(&game, input, 0.01f);
    assert(game.ball.in_flight);
    assert(game.ball.velocity_x > 37.0f && game.ball.velocity_x < 39.0f);
    assert(game.ball.velocity_y > 6.8f && game.ball.velocity_y < 7.0f);
}

static void test_puckout_must_go_thirteen_metres(void)
{
    GameState game;
    GameInput input = {0};
    float arc_x = GAME_KICKOUT_LINE;
    float arc_z = GAME_PITCH_WIDTH * 0.5f;
    int team;
    int player;
    int i;
    int kick_type;

    for (kick_type = 0; kick_type < 4; kick_type++) {
        game_init(&game);
        game.players[0][game.selected_player].x = arc_x;
        game.players[0][game.selected_player].z = arc_z;
        game.ball_team = 0;
        game.ball_player = game.selected_player;
        game.ball.x = arc_x;
        game.ball.z = arc_z;
        game.restart_pending = 1;
        game.restart_type = GAME_RESTART_KICKOUT;
        input = (GameInput){0};
        if (kick_type == 0) input.kick = 1;
        else if (kick_type == 1) input.kick_high = 1;
        else if (kick_type == 2) input.kick_low = 1;
        else input.kick_long = 1;

        game_update(&game, input, 0.05f);

        assert(game.ball_team == -1);
        assert(game.ball.x >= GAME_KICKOUT_LINE);
        assert(game.ball.x < arc_x + GAME_KICKOUT_ARC_RADIUS);
        if (kick_type == 0) {
            for (team = 0; team < 2; team++) {
                for (player = 0; player < GAME_TEAM_SIZE; player++) {
                    float dx = game.players[team][player].x - arc_x;
                    float dz = game.players[team][player].z - arc_z;
                    if (team == 0 && player == game.selected_player) continue;
                    assert(dx * dx + dz * dz >=
                           GAME_KICKOUT_ARC_RADIUS * GAME_KICKOUT_ARC_RADIUS);
                }
            }
        }

        input = (GameInput){0};
        for (i = 0; i < 40 && game.kickout_in_progress; i++) {
            game_update(&game, input, 0.05f);
        }
        /* Rule 2.6: a puck-out must go 13 m before a team-mate can play it. */
        assert(!game.kickout_in_progress);
        assert(game.ball.x >= GAME_KICKOUT_LINE || game.event == GAME_EVENT_KICKOUT_TOUCHED ||
               game.ball_team == 1 /* opposition may intercept inside the arc */);
    }
}

static void setup_carrier_near_selected(GameState *game, float x, float z);
static void short_puckout(GameState *game)
{
    int i;
    game_init(game);
    game->tactical_ai = 1;
    for (i = 1; i < GAME_TEAM_SIZE; i++) { game->players[0][i].x = 80.0f; game->players[1][i].x = 120.0f; }
    game->kickout_in_progress = 1;
    game->kickout_team = game->last_touch_team = game->last_release_team = 0;
    game->last_release_player = 0;
    game->ball_team = game->ball_player = -1;
    game->ball.x = GAME_PUCKOUT_SPOT + 8.0f;
    game->ball.z = GAME_PITCH_WIDTH * 0.5f;
    game->ball.height = GAME_BALL_REST;
    game->ball.in_flight = 0;
}

/* Rules 2.6 and 4.28: stopping short is no foul and the other side may play it; a team-mate playing it cancels the
 * puck-out, and the ball is thrown in on the 20 m line in front of that goal. It used to be a free. */
static void test_a_puckout_played_short_is_thrown_in(void)
{
    GameState game;
    GameInput input = {0};
    int i, t, p;
    short_puckout(&game);
    game.players[1][8].x = game.ball.x + 0.6f; game.players[1][8].z = game.ball.z;
    for (i = 0; i < 60 && game.ball_team < 0; i++) game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
    assert(game.ball_team == 1 && game.ball_player == 8 && game.fouls == 0 && !game.kickout_in_progress);

    short_puckout(&game);
    game.selected_player = 5;
    game.players[0][5].x = game.ball.x + 0.6f; game.players[0][5].z = game.ball.z;
    input.pickup = 1;
    game_update_two(&game, &input, NULL, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_KICKOUT_TOUCHED);
    assert(game.fouls == 0 && !game.restart_pending && game.ball_team < 0 && !game.kickout_in_progress);
    assert(game.restart_type == GAME_RESTART_THROW_IN);
    assert(fabsf(game.ball.x - 20.0f) < 0.1f && fabsf(game.ball.z - GAME_PITCH_WIDTH * 0.5f) < 0.1f);
    for (t = 0; t < 2; t++) for (p = 1; p < GAME_TEAM_SIZE; p++) {
        float dx = game.players[t][p].x - 20.0f, dz = game.players[t][p].z - GAME_PITCH_WIDTH * 0.5f, d = sqrtf(dx * dx + dz * dz);
        assert(p == game.throw_in_man[t] ? d < 1.5f : d > 12.8f);        /* one from each side, the rest 13 m off */
    }
}

/* Rules of control 1.3 (iii), definition 24: along the ground, between two from each side. Football's goes up. */
static void test_the_throw_in_goes_along_the_ground(void)
{
    unsigned seed;
    int won[2] = { 0, 0 };
    for (seed = 1; seed <= 400; seed++) {
        GameState game;
        int i;
        game_init(&game);
        game.tactical_ai = 1;
        game.throw_in_enforce = 1;
        game.rng = seed * 2654435761u;
        game_start_half(&game, 1 + (int)(seed & 1u));
        for (i = 0; i < 240 && game.ball_team < 0; i++) {
            int t, p;
            if (game.restart_type == GAME_RESTART_THROW_IN) assert(game.ball.height < 0.5f);
            for (t = 0; t < 2; t++) for (p = 0; p < GAME_TEAM_SIZE; p++) assert(game.restart_type != GAME_RESTART_THROW_IN || game.players[t][p].jump_time <= 0.0f);
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
        }
        assert(game.ball_team >= 0 || game.event != GAME_EVENT_THROW_IN_FOUL);
        if (game.ball_team >= 0) won[game.ball_team]++;
    }
    printf("throw-ins: won %d-%d\n", won[0], won[1]);
    fflush(stdout);
    assert(won[0] + won[1] > 360 && 2 * won[0] < 3 * won[1] && 2 * won[1] < 3 * won[0]);
}

/* Rule 2.6: everybody but the taker is outside the 20 m line, out to the sideline, when a puck-out is struck. */
static void test_puckouts_wait_for_the_twenty_to_clear(void)
{
    GameState game;
    int i, t, p, was = 0;
    float contact = game_action_contact(GAME_ACT_KICKOUT), length = game_action_duration(GAME_ACT_KICKOUT);
    game_set_action_timing(GAME_ACT_KICKOUT, 1.2f, 1.7f);       /* as the clip that ships */
    game_init(&game);
    game.tactical_ai = 1;
    game.ball_team = game.ball_player = -1;
    game.ball.x = 0.2f; game.ball.z = 20.0f; game.ball.height = 1.0f; game.ball.velocity_x = -20.0f; game.ball.in_flight = 1;
    game.last_touch_team = game.last_release_team = 1;
    game.players[1][13].x = 9.0f; game.players[1][13].z = 3.0f;         /* in the corner, beyond any 17 m ring */
    game.players[0][1].x = 6.0f; game.players[0][1].z = 80.0f;
    for (i = 0; i < 900; i++) {
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
        if (was && game.kickout_in_progress) break;
        was = game.restart_pending && game.restart_type == GAME_RESTART_KICKOUT;
    }
    assert(i < 900);
    for (t = 0; t < 2; t++) for (p = 0; p < GAME_TEAM_SIZE; p++)
        if (!(t == 0 && p == 0)) assert(game.players[t][p].x >= 19.5f);
    game_set_action_timing(GAME_ACT_KICKOUT, contact, length);
}

/* Rule 2.4 (c): a technical foul by the defence in the large rectangle: free from the middle of the 20 m line, up to
 * five of them on the goal line and everybody else outside. */
static void test_five_on_the_line_for_a_technical_free(void)
{
    GameState game;
    GameInput input = {0};
    int t, p, on = 0;
    game_init(&game);
    game.selected_player = 2;
    game.ball_team = 0; game.ball_player = 2;
    game.players[0][2].x = 6.0f; game.players[0][2].z = 40.0f; game.players[0][2].facing_x = 1.0f;
    game.steps_carried = GAME_CARRY_STEPS;
    game.prev_ball_team = 0; game.prev_ball_player = 2;
    for (p = 0; p < GAME_TEAM_SIZE; p++) game.players[1][p].z = 70.0f;
    input.move_x = 1.0f;
    for (p = 0; p < 60 && !game.restart_pending; p++) game_update(&game, input, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_FOUR_STEPS && game.ball_team == 1 && game.restart_type == GAME_RESTART_FREE);
    assert(fabsf(game.ball.x - 20.0f) < 0.1f && fabsf(game.ball.z - GAME_PITCH_WIDTH * 0.5f) < 0.1f);
    for (t = 0; t < 2; t++) for (p = 0; p < GAME_TEAM_SIZE; p++) {
        const GamePlayer *m = &game.players[t][p];
        if (t == 1 && p == game.ball_player) continue;
        if (t == 0 && m->x < 1.0f) { on++; assert(fabsf(m->z - GAME_PITCH_WIDTH * 0.5f) < 3.25f); }
        else assert(m->x >= 19.9f);
    }
    assert(on == 5);
}

/* Rules 1.7 (a), 4.1: he may not stand there holding it either; on the hurley he may. */
static void test_the_ball_cannot_be_held_for_ever(void)
{
    int on;
    for (on = 0; on < 2; on++) {
        GameState game;
        GameInput input = {0};
        int i;
        game_init(&game);
        for (i = 0; i < GAME_TEAM_SIZE; i++) { game.players[1][i].x = 130.0f; }
        game.selected_player = 8; game.ball_team = game.prev_ball_team = 0; game.ball_player = game.prev_ball_player = 8;
        game.players[0][8].x = 60.0f; game.ball_on_hurley = on;
        for (i = 0; i < 240 && !game.restart_pending; i++) {
            game_update(&game, input, 1.0f / 60.0f);
            if (i == 160) assert(!game.restart_pending);
        }
        if (on) assert(!game.restart_pending && game.ball_team == 0);
        else assert(game.event == GAME_EVENT_FOUR_STEPS && game.ball_team == 1);
    }
}

/* Rule 5.11: into the back a second time is a caution. Rule 5.13 (a): no shoulder on the goalkeeper in his rectangle.
 * Specification 2.3 (ii): three more substitutes in extra time, however many were used. */
static void test_charges_keeper_and_extra_time_subs(void)
{
    GameState game;
    int i;
    game_init(&game);
    for (i = 0; i < 2; i++) {
        game.card_time = 0.0f;
        game.advantage_enabled = 0;
        game.selected_player = 6;
        setup_carrier_near_selected(&game, 60.0f, 40.0f);
        game.ball.height = 1.05f;
        game.players[1][5].facing_x = 1.0f; game.players[1][5].facing_z = 0.0f;     /* going away from him */
        game.players[0][6].facing_x = 1.0f; game.players[0][6].facing_z = 0.0f;
        game.players[0][6].action = GAME_ACT_NONE; game.players[0][6].tackle_cooldown = 0.0f;
        GameInput input = {0};
        input.tackle = 1;
        game_update(&game, input, 1.0f / 60.0f);
        assert(game.restart_pending && game.players[0][6].charges == i + 1);
        assert(game.players[0][6].yellow == i);
    }
    {   /* the same tackle from the side on a keeper in his rectangle, and on another man out the field */
        int keeper, shoulders[2] = { 0, 0 };
        unsigned seed;
        for (keeper = 0; keeper < 2; keeper++) for (seed = 1; seed <= 300; seed++) {
            GameInput input = {0};
            GamePlayer *c, *d;
            game_init(&game);
            game.tactical_ai = 1;
            game.rng = seed * 2654435761u;
            game.selected_player = 6;
            d = &game.players[0][6];
            c = &game.players[1][keeper ? 0 : 5];
            game.ball_team = game.prev_ball_team = 1; game.ball_player = game.prev_ball_player = keeper ? 0 : 5;
            c->x = c->last_x = keeper ? GAME_PITCH_LENGTH - 2.0f : 70.0f; c->z = 42.5f; c->last_z = 42.6f;       /* moving across */
            c->facing_x = 0.0f; c->facing_z = -1.0f;
            d->x = d->last_x = c->x - 1.0f; d->z = d->last_z = 42.5f; d->facing_x = 1.0f; d->facing_z = 0.0f;
            game.ball.x = c->x; game.ball.z = c->z; game.ball.height = 1.05f;
            input.tackle = 1;
            game_update_two(&game, &input, NULL, 1.0f / 60.0f);
            shoulders[keeper] += game.duel_kind == GAME_DUEL_SHOULDER;
        }
        assert(shoulders[0] > 5 && shoulders[1] == 0);
    }
    game_init(&game);
    for (i = 0; i < GAME_MAX_SUBS; i++) assert(game_substitute(&game, 0, i + 1, GAME_SUB_NORMAL));
    assert(!game_substitute(&game, 0, 9, GAME_SUB_NORMAL));
    game_start_extra_time(&game, 1);
    for (i = 0; i < 3; i++) assert(game_substitute(&game, 0, i + 6, GAME_SUB_NORMAL));
    assert(!game_substitute(&game, 0, 12, GAME_SUB_NORMAL));
    game_start_extra_time(&game, 2);
    assert(!game_substitute(&game, 0, 12, GAME_SUB_NORMAL));
}

static void test_sideline_out_awards_opponent_kick_in(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 70.0f;
    game.ball.z = 0.1f;
    game.ball.height = 0.5f;
    game.ball.velocity_z = -5.0f;
    game.ball.in_flight = 1;
    game.last_touch_team = 0;

    game_update(&game, input, 0.05f);

    /* sideline kick, taken from outside the line where the ball went out */
    assert(game.event == GAME_EVENT_SIDELINE);
    assert(game.ball_team == 1);
    assert(game.ball_player >= 0 && game.ball_player < GAME_TEAM_SIZE);
    assert(game.restart_pending);
    assert(game.ball.z < 0.0f);
    assert(game.ball.x > 69.0f && game.ball.x < 71.0f);

    { int k; for (k = 0; k < 30 && game.ball_team == 1; k++) game_update(&game, input, 0.05f); }

    assert(game.event == GAME_EVENT_KICKED);
    assert(game.ball_team == -1);
    assert(game.ball.in_flight);
    assert(!game.restart_pending);
    assert(game.last_touch_team == 1);
}

static void test_opponent_kick_in_awarded_to_home_team(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 70.0f;
    game.ball.z = GAME_PITCH_WIDTH - 0.1f;
    game.ball.height = 0.5f;
    game.ball.velocity_z = 5.0f;
    game.ball.in_flight = 1;
    game.last_touch_team = 1;

    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_SIDELINE);
    assert(game.ball_team == 0);
    assert(game.restart_pending);
    assert(game.ball.z > GAME_PITCH_WIDTH);
    assert(game.ball.x > 69.0f && game.ball.x < 71.0f);

    input.kick = 1;
    game_update(&game, input, 0.05f);
    assert(game.ball_team == -1);
    assert(game.ball.in_flight);
    assert(!game.restart_pending);
    assert(game.last_touch_team == 0);
}

static void test_non_scoring_endline_awards_defender(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 0.1f;
    game.ball.z = 10.0f;
    game.ball.height = 0.5f;
    game.ball.velocity_x = -5.0f;
    game.ball.in_flight = 1;
    game.last_touch_team = 1;            /* attacker put it wide */

    game_update(&game, input, 0.05f);

    /* wide: puck-out by the goalkeeper */
    assert(game.event == GAME_EVENT_WIDE);
    assert(game.ball_team == 0);
    assert(game.ball_player == 0);
    assert(game.restart_pending);
    assert(game.ball.x > 0.0f && game.ball.x <= 4.5f);     /* from inside the small rectangle */

    /* defender put it wide: 65m free to the attackers */
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 0.1f;
    game.ball.z = 10.0f;
    game.ball.height = 0.5f;
    game.ball.velocity_x = -5.0f;
    game.ball.in_flight = 1;
    game.last_touch_team = 0;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_65M_FREE);
    assert(game.ball_team == 1);
    assert(game.ball.x > 64.0f && game.ball.x < 66.0f);
}

static void test_restart_player_stays_inside_pitch_bounds(void)
{
    GameState game;
    GameInput input = {0};
    int i;

    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 91.0f;
    game.ball.z = 0.1f;
    game.ball.height = 0.5f;
    game.ball.velocity_z = -5.0f;
    game.ball.velocity_x = 0.0f;
    game.ball.in_flight = 1;
    game.last_touch_team = 1;

    game_update(&game, input, 0.05f);

    assert(game.event == GAME_EVENT_SIDELINE);
    assert(game.ball_team == 0);
    assert(game.restart_pending);
    assert(game.players[0][game.ball_player].x >= 1.0f &&
           game.players[0][game.ball_player].x <= GAME_PITCH_LENGTH - 1.0f);
    assert(game.players[0][game.ball_player].z >= -1.0f &&
           game.players[0][game.ball_player].z <= GAME_PITCH_WIDTH + 1.0f);

    for (i = 0; i < 4; i++) {
        game_update(&game, input, 0.05f);
    }

    /* the sideline taker waits just outside the line and does not drift */
    assert(game.players[0][game.ball_player].z >= -1.0f &&
           game.players[0][game.ball_player].z <= GAME_PITCH_WIDTH + 1.0f);
}


/* ---- v3 discipline ---- */
static void setup_carrier_near_selected(GameState *game, float x, float z)
{
    GamePlayer *me = &game->players[0][game->selected_player];
    GamePlayer *c = &game->players[1][5];
    me->x = x - 1.5f; me->z = z;
    c->x = x; c->z = z;
    game->ball_team = 1; game->ball_player = 5;
    game->ball.x = x; game->ball.z = z; game->ball.in_flight = 0;
    game->restart_pending = 0; game->restart_type = GAME_RESTART_NONE;
    game->prev_ball_team = 1; game->prev_ball_player = 5;
}

static void test_strike_is_a_straight_red(void)
{
    GameState game;
    GameInput input = {0};
    int i, offender;
    game_init(&game);
    offender = game.selected_player;
    setup_carrier_near_selected(&game, 60.0f, 40.0f);
    input.special = 1;
    game_update(&game, input, 1.0f / 60.0f);
    input.special = 0;
    for (i = 0; i < 40; i++) game_update(&game, input, 1.0f / 60.0f);
    assert(game.players[0][offender].off == 2);
    assert(game.card_type == GAME_CARD_RED);
    assert(game.restart_pending && game.ball_team == 1);
    assert(game_players_on(&game, 0) == 14);
    assert(game.selected_player != offender);
}

static void test_dissent_moves_free_thirty_metres(void)
{
    static const float FROM[2] = { 60.0f, 28.0f };        /* the second is held at the 20 m line */
    int c, with, i;
    for (c = 0; c < 2; c++) {
        float at[2];
        for (with = 0; with < 2; with++) {
            GameState game;
            GameInput input = {0};
            game_init(&game);
            game.dissent_chance = with ? 1.0f : 0.0f;
            setup_carrier_near_selected(&game, FROM[c], 18.0f);
            input.special = 1;
            game_update(&game, input, 1.0f / 60.0f);
            input.special = 0;
            for (i = 0; i < 40; i++) game_update(&game, input, 1.0f / 60.0f);
            assert(game.ball_team == 1 && game.restart_pending);
            at[with] = game.ball.x;
        }
        assert(fabsf(at[1] - fmaxf(at[0] - 30.0f, 20.0f)) < 0.5f);
    }
}

/* Find an rng seed whose mistimed tackle is cynical (black card). */
static int black_card_tackle(GameState *game, float x, float z, int preset_yellow)
{
    unsigned int seed;
    for (seed = 1; seed < 20000; seed++) {
        GameInput input = {0};
        game_init(game);
        game->rng = seed;
        game->players[0][game->selected_player].yellow = preset_yellow;
        setup_carrier_near_selected(game, x, z);
        input.tackle = 1;
        game_update(game, input, 1.0f / 60.0f);
        if (game->card_type == GAME_CARD_BLACK || game->card_second_yellow) return 1;
    }
    return 0;
}

static void test_black_card_sin_bin(void)
{
    GameState game;
    GameInput input = {0};
    int offender, t;
    assert(!black_card_tackle(&game, 70.0f, 40.0f, 0));        /* rule 5.45: only for denying a goal chance */
    assert(black_card_tackle(&game, 17.0f, 42.5f, 0));
    offender = game.card_player;
    assert(game.card_team == 0);
    assert(game.players[0][offender].off == 1);
    assert(game.players[0][offender].sin_bin > 599.0f);
    assert(game.event == GAME_EVENT_BLACK_PENALTY);
    assert(game_players_on(&game, 0) == 14);
    for (t = 0; t < 601 * 10; t++) game_update(&game, input, 0.1f);
    assert(game.players[0][offender].off == 0);
    assert(game_players_on(&game, 0) == 15);
}

static void test_black_card_denying_goal_chance_gives_penalty(void)
{
    GameState game;
    /* team 1 attacks x = 0: inside the 20m line, central, outside the large rectangle */
    assert(black_card_tackle(&game, 17.0f, 42.5f, 0));
    assert(game.card_type == GAME_CARD_BLACK);
    assert(game.event == GAME_EVENT_BLACK_PENALTY);
    assert(game.restart_type == GAME_RESTART_PENALTY);
    assert(game.ball_team == 1);
}

static void test_a_puckout_catch_is_played_on(void)
{
    GameState game;
    GameInput input = {0};
    GamePlayer *catcher;
    int player;

    game_init(&game);
    catcher = &game.players[0][game.selected_player];
    catcher->x = 60.0f;
    catcher->z = GAME_PITCH_WIDTH * 0.5f;
    catcher->jump_time = 0.7f;
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        game.players[1][player].x = 120.0f;
        game.players[1][player].z = 8.0f + (float)player;
    }
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 59.0f;
    game.ball.z = catcher->z;
    game.ball.height = 2.0f;
    game.ball.velocity_x = 10.0f;
    game.ball.in_flight = 1;
    game.from_kickout = 1;
    game.last_release_team = 0;
    game.kickout_team = 0;
    game.kickout_in_progress = 1;
    game.last_touch_team = 0;
    input.high_field = 1;

    game_update(&game, input, 0.05f);

    assert(game.event == GAME_EVENT_HIGH_FIELD);        /* the mark is football's: hurling has none */
    assert(game.ball_team == 0);
    assert(!game.restart_pending);

    game_init(&game);
    catcher = &game.players[1][4];
    catcher->x = 60.0f;
    catcher->z = GAME_PITCH_WIDTH * 0.5f;
    catcher->jump_time = 0.7f;
    for (player = 0; player < GAME_TEAM_SIZE; player++) {
        game.players[0][player].x = 10.0f;
        game.players[0][player].z = 8.0f + (float)player;
    }
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 59.0f;
    game.ball.z = catcher->z;
    game.ball.height = 2.0f;
    game.ball.velocity_x = 10.0f;
    game.ball.in_flight = 1;
    game.from_kickout = 1;
    game.last_release_team = 0;
    game.kickout_team = 0;
    game.kickout_in_progress = 1;
    game.last_touch_team = 0;

    game_update(&game, input, 0.05f);

    assert(game.event == GAME_EVENT_HIGH_FIELD);
    assert(game.ball_team == 1);
    assert(!game.restart_pending);
}

static void test_yellow_then_black_is_red(void)
{
    GameState game;
    assert(black_card_tackle(&game, 70.0f, 40.0f, 1));
    assert(game.card_type == GAME_CARD_RED && game.card_second_yellow);
    assert(game.players[0][game.card_player].off == 2);
    assert(game.event == GAME_EVENT_SECOND_YELLOW);
}

static void test_goalkeeper_can_catch_a_teammates_pass(void)
{
    GameState game;
    GameInput input = {0};
    GamePlayer *k;
    game_init(&game);
    k = &game.players[0][0];
    k->x = 30.0f; k->z = 42.5f; k->jump_time = 0.7f;
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 29.0f; game.ball.z = 42.5f; game.ball.height = 2.0f;
    game.ball.velocity_x = 10.0f; game.ball.velocity_z = 0.0f; game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;
    game.last_release_team = 0; game.last_release_player = 5; game.last_touch_team = 0;
    game_update(&game, input, 0.05f);
    assert(game.ball_team == 0);
    assert(game.ball_player == 0);
    assert(!game.restart_pending);
}

static void test_goal_chance_zone(void)
{
    assert(game_goal_chance_zone(0, 125.0f, 42.5f));
    assert(!game_goal_chance_zone(0, 125.0f, 10.0f));     /* within 25m of the sideline */
    assert(game_goal_chance_zone(0, 110.0f, 42.5f));      /* inside the 20m semicircle */
    assert(!game_goal_chance_zone(0, 100.0f, 42.5f));
    assert(game_goal_chance_zone(1, 15.0f, 40.0f));
}

static void test_cpu_tackle_from_behind_is_a_free(void)
{
    GameState game;
    GameInput input = {0};
    int frame;
    game_init(&game);
    game.players[0][game.selected_player].x = 80.0f;
    game.players[0][game.selected_player].z = 42.0f;
    game.players[0][game.selected_player].facing_x = 1.0f;
    game.players[0][game.selected_player].facing_z = 0.0f;
    for (frame = 0; frame < GAME_TEAM_SIZE; frame++) {
        game.players[1][frame].x = 130.0f;
        game.players[1][frame].z = 80.0f;
    }
    game.players[1][3].x = 78.6f;   /* 1.4 m behind the carrier, who is facing +x */
    game.players[1][3].z = 42.0f;
    game.ball_team = 0;
    game.ball_player = game.selected_player;
    game.has_ball = 1;
    for (frame = 0; frame < 24 && game.event != GAME_EVENT_TACKLE_BEHIND; frame++)
        game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_TACKLE_BEHIND);
    assert(strcmp(game_event_text(game.event), "Free - tackle from behind") == 0);
    assert(game.ball_team == 0 && game.restart_pending);
}

static void test_cpu_chase_does_not_outrun_the_carrier(void)
{
    GameState game;
    GameInput input = {0};
    int frame;
    float x0;
    game_init(&game);
    game.players[0][game.selected_player].x = 40.0f;
    game.players[0][game.selected_player].z = 40.0f;
    for (frame = 0; frame < GAME_TEAM_SIZE; frame++) {
        game.players[1][frame].x = 120.0f;
        game.players[1][frame].z = 70.0f;
    }
    game.players[1][6].x = 20.0f;
    game.players[1][6].z = 40.0f;
    game.ball_team = 0;
    game.ball_player = game.selected_player;
    game.has_ball = 1;
    x0 = game.players[1][6].x;
    for (frame = 0; frame < 20; frame++) game_update(&game, input, 0.05f);
    /* 1 second at the far chase cap (7.25 m/s) is the most he may gain */
    assert(game.players[1][6].x - x0 < 7.4f);
    assert(game.players[1][6].x > x0);
}

static void test_jockey_holds_goal_side(void)
{
    GameState game;
    GameInput input = {0};
    int frame;
    float start;
    game_init(&game);
    game.players[0][game.selected_player].x = 82.0f;   /* just the wrong side of the carrier; jockey drops goal-side */
    game.players[0][game.selected_player].z = 42.0f;
    for (frame = 0; frame < GAME_TEAM_SIZE; frame++) {
        game.players[1][frame].x = 130.0f;
        game.players[1][frame].z = 70.0f;
    }
    game.players[1][9].x = 78.0f;
    game.players[1][9].z = 42.0f;
    game.ball_team = 1;
    game.ball_player = 9;
    game.has_ball = 0;
    input.jockey = 1;
    start = game.players[0][game.selected_player].x;
    for (frame = 0; frame < 40; frame++) {
        game.players[1][9].x = 78.0f;
        game.players[1][9].z = 42.0f;
        game.players[1][9].action = GAME_ACT_FREE_KICK;   /* hold him so the shadow spot stays put */
        game.players[1][9].action_time = 0.0f;
        game.players[1][9].action_released = 1;
        game.ball_team = 1;
        game.ball_player = 9;
        game_update(&game, input, 0.05f);
    }
    /* own goal is x = 0, so jockeying steps back toward it, not through the carrier at 78 */
    assert(game.players[0][game.selected_player].x < start);
    assert(game.players[0][game.selected_player].x < game.players[1][9].x);
}

/* Only the men near the ball, or where it is coming down, run hard. The far side of the field jogs. */
static void test_far_men_do_not_sprint(void)
{
    GameState game;
    int tick, team, i, far_n = 0, far_fast = 0, near_n = 0, near_fast = 0, seed;
    for (seed = 1; seed <= 4; ++seed) {
        game_init(&game);
        game.rng = 0x5151u + (uint32_t)seed;
        game.tactical_ai = 1;
        for (tick = 0; tick < 60 * 90; ++tick) {
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            if (tick < 300 || game.restart_pending || game.ball_team < 0) continue;     /* somebody has it, in play */
            for (team = 0; team < 2; ++team)
                for (i = 1; i < GAME_TEAM_SIZE; ++i) {
                    const GamePlayer *m = &game.players[team][i];
                    float away = hypotf(m->x - game.ball.x, m->z - game.ball.z), v = hypotf(m->vel_x, m->vel_z);
                    if (m->off || (game.ball_team == team && game.ball_player == i)) continue;
                    if (away > 50.0f) { far_n++; far_fast += v > 5.0f; }
                    else if (away < 12.0f) { near_n++; near_fast += v > 5.0f; }
                }
        }
    }
    printf("off the ball: past 50 m from it %.1f%% of men run hard, within 12 m %.1f%%\n", 100.0 * far_fast / far_n, 100.0 * near_fast / near_n);
    assert(far_n > 5000 && near_n > 5000);
    assert(far_fast * 10 < far_n);
    assert(near_fast * 3 > near_n);
}

static void test_stamina_limits_a_long_sprint(void)
{
    GameState game;
    GameInput input = {0};
    int frame, who;
    float fresh, tired;
    GamePlayer *me;
    game_init(&game);
    who = game.selected_player;
    me = &game.players[0][who];
    for (frame = 0; frame < GAME_TEAM_SIZE; frame++) {
        game.players[1][frame].x = 130.0f;
        game.players[1][frame].z = 80.0f;
    }
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 2.0f;
    game.ball.z = 2.0f;
    input.move_x = 1.0f;
    input.sprint = 1;
    for (frame = 0; frame < 120; frame++) {          /* 6 s, kept as the controlled player */
        game.selected_player = who;
        me->x = 60.0f;
        game.ball_team = -1;
        game.ball_player = -1;
        game_update(&game, input, 0.05f);
    }
    assert(me->stamina < 0.80f);
    game.selected_player = who;
    me->stamina = 1.0f;
    me->x = 40.0f;
    game_update(&game, input, 0.05f);
    fresh = me->x - 40.0f;
    game.selected_player = who;
    me->stamina = 0.08f;
    me->x = 40.0f;
    game_update(&game, input, 0.05f);
    tired = me->x - 40.0f;
    assert(tired < fresh * 0.85f);
}

static void test_breaking_ball_on_a_mistimed_jump(void)
{
    GameState game;
    GameInput input = {0};
    int i;
    GamePlayer *me;
    game_init(&game);
    me = &game.players[0][game.selected_player];
    me->x = 80.0f; me->z = 42.0f;
    me->jump_time = 0.74f;                  /* just left the ground: early */
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[1][i].x = 10.0f;
        game.players[1][i].z = 10.0f;
        game.players[0][i].x = 10.0f;
        game.players[0][i].z = 70.0f;
    }
    me->x = 80.0f; me->z = 42.0f; me->jump_time = 0.74f;
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 80.2f; game.ball.z = 42.0f; game.ball.height = 2.4f;
    game.ball.velocity_x = 2.0f; game.ball.velocity_z = 0.0f; game.ball.velocity_y = -8.0f;
    game.ball.in_flight = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_BREAKING_BALL);
    assert(game.ball.in_flight);
    assert(game.ball_team < 0);
    assert(game.contest_grade == 4);
}

static void test_kickout_plan_moves_a_teammate(void)
{
    GameState game;
    GameInput input = {0};
    int frame;
    float z0;
    game_init(&game);
    game.restart_pending = 1;
    game.restart_type = GAME_RESTART_KICKOUT;
    game.ball_team = 0;
    game.ball_player = 0;
    game.has_ball = 1;
    game.selected_player = 0;
    z0 = game.players[0][4].z;
    input.kickout_plan = 1;                 /* short, toward the near sideline */
    for (frame = 0; frame < 40; frame++) game_update(&game, input, 0.05f);
    assert(game.kickout_plan == 1);
    assert(game.players[0][4].z != z0);
}

static void park_defence(GameState *game)
{
    int i;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game->players[1][i].x = GAME_PITCH_LENGTH - 4.0f;
        game->players[1][i].z = 3.0f + (float)i * 0.4f;
    }
}

static void test_step_ring_and_overcarry(void)
{
    GameState game;
    GameInput input = {0};
    int guard, step;
    static const int want[4] = {
        GAME_RING_NORMAL, GAME_RING_NORMAL, GAME_RING_ORANGE, GAME_RING_RED
    };
    game_init(&game);
    park_defence(&game);
    game.players[0][game.selected_player].x = 28.0f;
    game.players[0][game.selected_player].z = 40.0f;
    input.move_x = 1.0f;
    for (step = 1; step <= GAME_CARRY_STEPS; step++) {
        for (guard = 0; guard < 80 && game.steps_carried < step && game.fouls == 0; guard++)
            game_update(&game, input, 0.05f);
        assert(game.steps_carried == step);
        assert(game_step_ring(&game) == want[step - 1]);
        assert(game.fouls == 0);
        assert(game.has_ball);
    }
    for (guard = 0; guard < 40 && game.event != GAME_EVENT_FOUR_STEPS; guard++)
        game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_FOUR_STEPS);
    assert(game.fouls == 1);
    assert(!game.has_ball);
    assert(game.ball_team == 1 && game.restart_pending);
    assert(strcmp(game_event_text(game.event), "Free - more than four steps in hand") == 0);
}

static void test_solo_resets_the_hand_carry_count(void)
{
    GameState game;
    GameInput input = {0};
    int guard;
    game_init(&game);
    park_defence(&game);
    game.players[0][game.selected_player].x = 36.0f;
    game.players[0][game.selected_player].z = 40.0f;
    input.move_x = 1.0f;
    for (guard = 0; guard < 80 && game.steps_carried < 2; guard++)
        game_update(&game, input, 0.05f);
    assert(game.steps_carried >= 2);
    input.move_x = 0.0f;
    input.solo = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_SOLOED);
    assert(game.steps_carried == 0);
    assert(game.step_time == 0.0f);
    input.solo = 0;
    input.move_x = 1.0f;
    for (guard = 0; guard < 80; guard++)
        game_update(&game, input, 0.05f);
    assert(game.steps_carried == 0);
    assert(game.ball_on_hurley);
    assert(game.has_ball);
}

static void test_over_shoulder_tackle_is_a_free(void)
{
    GameState game;
    GameInput input = {0};
    float ang = 115.0f * 3.14159265f / 180.0f;
    int who, i;
    GamePlayer *me, *carrier;
    game_init(&game);
    assert(game_tackle_call(80.0f, 42.0f, 1.0f, 0.0f, 78.4f, 42.0f, 1.0f, 0.0f) == GAME_TACKLE_BEHIND);
    assert(game_tackle_call(80.0f, 42.0f, 1.0f, 0.0f, 81.3f, 42.2f, -1.0f, 0.0f) == GAME_TACKLE_OK);
    who = game.selected_player;
    me = &game.players[0][who];
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[1][i].x = 12.0f;
        game.players[1][i].z = 8.0f;
        if (i != who) {
            game.players[0][i].x = 8.0f;
            game.players[0][i].z = 70.0f;
        }
    }
    carrier = &game.players[1][4];
    carrier->x = 80.0f;
    carrier->z = 42.0f;
    carrier->facing_x = 1.0f;
    carrier->facing_z = 0.0f;
    me->x = 80.0f + cosf(ang) * 1.2f;
    me->z = 42.0f + sinf(ang) * 1.2f;
    me->facing_x = -cosf(ang);
    me->facing_z = -sinf(ang);
    game.ball_team = 1;
    game.ball_player = 4;
    game.ball.x = carrier->x;
    game.ball.z = carrier->z;
    game.ball.in_flight = 0;
    assert(game_tackle_call(carrier->x, carrier->z, carrier->facing_x, carrier->facing_z,
                            me->x, me->z, me->facing_x, me->facing_z) == GAME_TACKLE_SHOULDER);
    input.tackle = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_TACKLE_SHOULDER);
    assert(strcmp(game_event_text(game.event), "Free - over the shoulder") == 0);
    assert(game.ball_team == 1 && game.restart_pending);

    /* level with him, but reaching back across the shoulder */
    game_init(&game);
    who = game.selected_player;
    me = &game.players[0][who];
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[1][i].x = 12.0f;
        game.players[1][i].z = 8.0f;
        if (i != who) {
            game.players[0][i].x = 8.0f;
            game.players[0][i].z = 70.0f;
        }
    }
    carrier = &game.players[1][4];
    carrier->x = 80.0f;
    carrier->z = 42.0f;
    carrier->facing_x = 1.0f;
    carrier->facing_z = 0.0f;
    me->x = 80.2f;
    me->z = 43.3f;
    me->facing_x = -0.70f;
    me->facing_z = -0.71f;
    game.ball_team = 1;
    game.ball_player = 4;
    game.ball.x = carrier->x;
    game.ball.z = carrier->z;
    game.ball.in_flight = 0;
    assert(game_tackle_call(carrier->x, carrier->z, 1.0f, 0.0f,
                            me->x, me->z, me->facing_x, me->facing_z) == GAME_TACKLE_SHOULDER);
    input.tackle = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_TACKLE_SHOULDER);
    assert(game.ball_team == 1 && game.restart_pending);
}

static void test_hurling_keeper_open_play_save_and_rebound(void)
{
    GameState game;
    GameInput input = {0};
    int step, saw_save = 0;
    game_init(&game);
    game.restart_pending = 0;
    game.restart_type = GAME_RESTART_NONE;
    game.ball_team = -1;
    game.ball_player = -1;
    game.pickup_delay = 0.0f;
    game.rng = 42u;
    game.players[1][0].x = GAME_PITCH_LENGTH - 1.5f;
    game.players[1][0].z = GAME_PITCH_WIDTH * 0.5f;
    game.players[1][0].action = GAME_ACT_NONE;
    /* Place outfielders away from the shot lane. */
    for (step = 1; step < GAME_TEAM_SIZE; step++) {
        game.players[0][step].x = 40.0f;
        game.players[1][step].x = 40.0f;
    }
    game.ball.x = GAME_PITCH_LENGTH - 5.0f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f + 0.35f;
    game.ball.height = 1.25f;
    game.ball.velocity_x = 24.0f;
    game.ball.velocity_y = 0.2f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    game.last_release_action = GAME_ACT_KICK;

    for (step = 0; step < 25; step++) {
        game_update(&game, input, 1.0f / 60.0f);
        if (game.event == GAME_EVENT_KEEPER_SAVE) {
            saw_save = 1;
            break;
        }
    }
    assert(saw_save);
    assert(game.team_goals[0] == 0);
}

static void test_hurling_goalpost_and_crossbar_rebound(void)
{
    GameState game;
    GameInput input = {0};
    int i;
    game_init(&game);
    game.restart_pending = 0;
    game.restart_type = GAME_RESTART_NONE;
    game.ball_team = -1;
    game.ball_player = -1;
    game.pickup_delay = 0.0f;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[0][i].x = 40.0f;
        game.players[1][i].x = 40.0f;
    }
    game.ball.x = GAME_PITCH_LENGTH - 0.15f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f + GAME_GOAL_WIDTH * 0.5f;
    game.ball.height = 1.6f;
    game.ball.velocity_x = 18.0f;
    game.ball.velocity_y = 0.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    game.last_release_action = GAME_ACT_KICK;

    game_update(&game, input, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_POST_HIT);
    assert(game.ball.velocity_x < 0.0f);
    assert(game.team_goals[0] == 0 && game.team_points[0] == 0);
}

static void test_hurling_shared_contract_adapter_parity(void)
{
    GameState shared_g, legacy_g;
    SportsSimSnapshot snap;
    int i;
    game_init(&shared_g);
    game_init(&legacy_g);
    shared_g.use_shared_contracts = 1;
    legacy_g.use_shared_contracts = 0;
    game_start_half(&shared_g, 1);
    game_start_half(&legacy_g, 1);

    for (i = 0; i < 120; i++) {
        GameInput in = {0};
        if (i > 10 && i < 30) in.move_x = 1.0f;
        if (i == 32) in.kick = 1;
        game_update(&shared_g, in, 1.0f / 60.0f);
        game_update(&legacy_g, in, 1.0f / 60.0f);
        assert(fabsf(shared_g.ball.x - legacy_g.ball.x) < 1e-4f);
        assert(fabsf(shared_g.ball.z - legacy_g.ball.z) < 1e-4f);
        assert(fabsf(shared_g.ball.height - legacy_g.ball.height) < 1e-4f);
        assert(shared_g.rng == legacy_g.rng);
    }

    hurling_export_shared_snapshot(&shared_g, &snap);
    assert(snap.contract_version == SPORTS_CONTRACTS_VERSION);
    assert(snap.field.sport == SPORTS_ID_HURLING);
    assert(snap.player_count == 2 * GAME_TEAM_SIZE);
    assert(fabsf(snap.field.length - GAME_PITCH_LENGTH) < 1e-5f);
    assert(fabsf(snap.ball_x - shared_g.ball.x) < 1e-5f);
    {
        SportsSimSnapshot leg_snap, roundtrip;
        SportsValidationReport rep;
        uint8_t wire[2048];
        size_t n;
        hurling_export_shared_snapshot(&legacy_g, &leg_snap);
        assert(sports_sim_validate_snapshot(&snap, &rep) && rep.code == SPORTS_VALID_OK);
        assert(sports_sim_snapshot_hash(&snap) == sports_sim_snapshot_hash(&leg_snap));
        n = sports_sim_snapshot_serialize(&snap, wire, sizeof(wire));
        assert(n > 0 && sports_sim_snapshot_deserialize(wire, n, &roundtrip));
        assert(sports_sim_snapshot_hash(&roundtrip) == sports_sim_snapshot_hash(&snap));
    }
}

static void test_hurling_motion_bridge(void)
{
    HurlingMotionBridge bridge;
    float contact_s = 0.0f, clip_t = 0.0f;
    int events = 0;
    hurling_motion_init(&bridge);
    assert(bridge.initialized == 1);
    assert(hurling_motion_query_action(&bridge, GAME_ACT_KICK, &contact_s) == 1);
    assert(fabsf(contact_s - 0.600f) < 1e-4f);
    assert(hurling_motion_query_action(&bridge, GAME_ACT_NONE, &contact_s) == 1);
    assert(fabsf(contact_s - AM_NO_CONTACT) < 1e-4f);
    assert(hurling_motion_eval_clock(&bridge, GAME_ACT_KICK, 0.45f, 0.65f, 0.60f,
                                     &clip_t, &events) == 1);
    assert((events & AM_STEP_EVENT) != 0);
}

static void test_square_ball_in_small_rectangle(void)
{
    GameState game;
    GameInput input = { 0 };
    GamePlayer *me;
    int i;
    game_init(&game);
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[0][i].x = 40.0f;
        game.players[1][i].x = 60.0f;
    }
    /* Attacker (team 0) standing inside team 1's small rectangle before ball enters. */
    me = &game.players[0][game.selected_player];
    me->x = GAME_PITCH_LENGTH - 2.0f;
    me->z = GAME_PITCH_WIDTH * 0.5f;
    me->jump_time = 0.4f;
    assert(game_in_small_rectangle(1, me->x, me->z));

    game.ball_team = -1;
    game.ball_player = -1;
    game.square_ball_set_play = 0;
    game.ball.x = GAME_PITCH_LENGTH - 5.2f; /* just outside 4.5 m small rectangle */
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 2.0f;
    game.ball.velocity_x = 30.0f;          /* enters small rectangle in this step */
    game.ball.velocity_y = 0.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    game.last_release_team = 0;
    game.last_release_player = 4;
    input.high_field = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_SQUARE_BALL);
    assert(game.restart_pending == 1);
    assert(game.ball_team == 1);
    assert(fabsf(game.ball.x - me->x) < 3.0f && game.ball.x > GAME_PITCH_LENGTH - GAA_SMALL_RECT_DEPTH - 1.0f);     /* where he was */
}

static void test_hurling_advantage_play_on_and_callback(void)
{
    GameState game;
    GameInput input = { 0 };
    int i;
    game_init(&game);
    game.advantage_enabled = 1;
    game.players[0][9].x = 70.0f;
    game.players[0][9].z = 42.0f;
    game.ball_team = 0;
    game.ball_player = 9;
    game.prev_ball_team = 0; game.prev_ball_player = 9;
    game.ball_on_hurley = 1;            /* held in the hand that long is a foul of its own (1.7 (a)) */
    for (i = 1; i < GAME_TEAM_SIZE; i++) game.players[1][i].x = 20.0f;
    /* Technical foul on carrier -> referee plays advantage first. */
    game_force_foul(&game, 1, 5, GAME_FOUL_TECHNICAL);
    assert(game.event == GAME_EVENT_ADVANTAGE);
    assert(game.advantage_team == 0);
    assert(game.restart_pending == 0);
    game.players[1][5].x = game.players[1][5].z = 2.0f;        /* nobody near enough to win it back */
    /* Rule 5.44: up to five seconds. Still playing on at 4.5 s, back for the free at 5.1 s. */
    for (i = 0; i < 270; i++) game_update(&game, input, 1.0f / 60.0f);
    assert(game.restart_pending == 0);
    for (i = 0; i < 36; i++) game_update(&game, input, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_ADVANTAGE_CALLBACK);
    assert(game.restart_pending == 1);
    assert(game.ball_team == 0);
}

/* The referee plays advantage only where there is one: a man with others closing round him gets his free at once. */
static void test_advantage_needs_a_man_who_is_away(void)
{
    static GameState game;
    int crowd, i;
    for (crowd = 0; crowd < 2; crowd++) {
        game_init(&game);
        game.tactical_ai = game.advantage_enabled = 1;
        game.dissent_chance = 0.0f;
        game.players[0][9].x = 70.0f;
        game.players[0][9].z = 42.0f;
        game.players[0][9].vel_x = 7.0f;
        game.ball_team = 0;
        game.ball_player = 9;
        for (i = 1; i < GAME_TEAM_SIZE; i++) game.players[1][i].x = 20.0f;
        if (crowd) { game.players[1][4].x = 75.0f; game.players[1][4].z = 44.0f; }
        game_force_foul(&game, 1, 5, GAME_FOUL_TECHNICAL);
        assert(game.restart_pending == crowd);
        assert(crowd ? game.restart_type == GAME_RESTART_FREE && game.ball_team == 0 : game.event == GAME_EVENT_ADVANTAGE);
    }
}

/* A 26 m/s pass from 37 m: nobody could hold one closing at over 24, and it flew on past him. */
static void test_a_man_running_to_meet_a_struck_pass_takes_it(void)
{
    static GameState game;
    int i;
    game_init(&game);
    game.tactical_ai = 1;
    for (i = 0; i < GAME_TEAM_SIZE; i++) game.players[0][i].x = game.players[1][i].x = 5.0f + (float)i * 0.5f;
    game.players[0][9].x = 80.0f;
    game.players[0][9].z = 45.0f;
    game.players[0][9].vel_x = -6.0f;
    game.ball_team = game.ball_player = -1;
    game.last_release_team = 0;
    game.last_release_player = 4;
    game.last_release_action = GAME_ACT_KICK;
    game.ball.x = 72.0f;
    game.ball.z = 45.0f;
    game.ball.height = 1.3f;
    game.ball.velocity_x = 26.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.velocity_y = 1.5f;
    game.ball.in_flight = 1;
    for (i = 0; i < 60 && game.ball_team < 0; i++) game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
    assert(game.ball_team == 0 && game.ball_player == 9);
}

static int mix_hand, mix_struck, mix_frees;
static void watch_mix(GameState *g, int team, int player, int action, void *user)
{
    (void)user;
    if (action == GAME_ACT_HANDPASS) mix_hand++;
    else if (action == GAME_ACT_KICK && g->players[team][player].release_speed < 26.0f) mix_struck++;
}
/* Real matches: 63 passes in 100 are struck and about 18 possessions in 100 win a free (REAL_MATCH_STATS.md). Ours were 17 and
 * 2. Wide limits: this catches either going back to what it was, not a change of a few. */
static void test_passes_are_struck_and_frees_are_given(void)
{
    static GameState g;
    int seed, t;
    mix_hand = mix_struck = mix_frees = 0;
    for (seed = 0; seed < 12; seed++) {
        int was = 0;
        game_init(&g);
        game_set_teams(&g, 0, 1, 9);
        g.rng = 500u + (unsigned)seed * 7919u;
        g.tactical_ai = g.ai_support = g.advantage_enabled = 1;
        g.on_release = watch_mix;
        game_start_half(&g, 1);
        for (t = 0; t < 18000; t++) {
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (g.restart_pending && !was && g.restart_type == GAME_RESTART_FREE) mix_frees++;
            was = g.restart_pending;
        }
    }
    printf("passes: %d by hand, %d struck; frees %.1f in ten minutes\n", mix_hand, mix_struck, mix_frees / 6.0f);
    assert(mix_struck * 100 >= (mix_struck + mix_hand) * 40 && mix_struck * 100 <= (mix_struck + mix_hand) * 80);
    assert(mix_frees >= 6 * 4 && mix_frees <= 6 * 14);
}

static void test_hurling_fixed_60hz_step_and_two_human_teams(void)
{
    GameState game;
    GameInput h = { 0 }, a = { 0 };
    float accum = 0.0f;
    int steps;
    game_init(&game);
    game.players[0][9].x = 50.0f;
    game.players[1][9].x = 90.0f;
    game.team_selected[1] = 9;
    h.move_x = 1.0f;
    a.move_x = -1.0f;
    steps = game_step_fixed(&game, &h, &a, 0.05f, &accum);
    assert(steps == 3);
    assert(accum >= 0.0f && accum < 1.0f / 60.0f);
    assert(game.human_team[0] == 1 && game.human_team[1] == 1);
    assert(game.players[0][9].x > 50.0f);
    assert(game.players[1][9].x < 90.0f);
}

static void test_hurling_county_and_role_profiles(void)
{
    HurlingRoleProfile gk = game_role_profile(0);
    HurlingRoleProfile mf = game_role_profile(7);
    HurlingCountyProfile c0 = game_county_profile(0);
    HurlingCountyProfile c2 = game_county_profile(2);
    assert(mf.speed_scale > gk.speed_scale);
    assert(c2.speed_scale > c0.speed_scale);
}

static void test_hurling_substitutions_bench_blood_and_black_card(void)
{
    GameState game;
    int i;
    game_init(&game);
    /* 5 tactical subs permitted; 6th rejected; stamina & fouls reset */
    for (i = 1; i <= 5; i++) {
        game.players[0][i].stamina = 0.25f;
        game.players[0][i].fouls_committed = 2;
        assert(game_substitute(&game, 0, i, GAME_SUB_NORMAL) == 1);
        assert(fabsf(game.players[0][i].stamina - 1.0f) < 1e-5f);
        assert(game.players[0][i].fouls_committed == 0);
        assert(game.event == GAME_EVENT_SUBSTITUTION);
    }
    assert(game.subs_used[0] == GAME_MAX_SUBS);
    assert(game_substitute(&game, 0, 6, GAME_SUB_NORMAL) == 0);

    /* Blood sub is temporary and does not consume tactical bench subs */
    game.players[0][6].stamina = 0.4f;
    assert(game_substitute(&game, 0, 6, GAME_SUB_BLOOD) == 1);
    assert(game.blood_sub_active[0][6] == 1);
    assert(game.blood_subs_used[0] == 1);
    assert(game.subs_used[0] == GAME_MAX_SUBS);
    assert(game.event == GAME_EVENT_BLOOD_SUB);
    assert(game_substitute(&game, 0, 6, GAME_SUB_BLOOD) == 1);
    assert(game.blood_sub_active[0][6] == 0);

    /* Red-carded player cannot be replaced; black-carded player can if subs remain */
    game.players[1][3].off = 2;
    assert(game_substitute(&game, 1, 3, GAME_SUB_NORMAL) == 0);
    assert(game_substitute(&game, 1, 3, GAME_SUB_BLACK_CARD) == 0);

    game.players[1][4].off = 1;
    game.players[1][4].sin_bin = 400.0f;
    game.players[1][4].stamina = 0.3f;
    assert(game_substitute(&game, 1, 4, GAME_SUB_BLACK_CARD) == 1);
    assert(game.players[1][4].off == 0);
    assert(game.players[1][4].sin_bin == 0.0f);
    assert(game.subs_used[1] == 1);

    /* Auto-sub swaps the tiredest outfielder below threshold */
    game.players[1][10].stamina = 0.30f;
    game.players[1][11].stamina = 0.42f;
    assert(game_auto_substitute_tired(&game, 1, 0.45f) == 10);
    assert(fabsf(game.players[1][10].stamina - 1.0f) < 1e-5f);
    assert(game.subs_used[1] == 2);
}

/* Rules 1.4 and 4.6: the ball may be taken into the hand twice at most, a catch or a lift being the first. In this game
 * the ball leaves the hurley only to be passed or struck, so one possession is: into the hand, on to the hurley, into
 * the hand to play it away. This fails if anyone is ever given a way to put it back in his hand and carry on. */
static void test_the_ball_goes_back_to_the_hand_only_to_be_played(void)
{
    unsigned seed;
    int carried = 0;
    for (seed = 1; seed <= 6; seed++) {
        GameState game;
        int t, was_on = 0, team = -1, player = -1;
        game_init(&game);
        game.tactical_ai = 1;
        game.ai_support = 1;
        game_start_half(&game, 1);
        game.rng = seed * 7919u;
        for (t = 0; t < 60 * 60 * 2; t++) {
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            if (was_on && game.ball_team == team && game.ball_player == player && !game.restart_pending)
                assert(game.ball_on_hurley);
            carried += game.ball_on_hurley && !was_on;
            was_on = game.ball_on_hurley;
            team = game.ball_team;
            player = game.ball_player;
        }
    }
    assert(carried > 60);
}

/* Specification 2.3: a substitute comes on in a break in play, not while the ball is live. */
static void test_substitutes_wait_for_a_break(void)
{
    GameState game;
    GameInput input = {0};
    int i;
    game_init(&game);
    game.half = 2;
    game.auto_subs_enabled = 1;
    game.players[1][6].stamina = 0.1f;
    for (i = 0; i < 30; i++) { game.players[1][6].stamina = 0.1f; game.restart_pending = 0; game_update(&game, input, 1.0f / 60.0f); assert(game.subs_used[1] == 0 || game.restart_pending); }
    game.ball_team = 0; game.ball_player = 9;
    game.restart_pending = 1; game.restart_type = GAME_RESTART_FREE;
    game.players[1][6].stamina = 0.1f;
    game_update(&game, input, 1.0f / 60.0f);
    assert(game.subs_used[1] == 1);
}

static void test_hurling_extra_time_and_65m_shootout(void)
{
    GameState game;
    GameInput in = { 0 };
    int i;
    game_init(&game);
    game.team_goals[0] = 1; game.team_points[0] = 12; /* 15 */
    game.team_goals[1] = 2; game.team_points[1] = 9;  /* 15 */
    assert(game_is_level(&game));
    game.players[0][5].stamina = 0.35f;
    game_start_extra_time(&game, 1);
    assert(game.half == 3);
    assert(game.event == GAME_EVENT_EXTRA_TIME);
    assert(game.players[0][5].stamina >= 0.72f);

    /* Still level -> 65m shootout */
    game_start_shootout(&game);
    assert(game.shootout_active == 1);
    assert(game.shootout_turn == 0);
    assert(game.restart_type == GAME_RESTART_65M);
    assert(fabsf(game.ball.x - (GAME_PITCH_LENGTH - GAME_65M_LINE)) < 0.1f);

    /* Live 65m shootout shot over the bar scores 1 in shootout without mutating match score */
    game.ball_team = -1;
    game.ball_player = -1;
    game.restart_pending = 0;
    game.ball.x = GAME_PITCH_LENGTH - 0.5f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 4.0f;
    game.ball.velocity_x = 18.0f;
    game.ball.velocity_y = 1.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    game_update(&game, in, 0.05f);
    assert(game.shootout_score[0] == 1);
    assert(game.shootout_kicks[0] == 1);
    assert(game.shootout_turn == 1);
    assert(game.team_goals[0] == 1 && game.team_points[0] == 12);

    /* Clinch best-of-5 (Home 3-0 after 3 rounds -> mathematically clinched) */
    assert(game_shootout_advance(&game, 0) == 0); /* Away kick 1 miss (1-0) */
    assert(game_shootout_advance(&game, 1) == 0); /* Home kick 2 hit  (2-0) */
    assert(game_shootout_advance(&game, 0) == 0); /* Away kick 2 miss (2-0) */
    assert(game_shootout_advance(&game, 1) == 0); /* Home kick 3 hit  (3-0) */
    assert(game_shootout_advance(&game, 0) == 1); /* Away kick 3 miss -> 3-0 clinch! */
    assert(game.shootout_active == 0);
    assert(game.shootout_winner == 0);
    assert(game.event == GAME_EVENT_SHOOTOUT_WIN);
    (void)i;
}

static void test_hurling_throw_in_early_entry_infringement(void)
{
    GameState game;
    GameInput in = { 0 };
    game_init(&game);
    game.throw_in_enforce = 1;
    game_start_half(&game, 1);
    assert(game.throw_in_active == 1);
    {   /* rule 2.1: two from each side, one behind the other in their own half */
        int t, near;
        for (t = 0; t < 2; t++) {
            int p;
            for (near = 0, p = 0; p < GAME_TEAM_SIZE; p++)
                if (game.players[t][p].x > 45.0f && game.players[t][p].x < 95.0f) {
                    near++;
                    assert(t == 0 ? game.players[t][p].x < 70.0f : game.players[t][p].x > 70.0f);
                    assert(fabsf(game.players[t][p].z - 42.5f) < 0.01f);
                }
            assert(near == 2);
        }
    }

    /* Player 9 crosses the 45m line early while the throw-in ball is still in flight */
    game.players[0][9].x = 50.0f;
    game_update(&game, in, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_THROW_IN_FOUL);
    assert(game.throw_in_active == 0);
    assert(game.restart_pending == 1);
    assert(game.ball_team == 1);
}

static void test_hurling_sweeper_and_press_formations(void)
{
    GameState game;
    int i;
    game_init(&game);
    game.tactical_ai = 1;
    game.ai_support = 1;
    game_set_tactical_shape(&game, 0, GAME_TACTIC_SWEEPER);
    game_set_tactical_shape(&game, 1, GAME_TACTIC_PRESS);
    assert(strcmp(game_tactical_shape_name(game.tactical_shape[0]), "SWEEPER") == 0);
    assert(strcmp(game_tactical_shape_name(game.tactical_shape[1]), "PRESS") == 0);

    /* Away carries near halfway: Home #6 (index 5) holds sweeper pocket in front of FB line */
    game.ball_team = 1;
    game.ball_player = 8;
    game.players[1][8].x = 76.0f;
    game.players[1][8].z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.x = 76.0f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    for (i = 0; i < 180; i++)
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
    assert(game.players[0][5].x < 35.0f);
}

static void test_hurling_smart_puckout_reads_open_wing(void)
{
    GameState game;
    int i;
    game_init(&game);
    game.tactical_ai = 1;
    game.ai_support = 1;
    game.press_height = 1;
    game.restart_pending = 1;
    game.restart_type = GAME_RESTART_KICKOUT;
    game.ball_team = 0;
    game.ball_player = 0;
    game.players[0][0].x = GAME_KICKOUT_LINE;
    game.players[0][0].z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.x = GAME_KICKOUT_LINE;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;

    /* Pack both short pockets and left wing (low z) so only right wing (high z) is open */
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        if (i <= 4) {
            game.players[1][i].x = GAME_KICKOUT_LINE + 10.0f;
            game.players[1][i].z = 14.0f;
        } else if (i <= 8) {
            game.players[1][i].x = GAME_KICKOUT_LINE + 10.0f;
            game.players[1][i].z = GAME_PITCH_WIDTH - 14.0f;
        } else {
            game.players[1][i].x = GAME_KICKOUT_LINE + 38.0f;
            game.players[1][i].z = 13.5f;
        }
    }
    for (i = 0; i < 480 && game.restart_pending; i++)      /* he waits for his man to get there */
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
    assert(game.kickout_plan == 3);
    assert(game.ball.velocity_z > 0.5f);
}

/* #1052: takers run to the ball and the rest move clear. Nobody jumps, and every restart is taken. */
static void test_nobody_teleports_at_restarts(void)
{
    static GameState g, was;
    int seed, t, k, jumps = 0, taken = 0;
    float waited = 0.0f, longest = 0.0f;
    for (seed = 0; seed < 8; seed++) {
        game_init(&g);
        game_set_teams(&g, 0, 1, 9);
        g.rng = 1000u + (unsigned)seed;
        g.tactical_ai = g.ai_support = 1;
        game_start_half(&g, 1);
        for (t = 0; t < 10800; t++) {
            was = g;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (!g.restart_pending) { taken += was.restart_pending; waited = 0.0f; continue; }
            waited = was.restart_pending ? waited + 1.0f / 60.0f : 0.0f;
            longest = fmaxf(longest, waited);
            for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
                const GamePlayer *a = &was.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                const GamePlayer *b = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                if (!a->off && !b->off && hypotf(b->x - a->x, b->z - a->z) > 1.0f) jumps++;
            }
        }
    }
    printf("restarts %d: jumps over 1 m %d, longest %.1f s\n", taken, jumps, longest);
    assert(taken > 60);
    assert(jumps <= taken / 20);
    assert(longest < 12.0f);
}

/* Puck-outs once ran out over the sideline more than half the time and nothing noticed; and points struck
 * from close in were hit so flat that half were caught. Whole matches, so the men have to get there. */
static int outcome_puckouts, outcome_own, outcome_out, outcome_team;
static int close_tries, close_points, close_open;
static void watch_release(GameState *g, int team, int player, int action, void *user)
{
    const GamePlayer *m = &g->players[team][player];
    (void)user;
    outcome_team = -1;
    close_open = 0;
    if (action == GAME_ACT_KICKOUT) { outcome_team = team; outcome_puckouts++; }
    if (action == GAME_ACT_KICK && m->release_speed > 25.0f && m->release_speed < 28.0f) {
        float d = game_distance_to_goal(team, m->x, m->z);
        if (d > 15.0f && d < 32.0f && (team == 0 ? m->release_dx : -m->release_dx) > 0.5f) { close_open = 1; close_tries++; }
    }
}
static void test_puckouts_and_close_points_come_off(void)
{
    /* swing timings the game reads from its real clips; the built-in ones are quicker placeholders */
    static const struct { int action; float contact, duration; } REAL[] = {
        { GAME_ACT_KICK, 0.5667f, 1.2f }, { GAME_ACT_KICKOUT, 1.2f, 1.7f }, { GAME_ACT_HANDPASS, 0.3f, 0.8f },
        { GAME_ACT_PICKUP, 0.0f, 1.0f }, { GAME_ACT_CATCH, 0.0f, 1.1f } };
    enum { REAL_COUNT = sizeof REAL / sizeof REAL[0] };
    float old_contact[REAL_COUNT], old_duration[REAL_COUNT];
    static GameState g;
    int seed, t, k;
    for (k = 0; k < REAL_COUNT; k++) {
        old_contact[k] = game_action_contact(REAL[k].action);
        old_duration[k] = game_action_duration(REAL[k].action);
        game_set_action_timing(REAL[k].action, REAL[k].contact, REAL[k].duration);
    }
    for (seed = 0; seed < 16; seed++) {
        int points = 0;
        game_init(&g);
        game_set_teams(&g, 0, 1, 9);
        g.rng = 1000u + (unsigned)seed * 7919u;
        g.tactical_ai = g.ai_support = 1;
        g.on_release = watch_release;
        game_start_half(&g, 1);
        outcome_team = -1;
        close_open = 0;
        for (t = 0; t < 18000; t++) {
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (g.team_points[0] + g.team_points[1] > points) { if (close_open) close_points++; close_open = 0; }
            points = g.team_points[0] + g.team_points[1];
            if (outcome_team < 0) continue;
            if (g.restart_pending && g.restart_type != GAME_RESTART_KICKOUT) { outcome_out++; outcome_team = -1; }
            else if (!g.restart_pending && g.ball_team >= 0) { outcome_own += g.ball_team == outcome_team; outcome_team = -1; }
        }
    }
    for (k = 0; k < REAL_COUNT; k++) game_set_action_timing(REAL[k].action, old_contact[k], old_duration[k]);
    printf("puck-outs %d: own side %d, out of play %d; points from 15-32 m %d of %d\n",
           outcome_puckouts, outcome_own, outcome_out, close_points, close_tries);
    assert(outcome_puckouts > 100);
    assert(outcome_own * 100 >= outcome_puckouts * 60);
    assert(outcome_out * 100 <= outcome_puckouts * 10);
    assert(close_tries > 20 && close_points * 100 >= close_tries * 55);
}

static void test_hurling_assist_profiles(void)
{
    GameState g;
    GaaMatchSettings s;

    /* STANDARD reproduces today's frontend defaults exactly (the frontend
     * enables the support runs at newMatch; no auto hook/block). */
    game_init(&g);
    game_apply_assist_profile(&g, GAA_ASSISTS_STANDARD);
    assert(g.assist_profile == GAA_ASSISTS_STANDARD);
    assert(g.pass_assist_mode == 0 && g.ai_support == 1 && g.hook_block_assist == 0);

    game_apply_assist_profile(&g, GAA_ASSISTS_ARCADE);
    assert(g.pass_assist_mode == 0 && g.ai_support == 1 && g.hook_block_assist == 1);

    game_apply_assist_profile(&g, GAA_ASSISTS_SIMULATION);
    assert(g.pass_assist_mode == 2 && g.ai_support == 0 && g.hook_block_assist == 0);

    /* Both games read the same GaaMatchSettings struct. The hook/block assist
     * is an additive Hurling-only option on top of the profile. */
    gaa_match_settings_default(&s);
    s.difficulty = GAA_DIFFICULTY_CLUB;
    s.assists = GAA_ASSISTS_STANDARD;
    s.hook_block_assist = 1;
    game_apply_match_settings(&g, &s);
    assert(g.assist_profile == GAA_ASSISTS_STANDARD && g.pass_assist_mode == 0);
    assert(g.hook_block_assist == 1);
    assert(g.cpu_tuning[0].reaction > 1.0f && g.cpu_tuning[0].pressing < 1.0f);
}

static void test_hurling_seeded_ai_match_pacing(void)
{
    GameState game;
    int tick, total_scores;
    game_init(&game);
    game_set_teams(&game, 0, 2, 9);
    game.rng = 777u;
    game.tactical_ai = 1;
    game.ai_support = 1;
    game.use_role_profiles = 1;
    game.advantage_enabled = 1;
    game_set_tactical_shape(&game, 0, GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(&game, 1, GAME_TACTIC_SWEEPER);
    game_start_half(&game, 1);

    /* Simulate 8 real minutes (28,800 ticks at 60Hz) AI-vs-AI */
    for (tick = 0; tick < 28800; tick++)
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);

    total_scores = game_total_score(&game, 0) + game_total_score(&game, 1);
    /* This seed scores without a wide once shot spread is mirrored per team.
     * The pacing check is that the attack still finishes chances. */
    assert(total_scores >= 4);
    assert(game.players[0][0].x < 25.0f && game.players[1][0].x > 115.0f);
}

static void test_hurling_legal_hook_and_block_down(void)
{
    GameState game;
    GameInput home_in = { 0 }, away_in = { 0 };
    float old_contact = game_action_contact(GAME_ACT_KICK);
    float old_duration = game_action_duration(GAME_ACT_KICK);

    game_set_action_timing(GAME_ACT_KICK, 0.35f, 0.75f);

    /* 1. Legal hurley hook from behind during striker's wind-up */
    game_init(&game);
    game.rng = 999u;
    game.ball_team = 1;
    game.ball_player = 9;
    game.players[1][9].x = 70.0f;
    game.players[1][9].z = 44.0f;
    game.players[1][9].facing_x = -1.0f;
    game.players[1][9].facing_z = 0.0f;
    game.ball.x = 70.0f;
    game.ball.z = 44.0f;
    away_in.kick = 1;
    game_update_two(&game, &home_in, &away_in, 1.0f / 60.0f);
    assert(game.players[1][9].action == GAME_ACT_KICK);
    assert(!game.players[1][9].action_released);

    away_in.kick = 0;
    game.players[0][6].x = 71.2f; /* behind striker (facing -x) */
    game.players[0][6].z = 44.0f;
    game.selected_player = 6;
    home_in.tackle = 1;
    game_update_two(&game, &home_in, &away_in, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_HOOK);
    assert(game.players[0][6].action == GAME_ACT_HOOK);
    assert(game.players[1][9].action_released == 1);
    assert(game.ball_team < 0 && game.ball.in_flight);
    assert(game.fouls == 0);

    /* 2. Legal block-down in front of striker during wind-up */
    game_init(&game);
    game.rng = 999u;
    game.ball_team = 1;
    game.ball_player = 9;
    game.players[1][9].x = 70.0f;
    game.players[1][9].z = 44.0f;
    game.players[1][9].facing_x = -1.0f;
    game.players[1][9].facing_z = 0.0f;
    game.ball.x = 70.0f;
    game.ball.z = 44.0f;
    away_in.kick = 1;
    home_in.tackle = 0;
    game_update_two(&game, &home_in, &away_in, 1.0f / 60.0f);
    away_in.kick = 0;
    game.players[0][6].x = 68.7f; /* directly in front of striker */
    game.players[0][6].z = 44.0f;
    game.selected_player = 6;
    home_in.tackle = 1;
    game_update_two(&game, &home_in, &away_in, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_BLOCK_DOWN);
    assert(game.players[0][6].action == GAME_ACT_BLOCK);
    assert(game.ball_team < 0 && game.ball.in_flight);
    assert(game.fouls == 0);

    /* 3. Live block-down on an incoming low sliotar in flight */
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.last_release_team = 1;
    game.ball.x = 50.0f;
    game.ball.z = 44.0f;
    game.ball.height = 1.1f;
    game.ball.velocity_x = -22.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    game.players[0][4].x = 48.8f;
    game.players[0][4].z = 44.0f;
    game.selected_player = 4;
    home_in.tackle = 1;
    game_update_two(&game, &home_in, NULL, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_BLOCK_DOWN);
    assert(game.ball.velocity_x > 0.0f);

    game_set_action_timing(GAME_ACT_KICK, old_contact, old_duration);
}

/* #1047: in a real match a tackle or hook is settled when the hurley arrives, not on the tick he starts to swing. */
static void test_contests_settle_when_the_hurley_arrives(void)
{
    float old_contact = game_action_contact(GAME_ACT_KICK), old_duration = game_action_duration(GAME_ACT_KICK);
    int strike;
    game_set_action_timing(GAME_ACT_KICK, 0.5667f, 1.2f);
    for (strike = 0; strike < 2; strike++) {
        unsigned seed;
        int seen = 0;
        for (seed = 1; seed < 40 && !seen; seed++) {
            GameState game;
            GameInput home = { 0 }, away = { 0 };
            int i, started = -1;
            game_init(&game);
            game.tactical_ai = 1;
            game.rng = seed * 7919u;
            for (i = 0; i < GAME_TEAM_SIZE; i++) { game.players[0][i].x = 6.0f; game.players[1][i].x = 134.0f; }
            game.selected_player = 6; game.team_selected[1] = 9;
            game.players[1][9].x = 70.0f; game.players[1][9].z = 44.0f; game.players[1][9].facing_x = -1.0f; game.players[1][9].facing_z = 0.0f;
            game.players[0][6].x = strike ? 71.4f : 68.6f; game.players[0][6].z = 44.2f;
            game.players[0][6].facing_x = strike ? -1.0f : 1.0f; game.players[0][6].facing_z = 0.0f;
            game.ball_team = game.prev_ball_team = 1; game.ball_player = game.prev_ball_player = 9;
            game.ball.x = 70.0f; game.ball.z = 44.0f; game.ball.height = 1.05f;
            for (i = 0; i < 60 && !seen && !game.restart_pending; i++) {
                away.kick = strike && i == 0;
                home.tackle = i == (strike ? 1 : 0);
                game_update_two(&game, &home, &away, 1.0f / 60.0f);
                if (game.duel_kind != GAME_DUEL_NONE && started < 0) started = i;
                if (game.event == (strike ? GAME_EVENT_HOOK : GAME_EVENT_TACKLE)) {
                    assert(started >= 0 && i - started >= 6);
                    assert(game.ball_team < 0 && game.ball.in_flight);       /* loose, not in the tackler's hand */
                    assert(!strike || game_swing_stopped(&game.players[1][9]));
                    seen = 1;
                }
            }
        }
        assert(seen);
    }
    game_set_action_timing(GAME_ACT_KICK, old_contact, old_duration);
}

/* HURL-1102: a man bending to lift with an opponent beside him may have the ball pulled away along the ground. */
static void test_a_lift_can_be_contested(void)
{
    unsigned seed;
    int lifted = 0, lost = 0;
    for (seed = 1; seed <= 60; seed++) {
        GameState game;
        int i;
        game_init(&game);
        game.tactical_ai = 1;
        for (i = 0; i < GAME_TEAM_SIZE; i++) { game.players[0][i].x = 6.0f; game.players[1][i].x = 134.0f; }
        game.players[0][8].x = 69.6f; game.players[0][8].z = 40.0f;
        game.players[1][8].x = 71.4f; game.players[1][8].z = 40.0f;
        game.ball_team = game.ball_player = -1;
        game.ball.x = 70.0f; game.ball.z = 40.0f; game.ball.height = GAME_BALL_REST; game.ball.in_flight = 0;
        game.rng = seed * 7919u;
        for (i = 0; i < 90; i++) {
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            if (game.event == GAME_EVENT_TACKLE) { lost++; assert(game.ball_team < 0 || i > 10); break; }
            if (game.ball_team >= 0) { lifted++; break; }
        }
    }
    assert(lifted > 20 && lost > 3);
}

/* A ball dropping between two men: both go up, and it is caught or broken only where they can really reach it. */
static void test_a_high_ball_is_contested_in_the_air(void)
{
    unsigned seed;
    int won[2] = { 0, 0 }, broken = 0;
    for (seed = 1; seed <= 1000; seed++) {
        GameState game;
        int i, up = 0;
        game_init(&game);
        game.tactical_ai = 1;
        for (i = 0; i < GAME_TEAM_SIZE; i++) { game.players[0][i].x = 6.0f; game.players[1][i].x = 134.0f; }
        game.players[0][8].x = 69.5f; game.players[0][8].z = 40.0f;
        game.players[1][8].x = 70.5f; game.players[1][8].z = 40.0f;
        for (i = 0; i < 2; i++) { game.players[i][8].last_x = game.players[i][8].x; game.players[i][8].last_z = 40.0f; }
        game.ball_team = game.ball_player = -1;
        game.ball.x = 70.0f; game.ball.z = 40.0f; game.ball.height = 9.0f; game.ball.in_flight = 1;
        game.ball.velocity_x = game.ball.velocity_z = game.ball.velocity_y = 0.0f;
        game.last_release_team = game.last_touch_team = (int)(seed & 1u);
        game.last_release_player = 3;
        game.rng = seed * 7919u;
        for (i = 0; i < 120; i++) {
            float height = game.ball.height;
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            up |= (game.players[0][8].jump_time > 0.0f ? 1 : 0) | (game.players[1][8].jump_time > 0.0f ? 2 : 0);
            if (game.event == GAME_EVENT_BREAKING_BALL) {
                broken++;
                assert(height < 3.5f && game.ball_team < 0);
                break;
            }
            if (game.ball_team >= 0) {
                assert(height < 3.05f);     /* nobody plucks it out of the sky */
                won[game.ball_team]++;
                break;
            }
        }
        assert(up == 3);        /* neither stands and watches */
    }
    printf("high ball: won %d-%d broken %d\n", won[0], won[1], broken); fflush(stdout);
    assert(broken > 400 && broken < 850);
    assert(won[0] > 90 && won[1] > 90 && 2 * won[0] < 3 * won[1] && 2 * won[1] < 3 * won[0]);
}

/* A shoulder from the side: legal, he is moved over, and he keeps the ball. */
static void test_a_shoulder_moves_the_carrier_but_not_the_ball(void)
{
    int side;
    for (side = -1; side <= 1; side += 2) {
        GameState game;
        GamePlayer *car, *def;
        int i, landed = 0;
        game_init(&game);
        game.tactical_ai = 1;
        for (i = 0; i < GAME_TEAM_SIZE; i++) { game.players[0][i].x = 6.0f; game.players[1][i].x = 134.0f; }
        def = &game.players[0][6]; car = &game.players[1][9];
        car->x = car->last_x = 80.0f; car->z = car->last_z = 44.0f; car->facing_x = -1.0f; car->facing_z = 0.0f; car->vel_x = -6.0f;
        def->x = def->last_x = 80.0f; def->z = def->last_z = 44.0f + 1.2f * (float)side; def->facing_x = -1.0f; def->facing_z = 0.0f; def->vel_x = -6.0f;
        game.ball_team = game.prev_ball_team = 1; game.ball_player = game.prev_ball_player = 9;
        def->action = GAME_ACT_TACKLE; def->action_released = 1; def->shouldering = 1;
        game.duel_kind = GAME_DUEL_SHOULDER; game.duel_team = 0; game.duel_player = 6; game.duel_time = 0.30f;
        for (i = 0; i < 40 && !landed; i++) {
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            landed = car->stumble_time > 0.0f;
        }
        assert(landed && game.duel_kind == GAME_DUEL_NONE);
        assert(car->bump_z * (float)side < -0.5f);      /* away from the man who hit him */
        assert(def->bump_z * (float)side > 0.2f);       /* and it goes through both of them */
        assert(game.ball_team == 1 && game.ball_player == 9 && game.fouls == 0 && !game.restart_pending);
    }
}

/* With nobody near him he waits for a dropping ball on his feet. */
static void test_an_unmarked_man_keeps_his_feet(void)
{
    GameState game;
    int i;
    game_init(&game);
    game.tactical_ai = 1;
    for (i = 0; i < GAME_TEAM_SIZE; i++) { game.players[0][i].x = 6.0f; game.players[1][i].x = 134.0f; }
    game.players[0][8].x = 70.0f; game.players[0][8].z = 40.0f;
    game.players[0][8].last_x = 70.0f; game.players[0][8].last_z = 40.0f;
    game.ball_team = game.ball_player = -1;
    game.ball.x = 70.0f; game.ball.z = 40.0f; game.ball.height = 8.0f; game.ball.in_flight = 1;
    game.ball.velocity_x = game.ball.velocity_z = game.ball.velocity_y = 0.0f;
    game.last_release_team = game.last_touch_team = 0;
    game.last_release_player = 3;
    for (i = 0; i < 120 && game.ball_team < 0; i++) {
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
        assert(game.players[0][8].jump_time <= 0.0f);
    }
    assert(game.ball_team == 0 && game.ball_player == 8);
}

static void test_hurling_air_bat_doubling(void)
{
    GameState game;
    GameInput in = { 0 };
    int i;
    game_init(&game);
    park_defence(&game);
    game.players[1][0].x = GAME_PITCH_LENGTH - 1.0f;
    game.players[1][0].z = 8.0f; /* move keeper clear of goal test */

    game.ball_team = -1;
    game.ball_player = -1;
    game.last_release_team = 0;
    game.last_release_player = 8;
    game.ball.x = GAME_PITCH_LENGTH - 12.0f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 2.0f;
    game.ball.velocity_x = 4.0f;
    game.ball.velocity_y = -2.0f;
    game.ball.in_flight = 1;

    game.selected_player = 13;
    game.players[0][13].x = GAME_PITCH_LENGTH - 13.0f;
    game.players[0][13].z = GAME_PITCH_WIDTH * 0.5f;
    game.players[0][13].facing_x = 1.0f;
    game.players[0][13].facing_z = 0.0f;
    in.move_x = 1.0f;
    in.high_field = 1;
    in.kick_low = 1;
    game_update(&game, in, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_AIR_BAT);
    assert(game.ball.in_flight);
    assert(game.ball.velocity_x > 25.0f);

    in = (GameInput){ 0 };
    for (i = 0; i < 40 && game.team_goals[0] == 0; i++)
        game_update(&game, in, 1.0f / 60.0f);
    assert(game.team_goals[0] == 1);
}

static void test_hurling_jab_vs_roll_lift_and_ground_pull(void)
{
    GameState game;
    GameInput in = { 0 };

    /* 1. Stationary roll lift */
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 60.5f;
    game.ball.z = 44.0f;
    game.ball.height = GAME_BALL_REST;
    game.ball.in_flight = 0;
    game.selected_player = 8;
    game.players[0][8].x = 60.0f;
    game.players[0][8].z = 44.0f;
    game.players[0][8].movement = 0.0f;
    in.pickup = 1;
    game_update(&game, in, 1.0f / 60.0f);
    assert(game.pickup_team == 0 && game.pickup_player == 8);
    assert(game.last_lift_type == 1);
    assert(game.pickup_time > 0.30f);

    /* 2. Running jab lift */
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 60.5f;
    game.ball.z = 44.0f;
    game.ball.height = GAME_BALL_REST;
    game.ball.in_flight = 0;
    game.selected_player = 8;
    game.players[0][8].x = 60.0f;
    game.players[0][8].z = 44.0f;
    in = (GameInput){ 0 };
    in.move_x = 1.0f;
    in.pickup = 1;
    game_update(&game, in, 1.0f / 60.0f);
    assert(game.pickup_team == 0 && game.pickup_player == 8);
    assert(game.last_lift_type == 2);
    assert(game.pickup_time <= 0.23f);

    /* 3. First-time ground pull without pickup */
    game_init(&game);
    game.ball_team = -1;
    game.ball_player = -1;
    game.ball.x = 80.5f;
    game.ball.z = 44.0f;
    game.ball.height = GAME_BALL_REST;
    game.ball.in_flight = 0;
    game.selected_player = 13;
    game.players[0][13].x = 80.0f;
    game.players[0][13].z = 44.0f;
    in = (GameInput){ 0 };
    in.move_x = 1.0f;
    in.kick_low = 1;
    game_update(&game, in, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_GROUND_PULL);
    assert(game.players[0][13].action == GAME_ACT_GROUND_KICK);
    assert(game.ball.in_flight);
    assert(game.ball.velocity_x > 25.0f);
}

static void test_render_rate_30_vs_60(void)
{
    /* Same 30 Hz vs 60 Hz parity Gaelic already locks in core_tests.c (#640, #822). */
    GameState a, b;
    GameInput p1 = {0}, p2 = {0};
    float acc30 = 0.0f, acc60 = 0.0f;
    int p1StartX, p2StartX;
    int s;
    game_init(&a);
    game_init(&b);
    game_set_teams(&a, 0, 2, 9);
    game_set_teams(&b, 0, 2, 9);
    a.team_selected[0] = b.team_selected[0] = 9;
    a.team_selected[1] = b.team_selected[1] = 10;
    p1StartX = (int)roundf(a.players[0][9].x * 100.0f);
    p2StartX = (int)roundf(a.players[1][10].x * 100.0f);
    p1.move_x = 1.0f; p1.sprint = 1;
    p2.move_x = -1.0f; p2.sprint = 1;
    for (s = 0; s < 30; s++)
        game_step_fixed(&a, &p1, &p2, 1.0f / 30.0f, &acc30);
    for (s = 0; s < 60; s++)
        game_step_fixed(&b, &p1, &p2, 1.0f / 60.0f, &acc60);
    assert(game_state_hash(&a) == game_state_hash(&b));
    assert((int)roundf(a.players[0][9].x * 100.0f) > p1StartX + 100);
    assert((int)roundf(a.players[1][10].x * 100.0f) < p2StartX - 100);
}

#define GAA_SYMMETRY_GAELIC 0
#define GAA_SYMMETRY_NAME "hurling"
#include "../../shared/sports_core/tests/gaa_symmetry_gate.h"
#include "../../shared/sports_core/tests/fixed_step_conformance.h"

/* The owner asked on 28 Dec 2026 for short puck-outs and pace nearer to real matches: men away from the play ease off, nobody
 * sprints to a dead ball, the side without the ball gets men behind it, and a second man covers the one who goes to the carrier. */
static void test_the_side_without_the_ball_gets_behind_it(void)
{
    double far_pace = 0, dead_pace = 0, behind = 0, cover = 0;
    long far_n = 0, dead_n = 0, deep_n = 0, cover_n = 0;
    for (int seed = 1; seed <= 20; seed++) {
        static GameState g;
        game_init(&g);
        g.rng = (unsigned)seed * 7919u;
        g.tactical_ai = g.ai_support = g.use_role_profiles = g.advantage_enabled = 1;
        game_start_half(&g, 1);
        for (int t = 0; t < 60 * 240; t++) {
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            int side = g.ball_team, deep = 0, men = 0;
            const GamePlayer *c = side >= 0 ? &g.players[side][g.ball_player] : NULL;
            float goal = side == 0 ? GAME_PITCH_LENGTH : 0.0f;
            int upfield = c && !g.restart_pending && fabsf(c->x - goal) > 45.0f && g.team_possession_time[side] > 1.0f, covered = 0;
            if (c && !g.restart_pending) deep = fabsf(c->x - goal) > 85.0f && g.team_possession_time[side] > 2.0f;
            for (int k = 0; k < 2; k++) for (int i = 1; i < GAME_TEAM_SIZE; i++) {
                const GamePlayer *m = &g.players[k][i];
                float v = hypotf(m->vel_x, m->vel_z), d = hypotf(m->x - g.ball.x, m->z - g.ball.z);
                if (m->off) continue;
                if (g.restart_pending && g.restart_type == GAME_RESTART_FREE && g.restart_walk_player != i && v > 0.3f) { dead_pace += v; dead_n++; }
                if (!g.restart_pending && side == 1 - k && d > 45.0f) { far_pace += v; far_n++; }
                if (deep && k != side) men += fabsf(m->x - goal) < fabsf(c->x - goal);
                if (upfield && k != side && d < 11.0f && fabsf(m->x - goal) < fabsf(c->x - goal) - 3.0f) covered = 1;
            }
            if (deep) { behind += men; deep_n++; }
            cover += covered; cover_n += upfield;
        }
    }
    printf("without the ball: far from it %.2f m/s, dead ball %.2f m/s, %.1f men behind it, a man in the gap %.0f%% of the time\n",
           far_pace / far_n, dead_pace / dead_n, behind / deep_n, 100 * cover / cover_n);
    /* before: 2.54, 4.25, 8.0 and 11%; now 1.60, 3.56, 8.7 and 21% */
    assert(far_pace / far_n < 2.0);
    assert(dead_pace / dead_n < 3.9);
    assert(behind / deep_n > 8.35);
    assert(cover / cover_n > 0.145);
}

/* The owner asked on 28 Dec 2026 for shooting as hard as in real matches. Counted here as scores against wides. */
static void test_shooting_is_as_hard_as_a_real_match(void)
{
    int scores = 0, wides = 0;
    for (int seed = 1; seed <= 30; seed++) {
        static GameState g;
        game_init(&g);
        g.rng = (unsigned)seed * 7919u;
        g.tactical_ai = g.ai_support = g.use_role_profiles = g.advantage_enabled = 1;
        game_start_half(&g, 1);
        for (int t = 0; t < 60 * 300; t++) {
            GameEvent was = g.event;
            float when = g.event_time;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (g.event == GAME_EVENT_WIDE && (was != GAME_EVENT_WIDE || g.event_time > when + 0.05f)) wides++;
        }
        for (int k = 0; k < 2; k++) scores += g.team_goals[k] + g.team_points[k];
    }
    printf("shooting: %d scores, %d wides, %.0f%% on target\n", scores, wides, 100.0 * scores / (scores + wides));
    assert(scores * 100 < (scores + wides) * 73);      /* was 81%, now 65% */
    assert(scores * 100 > (scores + wides) * 57);
}

/* The owner asked on 28 Dec 2026 for a player's own shots to be as hard as the computer's: further out, or with a man on
 * him, they can drift wide.  The shoot button aims at the middle of the goal, so that is what is struck here. */
static int own_shots_over(float metres, int marked, int is_free, int real_match)
{
    int over = 0;
    for (int shot = 0; shot < 400; shot++) {
        static GameState g;
        GameInput in = { 0 };
        GamePlayer *p;
        game_init(&g);
        g.rng = 1000u + (unsigned)shot * 7919u;
        g.tactical_ai = real_match;
        g.ball_team = 0; g.ball_player = g.selected_player = 9; g.has_ball = 1; g.ball_on_hurley = 1;
        p = &g.players[0][9];
        for (int i = 0; i < GAME_TEAM_SIZE; i++) { g.players[1][i].x = 20.0f; g.players[1][i].z = 80.0f; g.players[0][i].x = 20.0f; g.players[0][i].z = 5.0f; }
        p->x = GAME_PITCH_LENGTH - metres; p->z = GAME_PITCH_WIDTH * 0.5f;
        p->last_x = p->x; p->last_z = p->z;
        if (marked) { g.players[1][5].x = p->x - 2.0f; g.players[1][5].z = p->z; }
        if (is_free) { g.restart_pending = 1; g.restart_type = GAME_RESTART_FREE; g.restart_time = 0.0f; }
        g.ball.x = p->x; g.ball.z = p->z;
        p->facing_x = 1.0f; p->facing_z = 0.0f;
        in.kick = 1; in.power = fminf(fmaxf(metres / 46.0f, 0.45f), 1.0f); in.move_x = 0.02f;
        for (int t = 0; t < 200 && g.last_release_team < 0; t++) { game_update(&g, in, 1.0f / 60.0f); in.kick = 0; }
        {   /* where its line crosses the end line */
            float dx = GAME_PITCH_LENGTH - g.ball.x, z = g.ball.z + g.ball.velocity_z / fmaxf(g.ball.velocity_x, 0.01f) * dx;
            over += fabsf(z - GAME_PITCH_WIDTH * 0.5f) < GAME_GOAL_WIDTH * 0.5f;
        }
    }
    return over / 4;
}

static void test_own_shots_can_drift_wide(void)
{
    int near = own_shots_over(20.0f, 0, 0, 1), mid = own_shots_over(35.0f, 0, 0, 1), far = own_shots_over(55.0f, 0, 0, 1);
    int marked = own_shots_over(35.0f, 1, 0, 1), freed = own_shots_over(55.0f, 0, 1, 1), plain = own_shots_over(55.0f, 0, 0, 0);
    printf("own shots between the posts: 20 m %d%%, 35 m %d%%, 55 m %d%%, 35 m marked %d%%, 55 m free %d%%, exact aim %d%%\n",
           near, mid, far, marked, freed, plain);
    assert(plain == 100);               /* before: every one, from anywhere */
    assert(near > 84);
    assert(mid > 50 && mid < 70);
    assert(far > 30 && far < 50);
    assert(marked < mid - 4);
    assert(freed > 58 && freed < 80);
}

/* The owner asked on 2 Jan 2027 for midfielders to run less: they went hard for every loose ball two others were nearer to. */
static void test_only_the_nearest_men_chase_a_loose_ball(void)
{
    double mid = 0, hard = 0;
    long mid_n = 0, loose_n = 0;
    for (int seed = 1; seed <= 30; seed++) {
        static GameState g;
        game_init(&g);
        g.rng = (unsigned)seed * 7919u;
        g.tactical_ai = g.ai_support = g.use_role_profiles = g.advantage_enabled = 1;
        game_start_half(&g, 1);
        for (int t = 0; t < 60 * 240; t++) {
            int chase = g.ball_team < 0 && !g.restart_pending && !g.kickout_in_progress;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            chase = chase && g.ball_team < 0 && !g.restart_pending && !g.kickout_in_progress;
            loose_n += 2 * chase;
            for (int k = 0; k < 2; k++) for (int i = 1; i < GAME_TEAM_SIZE; i++) {
                float v = hypotf(g.players[k][i].vel_x, g.players[k][i].vel_z);
                if (g.players[k][i].off) continue;
                if (chase) hard += v > 5.0f;
                if (i == 7 || i == 8) { mid += fminf(v, 11.0f); mid_n++; }
            }
        }
    }
    printf("loose ball: %.1f men a side running hard for it; midfielders %.0f m a minute\n", hard / loose_n, 60 * mid / mid_n);
    /* Before, 2.6 men a side ran hard for every loose ball and a midfielder covered 208 m a minute. */
    assert(hard / loose_n < 1.9);
    assert(hard / loose_n > 0.9);       /* but somebody must still go for it */
    assert(60 * mid / mid_n < 190.0);
}

/* #831: passes chosen by what they were worth in our own matches have to be better than passes chosen by the rules. */
static void test_learned_passing_beats_the_rules(void)
{
    static GameState g;
    /* the average pass by hand and the average one struck, in our matches */
    static const float AVERAGE[2][PASS_FEATURES] = { { 0.22f, 0.06f, 0.62f, 0.79f, 0.44f, 0.31f, 0.73f, 0.26f, 0.36f, 0.79f, 0.18f, 0.16f },
                                                     { 0.76f, 0.53f, 0.62f, 0.63f, 0.34f, 0.39f, 0.69f, 0.18f, 0.44f, 0.72f, 0.43f, 0.14f } };
    static const struct { int action; float contact, duration; } REAL[5] = {
        { GAME_ACT_KICK, 0.5667f, 1.2f }, { GAME_ACT_KICKOUT, 1.2f, 1.7f }, { GAME_ACT_HANDPASS, 0.3f, 0.8f },
        { GAME_ACT_PICKUP, 0.0f, 1.0f }, { GAME_ACT_CATCH, 0.0f, 1.1f } };
    float was[5][2];
    int m, t, won = 0, lost = 0, by = 0;
    for (t = 0; t < 2; t++) {           /* what it learned makes sense: nearer goal is worth more, and so is a man with nobody in front of him */
        PassOption good = { 0 }, poor;
        memcpy(good.feature, AVERAGE[t], sizeof good.feature);
        poor = good;
        good.feature[4] = 0.20f; poor.feature[4] = 0.60f;
        assert(hurling_pass_worth(t, &good) > hurling_pass_worth(t, &poor) + 0.1f);
        memcpy(good.feature, AVERAGE[t], sizeof good.feature);
        poor = good;
        good.feature[9] = 1.0f; poor.feature[9] = 0.2f;
        assert(hurling_pass_worth(t, &good) > hurling_pass_worth(t, &poor));
    }
    game_init(&g);
    assert(g.learned_passing == 3);
    /* It learned with the swings as they are in the game. With the quicker built-in ones a strike gets there sooner, and it loses. */
    for (t = 0; t < 5; t++) {
        was[t][0] = game_action_contact(REAL[t].action); was[t][1] = game_action_duration(REAL[t].action);
        game_set_action_timing(REAL[t].action, REAL[t].contact, REAL[t].duration);
    }
    for (m = 0; m < 80; m++) {
        int side = m & 1, lead;
        game_init(&g);
        g.rng = (unsigned)(m + 500) * 7919u;
        g.tactical_ai = g.ai_support = g.use_role_profiles = g.advantage_enabled = 1;
        g.learned_passing = 1 << side;
        game_start_half(&g, 1);
        for (t = 0; t < 60 * 600; t++) game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
        lead = 3 * (g.team_goals[side] - g.team_goals[1 - side]) + g.team_points[side] - g.team_points[1 - side];
        won += lead > 0; lost += lead < 0; by += lead;
    }
    for (t = 0; t < 5; t++) game_set_action_timing(REAL[t].action, was[t][0], was[t][1]);
    printf("learned passing against the rules: won %d, lost %d of 80, %d points better in all\n", won, lost, by);
    fflush(stdout);
    assert(won > lost && by > 0);
}

int main(void)
{
    test_initial_state();
    test_point_scoring();
    test_goal_scoring();
    test_no_score_with_the_hand();
    test_official_guide_numbers();
    test_everyone_stands_off_a_free();
    test_defenders_foul_near_goal_comes_out_to_the_twenty();
    test_a_free_cannot_be_tapped_and_run();
    test_four_step_turnover();
    test_player_movement_anim_state();
    test_solo_balances_ball_on_hurley();
    test_team_and_player_selection();
    test_nearest_player_selection_tracks_the_ball();
    test_opponent_can_pick_up_a_loose_ball();
    test_home_player_must_foot_lift_a_ground_ball();
    test_home_ai_performs_ground_foot_pickup();
    test_high_field_catches_a_high_ball();
    test_cpu_opponent_jumps_for_a_high_ball();
    test_cpu_carrier_looks_for_forward_pass_under_pressure();
    test_cpu_takes_goal_opportunity();
    test_cpu_can_take_a_point_attempt();
    test_runners_have_inertia();
    test_far_men_do_not_sprint();
    test_tackle_wins_possession();
    test_cpu_tackles_home_carrier_after_closing_down();
    test_kick_curve_changes_ball_lateral_path();
    test_kicker_does_not_immediately_reclaim_own_kick();
    test_kick_types_have_distinct_trajectories();
    test_puckout_must_go_thirteen_metres();
    test_a_puckout_played_short_is_thrown_in();
    test_the_throw_in_goes_along_the_ground();
    test_puckouts_wait_for_the_twenty_to_clear();
    test_five_on_the_line_for_a_technical_free();
    test_the_ball_cannot_be_held_for_ever();
    test_charges_keeper_and_extra_time_subs();
    test_sideline_out_awards_opponent_kick_in();
    test_opponent_kick_in_awarded_to_home_team();
    test_non_scoring_endline_awards_defender();
    test_restart_player_stays_inside_pitch_bounds();
    test_strike_is_a_straight_red();
    test_dissent_moves_free_thirty_metres();
    test_black_card_sin_bin();
    test_black_card_denying_goal_chance_gives_penalty();
    test_a_puckout_catch_is_played_on();
    test_yellow_then_black_is_red();
    test_goalkeeper_can_catch_a_teammates_pass();
    test_goal_chance_zone();
    test_cpu_tackle_from_behind_is_a_free();
    test_cpu_chase_does_not_outrun_the_carrier();
    test_jockey_holds_goal_side();
    test_stamina_limits_a_long_sprint();
    test_breaking_ball_on_a_mistimed_jump();
    test_kickout_plan_moves_a_teammate();
    test_step_ring_and_overcarry();
    test_solo_resets_the_hand_carry_count();
    test_over_shoulder_tackle_is_a_free();
    test_hurling_keeper_open_play_save_and_rebound();
    test_hurling_goalpost_and_crossbar_rebound();
    test_hurling_shared_contract_adapter_parity();
    test_hurling_motion_bridge();
    test_square_ball_in_small_rectangle();
    test_hurling_advantage_play_on_and_callback();
    test_advantage_needs_a_man_who_is_away();
    test_a_man_running_to_meet_a_struck_pass_takes_it();
    test_passes_are_struck_and_frees_are_given();
    test_hurling_fixed_60hz_step_and_two_human_teams();
    test_hurling_county_and_role_profiles();
    test_hurling_substitutions_bench_blood_and_black_card();
    test_the_ball_goes_back_to_the_hand_only_to_be_played();
    test_substitutes_wait_for_a_break();
    test_hurling_extra_time_and_65m_shootout();
    test_hurling_throw_in_early_entry_infringement();
    test_hurling_sweeper_and_press_formations();
    test_hurling_smart_puckout_reads_open_wing();
    test_puckouts_and_close_points_come_off();
    test_nobody_teleports_at_restarts();
    test_hurling_assist_profiles();
    test_hurling_seeded_ai_match_pacing();
    test_the_side_without_the_ball_gets_behind_it();
    test_shooting_is_as_hard_as_a_real_match();
    test_only_the_nearest_men_chase_a_loose_ball();
    test_learned_passing_beats_the_rules();
    test_own_shots_can_drift_wide();
    test_hurling_legal_hook_and_block_down();
    test_contests_settle_when_the_hurley_arrives();
    test_a_lift_can_be_contested();
    test_a_high_ball_is_contested_in_the_air();
    test_an_unmarked_man_keeps_his_feet();
    test_a_shoulder_moves_the_carrier_but_not_the_ball();
    test_hurling_air_bat_doubling();
    test_hurling_jab_vs_roll_lift_and_ground_pull();
    {
        GameState game;
        GaaRenderConfig cfg = gaa_render_config_for_tier(GAA_RENDER_TIER_BROADCAST);
        GaaRenderSnapshot snap;
        game_init(&game);
        game.team_goals[0] = 2;
        game.team_points[0] = 14;
        game.ball_team = 0;
        game.ball_player = 9;
        game.ball_on_hurley = 1;
        game_build_render_snapshot(&game, 0.5f, &cfg, GAA_WEATHER_RAIN, 123.5f, 0.75f, &snap);
        assert(gaa_render_snapshot_valid(&snap));
        assert(snap.sport == GAA_SPORT_HURLING);
        assert(snap.team_goals[0] == 2 && snap.team_points[0] == 14);
        assert(snap.ball.on_hurley == 1);
        assert(snap.players[0][9].has_ball == 1);
        assert(snap.weather == GAA_WEATHER_RAIN);
        assert(snap.tier == GAA_RENDER_TIER_BROADCAST);
    }
    {
        /* #598: deterministic state hash & scorer attribution */
        GameState a, b;
        GameInput inA = {0}, inB = {0};
        float accA = 0.0f, accB = 0.0f;
        game_init(&a);
        game_init(&b);
        inA.move_x = 1.0f; inA.sprint = 1;
        inB.move_x = -1.0f;
        for (int s = 0; s < 60; s++) {
            game_step_fixed(&a, &inA, &inB, 1.0f / 60.0f, &accA);
            game_step_fixed(&b, &inA, &inB, 1.0f / 60.0f, &accB);
        }
        assert(game_state_hash(&a) == game_state_hash(&b));

        /* Scorer attribution on goal/point */
        game_init(&a);
        a.has_ball = 0; a.ball_team = a.ball_player = -1;
        a.last_release_team = 0; a.last_release_player = 13; a.last_release_action = GAME_ACT_KICK;
        a.ball.in_flight = 1; a.ball.x = GAME_PITCH_LENGTH - 0.1f; a.ball.z = GAME_PITCH_WIDTH * 0.5f;
        a.ball.height = 1.2f; a.ball.velocity_x = 18.0f; a.ball.velocity_y = 0.5f;
        game_update(&a, (GameInput){0}, 1.0f / 60.0f);
        assert(a.team_goals[0] == 1 && a.player_goals[0][13] == 1);
    }
    test_render_rate_30_vs_60();
    test_sports_fixed_step_conformance("hurling");
    test_sports_symmetry_gate();
    puts("Core game tests passed.");
    return 0;
}
