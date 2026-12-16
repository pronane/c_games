/* Event-driven broadcast direction (#705).
 *
 * Television does not leave the camera on one wide shot. It cuts: a goal is seen
 * from behind the posts, a card from beside the referee, a high catch tight on the
 * player who won it. That is a *policy*, not a rendering feature - which event earns
 * which shot, how long the shot holds, and when a cut would be too soon - and a
 * policy is something that can be written down, tested and reviewed.
 *
 * This module is that policy and nothing else. It has no camera, no renderer and no
 * knowledge of any one sport: the games map their own event vocabulary onto
 * BcEventKind, ask the director what to show, and put the camera where it says. That
 * keeps the judgement ("a goal outranks a wide") in one place with tests, and keeps
 * the geometry, which differs per sport, in the game.
 *
 * What this does not do: it does not make the pictures look like broadcast. It
 * chooses shots. Whether the chosen shot is a good one is a human judgement.
 *
 * The rules, in order:
 *   1. A cut happens only when allowed (not in replay, not in a scripted capture
 *      that owns the camera, not in training) and only if the last cut is at least
 *      BC_MIN_GAP old - except that a shot of strictly higher priority may cut
 *      BC_INTERRUPT_GAP after the previous one, so a goal is never missed because a
 *      free was being shown.
 *   2. An event asking for the shot already on screen does not extend its hold: two
 *      points in a row do not pin the camera to the goal line.
 *   3. When the hold runs out the director returns BC_SHOT_PLAY and the game's own
 *      camera takes the picture back.
 *   4. Everything refused is counted, so a run can say how often the director chose
 *      not to cut rather than only what it showed.
 */
#ifndef BROADCAST_DIRECTOR_H
#define BROADCAST_DIRECTOR_H

#ifdef __cplusplus
extern "C" {
#endif

/* The neutral event vocabulary. A game maps its own events onto these. */
typedef enum {
    BC_EVENT_NONE = 0,
    BC_EVENT_GOAL,       /* the score that changes the game */
    BC_EVENT_SCORE,      /* a point / behind */
    BC_EVENT_WIDE,       /* a miss that ends the passage */
    BC_EVENT_SAVE,       /* a shot stopped by keeper or defender */
    BC_EVENT_CARD,       /* discipline: referee and player */
    BC_EVENT_SET_PIECE,  /* free, puck-out, sideline, penalty, throw-in */
    BC_EVENT_CONTEST,    /* high catch, hook, block: the ball won in the air */
    BC_EVENT_COUNT
} BcEventKind;

/* The shot list. BC_SHOT_PLAY means "the director is not cutting". */
typedef enum {
    BC_SHOT_PLAY = 0,
    BC_SHOT_WIDE,          /* high and side-on: the shape of the passage */
    BC_SHOT_CLOSE,         /* tight on the player who won it */
    BC_SHOT_GOAL_LINE,     /* low on the goal line, across the goalmouth */
    BC_SHOT_BEHIND_GOAL,   /* behind the posts, for a score */
    BC_SHOT_REFEREE,       /* the referee and the player involved */
    BC_SHOT_COUNT
} BcShot;

#define BC_MIN_GAP        2.0f   /* seconds between ordinary cuts */
#define BC_INTERRUPT_GAP  0.6f   /* an upgrade may cut this soon after the last one */

typedef struct {
    BcShot shot;        /* what to show now */
    BcShot previous;    /* what was on screen before this cut */
    float hold;         /* seconds left on the current cut */
    float holdGiven;    /* what the current cut was given, for logs */
    float sinceCut;     /* seconds since the last cut */
    unsigned cuts;      /* cuts made since init */
    unsigned refused;   /* events that did not earn a cut */
    BcEventKind lastEvent; /* the last event that earned a cut */
} BcDirector;

/* The shot an event asks for, or BC_SHOT_PLAY when it asks for nothing. */
BcShot bc_shot_for_event(BcEventKind event);

/* How long a shot holds, in seconds. BC_SHOT_PLAY holds forever. */
float bc_hold_for_shot(BcShot shot);

/* Higher wins: a goal interrupts a free, a free does not interrupt a goal. */
int bc_shot_priority(BcShot shot);

const char *bc_shot_name(BcShot shot);
const char *bc_event_name(BcEventKind event);

void bc_director_init(BcDirector *director);

/* Advance by dt and offer an event. Passage is the same call the frame loop makes
 * with BC_EVENT_NONE; an event may be offered with dt 0 at the moment it happens.
 * allow_cut 0 means the game owns the camera (replay, scripted capture, training).
 * Returns the shot to show now: director->shot. */
BcShot bc_director_update(BcDirector *director, BcEventKind event, float dt, int allowCut);

#ifdef __cplusplus
}
#endif

#endif /* BROADCAST_DIRECTOR_H */
