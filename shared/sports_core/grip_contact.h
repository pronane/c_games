#ifndef GRIP_CONTACT_H
#define GRIP_CONTACT_H
/*
 * Presentation-only grip contact (#829).
 *
 * Catch, hold and carry poses were drawing the ball at a wrist midpoint or on
 * the hand bone, so finger joints (and, on the hurler, the whole hand) sat
 * inside the leather. This seats the ball on the palm using the ball radius
 * and clamps finger curl so a joint cannot pass through the sphere.
 *
 * Nothing here is read by the rules or the fixed-step hash. Callers pass
 * model-space positions. `joints` is tightly packed xyz, three joints per
 * finger (base, middle, tip) when a curl clamp is applied.
 */
#include <math.h>

#define GRIP_CONTACT_TOLERANCE_M 0.004f
#define GRIP_CONTACT_MAX_CURL_SCALE 1.45f

static float grip_contact_length(float x, float y, float z)
{
    return sqrtf(x * x + y * y + z * z);
}

/* Minimum distance from the ball centre to a joint. Negative when unusable. */
static float grip_contact_min_distance(const float ball[3], const float *xyz, int n)
{
    float best = 1.0e9f;
    int i;
    if (!ball || !xyz || n <= 0) return -1.0f;
    for (i = 0; i < n; i++) {
        float d = grip_contact_length(xyz[i * 3] - ball[0], xyz[i * 3 + 1] - ball[1],
                                      xyz[i * 3 + 2] - ball[2]);
        if (d < best) best = d;
    }
    return best;
}

/*
 * Move `ball` so every joint is at least radius+clearance from the centre.
 * The palm stays on the outside of the sphere along `normal` (out of the palm,
 * away from the chest). When `keep_seed` is set and `ball` is already in front
 * of the palm and clear of every joint, it is left where the caller put it
 * (the cradle centre). Returns the minimum joint distance after the solve.
 */
static float grip_contact_place_ball(float ball[3], float radius, float clearance,
                                     const float palm[3], const float normal[3],
                                     const float *joints, int n, int keep_seed)
{
    float min_r, nx, ny, nz, nlen;
    float bx, by, bz;
    int iter;
    if (!ball || !palm || !(radius > 0.0f) || !isfinite(radius)) return -1.0f;
    if (!(clearance >= 0.0f) || !isfinite(clearance)) clearance = 0.0f;
    min_r = radius + clearance;
    /* A ball that already clears every joint stays put. Moving it toward the
     * palm normal would drive it into a hand that is already wrapped around it. */
    if (keep_seed && joints && n > 0) {
        float already = grip_contact_min_distance(ball, joints, n);
        if (already >= min_r - 1.0e-4f) return already;
    }
    nx = normal ? normal[0] : 0.0f;
    ny = normal ? normal[1] : 0.0f;
    nz = normal ? normal[2] : 1.0f;
    nlen = grip_contact_length(nx, ny, nz);
    if (nlen < 1.0e-5f) { nx = 0.0f; ny = 0.0f; nz = 1.0f; nlen = 1.0f; }
    nx /= nlen; ny /= nlen; nz /= nlen;
    bx = palm[0] + nx * min_r;
    by = palm[1] + ny * min_r;
    bz = palm[2] + nz * min_r;
    if (keep_seed && isfinite(ball[0]) && isfinite(ball[1]) && isfinite(ball[2])) {
        float along = (ball[0] - palm[0]) * nx + (ball[1] - palm[1]) * ny + (ball[2] - palm[2]) * nz;
        if (along >= min_r - 1.0e-4f) { bx = ball[0]; by = ball[1]; bz = ball[2]; }
    }
    for (iter = 0; iter < 8; iter++) {
        float best = 1.0e9f;
        float jx = bx, jy = by, jz = bz;
        int i, have = 0;
        for (i = 0; joints && i < n; i++) {
            float d = grip_contact_length(joints[i * 3] - bx, joints[i * 3 + 1] - by,
                                          joints[i * 3 + 2] - bz);
            if (d < best) { best = d; jx = joints[i * 3]; jy = joints[i * 3 + 1]; jz = joints[i * 3 + 2]; have = 1; }
        }
        if (!have || best >= min_r - 1.0e-5f) break;
        {
            float dx = bx - jx, dy = by - jy, dz = bz - jz;
            float len = grip_contact_length(dx, dy, dz);
            float push = min_r - best + 0.001f;
            if (len < 1.0e-5f) { dx = nx; dy = ny; dz = nz; len = 1.0f; }
            bx += dx / len * push;
            by += dy / len * push;
            bz += dz / len * push;
        }
        {
            float dx = bx - palm[0], dy = by - palm[1], dz = bz - palm[2];
            float len = grip_contact_length(dx, dy, dz);
            if (len < min_r) {
                if (len < 1.0e-5f) { dx = nx; dy = ny; dz = nz; len = 1.0f; }
                bx = palm[0] + dx / len * min_r;
                by = palm[1] + dy / len * min_r;
                bz = palm[2] + dz / len * min_r;
            }
        }
    }
    ball[0] = bx; ball[1] = by; ball[2] = bz;
    if (!joints || n <= 0) return min_r;
    return grip_contact_min_distance(ball, joints, n);
}

/*
 * Open a finger that has curled through the ball. Each chain is three joints.
 * A joint inside radius+clearance is moved out to the sphere. The chain is
 * then rebuilt from the base so a segment cannot stretch by more than
 * `max_scale`. Clearance wins over that cap: a joint that would re-enter the
 * sphere stays on it. Returns the minimum distance after the clamp.
 */
static float grip_contact_clamp_curl(const float ball[3], float radius, float clearance,
                                     float *joints, int n_fingers, float max_scale)
{
    float min_r;
    int f;
    if (!ball || !joints || n_fingers <= 0 || !(radius > 0.0f)) return -1.0f;
    if (!(clearance >= 0.0f) || !isfinite(clearance)) clearance = 0.0f;
    if (!(max_scale >= 1.0f) || !isfinite(max_scale)) max_scale = GRIP_CONTACT_MAX_CURL_SCALE;
    min_r = radius + clearance;
    for (f = 0; f < n_fingers; f++) {
        float *j0 = joints + f * 9;
        float *j1 = j0 + 3;
        float *j2 = j0 + 6;
        float len01, len12;
        int k;
        len01 = grip_contact_length(j1[0] - j0[0], j1[1] - j0[1], j1[2] - j0[2]);
        len12 = grip_contact_length(j2[0] - j1[0], j2[1] - j1[1], j2[2] - j1[2]);
        for (k = 0; k < 3; k++) {
            float *j = j0 + k * 3;
            float dx = j[0] - ball[0], dy = j[1] - ball[1], dz = j[2] - ball[2];
            float d = grip_contact_length(dx, dy, dz);
            if (d < min_r) {
                if (d < 1.0e-5f) { dx = 0.0f; dy = 1.0f; dz = 0.0f; d = 1.0f; }
                j[0] = ball[0] + dx / d * min_r;
                j[1] = ball[1] + dy / d * min_r;
                j[2] = ball[2] + dz / d * min_r;
            }
        }
        /* Rebuild middle, then tip, capping stretch. If the cap would push the
         * joint back through the leather, leave it on the sphere. */
        {
            float dx = j1[0] - j0[0], dy = j1[1] - j0[1], dz = j1[2] - j0[2];
            float d = grip_contact_length(dx, dy, dz);
            float cap = len01 * max_scale;
            if (len01 > 1.0e-5f && d > cap && cap > 1.0e-5f) {
                float sx = j0[0] + dx / d * cap, sy = j0[1] + dy / d * cap, sz = j0[2] + dz / d * cap;
                float sd = grip_contact_length(sx - ball[0], sy - ball[1], sz - ball[2]);
                if (sd >= min_r - 1.0e-4f) { j1[0] = sx; j1[1] = sy; j1[2] = sz; }
            }
        }
        {
            float dx = j2[0] - j1[0], dy = j2[1] - j1[1], dz = j2[2] - j1[2];
            float d = grip_contact_length(dx, dy, dz);
            float cap = len12 * max_scale;
            if (len12 > 1.0e-5f && d > cap && cap > 1.0e-5f) {
                float sx = j1[0] + dx / d * cap, sy = j1[1] + dy / d * cap, sz = j1[2] + dz / d * cap;
                float sd = grip_contact_length(sx - ball[0], sy - ball[1], sz - ball[2]);
                if (sd >= min_r - 1.0e-4f) { j2[0] = sx; j2[1] = sy; j2[2] = sz; }
            }
        }
    }
    return grip_contact_min_distance(ball, joints, n_fingers * 3);
}

/* Open any finger that has curled through the leather, then push the ball
 * only if a joint is still inside. A clear hold keeps its centre. */
static float grip_contact_solve(float ball[3], float radius, float clearance,
                                const float palm[3], const float normal[3],
                                float *joints, int n_fingers, int keep_seed)
{
    if (!ball || n_fingers < 0) return -1.0f;
    if (n_fingers > 0 && joints)
        grip_contact_clamp_curl(ball, radius, clearance, joints, n_fingers, GRIP_CONTACT_MAX_CURL_SCALE);
    return grip_contact_place_ball(ball, radius, clearance, palm, normal,
                                   joints, n_fingers * 3, keep_seed);
}
#endif
