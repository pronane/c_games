/* carry_motion_tests.c - players keep moving through catches, pickups, kicks and hand-passes (#1050). */
#include "game.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;
static void check(int ok, const char *what)
{
    if (!ok) { printf("FAIL: %s\n", what); fails++; }
}

#define DT (1.0f / 60.0f)

/* Open play, everybody parked far away along the near sideline. */
static void open_play(GameState *g)
{
    int t, i;
    game_apply_canonical_action_timing();
    game_init(g);
    g->restart_pending = 0;
    g->restart_type = GAME_RESTART_NONE;
    g->ball_team = g->ball_player = -1;
    g->ball.in_flight = 0;
    g->throw_in_active = 0;
    for (t = 0; t < 2; t++)
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            GamePlayer *p = &g->players[t][i];
            p->x = t == 0 ? 5.0f + (float)i : 135.0f - (float)i;
            p->z = 2.0f;
            p->action = GAME_ACT_NONE;
            p->jump_time = 0.0f;
            p->last_x = p->x;
            p->last_z = p->z;
        }
}

static void put(GameState *g, int team, int i, float x, float z, float vx)
{
    GamePlayer *p = &g->players[team][i];
    p->x = x;
    p->z = z;
    p->facing_x = vx >= 0.0f ? 1.0f : -1.0f;
    p->facing_z = 0.0f;
    p->last_x = x - vx * DT;
    p->last_z = z;
}

static void hold(GameState *g, int team, int i)
{
    g->ball_team = g->prev_ball_team = team;
    g->ball_player = g->prev_ball_player = i;
    g->ball.x = g->players[team][i].x;
    g->ball.z = g->players[team][i].z;
    g->ball.height = 1.05f;
}

static void cpu_runs_solos_and_obeys_four_steps(void)
{
    GameState g;
    float x, slowest = 99.0f;
    int t, touches = 0, last = 0, steps = 0, fouled = 0;
    open_play(&g);
    g.tactical_ai = 1;
    put(&g, 1, 10, 110.0f, 42.0f, -7.0f);
    hold(&g, 1, 10);
    g.carry_budget = 99.0f;
    x = g.players[1][10].x;
    for (t = 0; t < 240; t++) {
        const GamePlayer *p = &g.players[1][10];
        float v;
        game_update_two(&g, NULL, NULL, DT);
        if (g.ball_team != 1 || g.ball_player != 10) break;
        v = (x - p->x) / DT;
        x = p->x;
        if (v < slowest) slowest = v;
        if (p->action != last && (p->action == GAME_ACT_SOLO || p->action == GAME_ACT_BOUNCE)) touches++;
        last = p->action;
        if (g.steps_carried > steps) steps = g.steps_carried;
        fouled |= g.event == GAME_EVENT_FOUR_STEPS || g.event == GAME_EVENT_ILLEGAL_BOUNCE;
    }
    check(t == 240, "CPU carrier with grass in front keeps the ball");
    check(slowest > 5.0f, "CPU carrier never stops while running into space");
    check(touches >= 3, "CPU carrier solos or bounces as he goes");
    check(steps <= GAME_CARRY_STEPS && !fouled, "CPU carrier stays inside four steps");
}

static void kick_and_handpass_keep_momentum(int handpass)
{
    GameState g;
    GameInput in = { 0 };
    float x0;
    int t, left = -1;
    float contact = game_action_contact(handpass ? GAME_ACT_HANDPASS : GAME_ACT_KICK);
    open_play(&g);
    put(&g, 0, 9, 60.0f, 42.0f, 7.0f);
    game_select_player(&g, 9);
    hold(&g, 0, 9);
    in.move_x = 1.0f;
    in.kick = !handpass;
    in.handpass = handpass;
    x0 = g.players[0][9].x;
    for (t = 0; t < 60 && left < 0; t++) {
        game_update_two(&g, &in, NULL, DT);
        memset(&in, 0, sizeof in);      /* stick released: momentum has to carry him */
        if (g.ball_team < 0) left = t;
    }
    check(left > 0, "ball is released");
    check(fabsf((float)left * DT - contact) < 2.5f * DT, "momentum does not move the release time");
    check(g.players[0][9].x - x0 > (handpass ? 0.7f : 1.2f), "player runs through his release");
}

static void set_play_taker_stands_still(void)
{
    GameState g;
    GameInput in = { 0 };
    float x0;
    int t;
    open_play(&g);
    put(&g, 0, 9, 60.0f, 42.0f, 7.0f);
    game_select_player(&g, 9);
    hold(&g, 0, 9);
    g.restart_pending = 1;
    g.restart_type = GAME_RESTART_FREE;
    in.kick = 1;
    in.power = 0.6f;
    x0 = g.players[0][9].x;
    for (t = 0; t < 40; t++) {
        game_update_two(&g, &in, NULL, DT);
        memset(&in, 0, sizeof in);
    }
    check(g.ball_team < 0, "free is taken");
    check(fabsf(g.players[0][9].x - x0) < 0.01f, "free taker still kicks from the spot");
}

static void catches_on_the_run(void)
{
    GameState g;
    int t, caught = 0;
    float slowest = 99.0f, x;
    open_play(&g);
    g.tactical_ai = 1;
    put(&g, 1, 10, 90.0f, 42.0f, -7.0f);
    g.ball.x = 84.0f;
    g.ball.z = 42.0f;
    g.ball.height = 1.4f;
    g.ball.velocity_x = 4.0f;
    g.ball.velocity_y = 1.5f;
    g.ball.velocity_z = 0.0f;
    g.ball.in_flight = 1;
    g.last_release_team = 1;
    g.last_release_player = 5;
    x = g.players[1][10].x;
    for (t = 0; t < 60; t++) {
        const GamePlayer *p = &g.players[1][10];
        game_update_two(&g, NULL, NULL, DT);
        if (g.ball_team == 1 && g.ball_player == 10) {
            if (!caught) check(p->jump_time <= 0.0f, "a chest-high pass is not a leap");
            else if ((x - p->x) / DT < slowest) slowest = (x - p->x) / DT;
            caught++;
        }
        x = p->x;
    }
    check(caught > 5, "runner takes a chest-high pass");
    check(slowest > 3.5f, "he keeps running as he takes it");
}

static void cpu_only_home_player_can_pick_up(void)
{
    GameState g;
    int t;
    open_play(&g);
    g.tactical_ai = 1;
    put(&g, 0, 9, 68.0f, 42.0f, 0.0f);
    game_select_player(&g, 9);
    g.ball.x = 70.0f;
    g.ball.z = 42.0f;
    g.ball.height = GAME_BALL_REST;
    for (t = 0; t < 120 && g.ball_team < 0; t++) game_update_two(&g, NULL, NULL, DT);
    check(g.ball_team == 0 && g.ball_player == 9, "selected player lifts a loose ball when no human is playing");
}

/* #1045: off the ball nobody jumps to a sprint, stops dead or turns about between two ticks. */
static void runners_have_inertia(void)
{
    GameState g;
    int t, k, sudden = 0, steps = 0, quick = 0;
    game_set_teams(&g, 0, 1, 9);
    g.rng = 424242u;
    g.tactical_ai = g.ai_support = 1;
    game_start_half(&g, 1);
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
        game_update_two(&g, NULL, NULL, DT);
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
    check(steps > 20000 && quick > steps / 50, "the match has running in it");
    check(sudden * 500 < steps, "players change speed and direction gradually");
}

/* #1052: takers run to the ball, others jog clear, and every restart is taken in bounded time with the
 * opposition the full distance away. */
static void nobody_teleports_at_restarts(void)
{
    int seed, t, k, jumps = 0, taken[8] = { 0 }, close_in = 0;
    float longest = 0.0f, waited = 0.0f, total = 0.0f;
    for (seed = 0; seed < 12; seed++) {
        static GameState g, was;
        game_set_teams(&g, 0, 1, 9);
        g.rng = 1000u + (unsigned)seed;
        g.tactical_ai = g.ai_support = g.enforce_three_v_three = g.keeper_sweeper = 1;
        game_start_half(&g, 1);
        waited = 0.0f;
        for (t = 0; t < 7200; t++) {
            was = g;
            game_update_two(&g, NULL, NULL, DT);
            if (g.restart_pending) {
                waited += DT;
                for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
                    const GamePlayer *a = &was.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                    const GamePlayer *b = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                    if (!a->off && !b->off && hypotf(b->x - a->x, b->z - a->z) > 1.0f) jumps++;
                }
                continue;
            }
            if (!was.restart_pending) continue;
            taken[was.restart_type]++;
            total += waited;
            if (waited > longest) longest = waited;
            waited = 0.0f;
            for (k = 0; k < GAME_TEAM_SIZE; k++) {
                const GamePlayer *b = &was.players[1 - was.ball_team][k];
                if (was.restart_type != GAME_RESTART_PENALTY && !b->off &&
                    hypotf(b->x - was.ball.x, b->z - was.ball.z) < GAME_KICKOUT_ARC_RADIUS - 0.5f) close_in++;
            }
        }
    }
    k = taken[GAME_RESTART_KICKOUT] + taken[GAME_RESTART_FREE] + taken[GAME_RESTART_SIDELINE];
    printf("restarts: %d taken, mean %.1f s, longest %.1f s; %d jumps over 1 m; %d opponents too close\n",
           k, total / (float)(k > 0 ? k : 1), longest, jumps, close_in);
    check(k > 60, "the matches have restarts in them");
    check(jumps == 0, "nobody jumps to a restart");
    check(longest < 8.0f, "a restart is taken in bounded time");
    check(close_in == 0, "opponents are the full distance away when it is taken");
}

int main(void)
{
    game_apply_canonical_action_timing();
    cpu_runs_solos_and_obeys_four_steps();
    kick_and_handpass_keep_momentum(0);
    kick_and_handpass_keep_momentum(1);
    set_play_taker_stands_still();
    catches_on_the_run();
    cpu_only_home_player_can_pick_up();
    runners_have_inertia();
    nobody_teleports_at_restarts();
    if (fails) { printf("carry_motion_tests: %d failures\n", fails); return 1; }
    printf("carry_motion_tests: all ok\n");
    return 0;
}
