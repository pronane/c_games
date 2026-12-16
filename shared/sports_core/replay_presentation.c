#include "replay_presentation.h"

#include <stddef.h>

static const float RP_SPEEDS[RP_SPEED_COUNT] = { 1.0f, 0.5f, 0.25f };
static const char *RP_SPEED_LABELS[RP_SPEED_COUNT] = { "x1", "x0.5", "x0.25" };

float rp_speed_at(int index)
{
    if (index < 0 || index >= RP_SPEED_COUNT) return RP_SPEEDS[0];
    return RP_SPEEDS[index];
}

int rp_speed_index(float speed)
{
    /* Exact compare on purpose: the speeds are the values in the table, not settings
       that drift, and a replay that silently became x0.49 would be a bug worth
       seeing rather than rounding away. */
    for (int i = 0; i < RP_SPEED_COUNT; ++i)
        if (RP_SPEEDS[i] == speed) return i;
    return 0;
}

void rp_init(RpReplay *r)
{
    if (!r) return;
    r->angle = RP_ANGLE_BEHIND_POSTS;
    r->locked = 0;
    r->angleT = 0.0f;
    r->speed = RP_SPEEDS[1];    /* replay opens at half speed: the point of a replay */
    r->elapsed = 0.0f;
    r->angleCuts = 0;
}

void rp_advance(RpReplay *r, float dt, int autoCut)
{
    if (!r) return;
    if (dt < 0.0f) dt = 0.0f;
    r->elapsed += dt * r->speed;
    r->angleT += dt;
    /* Behind an operator's choice the automatic cut stands down rather than fighting
       for the camera, and its timer does not creep up on the angle they picked. */
    if (!r->locked && autoCut && r->angleT >= RP_ANGLE_SECONDS) {
        r->angle = (r->angle + 1) % RP_ANGLE_COUNT;
        r->angleT = 0.0f;
        r->angleCuts++;
    }
}

void rp_cycle_speed(RpReplay *r)
{
    if (!r) return;
    int next = (rp_speed_index(r->speed) + 1) % RP_SPEED_COUNT;
    r->speed = RP_SPEEDS[next];
}

void rp_next_angle(RpReplay *r)
{
    if (!r) return;
    r->angle = (r->angle + 1) % RP_ANGLE_COUNT;
    r->locked = 1;
    r->angleT = 0.0f;
    r->angleCuts++;
}

void rp_release_angle(RpReplay *r)
{
    if (!r) return;
    r->locked = 0;
    r->angleT = 0.0f;
}

const char *rp_angle_name(int angle)
{
    switch (angle) {
    case RP_ANGLE_BEHIND_POSTS: return "behind-posts";
    case RP_ANGLE_TOUCHLINE:    return "touchline";
    case RP_ANGLE_HIGH_WIDE:    return "high-wide";
    default:                    return "?";
    }
}

const char *rp_speed_label(float speed)
{
    int index = rp_speed_index(speed);
    return RP_SPEED_LABELS[index];
}
