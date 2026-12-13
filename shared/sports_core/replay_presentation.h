/* Instant-replay presentation (#705).
 *
 * The replay ring buffer already existed: the game records the last few seconds of
 * match state and can play them back. What it did not have was the part a viewer
 * actually reads - which angle, at what speed, and how to change either - so this
 * module is the presentation state for a replay and nothing else.
 *
 * It owns three decisions and no pictures:
 *   - which of the fixed angles is on screen, and when the automatic cut moves on;
 *   - whether the operator has taken the angle off the automatic cut;
 *   - the playback speed, and therefore how fast the replay clock runs.
 *
 * The camera geometry for each angle lives in the game, because it is geometry. The
 * names live here, because a reviewer reads them in the log and in the on-screen
 * banner, and two names for one angle is how a capture stops meaning anything.
 */
#ifndef REPLAY_PRESENTATION_H
#define REPLAY_PRESENTATION_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    RP_ANGLE_BEHIND_POSTS = 0,   /* behind the goal the play is at */
    RP_ANGLE_TOUCHLINE,          /* low and close, from the near touchline */
    RP_ANGLE_HIGH_WIDE,          /* high behind the play, the whole passage in frame */
    RP_ANGLE_COUNT
} RpAngle;

#define RP_ANGLE_SECONDS 1.8f        /* how long the automatic cut holds an angle */
#define RP_SPEED_COUNT 3

typedef struct {
    int angle;          /* current angle, 0..RP_ANGLE_COUNT-1 */
    int locked;         /* 1 once the operator picked an angle: no automatic cut */
    float angleT;       /* seconds on the current angle */
    float speed;        /* playback speed: 1.0, 0.5 or 0.25 */
    float elapsed;      /* replay clock, advanced at `speed` */
    unsigned angleCuts; /* angle changes since init, for logs and tests */
} RpReplay;

/* The three speeds, slowest last. Exposed so the game and the tests agree. */
float rp_speed_at(int index);
int rp_speed_index(float speed);

void rp_init(RpReplay *r);

/* Advance the replay by dt of wall time. The replay clock advances by dt * speed;
 * the automatic angle cut counts wall time, so a slow-motion replay does not spend
 * four times as long on each angle. */
void rp_advance(RpReplay *r, float dt, int autoCut);

/* 1.0 -> 0.5 -> 0.25 -> 1.0. Does not touch the angle. */
void rp_cycle_speed(RpReplay *r);

/* Operator picks the next angle and takes the angle off the automatic cut. */
void rp_next_angle(RpReplay *r);

/* Hand the angle back to the automatic cut, starting its timer. */
void rp_release_angle(RpReplay *r);

const char *rp_angle_name(int angle);
const char *rp_speed_label(float speed);

#ifdef __cplusplus
}
#endif

#endif /* REPLAY_PRESENTATION_H */
