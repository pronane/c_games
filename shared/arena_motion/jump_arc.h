/* jump_arc.h - a leap for any sport's biped: dip, push off, hang, land and give at the knees.
 * Header only, pure C99, and the companion of run_gait.h.
 *
 * Captured leaps only suit the height, the timing and the run-up they were captured with. This gives
 * the hips and the two ankles from the time since the leap began and the speed he came in at, so the
 * same few lines serve a standing jump and a catch on the run. In the air the body follows a real
 * parabola (9.81 m/s2). A foot on the ground stays where it is on the grass while the body goes past.
 * The caller turns the ankles into a pose with two-bone IK and keeps its own clip for the arms and
 * trunk. Presentation only: nothing here feeds a simulation.
 *
 * Lengths are fractions of the leg (hip to ankle, straight). `take_off` is the foot he goes up from
 * on the run: 0 left, 1 right. From a stand he goes up from both.
 */
#ifndef ARENA_JUMP_ARC_H
#define ARENA_JUMP_ARC_H

#include <math.h>

typedef struct ArenaLeap {
    float dip;          /* seconds from the start to leaving the ground */
    float air;          /* seconds off the ground */
    float give;         /* seconds to absorb the landing */
} ArenaLeap;

typedef struct ArenaLeapFoot {
    float along;        /* ankle ahead (+) or behind (-) of the hip, leg lengths */
    float up;           /* ankle above its resting height on the ground, leg lengths */
    float pitch;        /* toes down (+) / up (-), radians */
    int down;           /* 1 while the foot is on the grass */
} ArenaLeapFoot;

typedef struct ArenaLeapPose {
    float weight;       /* how much of the legs and hips the leap owns, 0..1 */
    float rise;         /* metres the body is above where it left the ground */
    float hip;          /* hip above the ankle's resting height, leg lengths, rise included */
    float lean;         /* forward trunk lean, radians */
    ArenaLeapFoot foot[2];
} ArenaLeapPose;

static inline float arena_leap_ease(float a, float b, float x)
{
    float u = b > a ? (x - a) / (b - a) : 1.0f;
    if (u < 0.0f) u = 0.0f;
    if (u > 1.0f) u = 1.0f;
    return u * u * (3.0f - 2.0f * u);
}

static inline float arena_leap_mix(float a, float b, float u) { return a + (b - a) * u; }

/* `peak_at` is when the hands have to be highest, `height` how far the hips rise (metres). A leap that
 * would need no dip at all is made lower instead, so that nobody pops off the ground from straight legs. */
static inline ArenaLeap arena_leap(float peak_at, float height)
{
    const float g = 9.81f, least_dip = 0.08f;
    ArenaLeap l;
    float half;
    if (height < 0.02f) height = 0.02f;
    if (peak_at < least_dip + 0.10f) peak_at = least_dip + 0.10f;
    half = sqrtf(2.0f * height / g);
    if (half > peak_at - least_dip) half = peak_at - least_dip;
    l.dip = peak_at - half;
    l.air = 2.0f * half;
    l.give = 0.34f;
    return l;
}

static inline float arena_leap_length(const ArenaLeap *l) { return l->dip + l->air + l->give; }

static inline float arena_leap_height(const ArenaLeap *l) { return 0.125f * 9.81f * l->air * l->air; }

/* t: seconds since the start. speed: m/s he is travelling forwards now. */
static inline ArenaLeapPose arena_leap_pose(const ArenaLeap *l, float t, float speed, int take_off, float leg_m)
{
    ArenaLeapPose p;
    float run = arena_leap_ease(1.0f, 3.2f, speed), stride = speed / (leg_m > 0.05f ? leg_m : 0.05f);
    float land = l->dip + l->air, end = land + l->give, off_h, along_off, touch;
    int side;
    p.rise = 0.0f;
    /* on the run he strides out of a landing; from a stand he gives and comes up again */
    p.weight = arena_leap_ease(0.0f, 0.07f, t) *
               (1.0f - arena_leap_ease(land + arena_leap_mix(0.16f, 0.04f, run), land + arena_leap_mix(l->give, 0.17f, run), t));
    if (t <= 0.0f || t >= end) p.weight = 0.0f;
    off_h = 0.985f;                                             /* leg all but straight as he leaves the ground */
    along_off = -0.10f - 0.24f * run;                           /* and behind him, further on the run */
    touch = arena_leap_mix(0.04f, 0.24f, run);                  /* feet reach for the ground ahead of him */
    if (t < l->dip) {                                           /* dip, then drive up through it */
        /* a quick dip is a shallow one; the drive speeds up all the way to the toes */
        float low = off_h - fminf(arena_leap_mix(0.225f, 0.105f, run), 1.1f * l->dip), turn = l->dip * 0.55f;
        float drive = t > turn ? (t - turn) / (l->dip - turn) : 0.0f;
        p.hip = t < turn ? arena_leap_mix(0.955f, low, arena_leap_ease(0.0f, turn, t))
                         : arena_leap_mix(low, off_h, drive * drive);
        p.lean = arena_leap_mix(0.30f, 0.10f, run) * arena_leap_ease(0.0f, turn, t) * (1.0f - arena_leap_ease(turn, l->dip, t));
    } else if (t < land) {
        float a = t - l->dip;
        p.rise = 0.5f * 9.81f * a * (l->air - a);
        p.hip = off_h - 0.02f * arena_leap_ease(0.0f, l->air, a) + p.rise / leg_m;
        p.lean = -0.07f * arena_leap_ease(0.0f, 0.12f, a) * (1.0f - arena_leap_ease(l->air - 0.12f, l->air, a));
    } else {                                                    /* the knees take it */
        float a = t - land, low = arena_leap_mix(0.74f, 0.84f, run);
        p.hip = a < 0.10f ? arena_leap_mix(0.965f, low, sinf(a / 0.10f * 1.5707963f))
                          : arena_leap_mix(low, 0.955f, arena_leap_ease(0.10f, l->give, a));
        p.lean = 0.34f * arena_leap_ease(0.0f, 0.10f, a) * (1.0f - arena_leap_ease(0.12f, l->give, a));
    }
    for (side = 0; side < 2; side++) {
        ArenaLeapFoot *f = &p.foot[side];
        int lead = side != (take_off ? 1 : 0);                  /* the free leg, whose knee drives up */
        float knee = lead ? run : 0.0f;
        f->pitch = 0.0f;
        f->down = 0;
        if (t < l->dip) {
            /* still on the grass, so it goes back under him as fast as he goes forward */
            float left = l->dip - t, planted = along_off + stride * left;
            float peel = arena_leap_ease(l->dip * 0.6f, l->dip, t);
            if (planted > 0.42f) planted = 0.42f;
            f->along = planted;
            f->up = 0.10f * peel;
            f->pitch = 0.85f * peel;
            f->down = 1;
            if (knee > 0.0f) {                                  /* swinging through as the other one pushes */
                float u = arena_leap_ease(0.0f, l->dip, t);
                f->along = arena_leap_mix(f->along, arena_leap_mix(-0.35f, 0.24f, u), knee);
                f->up = arena_leap_mix(f->up, arena_leap_mix(0.18f, 0.36f, u), knee);
                f->pitch = arena_leap_mix(f->pitch, 0.45f, knee);
                if (knee > 0.5f) f->down = 0;
            }
        } else if (t < land) {
            float a = t - l->dip, u = a / l->air, reach = arena_leap_ease(0.45f, 1.0f, u);
            float hang = arena_leap_mix(0.90f, 0.80f, run);     /* below the hip: legs trail, loosely bent */
            float below, along;
            below = arena_leap_mix(off_h - 0.10f, hang, arena_leap_ease(0.0f, 0.45f, u));
            along = arena_leap_mix(along_off, -0.16f - 0.16f * run, arena_leap_ease(0.0f, 0.5f, u));
            if (knee > 0.0f) {                                  /* knee up at the top, for height and protection */
                below = arena_leap_mix(below, arena_leap_mix(0.625f, 0.56f, arena_leap_ease(0.0f, 0.35f, u)), knee);
                along = arena_leap_mix(along, 0.24f, knee);
            }
            below = arena_leap_mix(below, off_h - 0.02f, reach);
            along = arena_leap_mix(along, touch * (lead ? 1.0f : 0.55f), reach);
            f->along = along;
            f->up = p.hip - below;
            f->pitch = arena_leap_mix(arena_leap_mix(0.85f, 0.55f, u), -0.05f, arena_leap_ease(0.72f, 1.0f, u));
            if (f->up < 0.0f) f->up = 0.0f;
        } else {
            float a = t - land;
            f->along = touch * (lead ? 1.0f : 0.55f) - stride * a;
            if (f->along < -0.62f) f->along = -0.62f;
            f->up = 0.0f;
            f->down = 1;
        }
    }
    return p;
}

#endif
