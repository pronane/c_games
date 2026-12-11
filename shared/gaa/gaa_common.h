#ifndef SHARED_GAA_COMMON_H
#define SHARED_GAA_COMMON_H

#include "gaa_rules.h"

/*
 * Shared GAA rules helpers consumed by both Gaelic_Football_3d and Hurling_3d (#404).
 * Zero raylib, rendering, or asset dependencies.
 */

float gaa_goal_x(int attacking_team);
int gaa_in_large_rectangle(int defending_team, float x, float z);
int gaa_in_small_rectangle(int defending_team, float x, float z);
int gaa_goal_chance_zone(int attacking_team, float x, float z);

int gaa_step_ring(int steps_carried, float step_time);
int gaa_count_steps(int *steps_carried, float *step_time, float distance, int max_steps);

int gaa_tackle_call(float cx, float cz, float fx, float fz,
                    float tx, float tz, float tfx, float tfz);

void gaa_bench_spot(int team, int idx, int off, float *x, float *z);
float gaa_dissent_advance_x(int team, float ball_x);

void gaa_apply_card_state(int *yellow, int *black, int *off, float *sin_bin,
                          float sin_bin_seconds, int req_card,
                          int *out_actual_card, int *out_second);

const char *gaa_team_name(int team_index);
const char *gaa_player_role(int player_index);
void gaa_formation_position(int player_index, float *out_x, float *out_z);
/* Team 0 keeps the formation table. Team 1 is the 180 degree image (x and z). */
void gaa_team_formation(int team, int player_index, float *out_x, float *out_z);
/* +1 when `attacking_team` attacks +x, -1 when it attacks -x. */
float gaa_attack_dir(int attacking_team);
/* Lateral offset chosen for team 0. Team 1 takes the negated image. */
float gaa_lateral_offset(int team, float dz_team0);
/* Sideline with more space. A tie follows `ref_z`, then attack-left. */
float gaa_pick_sideline(float space_low, float z_low, float space_high, float z_high,
                        float ref_z, int team);
/* Metres toward the more open wing, or 0 when the wings match. */
float gaa_open_wing_bias(float space_low, float space_high, float metres);
int gaa_total_score(int goals, int points);

#endif
