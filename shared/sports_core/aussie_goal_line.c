#include "aussie_goal_line.h"
#include "portable_math.h"

#include <math.h>

static float clampf_ag(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void aussie_goal_line_decide(const SportsGoalTarget *target,
                             const SportsGoalDefenceInput *in,
                             SportsGoalDefenceDecision *out)
{
    SportsGoalCrossing shot;
    float guard_x;
    float guard_z;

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
        /* 9m goal square kick-in: position near top of goal square */
        out->action = GOAL_DEF_RESTART_KICKIN;
        out->target_x = target->goal_x + target->inward_dir * fminf(target->square_depth - 1.0f, 8.0f);
        out->target_z = target->center_z;
        return;
    }

    guard_x = target->goal_x + target->inward_dir * 2.2f;
    guard_z = clampf_ag(in->ball_z * 0.35f,
                        target->center_z - target->goal_half_width,
                        target->center_z + target->goal_half_width);
    out->target_x = guard_x;
    out->target_z = guard_z;

    shot = sports_predict_goal_crossing(target, in->ball_x, in->ball_y, in->ball_z,
                                        in->ball_vx, in->ball_vy, in->ball_vz,
                                        in->gravity, in->ball_radius, 2.5f);
    out->shot = shot;

    if (in->ball_in_flight && shot.valid &&
        (shot.kind == SPORTS_CROSSING_GOAL || shot.kind == SPORTS_CROSSING_GOAL_POST)) {
        float reflex = clampf_ag(in->reflex, 0.1f, 1.0f);
        float eff_speed = fmaxf(3.0f, in->max_speed) * (0.82f + 0.25f * reflex);
        float reaction_delay = 0.18f - 0.10f * reflex;
        float avail_time = fmaxf(0.0f, shot.time_to_line - reaction_delay);
        float req_z = clampf_ag(shot.crossing_z,
                                target->center_z - target->goal_half_width,
                                target->center_z + target->goal_half_width);
        float dist_to_spot = am_hypotf(target->goal_x + target->inward_dir * 0.6f - in->agent_x,
                                    req_z - in->agent_z);
        float max_cover = eff_speed * avail_time + fmaxf(0.35f, in->reach);
        float spoil_h = fmaxf(2.4f, in->vertical_reach);

        out->target_x = target->goal_x + target->inward_dir * 0.6f;
        out->target_z = req_z;
        out->intercept_time = shot.time_to_line;

        if (dist_to_spot <= max_cover && shot.crossing_y <= spoil_h) {
            out->will_intercept = 1;
            /* Under immediate pressure near the square, rush a behind; otherwise spoil back into play / over line */
            if (in->under_pressure && fabsf(in->ball_x - target->goal_x) <= target->square_depth)
                out->action = GOAL_DEF_RUSH_BEHIND;
            else
                out->action = GOAL_DEF_SPOIL_TOUCH;
        } else {
            out->action = GOAL_DEF_TRACK_ANGLE;
        }
        return;
    }

    out->action = GOAL_DEF_TRACK_ANGLE;
}
