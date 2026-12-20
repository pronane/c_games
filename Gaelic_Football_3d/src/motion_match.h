#ifndef GAELIC_MOTION_MATCH_H
#define GAELIC_MOTION_MATCH_H

/* Gaelic adapter supporting 24-dim trajectory queries and foot-only A/B opt-out. */
#include "../../shared/arena_motion/arena_motion.h"
#include "../../shared/arena_motion/learned_match.h"
#define MM_DIMS 8
#define MM_MAX_ROWS AM_MAX_ROWS
typedef AMDatabase MMDatabase;
void mm_init(MMDatabase *db);
void mm_set_trajectory_matching(MMDatabase *db, int enabled);
/* #831: register the shared learned matcher (NULL model = database costs;
 * mode without a valid model falls back to database matching). */
void mm_matcher(const ALMModel *model, AMMatchMode mode);
int mm_add(MMDatabase *db, int clip, float time, const float feature[MM_DIMS]);
int mm_add_trajectory(MMDatabase *db, int clip, float time, const float feature[AM_DIMENSIONS]);
int mm_finalize(MMDatabase *db);
int mm_search(const MMDatabase *db, int clip, const float feature[MM_DIMS]);
int mm_search_trajectory(const MMDatabase *db, int clip, const float feature[AM_DIMENSIONS]);
#endif
