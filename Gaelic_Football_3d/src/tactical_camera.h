/*
 * tactical_camera.h — pure, header-only context camera policy for Gaelic Football (#1031, #1033).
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
#ifndef GF_TACTICAL_CAMERA_H
#define GF_TACTICAL_CAMERA_H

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
    float softFovy;         /* damped base lens before hard fit guarantee */
    int inited;             /* 1 once initialised; never reset to 0 mid-match */
    int mode;               /* current TcsContext */
    float modeAge;          /* seconds spent in current mode */
    float ballX, ballZ;     /* where the ball was last step, to notice it being placed */
    int cut;                /* 1 on the step the picture cut instead of moving */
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

/* `has_ball` only means "the selected home player has it". In an AI match anyone can. */
static inline const GamePlayer *tcs_carrier(const GameState *g)
{
    const GamePlayer *c;
    if (g->ball_team < 0 || g->ball_team >= GAME_MATCH_SIDE_COUNT ||
        g->ball_player < 0 || g->ball_player >= GAME_TEAM_SIZE) return NULL;
    c = &g->players[g->ball_team][g->ball_player];
    return c->off ? NULL : c;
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
    {
        const GamePlayer *c = tcs_carrier(g);
        if (c) return tcs_world_of(c->x, 1.0f, c->z);
    }
    return tcs_ball_world(g);
}

static inline int tcs_is_mark_event(const GameState *g)
{
    if (g->mark_play_on) return 1;
    /* mark_clock counts down 15s only while held on mark and remains >0 afterwards in traces;
       fresh-clock (>14.5s) is bounded and never latches possession forever. */
    if (g->mark_clock > 14.5f) return 1;
    if (g->event_time > 1.0f &&
        (g->event == GAME_EVENT_ADVANCED_MARK || g->event == GAME_EVENT_KICKOUT_MARK)) return 1;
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
    if (!tcs_carrier(g) && (b->in_flight || bh > 3.0f) &&
        (bh > 3.0f || hs > 14.0f || g->kickout_in_progress || g->from_kickout)) {
        return TCS_TACTICAL_WIDE;
    }

    /* Crowded loose ground ball contest. */
    if (!tcs_carrier(g) && !b->in_flight && bh < 2.4f) {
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
    if (g->restart_pending) return g->mark_play_on ? "Mark" : tm_restart_label(g->restart_type);
    if (g->event != GAME_EVENT_NONE && g->event_time > 0.0f) {
        switch (g->event) {
        case GAME_EVENT_GOAL:              return "Goal";
        case GAME_EVENT_POINT:             return "Point";
        case GAME_EVENT_TWO_POINT:         return "2-point";
        case GAME_EVENT_WIDE:              return "Wide";
        case GAME_EVENT_ADVANCED_MARK:
        case GAME_EVENT_KICKOUT_MARK:      return "Mark";
        case GAME_EVENT_KICKOUT:           return "Kick-out";
        case GAME_EVENT_FREE:              return "Free";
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
    /* A gantry at the front edge of the near stand's roof, like a real main camera: low enough
     * to look across the pitch (12-25 degrees in most of play), far enough back to hold a passage.
     * The fraction is a player's height on screen. In the owner's match recordings it is 9-11% in the
     * tight shots and 5-6% in the wide ones, with about 12 players in the picture. */
    switch (m) {
    case TCS_TACTICAL_WIDE:
        *yOut = 16.4f; *zOut = 49.5f; *fracOut = 0.067f; *wCtxOut = 0.44f; break;
    case TCS_CLOSE_CONTEST:
        *yOut = 15.6f; *zOut = 49.0f; *fracOut = 0.106f; *wCtxOut = 0.24f; break;
    case TCS_GOAL_RESTART:
        *yOut = 16.0f; *zOut = 49.5f; *fracOut = 0.078f; *wCtxOut = 0.30f; break;
    case TCS_REPLAY_CUTAWAY:
        *yOut = 16.0f; *zOut = 49.0f; *fracOut = 0.130f; *wCtxOut = 0.35f; break;
    case TCS_BROADCAST_FOLLOW:
    default:
        *yOut = 16.0f; *zOut = 49.5f; *fracOut = 0.095f; *wCtxOut = 0.30f; break;
    }
}

/* The safe lane: in front of the near roof (its edge is at z 50.5, y 13.5) and above the crowd. */
#define TCS_LANE_X 46.0f
#define TCS_LANE_Y0 14.2f
#define TCS_LANE_Y1 17.0f
#define TCS_LANE_Z0 46.0f
#define TCS_LANE_Z1 50.0f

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
        return tm_clampf(fdeg, 10.0f, 84.0f);
    }
}

/* Pure camera integrator: advances smooth damped spectator camera by dt seconds.
 * pref is TcsPref (auto selects among named states; manual prefs force their named geometry).
 * Never writes to g. */
#define TCS_AIM_NEAR 1.5f    /* metres nearer than the ball: grass in front, the far stand behind */
#define TCS_CUT_JUMP 6.0f    /* metres in one step: far more than any kick */
#define TCS_ZOOM_HOLD 0.10f  /* the operator leaves the lens alone until it is this far out */
#define TCS_ZOOM_OUT 1.6f    /* fastest easing of the lens, share of itself per second */
static inline void tcs_step_camera(TcsCamState *s, const GameState *g, int pref, float dt)
{
    int mode;
    float yMode, zMode, frac, wCtx;
    float bx = g->ball.x, bz = g->ball.z, bh = g->ball.height;
    float cxS = bx, czS = bz;
    float leadX, leadZ, tx, tz, wA, posX, txW, tyW, tzW, wantFv, fHard, nfv, must = 0.0f, was;
    TcsVec3 ctxW, ballW, desTgt, desPos, dP, prevF, newF;
    TcsVec3 ptsFit[1];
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

    /* The referee moving the ball across the pitch is a cut on television, not a whip pan and a zoom. */
    s->cut = s->inited && hypotf(bx - s->ballX, bz - s->ballZ) > TCS_CUT_JUMP;
    s->ballX = bx;
    s->ballZ = bz;

    ctxW = tcs_context_point(g);
    ballW = tcs_ball_world(g);
    /* Context sim position from context world point (invert W translation). */
    cxS = ctxW.x + GAME_PITCH_LENGTH * 0.5f;
    czS = ctxW.z + GAME_PITCH_WIDTH * 0.5f;
    /* Carrier position in sim when held so BF/GR follow runner cleanly as well as context. */
    wA = wCtx;
    {
        const GamePlayer *cp = tcs_carrier(g);
        if (cp) { cxS = cp->x; czS = cp->z; }
    }

    leadX = tm_clampf(g->ball.velocity_x * 0.45f, -12.0f, 12.0f);
    leadZ = tm_clampf(g->ball.velocity_z * 0.45f, -12.0f, 12.0f);
    {   /* a runner has more to see in front of him than behind */
        const GamePlayer *cp = tcs_carrier(g);
        if (cp) { leadX = cp->vel_x * 1.3f; leadZ = cp->vel_z * 0.6f; }
    }
    /* Landing spot blended in for long flight so receiver + flight both sit inside view. */
    {
        float lx2 = bx, lz2 = bz;
        tm_land_point(bx, bz, bh, g->ball.velocity_x, g->ball.velocity_y, g->ball.velocity_z, &lx2, &lz2);
        if (g->ball.in_flight || bh > 2.5f) {
            cxS = lx2;
            czS = lz2;
        }
    }

    tx = bx * (1.0f - wA) + cxS * wA + leadX * 0.30f;
    tz = bz * (1.0f - wA) + czS * wA + leadZ * 0.30f;
    tx = tm_clampf(tx, 5.0f, GAME_PITCH_LENGTH - 5.0f);
    tz = tm_clampf(tz, 8.5f, GAME_PITCH_WIDTH - 3.0f);
    /* Never look so far ahead of a kick that a tight picture loses the ball behind it. */
    tx = tm_clampf(tx, bx - 11.0f, bx + 11.0f);

    txW = tx - GAME_PITCH_LENGTH * 0.5f;
    tzW = tz - GAME_PITCH_WIDTH * 0.5f;
    tyW = tm_clampf(1.0f + 0.10f * tm_clampf(bh, 0.0f, 8.0f), 1.0f, 2.6f);
    /* Aim a little nearer than the ball: more grass and players, less stand. With play under the
     * camera aim beyond it instead, so the picture still looks across the pitch and not down; less so on the
     * near touchline itself, where the ball would drop to the edge and force the lens wide open. */
    desTgt = tcs_v3(txW, tyW, tzW + TCS_AIM_NEAR - 7.0f * tm_clampf((tzW - 6.0f) / 26.0f, 0.0f, 1.0f) *
                    (1.0f - 0.6f * tm_clampf((tzW - 32.0f) / 8.0f, 0.0f, 1.0f)));

    /* A gantry camera mostly pans; it slides along with about two thirds of the play. */
    posX = txW * 0.68f;
    desPos = tcs_v3(tm_clampf(posX, -TCS_LANE_X, TCS_LANE_X),
                    yMode - (yMode - TCS_LANE_Y0) * tm_clampf((tzW - 6.0f) / 20.0f, 0.0f, 1.0f), zMode);

    {
        float dist = tcs_vlen(tcs_vsub(desPos, desTgt));
        const float PI_F2 = 3.14159265358979323846f;
        float halfH = 0.925f / frac;
        wantFv = 2.0f * atanf(halfH / (dist > 8.0f ? dist : 8.0f)) * (180.0f / PI_F2);
        wantFv = tm_clampf(wantFv, 9.0f, 46.0f);
        /* Open the lens for the landing spot over the flight, not in one frame at the kick. */
        ptsFit[0] = ctxW;
        fHard = tcs_fit_fovy(s->inited && !s->cut ? s->pos : desPos, s->inited && !s->cut ? s->tgt : desTgt, ptsFit, 1, 0.80f, 0.80f);
        if (fHard > 34.0f) fHard = 34.0f;
        if (wantFv < fHard) wantFv = fHard;
        /* See a hard-struck ball coming to the edge of a tight picture and open up before it gets there. */
        ptsFit[0] = tcs_v3(ballW.x + g->ball.velocity_x * 0.45f, ballW.y, ballW.z + g->ball.velocity_z * 0.45f);
        if (s->inited && !g->ball.in_flight) {      /* on the ground too: ease out before it nears the edge */
            fHard = tcs_fit_fovy(s->pos, s->tgt, ptsFit, 1, 0.76f, 0.74f);
            if (fHard > 46.0f) fHard = 46.0f;
            must = fHard;
            if (wantFv < fHard) wantFv = fHard;
        }
        if (g->ball.in_flight && s->inited) {
            fHard = tcs_fit_fovy(s->pos, s->tgt, ptsFit, 1, 0.70f, 0.70f);
            if (fHard > 40.0f) fHard = 40.0f;
            if (wantFv < fHard) wantFv = fHard;
        }
    }

    was = s->inited ? s->fovy : 0.0f;
    if (!s->inited || s->cut) {
        /* The first frame, or a cut: go straight to the wanted picture, already in the safe box. */
        s->pos = desPos;
        s->tgt = desTgt;
        s->softFovy = wantFv;
        s->inited = 1;
        s->mode = mode;
        s->modeAge = 0.0f;
    } else {
        float aPos = 1.0f - expf(-1.8f * dt);
        float aTgt = 1.0f - expf(-(g->ball.in_flight ? 5.0f : 3.6f) * dt);    /* pan harder with a kick */
        /* Out quickly when something would be lost, back in slowly, and not at all for a small difference. */
        float gap = (wantFv - s->softFovy) / s->softFovy;
        float aFv = 1.0f - expf((gap > 0.0f ? -4.0f : -0.6f) * dt);
        float zoomTo = gap > TCS_ZOOM_HOLD ? wantFv - TCS_ZOOM_HOLD * s->softFovy :
                       gap < -TCS_ZOOM_HOLD ? wantFv + TCS_ZOOM_HOLD * s->softFovy : s->softFovy;
        if (zoomTo < must) zoomTo = must;       /* the ball comes first */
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
        newPos.x = tm_clampf(newPos.x, -TCS_LANE_X, TCS_LANE_X);
        newPos.y = tm_clampf(newPos.y, TCS_LANE_Y0, TCS_LANE_Y1);
        newPos.z = tm_clampf(newPos.z, TCS_LANE_Z0, TCS_LANE_Z1);

        s->pos = newPos;
        s->tgt = newTgt;
        s->softFovy += fminf((zoomTo - s->softFovy) * aFv, s->softFovy * TCS_ZOOM_OUT * dt);
        s->softFovy = tm_clampf(s->softFovy, 9.0f, 46.0f);
    }

    /* The ball itself must never leave the picture, so this one is not eased. */
    ptsFit[0] = ballW;
    fHard = tcs_fit_fovy(s->pos, s->tgt, ptsFit, 1, 0.86f, 0.84f);
    nfv = s->softFovy > fHard ? s->softFovy : fHard;
    /* A ball struck hard off the near touchline can ask for a jump: use the room left at the edge and open over a few frames. */
    if (was > 1.0f && !s->cut && nfv > was * (1.0f + 2.4f * dt)) {
        float edge = tcs_fit_fovy(s->pos, s->tgt, ptsFit, 1, 0.95f, 0.95f);
        nfv = was * (1.0f + 2.4f * dt);
        if (nfv < edge) nfv = edge;
    }
    if (nfv > 85.0f) nfv = 85.0f;
    s->fovy = nfv;
}

/* ---- the same gantry when you are playing -------------------------------------------------------
 * A viewer needs the man on the ball; a player also needs the pass he has not picked yet. The camera
 * stands and pans exactly as on television and only the lens is wider: more again while a kick is
 * charging, and enough to keep the man you control in the picture when he is anywhere near play. */
#define TCS_PLAY_WIDEN 1.15f
#define TCS_PLAY_CHARGE 1.5f
#define TCS_PLAY_MAX_FOVY 50.0f     /* past the television lens at its widest (46), so a charge still opens it */
#define TCS_PLAY_NEAR 30.0f     /* metres from the ball within which your man is always kept in */

typedef struct TcsPlayLens { float fovy; int inited; } TcsPlayLens;

static inline float tcs_widen(float fovy, float by)
{
    const float RAD = 3.14159265358979323846f / 180.0f;
    return 2.0f * atanf(tanf(fovy * 0.5f * RAD) * by) / RAD;
}

/* Returns the lens for this frame. `you` is the controlled player's chest in world metres; zoom is the
 * right stick (1 = leave it alone). Never narrower than the camera's own lens unless zoomed in by hand. */
static inline float tcs_play_lens(TcsPlayLens *l, const TcsCamState *cam, const GameState *g,
                                  TcsVec3 you, int charging, float zoom, float dt)
{
    TcsVec3 ball = tcs_ball_world(g), pts[2];
    float want = tcs_widen(cam->softFovy, charging ? TCS_PLAY_CHARGE : TCS_PLAY_WIDEN);
    float dx = you.x - ball.x, dz = you.z - ball.z, need;
    if (want > TCS_PLAY_MAX_FOVY) want = TCS_PLAY_MAX_FOVY;
    want = tcs_widen(want, tm_clampf(zoom, 0.55f, 1.7f));
    if (dx * dx + dz * dz < TCS_PLAY_NEAR * TCS_PLAY_NEAR) {
        need = tcs_fit_fovy(cam->pos, cam->tgt, &you, 1, 0.86f, 0.82f);
        if (need > TCS_PLAY_MAX_FOVY) need = TCS_PLAY_MAX_FOVY;
        if (want < need) want = need;
    }
    if (!l->inited || cam->cut) { l->fovy = want; l->inited = 1; }
    else l->fovy += (want - l->fovy) * (1.0f - expf((want > l->fovy ? -3.0f : -0.9f) * dt));
    pts[0] = ball;
    need = tcs_fit_fovy(cam->pos, cam->tgt, pts, 1, 0.86f, 0.84f);     /* the ball never leaves */
    if (need > 85.0f) need = 85.0f;
    return l->fovy > need ? l->fovy : need;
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

/* ---- close-ups while the ball is dead (#695, #1031) ------------------------------------------
 * As on television: the scorer jogging away, the man who kicked it wide, the man booked, the man brought
 * down. Only in a match being watched, only between the whistle and the next kick, at most one each time,
 * and always back on the gantry before the taker is ready. Reads the match and never writes to it. */
#define TCS_CLOSE_AFTER 0.9f        /* seconds: see the ball over the bar, or the free given, first */
#define TCS_CLOSE_LONGEST 2.6f
#define TCS_CLOSE_LEAST 1.0f
#define TCS_CLOSE_FAR 9.0f          /* metres from the man */

typedef struct TcsCloseUp {
    int team, player;               /* who; team -1 nobody */
    float wait, age;                /* until it starts; since it did */
    float turn;                     /* angle off his face, radians */
    int on, event;
    float event_time;
    TcsVec3 pos, tgt;
    float fovy;
    float hidden;           /* seconds somebody has been standing across him */
} TcsCloseUp;

static inline int tcs_close_dead_ball(const GameState *g)
{
    return g->restart_pending && g->restart_time <= 0.0f && !g->shootout_active && g->restart_type != GAME_RESTART_PENALTY;
}

/* Is somebody else standing in the picture between the lens and him? */
static inline int tcs_close_blocked(const GameState *g, int team, int player, TcsVec3 pos, TcsVec3 tgt)
{
    TcsVec3 line = tcs_vsub(tgt, pos);
    float len2 = line.x * line.x + line.z * line.z;
    int k;
    for (k = 0; k <= 2 * GAME_TEAM_SIZE; k++) {
        int ref = k == 2 * GAME_TEAM_SIZE;
        const GamePlayer *p = ref ? NULL : &g->players[k / GAME_TEAM_SIZE][k % GAME_TEAM_SIZE];
        TcsVec3 at;
        float u, dx, dz;
        if (!ref && (p->off || (k / GAME_TEAM_SIZE == team && k % GAME_TEAM_SIZE == player))) continue;
        at = ref ? tcs_world_of(g->referee.x, 0.0f, g->referee.z) : tcs_world_of(p->x, 0.0f, p->z);
        u = len2 > 0.01f ? ((at.x - pos.x) * line.x + (at.z - pos.z) * line.z) / len2 : 0.0f;
        if (u < -0.05f || u > 0.93f) continue;
        dx = pos.x + line.x * u - at.x;
        dz = pos.z + line.z * u - at.z;
        if (dx * dx + dz * dz < 0.9f * 0.9f) return 1;
    }
    return 0;
}

/* Returns 1 while the close-up is the picture. */
static inline int tcs_close_step(TcsCloseUp *c, const GameState *g, float dt)
{
    const GamePlayer *p;
    TcsVec3 man, want;
    int fresh = g->event != GAME_EVENT_NONE && ((int)g->event != c->event || g->event_time > c->event_time + 0.05f);
    c->event = (int)g->event;
    c->event_time = g->event_time;
    if (fresh) {
        int team = -1, player = -1;
        switch (g->event) {
        case GAME_EVENT_POINT: case GAME_EVENT_TWO_POINT: case GAME_EVENT_GOAL: case GAME_EVENT_WIDE:
            team = g->last_release_team; player = g->last_release_player; break;
        case GAME_EVENT_YELLOW_CARD: case GAME_EVENT_BLACK_CARD: case GAME_EVENT_RED_CARD:
            team = g->card_team; player = g->card_player; break;
        case GAME_EVENT_FOUL_TACKLE: case GAME_EVENT_TACKLE_BEHIND: case GAME_EVENT_TACKLE_SHOULDER:
            team = g->prev_ball_team; player = g->prev_ball_player; break;
        default: break;
        }
        if (team >= 0 && team < 2 && player >= 0 && player < GAME_TEAM_SIZE && !g->players[team][player].off) {
            c->team = team;
            c->player = player;
            c->wait = TCS_CLOSE_AFTER;
            c->age = 0.0f;
            c->on = 0;
        }
    }
    if (c->team < 0) return 0;
    p = &g->players[c->team][c->player];
    if (!tcs_close_dead_ball(g) || p->off || (c->on && c->age >= TCS_CLOSE_LONGEST)) {
        if (c->on || c->wait <= 0.0f || !g->restart_pending) { c->team = -1; c->on = 0; return 0; }
    }
    man = tcs_world_of(p->x, p->action == GAME_ACT_FALL ? 0.75f : 1.12f, p->z);
    if (!c->on) {
        int k;
        float face = atan2f(p->facing_x, p->facing_z);
        static const float turn[4] = { 0.55f, -0.55f, 1.05f, -1.05f };
        c->wait -= dt;
        if (c->wait > 0.0f || !tcs_close_dead_ball(g)) return 0;
        for (k = 0; k < 4; k++) {       /* from in front, a little to one side, with nobody in the way */
            float a = face + turn[k];
            c->pos = tcs_v3(man.x + sinf(a) * TCS_CLOSE_FAR, 1.75f, man.z + cosf(a) * TCS_CLOSE_FAR);
            if (fabsf(c->pos.x) < GAME_PITCH_LENGTH * 0.5f + 3.0f && fabsf(c->pos.z) < GAME_PITCH_WIDTH * 0.5f + 2.0f &&
                !tcs_close_blocked(g, c->team, c->player, c->pos, man)) break;
        }
        if (k == 4) { c->team = -1; return 0; }
        c->turn = turn[k];
        c->tgt = man;
        c->on = 1;
        c->age = 0.0f;
        c->hidden = 0.0f;
    }
    c->age += dt;
    c->hidden = tcs_close_blocked(g, c->team, c->player, c->pos, man) ? c->hidden + dt : 0.0f;
    if (c->hidden > 0.6f && c->age > 1.0f) { c->team = -1; c->on = 0; return 0; }       /* there is nothing to see of him: back to the pitch */
    {       /* he usually turns away to jog back: come round slowly to keep his face in the picture */
        float now = atan2f(c->pos.x - man.x, c->pos.z - man.z), off = atan2f(p->facing_x, p->facing_z) + c->turn - now;
        off -= 6.2831853f * floorf((off + 3.1415927f) / 6.2831853f);
        off = tm_clampf(off, -0.9f * dt, 0.9f * dt);
        want = tcs_v3(man.x + sinf(now + off) * TCS_CLOSE_FAR, 0.0f, man.z + cosf(now + off) * TCS_CLOSE_FAR);
        {
            float far = sqrtf((c->pos.x - man.x) * (c->pos.x - man.x) + (c->pos.z - man.z) * (c->pos.z - man.z));
            c->pos.x = man.x + sinf(now + off) * far;
            c->pos.z = man.z + cosf(now + off) * far;
        }
    }
    want.y = 1.75f;
    c->pos = tcs_vlerp(c->pos, want, 1.0f - expf(-1.6f * dt));      /* walks with him, loosely */
    c->tgt = tcs_vlerp(c->tgt, man, 1.0f - expf(-9.0f * dt));
    {
        float d = tcs_vlen(tcs_vsub(c->tgt, c->pos));
        c->fovy = 2.0f * atanf(1.30f / (d > 3.0f ? d : 3.0f)) * 57.29578f;      /* head to boot, with room */
    }
    return 1;
}

#endif /* GF_TACTICAL_CAMERA_H */
