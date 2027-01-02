/* body_pose.h - put a hand, a foot or a whole trunk where a move needs it, on top of any clip. Header only, pure C99,
 * and the companion of run_gait.h and jump_arc.h.
 *
 * A captured clip cannot know where the ball is. These take the pose a clip gave and fit it: two-bone limbs that keep
 * their length, a foot laid at an angle with the knee bending the one way it can, an ankle that is loose until the
 * strike and firm on it, a hand that trails its wrist, and a back held straight and bent at the waist.
 *
 * Model space: y up, z the way he faces, x to his left; metres; rotations are world rotations (parents not applied), as
 * raylib's sampled poses are. Include after raylib.h and ArenaVec3, ArenaQuat and ArenaBone are its own types; without
 * raylib they are defined here with the same fields. Presentation only: nothing here feeds a simulation. */
#ifndef ARENA_BODY_POSE_H
#define ARENA_BODY_POSE_H

#include <math.h>
#include <string.h>

#ifdef RAYLIB_H
typedef Vector3 ArenaVec3;
typedef Quaternion ArenaQuat;
typedef Transform ArenaBone;
#else
typedef struct ArenaVec3 { float x, y, z; } ArenaVec3;
typedef struct ArenaQuat { float x, y, z, w; } ArenaQuat;
typedef struct ArenaBone { ArenaVec3 translation; ArenaQuat rotation; ArenaVec3 scale; } ArenaBone;
#endif

#define ARENA_BODY_BONES 128
#define ARENA_BODY_PI 3.14159265358979323846f

/* Which bone is which. Index 0 of a pair is his left. A bone the skeleton lacks is -1. */
typedef struct ArenaRig {
    int count;
    int parent[ARENA_BODY_BONES];
    int waist, neck, head;              /* the lowest spine bone that bends, not the pelvis */
    int thigh[2], calf[2], foot[2], toe[2];
    const ArenaBone *tall;              /* a pose of this skeleton standing up straight */
    ArenaQuat head_level;               /* the head bone's rotation when he looks straight ahead */
} ArenaRig;

/* ---- vectors and rotations ---- */
static inline ArenaVec3 arena_v3(float x, float y, float z) { ArenaVec3 v; v.x = x; v.y = y; v.z = z; return v; }
static inline ArenaVec3 arena_v3_add(ArenaVec3 a, ArenaVec3 b) { return arena_v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline ArenaVec3 arena_v3_sub(ArenaVec3 a, ArenaVec3 b) { return arena_v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline ArenaVec3 arena_v3_scale(ArenaVec3 a, float k) { return arena_v3(a.x * k, a.y * k, a.z * k); }
static inline ArenaVec3 arena_v3_lerp(ArenaVec3 a, ArenaVec3 b, float w) { return arena_v3(a.x + w * (b.x - a.x), a.y + w * (b.y - a.y), a.z + w * (b.z - a.z)); }
static inline ArenaVec3 arena_v3_cross(ArenaVec3 a, ArenaVec3 b) { return arena_v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float arena_v3_dot(ArenaVec3 a, ArenaVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float arena_v3_length(ArenaVec3 a) { return sqrtf(arena_v3_dot(a, a)); }
static inline float arena_v3_distance(ArenaVec3 a, ArenaVec3 b) { return arena_v3_length(arena_v3_sub(b, a)); }
static inline ArenaVec3 arena_v3_unit(ArenaVec3 a) { float l = arena_v3_length(a); return l > 0.0f ? arena_v3_scale(a, 1.0f / l) : a; }
static inline float arena_mix(float a, float b, float w) { return a + w * (b - a); }

static inline ArenaQuat arena_quat(float x, float y, float z, float w) { ArenaQuat q; q.x = x; q.y = y; q.z = z; q.w = w; return q; }
static inline ArenaQuat arena_quat_unit(ArenaQuat q)
{
    float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w), k = l > 0.0f ? 1.0f / l : 1.0f;
    return arena_quat(q.x * k, q.y * k, q.z * k, q.w * k);
}
/* First b, then a. */
static inline ArenaQuat arena_quat_mul(ArenaQuat a, ArenaQuat b)
{
    return arena_quat(a.x * b.w + a.w * b.x + a.y * b.z - a.z * b.y, a.y * b.w + a.w * b.y + a.z * b.x - a.x * b.z,
                      a.z * b.w + a.w * b.z + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}
static inline ArenaQuat arena_quat_inverse(ArenaQuat q)
{
    float n = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w, k = n > 0.0f ? 1.0f / n : 1.0f;
    return arena_quat(-q.x * k, -q.y * k, -q.z * k, q.w * k);
}
static inline ArenaQuat arena_quat_about(ArenaVec3 axis, float angle)
{
    float s = sinf(angle * 0.5f);
    axis = arena_v3_unit(axis);
    return arena_quat_unit(arena_quat(axis.x * s, axis.y * s, axis.z * s, cosf(angle * 0.5f)));
}
static inline ArenaVec3 arena_quat_turn(ArenaVec3 v, ArenaQuat q)
{
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, ww = q.w * q.w;
    return arena_v3(v.x * (xx + ww - yy - zz) + v.y * (2 * q.x * q.y - 2 * q.w * q.z) + v.z * (2 * q.x * q.z + 2 * q.w * q.y),
                    v.x * (2 * q.w * q.z + 2 * q.x * q.y) + v.y * (ww - xx + yy - zz) + v.z * (-2 * q.w * q.x + 2 * q.y * q.z),
                    v.x * (-2 * q.w * q.y + 2 * q.x * q.z) + v.y * (2 * q.w * q.x + 2 * q.y * q.z) + v.z * (ww - xx - yy + zz));
}
static inline ArenaQuat arena_quat_mix(ArenaQuat a, ArenaQuat b, float w)
{
    float c = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w, ka = 1.0f - w, kb = w;
    if (c < 0.0f) { b = arena_quat(-b.x, -b.y, -b.z, -b.w); c = -c; }
    if (c >= 1.0f) return a;
    if (c <= 0.95f) {
        float half = acosf(c), s = sqrtf(1.0f - c * c);
        ka = sinf((1.0f - w) * half) / s;
        kb = sinf(w * half) / s;
    }
    return arena_quat_unit(arena_quat(a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb, a.w * ka + b.w * kb));
}
/* The shortest turn from one direction to another. */
static inline ArenaQuat arena_quat_between(ArenaVec3 from, ArenaVec3 to)
{
    float fl = arena_v3_length(from), tl = arena_v3_length(to), d;
    ArenaVec3 axis;
    if (fl < 1e-5f || tl < 1e-5f) return arena_quat(0, 0, 0, 1);
    from = arena_v3_scale(from, 1.0f / fl);
    to = arena_v3_scale(to, 1.0f / tl);
    d = arena_v3_dot(from, to);
    if (d > 0.9995f) return arena_quat(0, 0, 0, 1);
    if (d < -0.9995f) {
        axis = arena_v3_cross(from, arena_v3(1, 0, 0));
        if (arena_v3_length(axis) < 1e-3f) axis = arena_v3_cross(from, arena_v3(0, 1, 0));
        return arena_quat_about(axis, ARENA_BODY_PI);
    }
    axis = arena_v3_cross(from, to);
    return arena_quat_unit(arena_quat(axis.x, axis.y, axis.z, 1.0f + d));
}

/* ---- a move written as places in time ---- */
typedef struct ArenaKey { float t, x, y, z; } ArenaKey;

/* A smooth curve through the keys; before the first and after the last it stays there. */
static inline ArenaVec3 arena_track_at(const ArenaKey *k, int n, float t)
{
    int i = 0, c;
    float h, u, v[3];
    if (t <= k[0].t) return arena_v3(k[0].x, k[0].y, k[0].z);
    if (t >= k[n - 1].t) return arena_v3(k[n - 1].x, k[n - 1].y, k[n - 1].z);
    while (i < n - 2 && t > k[i + 1].t) i++;
    h = k[i + 1].t - k[i].t;
    u = (t - k[i].t) / h;
    for (c = 0; c < 3; c++) {
        int a = i > 0 ? i - 1 : i, b = i + 2 < n ? i + 2 : i + 1;
        float p0 = c == 0 ? k[i].x : c == 1 ? k[i].y : k[i].z, p1 = c == 0 ? k[i + 1].x : c == 1 ? k[i + 1].y : k[i + 1].z;
        float before = c == 0 ? k[a].x : c == 1 ? k[a].y : k[a].z, after = c == 0 ? k[b].x : c == 1 ? k[b].y : k[b].z;
        float m0 = (p1 - before) / (k[i + 1].t - k[a].t) * h, m1 = (after - p0) / (k[b].t - k[i].t) * h;
        v[c] = p0 + u * (m0 + u * (3.0f * (p1 - p0) - 2.0f * m0 - m1 + u * (2.0f * (p0 - p1) + m0 + m1)));
    }
    return arena_v3(v[0], v[1], v[2]);
}
#define ARENA_TRACK_AT(track, t) arena_track_at(track, (int)(sizeof(track) / sizeof *(track)), t)

/* ---- the skeleton ---- */
static inline int arena_bone_under(const ArenaRig *r, int bone, int ancestor)
{
    int guard = 0;
    while (bone >= 0 && bone < r->count && guard++ < 32) {
        if (bone == ancestor) return 1;
        bone = r->parent[bone];
    }
    return 0;
}
/* Turn a bone and everything that hangs from it about that bone's own place. */
static inline void arena_turn_from(const ArenaRig *r, ArenaBone *pose, int root, ArenaQuat q)
{
    ArenaVec3 at;
    int b;
    if (root < 0) return;
    at = pose[root].translation;
    for (b = 0; b < r->count; b++) {
        if (!arena_bone_under(r, b, root)) continue;
        pose[b].translation = arena_v3_add(at, arena_quat_turn(arena_v3_sub(pose[b].translation, at), q));
        pose[b].rotation = arena_quat_unit(arena_quat_mul(q, pose[b].rotation));
    }
}
static inline void arena_aim_bone(ArenaBone *bone, ArenaVec3 from, ArenaVec3 to)
{
    bone->rotation = arena_quat_unit(arena_quat_mul(arena_quat_between(from, to), bone->rotation));
}

/* Arm or leg: the root stays put, the end goes to `target` (or as near as the limb is long) and the joint between bends
 * towards `pole`. Only the three bones move: bring the fingers or toes after them. */
static inline void arena_solve_limb(ArenaBone *pose, int root, int mid, int end, ArenaVec3 target, ArenaVec3 pole)
{
    ArenaVec3 S = pose[root].translation, E = pose[mid].translation, H = pose[end].translation, dir, elbow;
    float L1 = arena_v3_distance(S, E), L2 = arena_v3_distance(E, H), raw, dist, a, h2;
    if (L1 < 0.04f || L2 < 0.04f) return;
    dir = arena_v3_sub(target, S);
    raw = dist = arena_v3_length(dir);
    if (dist < 0.02f) return;
    if (dist > L1 + L2 - 0.01f) dist = L1 + L2 - 0.01f;
    if (dist < fabsf(L1 - L2) + 0.01f) dist = fabsf(L1 - L2) + 0.01f;
    a = (L1 * L1 - L2 * L2 + dist * dist) / (2.0f * dist);
    h2 = L1 * L1 - a * a;
    dir = arena_v3_unit(dir);
    pole = arena_v3_sub(pole, arena_v3_scale(dir, arena_v3_dot(pole, dir)));
    if (arena_v3_length(pole) < 1e-4f) {
        ArenaVec3 axis = fabsf(dir.y) < 0.9f ? arena_v3(0, 1, 0) : arena_v3(1, 0, 0);
        pole = arena_v3_sub(axis, arena_v3_scale(dir, arena_v3_dot(axis, dir)));
    }
    elbow = arena_v3_add(arena_v3_add(S, arena_v3_scale(dir, a)), arena_v3_scale(arena_v3_unit(pole), h2 > 0.0f ? sqrtf(h2) : 0.0f));
    if (fabsf(raw - dist) > 1e-6f) target = arena_v3_add(S, arena_v3_scale(dir, dist));
    arena_aim_bone(&pose[root], arena_v3_sub(E, S), arena_v3_sub(elbow, S));
    arena_aim_bone(&pose[mid], arena_v3_sub(H, E), arena_v3_sub(target, elbow));
    pose[mid].translation = elbow;
    pose[end].translation = target;
}

/* ---- the shoulder ---- */

/* An arm does not go up on its own: past about thirty degrees the shoulder comes up with it, a degree for every two or
 * three of the arm's. Left where it hangs, the shirt caves in between the neck and the sleeve. This turns the collar bone
 * up, by weight `w`, as far as an arm pointing along `arm` wants it, and no further than it wants if the pose had it up
 * already. All that hangs from it goes too. `chest` is the bone the collar hangs from. Returns the angle added. */
#define ARENA_COLLAR_MOST 0.60f
#define ARENA_COLLAR_BACK 0.52f     /* radians */
#define ARENA_COLLAR_LIFT 0.050f    /* metres the joint comes up with the arm level; less again as it goes on up over his head */
static inline float arena_raise_collar(const ArenaRig *r, ArenaBone *pose, int chest, int collar, int upper, ArenaVec3 arm, float w)
{
    ArenaVec3 up, out, rest, ahead;
    float raised, u, has, add, lift, back;
    int b;
    if (chest < 0 || collar < 0 || upper < 0 || w <= 0.0f || arena_v3_length(arm) < 1e-4f) return 0.0f;
    up = arena_quat_turn(arena_v3(0, 1, 0), arena_quat_mul(pose[chest].rotation, arena_quat_inverse(r->tall[chest].rotation)));
    out = arena_v3_unit(arena_v3_sub(pose[upper].translation, pose[collar].translation));
    rest = arena_v3_unit(arena_v3_sub(r->tall[upper].translation, r->tall[collar].translation));
    raised = acosf(fmaxf(-1.0f, fminf(1.0f, -arena_v3_dot(arena_v3_unit(arm), up))));      /* 0 hanging, pi straight up */
    u = fmaxf(0.0f, fminf(1.0f, (raised - 0.50f) / 1.65f));
    has = asinf(fmaxf(-1.0f, fminf(1.0f, arena_v3_dot(out, up)))) - asinf(fmaxf(-1.0f, fminf(1.0f, rest.y)));
    add = (ARENA_COLLAR_MOST * u * u * (3.0f - 2.0f * u) - has) * w;
    out = arena_v3_cross(out, up);
    if (add <= 0.0f || arena_v3_length(out) < 1e-3f) return 0.0f;
    arena_turn_from(r, pose, collar, arena_quat_about(arena_v3_unit(out), add));
    /* and the joint itself comes up and the muscle bunches over it, so there is no dip between his neck and his sleeve */
    lift = fmaxf(0.0f, fminf(1.0f, (raised - 0.60f) / 0.70f)) * fmaxf(0.0f, fminf(1.0f, (2.10f - raised) / 0.80f)) * fminf(1.0f, add / 0.20f);
    lift = w * lift * lift * (3.0f - 2.0f * lift);
    /* and the shoulder blade draws back with an arm out to the side or behind him; one reaching forward leaves it be */
    ahead = arena_quat_turn(arena_v3(0, 0, 1), arena_quat_mul(pose[chest].rotation, arena_quat_inverse(r->tall[chest].rotation)));
    out = arena_v3_sub(pose[upper].translation, pose[collar].translation);
    back = ARENA_COLLAR_BACK * lift * fmaxf(0.0f, fminf(1.0f, 1.2f - 1.4f * arena_v3_dot(arena_v3_unit(arm), ahead)));
    if (arena_v3_dot(arena_v3_cross(up, out), ahead) > 0.0f) back = -back;
    arena_turn_from(r, pose, collar, arena_quat_about(up, back));
    lift *= ARENA_COLLAR_LIFT;
    for (b = 0; b < r->count; b++)
        if (b == upper || arena_bone_under(r, b, upper)) pose[b].translation = arena_v3_add(pose[b].translation, arena_v3_scale(up, lift));
    return add;
}

/* The same for an arm that is already where it should be: the shoulder comes up under it and the hand does not move. */
static inline void arena_shoulder_follows(const ArenaRig *r, ArenaBone *pose, int chest, int collar, int upper, int lower, int hand)
{
    ArenaBone was[ARENA_BODY_BONES];
    ArenaVec3 elbow, at, line, pole;
    float over;
    int b;
    if (lower < 0 || hand < 0) return;
    memcpy(was, pose, sizeof(ArenaBone) * (size_t)r->count);
    if (arena_raise_collar(r, pose, chest, collar, upper, arena_v3_sub(was[lower].translation, was[upper].translation), 1.0f) <= 0.0f) return;
    at = was[hand].translation;
    line = arena_v3_sub(at, pose[upper].translation);       /* a straight arm has no more to give: the joint comes to it */
    over = arena_v3_length(line) - arena_v3_distance(was[upper].translation, was[lower].translation) - arena_v3_distance(was[lower].translation, at) + 0.010f;
    if (over > 0.0f)
        for (b = 0; b < r->count; b++)
            if (b == upper || arena_bone_under(r, b, upper)) pose[b].translation = arena_v3_add(pose[b].translation, arena_v3_scale(arena_v3_unit(line), over));
    elbow = arena_v3_sub(was[lower].translation, was[upper].translation);
    line = arena_v3_unit(arena_v3_sub(at, was[upper].translation));
    pole = arena_v3_sub(elbow, arena_v3_scale(line, arena_v3_dot(elbow, line)));
    if (arena_v3_length(pole) < 0.01f) pole = arena_v3(0, -1, 0);
    arena_solve_limb(pose, upper, lower, hand, at, pole);
    for (b = 0; b < r->count; b++) if (arena_bone_under(r, b, hand)) pose[b] = was[b];
}

/* ---- the ankle ---- */

/* A foot is a weight on the end of the shin. Set on = 0 before a new strike. */
typedef struct ArenaAnkle { float angle, rate, shin; int on; } ArenaAnkle;

/* He holds it only as firmly as `hold` (0 loose, 1 locked): loose, it trails the leg back, whips through after the shin
 * and flicks up when the leg slows. `shin` is the way the shin points, `want` the angle he would hold it at, `loose` 1
 * for most men. Returns the angle from in line with the shin, toe up positive. */
static inline float arena_ankle_swing(ArenaAnkle *a, float shin, float want, float hold, float loose, float dt)
{
    int n, i;
    float h, k, d, world, turning;
    if (!a->on || dt > 0.12f) { a->on = 1; a->angle = want; a->rate = 0.0f; a->shin = shin; return want; }
    if (dt <= 0.0f) return a->angle;
    n = (int)ceilf(dt * 480.0f);
    h = dt / (float)n;
    k = arena_mix(620.0f / loose, 9000.0f, hold * hold);
    d = 2.0f * sqrtf(k) * arena_mix(0.30f / loose, 0.95f, hold);
    world = a->rate;                        /* what keeps going is the foot's turn in the world, not its turn on the shin */
    turning = -(shin - a->shin) / dt;
    for (i = 0; i < n; i++) {
        world += (k * (want - a->angle) - d * (world - turning)) * h;
        a->angle += (world - turning) * h;
        if (a->angle > 1.38f) { a->angle = 1.38f; world = turning - 0.25f * fmaxf(world - turning, 0.0f); }
        if (a->angle < -0.12f) { a->angle = -0.12f; world = turning - 0.25f * fminf(world - turning, 0.0f); }
    }
    a->rate = world;
    a->shin = shin;
    return a->angle;
}

/* How the ankle is held as a foot is placed: the angle he wants loose, how firmly, how loose a man he is, and the frame. */
typedef struct ArenaAnkleHold { float want, hold, loose, dt; } ArenaAnkleHold;

/* Put a foot at `to`: toes `down` from flat and `turned` out to the left (radians), the knee pushed `out` to the side,
 * the foot rolled over by `roll`, by weight `w` over what the pose had. The leg never stretches. A knee bends only one
 * way: forward of a leg that hangs, up from one raised in front. With an ankle, `down` is where he locks it. */
static inline void arena_place_foot(const ArenaRig *r, ArenaBone *pose, int side, ArenaVec3 to, float down, float turned, float out,
                                    float roll, ArenaAnkle *ankle, const ArenaAnkleHold *how, float w)
{
    int thigh = r->thigh[side], calf = r->calf[side], foot = r->foot[side], toe = r->toe[side];
    const ArenaBone *tall = r->tall;
    ArenaQuat turn, was = pose[foot].rotation;
    ArenaVec3 old = pose[foot].translation, along = arena_v3(0, -0.5f, 0.86f), knee;
    float reach, heading, rest;
    if (toe >= 0) along = arena_v3_sub(tall[toe].translation, tall[foot].translation);
    heading = atan2f(along.x, along.z);                         /* which way it points standing straight */
    rest = -atan2f(along.y, hypotf(along.x, along.z));          /* and how far down, ankle to toe */
    to = arena_v3_lerp(old, to, w);
    reach = 0.985f * (arena_v3_distance(pose[thigh].translation, pose[calf].translation) + arena_v3_distance(pose[calf].translation, old));
    if (arena_v3_distance(pose[thigh].translation, to) > reach)
        to = arena_v3_add(pose[thigh].translation, arena_v3_scale(arena_v3_unit(arena_v3_sub(to, pose[thigh].translation)), reach));
    knee = arena_v3_cross(arena_v3_unit(arena_v3_sub(to, pose[thigh].translation)), arena_v3(1, 0, 0));
    knee.x += out;
    arena_solve_limb(pose, thigh, calf, foot, to, knee);
    if (ankle && how) {
        ArenaVec3 shin = arena_v3_sub(pose[foot].translation, pose[calf].translation);
        float points = atan2f(-shin.y, shin.z * cosf(turned) + shin.x * sinf(turned)), swung;
        if (points < -ARENA_BODY_PI * 0.5f) points += 2.0f * ARENA_BODY_PI;
        swung = arena_ankle_swing(ankle, points, arena_mix(how->want, points - rest - down, how->hold), how->hold, how->loose, how->dt);
        down = arena_mix(points - rest - swung, down, how->hold * how->hold * how->hold * how->hold);
        ankle->angle = points - rest - down;
    }
    turn = arena_quat_mul(arena_quat_about(arena_v3(0, 1, 0), turned), arena_quat_mul(arena_quat_about(arena_v3(0, 0, 1), roll),
           arena_quat_mul(arena_quat_about(arena_v3(1, 0, 0), down), arena_quat_about(arena_v3(0, 1, 0), -heading))));
    pose[foot].rotation = arena_quat_mix(was, arena_quat_unit(arena_quat_mul(turn, tall[foot].rotation)), w);
    if (toe < 0) return;
    along = arena_quat_turn(along, turn);
    pose[toe].translation = arena_v3_lerp(arena_v3_add(pose[toe].translation, arena_v3_sub(to, old)), arena_v3_add(to, along), w);
    pose[toe].rotation = arena_quat_mix(pose[toe].rotation, arena_quat_unit(arena_quat_mul(turn, tall[toe].rotation)), w);
}

/* ---- the trunk ---- */

/* Trunk, neck, head and arms standing straight, bent at the waist and laid at the angles asked for: forward, over to a
 * side, round, and the head down. The head stays nearly upright when the body leans; neck and skull share the look down. */
static inline void arena_upright_body(const ArenaRig *r, ArenaBone *pose, float over, float roll, float twist, float eyes, float w)
{
    const ArenaBone *tall = r->tall;
    ArenaBone was[ARENA_BODY_BONES];
    ArenaVec3 at, trunk, look;
    ArenaQuat level, q;
    int b, waist = r->waist;
    float tilt;
    if (w <= 0.0f || waist < 0 || r->head < 0) return;
    trunk = arena_v3_sub(tall[r->neck >= 0 ? r->neck : r->head].translation, tall[waist].translation);
    q = arena_quat_mul(arena_quat_about(arena_v3(0, 1, 0), twist), arena_quat_mul(arena_quat_about(arena_v3(0, 0, 1), roll),
        arena_quat_about(arena_v3(1, 0, 0), over - atan2f(trunk.z, trunk.y))));
    memcpy(was, pose, sizeof(ArenaBone) * (size_t)r->count);
    at = pose[waist].translation;
    for (b = 0; b < r->count; b++) {
        if (!arena_bone_under(r, b, waist)) continue;
        pose[b].translation = arena_v3_add(at, arena_quat_turn(arena_v3_sub(tall[b].translation, tall[waist].translation), q));
        pose[b].rotation = arena_quat_unit(arena_quat_mul(q, tall[b].rotation));
    }
    level = arena_quat_about(arena_v3(0, 0, 1), -0.35f * roll);
    look = arena_quat_turn(arena_v3(0, 0, 1), arena_quat_mul(pose[r->head].rotation, arena_quat_inverse(r->head_level)));
    tilt = eyes + asinf(fmaxf(-1.0f, fminf(1.0f, look.y)));
    arena_turn_from(r, pose, r->neck, arena_quat_mul(level, arena_quat_about(arena_v3(1, 0, 0), 0.45f * tilt)));
    arena_turn_from(r, pose, r->head, arena_quat_mul(level, arena_quat_about(arena_v3(1, 0, 0), (r->neck >= 0 ? 0.55f : 1.0f) * tilt)));
    if (w >= 0.999f) return;
    for (b = 0; b < r->count; b++) {
        if (!arena_bone_under(r, b, waist)) continue;
        pose[b].translation = arena_v3_lerp(was[b].translation, pose[b].translation, w);
        pose[b].rotation = arena_quat_mix(was[b].rotation, pose[b].rotation, w);
    }
}

/* ---- the eyes ---- */

/* Which way he is looking, as angles: round to his left, and up. */
static inline void arena_look_now(const ArenaRig *r, const ArenaBone *pose, float *round, float *up)
{
    ArenaVec3 look = arena_quat_turn(arena_v3(0, 0, 1), arena_quat_mul(pose[r->head].rotation, arena_quat_inverse(r->head_level)));
    *round = atan2f(look.x, look.z);
    *up = asinf(fmaxf(-1.0f, fminf(1.0f, look.y)));
}
/* Turn neck and head so that he looks `round` and `up`, by weight `w`. The neck does its share; he cannot look further
 * round than ARENA_LOOK_ROUND from the way his chest faces, nor bend his head past what a neck allows. */
#define ARENA_LOOK_ROUND 1.20f
#define ARENA_LOOK_UP 0.65f
#define ARENA_LOOK_DOWN 0.60f
static inline float arena_angle_near(float a)
{
    while (a > ARENA_BODY_PI) a -= 2.0f * ARENA_BODY_PI;
    while (a < -ARENA_BODY_PI) a += 2.0f * ARENA_BODY_PI;
    return a;
}
static inline void arena_look_toward(const ArenaRig *r, ArenaBone *pose, int chest, float round, float up, float w)
{
    ArenaVec3 front;
    float face, now, high, by, lift;
    if (w <= 0.0f || r->head < 0 || r->neck < 0 || chest < 0) return;
    front = arena_quat_turn(arena_v3(0, 0, 1), arena_quat_mul(pose[chest].rotation, arena_quat_inverse(r->tall[chest].rotation)));
    face = atan2f(front.x, front.z);
    round = face + fmaxf(-ARENA_LOOK_ROUND, fminf(ARENA_LOOK_ROUND, arena_angle_near(round - face)));
    up = fmaxf(-ARENA_LOOK_DOWN, fminf(ARENA_LOOK_UP, up));
    arena_look_now(r, pose, &now, &high);
    by = arena_angle_near(round - now) * w;
    lift = (up - high) * w;
    arena_turn_from(r, pose, r->neck, arena_quat_about(arena_v3(0, 1, 0), 0.45f * by));
    arena_turn_from(r, pose, r->head, arena_quat_about(arena_v3(0, 1, 0), 0.55f * by));
    arena_look_now(r, pose, &now, &high);       /* and then up or down, about the line across his face */
    arena_turn_from(r, pose, r->neck, arena_quat_about(arena_v3(cosf(now), 0, -sinf(now)), -0.40f * lift));
    arena_turn_from(r, pose, r->head, arena_quat_about(arena_v3(cosf(now), 0, -sinf(now)), -0.60f * lift));
}

/* ---- a free hand trails behind its wrist ---- */
typedef struct ArenaWrist { ArenaVec3 was, pull; } ArenaWrist;

static inline void arena_wrist_start(ArenaWrist *s, ArenaVec3 hand) { s->was = hand; s->pull = arena_v3(0, 0, 0); }
/* The way the fingers point, given the way the forearm does and where the hand has got to. */
static inline ArenaVec3 arena_wrist_trail(ArenaWrist *s, ArenaVec3 hand, ArenaVec3 finger, float loose, float dt)
{
    ArenaVec3 v = dt > 0.0f ? arena_v3_scale(arena_v3_sub(hand, s->was), 1.0f / dt) : arena_v3(0, 0, 0);
    float fast = arena_v3_length(v);
    if (fast > 9.0f) v = arena_v3_scale(v, 9.0f / fast);
    s->pull = arena_v3_lerp(s->pull, v, 1.0f - expf(-dt / 0.045f));
    s->was = hand;
    return arena_v3_unit(arena_v3_sub(finger, arena_v3_scale(s->pull, 0.085f * loose)));
}

#endif
