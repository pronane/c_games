#ifndef SHARED_SPORTS_SIM_ADAPTER_H
#define SHARED_SPORTS_SIM_ADAPTER_H

#include "sports_contracts.h"
#include <stddef.h>

/*
 * Portable fixed-step simulation, validation, hashing & snapshot serialization (#283, #284, #286, #310, #822).
 * Contains zero rendering / raylib dependencies.
 *
 * The match tick is SPORTS_FIXED_DT (60 Hz). sports_sim_frame() is the policy
 * entry: at most SPORTS_MAX_CATCHUP_STEPS ticks per frame, leftover time dropped,
 * pause discards the frame delta. See FIXED_STEP.md.
 */

#define SPORTS_MAX_SNAPSHOT_PLAYERS 32
#define SPORTS_SNAPSHOT_MAGIC 0x4E535053u /* "SPSN" little-endian */

typedef enum SportsValidationError {
    SPORTS_VALID_OK = 0,
    SPORTS_VALID_NULL = 1,
    SPORTS_VALID_BAD_VERSION = 2,
    SPORTS_VALID_NON_FINITE = 3,
    SPORTS_VALID_BAD_PLAYER_COUNT = 4,
    SPORTS_VALID_DUPLICATE_PLAYER = 5,
    SPORTS_VALID_BAD_POSSESSION = 6,
    SPORTS_VALID_OUT_OF_BOUNDS = 7,
    SPORTS_VALID_BAD_SCORE = 8
} SportsValidationError;

typedef struct SportsValidationReport {
    SportsValidationError code;
    int player_index; /* -1 when match/ball level */
    const char *field;
} SportsValidationReport;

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

typedef struct SportsStepReport {
    int steps;              /* ticks run this frame, 0..SPORTS_MAX_CATCHUP_STEPS */
    int dropped_steps;      /* ticks discarded so a stall cannot spiral */
    float dropped_seconds;  /* dropped_steps * SPORTS_FIXED_DT */
    int paused;             /* 1 when the frame delta was discarded */
    float accumulator;      /* remainder after the frame, always < SPORTS_FIXED_DT when stepped */
} SportsStepReport;

int sports_sim_fixed_steps(float *accumulator, float dt, float fixed_dt, int max_steps);
int sports_sim_step_budgeted(float *accumulator, float dt, float fixed_dt,
                             int max_steps, int paused, int *dropped_steps);

/* 60 Hz frame budget. `paused` discards `frame_dt` and leaves `*accumulator` unchanged. */
int sports_sim_frame(float *accumulator, float frame_dt, int paused, SportsStepReport *report);

/* One diagnostic line when ticks were dropped. Returns 0 when there is nothing to log. */
int sports_sim_overload_line(const SportsStepReport *report, char *buf, size_t cap);

int sports_sim_validate_snapshot(const SportsSimSnapshot *snap, SportsValidationReport *out);
uint64_t sports_sim_snapshot_hash(const SportsSimSnapshot *snap);
size_t sports_sim_snapshot_serialized_size(int player_count);
size_t sports_sim_snapshot_serialize(const SportsSimSnapshot *snap, uint8_t *buf, size_t cap);
int sports_sim_snapshot_deserialize(const uint8_t *buf, size_t len, SportsSimSnapshot *out);

void sports_sim_step_ball_flight(float dt, float gravity, float ground_y,
                                 float *x, float *y, float *z,
                                 float *vx, float *vy, float *vz,
                                 float *curve, int *in_flight);

#endif
