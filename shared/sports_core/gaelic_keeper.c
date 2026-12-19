#include "gaelic_keeper.h"
#include "portable_math.h"

#include <math.h>

static float clampf_gk(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void gaelic_keeper_decide(const SportsGoalTarget *target,
                          const SportsGoalDefenceInput *in,
                          SportsGoalDefenceDecision *out)
{
    float line_x;
    float angle_z;
    float dist_ball;
    SportsGoalCrossing shot;

    if (!out) return;
    out->action = GOAL_DEF_IDLE;
    out->target_x = in ? in->agent_x : 0.0f;
    out->target_z = target ? target->center_z : 0.0f;
    out->dive_dir = 0.0f;
    out->intercept_time = 0.0f;
    out->will_intercept = 0;
    out->shot.valid = 0;
    out->shot.time_to_line = 0.0f;
    out->shot.crossing_z = 0.0f;
    out->shot.crossing_y = 0.0f;
    out->shot.kind = SPORTS_CROSSING_NONE;

    if (!target || !in || !sports_goal_target_valid(target)) return;

    if (in->restart_pending) {
        out->action = GOAL_DEF_RESTART_KICKOUT;
        out->target_x = target->goal_x + target->inward_dir * 20.0f;
        out->target_z = target->center_z;
        return;
    }

    /* Keeper stands 1.4m-2.0m inside the small rectangle tracking the ball angle. */
    line_x = target->goal_x + target->inward_dir * 1.6f;
    dist_ball = am_hypotf(in->ball_x - target->goal_x, in->ball_z - target->center_z); /* #989 portable kernel */
    angle_z = target->center_z + clampf_gk((in->ball_z - target->center_z) * 0.24f,
                                           -(target->goal_half_width - 0.55f),
                                           (target->goal_half_width - 0.55f));
    out->target_x = line_x;
    out->target_z = angle_z;

    shot = sports_predict_goal_crossing(target, in->ball_x, in->ball_y, in->ball_z,
                                        in->ball_vx, in->ball_vy, in->ball_vz,
                                        in->gravity, in->ball_radius, 2.2f);
    out->shot = shot;

    if (in->ball_in_flight && shot.valid &&
        (shot.kind == SPORTS_CROSSING_GOAL || shot.kind == SPORTS_CROSSING_GOAL_POST)) {
        float reflex = clampf_gk(in->reflex, 0.1f, 1.0f);
        float eff_speed = fmaxf(2.5f, in->max_speed) * (0.78f + 0.32f * reflex);
        float reaction_delay = 0.20f - 0.14f * reflex; /* 0.06s..0.186s */
        float avail_time = fmaxf(0.0f, shot.time_to_line - reaction_delay);
        float req_z = clampf_gk(shot.crossing_z,
                                target->center_z - target->goal_half_width,
                                target->center_z + target->goal_half_width);
        float lateral_gap = fabsf(req_z - in->agent_z);
        float reach = fmaxf(0.4f, in->reach) * (0.85f + 0.25f * reflex);
        float max_cover = eff_speed * avail_time + reach;
        float max_h = fmaxf(1.8f, in->vertical_reach);
        float ball_speed = sqrtf(in->ball_vx * in->ball_vx + in->ball_vy * in->ball_vy +
                                 in->ball_vz * in->ball_vz);

        out->target_x = line_x;
        out->target_z = req_z;
        out->intercept_time = shot.time_to_line;
        if (lateral_gap > 0.35f)
            out->dive_dir = req_z > in->agent_z ? 1.0f : -1.0f;

        if (lateral_gap <= max_cover && shot.crossing_y <= max_h) {
            out->will_intercept = 1;
            if (lateral_gap <= reach * 0.45f && ball_speed <= 19.0f && reflex >= 0.65f)
                out->action = GOAL_DEF_CATCH_SAVE;
            else
                out->action = GOAL_DEF_DIVE_SAVE;
        } else {
            out->action = GOAL_DEF_DIVE_SAVE;
        }
        return;
    }

    if (dist_ball <= 35.0f) {
        out->action = GOAL_DEF_SET_STANCE;
    } else {
        out->action = GOAL_DEF_TRACK_ANGLE;
    }
}
