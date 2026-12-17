#ifndef SHARED_AI_INTENT_H
#define SHARED_AI_INTENT_H

/* Shared AI intent layer — language-agnostic, portable C99 (#693, #782).
 * Core decision/intent logic with explicit utility scores (space, pressure, role, fatigue).
 * No sport-specific types, no raylib/Godot, no allocation. Output is high-level
 * intents that feed AME (#777/#692) and rules engines. Simulation remains authoritative.
 * Units: metres, seconds, 0..1 utilities. All inputs finite; invalid → 0 intent.
 */

#include <stdint.h>

#define AI_INTENT_VERSION 2u
#define AI_MAX_PLAYERS 36  /* AFL 18-a-side + bench; Gaelic 15, Hurling 15 */
#define AI_MAX_INTENTS 6

typedef enum AiIntentKind {
    AI_INTENT_SHAPE = 0,      /* hold shape / home position */
    AI_INTENT_CONTEST = 1,    /* contest ball */
    AI_INTENT_SHORT = 2,      /* short support */
    AI_INTENT_OUTLET = 3,     /* outlet / switch */
    AI_INTENT_LEAD = 4,       /* lead into space (forwards) */
    AI_INTENT_COVER = 5,      /* goal-side cover (backs) */
    AI_INTENT_MARK = 6,       /* mark/spoil (AFL) */
    AI_INTENT_COUNT
} AiIntentKind;

typedef enum AiRole {
    AI_ROLE_FORWARD = 0,
    AI_ROLE_MID = 1,
    AI_ROLE_BACK = 2,
    AI_ROLE_RUCK = 3,
    AI_ROLE_KEEPER = 4,
    AI_ROLE_COUNT
} AiRole;

typedef struct AiVec2 {
    float x, z;
} AiVec2;

typedef struct AiPlayerState {
    AiVec2 pos;          /* metres, field space */
    AiRole role;
    float stamina01;     /* 0..1, fatigue */
    int onField;         /* 0 = off/bench */
} AiPlayerState;

typedef struct AiBallState {
    AiVec2 pos;
    int teamInPossession; /* 0/1 or -1 loose */
} AiBallState;

typedef struct AiIntent {
    AiIntentKind kind;
    AiVec2 target;       /* metres, where to run */
    float utility;       /* 0..1 final */
    float uSpace;        /* 0..1 space utility */
    float uPressure;     /* 0..1 pressure utility */
    float uRole;         /* 0..1 role suitability */
    float uFatigue;      /* 0..1 stamina */
} AiIntent;

typedef struct AiIntentConfig {
    float contestRadiusM;   /* contest pack radius, e.g. 5 m */
    int contestQuota;       /* max contesters, e.g. 2–4 */
    float spaceWeight;
    float pressureWeight;
    float roleWeight;
    float fatigueWeight;
    /* Formation geometry — sport-specific home distribution (#782 formation packs). */
    float formationWidthM;  /* total width at the midline, e.g. 30 m Gaelic tight vs 42 m AFL corridor */
    float formationDepthM;  /* back-to-forward depth, e.g. 65 m Gaelic H vs 80 m AFL corridor */
    float leadDistanceM;    /* forward lead push, e.g. 7 m Gaelic vs 12 m AFL wings */
    float outletLateralM;   /* outlet switch lateral, e.g. 10 m Gaelic vs 14 m AFL */
} AiIntentConfig;

void ai_intent_config_default(AiIntentConfig *cfg);

/* Data-driven params (issue #782 requirement 6, mirrors ball_physics). Format is
 * `key = value` per line; blank lines and `#` comments ignored; unknown key is
 * an error. Keys: contestRadiusM contestQuota spaceWeight pressureWeight
 * roleWeight fatigueWeight formationWidthM formationDepthM leadDistanceM
 * outletLateralM. Returns number of keys applied or -1 on error; only
 * written on success. */
int ai_intent_params_parse(AiIntentConfig *out, const char *text);

/* Score all intents for one player; returns count (AI_INTENT_COUNT) or 0 on invalid.
 * Pure math, no allocation. out[AI_INTENT_COUNT] filled with utilities and targets.
 * ball + all teammates needed for space/pressure. Deterministic ordering. */
int ai_score_intents(const AiIntentConfig *cfg,
                     const AiPlayerState *self, int selfIdx,
                     const AiPlayerState *allPlayers, int playerCount,
                     const AiBallState *ball,
                     AiIntent out[AI_INTENT_COUNT]);

/* Select best intent by max utility (ties → lower enum). Returns kind or -1 on invalid.
 * out may be NULL (just query kind) or filled with winner's full struct. */
int ai_select_best(const AiIntent intents[AI_INTENT_COUNT], AiIntent *out);

/* Team-level helper: for all on-field players, score + select. Returns on-field count or 0.
 * Both output buffers may be NULL and do not affect selection. With a non-NULL
 * cfg, contest demotion is best-effort, not a guaranteed hard quota (#964).
 * A NULL cfg uses default scoring but skips contest demotion. Diagnostics
 * outDiagnostics[AI_INTENT_COUNT] counts winners per kind. */
int ai_team_intents(const AiIntentConfig *cfg,
                    const AiPlayerState *players, int playerCount,
                    const AiBallState *ball,
                    AiIntent outIntents[AI_MAX_PLAYERS],
                    int outDiagnostics[AI_INTENT_COUNT]);

const char *ai_intent_name(AiIntentKind kind);
const char *ai_role_name(AiRole role);

#endif
