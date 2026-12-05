#ifndef HURLING_RELEASE_VISUAL_H
#define HURLING_RELEASE_VISUAL_H
/* Presentation-only correction; caller retains its simulation vector untouched. */
typedef struct { float offset[3], remaining, duration, anchor[3], max_distance; int pending; } GAReleaseVisual;
void ga_visual_reset(GAReleaseVisual *s);
int ga_visual_start(GAReleaseVisual *s, const float launch[3], const float contact[3], float duration, float max_distance);
/* Defer alignment until the first post-update draw: the simulated ball may
 * already have moved after the release callback. Bounded; reset on failure. */
int ga_visual_start_pending(GAReleaseVisual *s, const float previous_drawn[3], float duration, float max_distance);
/* Reject absent, stale or future anchors; failure clears prior correction. */
int ga_visual_start_fresh(GAReleaseVisual *s, const float previous_drawn[3], int valid,
                          float age, float max_age, float duration, float max_distance);
void ga_visual_position(GAReleaseVisual *s, const float simulated[3], float dt, int in_flight, float out[3]);
#endif
