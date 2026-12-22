/*
 * tactical_map.h — pure, header-only tactical map contract for Gaelic Football (#1031, #1033).
 *
 * Read-only presentation layer: never included by game.c or sim-lib objects, never mutates
 * GameState, GameInput or directional pass-assist state, never calls RNG.
 * Coordinates come straight from authoritative simulation positions (x in [0,140] goal-to-goal,
 * z in [0,85] touchline-to-touchline) into a fixed screen box:
 *   mx = rx + (x / 140) * rw    (x = 0 on left, x = 140 on right — never mirrored!)
 *   my = ry + (z / 85) * rh     (z = 0 at top, z = 85 at bottom)
 * Orientation never depends on half, attacking team, or camera pose.
 */
#ifndef GF_TACTICAL_MAP_H
#define GF_TACTICAL_MAP_H

#include "game.h"
#include <math.h>
#include <string.h>

#define TM_MAP_W 150.0f
#define TM_MAP_H 91.0f /* round(150 * 85 / 140) = 91.07 -> 91 */
#define TM_MAP_MARGIN 10.0f

typedef struct TmPoint {
    float x;
    float y;
} TmPoint;

typedef struct TmPlayerDot {
    float sx, sy;      /* screen px in map box */
    float x, z;        /* authoritative sim coords */
    int team;          /* 0 or 1 */
    int index;         /* player slot [0, GAME_TEAM_SIZE) */
} TmPlayerDot;

typedef struct TmMapModel {
    float rx, ry, rw, rh;
    TmPlayerDot players[GAME_MATCH_SIDE_COUNT * GAME_TEAM_SIZE];
    int playerCount;
    int teamCounts[GAME_MATCH_SIDE_COUNT];
    float ballX, ballZ;      /* sim ball */
    float ballU, ballV;      /* ball UV in [0,1] over pitch */
    float ballPxX, ballPxY;  /* map screen px */
    int carrierTeam;         /* -1 when nobody holds ball on pitch */
    int carrierIndex;        /* -1 when none */
    int carrierDotIdx;       /* index into players[] or -1 */
    int restartPending;      /* 1 when game.restart_pending */
    int restartType;         /* GameRestart when restart_pending, else 0 */
    float restartPxX, restartPxY;
    int landingVisible;      /* airborne ball -> landing cross */
    float landSimX, landSimZ;
    float landPxX, landPxY;
    /* Human-only rings (always -1 in spectator build model) */
    int humanSelectedDotIdx;
    int humanAssistDotIdx;
    /* Law line positions in sim x (halfway line at 70 drawn separately via tm_halfway_x) */
    float lawLines[6];
    int lawLineCount;
} TmMapModel;

static inline float tm_clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline void tm_default_rect(float screenW, float screenH,
                                   float *rx, float *ry, float *rw, float *rh)
{
    *rw = TM_MAP_W;
    *rh = TM_MAP_H;
    *rx = screenW - TM_MAP_W - TM_MAP_MARGIN;
    *ry = screenH - TM_MAP_H - TM_MAP_MARGIN;
}

/* Fixed full-pitch mapping: sim (x, z) -> map pixel. Never mirrored by half or camera yaw. */
static inline void tm_point(float x, float z, float rx, float ry, float rw, float rh,
                            float *mx, float *my)
{
    *mx = rx + (x / GAME_PITCH_LENGTH) * rw;
    *my = ry + (z / GAME_PITCH_WIDTH) * rh;
}

static inline int tm_point_in_bounds(float x, float z)
{
    return (x >= 0.0f && x <= GAME_PITCH_LENGTH &&
            z >= 0.0f && z <= GAME_PITCH_WIDTH) ? 1 : 0;
}

static inline int tm_point_in_box(float mx, float my, float rx, float ry, float rw, float rh)
{
    return (mx >= rx - 0.05f && mx <= rx + rw + 0.05f &&
            my >= ry - 0.05f && my <= ry + rh + 0.05f) ? 1 : 0;
}

/* Team 0 attacks +x (x=140, right end); team 1 attacks -x (x=0, left end). */
static inline float tm_attack_dir_x(int team)
{
    return team == 0 ? 1.0f : -1.0f;
}

/* Tiny arrow tip position in end margins, direction (+1 right, -1 left). Kept near the top corners
 * so player dots (drawn afterwards) are never covered by arrow glyphs. */
static inline void tm_attack_arrow(int team, float rx, float ry, float rw, float rh,
                                   float *ax, float *ay, int *dir)
{
    (void)rh;
    if (team == 0) {
        *ax = rx + rw - 5.0f;
        *dir = 1;
    } else {
        *ax = rx + 5.0f;
        *dir = -1;
    }
    *ay = ry + 4.5f;
}

/* Gaelic Football law lines: 13m, 20m, 45m from each end (NOT hurling's 65m line). */
static inline int tm_law_lines(float *xs)
{
    static const float g_lines[6] = { 13.0f, 20.0f, 45.0f, 95.0f, 120.0f, 127.0f };
    int i;
    for (i = 0; i < 6; i++) xs[i] = g_lines[i];
    return 6;
}

static inline float tm_halfway_x(void) { return GAME_PITCH_LENGTH * 0.5f; }

/* 40m scoring arc is a Gaelic law feature; 0 means none. */
static inline float tm_scoring_arc_radius(void) { return GAME_SCORING_ARC; }

static inline float tm_penalty_spot_dist(void) { return GAME_PENALTY_SPOT; }

static inline float tm_goal_width(void) { return GAME_GOAL_WIDTH; }

/* side 0 = left goal line (x=0), side 1 = right goal line (x=140). Angle a in radians measured
 * from the line into the pitch; returns sim (x, z) on the scoring arc circle. */
static inline void tm_scoring_arc_point(int side, float a, float *sx, float *sz)
{
    float r = tm_scoring_arc_radius();
    float x = r * cosf(a);
    *sx = (side == 0) ? x : (GAME_PITCH_LENGTH - x);
    *sz = GAME_PITCH_WIDTH * 0.5f + r * sinf(a);
}

static inline void tm_small_rect_bounds(int side, float *x0, float *x1, float *z0, float *z1)
{
    float d = GAA_SMALL_RECT_DEPTH; /* 4.5 m */
    if (side == 0) { *x0 = 0.0f; *x1 = d; }
    else { *x0 = GAME_PITCH_LENGTH - d; *x1 = GAME_PITCH_LENGTH; }
    *z0 = GAME_PITCH_WIDTH * 0.5f - GAME_SMALL_RECT_HALF;
    *z1 = GAME_PITCH_WIDTH * 0.5f + GAME_SMALL_RECT_HALF;
}

static inline void tm_large_rect_bounds(int side, float *x0, float *x1, float *z0, float *z1)
{
    float d = GAME_LARGE_RECT_DEPTH; /* 13 m */
    if (side == 0) { *x0 = 0.0f; *x1 = d; }
    else { *x0 = GAME_PITCH_LENGTH - d; *x1 = GAME_PITCH_LENGTH; }
    *z0 = GAME_PITCH_WIDTH * 0.5f - GAME_LARGE_RECT_HALF;
    *z1 = GAME_PITCH_WIDTH * 0.5f + GAME_LARGE_RECT_HALF;
}

/* Pure ballistic landing spot (same closed-form formula as main.c landingPoint,
 * parameterised by floats so it is trivially unit-testable). */
static inline void tm_land_point(float bx, float bz, float bh, float bvx, float bvy, float bvz,
                                 float *lx, float *lz)
{
    float h = bh - GAME_BALL_REST;
    float tt;
    if (h < 0.0f) h = 0.0f;
    tt = (bvy + sqrtf(bvy * bvy + 2.0f * GAME_BALL_GRAVITY * h)) / GAME_BALL_GRAVITY;
    tt = tm_clampf(tt, 0.0f, 3.0f);
    *lx = tm_clampf(bx + bvx * tt, 1.0f, GAME_PITCH_LENGTH - 1.0f);
    *lz = tm_clampf(bz + bvz * tt, 1.0f, GAME_PITCH_WIDTH - 1.0f);
}

/* Sport-specific restart labels — Gaelic Football terms only. */
static inline const char *tm_restart_label(int restartType)
{
    switch (restartType) {
    case GAME_RESTART_KICKOUT:     return "Kick-out";
    case GAME_RESTART_FREE:        return "Free";
    case GAME_RESTART_SIDELINE:    return "Sideline";
    case GAME_RESTART_FORTY_FIVE:  return "45m free";
    case GAME_RESTART_PENALTY:     return "Penalty";
    case GAME_RESTART_THROW_IN:    return "Throw-in";
    default:                       return "Restart";
    }
}

static inline int tm_find_dot(const TmMapModel *m, int team, int index)
{
    int i;
    for (i = 0; i < m->playerCount; i++) {
        if (m->players[i].team == team && m->players[i].index == index) return i;
    }
    return -1;
}

/* Builds complete map snapshot from authoritative sim state (read-only).
 * spectator != 0 strips all human-only rings (selected_player / assistHand). */
static inline void tm_build_model(const GameState *g, float rx, float ry, float rw, float rh,
                                  int spectator, int humanSelected, int humanAssist,
                                  TmMapModel *out)
{
    int t, i;
    memset(out, 0, sizeof *out);
    out->rx = rx; out->ry = ry; out->rw = rw; out->rh = rh;
    out->lawLineCount = tm_law_lines(out->lawLines);
    out->carrierTeam = -1;
    out->carrierIndex = -1;
    out->carrierDotIdx = -1;
    out->humanSelectedDotIdx = -1;
    out->humanAssistDotIdx = -1;

    for (t = 0; t < GAME_MATCH_SIDE_COUNT; t++) {
        for (i = 0; i < GAME_TEAM_SIZE; i++) {
            const GamePlayer *p = &g->players[t][i];
            TmPlayerDot *d;
            if (p->off != 0) continue; /* excludes sin-bin (off==1) and red card (off==2) */
            d = &out->players[out->playerCount];
            d->x = p->x; d->z = p->z;
            d->team = t; d->index = i;
            tm_point(p->x, p->z, rx, ry, rw, rh, &d->sx, &d->sy);
            out->teamCounts[t]++;
            out->playerCount++;
        }
    }

    out->ballX = g->ball.x;
    out->ballZ = g->ball.z;
    out->ballU = g->ball.x / GAME_PITCH_LENGTH;
    out->ballV = g->ball.z / GAME_PITCH_WIDTH;
    tm_point(g->ball.x, g->ball.z, rx, ry, rw, rh, &out->ballPxX, &out->ballPxY);

    if (g->has_ball && g->ball_team >= 0 && g->ball_team < GAME_MATCH_SIDE_COUNT &&
        g->ball_player >= 0 && g->ball_player < GAME_TEAM_SIZE &&
        g->players[g->ball_team][g->ball_player].off == 0) {
        out->carrierTeam = g->ball_team;
        out->carrierIndex = g->ball_player;
        out->carrierDotIdx = tm_find_dot(out, g->ball_team, g->ball_player);
    }

    out->restartPending = g->restart_pending ? 1 : 0;
    out->restartType = out->restartPending ? g->restart_type : 0;
    tm_point(g->ball.x, g->ball.z, rx, ry, rw, rh, &out->restartPxX, &out->restartPxY);

    out->landingVisible = (g->ball.in_flight || g->ball.height > 2.5f) ? 1 : 0;
    tm_land_point(g->ball.x, g->ball.z, g->ball.height,
                  g->ball.velocity_x, g->ball.velocity_y, g->ball.velocity_z,
                  &out->landSimX, &out->landSimZ);
    tm_point(out->landSimX, out->landSimZ, rx, ry, rw, rh, &out->landPxX, &out->landPxY);

    if (!spectator) {
        if (humanSelected >= 0 && humanSelected < GAME_TEAM_SIZE) {
            out->humanSelectedDotIdx = tm_find_dot(out, 0, humanSelected);
        }
        if (g->has_ball && humanAssist >= 0 && humanAssist < GAME_TEAM_SIZE) {
            out->humanAssistDotIdx = tm_find_dot(out, 0, humanAssist);
        }
    }
}

#endif /* GF_TACTICAL_MAP_H */
