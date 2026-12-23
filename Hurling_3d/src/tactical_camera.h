/*
 * tactical_camera.h — pure, header-only context camera policy for Hurling (#1033).
 *
 * Read-only presentation planner: never included by game.c or sim-lib objects. Takes
 * `const GameState *`, calls no RNG, and touches no GameInput, rules, AI or sim hash fields.
 * Coordinates in TcsCamState are WORLD coordinates matching main.c W(x,y,z) = (x-70, y, z-42.5).
 *
 * Five named context states (TcsContext 0..4), never added to CAM_NAMES:
 *   tactical-wide, broadcast-follow, close-contest, goal-restart, replay-cutaway.
 * Four manual preferences (TcsPref 0..3), default TCS_PREF_AUTO:
 *   auto, broadcast, tactical, close action.
 */
#ifndef HUR_TACTICAL_CAMERA_H
#define HUR_TACTICAL_CAMERA_H

#include "tactical_map.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

typedef enum TcsContext {
    TCS_TACTICAL_WIDE = 0,
    TCS_BROADCAST_FOLLOW = 1,
    TCS_CLOSE_CONTEST = 2,
    TCS_GOAL_RESTART = 3,
    TCS_REPLAY_CUTAWAY = 4,
    TCS_CONTEXT_COUNT = 5
} TcsContext;

typedef enum TcsPref {
    TCS_PREF_AUTO = 0,
    TCS_PREF_BROADCAST = 1,
    TCS_PREF_TACTICAL = 2,
    TCS_PREF_CLOSE = 3,
    TCS_PREF_COUNT = 4
} TcsPref;

typedef struct TcsVec3 {
    float x, y, z;
} TcsVec3;

typedef struct TcsCamState {
    TcsVec3 pos, tgt;       /* world metres */
    float fovy;             /* applied vertical FOV degrees (>= fHard fit) */
    float flightAge; /* seconds since the ball left the striker */
    float softFovy;         /* damped base lens before hard fit guarantee */
    int inited;             /* 1 once initialised; never reset to 0 mid-match */
    int mode;               /* current TcsContext */
    float modeAge;          /* seconds spent in current mode */
} TcsCamState;

static inline TcsVec3 tcs_v3(float x, float y, float z) { TcsVec3 v = { x, y, z }; return v; }
static inline TcsVec3 tcs_vadd(TcsVec3 a, TcsVec3 b) { return tcs_v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline TcsVec3 tcs_vsub(TcsVec3 a, TcsVec3 b) { return tcs_v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline TcsVec3 tcs_vscale(TcsVec3 a, float s) { return tcs_v3(a.x * s, a.y * s, a.z * s); }
static inline float tcs_vdot(TcsVec3 a, TcsVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline TcsVec3 tcs_vcross(TcsVec3 a, TcsVec3 b)
{
    return tcs_v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float tcs_vlen(TcsVec3 a) { return sqrtf(tcs_vdot(a, a)); }
static inline TcsVec3 tcs_vnorm(TcsVec3 a)
{
    float l = tcs_vlen(a);
    return l > 1e-6f ? tcs_vscale(a, 1.0f / l) : tcs_v3(0.0f, -1.0f, 0.0f);
}
static inline TcsVec3 tcs_vlerp(TcsVec3 a, TcsVec3 b, float t)
{
    return tcs_v3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

static inline const char *tcs_context_name(int m)
{
    switch (m) {
    case TCS_TACTICAL_WIDE:    return "tactical-wide";
    case TCS_BROADCAST_FOLLOW: return "broadcast-follow";
    case TCS_CLOSE_CONTEST:    return "close-contest";
    case TCS_GOAL_RESTART:     return "goal-restart";
    case TCS_REPLAY_CUTAWAY:   return "replay-cutaway";
    default:                   return "broadcast-follow";
    }
}

static inline const char *tcs_pref_name(int p)
{
    switch (p) {
    case TCS_PREF_BROADCAST: return "broadcast";
    case TCS_PREF_TACTICAL:  return "tactical";
    case TCS_PREF_CLOSE:     return "close action";
    case TCS_PREF_AUTO:
    default:                 return "auto";
    }
}

static inline int tcs_pref_next(int p)
{
    return (p + 1) % TCS_PREF_COUNT;
}

static inline TcsVec3 tcs_world_of(float sx, float sy, float sz)
{
    return tcs_v3(sx - GAME_PITCH_LENGTH * 0.5f, sy, sz - GAME_PITCH_WIDTH * 0.5f);
}

static inline TcsVec3 tcs_ball_world(const GameState *g)
{
    float by = g->ball.height;
    if (by < 0.15f) by = 0.15f;
    return tcs_world_of(g->ball.x, by, g->ball.z);
}

/* Context anchor (world coords): landing spot for airborne kicks, carrier on ground. */
static inline TcsVec3 tcs_context_point(const GameState *g)
{
    float lx, lz;
    if (g->ball.in_flight || g->ball.height > 2.5f) {
        tm_land_point(g->ball.x, g->ball.z, g->ball.height,
                      g->ball.velocity_x, g->ball.velocity_y, g->ball.velocity_z, &lx, &lz);
        return tcs_world_of(lx, 0.5f, lz);
    }
    if (g->has_ball && g->ball_team >= 0 && g->ball_team < GAME_MATCH_SIDE_COUNT &&
        g->ball_player >= 0 && g->ball_player < GAME_TEAM_SIZE &&
        g->players[g->ball_team][g->ball_player].off == 0) {
        const GamePlayer *c = &g->players[g->ball_team][g->ball_player];
        return tcs_world_of(c->x, 1.0f, c->z);
    }
    return tcs_ball_world(g);
}

static inline int tcs_is_mark_event(const GameState *g)
{
    if (g->mark_play_on) return 1;
    /* mark_clock counts down 15s only while held on mark and remains >0 afterwards in traces;
       fresh-clock (>14.5s) is bounded and never latches possession forever. */
    if (g->mark_clock > 14.5f) return 1;
    if (g->event_time > 1.0f && g->event == GAME_EVENT_KICKOUT_MARK) return 1;
    return 0;
}

/* Pure live auto context among TW / BF / CC / GR (never returns replay-cutaway). */
static inline int tcs_auto_context(const GameState *g)
{
    const GameBall *b = &g->ball;
    float bx = b->x, bz = b->z, bh = b->height;
    float hs = sqrtf(b->velocity_x * b->velocity_x + b->velocity_z * b->velocity_z);
    float cz = GAME_PITCH_WIDTH * 0.5f;
    int onPitchNearLoose = 0;

    if (g->restart_pending || g->penalty_active) return TCS_GOAL_RESTART;
    if (tcs_is_mark_event(g)) return TCS_CLOSE_CONTEST;

    /* Goalmouth contest (only when kickout taker is not simply standing in square on a restart). */
    if ((bx < 14.0f || bx > GAME_PITCH_LENGTH - 14.0f) &&
        fabsf(bz - cz) < 14.0f && !g->kickout_in_progress) {
        return TCS_CLOSE_CONTEST;
    }

    /* Long flight / kick-out / high ball in the air: keep flight & receiving lane readable. */
    if (!g->has_ball && (b->in_flight || bh > 3.0f) &&
        (bh > 3.0f || hs > 14.0f || g->kickout_in_progress || g->from_kickout)) {
        return TCS_TACTICAL_WIDE;
    }

    /* Crowded loose ground ball contest. */
    if (!g->has_ball && !b->in_flight && bh < 2.4f) {
        int t, i;
        for (t = 0; t < GAME_MATCH_SIDE_COUNT; t++) {
            for (i = 0; i < GAME_TEAM_SIZE; i++) {
                const GamePlayer *p = &g->players[t][i];
                float dx, dz;
                if (p->off) continue;
                dx = p->x - bx; dz = p->z - bz;
                if (dx * dx + dz * dz <= 7.5f * 7.5f) onPitchNearLoose++;
            }
        }
        if (onPitchNearLoose >= 7) return TCS_CLOSE_CONTEST;
    }

    return TCS_BROADCAST_FOLLOW;
}

/* Pure deterministic mode chooser for fixed (g, pref, prevMode, modeAge). */
static inline int tcs_select(const GameState *g, int pref, int prevMode, float modeAge)
{
    int want;
    float minDwellMode;
    switch (pref) {
    case TCS_PREF_BROADCAST: return TCS_BROADCAST_FOLLOW;
    case TCS_PREF_TACTICAL:  return TCS_TACTICAL_WIDE;
    case TCS_PREF_CLOSE:     return TCS_CLOSE_CONTEST;
    default: break;
    }
    want = tcs_auto_context(g);
    if (want == TCS_GOAL_RESTART) return TCS_GOAL_RESTART; /* immediate real restart entry */
    /* Prompt exit out of goal-restart / replay state as soon as context is no longer restart:
     * never linger on an empty goal-line view once play resumes. */
    if (prevMode == TCS_GOAL_RESTART || prevMode == TCS_REPLAY_CUTAWAY ||
        prevMode < 0 || prevMode >= TCS_CONTEXT_COUNT) {
        return (want >= TCS_TACTICAL_WIDE && want <= TCS_CLOSE_CONTEST) ? want : TCS_BROADCAST_FOLLOW;
    }
    minDwellMode = (prevMode == TCS_TACTICAL_WIDE && (g->ball.in_flight || g->ball.height > 3.0f))
                   ? 0.45f : 0.6f;
    if (modeAge < minDwellMode) return prevMode;
    if (want < TCS_TACTICAL_WIDE || want > TCS_CLOSE_CONTEST) return TCS_BROADCAST_FOLLOW;
    return want;
}

/* Exact string drawn as the single bottom-left context line by drawSpectatorHUD.
 * Returns a static literal or "" (hide line). No control hints, no routine disposal spam. */
static inline const char *tcs_context_label(const GameState *g, int isReplay, int isHalfTime, int isFullTime)
{
    if (isFullTime) return "Full-time";
    if (isHalfTime) return "Half-time";
    if (isReplay) return "Replay";
    if (g->restart_pending) return tm_restart_label(g->restart_type);
    if (g->event != GAME_EVENT_NONE && g->event_time > 0.0f) {
        switch (g->event) {
        case GAME_EVENT_GOAL:              return "Goal";
        case GAME_EVENT_POINT:             return "Point";
        case GAME_EVENT_WIDE:              return "Wide";
        case GAME_EVENT_KICKOUT_MARK:      return "Mark";
        case GAME_EVENT_KICKOUT:           return "Puck-out";
        case GAME_EVENT_FREE:              return "Free";
        case GAME_EVENT_65M_FREE:          return "65m free";
        case GAME_EVENT_BLACK_CARD:
        case GAME_EVENT_BLACK_PENALTY:     return "Black card";
        case GAME_EVENT_YELLOW_CARD:       return "Yellow card";
        case GAME_EVENT_RED_CARD:
        case GAME_EVENT_SECOND_YELLOW:     return "Red card";
        default: break; /* GAME_EVENT_KICKED / routine disposals intentionally yield "" */
        }
    }
    if (g->advantage_time > 0.0f) return "Advantage";
    return "";
}

static inline void tcs_mode_params(int m, float *yOut, float *zOut, float *fracOut, float *wCtxOut)
{
    /* A TV gantry on the front edge of the near stand's roof (roof edge: z 50.5, y 13.5).  The camera used to stand
     * on the sideline 23 m up, which tipped it to 49 degrees at the median and 75 at worst; players read as helmets
     * from above.  Fractions are the target player height on screen: TV match footage is about 8 to 12%.
     * The modes stay close together: a calm picture that shows the play around the ball, not one that keeps zooming. */
    switch (m) {
    case TCS_TACTICAL_WIDE:
        *yOut = 18.6f; *zOut = 50.0f; *fracOut = 0.075f; *wCtxOut = 0.44f; break;
    case TCS_CLOSE_CONTEST:
        *yOut = 15.0f; *zOut = 50.0f; *fracOut = 0.105f; *wCtxOut = 0.24f; break;
    case TCS_GOAL_RESTART:
        *yOut = 16.6f; *zOut = 50.0f; *fracOut = 0.095f; *wCtxOut = 0.30f; break;
    case TCS_REPLAY_CUTAWAY:
        *yOut = 16.0f; *zOut = 50.0f; *fracOut = 0.115f; *wCtxOut = 0.35f; break;
    case TCS_BROADCAST_FOLLOW:
    default:
        *yOut = 16.2f; *zOut = 50.0f; *fracOut = 0.088f; *wCtxOut = 0.30f; break;
    }
}

/* Closed-form vertical FOV needed so every point in pts[0..n-1] projects within |ndc.x|<=mx, |ndc.y|<=my
 * at the given (pos, tgt) with 16:9 aspect. Pure pinhole projection consistent with raylib camera. */
static inline float tcs_fit_fovy(TcsVec3 pos, TcsVec3 tgt, const TcsVec3 *pts, int n, float mx, float my)
{
    const float PI_F = 3.14159265358979323846f;
    TcsVec3 F = tcs_vsub(tgt, pos);
    TcsVec3 R, U, worldUp = tcs_v3(0.0f, 1.0f, 0.0f);
    float needTan = 0.0f;
    int i, any = 0;
    if (tcs_vlen(F) < 0.01f) return 45.0f;
    F = tcs_vnorm(F);
    R = tcs_vcross(F, worldUp);
    if (tcs_vlen(R) < 0.05f) R = tcs_v3(1.0f, 0.0f, 0.0f);
    R = tcs_vnorm(R);
    U = tcs_vnorm(tcs_vcross(R, F));
    for (i = 0; i < n; i++) {
        TcsVec3 v = tcs_vsub(pts[i], pos);
        float zc = tcs_vdot(v, F);
        float xc, yc, t1, t2;
        if (zc < 1.0f) return 78.0f; /* point right on/behind lens -> widen decisively */
        xc = tcs_vdot(v, R);
        yc = tcs_vdot(v, U);
        t1 = fabsf(yc) / (zc * my);
        t2 = fabsf(xc) / (zc * mx * (16.0f / 9.0f));
        if (t1 > needTan) needTan = t1;
        if (t2 > needTan) needTan = t2;
        any = 1;
    }
    (void)any;
    {
        float fdeg = 2.0f * atanf(needTan) * (180.0f / PI_F);
        return tm_clampf(fdeg, 11.0f, 84.0f);
    }
}

/* Pure camera integrator: advances smooth damped spectator camera by dt seconds.
 * pref is TcsPref (auto selects among named states; manual prefs force their named geometry).
 * Never writes to g. */
static inline void tcs_step_camera(TcsCamState *s, const GameState *g, int pref, float dt)
{
    int mode;
    float yMode, zMode, frac, wCtx;
    float bx = g->ball.x, bz = g->ball.z, bh = g->ball.height;
    float cxS = bx, czS = bz;
    float leadX, leadZ, tx, tz, wA, posX, txW, tyW, tzW, wantFv, fHard, nfv;
    TcsVec3 ctxW, ballW, desTgt, desPos, dP, prevF, newF;
    TcsVec3 ptsFit[2];
    float follow;
    const float PI_F = 3.14159265358979323846f;

    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.25f) dt = 0.25f;

    mode = tcs_select(g, pref, s->mode, s->inited ? s->modeAge : 0.0f);
    if (!s->inited || mode != s->mode) {
        if (s->inited) s->modeAge = 0.0f;
    } else {
        s->modeAge += dt;
    }
    s->mode = mode;
    tcs_mode_params(mode, &yMode, &zMode, &frac, &wCtx);

    /* Stay on the striker for a beat, as a TV operator does, then ease out to where the ball will land.  It used to
     * zoom out within one frame of the strike, so nobody saw the follow-through. */
    s->flightAge = (!g->has_ball && (g->ball.in_flight || bh > 2.5f)) ? s->flightAge + dt : 0.0f;
    follow = tm_clampf((s->flightAge - 0.25f) / 0.90f, 0.0f, 1.0f);
    follow = (g->has_ball || !s->inited) ? 1.0f : follow * follow * (3.0f - 2.0f * follow);
    ballW = tcs_ball_world(g);
    ctxW = s->flightAge > 0.0f ? tcs_vlerp(ballW, tcs_context_point(g), follow) : tcs_context_point(g);
    /* Context sim position from context world point (invert W translation). */
    cxS = ctxW.x + GAME_PITCH_LENGTH * 0.5f;
    czS = ctxW.z + GAME_PITCH_WIDTH * 0.5f;
    /* Carrier position in sim when held so BF/GR follow runner cleanly as well as context. */
    if (g->has_ball && g->ball_team >= 0 && g->ball_team < GAME_MATCH_SIDE_COUNT &&
        g->ball_player >= 0 && g->ball_player < GAME_TEAM_SIZE &&
        g->players[g->ball_team][g->ball_player].off == 0) {
        const GamePlayer *cp = &g->players[g->ball_team][g->ball_player];
        cxS = cp->x;
        czS = cp->z;
        wA = wCtx;
    } else { wA = wCtx; }

    leadX = tm_clampf(g->ball.velocity_x * 0.45f, -12.0f, 12.0f);
    leadZ = tm_clampf(g->ball.velocity_z * 0.45f, -12.0f, 12.0f);
    /* Landing spot blended in for long flight so receiver + flight both sit inside view. */
    {
        float lx2 = bx, lz2 = bz;
        tm_land_point(bx, bz, bh, g->ball.velocity_x, g->ball.velocity_y, g->ball.velocity_z, &lx2, &lz2);
        if (g->ball.in_flight || bh > 2.5f) {
            float w = s->flightAge > 0.0f ? follow : 1.0f;
            cxS = bx + (lx2 - bx) * w;
            czS = bz + (lz2 - bz) * w;
            leadX *= w;
            leadZ *= w;
        }
    }

    tx = bx * (1.0f - wA) + cxS * wA + leadX * 0.30f;
    tz = bz * (1.0f - wA) + czS * wA + leadZ * 0.30f;
    tx = tm_clampf(tx, 5.0f, GAME_PITCH_LENGTH - 5.0f);
    tz = tm_clampf(tz, 8.5f, GAME_PITCH_WIDTH - 8.5f); /* world tz in [-34, +34] inside [-38,40] */

    txW = tx - GAME_PITCH_LENGTH * 0.5f;
    tzW = tz - GAME_PITCH_WIDTH * 0.5f;
    tyW = tm_clampf(1.0f + 0.10f * tm_clampf(bh, 0.0f, 8.0f), 1.0f, 2.6f);
    desTgt = tcs_v3(txW, tyW, tzW);

    posX = tm_clampf(txW * 0.92f, -48.0f, 48.0f);
    /* Play under the gantry: slide towards halfway and look along the line instead of straight down. */
    {
        float near = tm_clampf((tzW - 2.0f) / 28.0f, 0.0f, 1.0f);
        posX -= 24.0f * near * near * (3.0f - 2.0f * near) * tanhf(txW / 7.0f);
    }
    /* step forward of the roof edge as well, or it comes into the side of the picture */
    desPos = tcs_v3(posX, yMode, zMode - 5.5f * tm_clampf((tzW - 2.0f) / 28.0f, 0.0f, 1.0f));
    /* Hard safe box clamp on desired pose: |x|<=48 (<=56 test), y in [14.5,20], z in [44,50.3]. */
    desPos.x = tm_clampf(desPos.x, -48.0f, 48.0f);
    desPos.y = tm_clampf(desPos.y, 14.5f, 20.0f);
    desPos.z = tm_clampf(desPos.z, 44.0f, 50.3f);

    {
        float dist = tcs_vlen(tcs_vsub(desPos, desTgt));
        const float PI_F2 = 3.14159265358979323846f;
        float halfH = 0.925f / frac;
        dist = 0.45f * dist + 0.55f * 58.0f;    /* a real lens is not re-zoomed for every metre: far play looks a bit smaller */
        wantFv = 2.0f * atanf(halfH / dist) * (180.0f / PI_F2);
        wantFv = tm_clampf(wantFv, 11.0f, 46.0f);
    }

    if (!s->inited) {
        /* One-time initialisation on very first frame (before anything is drawn), already in safe box. */
        s->pos = desPos;
        s->tgt = desTgt;
        s->softFovy = wantFv;
        s->inited = 1;
        s->mode = mode;
        s->modeAge = 0.0f;
    } else {
        float aPos = 1.0f - expf(-2.8f * dt);
        float aTgt = 1.0f - expf(-4.2f * dt);
        float aFv = 1.0f - expf(-1.1f * dt);
        TcsVec3 newPos = tcs_vlerp(s->pos, desPos, aPos);
        TcsVec3 newTgt = tcs_vlerp(s->tgt, desTgt, aTgt);

        /* Speed cap < 38 m/s (cap at 26 m/s) on camera position. */
        dP = tcs_vsub(newPos, s->pos);
        {
            float lenP = tcs_vlen(dP);
            float maxStep = 26.0f * dt;
            if (lenP > maxStep && lenP > 1e-6f) newPos = tcs_vadd(s->pos, tcs_vscale(dP, maxStep / lenP));
        }
        /* Angular cap < 180 deg/s (cap at 80 deg/s) on forward direction (tgt - pos). */
        prevF = tcs_vnorm(tcs_vsub(s->tgt, s->pos));
        newF = tcs_vnorm(tcs_vsub(newTgt, newPos));
        {
            float dot = tm_clampf(tcs_vdot(prevF, newF), -1.0f, 1.0f);
            float angDeg = acosf(dot) * (180.0f / PI_F);
            float maxAng = 80.0f * dt;
            if (angDeg > maxAng && angDeg > 1e-4f) {
                /* Slerp along great arc between prevF and newF up to maxAng. */
                {
                    float th = acosf(dot) * (PI_F / 180.0f);
                    float sinTh = sinf(th);
                    float f0 = sinf((1.0f - maxAng / angDeg) * th) / sinTh;
                    float f1 = sinf((maxAng / angDeg) * th) / sinTh;
                    newF = tcs_vnorm(tcs_vadd(tcs_vscale(prevF, f0), tcs_vscale(newF, f1)));
                }
                {
                    float dirDist = tcs_vlen(tcs_vsub(newTgt, newPos));
                    if (dirDist < 18.0f) dirDist = 18.0f;
                    newTgt = tcs_vadd(newPos, tcs_vscale(newF, dirDist));
                }
            }
        }
        /* Final target inside spec L72 box (tx in [-72,72], tz in [-38,40], ty in [0.8,4]). */
        newTgt.x = tm_clampf(newTgt.x, -68.0f, 68.0f);
        newTgt.z = tm_clampf(newTgt.z, -37.5f, 38.0f);
        newTgt.y = tm_clampf(newTgt.y, 0.9f, 3.5f);
        /* Hard position box convex clamp (no-op on convex damp except after slerp, still inside box). */
        newPos.x = tm_clampf(newPos.x, -48.0f, 48.0f);
        newPos.y = tm_clampf(newPos.y, 14.5f, 20.0f);
        newPos.z = tm_clampf(newPos.z, 44.0f, 50.3f);

        s->pos = newPos;
        s->tgt = newTgt;
        s->softFovy += (wantFv - s->softFovy) * aFv;
        s->softFovy = tm_clampf(s->softFovy, 11.0f, 46.0f);
    }

    /* Ball point fitted is the exact tcs_ball_world (max(0.15, bh)) so ball NDC always fits. */
    ptsFit[0] = ballW;
    ptsFit[1] = ctxW;
    fHard = tcs_fit_fovy(s->pos, s->tgt, ptsFit, 2, 0.72f, 0.68f);
    nfv = s->softFovy > fHard ? s->softFovy : fHard;
    if (nfv > 85.0f) nfv = 85.0f;
    if (s->fovy > 0.0f && nfv < s->fovy - 40.0f * dt) nfv = s->fovy - 40.0f * dt; /* no snap back in either */
    s->fovy = nfv;
}


/* ---- #695 broadcast lower-third score card (pure, driven by score data) ----
 * Detects goal/point changes between snapshots and raises a timed card the
 * spectator HUD draws in place of the one context line. Presentation only:
 * reads score fields, never writes sim state. */
#define TCS_CARD_TTL 4.5f

typedef struct {
    float ttl;
    int team; /* 0 = home/first team, 1 = away/second team, -1 = none */
    char title[20];
    char sub[72];
} TcsCard;

static inline void tcs_card_init(TcsCard *c)
{
    c->ttl = 0.0f;
    c->team = -1;
    c->title[0] = '\0';
    c->sub[0] = '\0';
}

static inline int tcs_card_active(const TcsCard *c)
{
    return c->ttl > 0.0f;
}

static inline void tcs_card_step(TcsCard *c, float dt)
{
    if (c->ttl > 0.0f) {
        c->ttl -= dt;
        if (c->ttl < 0.0f) c->ttl = 0.0f;
    }
}

/* Compare previous/current scores; raise (or replace) the card on the first
 * goal found, else the first point. Returns 1 when a card was triggered. */
static inline int tcs_card_on_scores(TcsCard *c, const int prevG[2], const int prevP[2],
                                     const int curG[2], const int curP[2],
                                     const char *name0, const char *name1)
{
    int kind, team;
    for (kind = 0; kind < 2; kind++) {
        for (team = 0; team < 2; team++) {
            const char *nm = (team == 0) ? name0 : name1;
            if (kind == 0 && curG[team] > prevG[team]) {
                c->team = team;
                c->ttl = TCS_CARD_TTL;
                snprintf(c->title, sizeof c->title, "GOAL");
                snprintf(c->sub, sizeof c->sub, "%s %d-%02d (%d)", nm, curG[team], curP[team], curG[team] * 3 + curP[team]);
                return 1;
            }
            if (kind == 1 && curP[team] > prevP[team]) {
                c->team = team;
                c->ttl = TCS_CARD_TTL;
                snprintf(c->title, sizeof c->title, "POINT");
                snprintf(c->sub, sizeof c->sub, "%s %d-%02d (%d)", nm, curG[team], curP[team], curG[team] * 3 + curP[team]);
                return 1;
            }
        }
    }
    return 0;
}

#endif /* HUR_TACTICAL_CAMERA_H */
