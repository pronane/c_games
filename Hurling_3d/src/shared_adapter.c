#include "shared_adapter.h"
#include <string.h>

SportsFieldContract hurling_field_contract(void)
{
    SportsFieldContract f = sports_field_hurling();
    f.length = GAME_PITCH_LENGTH;
    f.width = GAME_PITCH_WIDTH;
    f.origin_x_max = GAME_PITCH_LENGTH;
    f.center_z = GAME_PITCH_WIDTH * 0.5f;
    f.scoring_arc = 0.0f;
    f.restart_line = GAME_KICKOUT_LINE;
    f.clearance_radius = GAME_KICKOUT_ARC_RADIUS;
    return f;
}

void hurling_export_shared_snapshot(const GameState *game, SportsSimSnapshot *out)
{
    int t, p;
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->contract_version = SPORTS_CONTRACTS_VERSION;
    out->field = hurling_field_contract();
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

    for (t = 0; t < 2; t++) {
        for (p = 0; p < GAME_TEAM_SIZE && out->player_count < SPORTS_MAX_SNAPSHOT_PLAYERS; p++) {
            const GamePlayer *gp = &game->players[t][p];
            SportsPlayerSnapshot *sp = &out->players[out->player_count++];
            sp->team = t;
            sp->slot = p;
            sp->x = gp->x;
            sp->z = gp->z;
            sp->facing_x = gp->facing_x;
            sp->facing_z = gp->facing_z;
            sp->stamina = gp->stamina;
            sp->off_field = gp->off;
        }
    }
}
