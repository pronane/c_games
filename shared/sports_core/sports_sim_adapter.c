#include "sports_sim_adapter.h"

#include <math.h>

int sports_sim_fixed_steps(float *accumulator, float dt, float fixed_dt, int max_steps)
{
    int steps = 0;
    if (!accumulator || dt <= 0.0f || fixed_dt <= 0.0f || max_steps <= 0) return 0;
    *accumulator += dt;
    while (*accumulator + 1e-6f >= fixed_dt && steps < max_steps) {
        *accumulator -= fixed_dt;
        if (*accumulator < 0.0f) *accumulator = 0.0f;
        steps++;
    }
    return steps;
}

void sports_sim_step_ball_flight(float dt, float gravity, float ground_y,
                                 float *x, float *y, float *z,
                                 float *vx, float *vy, float *vz,
                                 float *curve, int *in_flight)
{
    float prev_x, prev_z, prev_vx, prev_vz, next_y;
    if (dt <= 1e-6f || !x || !y || !z || !vx || !vy || !vz || !in_flight) return;

    prev_x = *x;
    prev_z = *z;
    prev_vx = *vx;
    prev_vz = *vz;

    if (*in_flight && curve && fabsf(*curve) > 0.001f) {
        float hs = sqrtf((*vx) * (*vx) + (*vz) * (*vz));
        if (hs > 0.001f) {
            float accel = (*curve) * 6.0f;
            *vx += -prev_vz / hs * accel * dt;
            *vz += prev_vx / hs * accel * dt;
            *curve *= fmaxf(0.0f, 1.0f - 0.35f * dt);
        }
    }

    *x += (prev_vx + *vx) * 0.5f * dt;
    *z += (prev_vz + *vz) * 0.5f * dt;

    if (*in_flight) {
        next_y = *y + (*vy) * dt - 0.5f * gravity * dt * dt;
        if (next_y <= ground_y) {
            float disc = (*vy) * (*vy) + 2.0f * gravity * fmaxf(*y - ground_y, 0.0f);
            float t_land = ((*vy) + sqrtf(disc)) / gravity;
            float roll_t, drag, roll_factor, ax, az;
            if (t_land < 0.0f) t_land = 0.0f;
            if (t_land > dt) t_land = dt;
            roll_t = dt - t_land;
            drag = fmaxf(0.0f, 1.0f - 1.8f * roll_t);
            roll_factor = roll_t * (1.0f + drag) * 0.5f;
            ax = (*vx - prev_vx) / dt;
            az = (*vz - prev_vz) / dt;
            *x = prev_x + prev_vx * t_land + 0.5f * ax * t_land * t_land + (*vx) * roll_factor;
            *z = prev_z + prev_vz * t_land + 0.5f * az * t_land * t_land + (*vz) * roll_factor;
            *vx *= drag;
            *vz *= drag;
            *y = ground_y;
            *vy = 0.0f;
            *in_flight = 0;
            if (curve) *curve = 0.0f;
        } else {
            *y = next_y;
            *vy -= gravity * dt;
        }
    } else {
        float drag = fmaxf(0.0f, 1.0f - 1.8f * dt);
        *vx *= drag;
        *vz *= drag;
    }
}
