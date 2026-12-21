/* Native no-opponent support-geometry contract.  Include the adapter so this
 * small harness can exercise its static writer without exporting test hooks. */
#define main tactical_telemetry_runner_main
#include "../c_telemetry_runner.c"
#undef main

int main(void)
{
    GameState game;
    int team, player;
    memset(&game, 0, sizeof game);
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player)
            game.players[team][player].off = 1;
    game.players[0][0].off = 0;
    game.players[0][0].x = 0.0f;
    game.players[0][0].z = 0.0f;
    game.players[0][1].off = 0;
    game.players[0][1].x = 10.0f;
    game.players[0][1].z = 0.0f;
    game.ball_team = 0;
    game.ball_player = 0;
    write_support_options(stdout, &game, 0, 0);
    fputc('\n', stdout);
    return ferror(stdout) ? 1 : 0;
}
