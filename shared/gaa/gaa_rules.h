#ifndef SHARED_GAA_RULES_H
#define SHARED_GAA_RULES_H

/*
 * Shared GAA pitch, timing, carry, tackle, and discipline constants (#404).
 * Pure portable C99 — zero raylib, rendering, or asset dependencies.
 */

#define GAA_PITCH_LENGTH 140.0f
#define GAA_PITCH_WIDTH 85.0f
#define GAA_RESTART_LINE 20.0f
#define GAA_CLEARANCE_RADIUS 13.0f
#define GAA_LARGE_RECT_DEPTH 13.0f
#define GAA_LARGE_RECT_HALF 9.5f
#define GAA_SMALL_RECT_DEPTH 4.5f
#define GAA_SMALL_RECT_HALF 7.0f
#define GAA_STEP_LENGTH 1.9f
#define GAA_CARRY_STEPS 4
#define GAA_BALL_GRAVITY 9.8f
#define GAA_TEAM_SIZE 15
#define GAA_TEAM_COUNT 4
#define GAA_MAX_SUBS 5
#define GAA_ET_HALF_SECONDS 600.0f
#define GAA_SIN_BIN_SECONDS 600.0f

typedef enum GaaStepRing {
    GAA_RING_NONE = 0,
    GAA_RING_NORMAL = 1,
    GAA_RING_ORANGE = 2,
    GAA_RING_RED = 3
} GaaStepRing;

typedef enum GaaTackleCall {
    GAA_TACKLE_OK = 0,
    GAA_TACKLE_BEHIND = 1,
    GAA_TACKLE_SHOULDER = 2
} GaaTackleCall;

typedef enum GaaCardType {
    GAA_CARD_NONE = 0,
    GAA_CARD_YELLOW = 1,
    GAA_CARD_BLACK = 2,
    GAA_CARD_RED = 3
} GaaCardType;

typedef enum GaaFoulType {
    GAA_FOUL_TECHNICAL = 0,
    GAA_FOUL_PULL_DOWN = 1,
    GAA_FOUL_TRIP = 2,
    GAA_FOUL_STRIKE = 3
} GaaFoulType;

#endif
