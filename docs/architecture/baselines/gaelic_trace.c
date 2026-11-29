/* Headless #280 fixture; intentionally records a projection, not a save. */
#include "game.h"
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
    int kickout = argc == 2 && !strcmp(argv[1], "kickout");
    if (argc != 2 || (!kickout && strcmp(argv[1], "open-play"))) return 2;
    game_init(&g);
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
    printf("gaelic-trace-v1,scenario=%s,seed=11,hz=60,team-size=%d\n", argv[1], GAME_TEAM_SIZE);
    for (tick = 0; tick < 1800; ++tick) {
        GameInput in = {0};
        if (kickout && !tick) { in.kick = 1; in.kickout_plan = 1; }
        if (!kickout) {
            in.move_x = 1;
            in.move_z = tick % 240 < 120 ? .5f : -.5f;
            in.power = .6f;
            in.kick = tick % 180 == 90;
            in.handpass = tick % 180 == 45;
            in.tackle = tick % 90 == 30;
        }
        game_update(&g, in, 1.0f / 60.0f);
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
    return ferror(stdout) != 0;
}
