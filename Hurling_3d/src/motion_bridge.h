#ifndef HURLING_MOTION_BRIDGE_H
#define HURLING_MOTION_BRIDGE_H

#include "arena_motion.h"
#include "learned_match.h"
#include "game.h"

typedef struct {
    AMDatabase db;
    int initialized;
} HurlingMotionBridge;

void hurling_motion_init(HurlingMotionBridge *bridge);
/* #831: register the shared learned matcher (NULL model = database costs). */
void hurling_motion_matcher(const ALMModel *model, AMMatchMode mode);
int hurling_motion_query_action(const HurlingMotionBridge *bridge, int action,
                                float *out_contact_s);
int hurling_motion_eval_clock(const HurlingMotionBridge *bridge, int action,
                              float prev_elapsed, float elapsed,
                              float deadline_s, float *out_clip_t,
                              int *out_step_events);

#endif
