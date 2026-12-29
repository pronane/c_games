/* run_gait.h - speed-driven running legs for any sport's biped (#1045). Header only, pure C99.
 *
 * Motion-captured run cycles only fit the speed they were captured at. Playing one faster blurs the
 * legs, stretching its stride makes lunges, and either way the feet skate. Here the leg timing comes
 * from the speed instead: how many steps a second, how long a foot stays down, how high the heel
 * recovers. While a foot is down it moves back exactly as fast as the body moves forward, so it does
 * not slide. The caller turns the ankle targets into a pose with two-bone IK and keeps its own clip
 * for the arms and trunk. Presentation only: nothing here feeds a simulation.
 *
 * Lengths are fractions of the leg (hip to ankle, straight), so any rig size works.
 * Phase 0..1 is one full cycle (two steps); the left foot lands at 0, the right at 0.5.
 */
#ifndef ARENA_RUN_GAIT_H
#define ARENA_RUN_GAIT_H

#include <math.h>

typedef struct ArenaGaitParams {
    float cadence;      /* full cycles per second */
    float duty;         /* share of the cycle each foot is on the ground */
    float ahead, behind;/* landing and push-off distance from the hip, leg lengths */
    float hip;          /* mean hip height above the ankle's resting height, leg lengths */
    float bob;          /* rise and fall of the hips, leg lengths, each way */
    float drive;        /* 0 walk/jog .. 1 sprint: how fully the heel recovers and the knee drives */
    float lean;         /* forward trunk lean, radians */
} ArenaGaitParams;

typedef struct ArenaGaitFoot {
    float along;        /* ankle ahead (+) or behind (-) of the hip, leg lengths */
    float up;           /* ankle above its resting height, leg lengths */
    float pitch;        /* toes down (+) / up (-), radians */
    int down;           /* 1 while the foot carries weight */
} ArenaGaitFoot;

static inline float arena_gait_curve(const float (*key)[2], int n, float x)
{
    int i;
    if (x <= key[0][0]) return key[0][1];
    for (i = 1; i < n; i++)
        if (x <= key[i][0]) {
            float u = (x - key[i - 1][0]) / (key[i][0] - key[i - 1][0]);
            return key[i - 1][1] + (key[i][1] - key[i - 1][1]) * u;
        }
    return key[n - 1][1];
}

/* Typical field-sport values: about 2.6 steps/s at a jog, 3.0 cruising, 3.9 flat out. */
static inline ArenaGaitParams arena_gait_params(float speed, float leg_m)
{
    static const float cadence[][2] = { {0.6f, 0.75f}, {1.5f, 1.05f}, {3.0f, 1.30f}, {5.0f, 1.50f}, {7.0f, 1.76f}, {9.0f, 2.10f} };
    /* ground covered while one foot is down, leg lengths: what a leg can reach without a lunge */
    static const float travel[][2]  = { {0.6f, 0.60f}, {1.5f, 0.84f}, {3.0f, 0.86f}, {5.0f, 0.87f}, {9.0f, 0.88f} };
    static const float hip[][2]     = { {0.6f, 0.965f}, {1.5f, 0.922f}, {3.0f, 0.905f}, {5.0f, 0.895f}, {9.0f, 0.890f} };
    static const float bob[][2]     = { {0.6f, 0.008f}, {1.5f, 0.018f}, {3.0f, 0.036f}, {5.0f, 0.036f}, {9.0f, 0.026f} };
    ArenaGaitParams g;
    float ground;
    if (speed < 0.3f) speed = 0.3f;
    if (leg_m < 0.05f) leg_m = 0.05f;
    g.cadence = arena_gait_curve(cadence, 6, speed);
    ground = arena_gait_curve(travel, 5, speed);
    g.duty = ground * leg_m * g.cadence / speed;        /* down for exactly that long at this speed */
    if (g.duty > 0.62f) { g.duty = 0.62f; ground = speed * g.duty / g.cadence / leg_m; }
    g.ahead = ground * 0.38f;
    g.behind = ground * 0.62f;
    g.hip = arena_gait_curve(hip, 5, speed);
    g.bob = arena_gait_curve(bob, 5, speed);
    g.drive = (speed - 1.8f) / 5.7f;
    if (g.drive < 0.0f) g.drive = 0.0f;
    if (g.drive > 1.0f) g.drive = 1.0f;
    g.lean = 0.035f + 0.125f * g.drive;
    return g;
}

static inline float arena_gait_wrap(float phase)
{
    phase -= floorf(phase);
    return phase >= 1.0f ? 0.0f : phase;
}

/* Smooth curve through evenly weighted keys (Catmull-Rom on uneven knots, clamped ends). */
static inline float arena_gait_spline(const float *x, const float *y, float m0, float m1, int n, float t)
{
    int i = 1;
    float h, u, a, b, u2, u3;
    if (t <= x[0]) return y[0];
    if (t >= x[n - 1]) return y[n - 1];
    while (i < n - 1 && t > x[i]) i++;
    h = x[i] - x[i - 1];
    u = (t - x[i - 1]) / h;
    a = i == 1 ? m0 : (y[i] - y[i - 2]) / (x[i] - x[i - 2]);
    b = i == n - 1 ? m1 : (y[i + 1] - y[i - 1]) / (x[i + 1] - x[i - 1]);
    u2 = u * u;
    u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * y[i - 1] + (u3 - 2 * u2 + u) * h * a +
           (-2 * u3 + 3 * u2) * y[i] + (u3 - u2) * h * b;
}

/* Where one ankle is. `phase` is that foot's own phase: 0 when it lands. */
static inline ArenaGaitFoot arena_gait_foot(const ArenaGaitParams *g, float phase)
{
    ArenaGaitFoot f;
    float d = g->drive;
    phase = arena_gait_wrap(phase);
    if (phase < g->duty) {
        float u = phase / g->duty;                       /* on the ground: straight back, constant speed */
        float roll = u > 0.55f ? (u - 0.55f) / 0.45f : 0.0f;
        roll = roll * roll * (3.0f - 2.0f * roll);
        f.along = g->ahead - (g->ahead + g->behind) * u;
        f.up = roll * 0.092f;                            /* the heel peels, the toe stays */
        f.pitch = roll * (0.75f + 0.20f * d);
        f.down = 1;
    } else {
        /* heel up behind, knee through, shin reaches, then back a little before it lands */
        float u = (phase - g->duty) / (1.0f - g->duty);
        float swing = (1.0f - g->duty) / g->duty * (g->ahead + g->behind);  /* ground speed per unit u */
        float t[6] = { 0.0f, 0.20f, 0.42f, 0.62f, 0.84f, 1.0f };
        float z[6], y[6], p[6];
        z[0] = -g->behind;
        z[1] = -g->behind - 0.05f - 0.10f * d;
        z[2] = -0.24f - 0.10f * d;
        z[3] = 0.09f + 0.05f * d;
        z[4] = g->ahead + 0.06f + 0.07f * d;
        z[5] = g->ahead;
        y[0] = 0.092f;
        y[1] = 0.21f + 0.20f * d;
        y[2] = 0.20f + 0.40f * d;
        y[3] = 0.14f + 0.31f * d;
        y[4] = 0.055f + 0.10f * d;
        y[5] = 0.0f;
        p[0] = 0.75f + 0.20f * d; p[1] = 0.85f + 0.35f * d; p[2] = 0.60f + 0.50f * d;
        p[3] = 0.15f + 0.15f * d; p[4] = -0.18f; p[5] = -0.04f;
        f.along = arena_gait_spline(t, z, -swing * 0.6f, -swing * 0.75f, 6, u);
        f.up = arena_gait_spline(t, y, 0.8f, -0.25f, 6, u);
        f.pitch = arena_gait_spline(t, p, 1.0f, 0.0f, 6, u);
        if (f.up < 0.0f) f.up = 0.0f;
        f.down = 0;
    }
    return f;
}

/* The same foot with a loose ankle. In the air behind him the toe points back, further down than square to the shin,
 * and comes up again as the knee comes through. `shin` is how far the shin is laid back from upright (radians, heel up
 * behind him positive), `room` the ankle's height above the grass over the length of the foot in front of it, so the
 * toe never goes under. Returns the pitch to draw; on the ground it is the foot's own. */
#define ARENA_GAIT_LOOSE 0.45f
static inline float arena_gait_loose_pitch(const ArenaGaitParams *g, float phase, float shin, float room)
{
    ArenaGaitFoot f = arena_gait_foot(g, phase);
    float u, in, out, want, most;
    if (f.down) return f.pitch;
    u = (arena_gait_wrap(phase) - g->duty) / (1.0f - g->duty);
    in = u / 0.16f; out = (u - 0.40f) / 0.32f;
    in = in > 1.0f ? 1.0f : in;
    out = out < 0.0f ? 0.0f : out > 1.0f ? 1.0f : out;
    in = in * in * (3.0f - 2.0f * in) * (1.0f - out * out * (3.0f - 2.0f * out));
    want = shin + ARENA_GAIT_LOOSE;
    if (want > 2.2f) want = 2.2f;
    most = room < 0.0f ? 0.0f : room < 1.0f ? asinf(room) : 2.2f;
    if (want > most) want = most;
    return want > f.pitch ? f.pitch + (want - f.pitch) * in : f.pitch;
}

/* A boot that is down stays where it came down, whatever the body over it does: turning, braking, a knock. Give it where the
 * pose has the ankle in the world and which way the body faces, every frame; it returns how far to move the ankle (dx, dz)
 * and turn the foot. Past `most` metres it drags rather than stretch the leg, and once it is up it eases back to the
 * stride. Zero the struct to start. */
#define ARENA_GRIP_TURN 0.60f
typedef struct ArenaFootGrip { float x, z, yaw, dx, dz, turn; int on; } ArenaFootGrip;
static inline float arena_grip_near(float a)
{
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
static inline void arena_foot_grip(ArenaFootGrip *f, int down, float x, float z, float yaw, float most, float dt)
{
    float d, k;
    if (!down) {
        k = expf(-dt / 0.05f);
        f->on = 0;
        f->dx *= k; f->dz *= k; f->turn *= k;
        return;
    }
    if (!f->on) {                       /* where it is drawn as it lands, what is left of the last step and all */
        f->on = 1;
        f->x = x + f->dx; f->z = z + f->dz; f->yaw = yaw + f->turn;
    }
    f->dx = f->x - x; f->dz = f->z - z;
    d = sqrtf(f->dx * f->dx + f->dz * f->dz);
    if (d > 1.0f) { f->dx = f->dz = f->turn = 0.0f; f->x = x; f->z = z; f->yaw = yaw; return; }       /* he has been put somewhere else */
    if (d > most) { f->dx *= most / d; f->dz *= most / d; f->x = x + f->dx; f->z = z + f->dz; }
    f->turn = arena_grip_near(f->yaw - yaw);
    if (f->turn > ARENA_GRIP_TURN) f->turn = ARENA_GRIP_TURN;
    if (f->turn < -ARENA_GRIP_TURN) f->turn = -ARENA_GRIP_TURN;
    f->yaw = yaw + f->turn;
}

/* Standing, or all but: he turns and shifts his weight by picking his feet up and putting them down, one at a time, not by
 * spinning on the grass. Give it where the pose has each ankle in the world, whether that foot is off the grass in the pose
 * already, which way the body faces and how the body is moving; it returns how far to move each ankle (dx, dz, up) and turn
 * the foot. Zero the struct to start. */
#define ARENA_STEP_FAR 0.09f        /* metres the body may leave a foot behind before he moves it */
#define ARENA_STEP_ROUND 0.35f      /* radians the same */
#define ARENA_STEP_MOST 0.30f
#define ARENA_STEP_HIGH 0.075f
typedef struct ArenaSmallStep { float x, z, yaw, fromx, fromz, fromyaw, t, dx, dz, up, turn; int on; } ArenaSmallStep;
typedef struct ArenaSmallSteps { ArenaSmallStep foot[2]; float yaw, spin; int on; } ArenaSmallSteps;
static inline float arena_step_need(const ArenaSmallStep *f, float x, float z, float yaw)
{
    float d = sqrtf((f->x - x) * (f->x - x) + (f->z - z) * (f->z - z)) / ARENA_STEP_FAR, r = fabsf(arena_grip_near(f->yaw - yaw)) / ARENA_STEP_ROUND;
    return d > r ? d : r;
}
static inline void arena_small_steps(ArenaSmallSteps *s, const float x[2], const float z[2], const int off[2], float yaw,
                                     float vx, float vz, float dt)
{
    float need[2] = { 0.0f, 0.0f }, spin, most, d, k, u, tx, tz, tyaw;
    int i, go = -1;
    if (dt <= 0.0f) return;
    spin = s->on ? arena_grip_near(yaw - s->yaw) / dt : 0.0f;
    if (spin > 8.0f) spin = 8.0f;
    if (spin < -8.0f) spin = -8.0f;
    s->spin += (spin - s->spin) * (1.0f - expf(-dt / 0.05f));
    s->yaw = yaw; s->on = 1;
    for (i = 0; i < 2; i++) {
        ArenaSmallStep *f = &s->foot[i];
        if (off[i]) {                   /* the move itself has that foot in the air */
            k = expf(-dt / 0.05f);
            f->on = 0; f->t = 0.0f;
            f->dx *= k; f->dz *= k; f->up *= k; f->turn *= k;
            continue;
        }
        if (f->on && sqrtf((f->x - x[i]) * (f->x - x[i]) + (f->z - z[i]) * (f->z - z[i])) > 1.0f) {      /* put somewhere else */
            f->on = 0; f->t = 0.0f; f->dx = f->dz = f->turn = f->up = 0.0f;
        }
        if (!f->on) { f->on = 1; f->t = 0.0f; f->x = x[i] + f->dx; f->z = z[i] + f->dz; f->yaw = yaw + f->turn; }
        need[i] = arena_step_need(f, x[i], z[i], yaw);
    }
    if (s->foot[0].t <= 0.0f && s->foot[1].t <= 0.0f && !off[0] && !off[1]) {      /* the other one has to be down to stand on */
        go = need[1] > need[0];
        if (need[go] < 1.0f) go = -1;
    }
    for (i = 0; i < 2; i++) {
        ArenaSmallStep *f = &s->foot[i];
        if (off[i]) continue;
        if (i == go) { f->t = 1e-4f; f->fromx = f->x; f->fromz = f->z; f->fromyaw = f->yaw; }
        if (f->t > 0.0f) {
            most = need[i] > need[1 - i] ? need[i] : need[1 - i];
            f->t += dt / (0.24f / (1.0f + 0.22f * (most > 1.0f ? most - 1.0f : 0.0f)));     /* further behind, quicker feet */
            u = f->t < 1.0f ? f->t : 1.0f;
            k = u * u * (3.0f - 2.0f * u);
            tx = x[i] + vx * 0.10f; tz = z[i] + vz * 0.10f;         /* down a little ahead of where the body has got to */
            tyaw = yaw + s->spin * 0.08f;
            f->x = f->fromx + (tx - f->fromx) * k;
            f->z = f->fromz + (tz - f->fromz) * k;
            f->yaw = f->fromyaw + arena_grip_near(tyaw - f->fromyaw) * k;
            f->up = ARENA_STEP_HIGH * 4.0f * u * (1.0f - u);
            if (f->t >= 1.0f) { f->t = 0.0f; f->up = 0.0f; }
        } else f->up *= expf(-dt / 0.03f);
        f->dx = f->x - x[i]; f->dz = f->z - z[i];
        d = sqrtf(f->dx * f->dx + f->dz * f->dz);
        if (d > ARENA_STEP_MOST) { f->dx *= ARENA_STEP_MOST / d; f->dz *= ARENA_STEP_MOST / d; f->x = x[i] + f->dx; f->z = z[i] + f->dz; }
        f->turn = arena_grip_near(f->yaw - yaw);
        if (f->turn > 0.9f) f->turn = 0.9f;
        if (f->turn < -0.9f) f->turn = -0.9f;
        f->yaw = yaw + f->turn;
    }
}

/* Hip height above the ankles' resting height: lowest as the weight passes over each foot. */
static inline float arena_gait_hip(const ArenaGaitParams *g, float phase)
{
    float mid = g->duty * 0.5f;
    return g->hip - g->bob * cosf(4.0f * 3.14159265f * (phase - mid));
}

#endif
