#include "gaa_common.h"

#include <math.h>

static float gaa_dist2(float ax, float az, float bx, float bz)
{
    float dx = ax - bx;
    float dz = az - bz;
    return dx * dx + dz * dz;
}

float gaa_goal_x(int attacking_team)
{
    return attacking_team == 0 ? GAA_PITCH_LENGTH : 0.0f;
}

int gaa_in_large_rectangle(int defending_team, float x, float z)
{
    float gx = gaa_goal_x(1 - defending_team);
    return fabsf(x - gx) <= GAA_LARGE_RECT_DEPTH &&
           fabsf(z - GAA_PITCH_WIDTH * 0.5f) <= GAA_LARGE_RECT_HALF;
}

int gaa_in_small_rectangle(int defending_team, float x, float z)
{
    float gx = gaa_goal_x(1 - defending_team);
    return fabsf(x - gx) <= GAA_SMALL_RECT_DEPTH &&
           fabsf(z - GAA_PITCH_WIDTH * 0.5f) <= GAA_SMALL_RECT_HALF;
}

int gaa_goal_chance_zone(int attacking_team, float x, float z)
{
    float gx = gaa_goal_x(attacking_team);
    float ax = gx + (attacking_team == 0 ? -GAA_RESTART_LINE : GAA_RESTART_LINE);
    if (fabsf(x - gx) <= GAA_RESTART_LINE && z >= 25.0f && z <= GAA_PITCH_WIDTH - 25.0f)
        return 1;
    return gaa_dist2(x, z, ax, GAA_PITCH_WIDTH * 0.5f) <= 13.0f * 13.0f;
}

int gaa_step_ring(int steps_carried, float step_time)
{
    if (steps_carried < 1 && step_time <= 0.02f) return GAA_RING_NONE;
    if (steps_carried <= 2) return GAA_RING_NORMAL;
    if (steps_carried == 3) return GAA_RING_ORANGE;
    return GAA_RING_RED;
}

int gaa_count_steps(int *steps_carried, float *step_time, float distance, int max_steps)
{
    if (!steps_carried || !step_time || distance < 0.0f || max_steps <= 0) return 0;
    *step_time += distance;
    while (*step_time >= GAA_STEP_LENGTH) {
        *step_time -= GAA_STEP_LENGTH;
        (*steps_carried)++;
        if (*steps_carried > max_steps) return 1;
    }
    return 0;
}

int gaa_tackle_call(float cx, float cz, float fx, float fz,
                    float tx, float tz, float tfx, float tfz)
{
    float bx = tx - cx, bz = tz - cz, bl, fl, approach, side, into, across, tl;
    fl = sqrtf(fx * fx + fz * fz);
    if (fl < 0.05f) { fx = 1.0f; fz = 0.0f; fl = 1.0f; }
    fx /= fl; fz /= fl;
    bl = sqrtf(bx * bx + bz * bz);
    if (bl < 0.05f) return GAA_TACKLE_OK;
    approach = (bx * fx + bz * fz) / bl;
    side = (bx * -fz + bz * fx) / bl;
    if (approach < -0.70f) return GAA_TACKLE_BEHIND;
    if (approach < -0.26f) return GAA_TACKLE_SHOULDER;
    if (approach < 0.30f && bl < 3.2f) {
        tl = sqrtf(tfx * tfx + tfz * tfz);
        if (tl > 0.2f) {
            tfx /= tl; tfz /= tl;
            into = tfx * fx + tfz * fz;
            across = tfx * -fz + tfz * fx;
            if (into < -0.20f && fabsf(side) > 0.45f && across * side < -0.10f)
                return GAA_TACKLE_SHOULDER;
        }
    }
    return GAA_TACKLE_OK;
}

void gaa_bench_spot(int team, int idx, int off, float *x, float *z)
{
    if (x) *x = GAA_PITCH_LENGTH * 0.5f + (team == 0 ? -1.0f : 1.0f) * (7.0f + (float)idx * 0.9f);
    if (z) *z = off == 2 ? -6.5f : -3.0f;
}

float gaa_dissent_advance_x(int team, float ball_x)
{
    float dir = team == 0 ? 1.0f : -1.0f;
    float x = ball_x + dir * 50.0f;
    return team == 0 ? fminf(x, GAA_PITCH_LENGTH - GAA_CLEARANCE_RADIUS) : fmaxf(x, GAA_CLEARANCE_RADIUS);
}

void gaa_apply_card_state(int *yellow, int *black, int *off, float *sin_bin,
                          float sin_bin_seconds, int req_card,
                          int *out_actual_card, int *out_second)
{
    int card = req_card;
    int second = 0;
    if (card == GAA_CARD_YELLOW || card == GAA_CARD_BLACK) {
        if ((yellow && *yellow) || (black && *black)) {
            second = 1;
            card = GAA_CARD_RED;
        } else if (card == GAA_CARD_YELLOW) {
            if (yellow) *yellow = 1;
        } else {
            if (black) *black = 1;
            if (off) *off = 1;
            if (sin_bin) *sin_bin = sin_bin_seconds;
        }
    }
    if (card == GAA_CARD_RED) {
        if (off) *off = 2;
        if (sin_bin) *sin_bin = 0.0f;
    }
    if (out_actual_card) *out_actual_card = card;
    if (out_second) *out_second = second;
}

int gaa_total_score(int goals, int points)
{
    return goals * 3 + points;
}

const char *gaa_team_name(int team_index)
{
    static const char *names[GAA_TEAM_COUNT] = {
        "North Coast", "River County", "Red Valley", "Highland"
    };
    if (team_index < 0 || team_index >= GAA_TEAM_COUNT) return "Unknown";
    return names[team_index];
}

const char *gaa_player_role(int player_index)
{
    if (player_index == 0) return "Goalkeeper";
    if (player_index <= 3) return "Full back";
    if (player_index <= 6) return "Half back";
    if (player_index <= 8) return "Midfielder";
    if (player_index <= 11) return "Half forward";
    return "Full forward";
}

void gaa_formation_position(int player_index, float *out_x, float *out_z)
{
    static const float fx[GAA_TEAM_SIZE] = {
        5.0f, 18.0f, 18.0f, 18.0f, 37.0f, 37.0f, 37.0f, 65.0f,
        65.0f, 92.0f, 92.0f, 92.0f, 117.0f, 117.0f, 117.0f
    };
    static const float fz[GAA_TEAM_SIZE] = {
        42.5f, 17.0f, 42.5f, 68.0f, 9.0f, 42.5f, 76.0f, 32.0f,
        53.0f, 9.0f, 42.5f, 76.0f, 17.0f, 42.5f, 68.0f
    };
    if (player_index < 0 || player_index >= GAA_TEAM_SIZE) {
        if (out_x) *out_x = GAA_PITCH_LENGTH * 0.5f;
        if (out_z) *out_z = GAA_PITCH_WIDTH * 0.5f;
        return;
    }
    if (out_x) *out_x = fx[player_index];
    if (out_z) *out_z = fz[player_index];
}

void gaa_team_formation(int team, int player_index, float *out_x, float *out_z)
{
    float fx, fz;
    gaa_formation_position(player_index, &fx, &fz);
    if (out_x) *out_x = team == 0 ? fx : GAA_PITCH_LENGTH - fx;
    if (out_z) *out_z = team == 0 ? fz : GAA_PITCH_WIDTH - fz;
}

float gaa_attack_dir(int attacking_team)
{
    return attacking_team == 0 ? 1.0f : -1.0f;
}

float gaa_lateral_offset(int team, float dz_team0)
{
    return team == 0 ? dz_team0 : -dz_team0;
}

float gaa_pick_sideline(float space_low, float z_low, float space_high, float z_high,
                        float ref_z, int team)
{
    const float eps = 0.05f;
    float dl, dh;
    if (space_low > space_high + eps) return z_low;
    if (space_high > space_low + eps) return z_high;
    dl = fabsf(z_low - ref_z);
    dh = fabsf(z_high - ref_z);
    if (dl + eps < dh) return z_low;
    if (dh + eps < dl) return z_high;
    /* Centred tie. Attack-left: team 0 faces +x, so left is +z. */
    return team == 0 ? z_high : z_low;
}

float gaa_open_wing_bias(float space_low, float space_high, float metres)
{
    const float eps = 0.05f;
    if (space_low > space_high + eps) return -metres;
    if (space_high > space_low + eps) return metres;
    return 0.0f;
}
