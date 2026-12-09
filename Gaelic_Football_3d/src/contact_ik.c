#include "contact_ik.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void rotate_y(const float v[3], float angle, float out[3])
{
    float c = cosf(angle), s = sinf(angle);
    out[0] = v[0] * c + v[2] * s;
    out[1] = v[1];
    out[2] = -v[0] * s + v[2] * c;
}

int ga_contact_ik_enabled_from(const char *value)
{
    if (!value || !*value) return 1;
    return strcmp(value, "1") != 0 && strcmp(value, "on") != 0 && strcmp(value, "true") != 0;
}

int ga_contact_ik_enabled(void)
{
    const char *value = getenv("GF_NO_CONTACT_IK");
    return ga_contact_ik_enabled_from(value);
}

void ga_contact_ik_target(const float foot[3], const float offset_world[3], float yaw, float out[3])
{
    float back[3], local[3];
    if (!foot || !offset_world || !out) return;
    rotate_y(offset_world, -yaw, local);       /* world offset expressed in model space */
    back[0] = -local[0]; back[1] = 0.0f; back[2] = -local[2];
    out[0] = foot[0] + back[0];
    out[1] = foot[1];
    out[2] = foot[2] + back[2];
}

float ga_contact_ik_drift(const float foot_before[3], const float foot_after[3],
                          const float offset_world[3], float yaw)
{
    float before[3], after[3], dx, dz;
    if (!foot_before || !foot_after || !offset_world) return -1.0f;
    rotate_y(foot_before, yaw, before);
    rotate_y(foot_after, yaw, after);
    dx = after[0] + offset_world[0] - before[0];
    dz = after[2] + offset_world[2] - before[2];
    return sqrtf(dx * dx + dz * dz);
}

float ga_contact_ik_weight(float foot_height)
{
    float t;
    if (!isfinite(foot_height)) return 0.0f;
    if (foot_height <= 0.125f) return 1.0f;
    if (foot_height >= 0.185f) return 0.0f;
    t = (0.185f - foot_height) / 0.06f;
    return t * t * (3.0f - 2.0f * t);
}
