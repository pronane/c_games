#ifndef SHARED_GAA_KERNEL_H
#define SHARED_GAA_KERNEL_H

/*
 * Shared GAA simulation kernel (#824).
 *
 * Gaelic_Football_3d and Hurling_3d both call this module. Sport differences
 * are fields on GaaSportProfile (hand-carry, scoring distance, penalty spot,
 * ball size, keeper rush). There is no #ifdef and no Arena FC state here.
 *
 * New shared behaviour goes in shared/gaa first. A sport file only adds the
 * delta (hop, solo, bounce, mark, two-point arc; hurley hook, block, lift, strike).
 *
 * Zero raylib. C99.
 */

#include "gaa_rules.h"

#include <stdint.h>

/* 0 = hurling, 1 = gaelic football. Same numbers as GaaSportId. */
#define GAA_KERNEL_SPORT_HURLING 0
#define GAA_KERNEL_SPORT_GAELIC 1

/* GameFoul values shared by both sports. Do not reorder. */
typedef enum GaaMatchFoul {
    GAA_MATCH_FOUL_NONE = 0,
    GAA_MATCH_FOUL_TECHNICAL = 1,
    GAA_MATCH_FOUL_PULL_DOWN = 2,
    GAA_MATCH_FOUL_TRIP = 3,
    GAA_MATCH_FOUL_STRIKE = 4
} GaaMatchFoul;

typedef enum GaaSubKind {
    GAA_SUB_NORMAL = 0,
    GAA_SUB_BLOOD = 1,
    GAA_SUB_BLACK_CARD = 2
} GaaSubKind;

typedef enum GaaSubOutcome {
    GAA_SUB_REJECTED = 0,
    GAA_SUB_MADE = 1,
    GAA_SUB_BLOOD_ON = 2,
    GAA_SUB_BLOOD_RETURN = 3
} GaaSubOutcome;

typedef enum GaaAdvantageResult {
    GAA_ADV_IDLE = 0,
    GAA_ADV_CLEARED = 1,
    GAA_ADV_HOLD = 2,
    GAA_ADV_CALLBACK = 3
} GaaAdvantageResult;

typedef enum GaaCardNotice {
    GAA_NOTICE_YELLOW = 1,
    GAA_NOTICE_BLACK = 2,
    GAA_NOTICE_RED = 3,
    GAA_NOTICE_SECOND = 4,
    GAA_NOTICE_BLACK_PENALTY = 5
} GaaCardNotice;

typedef enum GaaRefereeMode {
    GAA_REF_FOLLOW = 0,
    GAA_REF_SHOW_CARD = 1,
    GAA_REF_CLEAR_SIGNAL = 2
} GaaRefereeMode;

typedef struct GaaSportProfile {
    int sport;
    float pitch_length;
    float pitch_width;
    float goal_width;
    float crossbar_height;
    float restart_line;
    float clearance_radius;
    float scoring_line;          /* 40 m arc, or the hurling 65 m line */
    float penalty_distance;      /* 11 m gaelic, 20 m hurling */
    float ball_rest;
    float gravity;
    int carry_steps;
    float step_length;
    int team_size;
    int max_subs;
    int shootout_kicks;
    float sin_bin_seconds;       /* match-guide length, 600 s */
    int goal_worth;
    int point_worth;
    float advantage_window;      /* seconds */
    float advantage_gain_m;
    float advantage_protect;     /* seconds of protection when advantage is played */
    float card_show_seconds;
    float kickout_short_m;
    float kickout_wing_m;
    float kickout_long_m;
    float kickout_short_z;
    float kickout_wing_z;
    float dissent_metres;
    float bench_walk_speed;
    float ai_speed;
    float stamina_drain;
    float stamina_recover_idle;
    float stamina_recover_jog;
    float stamina_recover_off;
    float stamina_floor;
    float half_real_seconds;     /* real seconds per 35-minute half */
    float half_match_minutes;
    float et_match_minutes;
    float sin_bin_match_seconds; /* 10 match minutes, in match seconds */
    float keeper_rush_max;       /* 0 hurling; gaelic may rush this far off the line */
    float keeper_guess_scale;    /* lateral guess offset; 0 in hurling */
    float penalty_hold_depth;    /* players other than the kicker stay outside this */
    int has_two_point_arc;
} GaaSportProfile;

const GaaSportProfile *gaa_profile_gaelic(void);
const GaaSportProfile *gaa_profile_hurling(void);

/* --- pitch / utilities --- */
float gaa_clampf(float value, float low, float high);
float gaa_distance_squared(float x1, float z1, float x2, float z2);
float gaa_segment_closest_fraction(float x1, float z1, float x2, float z2,
                                   float px, float pz);
float gaa_distance_to_goal(const GaaSportProfile *profile, int attacking_team,
                           float x, float z);
void gaa_ball_landing(const GaaSportProfile *profile,
                      float x, float z, float height,
                      float vx, float vz, float vy,
                      float *landing_x, float *landing_z);
float gaa_lcg01(unsigned int *rng);

/* --- tranche 1: restart placement and kick-out geometry --- */
void gaa_kickout_origin(const GaaSportProfile *profile, int team, float *x, float *z);
void gaa_kickout_spot(const GaaSportProfile *profile, int team, int plan, float *x, float *z);
float gaa_penalty_spot_x(const GaaSportProfile *profile, int attacking_team);
int gaa_clearance_push(const GaaSportProfile *profile,
                       float cx, float cz, float px, float pz, float radius,
                       float *out_x, float *out_z);
void gaa_penalty_keeper_pose(const GaaSportProfile *profile, int attacking_team,
                             float goal_x, int rush, float current_x, int keeper_guess,
                             float *out_x, float *out_z, float *facing_x, float *facing_z);
float gaa_penalty_hold_line_x(int attacking_team, float goal_x, float depth);
void gaa_goalside_point(float attacker_x, float attacker_z, float goal_x, float mid_z,
                        float stand_off, float *out_x, float *out_z);

/* --- tranche 2: free and advantage bookkeeping --- */
typedef struct GaaAdvantageView {
    int team;
    float time;
    float x;
    float z;
} GaaAdvantageView;

typedef struct GaaAdvantageTick {
    int result;
    int team;
    float time;
    int callback_team;
    float callback_x;
    float callback_z;
} GaaAdvantageTick;

void gaa_advantage_tick(const GaaSportProfile *profile, const GaaAdvantageView *adv,
                        int restart_pending, int ball_team, int carrier_valid,
                        float carrier_x, float dt, GaaAdvantageTick *out);

typedef struct GaaFoulDecision {
    int foul;
    int card;
    int penalty;
    int play_advantage;
    float spot_x;
    float spot_z;
} GaaFoulDecision;

void gaa_decide_foul(const GaaSportProfile *profile,
                     int offender_team, int offender_index, int foul, int fouls_after,
                     int fouled_team, float x, float z,
                     int advantage_enabled, int ball_team, int advantage_team,
                     int restart_pending, GaaFoulDecision *out);

int gaa_cynical_foul(float unit_random);

/* --- tranche 3: referee, cards, sin-bin walk --- */
int gaa_card_notice(int card_after_apply, int second, int with_penalty);
void gaa_pull_official(float *ox, float *oz, float px, float pz, float max_dist);

typedef struct GaaOfficialPose {
    float x, z, facing_x, facing_z, movement, signal_time;
} GaaOfficialPose;

int gaa_referee_step(const GaaSportProfile *profile, GaaOfficialPose *pose,
                     float ball_x, float ball_z,
                     float card_time, int has_offender, float offender_x, float offender_z,
                     int throw_in_contest, float dt);

typedef struct GaaBenchStep {
    int returned;
    int hold_for_card;
    float sin_bin;
    float x, z;
    float facing_x, facing_z;
    float movement;
} GaaBenchStep;

void gaa_bench_step(const GaaSportProfile *profile,
                    int team, int index, int off,
                    float x, float z, float sin_bin, float dt,
                    int card_showing, int is_carded_player,
                    GaaBenchStep *out);

/* --- tranche 4: substitution, stamina, scoring, possession, shootout --- */
typedef struct GaaSubPatch {
    int outcome;
    int subs_used;
    int blood_subs_used;
    int blood_active;
    int set_off;
    int off;
    int set_sin_bin;
    float sin_bin;
    int set_stamina;
    float stamina;
    int set_fouls;
    int fouls_committed;
    int clear_action;
    int place_on_sideline;
    float x, z, facing_x, facing_z;
    int event_blood;
} GaaSubPatch;

int gaa_plan_substitution(const GaaSportProfile *profile, int team,
                          int off, int subs_used, int blood_active, int blood_subs_used,
                          int sub_kind, GaaSubPatch *out);

int gaa_pick_tired(const float *stamina, const int *off, int count,
                   int skip_index, float threshold);

float gaa_stamina_scale(float stamina);
float gaa_stamina_step(const GaaSportProfile *profile, float stamina,
                       int off_field, int sprinting, float movement,
                       float drain_scale, float dt);

int gaa_scores_level(int goals0, int points0, int goals1, int points1);
float gaa_extra_time_stamina_floor(int period);

typedef struct GaaPossessionTick {
    float cpu_time;
    float team_time[2];
    int step_carrier;
} GaaPossessionTick;

void gaa_possession_tick(float cpu_time, float team0, float team1,
                         int ball_team, int carrier_ok, int cpu_controlled, float dt,
                         GaaPossessionTick *out);

typedef struct GaaShootoutTick {
    int score0, score1;
    int kicks0, kicks1;
    int winner;
    int finished;
    int next_turn;
    int next_round;
} GaaShootoutTick;

void gaa_shootout_tick(const GaaSportProfile *profile,
                       int turn, int round,
                       int score0, int score1, int kicks0, int kicks1, int scored,
                       GaaShootoutTick *out);

/* --- match clock (35-minute halves, 10-minute extra time) --- */
float gaa_period_seconds(const GaaSportProfile *profile, int half);
int gaa_match_minute(const GaaSportProfile *profile, int half, float clock_seconds);
float gaa_sin_bin_real_seconds(const GaaSportProfile *profile);
float gaa_sin_bin_match_seconds(const GaaSportProfile *profile, float real_seconds);

/* --- 60 Hz fixed-step driver (#822). Arena FC does not use this. --- */
typedef void (*GaaFixedTickFn)(void *game, const void *home_in, const void *away_in, float dt);

int gaa_drive_fixed_step(void *game, const void *home_in, const void *away_in,
                         float frame_dt, float *accumulator, int paused,
                         int *dropped_steps, int *last_dropped, float *dropped_seconds,
                         GaaFixedTickFn tick);

#endif
