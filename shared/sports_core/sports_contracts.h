#ifndef SHARED_SPORTS_CONTRACTS_H
#define SHARED_SPORTS_CONTRACTS_H

#include <stdint.h>

/*
 * Versioned shared contracts for C and TypeScript sports clients (#282, #318, #310).
 *
 * Units: metres (m), seconds (s), metres/second (m/s), radians (rad).
 * Coordinate convention (right-handed, Y-up):
 *   +X: team 0 attack direction (goal-to-goal axis)
 *   +Y: vertical up (ground at y = 0)
 *   +Z: across pitch (sideline / wing axis)
 */

#define SPORTS_CONTRACTS_VERSION 1u

/*
 * Fixed-step clock shared by Gaelic Football 3D, Hurling 3D and Aussie Rules 3D (#822).
 * The full overload, pause and render-rate rules are in FIXED_STEP.md.
 * Arena FC is a separate sim and does not use this clock.
 */
#define SPORTS_FIXED_HZ 60
#define SPORTS_FIXED_DT (1.0f / 60.0f)
#define SPORTS_MAX_CATCHUP_STEPS 4

typedef enum SportsSportId {
    SPORTS_ID_GAELIC_FOOTBALL = 1,
    SPORTS_ID_HURLING = 2,
    SPORTS_ID_AUSSIE_RULES = 3,
    SPORTS_ID_RUGBY = 4
} SportsSportId;

typedef struct SportsVec3 {
    float x;
    float y;
    float z;
} SportsVec3;

typedef struct SportsFieldContract {
    uint32_t contract_version;
    SportsSportId sport;
    float length;           /* goal-line to goal-line (m) */
    float width;            /* sideline-to-sideline or wing-to-wing (m) */
    float origin_x_min;     /* 0.0f for GAA rectangular pitch, -goalLineX for oval */
    float origin_x_max;     /* length for GAA, +goalLineX for oval */
    float center_z;         /* width * 0.5f for GAA, 0.0f for centred oval */
    float scoring_arc;      /* 40.0f GAA two-point arc, 50.0f AFL 50m arc */
    float restart_line;     /* 20.0f GAA kickout line, 9.0f AFL goal square */
    float clearance_radius; /* 13.0f GAA free/kickout clearance, 5.0f AFL stand */
} SportsFieldContract;

typedef struct SportsRngState {
    uint32_t contract_version;
    uint32_t state;
} SportsRngState;

static inline unsigned int sports_rng_next(unsigned int *state)
{
    *state = (*state) * 1664525u + 1013904223u;
    return *state;
}

static inline float sports_rng_f01(unsigned int *state)
{
    return (float)((sports_rng_next(state) >> 8) & 0xFFFFu) / 65535.0f;
}

static inline SportsRngState sports_rng_export(unsigned int state)
{
    SportsRngState out;
    out.contract_version = SPORTS_CONTRACTS_VERSION;
    out.state = (uint32_t)state;
    return out;
}

static inline int sports_rng_import(const SportsRngState *saved, unsigned int *out_state)
{
    if (!saved || !out_state || saved->contract_version != SPORTS_CONTRACTS_VERSION) return 0;
    *out_state = (unsigned int)saved->state;
    return 1;
}

static inline SportsFieldContract sports_field_gaelic(void)
{
    SportsFieldContract f;
    f.contract_version = SPORTS_CONTRACTS_VERSION;
    f.sport = SPORTS_ID_GAELIC_FOOTBALL;
    f.length = 140.0f;
    f.width = 85.0f;
    f.origin_x_min = 0.0f;
    f.origin_x_max = 140.0f;
    f.center_z = 42.5f;
    f.scoring_arc = 40.0f;
    f.restart_line = 20.0f;
    f.clearance_radius = 13.0f;
    return f;
}

static inline SportsFieldContract sports_field_hurling(void)
{
    SportsFieldContract f = sports_field_gaelic();
    f.sport = SPORTS_ID_HURLING;
    f.scoring_arc = 0.0f; /* Hurling uses 65m line and no two-point arc */
    return f;
}

static inline SportsFieldContract sports_field_aussie(void)
{
    SportsFieldContract f;
    f.contract_version = SPORTS_CONTRACTS_VERSION;
    f.sport = SPORTS_ID_AUSSIE_RULES;
    f.length = 138.0f;
    f.width = 146.0f;
    f.origin_x_min = -69.0f;
    f.origin_x_max = 69.0f;
    f.center_z = 0.0f;
    f.scoring_arc = 50.0f;
    f.restart_line = 9.0f;
    f.clearance_radius = 5.0f;
    return f;
}

#endif
