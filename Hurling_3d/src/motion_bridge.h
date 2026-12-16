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
int hurling_motion_map_action_time(const HurlingMotionBridge *bridge, int action,
                                   float elapsed_s, float deadline_s,
                                   float clip_entry_s, float clip_contact_s,
                                   float clip_rate_after, float clip_end_s,
                                   float *out_clip_t);

/* Runtime pose-sample database helpers. Sample features must come from the
 * caller's loaded clips. Trajectory dimensions are disabled for in-place data. */
void hurling_motion_pose_db_init(AMDatabase *db, int root_in_place);
int hurling_motion_pose_db_add(AMDatabase *db, int clip, int category, int ball,
                               int action, float time_s,
                               const float feature[AM_DIMENSIONS]);
int hurling_motion_pose_db_finalize(AMDatabase *db);
int hurling_motion_pose_db_search(const AMDatabase *db, int clip, int category,
                                  int ball, int action,
                                  const float feature[AM_DIMENSIONS],
                                  float *out_time_s);

#endif
