#ifndef SHARED_SPORTS_GOAL_DEFENCE_H
#define SHARED_SPORTS_GOAL_DEFENCE_H

#include "sports_contracts.h"

/*
 * Shared goal/behind geometry, ballistic shot perception, post/crossbar
 * collision, and sport-specific goal-defence agent contracts (#321).
 */

typedef struct SportsGoalTarget {
    SportsSportId sport;
    float goal_x;             /* X coordinate of the defended goal line */
    float inward_dir;         /* +1 if field extends toward +X from goal_x, else -1 */
    float center_z;           /* lateral centre of the goal */
    float goal_half_width;    /* half-width between goal uprights */
    float behind_half_width;  /* AFL only: half-width between behind posts (0 for GAA) */
    float crossbar_height;    /* GAA only: crossbar height (0 for AFL) */
    float goal_post_height;   /* upright height */
    float behind_post_height; /* AFL only: behind post height (0 for GAA) */
    float post_radius;        /* upright & crossbar radius */
    float square_depth;       /* small rectangle (4.5m GAA) or goal square (9.0m AFL) */
} SportsGoalTarget;

typedef enum SportsCrossingKind {
    SPORTS_CROSSING_NONE = 0,
    SPORTS_CROSSING_GOAL,
    SPORTS_CROSSING_OVER_BAR,
    SPORTS_CROSSING_BEHIND,
    SPORTS_CROSSING_GOAL_POST,
    SPORTS_CROSSING_BEHIND_POST,
    SPORTS_CROSSING_WIDE
} SportsCrossingKind;

typedef struct SportsGoalCrossing {
    int valid;
    float time_to_line;
    float crossing_z;
    float crossing_y;
    SportsCrossingKind kind;
} SportsGoalCrossing;

typedef enum SportsPostHitKind {
    SPORTS_POST_NONE = 0,
    SPORTS_POST_GOAL_UPRIGHT,
    SPORTS_POST_CROSSBAR,
    SPORTS_POST_BEHIND_UPRIGHT
} SportsPostHitKind;

typedef enum SportsGoalDefenceAction {
    GOAL_DEF_IDLE = 0,
    GOAL_DEF_TRACK_ANGLE,
    GOAL_DEF_SET_STANCE,
    GOAL_DEF_DIVE_SAVE,
    GOAL_DEF_CATCH_SAVE,
    GOAL_DEF_SPOIL_TOUCH,
    GOAL_DEF_RUSH_BEHIND,
    GOAL_DEF_RESTART_KICKOUT,
    GOAL_DEF_RESTART_KICKIN
} SportsGoalDefenceAction;

typedef struct SportsGoalDefenceInput {
    float agent_x;
    float agent_z;
    float max_speed;         /* m/s */
    float reflex;            /* 0..1 deterministic attribute */
    float reach;             /* horizontal dive / spoil reach (m) */
    float vertical_reach;    /* maximum save / spoil height (m) */
    float ball_x;
    float ball_y;
    float ball_z;
    float ball_vx;
    float ball_vy;
    float ball_vz;
    float ball_radius;
    float gravity;
    int ball_in_flight;
    int restart_pending;
    int under_pressure;      /* AFL: opponent contesting within 3m */
} SportsGoalDefenceInput;

typedef struct SportsGoalDefenceDecision {
    SportsGoalDefenceAction action;
    float target_x;
    float target_z;
    float dive_dir;          /* -1 left, 0 none, +1 right along Z */
    float intercept_time;
    int will_intercept;      /* 1 if agent reaches shot deterministically before line */
    SportsGoalCrossing shot;
} SportsGoalDefenceDecision;

SportsGoalTarget sports_goal_target_gaelic(float goal_x, float inward_dir, float center_z,
                                           float goal_width, float crossbar_height,
                                           float post_radius);
SportsGoalTarget sports_goal_target_aussie(float goal_x, float inward_dir, float center_z,
                                           float goal_post_half, float behind_post_half,
                                           float goal_post_height, float behind_post_height,
                                           float post_radius, float square_depth);
int sports_goal_target_valid(const SportsGoalTarget *t);

SportsCrossingKind sports_classify_goal_crossing(const SportsGoalTarget *t,
                                                 float crossing_z, float crossing_y,
                                                 float ball_radius);
SportsGoalCrossing sports_predict_goal_crossing(const SportsGoalTarget *t,
                                                float ball_x, float ball_y, float ball_z,
                                                float vx, float vy, float vz,
                                                float gravity, float ball_radius,
                                                float max_lookahead);
SportsPostHitKind sports_collide_goal_target(const SportsGoalTarget *t,
                                             float prev_x, float prev_y, float prev_z,
                                             float *ball_x, float *ball_y, float *ball_z,
                                             float *vx, float *vy, float *vz,
                                             float ball_radius, float restitution);

#endif
