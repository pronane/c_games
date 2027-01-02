#include "game.h"
#include "shared_adapter.h"
#include "gaa_season.h"
#include "gaa_netplay.h"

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

    /* 2025/26 rules: over-carrying gives a free to the opposition */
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

static void test_solo_allows_next_bounce(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.last_was_bounce = 1;
    input.solo = 1;
    game_update(&game, input, 0.05f);
    assert(!game.last_was_bounce);

    input.solo = 0;
    { int k; for (k = 0; k < 6; k++) game_update(&game, input, 0.1f); } /* toe-tap finishes */
    input.bounce = 1;
    game_update(&game, input, 0.05f);
    assert(game.last_was_bounce);
    assert(game.event == GAME_EVENT_BOUNCED);
}

static void test_consecutive_bounce_is_foul(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.last_was_bounce = 1;
    input.bounce = 1;

    game_update(&game, input, 0.05f);

    /* 2025/26 rules: a second consecutive bounce is a free to the opposition */
    assert(!game.has_ball);
    assert(game.ball_team == 1 && game.restart_pending);
    assert(game.fouls == 1);
    assert(game.event == GAME_EVENT_ILLEGAL_BOUNCE);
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

    /* 60 frames, not 35: since #781 S2 the shipped ball flies through air, so a
     * 35 m shot takes about 1.72 s instead of 1.60 s and the old window closed
     * one frame before the ball crossed the line. */
    for (frame = 0; frame < 60 && game.team_points[1] == 0 &&
         game.team_goals[1] == 0; frame++)
        game_update(&game, input, 0.05f);

    assert(game.team_points[1] == 1);
    assert(game.team_goals[1] == 0);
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

/* GAA-1102: nobody loses the ball, or is fouled, by a tackler who has not reached him. */
static void test_tactical_tackles_land_at_contact(void)
{
    int seed, swings = 0, landed = 0, won = 0;
    for (seed = 0; seed < 60; ++seed) {
        GameState g;
        int t;
        game_set_teams(&g, 0, 1, 9);
        g.tactical_ai = g.ai_support = 1;
        game_start_half(&g, 1);
        g.rng = 1000u + (unsigned)seed * 7919u;
        g.ball_team = 0; g.ball_player = 9; g.has_ball = 1;
        for (t = 0; t < 30; ++t) {
            GamePlayer *p = &g.players[t / 15][t % 15];
            p->z = 2.0f + (float)(t % 15) * 1.5f;
            p->tackle_cooldown = 9.0f;
        }
        g.players[0][9].x = 62.0f; g.players[0][9].z = 60.0f; g.players[0][9].facing_x = 1.0f;
        g.players[1][4].x = 66.5f; g.players[1][4].z = 60.2f; g.players[1][4].facing_x = -1.0f;
        g.players[1][4].tackle_cooldown = 0.0f;
        g.players[0][9].last_x = 62.0f - 6.5f / 60.0f; g.players[0][9].last_z = 60.0f;    /* on the run */
        g.players[1][4].last_x = 66.5f + 3.0f / 60.0f; g.players[1][4].last_z = 60.2f;
        g.restart_pending = g.throw_in_active = 0; g.restart_type = GAME_RESTART_NONE; g.protect_time = 0.0f;
        g.ball.in_flight = 0;
        for (t = 0; t < 90; ++t) {
            GamePlayer before = g.players[1][4], carrier = g.players[0][9], *who = &g.players[1][4], *man = &g.players[0][9];
            int had = g.ball_team == 0 && g.ball_player == 9, busy = man->action == GAME_ACT_KICK || man->action == GAME_ACT_HANDPASS;
            float gap;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (before.action != GAME_ACT_TACKLE && who->action == GAME_ACT_TACKLE) swings++;
            if (!before.tackle_due || who->tackle_due) continue;
            gap = hypotf(who->x - man->x, who->z - man->z);
            if (had && !busy && (g.ball_team != 0 || man->stumble_time > carrier.stumble_time + 0.2f)) {
                landed++;
                won += g.ball_team != 0;
                assert(gap < 1.5f);
            }
            break;
        }
    }
    printf("tackles at contact: %d swings, %d landed, %d won the ball\n", swings, landed, won);
    assert(swings >= 30 && landed >= 15 && won >= 5 && won < swings);
}

/* GAA-1102: a carrier who is stopped draws defenders in, and it always ends in bounded time. */
static void test_held_up_carrier_draws_a_crowd(void)
{
    int seed, crowds = 0, passed = 0, longest = 0;
    for (seed = 0; seed < 40; ++seed) {
        GameState g;
        int t, most = 0;
        float top = 0.0f;
        game_set_teams(&g, 0, 1, 9);
        g.tactical_ai = g.ai_support = 1;
        game_start_half(&g, 1);
        g.rng = 1000u + (unsigned)seed * 7919u;
        g.restart_pending = g.throw_in_active = 0; g.restart_type = GAME_RESTART_NONE; g.protect_time = 0.0f;
        g.ball.in_flight = 0;
        g.ball_team = 0; g.ball_player = 9; g.has_ball = 1;
        g.players[0][9].x = g.players[0][9].last_x = 62.0f; g.players[0][9].z = g.players[0][9].last_z = 42.0f;
        g.players[1][4].x = g.players[1][4].last_x = 62.9f; g.players[1][4].z = g.players[1][4].last_z = 42.2f;
        g.players[1][5].x = g.players[1][5].last_x = 70.0f; g.players[1][5].z = g.players[1][5].last_z = 48.0f;
        g.players[1][6].x = g.players[1][6].last_x = 69.0f; g.players[1][6].z = g.players[1][6].last_z = 36.0f;
        g.players[0][9].held_time = 2.6f;
        for (t = 0; t < 240 && g.players[0][9].held_time > 0.0f; ++t) {
            int i, ring = 0;
            const GamePlayer *c = &g.players[0][9];
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            for (i = 1; i < GAME_TEAM_SIZE; ++i)
                if (hypotf(g.players[1][i].x - c->x, g.players[1][i].z - c->z) < 1.8f) ring++;
            if (ring > most) most = ring;
            if (t > 40) top = fmaxf(top, hypotf(c->vel_x, c->vel_z));
        }
        if (t > longest) longest = t;
        crowds += most >= 2;
        passed += g.players[0][9].action == GAME_ACT_HANDPASS;
        assert(top < 3.0f);
    }
    printf("held up: %d of 40 drew a second man in, %d got a pass away, longest %.1f s\n", crowds, passed, longest / 60.0f);
    assert(crowds >= 15 && passed >= 10 && passed < 40 && longest <= 160);
}

/* A person's own tackle lands the same way: no ball won or free given from an arm's length away, and a
 * good one that is ridden stops the man for others to close on. */
static void test_human_tackle_lands_at_contact(void)
{
    int seed, swings = 0, won = 0, frees = 0, held = 0, furthest = 0;
    for (seed = 0; seed < 300; ++seed) {
        GameState g;
        GamePlayer *who, *man;
        int t;
        game_set_teams(&g, 0, 1, 9);
        g.tactical_ai = g.ai_support = 1;
        game_start_half(&g, 1);
        g.rng = 1000u + (unsigned)seed * 7919u;
        for (t = 0; t < 30; ++t) {
            GamePlayer *p = &g.players[t / 15][t % 15];
            p->z = 2.0f + (float)(t % 15) * 1.5f;
            p->tackle_cooldown = 9.0f;
        }
        g.ball_team = 1; g.ball_player = 9; g.has_ball = 0;
        who = &g.players[0][5]; man = &g.players[1][9];
        g.selected_player = 5;
        man->x = 78.0f; man->z = 60.0f; man->facing_x = -1.0f; man->facing_z = 0.0f;
        man->last_x = man->x + 6.0f / 60.0f; man->last_z = man->z;
        who->x = 75.8f; who->z = 60.2f; who->facing_x = 1.0f; who->facing_z = 0.0f;
        who->last_x = who->x; who->last_z = who->z;
        who->tackle_cooldown = 0.0f;
        g.restart_pending = g.throw_in_active = 0; g.restart_type = GAME_RESTART_NONE; g.protect_time = 0.0f;
        g.ball.in_flight = 0; g.ball.x = man->x; g.ball.z = man->z;
        for (t = 0; t < 40; ++t) {
            GameInput in = { 0 };
            int frees_before = g.fouls;
            in.tackle = t == 0;
            game_update(&g, in, 1.0f / 60.0f);
            if (t == 0) {
                if (who->action != GAME_ACT_TACKLE) break;      /* the CPU got it away first */
                swings++;
                assert(g.ball_team == 1 && g.fouls == frees_before);   /* the press alone settles nothing */
            }
            if (g.ball_team != 1 || g.fouls != frees_before || man->held_time > 0.0f) {
                float gap = hypotf(who->x - man->x, who->z - man->z);
                if (gap > 1.5f) furthest++;
                won += g.ball_team == 0 && !g.restart_pending;
                frees += g.fouls != frees_before;
                held += man->held_time > 0.0f;
                break;
            }
            if (!who->tackle_due) break;
        }
    }
    printf("human tackles: %d swings, %d won, %d held the man up, %d frees\n", swings, won, held, frees);
    assert(swings > 200 && furthest == 0);
    assert(won * 4 > swings && won * 4 < swings * 3);       /* worth pressing, never a certainty */
    assert(held > 10 && frees > 5 && frees * 5 < swings);
}

static void test_missed_cpu_tackle_keeps_off_ball_support(void)
{
    GameState g;
    GameInput idle = {0};
    game_init(&g);
    int f;
    g.rng = 2u; /* deterministic: he rides the frontal tackle */
    g.ai_support = 1;
    g.tactical_ai = 1;
    g.enforce_three_v_three = 0;
    g.selected_player = 9;
    g.ball_team = 0; g.ball_player = 9; g.has_ball = 1;
    g.team_tackle_time[1] = 0.70f;
    for (int t = 0; t < 2; ++t) {
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            g.players[t][i].x = t ? 130.0f : 10.0f;
            g.players[t][i].z = 2.0f + i * 5.0f;
        }
    }
    g.players[0][9].x = 70.0f; g.players[0][9].z = 42.0f;
    g.players[0][9].facing_x = 1.0f; g.players[0][9].facing_z = 0.0f;
    g.players[0][8].x = 65.0f; g.players[0][8].z = 42.0f;
    g.players[0][7].x = 60.0f; g.players[0][7].z = 42.0f;
    g.players[1][4].x = 71.4f; g.players[1][4].z = 42.0f;
    g.players[1][4].facing_x = -1.0f; g.players[1][4].facing_z = 0.0f;
    g.ball.x = 70.0f; g.ball.z = 42.0f;
    game_update(&g, idle, 1.0f / 60.0f);
    assert(g.players[1][4].action == GAME_ACT_TACKLE);
    assert(g.players[1][4].tackle_cooldown > 1.0f);
    assert(g.ball_team == 0 && g.ball_player == 9 && !g.restart_pending);
    /* The swing starts a stride away; nothing is settled until it lands (GAA-1102). */
    assert(g.event == GAME_EVENT_NONE && g.rng == 2u && g.players[1][4].tackle_due == 1);
    assert(g.players[0][8].ai_intent == GAME_AI_SUPPORT_CLOSE);
    assert(g.players[0][7].ai_intent == GAME_AI_SUPPORT_DEEP);
    for (f = 0; f < 15 && g.players[1][4].tackle_due; ++f)
        game_update(&g, idle, 1.0f / 60.0f);
    assert(!g.players[1][4].tackle_due && g.rng == 1017233273u);       /* one roll, at contact */
    assert(hypotf(g.players[1][4].x - g.players[0][9].x, g.players[1][4].z - g.players[0][9].z) < 1.35f);
    assert(g.ball_team == 0 && g.ball_player == 9 && !g.restart_pending && g.event == GAME_EVENT_NONE);
    assert(g.players[0][8].ai_intent == GAME_AI_SUPPORT_CLOSE);
    assert(g.players[0][7].ai_intent == GAME_AI_SUPPORT_DEEP);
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

static void test_kickout_must_clear_arc_before_pickup(void)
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
        input = (GameInput){0};
        if (kick_type == 0) input.kick = 1;
        else if (kick_type == 1) input.kick_high = 1;
        else if (kick_type == 2) input.kick_low = 1;
        else input.kick_long = 1;

        game_update(&game, input, 0.05f);

        assert(game.kickout_in_progress);
        assert(game.ball_team == -1);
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
        /* 2025/26: the kick-out must pass the 40m arc, else free to the opposition */
        assert(!game.kickout_in_progress);
        assert(game.ball.x >= GAME_SCORING_ARC || game.event == GAME_EVENT_KICKOUT_SHORT ||
               game.ball_team == 1 /* opposition may intercept inside the arc */);
    }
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

    /* wide: kick-out by the goalkeeper from the 20m line */
    assert(game.event == GAME_EVENT_WIDE);
    assert(game.ball_team == 0);
    assert(game.ball_player == 0);
    assert(game.restart_pending);
    assert(game.ball.x > GAME_KICKOUT_LINE - 0.5f && game.ball.x < GAME_KICKOUT_LINE + 0.5f);

    /* defender put it wide: 45 to the attackers */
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
    assert(game.event == GAME_EVENT_FORTY_FIVE);
    assert(game.ball_team == 1);
    assert(game.ball.x > 44.0f && game.ball.x < 46.0f);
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
    assert(game.restart_pending && game_restart_team(&game) == 1);
    assert(game_players_on(&game, 0) == 14);
    assert(game.selected_player != offender);
}

static void test_dissent_moves_free_fifty_metres(void)
{
    GameState game;
    GameInput input = {0};
    int i;
    game_init(&game);
    game.dissent_chance = 1.0f;
    setup_carrier_near_selected(&game, 60.0f, 40.0f);
    input.special = 1;
    game_update(&game, input, 1.0f / 60.0f);
    input.special = 0;
    for (i = 0; i < 40; i++) game_update(&game, input, 1.0f / 60.0f);
    assert(game.ball_team == 1 && game.restart_pending);
    assert(fabsf(game.ball.x - 13.0f) < 0.5f);        /* 60 - 50 = 10, capped at the 13m line */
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
    assert(black_card_tackle(&game, 70.0f, 40.0f, 0));
    offender = game.card_player;
    assert(game.card_team == 0);
    assert(game.players[0][offender].off == 1);
    assert(game.players[0][offender].sin_bin > 599.0f);
    assert(game.event == GAME_EVENT_BLACK_CARD);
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

static void test_yellow_then_black_is_red(void)
{
    GameState game;
    assert(black_card_tackle(&game, 70.0f, 40.0f, 1));
    assert(game.card_type == GAME_CARD_RED && game.card_second_yellow);
    assert(game.players[0][game.card_player].off == 2);
    assert(game.event == GAME_EVENT_SECOND_YELLOW);
}

static void test_advanced_mark(void)
{
    GameState game;
    GameInput input = {0};
    GamePlayer *me;
    game_init(&game);
    me = &game.players[0][game.selected_player];
    me->x = 125.0f; me->z = 42.0f;
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 124.0f; game.ball.z = 42.0f; game.ball.height = 2.0f;
    game.ball.velocity_x = 10.0f; game.ball.velocity_z = 0.0f; game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 1; game.kick_origin_x = 90.0f; game.kick_origin_z = 42.0f;
    game.last_release_team = 0; game.last_release_player = 4; game.last_touch_team = 0;
    input.high_field = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_ADVANCED_MARK);
    assert(game.restart_pending && game.restart_type == GAME_RESTART_FREE);
    assert(game.ball_team == 0 && game.mark_play_on);
}

static void test_back_pass_to_keeper_is_a_free(void)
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
    game.kick_clean = 0; game.kick_origin_x = 45.0f; game.kick_origin_z = 42.5f;
    game.last_release_team = 0; game.last_release_player = 5; game.last_touch_team = 0;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_BACK_PASS);
    assert(game.ball_team == 1 && game.restart_pending);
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

static void test_advanced_mark_requires_inside_20m(void)
{
    GameState game;
    GameInput input = {0};
    GamePlayer *me;
    game_init(&game);
    me = &game.players[0][game.selected_player];
    me->x = 100.0f; me->z = 40.0f;          /* 40 m from goal: inside 45, outside 20 -> NO mark */
    for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[1][i].x = 20.0f;
        game.players[1][i].z = 10.0f;
    }
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 99.0f; game.ball.z = 40.0f; game.ball.height = 2.0f;
    game.ball.velocity_x = 8.0f; game.ball.velocity_y = 0.0f; game.ball.in_flight = 1;
    game.kick_clean = 1; game.kick_origin_x = 70.0f; game.kick_origin_z = 40.0f;
    game.last_release_team = 0; game.last_release_player = 4; game.last_touch_team = 0;
    input.high_field = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_HIGH_FIELD);
    assert(!game.mark_play_on);

    /* Inside the 20m line (x=122 => 18m from goal) from >=45m and >=20m travel -> Advanced Mark */
    game_init(&game);
    me = &game.players[0][game.selected_player];
    me->x = 122.0f; me->z = 40.0f;
    for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[1][i].x = 20.0f;
        game.players[1][i].z = 10.0f;
    }
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 121.0f; game.ball.z = 40.0f; game.ball.height = 2.0f;
    game.ball.velocity_x = 8.0f; game.ball.velocity_y = 0.0f; game.ball.in_flight = 1;
    game.kick_clean = 1; game.kick_origin_x = 70.0f; game.kick_origin_z = 40.0f;
    game.last_release_team = 0; game.last_release_player = 4; game.last_touch_team = 0;
    input.high_field = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_ADVANCED_MARK);
    assert(game.mark_play_on && game.mark_clock > 14.0f);
    assert(game.restart_pending);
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
    static const int want[3] = {
        GAME_RING_NORMAL, GAME_RING_ORANGE, GAME_RING_RED
    };
    game_init(&game);
    assert(game.solo_rhythm == 0);
    park_defence(&game);
    game.players[0][game.selected_player].x = 28.0f;
    game.players[0][game.selected_player].z = 40.0f;
    input.move_x = 1.0f;
    for (step = 2; step <= GAME_CARRY_STEPS; step++) {
        for (guard = 0; guard < 80 && game.steps_carried < step && game.fouls == 0; guard++)
            game_update(&game, input, 0.05f);
        assert(game.steps_carried == step);
        assert(game_step_ring(&game) == want[step - 2]);
        assert(game.fouls == 0);
        assert(game.has_ball);
    }
    for (guard = 0; guard < 40 && game.event != GAME_EVENT_FOUR_STEPS; guard++)
        game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_FOUR_STEPS);
    assert(game.fouls == 1);
    assert(!game.has_ball);
    assert(game.ball_team == 1 && game.restart_pending);
    assert(strcmp(game_event_text(game.event), "Free - overcarrying (too many steps)") == 0);
}

static void test_solo_and_bounce_reset_the_count(void)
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
    for (guard = 0; guard < 16; guard++) game_update(&game, input, 0.05f);
    input.move_x = 1.0f;
    for (guard = 0; guard < 80 && game.steps_carried < 2; guard++)
        game_update(&game, input, 0.05f);
    assert(game.steps_carried >= 2);
    assert(game.has_ball);
    input.move_x = 0.0f;
    input.bounce = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_BOUNCED);
    assert(game.last_was_bounce);
    assert(game.steps_carried == 0);
    assert(game.step_time == 0.0f);
}

static void test_solo_rhythm_helper_is_off(void)
{
    GameState game;
    GameInput input = {0};
    int who;
    game_init(&game);
    assert(game.solo_rhythm == 0);
    assert(!game_solo_rhythm_due(&game));
    park_defence(&game);
    who = game.selected_player;
    game.players[0][who].x = 40.0f;
    game.players[0][who].z = 42.0f;
    game.steps_carried = 4;
    game.step_time = 0.0f;
    assert(game_solo_rhythm_due(&game));
    assert(game_step_ring(&game) == GAME_RING_RED);
    input.move_x = 1.0f;
    game_update(&game, input, 0.05f);
    assert(game.event != GAME_EVENT_BOUNCED);
    assert(game.event != GAME_EVENT_SOLOED);
    assert(game.steps_carried >= 4);
    assert(game.has_ball);
    game.solo_rhythm = 1;
    game.steps_carried = 4;
    game.step_time = 0.0f;
    game.players[0][who].action = GAME_ACT_NONE;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_BOUNCED);
    assert(game.steps_carried == 0);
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

typedef struct ReleaseProbe { int count, action, team, player; GameBall ball; } ReleaseProbe;
static void observe_release(const GameState *g, int team, int player, int action, void *user)
{
    ReleaseProbe *probe = (ReleaseProbe *)user;
    probe->count++; probe->team = team; probe->player = player;
    probe->action = action; probe->ball = g->ball;
}

static void test_release_observer_does_not_drive_physics(void)
{
    const int actions[] = {GAME_ACT_HANDPASS, GAME_ACT_KICK};
    for (int a = 0; a < 2; ++a) {
        GameState observed, plain; GameInput input = {0}; ReleaseProbe probe = {0};
        float original_contact = game_action_contact(actions[a]);
        float original_duration = game_action_duration(actions[a]);
        int who;
        game_set_action_timing(actions[a], .12f, .6f);
        game_init(&observed); who = observed.ball_player;
        observed.enforce_three_v_three = 0;
        observed.players[0][who].x = 70; observed.players[0][who].z = 42;
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            observed.players[1][i].x = 130; observed.players[1][i].z = 75;
        }
        observed.players[0][who].action = actions[a];
        observed.players[0][who].action_time = 0;
        observed.players[0][who].action_released = 0;
        observed.players[0][who].release_dx = 1; observed.players[0][who].release_dz = 0;
        observed.players[0][who].release_speed = 13; observed.players[0][who].release_lift = 2;
        observed.players[0][who].release_event = GAME_EVENT_HANDPASSED;
        plain = observed;
        observed.on_release = observe_release; observed.user = &probe;
        for (int i = 0; i < 8; ++i) {
            game_update(&observed, input, .05f); game_update(&plain, input, .05f);
            assert(probe.count == (i < 2 ? 0 : 1));
            assert(observed.ball.x == plain.ball.x && observed.ball.z == plain.ball.z);
            assert(observed.ball.height == plain.ball.height && observed.ball.velocity_x == plain.ball.velocity_x);
            assert(observed.ball_team == plain.ball_team && observed.event == plain.event);
        }
        assert(probe.count == 1 && probe.team == 0 && probe.player == who && probe.action == actions[a]);
        assert(fabsf(probe.ball.x - (observed.players[0][who].x + .6f)) < .1f);
        /* The observer must see the sim's own hand-off height, whatever it is: a kick is
         * struck at shin height (0.28 m, #692) while a handpass still leaves at 0.6 m. */
        {
            float expect_h = actions[a] == GAME_ACT_KICK ? GAME_BALL_REST + .17f : .6f;
            assert(fabsf(probe.ball.height - expect_h) < 1e-6f);
        }
        game_set_action_timing(actions[a], original_contact, original_duration);
    }
}

static void test_release_cancelled_when_possession_lost(void)
{
    GameState g; GameInput input = {0}; ReleaseProbe probe = {0};
    float contact = game_action_contact(GAME_ACT_HANDPASS);
    float duration = game_action_duration(GAME_ACT_HANDPASS);
    game_set_action_timing(GAME_ACT_HANDPASS, .12f, .6f);
    game_init(&g);
    int who = g.ball_player;
    g.on_release = observe_release; g.user = &probe;
    g.players[0][who].action = GAME_ACT_HANDPASS;
    g.players[0][who].action_released = 0;
    g.players[0][who].action_time = 0;
    g.ball_team = -1; g.ball_player = -1; g.ball.in_flight = 1;
    for (int i = 0; i < 5; ++i) game_update(&g, input, .05f);
    assert(probe.count == 0 && g.players[0][who].action_released);
    game_set_action_timing(GAME_ACT_HANDPASS, contact, duration);
}

/* Deterministic kick-out input/plan baseline. The AI can still intercept later;
 * this tests the queued restart and launch, not the tactical quality of runs. */
static void test_kickout_plans_release_at_multiple_rates(void)
{
    const int fps[] = {30, 60, 120};
    float old_contact = game_action_contact(GAME_ACT_KICKOUT);
    float old_duration = game_action_duration(GAME_ACT_KICKOUT);
    float launch_x[3] = {0}, launch_z[3] = {0};
    game_set_action_timing(GAME_ACT_KICKOUT, .20f, .70f);
    for (int plan = 1; plan <= 3; ++plan) for (int rate = 0; rate < 3; ++rate) {
        GameState g; GameInput in = {0}; ReleaseProbe probe = {0};
        float dt = 1.0f / fps[rate];
        game_init(&g); g.enforce_three_v_three = 0;
        g.selected_player = 0; g.ball_team = 0; g.ball_player = 0; g.has_ball = 1;
        g.players[0][0].x = GAME_KICKOUT_LINE;
        g.players[0][0].z = GAME_PITCH_WIDTH * .5f;
        g.ball.x = g.players[0][0].x; g.ball.z = g.players[0][0].z;
        g.restart_pending = 1; g.restart_type = GAME_RESTART_KICKOUT;
        g.on_release = observe_release; g.user = &probe;
        in.kickout_plan = plan; in.kick = 1;
        game_update(&g, in, dt);
        assert(g.kickout_plan == plan && g.players[0][0].action == GAME_ACT_KICKOUT);
        assert(probe.count == 0 && g.restart_pending);
        in = (GameInput){0};
        for (int frame = 0; frame < fps[rate] && !probe.count; ++frame) game_update(&g, in, dt);
        assert(probe.count == 1 && probe.action == GAME_ACT_KICKOUT && probe.team == 0 && probe.player == 0);
        assert(probe.ball.in_flight && isfinite(probe.ball.velocity_x) && isfinite(probe.ball.velocity_z));
        assert(!g.restart_pending && g.kickout_in_progress);
        if (rate == 0) { launch_x[plan-1] = probe.ball.velocity_x; launch_z[plan-1] = probe.ball.velocity_z; }
        else {
            assert(fabsf(probe.ball.velocity_x - launch_x[plan-1]) < 1e-4f);
            assert(fabsf(probe.ball.velocity_z - launch_z[plan-1]) < 1e-4f);
        }
        for (int frame = 0; frame < fps[rate] / 4; ++frame) game_update(&g, in, dt);
        assert(probe.count == 1);
    }
    assert(launch_z[0] < 0 && launch_z[2] > 0);
    assert(fabsf(launch_z[1]) < 1e-4f);
    game_set_action_timing(GAME_ACT_KICKOUT, old_contact, old_duration);
    puts("kickout plans: one launch each at 30/60/120 Hz, direction stable");
}

static void test_release_subtick_flight_rate_independence(void)
{
    const int fps[] = {30, 60, 120};
    float old_contact = game_action_contact(GAME_ACT_KICK);
    float old_duration = game_action_duration(GAME_ACT_KICK);
    float bx[3] = {0}, bh[3] = {0};
    game_apply_canonical_action_timing();
    for (int rate = 0; rate < 3; ++rate) {
        GameState g; GameInput in = {0};
        float dt = 1.0f / fps[rate];
        int steps = fps[rate] / 2; /* exactly 0.50s total */
        game_init(&g); g.enforce_three_v_three = 0;
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            if (i != g.ball_player) { g.players[0][i].x = 5; g.players[0][i].z = 80; }
            g.players[1][i].x = 135; g.players[1][i].z = 80;
        }
        g.players[0][g.ball_player].x = 70.0f;
        g.players[0][g.ball_player].z = 42.0f;
        in.kick = 1;
        game_update(&g, in, dt);
        in.kick = 0;
        for (int s = 0; s < steps; ++s) game_update(&g, in, dt);
        assert(g.ball.in_flight);
        bx[rate] = g.ball.x;
        bh[rate] = g.ball.height;
    }
    assert(fabsf(bx[0] - bx[2]) < 0.05f && fabsf(bx[1] - bx[2]) < 0.03f);
    assert(fabsf(bh[0] - bh[2]) < 0.02f && fabsf(bh[1] - bh[2]) < 0.01f);
    game_set_action_timing(GAME_ACT_KICK, old_contact, old_duration);
}

/* Human-controlled away players must not be assigned off-ball AI jobs. */
static void test_away_human_support_respects_control(void)
{
    GameState g;
    GameInput idle = {0};
    game_init(&g);
    g.ai_support = 1;
    g.enforce_three_v_three = 0;
    g.team_selected[1] = 8;
    g.ball_team = 1; g.ball_player = 9; g.has_ball = 0;
    g.players[1][9].x = 70.0f; g.players[1][9].z = 42.0f;
    g.ball.x = 70.0f; g.ball.z = 42.0f;
    for (int t = 0; t < 2; ++t)
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            if (t == 1 && i == 9) continue;
            g.players[t][i].x = t ? 120.0f : 10.0f;
            g.players[t][i].z = 10.0f + (float)i * 4.0f;
        }
    g.players[1][8].x = 75.0f; g.players[1][8].z = 42.0f;
    g.players[1][7].x = 80.0f; g.players[1][7].z = 42.0f;
    GameState cpu = g;
    game_update_two(&g, &idle, &idle, 1.0f / 60.0f);
    assert(g.players[1][8].x == 75.0f && g.players[1][8].z == 42.0f);
    assert(g.players[1][8].ai_intent != GAME_AI_SUPPORT_CLOSE);
    assert(g.players[1][7].ai_intent == GAME_AI_SUPPORT_CLOSE);
    game_update_two(&cpu, &idle, NULL, 1.0f / 60.0f);
    assert(cpu.players[1][8].ai_intent == GAME_AI_SUPPORT_CLOSE);
}

static void test_away_human_half_cover_respects_control(void)
{
    GameState g;
    GameInput idle = {0};
    int covers = 0;
    game_init(&g);
    g.ai_support = 1;
    g.enforce_three_v_three = 1;
    g.team_selected[1] = 8;
    g.ball_team = 0; g.ball_player = 9; g.has_ball = 0;
    for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
        g.players[0][i].x = 5.0f; g.players[0][i].z = 2.0f + i * 5.0f;
        g.players[1][i].x = 50.0f; g.players[1][i].z = 2.0f + i * 5.0f;
    }
    g.players[1][8].x = 72.0f; g.players[1][8].z = 42.0f;
    g.ball.x = g.players[0][9].x; g.ball.z = g.players[0][9].z;
    game_update_two(&g, &idle, &idle, 1.0f / 60.0f);
    assert(g.players[1][8].x == 72.0f && g.players[1][8].z == 42.0f);
    for (int i = 1; i < GAME_TEAM_SIZE; ++i)
        if (g.players[1][i].ai_intent == GAME_AI_CARRY_HOLD_HALF) ++covers;
    assert(covers > 0);
}

/* A saved home selection must not reserve a player in CPU-controlled games. */
static void test_cpu_home_selected_player_can_support_and_press(void)
{
    GameState g, human;
    GameInput idle = {0};
    game_init(&g);
    g.ai_support = 1; g.enforce_three_v_three = 0;
    g.selected_player = 8;
    g.ball_team = 0; g.ball_player = 9; g.has_ball = 0;
    for (int t = 0; t < 2; ++t)
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            g.players[t][i].x = t ? 130.0f : 10.0f;
            g.players[t][i].z = 10.0f + i * 4.0f;
        }
    g.players[0][9].x = 70.0f; g.players[0][9].z = 42.0f;
    g.players[0][8].x = 65.0f; g.players[0][8].z = 42.0f;
    g.players[0][7].x = 60.0f; g.players[0][7].z = 42.0f;
    g.ball.x = 70.0f; g.ball.z = 42.0f;
    human = g;
    game_update_two(&g, NULL, &idle, 1.0f / 60.0f);
    game_update_two(&human, &idle, &idle, 1.0f / 60.0f);
    assert(g.players[0][8].ai_intent == GAME_AI_SUPPORT_CLOSE);
    assert(human.players[0][8].x == 65.0f && human.players[0][8].z == 42.0f);
    assert(human.players[0][7].ai_intent == GAME_AI_SUPPORT_CLOSE);

    game_init(&g);
    g.selected_player = 8; g.ai_support = 1; g.enforce_three_v_three = 0;
    g.ball_team = 1; g.ball_player = 9; g.has_ball = 0;
    for (int t = 0; t < 2; ++t)
        for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
            g.players[t][i].x = t ? 130.0f : 10.0f;
            g.players[t][i].z = 10.0f + i * 4.0f;
        }
    g.players[1][9].x = 70.0f; g.players[1][9].z = 42.0f;
    g.players[0][8].x = 65.0f; g.players[0][8].z = 42.0f;
    g.players[0][7].x = 60.0f; g.players[0][7].z = 42.0f;
    g.ball.x = 70.0f; g.ball.z = 42.0f;
    human = g;
    game_update_two(&g, NULL, &idle, 1.0f / 60.0f);
    game_update_two(&human, &idle, &idle, 1.0f / 60.0f);
    assert(g.players[0][8].ai_intent == GAME_AI_PRESS_CARRIER);
    assert(human.players[0][8].x == 65.0f && human.players[0][8].z == 42.0f);
    assert(human.players[0][7].ai_intent == GAME_AI_PRESS_CARRIER);
}

static void test_cpu_home_selected_player_can_cover_half(void)
{
    GameState g, human;
    GameInput idle = {0};
    game_init(&g);
    g.ai_support = 1; g.enforce_three_v_three = 1; g.selected_player = 8;
    g.ball_team = 1; g.ball_player = 9; g.has_ball = 0;
    for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
        g.players[0][i].x = 90.0f; g.players[0][i].z = 2.0f + i * 5.0f;
        g.players[1][i].x = 135.0f; g.players[1][i].z = 2.0f + i * 5.0f;
    }
    g.players[0][8].x = 68.0f; g.players[0][8].z = 42.0f;
    g.ball.x = g.players[1][9].x; g.ball.z = g.players[1][9].z;
    human = g;
    game_update_two(&g, NULL, &idle, 1.0f / 60.0f);
    game_update_two(&human, &idle, &idle, 1.0f / 60.0f);
    assert(g.players[0][8].ai_intent == GAME_AI_CARRY_HOLD_HALF);
    assert(g.players[0][8].x < 68.0f);
    assert(human.players[0][8].x == 68.0f && human.players[0][8].z == 42.0f);
}

static void test_tactical_ai_shape_and_support(void)
{
    GameState g;
    GameInput in = {0};
    int i, close_sup = 0, deep_sup = 0, pressers = 0, markers = 0;
    int own0 = 0, opp0 = 0, own1 = 0, opp1 = 0;
    game_init(&g);
    g.ai_support = 1;
    g.enforce_three_v_three = 1;
    g.selected_player = -1;
    g.ball_team = 0;
    g.ball_player = 8;
    g.has_ball = 0;
    g.players[0][8].x = 75.0f;
    g.players[0][8].z = 36.0f;
    g.ball.x = 75.0f;
    g.ball.z = 36.0f;
    for (i = 0; i < 10; ++i) game_update(&g, in, 0.05f);
    assert(g.ball_team == 0 && g.ball_player == 8);
    for (i = 1; i < GAME_TEAM_SIZE; ++i) {
        if (g.players[0][i].ai_intent == GAME_AI_SUPPORT_CLOSE) {
            float d = sqrtf((g.players[0][i].x - g.players[0][8].x) * (g.players[0][i].x - g.players[0][8].x) +
                            (g.players[0][i].z - g.players[0][8].z) * (g.players[0][i].z - g.players[0][8].z));
            assert(d <= 14.5f);
            close_sup++;
        }
        if (g.players[0][i].ai_intent == GAME_AI_SUPPORT_DEEP) deep_sup++;
        if (g.players[1][i].ai_intent == GAME_AI_PRESS_CARRIER) pressers++;
        if (g.players[1][i].ai_intent == GAME_AI_MARK_GOALSIDE) markers++;
        if (g.players[0][i].x < GAME_PITCH_LENGTH * 0.5f) own0++; else opp0++;
        if (g.players[1][i].x > GAME_PITCH_LENGTH * 0.5f) own1++; else opp1++;
    }
    assert(close_sup == 1 && deep_sup == 1);
    assert(pressers == 1); /* no swarm on carrier */
    assert(markers >= 1);
    assert(own0 >= 3 && opp0 >= 3 && own1 >= 3 && opp1 >= 3);
}

static void test_tactical_ai_mirror_symmetry(void)
{
    GameState a, b;
    GameInput in = {0};
    int i, t;
    game_init(&a);
    game_init(&b);
    a.ai_support = b.ai_support = 1;
    a.enforce_three_v_three = b.enforce_three_v_three = 1;
    a.selected_player = b.selected_player = -1;
    a.has_ball = b.has_ball = 0;
    /* Mirrored loose-ball contest + formation: Team 0 in state A mirrors Team 1 in state B. */
    a.ball_team = -1; a.ball_player = -1; a.last_touch_team = 0;
    a.ball.x = 62.0f; a.ball.z = 30.0f;
    b.ball_team = -1; b.ball_player = -1; b.last_touch_team = 1;
    b.ball.x = GAME_PITCH_LENGTH - 62.0f; b.ball.z = GAME_PITCH_WIDTH - 30.0f;
    for (i = 0; i < GAME_TEAM_SIZE; ++i) {
        b.players[1][i].x = GAME_PITCH_LENGTH - a.players[0][i].x;
        b.players[1][i].z = GAME_PITCH_WIDTH - a.players[0][i].z;
        b.players[0][i].x = GAME_PITCH_LENGTH - a.players[1][i].x;
        b.players[0][i].z = GAME_PITCH_WIDTH - a.players[1][i].z;
    }
    for (t = 0; t < 5; ++t) {
        game_update(&a, in, 0.04f);
        game_update(&b, in, 0.04f);
    }
    for (i = 1; i < GAME_TEAM_SIZE; ++i) {
        assert(a.players[0][i].ai_intent == b.players[1][i].ai_intent);
        assert(fabsf((a.players[0][i].x + b.players[1][i].x) - GAME_PITCH_LENGTH) < 1e-3f);
        assert(fabsf((a.players[0][i].z + b.players[1][i].z) - GAME_PITCH_WIDTH) < 1e-3f);
    }
    /* Mirrored possession support: Team 0 carrying in state A vs Team 1 carrying in state B. */
    game_init(&a); game_init(&b);
    a.ai_support = b.ai_support = 1; a.enforce_three_v_three = b.enforce_three_v_three = 1;
    a.selected_player = b.selected_player = -1; a.has_ball = b.has_ball = 0;
    a.ball_team = 0; a.ball_player = 7; a.players[0][7].x = 62.0f; a.players[0][7].z = 30.0f;
    a.ball.x = 62.0f; a.ball.z = 30.0f;
    b.ball_team = 1; b.ball_player = 7;
    for (i = 0; i < GAME_TEAM_SIZE; ++i) {
        b.players[1][i].x = GAME_PITCH_LENGTH - a.players[0][i].x;
        b.players[1][i].z = GAME_PITCH_WIDTH - a.players[0][i].z;
        b.players[0][i].x = GAME_PITCH_LENGTH - a.players[1][i].x;
        b.players[0][i].z = GAME_PITCH_WIDTH - a.players[1][i].z;
    }
    b.ball.x = b.players[1][7].x; b.ball.z = b.players[1][7].z;
    a.players[0][7].action = b.players[1][7].action = GAME_ACT_BOUNCE; /* keep both carriers fixed for 1 frame */
    game_update(&a, in, 0.04f);
    game_update(&b, in, 0.04f);
    for (i = 1; i < GAME_TEAM_SIZE; ++i) {
        if (i == 7) continue;
        assert(a.players[0][i].ai_intent == b.players[1][i].ai_intent);
        assert(fabsf((a.players[0][i].x + b.players[1][i].x) - GAME_PITCH_LENGTH) < 1e-3f);
        assert(fabsf((a.players[0][i].z + b.players[1][i].z) - GAME_PITCH_WIDTH) < 1e-3f);
    }
}

/* Full update, both directions: a sustained half-field breach gets a free
 * only after the rule's grace interval, even with AI support/cover enabled. */
static void test_three_v_three_full_update_grace_both_teams(void)
{
    for (int team = 0; team < 2; ++team) {
        GameState g;
        GameInput idle = {0};
        int called = 0;
        game_init(&g);
        g.enforce_three_v_three = 1;
        g.ai_support = 1;
        g.tactical_ai = 1;
        g.restart_pending = 0;
        g.restart_type = GAME_RESTART_NONE;
        g.ball_team = team; g.ball_player = 9; g.has_ball = team == 0;
        g.selected_player = 9; g.team_selected[1] = 9;
        for (int p = 1; p < GAME_TEAM_SIZE; ++p) {
            g.players[team][p].x = team ? 55.0f : 85.0f;
            g.players[team][p].z = 3.0f + p * 5.0f;
        }
        /* Two own-half outfielders; other teammates are too far away for
         * the cover pass to repair the breach during the grace period. */
        g.players[team][1].x = g.players[team][2].x = team ? 100.0f : 40.0f;
        g.players[team][9].z = 42.0f;
        g.ball.x = g.players[team][9].x; g.ball.z = 42.0f;
        for (int tick = 0; tick < 12; ++tick) {
            game_update_two(&g, &idle, &idle, 1.0f / 30.0f);
            assert(!g.restart_pending);
            assert(g.event != GAME_EVENT_THREE_V_THREE);
        }
        assert(g.three_v_three_time > 0.0f);
        /* A third teammate returns: the breach timer must reset. */
        g.players[team][3].x = team ? 100.0f : 40.0f;
        game_update_two(&g, &idle, &idle, 1.0f / 30.0f);
        assert(!g.restart_pending && g.three_v_three_time == 0.0f);
        /* Move that player back and sustain a fresh breach. */
        g.players[team][3].x = team ? 55.0f : 85.0f;
        for (int tick = 0; tick < 22; ++tick) {
            game_update_two(&g, &idle, &idle, 1.0f / 30.0f);
            assert(!g.restart_pending);
            assert(g.event != GAME_EVENT_THREE_V_THREE);
        }
        for (int tick = 0; tick < 5; ++tick) {
            game_update_two(&g, &idle, &idle, 1.0f / 30.0f);
            if (g.event == GAME_EVENT_THREE_V_THREE) {
                assert(g.restart_pending && game_restart_team(&g) == 1 - team);
                called = 1;
                break;
            }
        }
        assert(called);
    }
}

static void test_tactical_human_override_preserves_shape(void)
{
    GameState g;
    GameInput in = {0};
    int i, saw_cover = 0;
    game_init(&g);
    g.ai_support = 1;
    g.enforce_three_v_three = 1;
    /* Human takes full-back (1) deep into the opposition half while midfielders/half-backs are pushed up. */
    game_select_player(&g, 1);
    g.ball_team = 0; g.ball_player = 1; g.has_ball = 1;
    g.players[0][1].x = 76.0f; g.players[0][1].z = 24.0f;
    g.ball.x = 76.0f; g.ball.z = 24.0f;
    for (i = 4; i <= 11; ++i) g.players[0][i].x = 75.0f + (float)(i - 4);
    for (i = 0; i < 40; ++i) {
        in.move_x = 1.0f;
        if (g.steps_carried >= 3) { if (!g.last_was_bounce) in.bounce = 1; else in.solo = 1; }
        else { in.bounce = 0; in.solo = 0; }
        game_update(&g, in, 0.05f);
        for (int j = 1; j < GAME_TEAM_SIZE; ++j)
            if (g.players[0][j].ai_intent == GAME_AI_CARRY_HOLD_HALF) saw_cover = 1;
        assert(g.event != GAME_EVENT_THREE_V_THREE);
    }
    assert(saw_cover);
}

static void test_tactical_kickout_clears_arc_and_press(void)
{
    GameState g;
    GameInput in = {0};
    int i, saw_arc_clear = 0, saw_receiver = 0, saw_press = 0;
    game_init(&g);
    g.ai_support = 1;
    g.enforce_three_v_three = 1;
    g.press_height = 2;
    g.kickout_plan = 2;
    g.restart_pending = 1;
    g.restart_type = GAME_RESTART_KICKOUT;
    g.restart_time = 0.2f;
    g.ball_team = 1; g.ball_player = 0; g.has_ball = 0;
    g.players[1][0].x = GAME_PITCH_LENGTH - GAME_KICKOUT_LINE;
    g.players[1][0].z = GAME_PITCH_WIDTH * 0.5f;
    g.ball.x = g.players[1][0].x; g.ball.z = g.players[1][0].z;
    /* Put a kicking teammate inside the 40m arc to verify arc-clearance behavior. */
    g.players[1][2].x = GAME_PITCH_LENGTH - 24.0f;
    g.players[1][2].z = 38.0f;
    for (i = 0; i < 12; ++i) {
        game_update(&g, in, 0.05f);
        if (g.players[1][2].ai_intent == GAME_AI_KICKOUT_ARC_CLEAR) saw_arc_clear = 1;
        for (int j = 1; j < GAME_TEAM_SIZE; ++j) {
            if (g.players[1][j].ai_intent == GAME_AI_KICKOUT_RECEIVER) saw_receiver = 1;
            if (g.players[0][j].ai_intent == GAME_AI_KICKOUT_PRESS) saw_press = 1;
        }
        if (!g.restart_pending) break;
    }
    assert(saw_arc_clear && saw_receiver && saw_press);
    for (i = 0; i < 60; ++i) {
        game_update(&g, in, 0.05f);
        assert(g.event != GAME_EVENT_KICKOUT_SHORT);
        assert(g.event != GAME_EVENT_KICKOUT_TOUCHED);
    }
}

static void test_tactical_full_match_trace_and_debug_intents(void)
{
    GameState g;
    int i, kicks = 0, handpasses = 0, restarts = 0, valid_intents = 0;
    float poss0 = 0.0f, poss1 = 0.0f;
    float dt = 1.0f / 30.0f;
    game_init(&g);
    g.ai_support = 1;
    g.enforce_three_v_three = 1;
    game_apply_canonical_action_timing();
    for (i = 0; i < 180 * 30; ++i) {
        GameInput in = {0};
        GamePlayer *p = &g.players[0][g.selected_player];
        int prev_r = g.restart_pending;
        GameEvent pev = g.event;
        if (g.has_ball) {
            if (g.restart_pending) {
                if (g.restart_time > 1.0f) { in.kick = 1; in.power = 0.8f; in.move_x = 1.0f; }
            } else {
                float d = game_distance_to_goal(0, p->x, p->z);
                in.move_x = 1.0f;
                in.move_z = (GAME_PITCH_WIDTH * 0.5f - p->z) * 0.03f;
                in.sprint = 1;
                if (d < 34.0f && fabsf(p->z - GAME_PITCH_WIDTH * 0.5f) < 18.0f) {
                    float gx = GAME_PITCH_LENGTH - p->x, gz = GAME_PITCH_WIDTH * 0.5f - p->z;
                    float gl = sqrtf(gx * gx + gz * gz);
                    if (gl > 0.1f) { p->facing_x = gx / gl; p->facing_z = gz / gl; }
                    in.kick = 1; in.power = d / 46.0f;
                } else if (g.steps_carried >= 3) {
                    if (!g.last_was_bounce) in.bounce = 1; else in.solo = 1;
                }
            }
        } else {
            float dx = g.ball.x - p->x, dz = g.ball.z - p->z, l = sqrtf(dx * dx + dz * dz);
            if (l > 1.0f) { in.move_x = dx / l; in.move_z = dz / l; in.sprint = l > 6.0f; }
            in.pickup = 1;
            if (l > 15.0f && (i % 30 == 0)) game_select_nearest_player(&g);
        }
        game_update(&g, in, dt);
        if (g.ball_team == 0) poss0 += dt;
        else if (g.ball_team == 1) poss1 += dt;
        if (!prev_r && g.restart_pending) restarts++;
        if (g.event != pev) {
            if (g.event == GAME_EVENT_KICKED) kicks++;
            if (g.event == GAME_EVENT_HANDPASSED) handpasses++;
            assert(g.event != GAME_EVENT_KICKOUT_SHORT);
            assert(g.event != GAME_EVENT_KICKOUT_TOUCHED);
            assert(g.event != GAME_EVENT_FOUR_STEPS);
        }
        if (i == 900) {
            for (int j = 1; j < GAME_TEAM_SIZE; ++j) {
                const char *nm = game_ai_intent_name((GameAiIntent)g.players[1][j].ai_intent);
                if (nm && strcmp(nm, "none") != 0 && g.players[1][j].ai_reason != NULL)
                    valid_intents++;
            }
        }
    }
    assert(poss0 > 15.0f && poss1 > 10.0f);
    assert(kicks + handpasses > 15);
    assert(restarts >= 4);
    assert(valid_intents >= 8);
}

static void test_radar_mapping(void)
{
    float u = 0.0f, v = 0.0f;
    /* Full pitch: own goal at u=0, halfway at u=0.5, attacking goal at u=1.0 */
    assert(game_radar_point(0.0f, GAME_PITCH_WIDTH * 0.5f, 0, GAME_RADAR_FULL, &u, &v) == 1);
    assert(fabsf(u - 0.0f) < 1e-5f && fabsf(v - 0.5f) < 1e-5f);
    assert(game_radar_point(GAME_PITCH_LENGTH * 0.5f, GAME_PITCH_WIDTH * 0.5f, 0, GAME_RADAR_FULL, &u, &v) == 1);
    assert(fabsf(u - 0.5f) < 1e-5f && fabsf(v - 0.5f) < 1e-5f);
    assert(game_radar_point(GAME_PITCH_LENGTH, GAME_PITCH_WIDTH * 0.5f, 0, GAME_RADAR_FULL, &u, &v) == 1);
    assert(fabsf(u - 1.0f) < 1e-5f && fabsf(v - 0.5f) < 1e-5f);
    /* Attacking half: halfway maps to u=0, 40m arc apex (100m) maps to u=30/70, goal at u=1 */
    assert(game_radar_point(70.0f, 42.5f, 0, GAME_RADAR_ATTACKING, &u, &v) == 1);
    assert(fabsf(u - 0.0f) < 1e-5f);
    assert(game_radar_point(100.0f, 42.5f, 0, GAME_RADAR_ATTACKING, &u, &v) == 1);
    assert(fabsf(u - (30.0f / 70.0f)) < 1e-4f);
    /* Defender in own half clamps cleanly to u=0 and reports inside=0 */
    assert(game_radar_point(35.0f, 42.5f, 0, GAME_RADAR_ATTACKING, &u, &v) == 0);
    assert(fabsf(u - 0.0f) < 1e-5f);
    /* Mirrored attacking team (team 1 attacks x=0) also maps attacking goal to u=1 */
    assert(game_radar_point(0.0f, 42.5f, 1, GAME_RADAR_ATTACKING, &u, &v) == 1);
    assert(fabsf(u - 1.0f) < 1e-5f);
}

static void test_two_point_arc_boundary_and_deflection(void)
{
    GameState game;
    GameInput input = {0};

    /* Exactly on the 40m arc -> 2 points */
    game_init(&game);
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 0.3f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 4.0f;
    game.ball.velocity_x = 20.0f;
    game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 1;
    game.kick_no_two = 0;
    game.kick_origin_x = GAME_PITCH_LENGTH - GAME_SCORING_ARC;
    game.kick_origin_z = GAME_PITCH_WIDTH * 0.5f;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_TWO_POINT);
    assert(game.team_points[0] == 2 && game.team_two_pointers[0] == 1);

    /* Inside 40m arc (39.9m) -> 1 point */
    game_init(&game);
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 0.3f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 4.0f;
    game.ball.velocity_x = 20.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 1;
    game.kick_origin_x = GAME_PITCH_LENGTH - (GAME_SCORING_ARC - 0.1f);
    game.kick_origin_z = GAME_PITCH_WIDTH * 0.5f;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_POINT);
    assert(game.team_points[0] == 1 && game.team_two_pointers[0] == 0);

    /* Rule 3.1 (2026): a team-mate's touch costs the second point, a defender's does not */
    for (int own = 0; own < 2; own++) {
    game_init(&game);
    park_defence(&game);
    game.players[0][game.selected_player].x = 120.0f;
    game.players[0][game.selected_player].z = GAME_PITCH_WIDTH * 0.5f;
    game.players[0][game.selected_player].jump_time = 0.74f; /* early -> spill */
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 120.1f; game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 2.4f;
    game.ball.velocity_x = 2.0f; game.ball.velocity_y = -8.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 1;
    game.kick_origin_x = 80.0f; game.kick_origin_z = GAME_PITCH_WIDTH * 0.5f;
    game.last_release_team = own ? 0 : 1;
    game.last_release_player = 4;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_BREAKING_BALL);
    assert(game.kick_clean == !own && game.kick_touched);
    }
}

static void test_high_point_above_15m_scores_point_not_wide(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 0.3f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 18.0f;     /* above old 15m cap; posts extend infinitely upward */
    game.ball.velocity_x = 20.0f;
    game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 1;
    game.kick_origin_x = 115.0f;
    game.kick_origin_z = GAME_PITCH_WIDTH * 0.5f;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_POINT);
    assert(game.team_points[0] == 1);
}

static void test_square_ball_in_small_rectangle(void)
{
    GameState game;
    GameInput input = {0};
    GamePlayer *me;
    game_init(&game);
    park_defence(&game);
    /* Attacker (team 0) standing inside team 1's small rectangle before ball enters */
    me = &game.players[0][game.selected_player];
    me->x = GAME_PITCH_LENGTH - 2.0f;
    me->z = GAME_PITCH_WIDTH * 0.5f;
    me->jump_time = 0.4f;
    assert(game_in_small_rectangle(1, me->x, me->z));

    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 5.2f; /* just outside 4.5m small rectangle */
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 2.0f;
    game.ball.velocity_x = 30.0f;          /* enters small rectangle in this step */
    game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;
    game.last_release_team = 0;
    game.last_release_player = 4;
    game.square_ball_set_play = 0;
    game.square_ball_men = 1u << game.selected_player;      /* he was there when the ball was last played */
    input.high_field = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_SQUARE_BALL);
    assert(game.ball_team == 1 && game.restart_pending);
    assert(game_in_small_rectangle(1, game.ball.x, game.ball.z));      /* the free is where the foul was */
}

/* Rules 1.2 and 4.5: nobody may put a hand to a ball on the ground but a goalkeeper in his own small rectangle, and the man
 * who fell with it may knock it away. Anybody else, and it is a free to the other side: a penalty if it was a defender in his
 * own small rectangle (2.2). */
static void test_hand_on_the_ball_on_the_ground(void)
{
    static GameState g;
    int seed, t, i, called[2] = { 0, 0 }, pushed = 0, lying = 0, penalties = 0, keeper = 0, where;
    game_init(&g);
    g.players[0][0].x = 3.0f; g.players[0][0].z = GAME_PITCH_WIDTH * 0.5f;
    assert(game_hand_on_ground_ball_allowed(&g, 0, 0));
    g.players[0][0].x = GAME_SMALL_RECT_DEPTH + 0.5f;                                  /* a step outside it */
    assert(!game_hand_on_ground_ball_allowed(&g, 0, 0));
    g.players[0][0].x = GAME_PITCH_LENGTH - 3.0f;                                      /* the other goalkeeper's */
    assert(!game_hand_on_ground_ball_allowed(&g, 0, 0));
    g.players[0][3].x = 3.0f; g.players[0][3].z = GAME_PITCH_WIDTH * 0.5f;             /* a full back in it */
    assert(!game_hand_on_ground_ball_allowed(&g, 0, 3));
    /* fights for it: on the grass in midfield, in the arms of a man who is down, and on the grass in front of a goal */
    for (where = 0; where < 3; where++)
        for (seed = 0; seed < 400; seed++) {
            game_init(&g);
            g.tactical_ai = g.ai_support = 1;
            g.human_team[0] = 0;
            game_start_half(&g, 1);
            g.rng = 500u + 7919u * (unsigned)seed;
            g.throw_in_active = g.restart_pending = 0; g.restart_type = GAME_RESTART_NONE;
            for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) { g.players[t][i].x = 70.0f + (t ? 25.0f : -25.0f); g.players[t][i].z = 5.0f + 5.0f * i; }
            g.ball.x = where == 2 ? 2.5f : 70.0f; g.ball.z = GAME_PITCH_WIDTH * 0.5f; g.ball.height = GAME_BALL_REST; g.ball.in_flight = 0;
            g.ball.velocity_x = g.ball.velocity_y = g.ball.velocity_z = 0.0f;
            g.ball_team = g.ball_player = -1; g.last_release_team = -1;
            for (t = 0; t < 2; t++) for (i = 0; i < 2; i++) {
                GamePlayer *p = &g.players[t][5 + i];
                p->x = p->last_x = g.ball.x + (t ? 0.7f : -0.7f); p->z = p->last_z = g.ball.z + (i ? 0.6f : -0.6f);
            }
            g.scramble_time = 0.05f; g.scramble_team = seed & 1; g.scramble_held = where == 1 ? 6 : 0; g.scramble_winner = 0; g.pickup_delay = 0.2f;
            g.ground_hand_team = -1;
            for (t = 0; t < 6 && !g.restart_pending; t++) game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (!g.restart_pending) continue;
            if (where == 1) {       /* he has it in his arms: the free is for lying on it, never for a hand */
                assert(g.ground_hand_team < 0 && g.event != GAME_EVENT_GROUND_HAND && game_restart_team(&g) == 1 - g.scramble_team);
                lying++;
                continue;
            }
            if (g.ground_hand_team < 0) {       /* pushed, or held with the arms, as he bent over it (5.5, 5.8): his free */
                assert(game_restart_team(&g) == g.scramble_team);
                if (where == 0) { assert(g.event == GAME_EVENT_PUSHED && g.restart_type == GAME_RESTART_FREE); pushed++; }
                continue;
            }
            assert(g.ground_hand_team >= 0 && game_restart_team(&g) == 1 - g.ground_hand_team);
            keeper += g.ground_hand_player == 0;
            if (where == 0) { assert(g.event == GAME_EVENT_GROUND_HAND && g.restart_type == GAME_RESTART_FREE); called[g.ground_hand_team]++; }
            else if (g.ground_hand_team == 0) { assert(g.restart_type == GAME_RESTART_PENALTY); penalties++; }
            else assert(g.restart_type == GAME_RESTART_FREE);
        }
    printf("a hand on the ball on the ground: %d by one side and %d by the other, %d penalties; %d frees for lying on it, %d for a push\n", called[0], called[1], penalties, lying, pushed);
    assert(called[0] >= 8 && called[1] >= 8 && penalties >= 5 && lying >= 15 && pushed >= 15 && keeper == 0);
}

static void alone_with(GameState *g, unsigned seed)
{
    int t, i;
    game_init(g);
    g->tactical_ai = g->ai_support = 1;
    g->human_team[0] = 0;
    game_start_half(g, 1);
    g->rng = 500u + 7919u * seed;
    g->throw_in_active = g->restart_pending = 0; g->restart_type = GAME_RESTART_NONE;
    for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) { g->players[t][i].x = g->players[t][i].last_x = 70.0f + (t ? 40.0f : -40.0f); g->players[t][i].z = g->players[t][i].last_z = 5.0f + 5.0f * i; }
    g->ball_team = g->ball_player = -1; g->last_release_team = -1; g->pickup_delay = 0.0f;
    g->ball.x = 70.0f; g->ball.z = 42.0f; g->ball.in_flight = 0;
    g->ball.velocity_x = g->ball.velocity_y = g->ball.velocity_z = g->ball.curve = 0.0f;
}
/* Off a bounce he takes it straight into his hands; off the grass his boot has to lift it (1.2). */
static void test_bouncing_ball_into_the_hands(void)
{
    static GameState g;
    int seed, t, hands = 0, boot = 0;
    for (seed = 0; seed < 40; seed++) {
        int roll = seed & 1, lifted = 0;
        GamePlayer *p;
        alone_with(&g, (unsigned)seed);
        p = &g.players[seed / 2 & 1][8];
        p->x = p->last_x = 70.0f; p->z = p->last_z = 42.0f + 3.0f;
        g.ball.velocity_z = 3.0f; g.ball.height = roll ? GAME_BALL_REST : 1.1f; g.ball.in_flight = !roll; g.ball.velocity_y = roll ? 0.0f : -3.0f;
        for (t = 0; t < 180 && g.ball_team < 0; t++) { game_update_two(&g, NULL, NULL, 1.0f / 60.0f); lifted |= g.pickup_team >= 0; }
        assert(g.ball_team >= 0);
        if (roll) { assert(lifted); boot++; } else hands += !lifted;
    }
    printf("a bouncing ball into the hands %d of 20, off the grass with the boot %d of 20\n", hands, boot);
    assert(boot == 20 && hands >= 15);
}
/* Running on to one with nobody on him he chips it up and keeps his pace; a man going slowly stops over it. */
static void test_chips_it_up_on_the_run(void)
{
    static GameState g;
    int seed, t, chips = 0, bends = 0;
    float slowest = 99.0f;
    for (seed = 0; seed < 40; seed++) {
        GamePlayer *p;
        int run = seed & 1, seen = 0;
        float had = 0.0f;
        alone_with(&g, (unsigned)seed);
        p = &g.players[0][8];
        p->x = p->last_x = run ? 58.0f : 69.2f; p->z = p->last_z = 42.0f;
        g.ball.height = GAME_BALL_REST;
        for (t = 0; t < 240 && g.ball_team < 0; t++) {
            float x = p->x, z = p->z;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (g.pickup_team == 0 && g.pickup_player == 8) {
                if (!seen) { had = hypotf(p->vel_x, p->vel_z); chips += g.pickup_running; bends += !g.pickup_running; }
                seen = 1;
                if (g.pickup_running) slowest = fminf(slowest, hypotf(p->x - x, p->z - z) * 60.0f / had);
            }
        }
        assert(g.ball_team == 0);
    }
    printf("on the run he chipped it up %d of 20 and never went under %.0f%% of his pace; from a walk he bent over it %d of 20\n", chips, 100.0f * slowest, bends);
    assert(chips >= 18 && bends >= 18 && slowest > 0.75f);
}
/* He keeps his back to the man behind him and the ball does not move until he has his toe under it. */
static void test_back_to_him_over_the_ball(void)
{
    static GameState g;
    int seed, t, looked = 0, between = 0, lifts = 0;
    for (seed = 0; seed < 60; seed++) {
        const GamePlayer *a, *b;
        float ax = 0, az = 0, x = 0, z = 0;
        int team = -1, won = 0;
        alone_with(&g, (unsigned)seed);
        g.players[0][8].x = g.players[0][8].last_x = 69.0f; g.players[0][8].z = g.players[0][8].last_z = 42.0f;
        g.players[1][8].x = g.players[1][8].last_x = 71.2f; g.players[1][8].z = g.players[1][8].last_z = 42.3f;
        g.ball.height = GAME_BALL_REST;
        for (t = 0; t < 180 && !g.restart_pending && g.ball_team < 0; t++) {
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (g.scramble_time > 0.0f) {
                if (team < 0) { team = g.scramble_team; x = g.ball.x; z = g.ball.z; }
                assert(fabsf(g.ball.x - x) < 0.01f && fabsf(g.ball.z - z) < 0.01f && g.ball.height < 0.2f);
                if (g.scramble_shield && g.scramble_rival && g.scramble_time < 0.2f) {
                    a = &g.players[team][g.scramble_shield - 1]; b = &g.players[1 - team][g.scramble_rival - 1];
                    ax = g.ball.x - a->x; az = g.ball.z - a->z;
                    assert(hypotf(ax, az) < 0.6f);
                    between += ax * (b->x - a->x) + az * (b->z - a->z) < 0.0f;
                    looked++;
                }
            } else {
                if (team >= 0) won = 1 + team;
                team = -1;
                if (won && g.pickup_team == won - 1) { lifts++; break; }
            }
        }
    }
    printf("bent over it with his back to him: %d of %d looks, lifted it %d times of 60\n", between, looked, lifts);
    assert(looked > 200 && between > looked * 9 / 10 && lifts >= 25);
}
/* Men all round him and nobody to give it to: the free for holding it too long goes against him (4.1). */
static void test_surrounded_and_held_it_too_long(void)
{
    static GameState g;
    int seed, t, i, called = 0;
    for (seed = 0; seed < 120; seed++) {
        alone_with(&g, (unsigned)seed);
        g.players[0][8].x = g.players[0][8].last_x = 70.0f; g.players[0][8].z = g.players[0][8].last_z = 42.0f;
        g.ball_team = 0; g.ball_player = 8; g.players[0][8].held_time = 2.6f;
        for (i = 0; i < 4; i++) {
            GamePlayer *d = &g.players[1][5 + i];
            d->x = d->last_x = 70.0f + 1.1f * cosf(1.57f * (float)i); d->z = d->last_z = 42.0f + 1.1f * sinf(1.57f * (float)i);
        }
        for (t = 0; t < 200 && !g.restart_pending && g.ball_team == 0; t++) game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
        if (g.event == GAME_EVENT_OVERHELD) { assert(g.restart_pending && game_restart_team(&g) == 1); called++; }
    }
    printf("surrounded and held it too long: %d of 120\n", called);
    assert(called >= 8);
}

static void test_gaelic_keeper_open_play_save_and_rebound(void)
{
    GameState game;
    GameInput input = {0};
    int f;
    game_init(&game);
    park_defence(&game);
    game.ball_team = -1; game.ball_player = -1;
    game.players[1][0].x = GAME_PITCH_LENGTH - 1.6f;
    game.players[1][0].z = GAME_PITCH_WIDTH * 0.5f;
    game.players[1][0].stamina = 1.0f;
    /* Hard low shot heading inside the right upright */
    game.ball.x = GAME_PITCH_LENGTH - 12.0f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f + 1.4f;
    game.ball.height = 1.3f;
    game.ball.velocity_x = 22.0f;
    game.ball.velocity_y = 2.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    for (f = 0; f < 30 && game.event != GAME_EVENT_KEEPER_SAVE; f++)
        game_update(&game, input, 0.02f);
    assert(game.event == GAME_EVENT_KEEPER_SAVE);
    assert(game.team_goals[0] == 0);
}

static void test_gaelic_goalpost_and_crossbar_rebound(void)
{
    GameState game;
    GameInput input = {0};
    game_init(&game);
    game.ball_team = -1; game.ball_player = -1;
    game.players[1][0].z = 10.0f; /* keeper out of goal */
    game.ball.x = GAME_PITCH_LENGTH - 0.3f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f + GAME_GOAL_WIDTH * 0.5f;
    game.ball.height = 1.4f;
    game.ball.velocity_x = 20.0f;
    game.ball.velocity_y = 0.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_POST_HIT);
    assert(game.ball.velocity_x < 0.0f);
    assert(game.kick_touched);
    assert(game.team_goals[0] == 0 && game.team_points[0] == 0);
}

static void test_shared_contract_adapter_parity(void)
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

    gaelic_export_shared_snapshot(&shared_g, &snap);
    assert(snap.contract_version == SPORTS_CONTRACTS_VERSION);
    assert(snap.field.sport == SPORTS_ID_GAELIC_FOOTBALL);
    assert(snap.player_count == 2 * GAME_TEAM_SIZE);
    assert(snap.ball_owner_team == shared_g.ball_team);
    assert(fabsf(snap.ball_x - shared_g.ball.x) < 1e-5f);
    {
        SportsSimSnapshot leg_snap, roundtrip;
        SportsValidationReport rep;
        uint8_t wire[2048];
        size_t n;
        gaelic_export_shared_snapshot(&legacy_g, &leg_snap);
        assert(sports_sim_validate_snapshot(&snap, &rep) && rep.code == SPORTS_VALID_OK);
        assert(sports_sim_snapshot_hash(&snap) == sports_sim_snapshot_hash(&leg_snap));
        n = sports_sim_snapshot_serialize(&snap, wire, sizeof(wire));
        assert(n > 0 && sports_sim_snapshot_deserialize(wire, n, &roundtrip));
        assert(sports_sim_snapshot_hash(&roundtrip) == sports_sim_snapshot_hash(&snap));
    }
}

static void test_fixed_60hz_step_and_two_human_teams(void)
{
    GameState a, b;
    GameInput h_in = {0}, a_in = {0};
    float accum = 0.0f;
    int s1, s2, s3;
    float hx0, ax0;

    game_init(&a);
    game_init(&b);
    a.human_team[0] = 1; a.human_team[1] = 1;
    b.human_team[0] = 1; b.human_team[1] = 1;
    a.team_selected[0] = 9; a.team_selected[1] = 9;
    b.team_selected[0] = 9; b.team_selected[1] = 9;
    a.selected_player = 9; b.selected_player = 9;
    hx0 = a.players[0][9].x;
    ax0 = a.players[1][9].x;

    h_in.move_x = 1.0f;
    a_in.move_z = 1.0f;

    s1 = game_step_fixed(&a, &h_in, &a_in, 0.010f, &accum);
    s2 = game_step_fixed(&a, &h_in, &a_in, 0.025f, &accum);
    s3 = game_step_fixed(&a, &h_in, &a_in, 0.005f, &accum);
    assert(s1 == 0 && s2 == 2 && s3 == 0);
    assert(accum > 0.006f && accum < 0.007f);

    game_update_two(&b, &h_in, &a_in, 1.0f / 60.0f);
    game_update_two(&b, &h_in, &a_in, 1.0f / 60.0f);
    assert(fabsf(a.players[0][9].x - b.players[0][9].x) < 1e-6f);
    assert(fabsf(a.players[1][9].z - b.players[1][9].z) < 1e-6f);
    assert(a.players[0][9].x > hx0 + 0.05f);
    assert(a.players[1][9].z > ax0 * 0.0f);
}

static void test_pass_assist_modes_and_kick_types(void)
{
    GameState driven, lofted, manual, assisted;
    GameInput in;

    game_init(&driven);
    driven.restart_pending = 0;
    driven.selected_player = 9;
    driven.team_selected[0] = 9;
    driven.ball_team = 0; driven.ball_player = 9;
    driven.players[0][9].x = 70.0f; driven.players[0][9].z = 42.5f;
    driven.players[0][9].facing_x = 1.0f; driven.players[0][9].facing_z = 0.0f;
    lofted = driven;

    in = (GameInput){0};
    in.kick = 1; in.kick_type = 1; in.power = 0.7f; in.move_x = 1.0f; in.one_two = 1;
    game_update(&driven, in, 1.0f / 60.0f);
    for (int i = 0; i < 40 && driven.ball_team >= 0; i++)
        game_update(&driven, (GameInput){0}, 1.0f / 60.0f);

    in = (GameInput){0};
    in.kick = 1; in.kick_type = 2; in.power = 0.7f; in.move_x = 1.0f;
    game_update(&lofted, in, 1.0f / 60.0f);
    for (int i = 0; i < 40 && lofted.ball_team >= 0; i++)
        game_update(&lofted, (GameInput){0}, 1.0f / 60.0f);

    assert(driven.ball.in_flight && lofted.ball.in_flight);
    assert(driven.ball.velocity_x > lofted.ball.velocity_x);
    assert(lofted.ball.velocity_y > driven.ball.velocity_y);
    assert(driven.players[0][9].give_and_go_time > 1.0f);

    /* Manual pass assist ignores off-axis runner magnetising. */
    game_init(&assisted);
    assisted.restart_pending = 0;
    assisted.selected_player = 9;
    assisted.team_selected[0] = 9;
    assisted.ball_team = 0; assisted.ball_player = 9;
    assisted.players[0][9].x = 70.0f; assisted.players[0][9].z = 42.5f;
    assisted.players[0][11].x = 85.0f; assisted.players[0][11].z = 48.5f;
    manual = assisted;
    manual.pass_assist_mode = 2;

    in = (GameInput){0};
    in.handpass = 1; in.move_x = 1.0f; in.move_z = 0.0f;
    game_update(&assisted, in, 1.0f / 60.0f);
    for (int i = 0; i < 40 && assisted.ball_team >= 0; i++)
        game_update(&assisted, (GameInput){0}, 1.0f / 60.0f);
    game_update(&manual, in, 1.0f / 60.0f);
    for (int i = 0; i < 40 && manual.ball_team >= 0; i++)
        game_update(&manual, (GameInput){0}, 1.0f / 60.0f);
    assert(assisted.ball.velocity_z > 2.0f);
    assert(fabsf(manual.ball.velocity_z) < 0.5f);
}

static void test_shielding_shoulder_barge_and_stumble(void)
{
    GameState game;
    GameInput h_in = {0}, a_in = {0};
    int i, saw_stumble = 0;

    game_init(&game);
    game.restart_pending = 0;
    game.human_team[0] = 1; game.human_team[1] = 1;
    game.team_selected[0] = 9; game.team_selected[1] = 4;
    game.selected_player = 9;
    game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].x = 70.0f; game.players[0][9].z = 42.5f;
    game.players[0][9].facing_x = 1.0f; game.players[0][9].facing_z = 0.0f;
    h_in.move_x = 1.0f; h_in.shield = 1;
    game_update_two(&game, &h_in, &a_in, 1.0f / 60.0f);
    assert(game.players[0][9].shielding == 1);

    for (i = 0; i < 30 && !saw_stumble; i++) {
        game_init(&game);
        game.rng = (unsigned int)(100 + i * 7919);
        game.restart_pending = 0;
        game.shoulder_barge = 1;
        game.human_team[0] = 1; game.human_team[1] = 1;
        game.team_selected[0] = 9; game.team_selected[1] = 4;
        game.selected_player = 9;
        game.ball_team = 0; game.ball_player = 9;
        game.players[0][9].x = 70.0f; game.players[0][9].z = 42.5f;
        game.players[0][9].facing_x = 1.0f; game.players[0][9].facing_z = 0.0f;
        game.players[1][4].x = 70.6f; game.players[1][4].z = 41.3f;
        game.players[1][4].facing_x = 0.0f; game.players[1][4].facing_z = 1.0f;
        game.players[1][4].movement = 0.9f;

        h_in = (GameInput){0}; h_in.move_x = 1.0f;
        a_in = (GameInput){0}; a_in.move_z = 1.0f; a_in.sprint = 1; a_in.tackle = 1;
        game_update_two(&game, &h_in, &a_in, 1.0f / 60.0f);
        if (game.players[0][9].stumble_time > 0.0f &&
            game.event == GAME_EVENT_SHOULDER_BARGE) {
            saw_stumble = 1;
        }
    }
    assert(saw_stumble);
}

/* Rule 1.7: two men running for the same ball may go shoulder to shoulder. They meet, and one, both or neither bounces off; nobody is
 * whistled, and a goalkeeper in his small rectangle is left alone. */
static void test_shoulder_to_shoulder_for_a_loose_ball(void)
{
    static GameState g;
    int seed, went = 0, met = 0, pressed = 0, gave[3] = { 0 }, t, i;
    for (seed = 0; seed < 60; ++seed) {
        GamePlayer *a = &g.players[0][9], *b = &g.players[1][5];
        int by_hand = seed >= 40, on = 0;
        game_init(&g);
        g.tactical_ai = g.ai_support = g.shoulder_barge = 1;
        g.human_team[0] = by_hand; g.human_team[1] = 0;
        game_start_half(&g, 1);
        g.selected_player = g.team_selected[0] = 9;
        g.rng = 1000u + (unsigned)seed * 7919u;
        for (t = 0; t < 2; ++t) for (i = 0; i < GAME_TEAM_SIZE; ++i) { g.players[t][i].x = t ? 130.0f : 10.0f; g.players[t][i].z = 4.0f + (float)i; }
        a->x = 60.0f; a->z = 42.5f; b->x = 59.95f; b->z = 43.55f;
        a->facing_x = b->facing_x = 1.0f; a->facing_z = b->facing_z = 0.0f;
        a->vel_x = b->vel_x = 6.5f; a->last_x = a->x - 6.5f / 60.0f; a->last_z = a->z; b->last_x = b->x - 6.5f / 60.0f; b->last_z = b->z;
        g.restart_pending = g.throw_in_active = 0; g.restart_type = GAME_RESTART_NONE;
        g.ball_team = g.ball_player = -1; g.ball.in_flight = 0;
        g.ball.x = 71.0f; g.ball.z = 43.0f; g.ball.height = 0.12f; g.ball.velocity_x = 2.0f; g.ball.velocity_y = g.ball.velocity_z = 0.0f;
        for (t = 0; t < 70 && g.ball_team < 0; ++t) {
            GameInput in = { 0 };
            int fouls = g.fouls, due = a->shoulder_due || b->shoulder_due, pushing = a->shoulder_end || b->shoulder_end;
            in.move_x = 1.0f; in.tackle = by_hand && t == 0;
            game_update_two(&g, by_hand ? &in : NULL, NULL, 1.0f / 60.0f);
            assert(g.fouls == fouls && !g.restart_pending);
            if (!on && a->shoulder_time > 0.0f) { on = 1; went++; pressed += by_hand && a->shoulder_due; assert(a->shoulder_with == 6 && b->shoulder_with == 10); }
            if (due && !a->shoulder_due && !b->shoulder_due && a->shoulder_time > 0.0f) {
                float gap = hypotf(a->x - b->x, a->z - b->z);
                met++;
                assert(gap > 0.45f && gap < 0.80f);
            }
            if (pushing && (a->shoulder_end || b->shoulder_end)) assert(hypotf(a->x - b->x, a->z - b->z) < 0.70f);      /* they stay on each other */
            if (pushing && !a->shoulder_end && !b->shoulder_end) gave[(a->stumble_time > 0.0f) + (b->stumble_time > 0.0f)]++;
        }
    }
    printf("shoulders for a loose ball: %d went in, %d met, %d on the button; nobody gave %d, one %d, both %d\n", went, met, pressed, gave[0], gave[1], gave[2]);
    fflush(stdout);
    assert(went >= 40 && met * 5 >= went * 3 && pressed >= 15);
    assert(gave[0] >= 5 && gave[1] > gave[0] && gave[1] > gave[2] && gave[2] >= 5);     /* one of them, both, or neither */
    /* the goalkeeper, on his own line */
    game_init(&g);
    g.tactical_ai = g.shoulder_barge = 1; g.human_team[0] = g.human_team[1] = 0;
    game_start_half(&g, 1);
    for (t = 0; t < 2; ++t) for (i = 0; i < GAME_TEAM_SIZE; ++i) { g.players[t][i].x = 80.0f; g.players[t][i].z = 4.0f + (float)i; }
    for (seed = 0; seed < 30; ++seed) {
        GamePlayer *k = &g.players[0][0], *f = &g.players[1][13];
        g.restart_pending = g.throw_in_active = 0; g.restart_type = GAME_RESTART_NONE; g.ball_team = g.ball_player = -1; g.ball.in_flight = 0;
        g.ball.x = 2.5f; g.ball.z = 45.0f; g.ball.height = 0.12f; g.ball.velocity_x = g.ball.velocity_y = g.ball.velocity_z = 0.0f;
        k->x = 2.4f; k->z = 41.0f; f->x = 3.4f; f->z = 41.0f; k->shoulder_time = f->shoulder_time = 0.0f;
        k->vel_x = f->vel_x = 0.0f; k->vel_z = f->vel_z = 6.0f; k->last_x = k->x; f->last_x = f->x; k->last_z = f->last_z = 41.0f - 0.1f;
        game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
        assert(k->shoulder_time <= 0.0f && f->shoulder_time <= 0.0f);
    }
}

/* Owner, 2 Jan 2027: the free hand to a man running beside him, stopping dead to lose him, and a hand to a high ball in a
 * crowd. Each of them by the button a person has for it. */
static void lone_runner(GameState *g, unsigned seed)
{
    int t, i;
    game_init(g);
    g->tactical_ai = g->ai_support = g->shoulder_barge = 1;
    game_start_half(g, 1);
    g->human_team[0] = 1; g->human_team[1] = 0;
    g->selected_player = g->team_selected[0] = 9;
    g->rng = seed;
    for (t = 0; t < 2; ++t) for (i = 0; i < GAME_TEAM_SIZE; ++i) {
        GamePlayer *p = &g->players[t][i];
        p->x = t ? 128.0f : 12.0f; p->z = 4.0f + 5.0f * (float)i; p->last_x = p->x; p->last_z = p->z; p->vel_x = p->vel_z = 0.0f; p->tackle_cooldown = 5.0f;
    }
    g->restart_pending = g->throw_in_active = 0; g->restart_type = GAME_RESTART_NONE; g->protect_time = 0.0f;
}
static void side_by_side(GameState *g, float apart)
{
    GamePlayer *c = &g->players[0][9], *d = &g->players[1][5];
    c->x = 60.0f; c->z = 42.5f; d->x = 59.9f; d->z = 42.5f + apart;
    c->facing_x = d->facing_x = 1.0f; c->facing_z = d->facing_z = 0.0f; c->vel_x = d->vel_x = 6.5f; c->vel_z = d->vel_z = 0.0f;
    c->last_x = c->x - 6.5f / 60.0f; d->last_x = d->x - 6.5f / 60.0f; c->last_z = c->z; d->last_z = d->z;
    g->ball_team = 0; g->ball_player = 9; g->has_ball = 1; g->ball.in_flight = 0; g->steps_carried = 0;
}
static void test_push_off_stop_and_punch(void)
{
    static GameState g;
    int seed, t, off = 0, frees = 0, past = 0, kept = 0, hit = 0, right_way = 0, down = 0, k;
    for (seed = 0; seed < 40; ++seed) {
        GameInput in = { 0 };
        GamePlayer *c = &g.players[0][9], *d = &g.players[1][5];
        float wide = 0.0f;
        lone_runner(&g, 500u + (unsigned)seed * 7919u);
        side_by_side(&g, 0.9f);
        for (t = 0; t < 25; ++t) {
            wide = fmaxf(wide, t ? d->z - c->z : 0.0f);
            in.move_x = 1.0f; in.push_off = t == 2;
            game_update_two(&g, &in, NULL, 1.0f / 60.0f);
            if (t == 2) assert(c->push_time > 0.0f && c->push_with == 6);
            if (g.restart_pending) break;
        }
        frees += g.event == GAME_EVENT_PUSHED && g.restart_pending;
        off += !g.restart_pending && g.ball_team == 0 && wide > 1.15f;
    }
    for (seed = 0; seed < 40; ++seed) {
        GameInput in = { 0 };
        GamePlayer *c = &g.players[0][9], *d = &g.players[1][5];
        float fastest = 0.0f, slowest = 99.0f;
        lone_runner(&g, 900u + (unsigned)seed * 7919u);
        side_by_side(&g, 1.2f);
        for (t = 0; t < 70; ++t) {
            float v;
            in.move_x = 1.0f; in.stop_turn = t == 2;
            game_update_two(&g, &in, NULL, 1.0f / 60.0f);
            v = hypotf(c->vel_x, c->vel_z);
            if (t == 2) { assert(c->stop_time > 0.0f); fastest = v; }
            if (t > 2 && c->stop_time > 0.0f) slowest = fminf(slowest, v);
            if (t > 2 && c->stop_time <= 0.0f) break;
        }
        assert(fastest > 5.0f && slowest < 1.0f && t < 69);     /* dead, and out the other side in about a second */
        assert(c->z < 42.5f);                                   /* away from him */
        kept += g.ball_team == 0 && g.ball_player == 9;
        past += hypotf(d->x - c->x, d->z - c->z) > 3.0f;
    }
    for (k = 1; k <= 2; ++k) for (seed = 0; seed < 20; ++seed) {
        GameInput in = { 0 };
        GamePlayer *c = &g.players[0][9], *m = &g.players[0][11];
        lone_runner(&g, 1300u + (unsigned)seed * 7919u);
        c->x = 70.0f; c->z = 42.5f; c->last_x = c->x; c->last_z = c->z;
        m->x = 76.0f; m->z = 46.0f; m->last_x = m->x; m->last_z = m->z;
        g.ball_team = g.ball_player = -1; g.has_ball = 0; g.last_release_team = 0; g.last_release_player = 2; g.ball.in_flight = 1;
        g.ball.velocity_x = 12.0f; g.ball.velocity_z = 0.0f; g.ball.velocity_y = -2.0f; g.ball.x = 70.0f - 12.0f * 0.45f; g.ball.z = 42.5f; g.ball.height = 4.4f;
        for (t = 0; t < 45; ++t) {
            in = (GameInput){ 0 };
            in.high_field = k == 2 && t == 10; in.punch = t == (k == 1 ? 3 : 12) ? k : 0;      /* the fist is one button; the palm is a jump and then A */
            if (k == 1 && t == 3) in.move_z = -1.0f;
            game_update_two(&g, &in, NULL, 1.0f / 60.0f);
            if (c->punch_time <= 0.0f) continue;
            hit++;
            if (k == 1) right_way += g.event == GAME_EVENT_PUNCHED && g.ball.velocity_z < -6.0f && fabsf(g.ball.velocity_x) < 4.0f && g.ball.velocity_y > 1.0f;
            else down += g.event == GAME_EVENT_PALMED_DOWN && g.ball.velocity_x > 4.0f && g.ball.velocity_z > 1.0f;
            break;
        }
    }
    printf("push off %d of 40 (%d frees); stopped and lost his man %d of 40, kept it %d; hand to a high ball %d of 40, %d punched where he said, %d palmed down to the man\n", off, frees, past, kept, hit, right_way, down);
    fflush(stdout);
    assert(off >= 28 && frees <= 6);
    assert(past >= 18 && kept >= 36);
    assert(hit >= 30 && right_way >= 14 && down >= 14);
}

/* Owner's clip, 2 Jan 2027: a man bent over the ball is met from the side by one running through. The ball goes with the
 * man who hit him, there is no free, and nobody goes in from straight behind. */
static void test_one_lands_on_his_back(void)
{
    static GameState g;
    int seed, t, i, k, turned = 0, fell = 0, up = 0, two = 0;
    for (seed = 0; seed < 60; ++seed) {
        int men = seed < 40 ? 3 : 2, marked = 0;
        lone_runner(&g, 1700u + (unsigned)seed * 7919u);
        g.human_team[0] = 0;
        for (i = 0; i < men; ++i) {
            GamePlayer *p = &g.players[i & 1][6 + i];
            p->x = 70.0f + 0.5f * (float)i; p->z = 42.5f + 0.7f * (float)(i - 1); p->last_x = p->x; p->last_z = p->z; p->jump_time = 0.45f; p->up_for = i == 0;
            p->punch_x = 1.0f;
        }
        g.ball_team = g.ball_player = -1; g.has_ball = 0; g.last_release_team = 1; g.last_release_player = 2; g.ball.in_flight = 1;
        g.pickup_delay = 0.0f; g.ball.x = 69.9f; g.ball.z = 41.8f; g.ball.height = 2.5f; g.ball.velocity_x = 2.0f; g.ball.velocity_y = -1.0f; g.ball.velocity_z = 0.0f;
        for (t = 0; t < 300; ++t) {
            int down = 0;
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            for (k = 0; k < 2; ++k) for (i = 0; i < GAME_TEAM_SIZE; ++i) { marked |= g.players[k][i].comes_down; down += g.players[k][i].action == GAME_ACT_FALL; }
            if (marked && down) { assert(down == 1); marked = 2; }
            if (marked == 2 && !down) { marked = 3; break; }
        }
        if (men == 2) { two += marked > 0; continue; }
        turned += marked > 0; fell += marked >= 2; up += marked == 3;
    }
    printf("three up for it: %d of 40 turned in the air, %d landed on his back, %d up again; two up: %d\n", turned, fell, up, two);
    fflush(stdout);
    assert(turned >= 4 && turned <= 20 && fell == turned && up == fell && two == 0);
}

/* The ball goes back to a man on his own outside the arc: he looks up before he sends it on, and his side walks (owner's clip, 2 Jan 2027).
 * And when a person has it, there is a man out behind him to give it back to, with the stick and the pass button. */
static void test_back_to_the_free_man(void)
{
    static GameState g;
    int seed, t, i, looks = 0, hurried = 0, sent = 0, found = 0, reached = 0;
    double slow = 0.0, n = 0.0;
    for (seed = 0; seed < 6; ++seed) {
        float was = 0.0f, last = -99.0f, looked = 0.0f;
        int man = -1;
        game_init(&g);
        g.rng = 424242u + (unsigned)seed * 7919u;
        g.human_team[0] = g.human_team[1] = 0;
        g.tactical_ai = g.ai_support = g.enforce_three_v_three = g.use_role_profiles = g.shoulder_barge = 1;
        for (t = 0; t < 60 * 240; ++t) {
            game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
            if (g.arc_time <= 0.0f) last = -99.0f;
            if (g.arc_look > 0.0f && g.arc_looked != looked) {
                looks++; man = g.ball_player;
                assert(g.arc_time - last > 12.5f); last = g.arc_time;
                assert(hypotf((g.arc_team == 0 ? GAME_PITCH_LENGTH : 0.0f) - g.ball.x, GAME_PITCH_WIDTH * 0.5f - g.ball.z) > 45.0f);
            }
            if (g.arc_look > 0.0f && g.ball_team == g.arc_team && g.ball_player == man && g.arc_look < 1.4f) {
                n += 1.0; slow += hypotf(g.players[g.arc_team][man].vel_x, g.players[g.arc_team][man].vel_z);
            }
            if (was > 0.1f && g.ball_team < 0 && !g.restart_pending) {
                float near = 99.0f;
                for (i = 1; i < GAME_TEAM_SIZE; ++i) near = fminf(near, hypotf(g.players[1 - g.arc_team][i].x - g.players[g.arc_team][man].x, g.players[1 - g.arc_team][i].z - g.players[g.arc_team][man].z));
                hurried += near > 6.0f;      /* gone before he looked, and nobody near him */
                sent++;
            }
            looked = g.arc_looked;
            was = g.ball_team < 0 ? 0.0f : g.arc_look;
        }
    }
    for (seed = 0; seed < 12; ++seed) {
        GameInput in = { 0 };
        GamePlayer *c = &g.players[0][9];
        float bd = 99.0f, best = 99.0f;
        int who = -1;
        lone_runner(&g, 900u + (unsigned)seed * 7919u);
        for (i = 1; i < GAME_TEAM_SIZE; ++i) {
            GamePlayer *m = &g.players[0][i], *d = &g.players[1][i];
            m->x = i <= 3 ? 40.0f : 84.0f + (float)(i % 4) * 7.0f; m->z = 8.0f + 4.9f * (float)i; m->last_x = m->x; m->last_z = m->z;
            d->x = i >= 12 ? 60.0f : 108.0f + (float)(i % 3) * 6.0f; d->z = 10.0f + 6.0f * (float)i; d->last_x = d->x; d->last_z = d->z;
        }
        c->x = 97.0f + (float)(seed % 3) * 2.5f; c->z = (seed % 2 ? 24.0f : 52.0f) + (float)(seed / 2) * 1.8f; c->last_x = c->x; c->last_z = c->z; c->facing_x = 1.0f; c->facing_z = 0.0f;
        g.ball_team = 0; g.ball_player = 9; g.has_ball = 1; g.ball.in_flight = 0; g.steps_carried = 0;
        for (t = 0; t < 180 && g.ball_player == 9; ++t) { g.steps_carried = 0; g.team_possession_time[0] = 1.0f; game_update_two(&g, &in, NULL, 1.0f / 60.0f); }
        if (g.ball_player != 9 || g.restart_pending) continue;
        for (i = 1; i < GAME_TEAM_SIZE; ++i) {
            const GamePlayer *m = &g.players[0][i];
            float d = hypotf(m->x - c->x, m->z - c->z), out = hypotf(GAME_PITCH_LENGTH - m->x, GAME_PITCH_WIDTH * 0.5f - m->z);
            if (i != 9 && d > 6.0f && fabs(out - 51.0) < (who < 0 ? 3.0 : best)) { best = fabsf(out - 51.0f); bd = d; who = i; }
        }
        if (who < 0) continue;
        found++;
        in.move_x = (g.players[0][who].x - c->x) / bd; in.move_z = (g.players[0][who].z - c->z) / bd;
        for (t = 0; t < 8; ++t) game_update_two(&g, &in, NULL, 1.0f / 60.0f);
        in.pass_target = who + 1;       /* the man the stick points at: main.c picks him */
        in.handpass = 1;
        game_update_two(&g, &in, NULL, 1.0f / 60.0f);
        in.handpass = in.pass_target = 0; in.move_x = in.move_z = 0.0f;
        for (t = 0; t < 180 && !(g.ball_team >= 0 && g.ball_player != 9); ++t) game_update_two(&g, &in, NULL, 1.0f / 60.0f);
        reached += g.ball_team == 0 && g.ball_player == who;
    }
    printf("back to the free man: %d looks in 24 minutes at %.1f m/s, %d sent early, %d of them with nobody near; a person has a man out behind him %d of 12, and the pass back reaches him %d\n", looks, slow / fmax(n, 1.0), sent, hurried, found, reached);
    fflush(stdout);
    assert(looks >= 15 && slow / n < 3.2 && hurried <= looks / 10 && found >= 10 && reached >= (found * 3) / 4);
}

static void test_hit_as_he_picks_it_up(void)
{
    static GameState g;
    int seed, t, hit = 0, won = 0, behind = 0, frees = 0;
    for (seed = 0; seed < 60; ++seed) {
        int from_behind = seed >= 40, was = 0;
        GamePlayer *k = &g.players[1][5], *d = &g.players[0][9];
        GameInput in = { 0 };
        lone_runner(&g, 700u + (unsigned)seed * 7919u);
        k->x = 60.0f; k->z = 42.5f; k->facing_x = 1.0f; k->facing_z = 0.0f; k->last_x = k->x; k->last_z = k->z;
        g.ball_team = g.ball_player = -1; g.has_ball = 0; g.ball.in_flight = 0; g.ball.x = 60.36f; g.ball.z = 42.5f; g.ball.height = GAME_BALL_REST;
        g.pickup_team = 1; g.pickup_player = 5; g.pickup_time = 0.575f; g.pickup_running = 0; k->action = GAME_ACT_PICKUP; k->action_time = 0.0f;
        if (from_behind) { d->x = 58.2f; d->z = 42.5f; d->vel_x = 6.0f; d->vel_z = 0.0f; }
        else { d->x = 60.1f; d->z = 40.7f; d->vel_x = 0.0f; d->vel_z = 6.0f; }
        d->facing_x = d->vel_x / 6.0f; d->facing_z = d->vel_z / 6.0f; d->last_x = d->x - d->vel_x / 60.0f; d->last_z = d->z - d->vel_z / 60.0f; d->tackle_cooldown = 0.0f;
        for (t = 0; t < 90 && g.ball_team < 0 && !g.restart_pending; ++t) {
            in.move_x = d->vel_x > 1.0f ? 1.0f : 0.0f; in.move_z = in.move_x > 0.0f ? 0.0f : 1.0f;
            in.tackle = t == 8; in.pickup = t > 14;
            game_update_two(&g, &in, NULL, 1.0f / 60.0f);
            if (k->bowled_time > 0.0f && !was) { was = 1; if (from_behind) behind++; else hit++; assert(k->action != GAME_ACT_PICKUP && g.pickup_team != 1); }
            if (was && g.restart_pending) { frees++; assert(g.restart_type == GAME_RESTART_FREE && g.ball_team == 1 && g.last_foul_type == GAME_FOUL_TECHNICAL); }
        }
        won += was && !from_behind && g.ball_team == 0;
    }
    printf("hit as he picks it up: %d of 40 from the side, %d frees against him, %d got away with it and won the ball; %d of 20 from behind\n", hit, frees, won, behind);
    fflush(stdout);
    assert(hit >= 34 && frees >= (4 * hit) / 5 && frees < hit && won > 0 && behind == 0);      /* nearly always a free, and now and then not seen */
}

static void test_tackle_and_barge_body_separation(void)
{
    GameState game;
    GameInput h_in = {0}, a_in = {0};
    int i, saw_barge = 0;

    /* 1. Head-on movement must not allow players to interpenetrate closer than 0.84 m */
    game_init(&game);
    game.restart_pending = 0;
    game.human_team[0] = 1; game.human_team[1] = 1;
    game.team_selected[0] = 9; game.team_selected[1] = 9;
    game.selected_player = 9;
    game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].x = 70.0f; game.players[0][9].z = 42.5f;
    game.players[1][9].x = 71.2f; game.players[1][9].z = 42.5f;
    h_in.move_x = 1.0f; h_in.sprint = 1;
    a_in.move_x = -1.0f; a_in.sprint = 1;
    for (i = 0; i < 45; i++) {
        float dx, dz, dist;
        game_update_two(&game, &h_in, &a_in, 1.0f / 60.0f);
        dx = game.players[1][9].x - game.players[0][9].x;
        dz = game.players[1][9].z - game.players[0][9].z;
        dist = sqrtf(dx * dx + dz * dz);
        assert(dist >= 0.675f);
    }

    /* 2. Shoulder barge contact pushes carrier and tackler apart >= 0.95 m */
    for (i = 0; i < 30 && !saw_barge; i++) {
        float dx, dz, dist;
        game_init(&game);
        game.rng = (unsigned int)(100 + i * 7919);
        game.restart_pending = 0;
        game.shoulder_barge = 1;
        game.human_team[0] = 1; game.human_team[1] = 1;
        game.team_selected[0] = 9; game.team_selected[1] = 4;
        game.selected_player = 9;
        game.ball_team = 0; game.ball_player = 9;
        game.players[0][9].x = 70.0f; game.players[0][9].z = 42.5f;
        game.players[0][9].facing_x = 1.0f; game.players[0][9].facing_z = 0.0f;
        game.players[1][4].x = 70.3f; game.players[1][4].z = 42.3f;
        game.players[1][4].facing_x = 0.0f; game.players[1][4].facing_z = 1.0f;
        game.players[1][4].movement = 0.9f;
        h_in = (GameInput){0}; h_in.move_x = 1.0f;
        a_in = (GameInput){0}; a_in.move_z = 1.0f; a_in.sprint = 1; a_in.tackle = 1;
        game_update_two(&game, &h_in, &a_in, 1.0f / 60.0f);
        dx = game.players[1][4].x - game.players[0][9].x;
        dz = game.players[1][4].z - game.players[0][9].z;
        dist = sqrtf(dx * dx + dz * dz);
        if (game.event == GAME_EVENT_SHOULDER_BARGE) {
            assert(dist >= 0.95f);
            saw_barge = 1;
        }
    }
    assert(saw_barge);
}

static void test_two_v_two_throw_in_and_keeper_sweeper(void)
{
    GameState game;
    GameInput in = {0};
    float k0;
    int i;

    game_init(&game);
    game.two_v_two_throw_in = 1;
    game_start_half(&game, 1);
    for (i = 7; i <= 8; i++) {
        assert(fabsf(game.players[0][i].z - GAME_PITCH_WIDTH * 0.5f) < 2.0f);
        assert(fabsf(game.players[1][i].z - GAME_PITCH_WIDTH * 0.5f) < 2.0f);
    }

    game_init(&game);
    game.keeper_sweeper = 1;
    game.use_role_profiles = 1;
    game.restart_pending = 0;
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 10.0f; game.ball.z = 42.5f; game.ball.height = GAME_BALL_REST;
    game.ball.in_flight = 0;
    k0 = game.players[0][0].x;
    for (i = 0; i < 15; i++) game_update(&game, in, 1.0f / 60.0f);
    assert(game.players[0][0].x > k0 + 0.5f);
    assert(game_role_profile(7).speed_scale > game_role_profile(1).speed_scale);
}

static void test_county_profile_differences(void)
{
    GaelicCountyProfile fast = game_county_profile(2);
    GaelicCountyProfile durable = game_county_profile(3);
    GameState a, b;
    GameInput in = {0};

    assert(fast.speed_scale > durable.speed_scale);
    assert(fast.stamina_drain_scale > durable.stamina_drain_scale);

    game_init(&a);
    game_set_teams(&a, 2, 0, 9);
    a.use_role_profiles = 1;
    a.restart_pending = 0;
    a.players[0][9].x = 70.0f; a.players[0][9].z = 42.5f;

    game_init(&b);
    game_set_teams(&b, 3, 0, 9);
    b.use_role_profiles = 1;
    b.restart_pending = 0;
    b.players[0][9].x = 70.0f; b.players[0][9].z = 42.5f;

    in.move_x = 1.0f; in.sprint = 1;
    for (int i = 0; i < 60; i++) {
        game_update(&a, in, 1.0f / 60.0f);
        game_update(&b, in, 1.0f / 60.0f);
    }
    assert(a.players[0][9].x > b.players[0][9].x);
    assert(b.players[0][9].stamina > a.players[0][9].stamina);
}

static void test_advantage_play_on_and_callback(void)
{
    GameState game;
    GameInput in = {0};

    game_init(&game);
    game.advantage_enabled = 1;
    game.restart_pending = 0;
    game.selected_player = 9;
    game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].x = 65.0f; game.players[0][9].z = 42.5f;
    game_force_foul(&game, 1, 5, GAME_FOUL_TECHNICAL);
    assert(game.event == GAME_EVENT_ADVANTAGE);
    assert(game.advantage_team == 0);
    assert(game.referee.signal == GAME_SIGNAL_FREE);
    assert(!game.restart_pending);

    /* Advancing >= 8 m clears advantage cleanly without stopping play. */
    in.move_x = 1.0f; in.sprint = 1;
    for (int i = 0; i < 90 && game.advantage_team >= 0; i++)
        game_update(&game, in, 1.0f / 60.0f);
    assert(game.advantage_team == -1);
    assert(!game.restart_pending);

    /* Stalling without headway calls it back for the free kick. */
    game_init(&game);
    game.advantage_enabled = 1;
    game.restart_pending = 0;
    game.selected_player = 9;
    game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].x = 65.0f; game.players[0][9].z = 42.5f;
    game_force_foul(&game, 1, 5, GAME_FOUL_TECHNICAL);
    assert(game.advantage_team == 0);
    in = (GameInput){0};
    for (int i = 0; i < 180 && !game.restart_pending; i++)
        game_update(&game, in, 1.0f / 60.0f);
    assert(game.restart_pending && game.restart_type == GAME_RESTART_FREE);
    assert(game.event == GAME_EVENT_ADVANTAGE_CALLBACK);
    assert(game.referee.signal == GAME_SIGNAL_FREE);
}

static void test_human_fisted_point_and_defender_recovery(void)
{
    GameState game, base, tact;
    GameInput in = {0};

    /* 1. Human inside 15m facing the goal posts scores a fisted point via handpass. */
    game_init(&game);
    game.use_role_profiles = 1;
    game.restart_pending = 0;
    game.selected_player = 13;
    game.ball_team = 0; game.ball_player = 13;
    game.players[0][13].x = GAME_PITCH_LENGTH - 10.0f;
    game.players[0][13].z = GAME_PITCH_WIDTH * 0.5f;
    game.players[0][13].facing_x = 1.0f;
    game.players[0][13].facing_z = 0.0f;
    game.players[1][0].x = GAME_PITCH_LENGTH - 2.0f;
    game.players[1][0].z = GAME_PITCH_WIDTH * 0.5f + 6.0f;
    in.handpass = 1; in.move_x = 1.0f;
    game_update(&game, in, 1.0f / 60.0f);
    in = (GameInput){0};
    for (int i = 0; i < 90 && game.team_points[0] == 0; i++)
        game_update(&game, in, 1.0f / 60.0f);
    assert(game.team_points[0] == 1);
    assert(game.event == GAME_EVENT_POINT);

    /* 2. Midfielder caught upfield behind the ball sprints back to recover when tactical_ai is on. */
    game_init(&base);
    base.restart_pending = 0;
    base.human_team[1] = 1; base.team_selected[1] = 10;
    base.ball_team = 1; base.ball_player = 10;
    base.ball.x = 52.0f; base.ball.z = 42.5f;
    base.players[1][10].x = 52.0f; base.players[1][10].z = 42.5f;
    base.players[0][5].x = 53.0f; base.players[0][5].z = 42.5f;
    base.players[0][7].x = 61.5f; base.players[0][7].z = 32.0f;
    tact = base;
    tact.tactical_ai = 1;
    float fastest = 0.0f, fastest_base = 0.0f;
    for (int i = 0; i < 90; i++) {      /* long enough to get up to speed: nobody sprints from a stand at once */
        base.protect_time = 0.5f;
        tact.protect_time = 0.5f;
        game_update_two(&base, &in, &in, 1.0f / 60.0f);
        game_update_two(&tact, &in, &in, 1.0f / 60.0f);
        fastest = fmaxf(fastest, hypotf(tact.players[0][7].vel_x, tact.players[0][7].vel_z));
        fastest_base = fmaxf(fastest_base, hypotf(base.players[0][7].vel_x, base.players[0][7].vel_z));
    }
    assert(tact.players[0][7].x < 61.5f - 5.0f);
    assert(fastest > 7.0f && fastest_base < 6.0f);      /* a sprint, against the ordinary jog */
}

static void test_penalty_keeper_rush_mindgames(void)
{
    GameState game;
    GameInput home_in = {0}, away_in = {0};

    game_init(&game);
    game.keeper_sweeper = 1;
    game.restart_pending = 0;
    game.ball_team = 0; game.ball_player = 9;
    game.players[0][9].x = GAME_PITCH_LENGTH - 12.0f;
    game.players[0][9].z = GAME_PITCH_WIDTH * 0.5f;
    game_force_foul(&game, 1, 2, GAME_FOUL_TECHNICAL);
    assert(game.restart_pending && game.restart_type == GAME_RESTART_PENALTY);

    away_in.jockey = 1; away_in.move_z = -0.8f;
    for (int i = 0; i < 90; i++)
        game_update_two(&game, &home_in, &away_in, 1.0f / 60.0f);
    assert(game.penalty_keeper_rush == 1);
    assert(game.keeper_guess == -1);
    /* Rules 2.4, 4.15: he may move along his line but not off it before the kick. */
    assert(fabsf(game.players[1][0].x - GAME_PITCH_LENGTH) < 0.6f);
}

static void test_short_kickout_corner_back_lanes(void)
{
    GameState game;
    GameInput in = {0};

    game_init(&game);
    game.keeper_sweeper = 1;
    game.restart_pending = 1;
    game.restart_type = GAME_RESTART_KICKOUT;
    game.ball_team = 0; game.ball_player = 0;
    game.players[0][1].x = 24.0f; game.players[0][1].z = 35.0f;
    game.players[0][3].x = 24.0f; game.players[0][3].z = 50.0f;
    for (int i = 0; i < 120; i++)
        game_update(&game, in, 1.0f / 60.0f);
    assert(game.players[0][1].z < 22.0f);
    assert(game.players[0][3].z > 63.0f);
    assert(game_distance_to_goal(1, game.players[0][1].x, game.players[0][1].z) >= GAME_SCORING_ARC);
    assert(game_distance_to_goal(1, game.players[0][3].x, game.players[0][3].z) >= GAME_SCORING_ARC);
}

static void test_fist_pass_aloft_longer_handpass(void)
{
    GameState short_g, long_g;
    GameInput in = {0};

    game_init(&short_g);
    short_g.use_role_profiles = 1;
    short_g.restart_pending = 0;
    short_g.selected_player = 9;
    short_g.ball_team = 0; short_g.ball_player = 9;
    short_g.players[0][9].x = 70.0f; short_g.players[0][9].z = 42.5f;
    short_g.players[0][9].facing_x = 1.0f; short_g.players[0][9].facing_z = 0.0f;
    short_g.players[0][11].x = 75.0f; short_g.players[0][11].z = 42.5f;

    long_g = short_g;
    long_g.players[0][11].x = 87.0f; long_g.players[0][11].z = 42.5f;

    in.handpass = 1; in.move_x = 1.0f;
    game_update(&short_g, in, 1.0f / 60.0f);
    for (int i = 0; i < 40 && short_g.ball_team >= 0; i++)
        game_update(&short_g, (GameInput){0}, 1.0f / 60.0f);

    game_update(&long_g, in, 1.0f / 60.0f);
    for (int i = 0; i < 40 && long_g.ball_team >= 0; i++)
        game_update(&long_g, (GameInput){0}, 1.0f / 60.0f);

    assert(short_g.ball.in_flight && long_g.ball.in_flight);
    assert(long_g.ball.velocity_y > short_g.ball.velocity_y + 0.5f);
}

static void test_gaelic_substitutions_bench_blood_and_black_card(void)
{
    GameState game;
    int i;
    game_init(&game);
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

    /* Temporary blood sub does not consume tactical bench allowance */
    assert(game_substitute(&game, 0, 6, GAME_SUB_BLOOD) == 1);
    assert(game.blood_sub_active[0][6] == 1);
    assert(game.blood_subs_used[0] == 1);
    assert(game.subs_used[0] == GAME_MAX_SUBS);
    assert(game_substitute(&game, 0, 6, GAME_SUB_BLOOD) == 1);
    assert(game.blood_sub_active[0][6] == 0);

    /* Red card cannot be replaced; sin-binned black card can permanently swap */
    game.players[1][3].off = 2;
    assert(game_substitute(&game, 1, 3, GAME_SUB_BLACK_CARD) == 0);
    game.players[1][4].off = 1;
    game.players[1][4].sin_bin = 300.0f;
    assert(game_substitute(&game, 1, 4, GAME_SUB_BLACK_CARD) == 1);
    assert(game.players[1][4].off == 0);
    assert(game.players[1][4].sin_bin == 0.0f);
    assert(game.subs_used[1] == 1);

    game.players[1][9].stamina = 0.28f;
    assert(game_auto_substitute_tired(&game, 1, 0.45f) == 9);
    assert(fabsf(game.players[1][9].stamina - 1.0f) < 1e-5f);
}

static void test_gaelic_extra_time_and_11m_shootout(void)
{
    GameState game;
    GameInput in = { 0 };
    game_init(&game);
    game.team_goals[0] = 1; game.team_points[0] = 11; /* 14 */
    game.team_goals[1] = 2; game.team_points[1] = 8;  /* 14 */
    assert(game_is_level(&game));
    game.players[0][7].stamina = 0.30f;
    game_start_extra_time(&game, 1);
    assert(game.half == 3);
    assert(game.event == GAME_EVENT_EXTRA_TIME);
    assert(game.players[0][7].stamina >= 0.72f);

    /* 11m penalty shootout */
    game_start_shootout(&game);
    assert(game.shootout_active == 1);
    assert(game.shootout_turn == 0);
    assert(game.restart_type == GAME_RESTART_PENALTY);
    assert(fabsf(game.ball.x - (GAME_PITCH_LENGTH - GAME_PENALTY_SPOT)) < 0.1f);

    /* Live penalty goal into the corner scores 1 in shootout without mutating match score */
    game.ball_team = -1;
    game.ball_player = -1;
    game.restart_pending = 0;
    game.ball.x = GAME_PITCH_LENGTH - 0.5f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f + 2.7f;
    game.ball.height = 1.1f;
    game.ball.velocity_x = 22.0f;
    game.ball.velocity_y = 0.0f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    game_update(&game, in, 0.05f);
    assert(game.shootout_score[0] == 1);
    assert(game.shootout_kicks[0] == 1);
    assert(game.shootout_turn == 1);
    assert(game.team_goals[0] == 1 && game.team_points[0] == 11);

    /* Over the bar on an 11m penalty shootout kick counts as a miss for Away */
    game.ball_team = -1;
    game.ball_player = -1;
    game.restart_pending = 0;
    game.ball.x = 0.5f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 4.0f;
    game.ball.velocity_x = -20.0f;
    game.ball.velocity_y = 0.5f;
    game.ball.velocity_z = 0.0f;
    game.ball.in_flight = 1;
    game_update(&game, in, 0.05f);
    assert(game.shootout_score[1] == 0);
    assert(game.shootout_kicks[1] == 1);
    assert(game.shootout_turn == 0);

    /* Reach sudden death (4-4 after 5 rounds) then Home wins round 6 */
    assert(game_shootout_advance(&game, 0) == 0); /* Home misses kick 2 (1-0) */
    assert(game_shootout_advance(&game, 1) == 0); /* Away hits kick 2   (1-1) */
    for (int r = 2; r < 5; r++) {
        assert(game_shootout_advance(&game, 1) == 0);
        assert(game_shootout_advance(&game, 1) == 0);
    }
    assert(game.shootout_kicks[0] == 5 && game.shootout_kicks[1] == 5);
    assert(game.shootout_active == 1);
    assert(game_shootout_advance(&game, 1) == 0); /* Home hits 6th */
    assert(game_shootout_advance(&game, 0) == 1); /* Away misses 6th -> Home wins! */
    assert(game.shootout_active == 0);
    assert(game.shootout_winner == 0);
    assert(game.event == GAME_EVENT_SHOOTOUT_WIN);
}

/* The rules that changed for 2026, or that the game had wrong, against the March 2026 Official Guide, Part 2. */
static void loose(GameState *g, float x, float z, float h, float vx, float vy)
{
    game_init(g);
    park_defence(g);
    g->ball_team = g->ball_player = -1;
    g->ball.x = x; g->ball.z = z; g->ball.height = h;
    g->ball.velocity_x = vx; g->ball.velocity_y = vy; g->ball.velocity_z = 0.0f;
    g->ball.in_flight = 1;
    g->last_release_team = 0; g->last_release_player = 11; g->last_touch_team = 0;
}

static void test_rules_2026(void)
{
    static GameState g;
    GameInput in = { 0 };
    const float mid = GAME_PITCH_WIDTH * 0.5f, end = GAME_PITCH_LENGTH;
    int i;

    /* 2.1: one from each side in the middle, the second men on opposite sidelines who swap at half-time */
    for (i = 1; i <= 2; i++) {
        game_init(&g);
        game_start_half(&g, i);
        assert(fabsf(g.players[0][7].z - mid) < 0.1f && fabsf(g.players[1][7].z - mid) < 0.1f);
        assert(g.players[0][7].x < end * 0.5f && g.players[1][7].x > end * 0.5f);
        assert((g.players[0][8].z < 2.0f) == (i == 1) && (g.players[1][8].z > GAME_PITCH_WIDTH - 2.0f) == (i == 1));
    }
    /* 4.13: a hand-pass into the net is no goal, a free out; over the bar it is a point; a kick is a goal */
    loose(&g, end - 0.3f, mid, 1.2f, 20.0f, 0.0f);
    g.release_by_hand = 1; g.kick_origin_x = end - 9.0f; g.kick_origin_z = mid;
    game_update(&g, in, 0.05f);
    assert(g.event == GAME_EVENT_HAND_GOAL && g.team_goals[0] == 0 && g.restart_pending && game_restart_team(&g) == 1);
    loose(&g, end - 0.3f, mid, 4.0f, 20.0f, 0.0f);
    g.release_by_hand = 1;
    game_update(&g, in, 0.05f);
    assert(g.event == GAME_EVENT_POINT);
    loose(&g, end - 0.3f, mid, 1.2f, 20.0f, 0.0f);
    game_update(&g, in, 0.05f);
    assert(g.event == GAME_EVENT_GOAL);
    /* 3.1: a kick from a mark outside the arc is worth two; 4.9: running in after the kick is allowed */
    loose(&g, end - 5.2f, mid, 2.0f, 30.0f, 0.0f);
    g.players[0][g.selected_player].x = end - 2.0f; g.players[0][g.selected_player].z = mid;
    g.players[0][g.selected_player].jump_time = 0.4f;
    in.high_field = 1;
    game_update(&g, in, 0.05f);
    assert(g.event != GAME_EVENT_SQUARE_BALL);
    in.high_field = 0;
    /* 2.2 (i), (ii): technical fouls by a defender near his own goal */
    for (i = 0; i < 3; i++) {
        static const float x[3] = { 9.0f, 9.0f, 3.0f }, dz[3] = { 5.0f, 25.0f, 2.0f };
        game_init(&g);
        g.ball_team = g.prev_ball_team = 0; g.ball_player = g.prev_ball_player = 2; game_select_player(&g, 2);
        g.players[0][2].x = x[i]; g.players[0][2].z = mid + dz[i];
        g.last_was_bounce = 1;
        in.bounce = 1;
        game_update(&g, in, 1.0f / 60.0f);
        in.bounce = 0;
        assert(g.restart_pending && game_restart_team(&g) == 1);
        if (i == 2) assert(g.restart_type == GAME_RESTART_PENALTY);
        else assert(g.restart_type == GAME_RESTART_FREE && fabsf(g.ball.x - 13.0f) < 0.01f &&
                    fabsf(g.ball.z - (i ? mid + dz[i] : mid)) < 0.6f);
    }
    /* 2.8: a 45 is kicked off the ground, and a good one goes over */
    loose(&g, 1.0f, mid + 12.0f, 1.2f, -12.0f, 0.0f);
    g.tactical_ai = 1;
    g.last_touch_team = 0;
    game_update_two(&g, NULL, NULL, 0.1f);
    assert(g.event == GAME_EVENT_FORTY_FIVE && g.restart_type == GAME_RESTART_FORTY_FIVE && game_restart_team(&g) == 1);
    assert(fabsf(g.ball.x - 45.0f) < 0.01f);
    for (i = 0; i < 60 * 12 && g.restart_pending; i++) {
        game_update_two(&g, NULL, NULL, 1.0f / 60.0f);
        if (g.restart_pending && g.ball_team == 1 && g.players[1][g.ball_player].action != GAME_ACT_NONE)
            assert(g.players[1][g.ball_player].action == GAME_ACT_GROUND_KICK);
    }
    assert(!g.restart_pending && g.ball.height < 0.5f && g.kick_no_two);
    /* 4.16: fifteen seconds over a mark, then it is the other side's */
    loose(&g, 124.0f, mid, 2.0f, 10.0f, 0.0f);
    g.players[0][g.selected_player].x = 125.0f; g.players[0][g.selected_player].z = mid;
    g.kick_clean = 1; g.kick_origin_x = 90.0f; g.kick_origin_z = mid; g.last_release_player = 4;
    in.high_field = 1;
    game_update(&g, in, 0.05f);
    in.high_field = 0;
    assert(g.event == GAME_EVENT_ADVANCED_MARK);
    for (i = 0; i < 60 * 14; i++) game_update(&g, in, 1.0f / 60.0f);
    assert(game_restart_team(&g) == 0);
    for (i = 0; i < 90 && g.event != GAME_EVENT_MARK_EXPIRED; i++) game_update(&g, in, 1.0f / 60.0f);
    assert(g.event == GAME_EVENT_MARK_EXPIRED && game_restart_team(&g) == 1);
    /* 2.14: the goalkeeper makes the fourth man back; upfield he has to be replaced */
    for (i = 0; i < 2; i++) {
        int p, t;
        game_init(&g);
        g.enforce_three_v_three = 1;
        g.restart_pending = 0;
        for (p = 1; p < GAME_TEAM_SIZE; p++) g.players[0][p].x = p <= 3 ? 40.0f : 90.0f;
        if (i) g.players[0][0].x = 90.0f;
        for (t = 0; t < 30 && g.event != GAME_EVENT_THREE_V_THREE; t++) {
            if (i) g.players[0][0].x = 90.0f;
            game_update(&g, in, 1.0f / 30.0f);
        }
        assert((g.event == GAME_EVENT_THREE_V_THREE) == i);
    }
    /* 2.3: five changes, and three more in extra time */
    game_init(&g);
    for (i = 1; i <= 6; i++) assert(game_substitute(&g, 0, i, 0) == (i <= 5));
    game_start_extra_time(&g, 1);
    for (i = 1; i <= 4; i++) assert(game_substitute(&g, 0, i, 0) == (i <= 3));
    game_start_extra_time(&g, 2);
    assert(!game_substitute(&g, 0, 5, 0));
}

/* A shoot-out used to go on for ever: a low penalty counted as missed as soon as it was rolling, and
 * everybody waiting at halfway was whistled for leaving a half short. */
static void test_shootout_between_computer_sides_ends(void)
{
    int seed, scored = 0, kicks = 0;
    for (seed = 1; seed <= 20; seed++) {
        static GameState game;
        int tick;
        game_init(&game);
        game.tactical_ai = game.enforce_three_v_three = game.advantage_enabled = 1;
        game_start_shootout(&game);
        game.rng = (unsigned)seed * 7919u;
        for (tick = 0; tick < 60 * 120 && game.shootout_active; tick++) {
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            assert(game.event != GAME_EVENT_THREE_V_THREE);
        }
        assert(!game.shootout_active);
        assert(game.shootout_winner == (game.shootout_score[0] > game.shootout_score[1] ? 0 : 1));
        scored += game.shootout_score[0] + game.shootout_score[1];
        kicks += game.shootout_kicks[0] + game.shootout_kicks[1];
    }
    printf("shoot-outs: 20 played to a winner, %d of %d penalties scored\n", scored, kicks);
    assert(scored * 2 > kicks && scored < kicks);
}

static void test_gaelic_throw_in_early_entry_infringement(void)
{
    GameState game;
    GameInput in = { 0 };
    game_init(&game);
    game.throw_in_enforce = 1;
    game.two_v_two_throw_in = 1;
    game_start_half(&game, 1);
    assert(game.throw_in_active == 1);

    /* Non-midfielder enters the 45m zone early before throw-in lands */
    game.players[1][12].x = 88.0f;
    game_update(&game, in, 1.0f / 60.0f);
    assert(game.event == GAME_EVENT_THROW_IN_FOUL);
    assert(game.throw_in_active == 0);
    assert(game.restart_pending == 1);
    assert(game.ball_team == 0);
}

static void test_gaelic_zonal_screen_and_keeper_overload(void)
{
    GameState game;
    GameInput hold = { 0 };
    int i;
    game_init(&game);
    game.tactical_ai = 1;
    game.ai_support = 1;
    game.keeper_sweeper = 1;
    game.enforce_three_v_three = 1;
    game_set_tactical_shape(&game, 0, GAME_TACTIC_TRADITIONAL);
    game_set_tactical_shape(&game, 1, GAME_TACTIC_ZONAL_12);
    assert(strcmp(game_tactical_shape_name(game.tactical_shape[1]), "ZONAL12") == 0);

    /* Home holds possession past 82m: Home keeper advances for 12v11 overload,
     * while Away half-backs/half-forwards drop into their 24-45m zonal screen. */
    game.selected_player = 8;
    game.ball_team = 0;
    game.ball_player = 8;
    game.players[0][8].x = 90.0f;
    game.players[0][8].z = 12.0f;
    game.ball.x = 90.0f;
    game.ball.z = 12.0f;
    for (i = 0; i < 420; i++) {
        game.protect_time = 0.5f;
        game_update_two(&game, &hold, NULL, 1.0f / 60.0f);
        game.ball_team = 0;
        game.ball_player = 8;
        game.players[0][8].x = 90.0f;
        game.players[0][8].z = 12.0f;
        game.ball.x = 90.0f;
        game.ball.z = 12.0f;
    }
    assert(game.players[0][0].x > 40.0f);
    assert(game.players[1][10].x > 90.0f);
}

static void test_gaelic_two_point_arc_shot_and_fisted_point(void)
{
    GameState game;
    int i, seen_shoot = 0;

    /* 1. Carrier outside 40m arc against packed zonal screen attempts 2-pointer */
    game_init(&game);
    game.tactical_ai = 1;
    game.ai_support = 1;
    game_set_tactical_shape(&game, 0, GAME_TACTIC_ZONAL_12);
    game.ball_team = 1;
    game.ball_player = 10;
    game.players[1][10].x = 45.5f;
    game.players[1][10].z = GAME_PITCH_WIDTH * 0.5f;
    game.players[0][2].x = 24.0f;
    game.players[0][2].z = GAME_PITCH_WIDTH * 0.5f;
    game.players[0][5].x = 28.0f;
    game.players[0][5].z = GAME_PITCH_WIDTH * 0.5f;
    for (i = 0; i < 60 && !game.ball.in_flight; i++) {
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
        if (game.players[1][10].ai_intent == GAME_AI_SHOOT) seen_shoot = 1;
    }
    assert(seen_shoot == 1);
    assert(game.ball.in_flight);
    assert(game.kick_origin_x >= GAME_SCORING_ARC);

    /* 2. Angled carrier inside 13m line fists a quick 1-pointer */
    seen_shoot = 0;
    game_init(&game);
    game.tactical_ai = 1;
    game.ai_support = 1;
    game.ball_team = 0;
    game.ball_player = 14;
    game.players[0][14].x = GAME_PITCH_LENGTH - 11.0f;
    game.players[0][14].z = GAME_PITCH_WIDTH * 0.5f + 7.5f;
    game.players[1][3].x = GAME_PITCH_LENGTH - 4.0f;
    game.players[1][3].z = 12.0f;
    for (i = 0; i < 40 && !game.ball.in_flight; i++) {
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
        if (game.players[0][14].ai_intent == GAME_AI_SHOOT) seen_shoot = 1;
    }
    assert(seen_shoot == 1);
    assert(game.players[0][14].action == GAME_ACT_HANDPASS || game.event == GAME_EVENT_HANDPASSED);
}

static void test_gaelic_assist_profiles(void)
{
    GameState g;
    GaaMatchSettings s;

    /* STANDARD reproduces today's frontend defaults exactly (both frontends
     * enable the support runs at newMatch; the solo helper starts off). */
    game_init(&g);
    game_apply_assist_profile(&g, GAA_ASSISTS_STANDARD);
    assert(g.assist_profile == GAA_ASSISTS_STANDARD);
    assert(g.solo_rhythm == 0 && g.pass_assist_mode == 0 && g.ai_support == 1);

    game_apply_assist_profile(&g, GAA_ASSISTS_ARCADE);
    assert(g.solo_rhythm == 1 && g.pass_assist_mode == 0 && g.ai_support == 1);

    game_apply_assist_profile(&g, GAA_ASSISTS_SIMULATION);
    assert(g.solo_rhythm == 0 && g.pass_assist_mode == 2 && g.ai_support == 0);

    game_apply_assist_profile(&g, GAA_ASSISTS_STANDARD);
    assert(g.solo_rhythm == 0 && g.pass_assist_mode == 0 && g.ai_support == 1);

    /* Both games read the same GaaMatchSettings struct. */
    gaa_match_settings_default(&s);
    assert(s.assists == GAA_ASSISTS_STANDARD && s.difficulty == GAA_DIFFICULTY_AFL);
    s.difficulty = GAA_DIFFICULTY_ROOKIE;
    s.assists = GAA_ASSISTS_ARCADE;
    game_apply_match_settings(&g, &s);
    assert(g.assist_profile == GAA_ASSISTS_ARCADE && g.solo_rhythm == 1);
    assert(g.cpu_tuning[0].reaction > 1.0f && g.cpu_tuning[1].reaction > 1.0f);
    assert(g.cpu_tuning[0].pressing < 1.0f);
}

static void test_gaelic_seeded_ai_match_pacing(void)
{
    GameState game;
    int tick, total_scores;
    game_init(&game);
    game_set_teams(&game, 0, 2, 9);
    game.rng = 4242u;
    game.tactical_ai = 1;
    game.ai_support = 1;
    game.enforce_three_v_three = 1;
    game.keeper_sweeper = 1;
    game.use_role_profiles = 1;
    game.advantage_enabled = 1;
    game_set_tactical_shape(&game, 0, GAME_TACTIC_ZONAL_12);
    game_set_tactical_shape(&game, 1, GAME_TACTIC_HIGH_PRESS);
    game_start_half(&game, 1);

    /* Simulate 8 real minutes (28,800 ticks at 60Hz) AI-vs-AI */
    for (tick = 0; tick < 28800; tick++)
        game_update_two(&game, NULL, NULL, 1.0f / 60.0f);

    total_scores = game_total_score(&game, 0) + game_total_score(&game, 1);
    /* This seed scores without a wide once shot spread is mirrored per team. */
    assert(total_scores >= 3);
}

static void test_gaelic_rules_boundary_edge_cases(void)
{
    GameState game;
    GameInput input = {0};
    GamePlayer *me;
    int i;

    /* 1. Fisted / handpassed point from outside 40m arc scores 1 pt (kick_clean == 0) */
    game_init(&game);
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 0.3f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 4.0f;
    game.ball.velocity_x = 20.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 0;
    game.kick_no_two = 0;
    game.kick_origin_x = GAME_PITCH_LENGTH - 45.0f;
    game.kick_origin_z = GAME_PITCH_WIDTH * 0.5f;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_POINT);
    assert(game.team_points[0] == 1 && game.team_two_pointers[0] == 0);

    /* 2. A '45' restart (kick_no_two == 1) from outside 40m arc scores 1 pt, not 2 */
    game_init(&game);
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = GAME_PITCH_LENGTH - 0.3f;
    game.ball.z = GAME_PITCH_WIDTH * 0.5f;
    game.ball.height = 4.0f;
    game.ball.velocity_x = 20.0f;
    game.ball.in_flight = 1;
    game.kick_clean = 1;
    game.kick_no_two = 1;
    game.kick_origin_x = GAME_PITCH_LENGTH - 45.0f;
    game.kick_origin_z = GAME_PITCH_WIDTH * 0.5f;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_POINT);
    assert(game.team_points[0] == 1 && game.team_two_pointers[0] == 0);

    /* 3. Advanced mark inside 20m requires kick >= 20m: 19.5m flight -> NO mark */
    game_init(&game);
    me = &game.players[0][game.selected_player];
    me->x = 122.0f; me->z = 40.0f;
    for (i = 0; i < GAME_TEAM_SIZE; i++) {
        game.players[1][i].x = 20.0f;
        game.players[1][i].z = 10.0f;
    }
    game.ball_team = -1; game.ball_player = -1;
    game.ball.x = 121.5f; game.ball.z = 40.0f; game.ball.height = 2.0f;
    game.ball.velocity_x = 8.0f; game.ball.velocity_y = 0.0f; game.ball.in_flight = 1;
    game.kick_clean = 1; game.kick_origin_x = 102.5f; game.kick_origin_z = 40.0f;
    game.last_release_team = 0; game.last_release_player = 4; game.last_touch_team = 0;
    input.high_field = 1;
    game_update(&game, input, 0.05f);
    assert(game.event == GAME_EVENT_HIGH_FIELD);
    assert(!game.mark_play_on);

    /* 4. 3v3 half-field breach: <3 outfielders in own half for >0.75s awards free */
    game_init(&game);
    game.enforce_three_v_three = 1;
    for (i = 1; i < GAME_TEAM_SIZE; i++) {
        game.players[0][i].x = GAME_PITCH_LENGTH * 0.5f + 15.0f;
    }
    game.players[0][1].x = GAME_PITCH_LENGTH * 0.5f - 15.0f;
    game.players[0][2].x = GAME_PITCH_LENGTH * 0.5f - 15.0f; /* only 2 outfielders in own half */
    for (i = 0; i < 20; i++) {
        game_update(&game, (GameInput){0}, 0.05f);
        if (game.event == GAME_EVENT_THREE_V_THREE) break;
    }
    assert(game.event == GAME_EVENT_THREE_V_THREE);
    assert(game.restart_pending && game_restart_team(&game) == 1);
}

#define GAA_SYMMETRY_GAELIC 1
#define GAA_SYMMETRY_NAME "gaelic"
#include "../../shared/sports_core/tests/gaa_symmetry_gate.h"
#include "../../shared/sports_core/tests/fixed_step_conformance.h"

int main(void)
{
    test_initial_state();
    test_kickout_plans_release_at_multiple_rates();
    test_release_observer_does_not_drive_physics();
    test_release_cancelled_when_possession_lost();
    test_point_scoring();
    test_goal_scoring();
    test_four_step_turnover();
    test_player_movement_anim_state();
    test_solo_allows_next_bounce();
    test_consecutive_bounce_is_foul();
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
    test_tackle_wins_possession();
    test_cpu_tackles_home_carrier_after_closing_down();
    test_tactical_tackles_land_at_contact();
    test_human_tackle_lands_at_contact();
    test_held_up_carrier_draws_a_crowd();
    test_missed_cpu_tackle_keeps_off_ball_support();
    test_kick_curve_changes_ball_lateral_path();
    test_kicker_does_not_immediately_reclaim_own_kick();
    test_kick_types_have_distinct_trajectories();
    test_kickout_must_clear_arc_before_pickup();
    test_sideline_out_awards_opponent_kick_in();
    test_opponent_kick_in_awarded_to_home_team();
    test_non_scoring_endline_awards_defender();
    test_restart_player_stays_inside_pitch_bounds();
    test_strike_is_a_straight_red();
    test_dissent_moves_free_fifty_metres();
    test_black_card_sin_bin();
    test_black_card_denying_goal_chance_gives_penalty();
    test_yellow_then_black_is_red();
    test_advanced_mark();
    test_back_pass_to_keeper_is_a_free();
    test_goal_chance_zone();
    test_cpu_tackle_from_behind_is_a_free();
    test_cpu_chase_does_not_outrun_the_carrier();
    test_jockey_holds_goal_side();
    test_stamina_limits_a_long_sprint();
    test_advanced_mark_requires_inside_20m();
    test_breaking_ball_on_a_mistimed_jump();
    test_kickout_plan_moves_a_teammate();
    test_step_ring_and_overcarry();
    test_solo_and_bounce_reset_the_count();
    test_solo_rhythm_helper_is_off();
    test_over_shoulder_tackle_is_a_free();
    test_release_subtick_flight_rate_independence();
    test_away_human_support_respects_control();
    test_away_human_half_cover_respects_control();
    test_cpu_home_selected_player_can_support_and_press();
    test_cpu_home_selected_player_can_cover_half();
    test_tactical_ai_shape_and_support();
    test_tactical_ai_mirror_symmetry();
    test_three_v_three_full_update_grace_both_teams();
    test_tactical_human_override_preserves_shape();
    test_tactical_kickout_clears_arc_and_press();
    test_tactical_full_match_trace_and_debug_intents();
    test_radar_mapping();
    test_two_point_arc_boundary_and_deflection();
    test_high_point_above_15m_scores_point_not_wide();
    test_square_ball_in_small_rectangle();
    test_bouncing_ball_into_the_hands();
    test_chips_it_up_on_the_run();
    test_back_to_him_over_the_ball();
    test_surrounded_and_held_it_too_long();
    test_hand_on_the_ball_on_the_ground();
    test_gaelic_keeper_open_play_save_and_rebound();
    test_gaelic_goalpost_and_crossbar_rebound();
    test_shared_contract_adapter_parity();
    test_fixed_60hz_step_and_two_human_teams();
    test_pass_assist_modes_and_kick_types();
    test_shielding_shoulder_barge_and_stumble();
    test_tackle_and_barge_body_separation();
    test_shoulder_to_shoulder_for_a_loose_ball();
    test_push_off_stop_and_punch();
    test_hit_as_he_picks_it_up();
    test_back_to_the_free_man();
    test_one_lands_on_his_back();
    test_two_v_two_throw_in_and_keeper_sweeper();
    test_county_profile_differences();
    test_advantage_play_on_and_callback();
    test_human_fisted_point_and_defender_recovery();
    test_penalty_keeper_rush_mindgames();
    test_short_kickout_corner_back_lanes();
    test_fist_pass_aloft_longer_handpass();
    test_gaelic_substitutions_bench_blood_and_black_card();
    test_gaelic_extra_time_and_11m_shootout();
    test_shootout_between_computer_sides_ends();
    test_rules_2026();
    test_gaelic_throw_in_early_entry_infringement();
    test_gaelic_zonal_screen_and_keeper_overload();
    test_gaelic_two_point_arc_shot_and_fisted_point();
    test_gaelic_assist_profiles();
    test_gaelic_seeded_ai_match_pacing();
    test_gaelic_rules_boundary_edge_cases();
    {
        GameState game;
        GaaRenderConfig cfg = gaa_render_config_for_tier(GAA_RENDER_TIER_LAPTOP);
        GaaRenderSnapshot snap;
        game_init(&game);
        game.team_goals[1] = 1;
        game.team_points[1] = 18;
        game.team_two_pointers[1] = 3;
        game.ball_team = 1;
        game.ball_player = 14;
        game_build_render_snapshot(&game, 0.25f, &cfg, GAA_WEATHER_DUSK, 45.0f, 0.6f, &snap);
        assert(gaa_render_snapshot_valid(&snap));
        assert(snap.sport == GAA_SPORT_GAELIC_FOOTBALL);
        assert(snap.team_goals[1] == 1 && snap.team_points[1] == 18 && snap.team_two_pointers[1] == 3);
        assert(snap.ball.on_hurley == 0);
        assert(snap.players[1][14].has_ball == 1);
        assert(snap.weather == GAA_WEATHER_DUSK);
        assert(snap.tier == GAA_RENDER_TIER_LAPTOP);
    }
    {
        /* #603: deterministic state hash, wind physics & 2-pointer scorer attribution */
        GameState a, b, nw, w;
        GameInput inA = {0}, inB = {0};
        float accA = 0.0f, accB = 0.0f;
        game_init(&a);
        game_init(&b);
        game_set_wind(&a, 4.5f, -3.0f);
        game_set_wind(&b, 4.5f, -3.0f);
        inA.move_x = 1.0f; inA.sprint = 1;
        inB.move_x = -1.0f;
        for (int s = 0; s < 60; s++) {
            game_step_fixed(&a, &inA, &inB, 1.0f / 60.0f, &accA);
            game_step_fixed(&b, &inA, &inB, 1.0f / 60.0f, &accB);
        }
        assert(game_state_hash(&a) == game_state_hash(&b));

        /* Wind drifts a high ball in flight; baseline (wind_enabled=0) unaffected. */
        game_init(&nw);
        game_init(&w);
        assert(w.wind_enabled == 0);
        game_set_wind(&w, 0.0f, 12.0f);
        nw.has_ball = w.has_ball = 0;
        nw.ball_team = w.ball_team = -1;
        nw.ball.in_flight = w.ball.in_flight = 1;
        nw.ball.x = w.ball.x = 70.0f;
        nw.ball.z = w.ball.z = GAME_PITCH_WIDTH * 0.5f;
        nw.ball.height = w.ball.height = 5.0f;
        nw.ball.velocity_x = w.ball.velocity_x = 20.0f;
        nw.ball.velocity_y = w.ball.velocity_y = 6.0f;
        for (int s = 0; s < 30; s++) {
            game_update(&nw, (GameInput){0}, 1.0f / 60.0f);
            game_update(&w, (GameInput){0}, 1.0f / 60.0f);
        }
        assert(w.ball.z > nw.ball.z + 0.05f);

        /* 2-pointer scorer attribution */
        game_init(&a);
        a.has_ball = 0; a.ball_team = a.ball_player = -1;
        a.last_release_team = 0; a.last_release_player = 10;
        a.kick_clean = 1; a.kick_no_two = 0;
        a.kick_origin_x = GAME_PITCH_LENGTH - 45.0f; a.kick_origin_z = GAME_PITCH_WIDTH * 0.5f;
        a.ball.in_flight = 1; a.ball.x = GAME_PITCH_LENGTH - 0.1f; a.ball.z = GAME_PITCH_WIDTH * 0.5f;
        a.ball.height = 4.5f; a.ball.velocity_x = 22.0f; a.ball.velocity_y = 1.0f;
        game_update(&a, (GameInput){0}, 1.0f / 60.0f);
        assert(a.team_points[0] == 2 && a.team_two_pointers[0] == 1);
        assert(a.player_points[0][10] == 2 && a.player_two_pointers[0][10] == 1);
    }
    {
        /* #640: 2P fixed-step 60 Hz lockstep, packed netplay input, and season file persistence */
        GameState a, b, netA, netB;
        GameInput p1 = {0}, p2 = {0};
        float acc30 = 0.0f, acc60 = 0.0f;
        int p1StartX, p2StartX;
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
        for (int s = 0; s < 30; s++)
            game_step_fixed(&a, &p1, &p2, 1.0f / 30.0f, &acc30);
        for (int s = 0; s < 60; s++)
            game_step_fixed(&b, &p1, &p2, 1.0f / 60.0f, &acc60);
        assert(game_state_hash(&a) == game_state_hash(&b));
        assert((int)roundf(a.players[0][9].x * 100.0f) > p1StartX + 100);
        assert((int)roundf(a.players[1][10].x * 100.0f) < p2StartX - 100);

        /* Packed netplay inputs drive game_update_two deterministically. */
        uint16_t m0 = gaa_net_pack_fields(0.9f, 0.0f, 0.8f, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        uint16_t m1 = gaa_net_pack_fields(-0.9f, 0.0f, 0.0f, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0);
        GameInput u0 = {0}, u1 = {0};
        int kickLong = 0, sw = 0;
        gaa_net_unpack_fields(m0, &u0.move_x, &u0.move_z, &u0.power, &u0.sprint, &u0.handpass, &u0.kick,
                              &u0.kick_low, &kickLong, &u0.solo, &u0.pickup, &u0.tackle, &u0.jockey,
                              &sw, &u0.high_field, &u0.special);
        gaa_net_unpack_fields(m1, &u1.move_x, &u1.move_z, &u1.power, &u1.sprint, &u1.handpass, &u1.kick,
                              &u1.kick_low, &kickLong, &u1.solo, &u1.pickup, &u1.tackle, &u1.jockey,
                              &sw, &u1.high_field, &u1.special);
        game_init(&netA);
        game_init(&netB);
        for (int s = 0; s < 45; s++) {
            game_update_two(&netA, &u0, &u1, 1.0f / 60.0f);
            game_update_two(&netB, &u0, &u1, 1.0f / 60.0f);
        }
        assert(game_state_hash(&netA) == game_state_hash(&netB));

        /* Season & Championship disk persistence round-trip. */
        const char *savPath = "test_gaelic_season_640.sav"; /* #827 portable cwd path (was /tmp) */
        GaaSeasonState s1, s2;
        int nh = -1, na = -1;
        int pg[2][GAME_TEAM_SIZE] = {{0}}, pp[2][GAME_TEAM_SIZE] = {{0}}, p2s[2][GAME_TEAM_SIZE] = {{0}};
        gaa_season_init(&s1, 1, 0, 2026u);
        s1.active_mode = GAA_SEASON_CHAMPIONSHIP;
        assert(gaa_season_next_fixture(&s1, &nh, &na, NULL, 0) == 1);
        pg[0][13] = 2; pp[0][10] = 5; p2s[0][10] = 2;
        gaa_season_record_match(&s1, nh, na, 2, 11, 2, 1, 8, 0, pg, pp, p2s);
        assert(gaa_season_save_file(&s1, savPath) == 1);
        memset(&s2, 0, sizeof s2);
        assert(gaa_season_load_file(&s2, savPath) == 1);
        remove(savPath);
        assert(s2.sport == 1 && s2.user_county == 0);
        assert(s2.champ_round == s1.champ_round && s2.total_two_pointers == s1.total_two_pointers);
        assert(s2.wins == s1.wins && s2.losses == s1.losses);
        assert(s2.scorers[nh * GAME_TEAM_SIZE + 10].two_pointers == 2);
    }
    {
        /* Phase 1: canonical action timings and curve-kick spin propagation. */
        GameState g;
        game_init(&g);
        game_apply_canonical_action_timing();
        assert(game_action_contact(GAME_ACT_KICK) > 0.25f &&
               game_action_duration(GAME_ACT_KICK) > game_action_contact(GAME_ACT_KICK) + 0.30f);
        assert(game_action_contact(GAME_ACT_FREE_KICK) > 0.30f &&
               game_action_duration(GAME_ACT_FREE_KICK) > game_action_contact(GAME_ACT_FREE_KICK) + 0.30f);
        assert(game_action_contact(GAME_ACT_SOLO) > 0.20f &&
               game_action_duration(GAME_ACT_SOLO) > game_action_contact(GAME_ACT_SOLO));
        g.restart_pending = 0;
        g.ball_team = 0; g.ball_player = 9; g.has_ball = 1;
        g.players[0][9].x = 80.0f; g.players[0][9].z = 42.0f;
        g.players[0][9].facing_x = 1.0f; g.players[0][9].facing_z = 0.0f;
        GameInput in = {0};
        in.kick = 1; in.power = 0.8f; in.curve = 0.75f;
        for (int t = 0; t < 40; t++) {
            game_update(&g, in, 1.0f / 60.0f);
            in.kick = 0;
        }
        assert(g.ball.in_flight && fabsf(g.ball.curve) > 0.1f);
    }
    {
        /* #693: Multi-seed AI spacing, 3v3 structure, and tactical shape differentiation in Gaelic 3D */
        static const uint32_t seeds[3] = { 11u, 42u, 123u };
        static const int shapes[3] = { GAME_TACTIC_TRADITIONAL, GAME_TACTIC_ZONAL_12, GAME_TACTIC_HIGH_PRESS };
        for (int s = 0; s < 3; s++) {
            GameState g;
            GameInput dummy = {0};
            int samples = 0, sum_w5 = 0, max_w5 = 0;
            float sum_nn = 0.0f, min_long = 1e9f, min_lat = 1e9f;
            game_init(&g);
            g.rng = seeds[s];
            g.ai_support = 1;
            g.tactical_ai = 1;
            g.enforce_three_v_three = 1;
            g.human_team[0] = 0;
            g.human_team[1] = 0;
            game_set_tactical_shape(&g, 0, shapes[s]);
            game_set_tactical_shape(&g, 1, shapes[(s + 1) % 3]);
            game_apply_canonical_action_timing();
            for (int t = 0; t < 45 * 30; t++) {
                game_update_two(&g, &dummy, &dummy, 1.0f / 30.0f);
                if (t % 15 == 0 && !g.restart_pending) {
                    GameSpacingTelemetry sp;
                    game_measure_spacing(&g, &sp);
                    sum_w5 += sp.players_within_5m_of_ball;
                    if (sp.players_within_5m_of_ball > max_w5) max_w5 = sp.players_within_5m_of_ball;
                    sum_nn += sp.mean_nearest_neighbour_m;
                    if (sp.team_longitudinal_spread_m[0] < min_long) min_long = sp.team_longitudinal_spread_m[0];
                    if (sp.team_longitudinal_spread_m[1] < min_long) min_long = sp.team_longitudinal_spread_m[1];
                    if (sp.team_lateral_spread_m[0] < min_lat) min_lat = sp.team_lateral_spread_m[0];
                    if (sp.team_lateral_spread_m[1] < min_lat) min_lat = sp.team_lateral_spread_m[1];
                    samples++;
                }
            }
            assert(samples > 30);
            assert((float)sum_w5 / (float)samples < 4.0f);
            assert(max_w5 <= 7);
            assert(sum_nn / (float)samples > 4.5f);
            assert(min_long > 60.0f);
            assert(min_lat > 35.0f);
        }
    }
    test_sports_fixed_step_conformance("gaelic");
    test_sports_symmetry_gate();
    puts("Core game tests passed.");
    return 0;
}
