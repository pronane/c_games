/* What a match is like for the person playing it: a simple stand-in plays the home team through the same
 * GameInput the pad fills in, against the CPU, over seeded two-minute spells. He runs at the ball, jockeys
 * and tackles from in front (now and then from behind), runs with it, hands it off under pressure and shoots when near. He is no
 * good at the game; this looks for things a player would be annoyed by, not at who wins.
 *
 *   make played-match-probe            table and totals
 *   build/played_match_probe --check   also fails on the limits at the bottom of main() */
#include "game.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define DT (1.0f / 60.0f)
enum { SEEDS = 40, TICKS = 7200 };

static unsigned bot_rng;
static int slow_to_switch;     /* every other spell: a player who hangs on to his man */
static float bot01(void) { bot_rng = bot_rng * 1664525u + 1013904223u; return (float)(bot_rng >> 8) / 16777216.0f; }

static GameInput stand_in(GameState *g, float *cool)
{
    GameInput in;
    GamePlayer *p;
    int i, nearest = 0;
    float best = 1e9f, dx, dz, l;
    memset(&in, 0, sizeof in);
    if (*cool > 0.0f) *cool -= DT;
    if (!g->has_ball && g->ball_team != 0 && (!slow_to_switch || bot01() < 0.01f)) {       /* auto-switching: nearest outfield man, with a little stickiness */
        for (i = 1; i < GAME_TEAM_SIZE; i++) {
            float d;
            if (g->players[0][i].off) continue;
            d = hypotf(g->players[0][i].x - g->ball.x, g->players[0][i].z - g->ball.z) - (i == g->selected_player ? 2.0f : 0.0f);
            if (d < best) { best = d; nearest = i; }
        }
        if (nearest && g->players[0][g->selected_player].tackle_due == 0) game_select_player(g, nearest);
    }
    p = &g->players[0][g->selected_player];
    if (g->has_ball) {
        float gx = GAME_PITCH_LENGTH - p->x, gz = GAME_PITCH_WIDTH * 0.5f - p->z, press = 1e9f;
        l = fmaxf(hypotf(gx, gz), 0.1f);
        in.move_x = gx / l; in.move_z = gz / l;
        if (g->restart_pending) { if (g->restart_time > 1.0f) { in.kick = 1; in.power = 0.7f; } return in; }
        for (i = 1; i < GAME_TEAM_SIZE; i++)
            press = fminf(press, hypotf(g->players[1][i].x - p->x, g->players[1][i].z - p->z));
        if (l < 34.0f) { in.kick = 1; in.power = fmaxf(l / 46.0f, 0.5f); }
        else if (press < 3.0f && bot01() < 0.05f) in.handpass = 1;
        else if (game_carrier_steps(g) >= 3) { if (g->last_was_bounce) in.solo = 1; else in.bounce = 1; }
        return in;
    }
    if (g->restart_pending) return in;
    dx = g->ball.x - p->x; dz = g->ball.z - p->z;
    l = hypotf(dx, dz);
    if (l > 0.6f) { in.move_x = dx / l; in.move_z = dz / l; in.sprint = l > 6.0f; }
    in.pickup = l < 3.0f;
    if (g->ball_team == 1 && g->ball_player >= 0) {     /* get goal side with the jockey, tackle once in front of him */
        const GamePlayer *c = &g->players[1][g->ball_player];
        int fair = game_tackle_call(c->x, c->z, c->facing_x, c->facing_z, p->x, p->z, p->facing_x, p->facing_z) == GAME_TACKLE_OK;
        in.jockey = l < 7.0f && !(fair && l < 2.3f);
        if (l < 2.3f && *cool <= 0.0f && (fair || bot01() < 0.004f)) { in.tackle = 1; *cool = 0.7f; }
    }
    in.high_field = g->ball.in_flight && g->ball.velocity_y < 0.0f && g->ball.height > 1.6f && g->ball.height < 3.8f && l < 2.5f;
    return in;
}

int main(int argc, char **argv)
{
    int check = argc > 1 && !strcmp(argv[1], "--check"), seed, t, bad = 0;
    int all_presses = 0, all_won = 0, all_held = 0, all_tfree = 0, all_shape = 0, all_far = 0;
    printf("seed     score     presses won held-up frees-by-you 3v3-frees\n");
    for (seed = 0; seed < SEEDS; seed++) {
        static GameState g;
        GaaMatchSettings settings;
        float cool = 0.0f;
        int presses = 0, won = 0, held = 0, tfree = 0, shape = 0, far = 0, last_event = 0;
        gaa_match_settings_default(&settings);
        game_apply_canonical_action_timing();
        game_init(&g);
        game_set_teams(&g, 0, 1, 9);
        g.enforce_three_v_three = g.ai_support = g.tactical_ai = g.use_role_profiles = 1;
        game_set_tactical_shape(&g, 1, GAME_TACTIC_HIGH_PRESS);
        g.two_v_two_throw_in = g.keeper_sweeper = g.shoulder_barge = g.advantage_enabled = 1;
        game_apply_match_settings(&g, &settings);
        game_start_half(&g, 1);
        g.rng = 424242u + (unsigned)seed * 7919u;
        bot_rng = 77u + (unsigned)seed;
        slow_to_switch = seed & 1;
        for (t = 0; t < TICKS; t++) {
            GameInput in = stand_in(&g, &cool);
            int me = g.selected_player, car = g.ball_team == 1 ? g.ball_player : -1, due = g.players[0][me].tackle_due;
            float was_held = car >= 0 ? g.players[1][car].held_time : 0.0f;
            game_update_two(&g, &in, NULL, DT);
            if (g.players[0][me].action == GAME_ACT_TACKLE && g.players[0][me].action_time == 0.0f) presses++;
            if (car >= 0 && due && !g.players[0][me].tackle_due && g.ball_team != 1 && !g.restart_pending &&
                (g.event == GAME_EVENT_TACKLE || g.event == GAME_EVENT_SHOULDER_BARGE)) {      /* taken, or knocked loose */
                won++;
                far += hypotf(g.players[0][me].x - g.players[1][car].x, g.players[0][me].z - g.players[1][car].z) > 1.6f;
            }
            if (car >= 0 && due && was_held <= 0.0f && g.players[1][car].held_time > 0.0f) held++;
            if ((int)g.event != last_event) {
                if (g.event_team == 1 && g.restart_pending &&
                    (g.event == GAME_EVENT_FOUL_TACKLE || g.event == GAME_EVENT_TACKLE_BEHIND || g.event == GAME_EVENT_TACKLE_SHOULDER)) tfree++;
                if (g.event == GAME_EVENT_THREE_V_THREE) shape++;
            }
            last_event = (int)g.event;
        }
        printf("%u  %d-%02d v %d-%02d  %6d %4d %6d %9d %9d\n", 424242u + (unsigned)seed * 7919u, g.team_goals[0], g.team_points[0],
               g.team_goals[1], g.team_points[1], presses, won, held, tfree, shape);
        all_presses += presses; all_won += won; all_held += held; all_tfree += tfree; all_shape += shape; all_far += far;
    }
    printf("TOTAL %d matches x %d s: %d presses, %d won, %d held the man up, %d frees given; ball won from beyond arm's length %d times; %d frees for 3v3 shape\n",
           SEEDS, TICKS / 60, all_presses, all_won, all_held, all_tfree, all_far, all_shape);
    if (all_far) bad = printf("FAIL: a tackle took the ball without reaching the man\n");
    if (all_presses < 20 || all_won * 10 < all_presses) bad = printf("FAIL: pressing tackle hardly ever works\n");
    if (all_shape > 2) bad = printf("FAIL: free given because the CPU team-mates left a half short\n");
    return check && bad ? 1 : 0;
}
