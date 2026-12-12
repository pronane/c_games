/* Headless #280 fixture; intentionally records a projection, not a save. */
#include "game.h"
#include "ball_physics.h"
#include <stdio.h>
#include <string.h>

static void release(const GameState *g, int team, int player, int action, void *user)
{
    (void)g;
    printf("release,%d,%d,%d,%d\n", *(int *)user, team, player, action);
}

int main(int argc, char **argv)
{
    GameState g;
    int tick;
    /* #781 S2: the same scenario, played with a different ball. Without the
     * option the trace is byte-identical to what the S0/S1 baselines record, so
     * a candidate ball can be compared against the shipped one without the
     * comparison itself changing the reference. */
    const char *scenario = NULL, *paramsPath = NULL, *paramsName = NULL;
    int i;
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--ball-params") && i + 1 < argc) {
            paramsPath = argv[++i];
            paramsName = strrchr(paramsPath, '/');
            paramsName = paramsName ? paramsName + 1 : paramsPath;
        } else if (!scenario) {
            scenario = argv[i];
        } else {
            return 2;
        }
    }
    if (!scenario) return 2;
    int kickout = !strcmp(scenario, "kickout");
    int open = !strcmp(scenario, "open-play");
    int contest = !strcmp(scenario, "high-field");
    int tackle = !strcmp(scenario, "tackle");
    int score = !strcmp(scenario, "goal");
    /* #781 S2: a strike with nobody on the pitch, so two ball parameter files
     * are compared under identical conditions. The gameplay scenarios answer
     * "what does a different ball do to the match"; these two answer "what does
     * it do to the flight", which is the question the parameter file is. */
    int strike = !strcmp(scenario, "strike");
    int strikeCurve = !strcmp(scenario, "strike-curve");
    int observed = 0;
    if (!kickout && !open && !contest && !tackle && !score && !strike && !strikeCurve) return 2;
    game_init(&g);
    if (paramsPath) {
        char text[8192];
        size_t got;
        FILE *f = fopen(paramsPath, "rb");
        const SportsBallParams *bp;
        if (!f) { fprintf(stderr, "gaelic_trace: cannot read %s\n", paramsPath); return 2; }
        got = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        text[got] = '\0';
        if (got == sizeof(text) - 1 || game_set_ball_params_from_text(text) < 0) {
            fprintf(stderr, "gaelic_trace: %s is not a ball parameter file\n", paramsPath);
            return 2;
        }
        bp = game_ball_params();
        /* Provenance row, hex like everything else: the report quotes what it
         * was actually given rather than trusting the file name. */
        printf("ball-params,name=%s,drag_linear=%a,drag_quadratic=%a,magnus=%a,"
               "speed_gain=%a,restitution_grass=%a,min_bounce_speed=%a\n",
               paramsName, bp->drag_linear, bp->drag_quadratic, bp->magnus,
               bp->magnus_speed_gain, bp->restitution[SPORTS_BALL_SURFACE_GRASS],
               bp->min_bounce_speed);
    }
    g.rng = 11;
    g.on_release = release;
    g.user = &tick;
    if (kickout) {
        g.selected_player = g.ball_team = g.ball_player = 0;
        g.has_ball = g.restart_pending = 1;
        g.restart_type = GAME_RESTART_KICKOUT;
        g.ball.x = g.players[0][0].x = GAME_KICKOUT_LINE;
        g.ball.z = g.players[0][0].z = GAME_PITCH_WIDTH * .5f;
    }
    GamePlayer *selected = &g.players[0][g.selected_player];
    /* Initial states mirror the corresponding core_tests.c scenarios. */
    if (contest || score) {
        g.has_ball = 0;
        g.ball_team = g.ball_player = -1;
        g.ball.in_flight = 1;
        g.ball.x = contest ? selected->x - 1.0f : GAME_PITCH_LENGTH - 0.05f;
        g.ball.z = contest ? selected->z : GAME_PITCH_WIDTH * .5f;
        g.ball.height = contest ? 2.0f : 1.0f;
        g.ball.velocity_x = contest ? 10.0f : 5.0f;
    } else if (tackle) {
        g.ball_team = 1;
        g.ball_player = 0;
        g.ball.x = selected->x;
        g.ball.z = selected->z;
    } else if (strike || strikeCurve) {
        int team, id;
        /* 25 m/s at 35 degrees from 0.2 m: the kick ball_physics_tests.c
         * calibrates with, so the trace and the calibration table agree. */
        for (team = 0; team < 2; ++team)
            for (id = 0; id < GAME_TEAM_SIZE; ++id) g.players[team][id].off = 1;
        g.has_ball = 0;
        g.ball_team = g.ball_player = -1;
        g.ball.in_flight = 1;
        g.ball.x = 20.0f;
        g.ball.z = GAME_PITCH_WIDTH * .5f;
        g.ball.height = 0.2f;
        g.ball.velocity_x = 20.4788f;   /* 25*cos(35 deg) */
        g.ball.velocity_z = 0.0f;
        g.ball.velocity_y = 14.3394f;   /* 25*sin(35 deg) */
        /* curve is the game's own unit: a normalised -1..+1 nudge (game.c
         * clamps release_curve), not an angular velocity, so 1.0 is full curve. */
        g.ball.curve = strikeCurve ? 1.0f : 0.0f;
        /* The ball was struck on tick 0 by nobody: record it as a kick so the
         * report measures it as one instead of as a loose ball. */
        printf("release,0,-1,-1,%d\n", GAME_ACT_KICK);
    }
    printf("gaelic-trace-v1,scenario=%s,seed=11,hz=60,team-size=%d\n", scenario, GAME_TEAM_SIZE);
    for (tick = 0; tick < (open || kickout ? 1800 : (strike || strikeCurve ? 480 : 180)); ++tick) {
        GameInput in = {0};
        if (kickout && !tick) { in.kick = 1; in.kickout_plan = 1; }
        in.high_field = contest && !tick;
        in.tackle = tackle && !tick;
        if (open) {
            in.move_x = 1;
            in.move_z = tick % 240 < 120 ? .5f : -.5f;
            in.power = .6f;
            in.kick = tick % 180 == 90;
            in.handpass = tick % 180 == 45;
            in.tackle = tick % 90 == 30;
        }
        game_update(&g, in, 1.0f / 60.0f);
        /* A strike probe ends when the ball has settled: with nobody on the
         * pitch there is nothing else to observe, and running on would let the
         * out-of-play restart kick a second ball and pollute the measurement. */
        if ((strike || strikeCurve) && tick > 30 && !g.ball.in_flight &&
            g.ball.velocity_x * g.ball.velocity_x +
            g.ball.velocity_z * g.ball.velocity_z < 1.0f) break;
        if ((contest && g.event == GAME_EVENT_HIGH_FIELD && g.ball_team == 0 &&
             g.ball_player == g.selected_player && !g.ball.in_flight) ||
            (tackle && g.event == GAME_EVENT_TACKLE && g.ball_team == 0 &&
             g.ball_player == g.selected_player && g.has_ball) ||
            (score && g.event == GAME_EVENT_GOAL && g.goals == 1 && g.points == 0 &&
             g.restart_pending)) observed = 1;
        /* Hex floats avoid decimal rounding; no padding, pointers or wall time. */
        printf("tick,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%u,%a,%a,%a,%a,%a,%a,%d",
               tick, g.event, g.event_team, g.restart_pending, g.restart_type,
               g.ball_team, g.ball_player, g.team_goals[0], g.team_points[0],
               g.team_goals[1], g.team_points[1], g.contest_grade, g.rng,
               g.ball.x, g.ball.z, g.ball.height, g.ball.velocity_x,
               g.ball.velocity_z, g.ball.velocity_y, g.ball.in_flight);
        for (int team = 0; team < 2; ++team) for (int id = 0; id < GAME_TEAM_SIZE; ++id) {
            const GamePlayer *p = &g.players[team][id];
            printf(",%a,%a,%d,%a,%a", p->x, p->z, p->action, p->action_time, p->stamina);
        }
        putchar('\n');
    }
    if (!(open || kickout || strike || strikeCurve || observed)) {
        fprintf(stderr, "%s: expected outcome not observed\n", scenario);
        return 1;
    }
    return ferror(stdout) != 0;
}
