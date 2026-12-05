#include "goal_defence.h"

#include <math.h>

static float clampf_sc(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

SportsGoalTarget sports_goal_target_gaelic(float goal_x, float inward_dir, float center_z,
                                           float goal_width, float crossbar_height,
                                           float post_radius)
{
    SportsGoalTarget t;
    t.sport = SPORTS_ID_GAELIC_FOOTBALL;
    t.goal_x = goal_x;
    t.inward_dir = inward_dir >= 0.0f ? 1.0f : -1.0f;
    t.center_z = center_z;
    t.goal_half_width = goal_width * 0.5f;
    t.behind_half_width = 0.0f;
    t.crossbar_height = crossbar_height;
    t.goal_post_height = 7.0f;
    t.behind_post_height = 0.0f;
    t.post_radius = post_radius;
    t.square_depth = 4.5f;
    return t;
}

SportsGoalTarget sports_goal_target_aussie(float goal_x, float inward_dir, float center_z,
                                           float goal_post_half, float behind_post_half,
                                           float goal_post_height, float behind_post_height,
                                           float post_radius, float square_depth)
{
    SportsGoalTarget t;
    t.sport = SPORTS_ID_AUSSIE_RULES;
    t.goal_x = goal_x;
    t.inward_dir = inward_dir >= 0.0f ? 1.0f : -1.0f;
    t.center_z = center_z;
    t.goal_half_width = goal_post_half;
    t.behind_half_width = behind_post_half;
    t.crossbar_height = 0.0f;
    t.goal_post_height = goal_post_height;
    t.behind_post_height = behind_post_height;
    t.post_radius = post_radius;
    t.square_depth = square_depth;
    return t;
}

int sports_goal_target_valid(const SportsGoalTarget *t)
{
    if (!t) return 0;
    if (t->goal_half_width <= 0.0f || t->post_radius < 0.0f || t->goal_post_height <= 0.0f)
        return 0;
    if (t->sport == SPORTS_ID_AUSSIE_RULES) {
        if (t->crossbar_height != 0.0f) return 0;
        if (t->behind_half_width <= t->goal_half_width) return 0;
        if (t->behind_post_height <= 0.0f) return 0;
    } else {
        if (t->crossbar_height <= 0.0f) return 0;
        if (t->behind_half_width != 0.0f) return 0;
    }
    return 1;
}

SportsCrossingKind sports_classify_goal_crossing(const SportsGoalTarget *t,
                                                 float crossing_z, float crossing_y,
                                                 float ball_radius)
{
    float az;
    float pad;
    if (!sports_goal_target_valid(t)) return SPORTS_CROSSING_NONE;
    az = fabsf(crossing_z - t->center_z);
    pad = t->post_radius + ball_radius;

    if (t->sport == SPORTS_ID_AUSSIE_RULES) {
        if (fabsf(az - t->goal_half_width) <= pad && crossing_y <= t->goal_post_height + ball_radius)
            return SPORTS_CROSSING_GOAL_POST;
        if (fabsf(az - t->behind_half_width) <= pad && crossing_y <= t->behind_post_height + ball_radius)
            return SPORTS_CROSSING_BEHIND_POST;
        if (az < t->goal_half_width) return SPORTS_CROSSING_GOAL;
        if (az < t->behind_half_width) return SPORTS_CROSSING_BEHIND;
        return SPORTS_CROSSING_WIDE;
    }

    if (fabsf(az - t->goal_half_width) <= pad && crossing_y <= t->goal_post_height + ball_radius)
        return SPORTS_CROSSING_GOAL_POST;
    if (az <= t->goal_half_width) {
        if (fabsf(crossing_y - t->crossbar_height) <= pad)
            return SPORTS_CROSSING_GOAL_POST;
        return crossing_y <= t->crossbar_height ? SPORTS_CROSSING_GOAL : SPORTS_CROSSING_OVER_BAR;
    }
    return SPORTS_CROSSING_WIDE;
}

SportsGoalCrossing sports_predict_goal_crossing(const SportsGoalTarget *t,
                                                float ball_x, float ball_y, float ball_z,
                                                float vx, float vy, float vz,
                                                float gravity, float ball_radius,
                                                float max_lookahead)
{
    SportsGoalCrossing c;
    float toward_goal_vx;
    float dist_to_line;
    float time_hit;
    float g;
    c.valid = 0;
    c.time_to_line = 0.0f;
    c.crossing_z = ball_z;
    c.crossing_y = ball_y;
    c.kind = SPORTS_CROSSING_NONE;
    if (!sports_goal_target_valid(t) || max_lookahead <= 0.0f) return c;

    /* Ball is moving toward the goal line when velocity opposes inward_dir. */
    toward_goal_vx = -vx * t->inward_dir;
    dist_to_line = (ball_x - t->goal_x) * t->inward_dir;
    if (toward_goal_vx <= 0.25f || dist_to_line < 0.0f) return c;

    time_hit = dist_to_line / toward_goal_vx;
    if (time_hit > max_lookahead) return c;

    g = gravity > 0.0f ? gravity : 9.8f;
    c.valid = 1;
    c.time_to_line = time_hit;
    c.crossing_z = ball_z + vz * time_hit;
    c.crossing_y = ball_y + vy * time_hit - 0.5f * g * time_hit * time_hit;
    if (c.crossing_y < ball_radius) c.crossing_y = ball_radius;
    c.kind = sports_classify_goal_crossing(t, c.crossing_z, c.crossing_y, ball_radius);
    return c;
}

static int segment_crossed_goal_x(float prev_x, float cur_x, float goal_x, float *frac)
{
    float dx = cur_x - prev_x;
    if (fabsf(dx) < 1e-6f) {
        if (fabsf(cur_x - goal_x) < 0.25f) {
            *frac = 1.0f;
            return 1;
        }
        return 0;
    }
    *frac = (goal_x - prev_x) / dx;
    return *frac >= -0.05f && *frac <= 1.05f;
}

SportsPostHitKind sports_collide_goal_target(const SportsGoalTarget *t,
                                             float prev_x, float prev_y, float prev_z,
                                             float *ball_x, float *ball_y, float *ball_z,
                                             float *vx, float *vy, float *vz,
                                             float ball_radius, float restitution)
{
    float frac = 0.0f;
    float hit_z, hit_y, r;
    float posts[4];
    int n_posts = 0;
    int i;
    if (!sports_goal_target_valid(t) || !ball_x || !ball_y || !ball_z || !vx || !vy || !vz)
        return SPORTS_POST_NONE;
    if (!segment_crossed_goal_x(prev_x, *ball_x, t->goal_x, &frac))
        return SPORTS_POST_NONE;

    frac = clampf_sc(frac, 0.0f, 1.0f);
    hit_z = prev_z + (*ball_z - prev_z) * frac;
    hit_y = prev_y + (*ball_y - prev_y) * frac;
    r = t->post_radius + ball_radius;

    posts[0] = t->center_z - t->goal_half_width;
    posts[1] = t->center_z + t->goal_half_width;
    n_posts = 2;
    if (t->sport == SPORTS_ID_AUSSIE_RULES) {
        posts[2] = t->center_z - t->behind_half_width;
        posts[3] = t->center_z + t->behind_half_width;
        n_posts = 4;
    }

    for (i = 0; i < n_posts; i++) {
        float max_h = i < 2 ? t->goal_post_height : t->behind_post_height;
        float dz = hit_z - posts[i];
        if (fabsf(dz) <= r && hit_y >= 0.0f && hit_y <= max_h + ball_radius) {
            float push_z = dz >= 0.0f ? 1.0f : -1.0f;
            float e = clampf_sc(restitution, 0.1f, 0.95f);
            *ball_x = t->goal_x + t->inward_dir * (r + 0.05f);
            *ball_z = posts[i] + push_z * (r + 0.03f);
            *ball_y = hit_y;
            *vx = t->inward_dir * fmaxf(2.5f, fabsf(*vx) * e);
            *vz = *vz * 0.5f + push_z * 2.2f;
            return i < 2 ? SPORTS_POST_GOAL_UPRIGHT : SPORTS_POST_BEHIND_UPRIGHT;
        }
    }

    if (t->crossbar_height > 0.0f &&
        fabsf(hit_z - t->center_z) <= t->goal_half_width + r &&
        fabsf(hit_y - t->crossbar_height) <= r) {
        float dy = hit_y - t->crossbar_height;
        float push_y = dy >= 0.0f ? 1.0f : -1.0f;
        float e = clampf_sc(restitution, 0.1f, 0.95f);
        *ball_x = t->goal_x + t->inward_dir * (r + 0.05f);
        *ball_y = t->crossbar_height + push_y * (r + 0.03f);
        *ball_z = hit_z;
        *vx = t->inward_dir * fmaxf(2.5f, fabsf(*vx) * e);
        *vy = push_y * fmaxf(2.0f, fabsf(*vy) * e);
        return SPORTS_POST_CROSSBAR;
    }

    return SPORTS_POST_NONE;
}
