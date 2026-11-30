#ifndef SHARED_SPORTS_SIM_ADAPTER_H
#define SHARED_SPORTS_SIM_ADAPTER_H

#include "sports_contracts.h"

/*
 * Portable fixed-step simulation & read-only snapshot contracts (#310).
 * Contains zero rendering / raylib dependencies.
 */

#define SPORTS_MAX_SNAPSHOT_PLAYERS 32

typedef struct SportsPlayerSnapshot {
    int team;
    int slot;
    float x;
    float z;
    float facing_x;
    float facing_z;
    float stamina;
    int off_field;
} SportsPlayerSnapshot;

typedef struct SportsSimSnapshot {
    uint32_t contract_version;
    SportsFieldContract field;
    float sim_time;
    int half;
    int ball_owner_team;    /* -1 loose */
    int ball_owner_slot;    /* -1 loose */
    float ball_x;
    float ball_y;
    float ball_z;
    float ball_vx;
    float ball_vy;
    float ball_vz;
    int ball_in_flight;
    int team_goals[2];
    int team_points[2];
    int player_count;
    SportsPlayerSnapshot players[SPORTS_MAX_SNAPSHOT_PLAYERS];
} SportsSimSnapshot;

int sports_sim_fixed_steps(float *accumulator, float dt, float fixed_dt, int max_steps);

void sports_sim_step_ball_flight(float dt, float gravity, float ground_y,
                                 float *x, float *y, float *z,
                                 float *vx, float *vy, float *vz,
                                 float *curve, int *in_flight);

#endif
