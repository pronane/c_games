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

/* Owner, 24 Dec: three always stay up (and three back), and for a kick-out everybody but the kicker is out past
 * the 20 m line and outside the 13 m arc on it until the ball is kicked. */
static void three_stay_up_and_kickouts_are_clear(void)
{
    int seed, t, k, team, short_up = 0, short_back = 0, kickouts = 0, inside = 0;
    for (seed = 0; seed < 20; seed++) {
        static GameState g;
        int flying = 0;
        game_set_teams(&g, 0, 1, 9);
        g.rng = 1000u + (unsigned)seed;
        g.tactical_ai = g.ai_support = g.enforce_three_v_three = g.keeper_sweeper = 1;
        game_set_tactical_shape(&g, 1, GAME_TACTIC_HIGH_PRESS);
        game_start_half(&g, 1);
        for (t = 0; t < 7200; t++) {
            int now;
            game_update_two(&g, NULL, NULL, DT);
            now = g.kickout_in_progress && g.ball_team < 0 && g.ball.in_flight;
            if (now && !flying) {
                kickouts++;
                for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
                    const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                    float depth = g.kickout_team == 0 ? p->x : GAME_PITCH_LENGTH - p->x;
                    if (p->off || k == g.kickout_team * GAME_TEAM_SIZE + g.last_release_player) continue;
                    inside += depth < GAME_KICKOUT_LINE ||
                              hypotf(depth - GAME_KICKOUT_LINE, p->z - GAME_PITCH_WIDTH * 0.5f) < GAME_KICKOUT_ARC_RADIUS - 0.3f;
                }
            }
            flying = now;
            if (g.restart_pending || g.restart_type == GAME_RESTART_THROW_IN) continue;
            for (team = 0; team < 2; team++) {
                int up = 0, back = 0, need_up = 3, need_back = 3;
                for (k = 1; k < GAME_TEAM_SIZE; k++) {
                    const GamePlayer *p = &g.players[team][k];
                    if (p->off) { need_up -= k >= 12; need_back -= k <= 3; continue; }
                    if ((team == 0) == (p->x > GAME_PITCH_LENGTH * 0.5f)) up++; else back++;
                }
                short_up += up < need_up;
                short_back += back < need_back;
            }
        }
    }
    printf("three up: short for %d ticks; three back: short for %d; %d kick-outs, %d men too close\n",
           short_up, short_back, kickouts, inside);
    check(short_up == 0 && short_back == 0, "each side always has three men in each half");
    check(kickouts > 20, "there are kick-outs to look at");
    check(inside == 0, "everybody is outside the 20 m line and arc when the keeper kicks out");
}

/* Owner, 24 Dec: a side that takes the ball off the other goes straight at them, and works it around the arc only
 * once they are set and back; a man who calls a mark near goal points it; and a free from the right of the posts
 * is taken by a left-footed man, from the left by a right-footed one. */
static int marks_pointed, marks_near, frees_wide, frees_right_foot;
static void watch_free(const GameState *g, int team, int player, int action, void *user)
{
    float off = (g->ball.z - GAME_PITCH_WIDTH * 0.5f) * (team == 0 ? 1.0f : -1.0f), d = game_distance_to_goal(team, g->ball.x, g->ball.z);
    float vx = g->ball.velocity_x, across;
    int *mark = (int *)user;
    if (action != GAME_ACT_FREE_KICK || d > 46.0f) return;
    across = fabsf(vx) > 1.0f ? g->ball.z + g->ball.velocity_z / fabsf(vx) * (team == 0 ? GAME_PITCH_LENGTH - g->ball.x : g->ball.x) : 999.0f;
    if (*mark && d < 36.0f) { marks_near++; marks_pointed += fabsf(across - GAME_PITCH_WIDTH * 0.5f) < 8.0f; }
    else if (!*mark && fabsf(off) > 7.0f) { frees_wide++; frees_right_foot += game_left_footed(player) == (off > 0.0f); }
}

static void counters_marks_and_frees(void)
{
    int seed, t, wins = 0, arc_before_set = 0, mark = 0;
    marks_pointed = marks_near = frees_wide = frees_right_foot = 0;
    for (seed = 0; seed < 150; seed++) {
        static GameState g;
        game_set_teams(&g, 0, 1, 9);
        g.rng = 1000u + (unsigned)seed;
        g.tactical_ai = g.ai_support = g.enforce_three_v_three = g.keeper_sweeper = 1;
        game_set_tactical_shape(&g, 1, GAME_TACTIC_HIGH_PRESS);
        game_start_half(&g, 1);
        g.on_release = watch_free;
        g.user = &mark;
        for (t = 0; t < 14400; t++) {
            int was = g.counter_on;
            mark = g.restart_pending && g.mark_play_on;
            game_update_two(&g, NULL, NULL, DT);
            wins += g.counter_on && !was;
            arc_before_set += g.counter_on && g.arc_time > 0.0f;
        }
        g.on_release = NULL;
    }
    printf("counters: %d, %d ticks around the arc before the defence was set; marks near goal pointed %d of %d; "
           "wide frees off the right foot for that side %d of %d\n", wins, arc_before_set, marks_pointed, marks_near, frees_right_foot, frees_wide);
    check(wins > 100 && arc_before_set == 0, "a side that wins the ball back goes straight at them until they are set");
    check(marks_near > 0 && marks_pointed == marks_near, "a mark near goal is kicked at the posts");
    check(frees_wide > 10 && frees_right_foot * 4 >= frees_wide * 3, "left-footers take frees from the right, right-footers from the left");
}

/* #1052: takers run to the ball, others jog clear, and every restart is taken in bounded time with the
 * opposition the full distance away. */
static void nobody_teleports_at_restarts(void)
{
    int seed, t, k, jumps = 0, taken[8] = { 0 }, close_in = 0;
    float longest = 0.0f, waited = 0.0f, total = 0.0f;
    for (seed = 0; seed < 24; seed++) {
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
                if (was.restart_type != GAME_RESTART_PENALTY && !b->off && k != game_stands_in(&was) &&     /* he is there on purpose, and pays for it: standing_in_at_a_free() */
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

/* A computer player goes up to meet a high ball: hands up first, and no higher than a man can reach. */
static void high_balls_are_met_in_the_air(void)
{
    static GameState g;
    static const int last[2] = { 1, 0 };
    int seed, caught = 0, broken = 0, side[2] = { 0, 0 };
    float highest = 0.0f, soonest = 9.0f, farthest = 0.0f;
    for (seed = 0; seed < 60; seed++) {
        int t, up_t[2][GAME_TEAM_SIZE], k, taken = 0;
        open_play(&g);
        g.tactical_ai = 1;
        g.rng = ((unsigned)seed + 1u) * 2654435761u;      /* spread out: near seeds give near first rolls */
        memset(up_t, 0, sizeof up_t);
        put(&g, 0, 8, 68.8f, 42.5f, 0.0f);      /* two midfielders under a dropping ball */
        put(&g, 1, 8, 71.2f, 42.5f, 0.0f);
        g.ball.x = 70.0f;
        g.ball.z = 34.0f + 0.05f * (float)(seed % 9);
        g.ball.height = 9.0f;
        g.ball.velocity_x = 0.0f;
        g.ball.velocity_z = 6.6f;
        g.ball.velocity_y = 1.0f;
        g.ball.in_flight = 1;
        g.last_release_team = last[seed & 1];
        g.last_release_player = 5;
        for (t = 0; t < 150 && !taken; t++) {
            float h = g.ball.height, bx = g.ball.x, bz = g.ball.z;
            int air[2] = { up_t[0][8], up_t[1][8] };
            game_update_two(&g, NULL, NULL, DT);
            for (k = 0; k < 2; k++) up_t[k][8] = g.players[k][8].jump_time > 0.0f ? up_t[k][8] + 1 : 0;
            for (k = 0; k < 2; k++) {
                int got = g.ball_team == k && g.ball_player == 8 && air[k];
                int spilt = air[k] && !up_t[k][8] && g.event == GAME_EVENT_BREAKING_BALL;
                if (!got && !spilt) continue;
                taken = 1;
                caught += got;
                broken += spilt;
                if (got) side[k]++;
                highest = fmaxf(highest, h);
                soonest = fminf(soonest, (float)air[k] * DT);
                farthest = fmaxf(farthest, hypotf(g.players[k][8].x - bx, g.players[k][8].z - bz));
                break;
            }
        }
    }
    printf("high balls: %d caught (%d v %d), %d broken; highest %.2f m, soonest %.2f s after going up, %.2f m away\n",
           caught, side[0], side[1], broken, highest, soonest, farthest);
    check(caught + broken >= 54, "nearly every one is settled in the air");
    check(side[0] >= 5 && side[1] >= 5, "either man can win it");
    check(broken >= 12, "a contested ball often breaks");
    check(highest < 3.2f, "nobody takes a ball he could not reach");
    check(soonest >= 0.12f, "his hands are up before he has it");
    check(farthest < 1.4f, "it comes to his hands, not across to him");
}

/* A ball on the ground with men on both sides is fought for: it stays put, nobody walks off with it, and it
 * always ends. A man brought down has to get up again before he does anything else. */
static void ground_balls_are_fought_for(void)
{
    int seed, t, k, fights = 0, came_out[4] = { 0 }, stolen = 0, moved = 0, crowd = 0, down = 0;
    float longest = 0.0f, total = 0.0f, shortest_fall = 9.0f;
    for (seed = 0; seed < 60; seed++) {
        static GameState g;
        float left = 0.0f, lasted = 0.0f, x = 0.0f, z = 0.0f, fall[2 * GAME_TEAM_SIZE] = { 0 };
        int most = 0;
        game_init(&g);
        game_set_teams(&g, 0, 1, 9);
        g.rng = ((unsigned)seed + 1u) * 2654435761u;
        g.tactical_ai = g.ai_support = g.enforce_three_v_three = g.keeper_sweeper = 1;
        game_start_half(&g, 1);
        for (t = 0; t < 7200; t++) {
            game_update_two(&g, NULL, NULL, DT);
            for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
                const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                if (p->action == GAME_ACT_FALL && p->action_time < game_action_duration(GAME_ACT_FALL)) fall[k] += DT;
                else {
                    if (fall[k] > 0.0f && !g.restart_pending) { down++; shortest_fall = fminf(shortest_fall, fall[k]); }
                    fall[k] = 0.0f;
                }
            }
            if (g.scramble_time > 0.0f) {
                int in = 0;
                if (left <= 0.0f) { fights++; lasted = 0.0f; most = 0; x = g.ball.x; z = g.ball.z; }
                lasted += DT;
                if (g.ball_team >= 0 || g.pickup_team >= 0) stolen++;
                if (hypotf(g.ball.x - x, g.ball.z - z) > 0.05f) moved++;
                for (k = 0; k < 2 * GAME_TEAM_SIZE; k++) {
                    const GamePlayer *p = &g.players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
                    in += !p->off && hypotf(p->x - x, p->z - z) < 1.5f;
                }
                if (in > most) most = in;
            } else if (left > 0.0f) {
                came_out[g.scramble_winner ? g.scramble_winner - 1 : g.restart_pending ? 3 : 2]++;
                crowd += most;
                total += lasted;
                longest = fmaxf(longest, lasted);
            }
            left = g.scramble_time;
        }
    }
    k = came_out[0] + came_out[1] + came_out[2] + came_out[3];
    printf("ground fights: %d in 60 two-minute matches, mean %.1f s, longest %.1f s, %.1f men in; "
           "won %d v %d, broke out %d, whistle %d; %d men went down, up again in %.1f s at the soonest\n",
           fights, total / (float)(k > 0 ? k : 1), longest, (float)crowd / (float)(k > 0 ? k : 1),
           came_out[0], came_out[1], came_out[2], came_out[3], down, shortest_fall);
    check(fights >= 30, "the matches have fights on the ground");
    check(longest < 2.6f, "a fight is over in bounded time");
    check(stolen == 0 && moved == 0, "nobody walks off with it while it is being fought for");
    check(crowd >= 5 * k / 2, "there are men round it");
    check(came_out[0] > 0 && came_out[1] > 0 && came_out[2] > 0, "it can go either way, or break out");
    check(down > 0 && shortest_fall > 2.0f, "a man brought down has to get up");
}

/* Owner, 25 Dec: a man who gets to the arc with grass in front of him does not stop and give it back. */
static void grass_ahead_at_the_arc_means_on_he_goes(void)
{
    static const float dx[6] = { 128.0f, 124.0f, 118.0f, 118.0f, 112.0f, 112.0f }, dz[6] = { 42.5f, 52.0f, 24.0f, 61.0f, 20.0f, 65.0f };
    GameState g;
    float slowest = 99.0f, x;
    int i, t, kept = 0, shot = 0;
    open_play(&g);
    g.tactical_ai = 1;
    put(&g, 0, 10, 88.0f, 42.5f, 7.0f);
    put(&g, 0, 8, 82.0f, 38.0f, 4.0f);      /* free men behind him and beside him */
    put(&g, 0, 9, 87.0f, 53.0f, 5.0f);
    for (i = 0; i < 6; i++) put(&g, 1, i + 1, dx[i], dz[i], -0.1f);
    hold(&g, 0, 10);
    x = 88.0f;
    for (t = 0; t < 130; t++) {
        const GamePlayer *p = &g.players[0][10];
        game_update_two(&g, NULL, NULL, DT);
        if (g.ball_team != 0 || g.ball_player != 10) break;
        shot = p->action == GAME_ACT_KICK && p->ai_intent == GAME_AI_SHOOT;
        if (shot) break;
        if (t > 10) slowest = fminf(slowest, (p->x - x) / DT);
        x = p->x;
        kept++;
    }
    printf("grass ahead at the arc: kept it %.1f s, never under %.1f m/s, got to %.0f m from goal%s\n",
           kept * DT, slowest, game_distance_to_goal(0, x, 42.5f), shot ? ", shot" : "");
    check(shot || game_distance_to_goal(0, x, 42.5f) < 38.0f, "with nobody in front of him he goes through the arc or shoots");
    check(slowest > 5.0f, "and does not slow down to look round");
}

/* Owner, 28 Dec: "when players first receive the ball they normally solo or bounce it". */
static void solos_it_when_he_gets_it(void)
{
    GameState g;
    int seed, t, got = 0, played = 0;
    float when = 0.0f;
    for (seed = 1; seed <= 20; seed++) {
        int who = -1, done = 1;
        float had = 0.0f;
        game_apply_canonical_action_timing();
        game_init(&g);
        g.enforce_three_v_three = g.ai_support = g.tactical_ai = g.use_role_profiles = 1;
        game_start_half(&g, 1);
        g.rng = (unsigned)seed * 2654435761u;
        for (t = 0; t < 60 * 150; t++) {
            int now, act;
            game_update_two(&g, NULL, NULL, DT);
            now = g.ball_team >= 0 && !g.restart_pending ? g.ball_team * GAME_TEAM_SIZE + g.ball_player : -1;
            if (now < 0) { who = -1; continue; }
            if (now != who) { who = now; had = 0.0f; done = now % GAME_TEAM_SIZE == 0; got += !done; }
            if (done) continue;
            had += DT;
            act = g.players[now / GAME_TEAM_SIZE][now % GAME_TEAM_SIZE].action;
            if (act == GAME_ACT_SOLO || act == GAME_ACT_BOUNCE) { played++; when += had; done = 1; }
            else if (act == GAME_ACT_HANDPASS || act == GAME_ACT_KICK) done = 1;
        }
    }
    printf("got the ball %d times: soloed or bounced it first %d, %.2f s after he had it\n", got, played, when / (float)(played ? played : 1));
    check(played * 10 > got * 7 && when < 1.0f * (float)played, "a man who gets it plays it off his foot or the ground within a stride or two");
}

/* Owner, 26 Dec: he seldom kicks a pass when a man is within hand-passing range, five to seven metres. */
static void near_men_get_it_by_hand(void)
{
    GameState g;
    int seed, t, i, j, kicks = 0, past = 0;
    for (seed = 1; seed <= 30; seed++) {
        int busy = 0;
        game_apply_canonical_action_timing();
        game_init(&g);
        g.enforce_three_v_three = g.ai_support = g.tactical_ai = g.use_role_profiles = 1;
        game_start_half(&g, 1);
        g.rng = (unsigned)seed * 2654435761u;
        for (t = 0; t < 60 * 150; t++) {
            const GamePlayer *p;
            int act, free_man = 0;
            game_update_two(&g, NULL, NULL, DT);
            act = g.ball_team >= 0 && g.ball_player >= 0 ? g.players[g.ball_team][g.ball_player].action : 0;
            if (act == GAME_ACT_KICK && busy != act && !g.restart_pending && g.players[g.ball_team][g.ball_player].ai_intent == GAME_AI_KICKPASS) {
                p = &g.players[g.ball_team][g.ball_player];
                kicks++;
                for (i = 1; i < GAME_TEAM_SIZE; i++) {
                    const GamePlayer *m = &g.players[g.ball_team][i];
                    float d = hypotf(m->x - p->x, m->z - p->z), space = 99.0f;
                    if (m->off || i == g.ball_player || d < 3.0f || d > 7.0f || m->action != GAME_ACT_NONE) continue;
                    for (j = 0; j < GAME_TEAM_SIZE; j++) {
                        const GamePlayer *o = &g.players[1 - g.ball_team][j];
                        if (!o->off) space = fminf(space, hypotf(o->x - m->x, o->z - m->z));
                    }
                    free_man |= space > 3.0f;
                }
                past += free_man;
            }
            busy = act;
        }
    }
    printf("kick-passes: %d, %d of them with a free man inside seven metres\n", kicks, past);
    check(kicks > 40 && past * 20 < kicks * 3, "a free man inside seven metres gets it by hand");
}

/* A free from the hands curls: right to left off the right boot, left to right off the left. He starts it outside
 * where it finishes, and allows for the wind, so a windy day does not ruin him. */
static void frees_curl_off_the_boot(void)
{
    static GameState g;
    int w, seed, side, foot;
    for (w = 0; w < 3; w++) {
        int taken = 0, over = 0, his_way = 0;
        float bend = 0.0f;
        for (seed = 1; seed <= 15; seed++) for (side = -1; side <= 1; side += 2) for (foot = 0; foot < 2; foot++) {
            int kicker = foot ? 11 : 10, t, i, m = 0;
            float path[240][2], most = 0.0f, ex, ez, l;
            game_init(&g);
            g.tactical_ai = 1;
            g.rng = (unsigned)seed * 7919u;
            game_start_half(&g, 1);
            g.throw_in_active = 0;
            for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) { g.players[t][i].x = 70.0f; g.players[t][i].z = 5.0f + i; }
            g.players[0][kicker].x = g.ball.x = 108.0f;
            g.players[0][kicker].z = g.ball.z = GAME_PITCH_WIDTH * 0.5f + side * 14.0f;
            g.ball_team = 0; g.ball_player = kicker; g.ball.in_flight = 0;
            if (w) game_set_wind(&g, w == 2 ? -5.0f : 0.0f, w == 2 ? 2.8f : 4.0f);
            g.restart_pending = 1; g.restart_type = GAME_RESTART_FREE; g.restart_clear = 1; g.restart_time = 20.0f; g.set_play_taker = -1;
            for (t = 0; t < 700; t++) {
                game_update_two(&g, 0, 0, 1.0f / 60.0f);
                if (g.event == GAME_EVENT_POINT || g.event == GAME_EVENT_TWO_POINT || g.event == GAME_EVENT_WIDE) break;
                if (g.restart_pending && m) break;
                if (g.ball.in_flight && !g.restart_pending && m < 240) { path[m][0] = g.ball.x; path[m++][1] = g.ball.z; }
            }
            if (m < 5) continue;
            taken++;
            over += g.event == GAME_EVENT_POINT || g.event == GAME_EVENT_TWO_POINT;
            /* how far from the line he started it on does it finish? */
            ex = path[3][0] - path[0][0]; ez = path[3][1] - path[0][1];
            l = hypotf(ex, ez);
            most = ((path[m - 1][0] - path[0][0]) * ez - (path[m - 1][1] - path[0][1]) * ex) / l;
            bend += fabsf(most);
            his_way += foot ? most < 0.0f : most > 0.0f;
        }
        printf("frees, %s: %d over of %d, came back %.2f m, %d the way his boot sends it\n",
               w == 2 ? "into the wind" : w ? "wind across" : "calm", over, taken, bend / (float)(taken ? taken : 1), his_way);
        check(taken == 60, "every free is taken");
        check(over * 10 >= taken * 7, "and most go over, wind or no wind");
        check(bend > 1.8f * (float)taken, "with a bend on it you can see");
        check(his_way * 20 >= taken * 18, "off the right boot right to left, off the left boot left to right");
    }
}

/* A man down in front of a kick can block it; one behind him, off to the side or too far away cannot. */
static void kicks_are_blocked(void)
{
    static const struct { float ahead, wide; int can; } where[] = { { 1.6f, 0.1f, 1 }, { 1.2f, -0.3f, 1 }, { 3.0f, 0.0f, 0 }, { 1.5f, 1.4f, 0 }, { -1.5f, 0.0f, 0 } };
    static GameState g;
    int w, seed, side, total = 0, matches, ticks;
    for (w = 0; w < 5; w++) {
        int blocked = 0, loose = 0;
        for (seed = 1; seed <= 40; seed++) for (side = 0; side < 2; side++) {
            GamePlayer *k, *d;
            float dir = side ? -1.0f : 1.0f;
            int t, i, r;
            game_init(&g);
            g.tactical_ai = 1; g.human_team[0] = 0;
            g.rng = (unsigned)seed * 7919u;
            game_start_half(&g, 1);
            g.throw_in_active = 0;
            for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) { g.players[t][i].x = 70.0f - dir * 45.0f; g.players[t][i].z = 5.0f + 2.0f * i; }
            k = &g.players[side][10]; d = &g.players[1 - side][5];
            k->x = 70.0f + dir * 30.0f; k->z = GAME_PITCH_WIDTH * 0.5f;
            d->x = k->x + dir * where[w].ahead; d->z = k->z + where[w].wide;
            d->facing_x = -dir; d->facing_z = 0.0f;
            g.ball_team = side; g.ball_player = 10; g.ball.in_flight = 0; g.ball.x = k->x; g.ball.z = k->z;
            k->action = GAME_ACT_KICK; k->action_released = 0; k->action_time = game_action_contact(GAME_ACT_KICK) - 0.001f;
            k->release_dx = dir; k->release_dz = 0.0f; k->release_speed = 24.0f + 0.13f * (float)seed; k->release_lift = 7.0f + 0.05f * (float)seed; k->release_curve = 0.0f; k->release_event = GAME_EVENT_KICKED;
            r = game_kick_blocker(&g, side, 10);
            check(r == (where[w].can ? 5 : -1), "the man in the way of the kick is the one who can block it");
            r = game_kick_is_blocked(&g, side, 10, r);
            for (t = 0; t < 3 && g.event != GAME_EVENT_KICK_BLOCKED; t++) game_update_two(&g, 0, 0, 1.0f / 60.0f);
            check(r == (g.event == GAME_EVENT_KICK_BLOCKED), "what the drawing was told is what happens");
            if (g.event != GAME_EVENT_KICK_BLOCKED) continue;
            check(fabsf(g.ball.velocity_z) > 1.8f, "it goes off to a side, not back where it came from");
            check((d->x - g.ball.x) * dir > 0.15f, "off his hands, out in front of him");
            blocked++;
            loose += g.ball_team < 0 && g.ball.velocity_x * dir < 0.0f && g.last_touch_team == 1 - side && g.event_team == 1 - side;
        }
        check(where[w].can ? blocked >= 24 && blocked <= 56 : blocked == 0, "about half of them are got, and none from where he cannot reach");
        check(loose == blocked, "and the ball breaks back off his hands, loose");
    }
    for (matches = 0; matches < 30; matches++) {
        GameEvent was = GAME_EVENT_NONE;
        game_init(&g);
        g.enforce_three_v_three = g.ai_support = g.tactical_ai = g.use_role_profiles = 1; g.human_team[0] = 0;
        game_start_half(&g, 1);
        g.rng = 1000u + 7919u * (unsigned)matches;
        for (ticks = 0; ticks < 36000; ticks++) {
            game_update_two(&g, 0, 0, 1.0f / 60.0f);
            total += g.event == GAME_EVENT_KICK_BLOCKED && was != GAME_EVENT_KICK_BLOCKED;
            was = g.event;
        }
    }
    printf("blocks: %d in %d ten-minute matches\n", total, matches);
    check(total >= 3 && total <= 45, "a few a match, no more");
}

/* A man beside the kick, or a step behind it, gets across to it with his hands: stepping in if that will do, and for a shot
 * full length if it will not. He goes when he can get there: not through the kicker, and not from behind.
 * `wide` is metres to the side of the kicking foot. */
static void kicks_are_stretched_for(void)
{
    static const struct { float ahead, wide; int can; } where[] = { { 0.6f, 1.9f, 1 }, { 1.7f, 1.6f, 1 }, { -0.6f, 1.1f, 1 }, { 0.2f, 1.2f, 1 }, { 2.2f, -1.6f, 2 }, { 0.2f, 2.4f, 2 }, { -0.7f, -1.2f, 0 }, { -1.4f, 1.4f, 0 }, { 1.0f, 3.4f, 0 } };
    static GameState g;
    int w, seed, side, foot, matches, ticks, dives = 0, steps = 0, got_in_play = 0, offs = 0;
    for (w = 0; w < 9; w++) {
        int went = 0, got = 0, clear = 0, told = 0, stepped = 0;
        for (seed = 1; seed <= 40; seed++) for (side = 0; side < 2; side++) for (foot = 0; foot < 2; foot++) {
            GamePlayer *k, *d;
            float dir = side ? -1.0f : 1.0f, right = foot ? -1.0f : 1.0f;
            int t, i, him = foot ? 11 : 10, gets = -1, dived = 0;
            game_init(&g);
            g.tactical_ai = 1; g.human_team[0] = 0;
            g.rng = (unsigned)seed * 7919u;
            game_start_half(&g, 1);
            g.throw_in_active = 0;
            for (t = 0; t < 2; t++) for (i = 0; i < GAME_TEAM_SIZE; i++) { g.players[t][i].x = 70.0f - dir * 45.0f; g.players[t][i].z = 5.0f + 2.0f * i; }
            k = &g.players[side][him]; d = &g.players[1 - side][5];
            k->x = 70.0f + dir * 30.0f; k->z = GAME_PITCH_WIDTH * 0.5f;
            d->x = k->x + dir * where[w].ahead; d->z = k->z + dir * right * where[w].wide;
            d->facing_x = 0.0f; d->facing_z = where[w].wide > 0.0f ? -dir * right : dir * right;
            g.ball_team = side; g.ball_player = him; g.ball.in_flight = 0; g.ball.x = k->x; g.ball.z = k->z;
            k->action = GAME_ACT_KICK; k->action_released = 0; k->action_time = 0.0f;
            k->release_dx = dir; k->release_dz = 0.0f; k->release_speed = 24.0f + 0.13f * (float)seed; k->release_lift = 7.0f + 0.05f * (float)seed; k->release_curve = 0.0f; k->release_event = GAME_EVENT_KICKED;
            for (t = 0; t < 26; t++) {
                if (d->action != GAME_ACT_DIVE) { d->x = k->x + dir * where[w].ahead; d->z = k->z + dir * right * where[w].wide; }
                game_update_two(&g, 0, 0, 1.0f / 60.0f);
                if (d->action == GAME_ACT_DIVE) { if (!dived) stepped += d->dive_step; dived = 1; if (gets < 0) gets = game_stretch_gets_it(&g, side, him, 5); }
                if (g.event == GAME_EVENT_KICK_BLOCKED) break;
            }
            went += dived;
            if (dived) told += gets == (g.event == GAME_EVENT_KICK_BLOCKED);
            if (g.event == GAME_EVENT_KICK_BLOCKED) { got++; clear += g.ball_team < 0 && g.last_touch_team == 1 - side && fabsf(g.ball.velocity_z) > 1.8f; }
        }
        printf("beside the kick, %.1f m ahead and %.1f m to the kicking side: went %d of 160, %d of them stepping in, got %d\n", where[w].ahead, where[w].wide, went, stepped, got);
        check(stepped == (where[w].can == 1 ? went : 0), "a step across if it will do, full length if not");
        check(where[w].can ? went >= 50 && went <= 135 : went == 0, "he goes for some of the ones he can reach and none of the others");
        check(!where[w].can || (got * 10 >= went * 2 && got * 10 <= went * 7), "and gets some of those");
        check(told == went && clear == got, "as the drawing was told, and the ball breaks loose to a side");
    }
    for (matches = 0; matches < 30; matches++) {
        GameEvent was = GAME_EVENT_NONE;
        int down[2][GAME_TEAM_SIZE] = { { 0 } }, off[2][GAME_TEAM_SIZE] = { { 0 } }, t, i;
        game_init(&g);
        g.enforce_three_v_three = g.ai_support = g.tactical_ai = g.use_role_profiles = 1; g.human_team[0] = 0;
        game_start_half(&g, 1);
        g.rng = 1000u + 7919u * (unsigned)matches;
        for (ticks = 0; ticks < 36000; ticks++) {
            game_update_two(&g, 0, 0, 1.0f / 60.0f);
            for (t = 0; t < 2; t++) for (i = 1; i < GAME_TEAM_SIZE; i++) {
                int now = g.players[t][i].action == GAME_ACT_DIVE, held = g.players[t][i].action == GAME_ACT_KICK && g.players[t][i].hand_off;
                steps += now && !down[t][i] && g.players[t][i].dive_step;
                dives += now && !down[t][i] && !g.players[t][i].dive_step; down[t][i] = now;
                offs += held && !off[t][i]; off[t][i] = held;
                if (g.event == GAME_EVENT_KICK_BLOCKED && was != GAME_EVENT_KICK_BLOCKED) got_in_play += now;
            }
            was = g.event;
        }
    }
    printf("from the side in %d ten-minute matches: stepped in %d times, full length %d, %d got between them; %d handed off\n", matches, steps, dives, got_in_play, offs);
    check(steps >= 15 && steps <= 120 && got_in_play >= 4, "it happens in a match, and not every minute");
    check(dives > 0 && dives * 2 < steps, "and going full length is the rare one");
}

/* A ball put across the goal for the man at the far post: he turns it in with one hand and never has it, so a goal counts. */
static void palming_it_in(void)
{
    static GameState g;
    int m, ticks, palmed = 0, goals = 0, wrong = 0, late = 0, across = 0;
    float far = 0.0f, low = 9.0f, high = 0.0f;
    for (m = 0; m < 100; m++) {
        GameEvent was = GAME_EVENT_NONE;
        int by = -1, team = 0, age = 0;
        game_init(&g);
        g.enforce_three_v_three = g.ai_support = g.tactical_ai = g.use_role_profiles = 1; g.human_team[0] = 0;
        game_start_half(&g, 1);
        g.rng = 1000u + 7919u * (unsigned)m;
        for (ticks = 0; ticks < 36000; ticks++) {
            int put = g.ball_team >= 0 && g.players[g.ball_team][g.ball_player].pass_up, owner = g.last_release_team, had = g.ball_team;
            game_update_two(&g, 0, 0, 1.0f / 60.0f);
            across += put && g.ball_team < 0 && g.event == GAME_EVENT_HANDPASSED;
            if (g.event == GAME_EVENT_PALMED && was != GAME_EVENT_PALMED) {
                const GamePlayer *p;
                team = g.last_release_team; by = g.last_release_player; age = 0;
                p = &g.players[team][by];
                palmed++;
                wrong += by == 0 || team != owner || had >= 0 || g.ball_team >= 0 || p->jump_time <= 0.0f || p->palm_time <= 0.0f || g.release_by_hand ||
                         (team == 0 ? g.ball.velocity_x < 2.0f : g.ball.velocity_x > -2.0f);
                far = fmaxf(far, hypotf(g.ball.x - p->x, g.ball.z - p->z));
                low = fminf(low, g.ball.height); high = fmaxf(high, g.ball.height);
            } else if (by >= 0 && ++age < 60) {
                if (g.event == GAME_EVENT_GOAL && was != GAME_EVENT_GOAL) goals++;
                late += g.event == GAME_EVENT_HAND_GOAL && was != GAME_EVENT_HAND_GOAL;
            }
            was = g.event;
        }
    }
    printf("palmed at goal in 100 ten-minute matches: %d, from %d put across for it; %d goals; at most %.2f m from him, %.2f to %.2f m high\n", palmed, across, goals, far, low, high);
    check(palmed >= 6 && palmed <= 60 && across >= 4, "it happens now and then");
    check(goals >= 3 && goals < palmed, "some go in and some do not");
    check(wrong == 0 && late == 0, "in the air, off one of his own, turned at goal, and the goal stands");
    check(far < 1.1f && low > 1.5f && high < 2.9f, "where his hand can get to it");
}

/* Now and again a man does not go back from a free out the field. If it hits him the free is taken 50 m further on. */
static void standing_in_at_a_free(void)
{
    static GameState g;
    int m, ticks, frees = 0, stood = 0, hit = 0, forward = 0, wrong = 0;
    for (m = 0; m < 60; m++) {
        int was = 0, side = -1;
        float from = 0.0f;
        GameEvent ev = GAME_EVENT_NONE;
        game_init(&g);
        g.enforce_three_v_three = g.ai_support = g.tactical_ai = g.use_role_profiles = 1; g.human_team[0] = 0;
        game_start_half(&g, 1);
        g.rng = 1000u + 7919u * (unsigned)m;
        for (ticks = 0; ticks < 36000; ticks++) {
            int now;
            game_update_two(&g, 0, 0, 1.0f / 60.0f);
            now = g.restart_pending && g.restart_type == GAME_RESTART_FREE;
            frees += now && !was;
            stood += now && !was && g.too_close;
            was = now;
            if (g.event == GAME_EVENT_KICK_BLOCKED && ev != GAME_EVENT_KICK_BLOCKED && g.too_close_call > 0.0f) { hit++; from = g.kick_origin_x; side = g.last_release_team; }
            if (g.event == GAME_EVENT_TOO_CLOSE && ev != GAME_EVENT_TOO_CLOSE) {
                forward++;
                wrong += g.event_team != side || (g.ball.x - from) * (side ? -1.0f : 1.0f) < 20.0f || g.too_close;
            }
            ev = g.event;
        }
    }
    printf("standing in at a free: %d of %d, hit %d, brought forward %d\n", stood, frees, hit, forward);
    check(stood >= 5 && stood * 4 < frees, "now and again");
    check(hit > 0 && hit <= stood && forward == hit && wrong == 0, "and it costs him fifty metres when it hits him");
}

/* A free at the posts: one of the others gets into the line of it, the full 13 m back, and never nearer. Sideline balls
 * are not hurried. */
static void a_man_in_the_line_of_a_free(void)
{
    int m, t, frees = 0, there = 0, close = 0, counted = 0;
    for (m = 0; m < 24; m++) {
        GameState g;
        int team = m & 1;
        game_init(&g);
        g.rng = 77u + (unsigned)m * 7919u;
        g.tactical_ai = 1;
        g.human_team[0] = g.human_team[1] = 0;
        for (t = 0; t < 400; t++) game_update_two(&g, NULL, NULL, DT);
        g.throw_in_active = 0; g.restart_pending = 0; g.restart_type = GAME_RESTART_NONE; g.advantage_enabled = 0;
        g.ball.in_flight = 0; g.ball_team = team; g.ball_player = 10;
        g.players[team][10].action = GAME_ACT_NONE;
        g.players[team][10].x = g.ball.x = team ? 34.0f : 106.0f;
        g.players[team][10].z = g.ball.z = 42.5f + (float)(m % 5 - 2) * 5.0f;
        game_force_foul(&g, 1 - team, 4, GAME_FOUL_TECHNICAL);
        for (t = 0, counted = 0; t < 1200 && !counted; t++) {
            int at_posts = game_free_at_posts(&g) && !g.mark_play_on, who = game_in_the_line(&g);
            if (who >= 0 && g.restart_clear) {
                const GamePlayer *p = &g.players[1 - team][who];
                float dx = p->x - g.ball.x, dz = p->z - g.ball.z;
                close += dx * dx + dz * dz < 12.8f * 12.8f;         /* the game calls the last 20 cm clear */
            }
            if (at_posts && g.ball_team == team && g.players[team][g.ball_player].action == GAME_ACT_FREE_KICK) { frees++; there += who >= 0; counted = 1; }
            game_update_two(&g, NULL, NULL, DT);
        }
    }
    printf("frees at the posts: %d, a man in the line of %d\n", frees, there);
    check(frees >= 16 && there * 10 >= frees * 7, "somebody stands in the line of a free at the posts");
    check(close == 0, "and he is never inside the 13 m");
}

/* Two men are never in the same place, on the ball or off it, and a man marking a forward is on the goal side of him. */
static void bodies_and_markers(void)
{
    int m, t, a, b, k, i, near = 0, inside = 0, marked = 0, goal_side = 0;
    for (m = 0; m < 12; m++) {
        GameState g;
        game_init(&g);
        g.rng = 991u + (unsigned)m * 7919u;
        g.human_team[0] = g.human_team[1] = 0;
        g.tactical_ai = g.ai_support = g.enforce_three_v_three = g.use_role_profiles = g.keeper_sweeper = 1;
        for (t = 0; t < 3 * 3600; t++) {
            game_update_two(&g, NULL, NULL, DT);
            if (g.restart_pending || g.throw_in_active) continue;
            for (a = 0; a < 2 * GAME_TEAM_SIZE; a++)
                for (b = a + 1; b < 2 * GAME_TEAM_SIZE; b++) {
                    const GamePlayer *p = &g.players[a / GAME_TEAM_SIZE][a % GAME_TEAM_SIZE], *q = &g.players[b / GAME_TEAM_SIZE][b % GAME_TEAM_SIZE];
                    float d = hypotf(p->x - q->x, p->z - q->z);
                    if (p->off || q->off || d >= 1.0f || p->action == GAME_ACT_FALL || q->action == GAME_ACT_FALL ||
                        (p->jump_time > 0.0f) != (q->jump_time > 0.0f)) continue;
                    near++;
                    inside += d < 0.40f;
                }
            if (t % 15 || g.ball_team < 0) continue;
            k = g.ball_team;
            for (i = 12; i < GAME_TEAM_SIZE; i++) {
                const GamePlayer *p = &g.players[k][i], *w = NULL;
                float best = 8.0f;
                for (b = 1; b < GAME_TEAM_SIZE; b++) {
                    const GamePlayer *q = &g.players[1 - k][b];
                    float d = hypotf(p->x - q->x, p->z - q->z);
                    if (!q->off && d < best) { best = d; w = q; }
                }
                if (p->off || i == g.ball_player || !w) continue;
                marked++;
                goal_side += (w->x - p->x) * (k ? -1.0f : 1.0f) > 0.0f;
            }
        }
    }
    printf("men within a metre: %d, one inside the other %.2f%%; forwards marked goal side %.0f%% of the time\n", near, 100.0 * inside / near, 100.0 * goal_side / marked);
    check(near > 1000 && inside * 100 < near * 2, "nobody runs through anybody");
    check(goal_side * 100 > marked * 60, "a marker is goal side of his man");
}

/* Off the ball: forwards lose their men with a run, a couple at a time, and not two to the same place. */
static void runs_off_the_ball(void)
{
    int m, t, k, i, j, runs = 0, most = 0, same = 0, three_kept = 1;
    float from = 0.0f, to = 0.0f;
    for (m = 0; m < 12; m++) {
        GameState g;
        float was[2][GAME_TEAM_SIZE] = { { 0.0f } };
        game_init(&g);
        g.rng = 1777u + (unsigned)m * 7919u;
        g.human_team[0] = g.human_team[1] = 0;
        g.tactical_ai = g.ai_support = g.enforce_three_v_three = g.use_role_profiles = g.keeper_sweeper = 1;
        for (t = 0; t < 3 * 3600; t++) {
            game_update_two(&g, NULL, NULL, DT);
            for (k = 0; k < 2; k++) {
                int on = 0;
                for (i = 1; i < GAME_TEAM_SIZE; i++) {
                    const GamePlayer *p = &g.players[k][i];
                    if (p->dart_time > 0.0f) {
                        on++;
                        for (j = 1; j < i; j++) same += g.players[k][j].dart_time > 0.0f && hypotf(g.players[k][j].dart_x - p->dart_x, g.players[k][j].dart_z - p->dart_z) < 11.9f;
                        if (i >= 12 && (k ? 140.0f - p->dart_x : p->dart_x) < 73.9f) three_kept = 0;
                    }
                    if ((p->dart_time > 0.0f) != (was[k][i] > 0.0f)) {
                        float near = 99.0f;
                        for (j = 1; j < GAME_TEAM_SIZE; j++) if (!g.players[1 - k][j].off) near = fminf(near, hypotf(p->x - g.players[1 - k][j].x, p->z - g.players[1 - k][j].z));
                        if (p->dart_time > 0.0f) { runs++; from += near; } else to += near;
                    }
                    was[k][i] = p->dart_time;
                }
                if (on > most) most = on;
            }
        }
    }
    printf("runs off the ball: %d in %d minutes, at most %d at once; nearest man %.1f m as they start, %.1f as they end\n", runs, 12 * 3, most, from / runs, to / runs);
    check(runs > 72, "men without the ball make runs");
    check(most <= 3, "they do not all go at once");
    check(!same, "no two run to the same place");
    check(three_kept, "the forwards stay in their half");
    check(to > from * 1.15f, "a run gets a man clear of his marker");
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
    three_stay_up_and_kickouts_are_clear();
    counters_marks_and_frees();
    grass_ahead_at_the_arc_means_on_he_goes();
    solos_it_when_he_gets_it();
    near_men_get_it_by_hand();
    frees_curl_off_the_boot();
    kicks_are_blocked();
    kicks_are_stretched_for();
    palming_it_in();
    standing_in_at_a_free();
    a_man_in_the_line_of_a_free();
    bodies_and_markers();
    runs_off_the_ball();
    high_balls_are_met_in_the_air();
    ground_balls_are_fought_for();
    if (fails) { printf("carry_motion_tests: %d failures\n", fails); return 1; }
    printf("carry_motion_tests: all ok\n");
    return 0;
}
