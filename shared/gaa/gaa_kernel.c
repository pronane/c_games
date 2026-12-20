#include "gaa_kernel.h"
#include "../sports_core/portable_math.h"
#include "gaa_common.h"
#include "sports_sim_adapter.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const GaaSportProfile GAA_PROFILE_GAELIC = {
    GAA_KERNEL_SPORT_GAELIC,
    140.0f, 85.0f, 6.5f, 2.5f,
    20.0f, 13.0f, 40.0f, 11.0f, 0.11f, 9.8f,
    4, 1.9f, 15, 5, 5, 600.0f,
    3, 1,
    2.5f, 8.0f, 0.85f, 3.0f,
    27.0f, 36.0f, 52.0f, 18.0f, 74.0f, 50.0f,
    4.0f, 8.2f,
    0.048f, 0.055f, 0.018f, 0.04f, 0.05f,
    300.0f, 35.0f, 10.0f, 600.0f,
    3.2f, 0.45f, 21.0f, 1
};

static const GaaSportProfile GAA_PROFILE_HURLING = {
    GAA_KERNEL_SPORT_HURLING,
    140.0f, 85.0f, 6.4f, 2.44f,
    20.0f, 13.0f, 65.0f, 20.0f, 0.0365f, 9.8f,
    4, 1.9f, 15, 5, 5, 600.0f,
    3, 1,
    2.5f, 8.0f, 0.85f, 3.0f,
    27.0f, 36.0f, 52.0f, 18.0f, 74.0f, 50.0f,
    4.0f, 8.2f,
    0.048f, 0.055f, 0.018f, 0.04f, 0.05f,
    300.0f, 35.0f, 10.0f, 600.0f,
    0.0f, 0.0f, 21.0f, 0
};

const GaaSportProfile *gaa_profile_gaelic(void)
{
    return &GAA_PROFILE_GAELIC;
}

const GaaSportProfile *gaa_profile_hurling(void)
{
    return &GAA_PROFILE_HURLING;
}

static const GaaSportProfile *profile_or_gaelic(const GaaSportProfile *profile)
{
    return profile ? profile : &GAA_PROFILE_GAELIC;
}

float gaa_clampf(float value, float low, float high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

float gaa_distance_squared(float x1, float z1, float x2, float z2)
{
    float dx = x2 - x1;
    float dz = z2 - z1;
    return dx * dx + dz * dz;
}

float gaa_segment_closest_fraction(float x1, float z1, float x2, float z2,
                                   float px, float pz)
{
    float dx = x2 - x1;
    float dz = z2 - z1;
    float length_squared = dx * dx + dz * dz;
    if (length_squared < 0.0001f) return 0.0f;
    return gaa_clampf(((px - x1) * dx + (pz - z1) * dz) / length_squared, 0.0f, 1.0f);
}

float gaa_distance_to_goal(const GaaSportProfile *profile, int attacking_team,
                           float x, float z)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float gx = attacking_team == 0 ? p->pitch_length : 0.0f;
    return sqrtf(gaa_distance_squared(x, z, gx, p->pitch_width * 0.5f));
}

void gaa_ball_landing(const GaaSportProfile *profile,
                      float x, float z, float height,
                      float vx, float vz, float vy,
                      float *landing_x, float *landing_z)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float discriminant = vy * vy + 2.0f * p->gravity * fmaxf(height - p->ball_rest, 0.0f);
    float time = (vy + sqrtf(discriminant)) / p->gravity;
    if (time < 0.0f) time = 0.0f;
    if (time > 3.0f) time = 3.0f;
    if (landing_x)
        *landing_x = gaa_clampf(x + vx * time, 1.0f, p->pitch_length - 1.0f);
    if (landing_z)
        *landing_z = gaa_clampf(z + vz * time, 1.0f, p->pitch_width - 1.0f);
}

float gaa_lcg01(unsigned int *rng)
{
    unsigned int next;
    if (!rng) return 0.0f;
    next = *rng * 1664525u + 1013904223u;
    *rng = next;
    return (float)((next >> 8) & 0xFFFFu) / 65535.0f;
}

void gaa_kickout_origin(const GaaSportProfile *profile, int team, float *x, float *z)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    if (x) *x = team == 0 ? p->restart_line : p->pitch_length - p->restart_line;
    if (z) *z = p->pitch_width * 0.5f;
}

void gaa_kickout_spot(const GaaSportProfile *profile, int team, int plan, float *x, float *z)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float dir = team == 0 ? 1.0f : -1.0f;
    float ox = team == 0 ? p->restart_line : p->pitch_length - p->restart_line;
    float sx, sz;
    if (!x || !z) return;
    if (plan == 1) { sx = ox + dir * p->kickout_short_m; sz = p->kickout_short_z; }
    else if (plan == 3) { sx = ox + dir * p->kickout_wing_m; sz = p->kickout_wing_z; }
    else { sx = ox + dir * p->kickout_long_m; sz = p->pitch_width * 0.5f; }
    *x = gaa_clampf(sx, 2.0f, p->pitch_length - 2.0f);
    *z = gaa_clampf(sz, 2.0f, p->pitch_width - 2.0f);
}

float gaa_penalty_spot_x(const GaaSportProfile *profile, int attacking_team)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float gx = attacking_team == 0 ? p->pitch_length : 0.0f;
    return gx + (attacking_team == 0 ? -p->penalty_distance : p->penalty_distance);
}

int gaa_clearance_push(const GaaSportProfile *profile,
                       float cx, float cz, float px, float pz, float radius,
                       float *out_x, float *out_z)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float dx = px - cx;
    float dz = pz - cz;
    float distance = sqrtf(dx * dx + dz * dz);
    if (distance >= radius || !out_x || !out_z) return 0;
#ifdef GA_AI_CLEARANCE_VECTOR_CANDIDATE
    /* Diagnostic-only alternative for #1003: avoid libm angle/trig calls.
     * This macro is never enabled in normal gameplay builds. */
    if (distance > 0.01f) {
        float unit_x = dx / distance;
        float unit_z = dz / distance;
        *out_x = gaa_clampf(cx + unit_x * (radius + 1.0f), 1.0f, p->pitch_length - 1.0f);
        *out_z = gaa_clampf(cz + unit_z * (radius + 1.0f), 1.0f, p->pitch_width - 1.0f);
    } else {
        *out_x = gaa_clampf(cx + (radius + 1.0f), 1.0f, p->pitch_length - 1.0f);
        *out_z = gaa_clampf(cz, 1.0f, p->pitch_width - 1.0f);
    }
#else
    {
        /* #989: portable kernels - bit-identical across libm/platforms. */
        float angle = distance > 0.01f ? am_atan2f(dz, dx) : 0.0f;
        *out_x = gaa_clampf(cx + am_cosf(angle) * (radius + 1.0f), 1.0f, p->pitch_length - 1.0f);
        *out_z = gaa_clampf(cz + am_sinf(angle) * (radius + 1.0f), 1.0f, p->pitch_width - 1.0f);
    }
#endif
    return 1;
}

void gaa_penalty_keeper_pose(const GaaSportProfile *profile, int attacking_team,
                             float goal_x, int rush, float current_x, int keeper_guess,
                             float *out_x, float *out_z, float *facing_x, float *facing_z)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float rush_max = (rush && p->keeper_rush_max > 0.0f) ? p->keeper_rush_max : 0.0f;
    float dir = attacking_team == 0 ? -1.0f : 1.0f;
    float x;
    if (rush_max > 0.0f) {
        float cur = fabsf(current_x - goal_x);
        if (cur > rush_max) cur = rush_max;
        x = goal_x + dir * cur;
    } else {
        x = goal_x;
    }
    if (out_x) *out_x = x;
    if (out_z) *out_z = p->pitch_width * 0.5f + (float)keeper_guess * p->keeper_guess_scale;
    if (facing_x) *facing_x = dir;
    if (facing_z) *facing_z = 0.0f;
}

float gaa_penalty_hold_line_x(int attacking_team, float goal_x, float depth)
{
    return goal_x + (attacking_team == 0 ? -depth : depth);
}

void gaa_goalside_point(float attacker_x, float attacker_z, float goal_x, float mid_z,
                        float stand_off, float *out_x, float *out_z)
{
    float gx = goal_x - attacker_x;
    float gz = mid_z - attacker_z;
    float gl = sqrtf(gx * gx + gz * gz);
    if (gl < 0.01f) gl = 0.01f;
    if (out_x) *out_x = attacker_x + gx / gl * stand_off;
    if (out_z) *out_z = attacker_z + gz / gl * stand_off;
}

void gaa_advantage_tick(const GaaSportProfile *profile, const GaaAdvantageView *adv,
                        int restart_pending, int ball_team, int carrier_valid,
                        float carrier_x, float dt, GaaAdvantageTick *out)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    int team;
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!adv) return;
    out->team = adv->team;
    out->time = adv->time;
    out->result = GAA_ADV_IDLE;
    if (adv->team < 0 || adv->time <= 0.0f) return;
    if (restart_pending) {
        out->result = GAA_ADV_CLEARED;
        out->team = -1;
        out->time = 0.0f;
        return;
    }
    team = adv->team;
    if (carrier_valid && ball_team == team) {
        float prog = (team == 0) ? (carrier_x - adv->x) : (adv->x - carrier_x);
        if (prog >= p->advantage_gain_m) {
            out->result = GAA_ADV_CLEARED;
            out->team = -1;
            out->time = 0.0f;
            return;
        }
    }
    out->time = adv->time - dt;
    out->team = team;
    if (ball_team == (1 - team) || out->time <= 0.0f) {
        out->result = GAA_ADV_CALLBACK;
        out->callback_team = team;
        out->callback_x = adv->x;
        out->callback_z = adv->z;
        out->team = -1;
        out->time = 0.0f;
        return;
    }
    out->result = GAA_ADV_HOLD;
}

void gaa_decide_foul(const GaaSportProfile *profile,
                     int offender_team, int offender_index, int foul, int fouls_after,
                     int fouled_team, float x, float z,
                     int advantage_enabled, int ball_team, int advantage_team,
                     int restart_pending, GaaFoulDecision *out)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    int card = GAA_CARD_NONE;
    int pen = 0;
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (offender_index == 0 && foul != GAA_MATCH_FOUL_STRIKE)
        foul = GAA_MATCH_FOUL_TECHNICAL;
    switch (foul) {
    case GAA_MATCH_FOUL_STRIKE:
        card = GAA_CARD_RED;
        break;
    case GAA_MATCH_FOUL_PULL_DOWN:
    case GAA_MATCH_FOUL_TRIP:
        card = GAA_CARD_BLACK;
        if (gaa_goal_chance_zone(fouled_team, x, z)) pen = 1;
        break;
    default:
        if (fouls_after % 3 == 0) card = GAA_CARD_YELLOW;
        break;
    }
    if (gaa_in_large_rectangle(offender_team, x, z)) pen = 1;
    out->foul = foul;
    out->card = card;
    out->penalty = pen;
    out->spot_x = gaa_clampf(x, 1.0f, p->pitch_length - 1.0f);
    out->spot_z = gaa_clampf(z, 1.0f, p->pitch_width - 1.0f);
    out->play_advantage = advantage_enabled && !pen && foul == GAA_MATCH_FOUL_TECHNICAL &&
                          ball_team == fouled_team && advantage_team < 0 && !restart_pending;
}

int gaa_cynical_foul(float unit_random)
{
    return unit_random < 0.80f ? GAA_MATCH_FOUL_TECHNICAL :
           unit_random < 0.91f ? GAA_MATCH_FOUL_PULL_DOWN : GAA_MATCH_FOUL_TRIP;
}

int gaa_card_notice(int card_after_apply, int second, int with_penalty)
{
    if (second) return GAA_NOTICE_SECOND;
    if (card_after_apply == GAA_CARD_YELLOW) return GAA_NOTICE_YELLOW;
    if (card_after_apply == GAA_CARD_BLACK)
        return with_penalty ? GAA_NOTICE_BLACK_PENALTY : GAA_NOTICE_BLACK;
    return GAA_NOTICE_RED;
}

void gaa_pull_official(float *ox, float *oz, float px, float pz, float max_dist)
{
    float dx, dz, d;
    if (!ox || !oz) return;
    dx = *ox - px;
    dz = *oz - pz;
    d = sqrtf(dx * dx + dz * dz);
    if (d > max_dist) {
        *ox = px + dx / d * max_dist;
        *oz = pz + dz / d * max_dist;
    }
}

int gaa_referee_step(const GaaSportProfile *profile, GaaOfficialPose *pose,
                     float ball_x, float ball_z,
                     float card_time, int has_offender, float offender_x, float offender_z,
                     int throw_in_contest, float dt)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float tx, tz, dx, dz, d;
    if (!pose) return GAA_REF_FOLLOW;
    {
        /* A ball on the centre line has no side. Off to one side, stand 6 m / 11 m
         * back toward the other side - the same rule reflected (#823 symmetry gate). */
        float half_x = p->pitch_length * 0.5f, half_z = p->pitch_width * 0.5f;
        float dx_ball = ball_x - half_x, dz_ball = ball_z - half_z;
        tx = fabsf(dx_ball) <= 0.05f ? half_x : ball_x - (dx_ball > 0.0f ? 6.0f : -6.0f);
        tz = fabsf(dz_ball) <= 0.05f ? half_z : ball_z + (dz_ball < 0.0f ? 11.0f : -11.0f);
    }
    if (card_time > 0.0f && has_offender) {
        dx = offender_x - pose->x;
        dz = offender_z - pose->z;
        d = sqrtf(dx * dx + dz * dz);
        if (d > 1.7f) {
            float step = fminf(7.5f * dt, d - 1.7f);
            pose->x += dx / d * step;
            pose->z += dz / d * step;
            pose->movement = step / dt / 7.0f;
        } else {
            pose->movement = 0.0f;
        }
        if (d > 0.01f) {
            pose->facing_x = dx / d;
            pose->facing_z = dz / d;
        }
        pose->signal_time = card_time;
        return GAA_REF_SHOW_CARD;
    }
    if (throw_in_contest) {
        float half_z = p->pitch_width * 0.5f;
        tx = pose->x;
        if (pose->z > half_z + 0.05f) tz = pose->z + 1.0f;
        else if (pose->z < half_z - 0.05f) tz = pose->z - 1.0f;
        else tz = pose->z;
    }
    dx = tx - pose->x;
    dz = tz - pose->z;
    d = sqrtf(dx * dx + dz * dz);
    if (pose->signal_time > 0.0f) {
        int clear;
        pose->signal_time -= dt;
        clear = pose->signal_time <= 0.0f;
        pose->movement = 0.0f;
        return clear ? GAA_REF_CLEAR_SIGNAL : GAA_REF_FOLLOW;
    }
    if (d > 1.5f) {
        float step = fminf((d > 8.0f ? 7.0f : 4.0f) * dt, d);
        pose->x += dx / d * step;
        pose->z += dz / d * step;
        pose->facing_x = dx / d;
        pose->facing_z = dz / d;
        pose->movement = step / dt / 7.0f;
        return GAA_REF_FOLLOW;
    }
    {
        float bx = ball_x - pose->x;
        float bz = ball_z - pose->z;
        float bl = sqrtf(bx * bx + bz * bz);
        if (bl > 0.1f) {
            pose->facing_x = bx / bl;
            pose->facing_z = bz / bl;
        }
        pose->movement = 0.0f;
    }
    return GAA_REF_FOLLOW;
}

void gaa_bench_step(const GaaSportProfile *profile,
                    int team, int index, int off,
                    float x, float z, float sin_bin, float dt,
                    int card_showing, int is_carded_player,
                    GaaBenchStep *out)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float bx, bz, dx, dz, d, step;
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->sin_bin = sin_bin;
    out->x = x;
    out->z = z;
    if (off == 1) {
        out->sin_bin = sin_bin - dt;
        if (out->sin_bin <= 0.0f) {
            out->returned = 1;
            out->sin_bin = 0.0f;
            out->x = p->pitch_length * 0.5f + (team == 0 ? -3.0f : 3.0f);
            out->z = 1.0f;
            out->facing_x = 0.0f;
            out->facing_z = 1.0f;
            return;
        }
    }
    if (card_showing && is_carded_player) {
        out->hold_for_card = 1;
        out->movement = 0.0f;
        return;
    }
    gaa_bench_spot(team, index, off, &bx, &bz);
    dx = bx - x;
    dz = bz - z;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 0.2f) {
        out->movement = 0.0f;
        out->facing_x = 0.0f;
        out->facing_z = 1.0f;
        return;
    }
    out->facing_x = dx / d;
    out->facing_z = dz / d;
    step = fminf(p->bench_walk_speed * dt, d);
    out->x = x + out->facing_x * step;
    out->z = z + out->facing_z * step;
    out->movement = step / (p->ai_speed * dt);
}

int gaa_plan_substitution(const GaaSportProfile *profile, int team,
                          int off, int subs_used, int blood_active, int blood_subs_used,
                          int sub_kind, GaaSubPatch *out)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    out->subs_used = subs_used;
    out->blood_subs_used = blood_subs_used;
    out->blood_active = blood_active;
    out->off = off;
    if (off == 2) return 0;
    if (sub_kind == GAA_SUB_NORMAL) {
        if (off != 0 || subs_used >= p->max_subs) return 0;
        out->outcome = GAA_SUB_MADE;
        out->subs_used = subs_used + 1;
        out->set_stamina = 1;
        out->stamina = 1.0f;
        out->set_fouls = 1;
        out->fouls_committed = 0;
        out->clear_action = 1;
        out->blood_active = 0;
        return 1;
    }
    if (sub_kind == GAA_SUB_BLOOD) {
        if (off != 0) return 0;
        if (!blood_active) {
            out->outcome = GAA_SUB_BLOOD_ON;
            out->blood_active = 1;
            out->blood_subs_used = blood_subs_used + 1;
            out->set_stamina = 1;
            out->stamina = 1.0f;
        } else {
            out->outcome = GAA_SUB_BLOOD_RETURN;
            out->blood_active = 0;
        }
        out->event_blood = 1;
        return 1;
    }
    if (sub_kind == GAA_SUB_BLACK_CARD) {
        if (off != 1 || subs_used >= p->max_subs) return 0;
        out->outcome = GAA_SUB_MADE;
        out->subs_used = subs_used + 1;
        out->set_off = 1;
        out->off = 0;
        out->set_sin_bin = 1;
        out->sin_bin = 0.0f;
        out->set_stamina = 1;
        out->stamina = 1.0f;
        out->set_fouls = 1;
        out->fouls_committed = 0;
        out->clear_action = 1;
        out->place_on_sideline = 1;
        out->x = p->pitch_length * 0.5f + (team == 0 ? -3.0f : 3.0f);
        out->z = 1.0f;
        out->facing_x = team == 0 ? 1.0f : -1.0f;
        out->facing_z = 0.0f;
        return 1;
    }
    return 0;
}

int gaa_pick_tired(const float *stamina, const int *off, int count,
                   int skip_index, float threshold)
{
    int i, best = -1;
    float lowest;
    if (!stamina || !off || count <= 1) return -1;
    lowest = threshold;
    for (i = 1; i < count; i++) {
        if (off[i] != 0) continue;
        if (i == skip_index) continue;
        if (stamina[i] < lowest) {
            lowest = stamina[i];
            best = i;
        }
    }
    return best;
}

float gaa_stamina_scale(float stamina)
{
    if (stamina > 0.35f) return 1.0f;
    return 0.70f + 0.30f * (stamina / 0.35f);
}

float gaa_stamina_step(const GaaSportProfile *profile, float stamina,
                       int off_field, int sprinting, float movement,
                       float drain_scale, float dt)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    if (off_field) return fminf(1.0f, stamina + dt * p->stamina_recover_off);
    if (sprinting) stamina -= dt * p->stamina_drain * drain_scale;
    else if (movement < 0.35f) stamina += dt * p->stamina_recover_idle;
    else stamina += dt * p->stamina_recover_jog;
    if (stamina < p->stamina_floor) stamina = p->stamina_floor;
    if (stamina > 1.0f) stamina = 1.0f;
    return stamina;
}

int gaa_scores_level(int goals0, int points0, int goals1, int points1)
{
    return gaa_total_score(goals0, points0) == gaa_total_score(goals1, points1);
}

float gaa_extra_time_stamina_floor(int period)
{
    return period == 1 ? 0.72f : 0.65f;
}

void gaa_possession_tick(float cpu_time, float team0, float team1,
                         int ball_team, int carrier_ok, int cpu_controlled, float dt,
                         GaaPossessionTick *out)
{
    if (!out) return;
    if (carrier_ok && cpu_controlled && (ball_team == 0 || ball_team == 1)) {
        out->cpu_time = ball_team == 1 ? cpu_time + dt : 0.0f;
        out->team_time[0] = team0;
        out->team_time[1] = team1;
        out->team_time[ball_team] += dt;
        out->team_time[1 - ball_team] = 0.0f;
        out->step_carrier = 1;
        return;
    }
    out->cpu_time = 0.0f;
    out->team_time[0] = 0.0f;
    out->team_time[1] = 0.0f;
    out->step_carrier = 0;
}

void gaa_shootout_tick(const GaaSportProfile *profile,
                       int turn, int round,
                       int score0, int score1, int kicks0, int kicks1, int scored,
                       GaaShootoutTick *out)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    int score[2], kicks[2], other, winner, cap;
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (turn != 0 && turn != 1) turn = 0;
    other = 1 - turn;
    score[0] = score0;
    score[1] = score1;
    kicks[0] = kicks0;
    kicks[1] = kicks1;
    if (scored) score[turn]++;
    kicks[turn]++;
    cap = p->shootout_kicks;
    winner = -1;
    if (kicks[0] <= cap && kicks[1] <= cap) {
        int rem_turn = cap - kicks[turn];
        int rem_other = cap - kicks[other];
        if (score[turn] > score[other] + rem_other) winner = turn;
        else if (score[other] > score[turn] + rem_turn) winner = other;
        else if (kicks[0] == cap && kicks[1] == cap && score[0] != score[1])
            winner = score[0] > score[1] ? 0 : 1;
    } else if (kicks[0] == kicks[1] && score[0] != score[1]) {
        winner = score[0] > score[1] ? 0 : 1;
    }
    out->score0 = score[0];
    out->score1 = score[1];
    out->kicks0 = kicks[0];
    out->kicks1 = kicks[1];
    out->winner = winner;
    if (winner >= 0) {
        out->finished = 1;
        out->next_turn = turn;
        out->next_round = round;
        return;
    }
    out->finished = 0;
    out->next_turn = other;
    out->next_round = other == 0 ? round + 1 : round;
}

float gaa_period_seconds(const GaaSportProfile *profile, int half)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float et = p->half_real_seconds * (p->et_match_minutes / p->half_match_minutes);
    return half <= 2 ? p->half_real_seconds : et;
}

int gaa_match_minute(const GaaSportProfile *profile, int half, float clock_seconds)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    float half_s = p->half_real_seconds;
    float et_s = half_s * (p->et_match_minutes / p->half_match_minutes);
    if (half <= 2)
        return (int)(clock_seconds / half_s * p->half_match_minutes) +
               (half == 2 ? (int)p->half_match_minutes : 0);
    return (int)(p->half_match_minutes * 2.0f) +
           (half == 4 ? (int)p->et_match_minutes : 0) +
           (int)(clock_seconds / et_s * p->et_match_minutes);
}

float gaa_sin_bin_real_seconds(const GaaSportProfile *profile)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    return p->sin_bin_match_seconds * p->half_real_seconds /
           (p->half_match_minutes * 60.0f);
}

float gaa_sin_bin_match_seconds(const GaaSportProfile *profile, float real_seconds)
{
    const GaaSportProfile *p = profile_or_gaelic(profile);
    return real_seconds * (p->half_match_minutes * 60.0f) / p->half_real_seconds;
}

int gaa_drive_fixed_step(void *game, const void *home_in, const void *away_in,
                         float frame_dt, float *accumulator, int paused,
                         int *dropped_steps, int *last_dropped, float *dropped_seconds,
                         GaaFixedTickFn tick)
{
    float local_acc = accumulator ? *accumulator : 0.0f;
    SportsStepReport report;
    int steps, i;
    if (!game || !tick) return 0;
    steps = sports_sim_frame(&local_acc, frame_dt, paused, &report);
    if (last_dropped) *last_dropped = report.dropped_steps;
    if (report.dropped_steps > 0) {
        char line[160];
        if (dropped_steps) *dropped_steps += report.dropped_steps;
        if (dropped_seconds) *dropped_seconds += report.dropped_seconds;
        if (sports_sim_overload_line(&report, line, sizeof line) > 0)
            fprintf(stderr, "%s\n", line);
    }
    for (i = 0; i < steps; i++)
        tick(game, home_in, away_in, SPORTS_FIXED_DT);
    if (accumulator) *accumulator = local_acc;
    return steps;
}
