#ifndef SHARED_SPORTS_CORE_TACTICAL_TELEMETRY_H
#define SHARED_SPORTS_CORE_TACTICAL_TELEMETRY_H

#include <string.h>

/* Observation-only state for #1007. These fields are deliberately excluded
from game_state_hash. Gameplay never branches on them; the few reads in the
 * simulation only suppress duplicate observation callbacks, not movement. */

typedef enum TacticalTargetStatus {
    TACTICAL_TARGET_MISSING = 0,
    TACTICAL_TARGET_OBSERVED = 1,
    TACTICAL_TARGET_DIRECTION_ONLY = 2,
    TACTICAL_TARGET_NOT_APPLICABLE = 3
} TacticalTargetStatus;

typedef enum TacticalAssignmentStatus {
    TACTICAL_ASSIGNMENT_MISSING = 0,
    TACTICAL_ASSIGNMENT_OBSERVED = 1,
    TACTICAL_ASSIGNMENT_NOT_APPLICABLE = 2,
    TACTICAL_ASSIGNMENT_UNAVAILABLE = 3
} TacticalAssignmentStatus;

typedef enum TacticalMovementOwner {
    TACTICAL_OWNER_FORMATION = 1u << 0,
    TACTICAL_OWNER_CHASER = 1u << 1,
    TACTICAL_OWNER_SUPPORT = 1u << 2,
    TACTICAL_OWNER_MARKING = 1u << 3,
    TACTICAL_OWNER_CARRIER = 1u << 4,
    TACTICAL_OWNER_RESTART = 1u << 5,
    TACTICAL_OWNER_SHARED_AI = 1u << 6,
    TACTICAL_OWNER_HUMAN = 1u << 7,
    TACTICAL_OWNER_OTHER_AI = 1u << 8
} TacticalMovementOwner;

typedef enum TacticalPhysicsOwner {
    TACTICAL_PHYSICS_CONTACT = 1u << 16,
    TACTICAL_PHYSICS_RESTART_PLACEMENT = 1u << 17,
    TACTICAL_PHYSICS_DISCIPLINE = 1u << 18,
    TACTICAL_PHYSICS_OTHER = 1u << 19,
    TACTICAL_PHYSICS_BOUNDARY_CLAMP = 1u << 20
} TacticalPhysicsOwner;

/* Current-tick movement-observation coverage, not a gameplay ownership bit.
 * PENDING is intentional: an exporter must finalize every started tick, and
 * an unfinalized tick is an instrumentation failure rather than a free pass. */
typedef enum TacticalMovementObservationStatus {
    TACTICAL_MOVEMENT_OBSERVATION_PENDING = 0,
    TACTICAL_MOVEMENT_OBSERVATION_RECORDED = 1,
    TACTICAL_MOVEMENT_OBSERVATION_MISSING_AFTER_FULL_TICK = 2,
    TACTICAL_MOVEMENT_OBSERVATION_NOT_REACHED_EARLY_RETURN = 3,
    TACTICAL_MOVEMENT_OBSERVATION_DISABLED = 4
} TacticalMovementObservationStatus;

typedef struct TacticalPlayerObservation {
    int enabled; /* exporter A/B control; excluded from game_state_hash */
    int valid;
    unsigned int decision_tick;
    const char *intent;
    const char *reason;
    TacticalTargetStatus target_status;
    float target_x, target_z;
    float aim_x, aim_z;
    int target_team, target_player;
    TacticalAssignmentStatus assignment_status;
    unsigned int movement_owners; /* current simulation tick only */
    unsigned int physics_owners;  /* current simulation tick only */
    unsigned int decision_count;  /* authoritative decision callbacks this tick */
    unsigned int duplicate_decision_observations; /* identical repeated callbacks */
    TacticalMovementObservationStatus movement_observation_status;
    const char *movement_observation_reason; /* static annotation; never gameplay input */
} TacticalPlayerObservation;

static inline void tactical_observation_set_enabled(TacticalPlayerObservation *observation,
                                                     int enabled)
{
    observation->enabled = enabled;
    if (enabled) {
        observation->movement_observation_status = TACTICAL_MOVEMENT_OBSERVATION_PENDING;
        observation->movement_observation_reason = NULL;
        return;
    }
    observation->valid = 0;
    observation->decision_tick = 0;
    observation->intent = NULL;
    observation->reason = NULL;
    observation->target_status = TACTICAL_TARGET_MISSING;
    observation->target_x = 0.0f;
    observation->target_z = 0.0f;
    observation->aim_x = 0.0f;
    observation->aim_z = 0.0f;
    observation->target_team = -1;
    observation->target_player = -1;
    observation->assignment_status = TACTICAL_ASSIGNMENT_MISSING;
    observation->movement_owners = 0;
    observation->physics_owners = 0;
    observation->decision_count = 0;
    observation->duplicate_decision_observations = 0;
    observation->movement_observation_status = TACTICAL_MOVEMENT_OBSERVATION_DISABLED;
    observation->movement_observation_reason = "tactical observations disabled";
}

static inline void tactical_observation_begin_tick(TacticalPlayerObservation *observation)
{
    if (!observation->enabled) {
        observation->movement_observation_status = TACTICAL_MOVEMENT_OBSERVATION_DISABLED;
        observation->movement_observation_reason = "tactical observations disabled";
        return;
    }
    observation->movement_owners = 0;
    observation->physics_owners = 0;
    observation->decision_count = 0;
    observation->duplicate_decision_observations = 0;
    observation->movement_observation_status = TACTICAL_MOVEMENT_OBSERVATION_PENDING;
    observation->movement_observation_reason = NULL;
}

static inline void tactical_observation_reset(TacticalPlayerObservation *observation,
                                       unsigned int tick, float x, float z)
{
    observation->enabled = 1;
    observation->valid = 1;
    observation->decision_tick = tick;
    observation->intent = "formation";
    observation->reason = "authoritative formation placement";
    observation->target_status = TACTICAL_TARGET_OBSERVED;
    observation->target_x = x;
    observation->target_z = z;
    observation->aim_x = 0.0f;
    observation->aim_z = 0.0f;
    observation->target_team = -1;
    observation->target_player = -1;
    observation->assignment_status = TACTICAL_ASSIGNMENT_NOT_APPLICABLE;
    observation->movement_owners = 0;
    observation->physics_owners = 0;
    observation->decision_count = 0;
    observation->duplicate_decision_observations = 0;
    observation->movement_observation_status = TACTICAL_MOVEMENT_OBSERVATION_PENDING;
    observation->movement_observation_reason = NULL;
}

static inline void tactical_observation_finish_tick(TacticalPlayerObservation *observation,
                                                     int early_return,
                                                     const char *early_return_reason)
{
    if (!observation->enabled) {
        observation->movement_observation_status = TACTICAL_MOVEMENT_OBSERVATION_DISABLED;
        observation->movement_observation_reason = "tactical observations disabled";
        return;
    }
    if (observation->decision_count > 0) {
        observation->movement_observation_status = TACTICAL_MOVEMENT_OBSERVATION_RECORDED;
        observation->movement_observation_reason = early_return ?
            (early_return_reason ? early_return_reason : "simulation tick returned early") :
            "authoritative movement decision recorded before tick completion";
    } else if (early_return) {
        observation->movement_observation_status =
            TACTICAL_MOVEMENT_OBSERVATION_NOT_REACHED_EARLY_RETURN;
        observation->movement_observation_reason = early_return_reason ?
            early_return_reason : "simulation tick returned early; movement planner not reached";
    } else {
        observation->movement_observation_status =
            TACTICAL_MOVEMENT_OBSERVATION_MISSING_AFTER_FULL_TICK;
        observation->movement_observation_reason =
            "full simulation tick completed without an authoritative movement decision";
    }
}

static inline void tactical_observe_target(TacticalPlayerObservation *observation,
                                    unsigned int tick, float x, float z,
                                    int target_team, int target_player)
{
    if (!observation->enabled) return;
    observation->valid = 1;
    observation->decision_tick = tick;
    observation->target_status = TACTICAL_TARGET_OBSERVED;
    observation->target_x = x;
    observation->target_z = z;
    observation->target_team = target_team;
    observation->target_player = target_player;
    observation->assignment_status = target_player >= 0 ? TACTICAL_ASSIGNMENT_OBSERVED :
                                                           TACTICAL_ASSIGNMENT_NOT_APPLICABLE;
}

static inline void tactical_observe_assignment_unavailable(TacticalPlayerObservation *observation)
{
    if (!observation->enabled) return;
    observation->target_team = -1;
    observation->target_player = -1;
    observation->assignment_status = TACTICAL_ASSIGNMENT_UNAVAILABLE;
}

static inline void tactical_observe_aim(TacticalPlayerObservation *observation,
                                 unsigned int tick, float x, float z)
{
    if (!observation->enabled) return;
    observation->valid = 1;
    observation->decision_tick = tick;
    observation->target_status = TACTICAL_TARGET_DIRECTION_ONLY;
    observation->aim_x = x;
    observation->aim_z = z;
    observation->target_team = -1;
    observation->target_player = -1;
    observation->assignment_status = TACTICAL_ASSIGNMENT_NOT_APPLICABLE;
}

static inline void tactical_observe_decision(TacticalPlayerObservation *observation,
                                      unsigned int tick, const char *intent,
                                      const char *reason, unsigned int owner)
{
    int duplicate;
    if (!observation->enabled) return;
    duplicate = observation->decision_count > 0 && observation->decision_tick == tick &&
                    observation->intent && intent && observation->reason && reason &&
                    strcmp(observation->intent, intent) == 0 &&
                    strcmp(observation->reason, reason) == 0 &&
                    (observation->movement_owners & owner) == owner;
    observation->valid = 1;
    observation->decision_tick = tick;
    observation->intent = intent;
    observation->reason = reason;
    observation->movement_owners |= owner;
    ++observation->decision_count;
    if (duplicate) ++observation->duplicate_decision_observations;
}

/* Update the single authoritative decision of an explicit composite planner.
 * The caller must already have recorded that planner's first waypoint and must
 * genuinely arbitrate later writers into the same composite. If that
 * precondition is not met, retain the normal decision/owner accounting so the
 * all-tick audit fails closed rather than hiding a conflicting writer. */
static inline void tactical_observe_composite_decision(
    TacticalPlayerObservation *observation, unsigned int tick, const char *intent,
    const char *reason, unsigned int owner)
{
    if (!observation->enabled) return;
    if (observation->decision_count == 1 && observation->decision_tick == tick &&
        observation->movement_owners == owner) {
        observation->valid = 1;
        observation->intent = intent;
        observation->reason = reason;
        return;
    }
    tactical_observe_decision(observation, tick, intent, reason, owner);
}

static inline void tactical_observe_hold(TacticalPlayerObservation *observation,
                                  unsigned int tick, const char *intent,
                                  const char *reason)
{
    if (!observation->enabled) return;
    observation->valid = 1;
    observation->decision_tick = tick;
    /* The caller records the decision/owner separately; hold only annotates
     * target semantics and must not hide an uncounted intent change. */
    (void)intent;
    (void)reason;
    observation->target_status = TACTICAL_TARGET_NOT_APPLICABLE;
    observation->target_team = -1;
    observation->target_player = -1;
    observation->assignment_status = TACTICAL_ASSIGNMENT_NOT_APPLICABLE;
    observation->aim_x = 0.0f;
    observation->aim_z = 0.0f;
}

static inline void tactical_observe_hold_owner(TacticalPlayerObservation *observation,
                                                unsigned int tick, const char *intent,
                                                const char *reason, unsigned int owner)
{
    tactical_observe_decision(observation, tick, intent, reason, owner);
    tactical_observe_hold(observation, tick, intent, reason);
}

static inline void tactical_observe_physics(TacticalPlayerObservation *observation,
                                     unsigned int owner)
{
    if (!observation->enabled) return;
    observation->physics_owners |= owner;
}

static inline void tactical_observe_boundary_clamp(TacticalPlayerObservation *observation,
                                                   float raw_x, float raw_z,
                                                   float final_x, float final_z)
{
    if (raw_x != final_x || raw_z != final_z)
        tactical_observe_physics(observation, TACTICAL_PHYSICS_BOUNDARY_CLAMP);
}

static inline const char *tactical_movement_observation_status_name(
    TacticalMovementObservationStatus status)
{
    switch (status) {
        case TACTICAL_MOVEMENT_OBSERVATION_PENDING: return "pending";
        case TACTICAL_MOVEMENT_OBSERVATION_RECORDED: return "recorded";
        case TACTICAL_MOVEMENT_OBSERVATION_MISSING_AFTER_FULL_TICK:
            return "missing_after_full_tick";
        case TACTICAL_MOVEMENT_OBSERVATION_NOT_REACHED_EARLY_RETURN:
            return "not_reached_early_return";
        case TACTICAL_MOVEMENT_OBSERVATION_DISABLED: return "disabled";
        default: return "unknown";
    }
}

static inline const char *tactical_owner_name(unsigned int owner)
{
    switch (owner) {
        case TACTICAL_OWNER_FORMATION: return "formation";
        case TACTICAL_OWNER_CHASER: return "chaser";
        case TACTICAL_OWNER_SUPPORT: return "support";
        case TACTICAL_OWNER_MARKING: return "marking";
        case TACTICAL_OWNER_CARRIER: return "carrier";
        case TACTICAL_OWNER_RESTART: return "restart";
        case TACTICAL_OWNER_SHARED_AI: return "shared_ai";
        case TACTICAL_OWNER_HUMAN: return "human";
        case TACTICAL_OWNER_OTHER_AI: return "other_ai";
        case TACTICAL_PHYSICS_CONTACT: return "contact";
        case TACTICAL_PHYSICS_RESTART_PLACEMENT: return "restart_placement";
        case TACTICAL_PHYSICS_DISCIPLINE: return "discipline";
        case TACTICAL_PHYSICS_OTHER: return "other_physics";
        case TACTICAL_PHYSICS_BOUNDARY_CLAMP: return "boundary_clamp";
        default: return "unknown";
    }
}

#endif
