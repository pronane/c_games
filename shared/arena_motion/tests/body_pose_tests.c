/* body_pose.h and strike_moves.h on a plain twelve-bone man: limbs keep their length, feet go where they are put and
 * the knee bends forwards, the ankle is loose until it is held, the trunk goes to the angle asked for, and every
 * strike in the recipes is one a leg can do. */
#include "body_pose.h"
#include "strike_moves.h"

#include <assert.h>
#include <stdio.h>

enum { PELVIS, WAIST, NECK, HEAD, THIGH_L, CALF_L, FOOT_L, TOE_L, THIGH_R, CALF_R, FOOT_R, TOE_R, BONES };

static ArenaBone tall[BONES];
static ArenaRig rig;

static void bone(int b, int parent, float x, float y, float z)
{
    tall[b].translation = arena_v3(x, y, z);
    tall[b].rotation = arena_quat(0, 0, 0, 1);
    tall[b].scale = arena_v3(1, 1, 1);
    rig.parent[b] = parent;
}
static void build(void)
{
    int k;
    bone(PELVIS, -1, 0, 0.94f, 0); bone(WAIST, PELVIS, 0, 1.04f, 0); bone(NECK, WAIST, 0, 1.50f, 0); bone(HEAD, NECK, 0, 1.60f, 0.02f);
    for (k = 0; k < 2; k++) {
        float x = k ? -0.10f : 0.10f;
        int b = k ? THIGH_R : THIGH_L;
        bone(b, PELVIS, x, 0.90f, 0); bone(b + 1, b, x, 0.49f, 0.02f); bone(b + 2, b + 1, x, 0.09f, 0); bone(b + 3, b + 2, x, 0.02f, 0.14f);
        rig.thigh[k] = b; rig.calf[k] = b + 1; rig.foot[k] = b + 2; rig.toe[k] = b + 3;
    }
    rig.count = BONES; rig.waist = WAIST; rig.neck = NECK; rig.head = HEAD; rig.tall = tall;
    rig.head_level = arena_quat(0, 0, 0, 1);
}
static float apart(const ArenaBone *p, int a, int b) { return arena_v3_distance(p[a].translation, p[b].translation); }
static int close_to(float a, float b, float by) { return fabsf(a - b) <= by; }

static void turns(void)
{
    ArenaVec3 v = arena_quat_turn(arena_v3(0, 0, 1), arena_quat_about(arena_v3(0, 1, 0), 0.5f * ARENA_BODY_PI));
    ArenaVec3 back = arena_quat_turn(arena_v3(0, 0, 1), arena_quat_between(arena_v3(0, 0, 1), arena_v3(0, 0, -1)));
    ArenaQuat half = arena_quat_mix(arena_quat(0, 0, 0, 1), arena_quat_about(arena_v3(0, 1, 0), 1.2f), 0.5f);
    assert(close_to(v.x, 1, 1e-5f) && close_to(v.z, 0, 1e-5f));
    assert(close_to(back.z, -1, 1e-5f));
    assert(close_to(2.0f * asinf(half.y), 0.6f, 1e-4f));
}

static void feet(void)
{
    static const float xs[] = { -0.15f, 0.0f, 0.12f }, ys[] = { 0.10f, 0.45f, 1.0f, 1.3f }, zs[] = { -0.55f, -0.2f, 0.25f, 0.7f };
    int k, i, j, n;
    for (k = 0; k < 2; k++) for (i = 0; i < 3; i++) for (j = 0; j < 4; j++) for (n = 0; n < 4; n++) {
        ArenaBone p[BONES];
        ArenaVec3 to = arena_v3((k ? -0.1f : 0.1f) + xs[i], ys[j], zs[n]), leg, knee, front;
        float far = arena_v3_distance(arena_v3(k ? -0.1f : 0.1f, 0.90f, 0), to), u;
        memcpy(p, tall, sizeof p);
        arena_place_foot(&rig, p, k, to, 0.4f, 0.2f, 0.0f, 0.0f, NULL, NULL, 1.0f);
        assert(close_to(apart(p, rig.thigh[k], rig.calf[k]), apart(tall, THIGH_L, CALF_L), 1e-4f));
        assert(close_to(apart(p, rig.calf[k], rig.foot[k]), apart(tall, CALF_L, FOOT_L), 1e-4f));
        assert(close_to(apart(p, rig.foot[k], rig.toe[k]), apart(tall, FOOT_L, TOE_L), 1e-4f));
        if (far < 0.78f) assert(arena_v3_distance(p[rig.foot[k]].translation, to) < 1e-3f);
        assert(p[rig.toe[k]].translation.y < p[rig.foot[k]].translation.y);         /* toes down, as asked */
        leg = arena_v3_sub(p[rig.foot[k]].translation, p[rig.thigh[k]].translation);
        u = apart(p, rig.thigh[k], rig.calf[k]) / (apart(p, rig.thigh[k], rig.calf[k]) + apart(p, rig.calf[k], rig.foot[k]));
        knee = arena_v3_sub(p[rig.calf[k]].translation, arena_v3_add(p[rig.thigh[k]].translation, arena_v3_scale(leg, u)));
        front = arena_v3_cross(arena_v3_unit(leg), arena_v3(1, 0, 0));
        assert(arena_v3_dot(knee, front) > -1e-4f);
        assert(!memcmp(&p[rig.foot[1 - k]], &tall[rig.foot[1 - k]], sizeof *p));     /* the other leg is left alone */
    }
}

static void ankle(void)
{
    ArenaAnkle loose = { 0, 0, 0, 0 }, held = { 0, 0, 0, 0 };
    float most_loose = 0.0f, most_held = 0.0f;
    int i;
    for (i = 0; i < 60; i++) {          /* the shin whips through two radians in a fifth of a second */
        float shin = 2.0f - 2.0f * fminf(1.0f, (float)i / 12.0f);
        most_loose = fmaxf(most_loose, fabsf(arena_ankle_swing(&loose, shin, 0.6f, 0.0f, 1.0f, 1.0f / 60.0f) - 0.6f));
        most_held = fmaxf(most_held, fabsf(arena_ankle_swing(&held, shin, 0.6f, 1.0f, 1.0f, 1.0f / 60.0f) - 0.6f));
    }
    assert(most_loose > 0.15f && most_held < 0.5f * most_loose);
    assert(close_to(loose.angle, 0.6f, 0.05f));     /* and it settles */
    printf("ankle: loose swings %.0f degrees, held %.0f\n", most_loose * 57.3f, most_held * 57.3f);
}

static void trunk(void)
{
    static const float lean[] = { -0.2f, 0.0f, 0.4f, 0.9f };
    int i;
    for (i = 0; i < 4; i++) {
        ArenaBone p[BONES];
        ArenaVec3 up, look;
        memcpy(p, tall, sizeof p);
        arena_upright_body(&rig, p, lean[i], 0.0f, 0.0f, 0.3f, 1.0f);
        up = arena_v3_sub(p[NECK].translation, p[WAIST].translation);
        look = arena_quat_turn(arena_v3(0, 0, 1), p[HEAD].rotation);
        assert(close_to(atan2f(up.z, up.y), lean[i], 1e-3f));
        assert(close_to(-asinf(look.y), 0.3f, 1e-3f));          /* the eyes go where asked, however he leans */
        assert(close_to(arena_v3_length(up), 0.46f, 1e-4f));
        assert(!memcmp(&p[FOOT_L], &tall[FOOT_L], sizeof *p));
    }
}

/* A chest with one arm: the shoulder comes up under a raised arm, more the higher it goes, and the hand stays put. */
static void shoulder(void)
{
    enum { CHEST, COLLAR, UPPER, LOWER, HAND, FINGER, N };
    static ArenaBone rest[N];
    static const float at[N][3] = { { 0, 1.15f, 0 }, { 0.02f, 1.42f, 0 }, { 0.19f, 1.40f, 0 }, { 0.19f, 1.15f, 0 }, { 0.19f, 0.89f, 0 }, { 0.19f, 0.80f, 0 } };
    static ArenaRig r;
    float last = 0.0f, a;
    int b;
    for (b = 0; b < N; b++) { rest[b].translation = arena_v3(at[b][0], at[b][1], at[b][2]); rest[b].rotation = arena_quat(0, 0, 0, 1); rest[b].scale = arena_v3(1, 1, 1); r.parent[b] = b - 1; }
    r.count = N; r.tall = rest;
    for (a = 0.0f; a < 3.0f; a += 0.05f) {      /* from hanging, out to the side and up over his head */
        ArenaBone p[N], was[N];
        ArenaVec3 hand = arena_v3(0.19f + 0.49f * sinf(a), 1.40f - 0.49f * cosf(a), 0.05f);
        float up;
        memcpy(p, rest, sizeof p);
        arena_solve_limb(p, UPPER, LOWER, HAND, hand, arena_v3(0, -0.2f, -1));
        memcpy(was, p, sizeof p);
        arena_shoulder_follows(&r, p, CHEST, COLLAR, UPPER, LOWER, HAND);
        up = p[UPPER].translation.y - was[UPPER].translation.y;
        assert(up >= last - 0.004f && up < 0.12f);
        if (a < 0.4f) assert(up < 0.002f);          /* an arm at his side leaves it alone */
        if (a > 1.35f && a < 1.8f) assert(up > 0.06f);      /* level: the joint is up with it, not hanging off his ribs */
        if (a > 1.35f && a < 1.8f) assert(p[UPPER].translation.z - was[UPPER].translation.z < -0.03f);      /* and drawn back, not out in front of his chest */
        if (a > 2.4f) assert(up > 0.06f);
        assert(arena_v3_distance(p[HAND].translation, was[HAND].translation) < 0.02f);
        assert(close_to(apart(p, UPPER, LOWER), 0.25f, 1e-4f) && close_to(apart(p, LOWER, HAND), 0.26f, 0.02f));
        assert(!memcmp(&p[CHEST], &was[CHEST], sizeof *p));
        memcpy(was, p, sizeof p);
        arena_raise_collar(&r, p, CHEST, COLLAR, UPPER, arena_v3_sub(p[LOWER].translation, p[UPPER].translation), 1.0f);
        assert(p[UPPER].translation.y - was[UPPER].translation.y < 0.03f);      /* up already: no second helping */
        last = up;
    }
}

/* He looks where he is asked, as far round as a neck goes, and nothing below the neck moves. */
static void eyes(void)
{
    static const float rounds[] = { -2.8f, -1.0f, 0.0f, 0.7f, 1.6f }, ups[] = { -1.0f, -0.3f, 0.0f, 0.4f, 1.2f }, leans[] = { 0.0f, 0.4f };
    int i, j, k;
    for (i = 0; i < 5; i++) for (j = 0; j < 5; j++) for (k = 0; k < 2; k++) {
        ArenaBone p[BONES], was[BONES];
        float round, up, want = fmaxf(-ARENA_LOOK_ROUND, fminf(ARENA_LOOK_ROUND, rounds[i])), high = fmaxf(-ARENA_LOOK_DOWN, fminf(ARENA_LOOK_UP, ups[j]));
        memcpy(p, tall, sizeof p);
        arena_upright_body(&rig, p, leans[k], 0.0f, 0.0f, 0.2f, 1.0f);
        memcpy(was, p, sizeof p);
        arena_look_toward(&rig, p, WAIST, rounds[i], ups[j], 1.0f);
        arena_look_now(&rig, p, &round, &up);
        assert(close_to(round, want, 0.06f) && close_to(up, high, 0.06f));
        assert(!memcmp(&p[WAIST], &was[WAIST], sizeof *p) && !memcmp(&p[FOOT_L], &was[FOOT_L], sizeof *p));
        memcpy(p, was, sizeof p);
        arena_look_toward(&rig, p, WAIST, rounds[i], ups[j], 0.0f);
        assert(!memcmp(p, was, sizeof p));
    }
}

static float top(const ArenaKey *k, int n) { float y = -9; while (n--) y = fmaxf(y, k[n].y); return y; }
#define TOP(track) top(track, (int)(sizeof track / sizeof *track))

static void strikes(void)
{
    static const struct { const ArenaKey *k; int n; } feet[] = {
#define FOOT(track) { track, (int)(sizeof track / sizeof *track) }
        FOOT(ARENA_KICK_FOOT), FOOT(ARENA_FREE_FOOT), FOOT(ARENA_LOW_FOOT), FOOT(ARENA_GROUND_FOOT), FOOT(ARENA_TEE_FOOT),
    };
    int i;
    for (i = 0; i < 5; i++) {
        float t, quick = 0.0f;
        ArenaVec3 was = arena_track_at(feet[i].k, feet[i].n, -1.0f);
        for (t = -0.4f; t <= 0.7f; t += 1.0f / 120.0f) {
            ArenaVec3 at = arena_track_at(feet[i].k, feet[i].n, t);
            assert(arena_v3_length(at) < 1.02f);                /* no further than a leg reaches */
            quick = fmaxf(quick, arena_v3_distance(at, was) * 120.0f);
            was = at;
        }
        assert(quick > 5.0f && quick < 20.0f);
        assert(arena_track_at(feet[i].k, feet[i].n, -0.24f).z < -0.5f);     /* a backswing, and through it */
        assert(arena_track_at(feet[i].k, feet[i].n, 0.16f).z > 0.5f);
    }
    assert(TOP(ARENA_FREE_FOOT) > 0.3f && TOP(ARENA_TEE_FOOT) > TOP(ARENA_GROUND_FOOT) + 0.2f);
    {   /* a low shot stays low once it is struck */
        float t;
        for (t = 0.0f; t < 0.6f; t += 0.01f) assert(ARENA_TRACK_AT(ARENA_LOW_FOOT, t).y < -0.40f);
    }
    assert(ARENA_FREE_DROP < ARENA_KICK_DROP && ARENA_KICK_DROP < 0.0f);
}

int main(void)
{
    build();
    turns();
    feet();
    ankle();
    trunk();
    shoulder();
    eyes();
    strikes();
    printf("body_pose_tests: all ok\n");
    return 0;
}
