#include "shared_adapter.h"

#include <string.h>

SportsFieldContract gaelic_shared_field_contract(void)
{
    SportsFieldContract f = sports_field_gaelic();
    f.length = GAME_PITCH_LENGTH;
    f.width = GAME_PITCH_WIDTH;
    f.origin_x_max = GAME_PITCH_LENGTH;
    f.center_z = GAME_PITCH_WIDTH * 0.5f;
    f.scoring_arc = GAME_SCORING_ARC;
    f.restart_line = GAME_KICKOUT_LINE;
    f.clearance_radius = GAME_KICKOUT_ARC_RADIUS;
    return f;
}

void gaelic_export_shared_snapshot(const GameState *game, SportsSimSnapshot *out)
{
    int team, player;
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->contract_version = SPORTS_CONTRACTS_VERSION;
    out->field = gaelic_shared_field_contract();
    if (!game) return;

    out->half = game->half;
    out->ball_owner_team = game->ball_team;
    out->ball_owner_slot = game->ball_player;
    out->ball_x = game->ball.x;
    out->ball_y = game->ball.height;
    out->ball_z = game->ball.z;
    out->ball_vx = game->ball.velocity_x;
    out->ball_vy = game->ball.velocity_y;
    out->ball_vz = game->ball.velocity_z;
    out->ball_in_flight = game->ball.in_flight;
    out->team_goals[0] = game->team_goals[0];
    out->team_goals[1] = game->team_goals[1];
    out->team_points[0] = game->team_points[0];
    out->team_points[1] = game->team_points[1];

    for (team = 0; team < 2; team++) {
        for (player = 0; player < GAME_TEAM_SIZE; player++) {
            if (out->player_count >= SPORTS_MAX_SNAPSHOT_PLAYERS) break;
            const GamePlayer *gp = &game->players[team][player];
            SportsPlayerSnapshot *sp = &out->players[out->player_count++];
            sp->team = team;
            sp->slot = player;
            sp->x = gp->x;
            sp->z = gp->z;
            sp->facing_x = gp->facing_x;
            sp->facing_z = gp->facing_z;
            sp->stamina = gp->stamina;
            sp->off_field = gp->off;
        }
    }
}
