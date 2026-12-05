#ifndef SHARED_GAELIC_KEEPER_H
#define SHARED_GAELIC_KEEPER_H

#include "goal_defence.h"

/*
 * Gaelic Football / Hurling Goalkeeper behaviour module (#321).
 * Deterministic and attribute-driven; independent of animation playback.
 */
void gaelic_keeper_decide(const SportsGoalTarget *target,
                          const SportsGoalDefenceInput *in,
                          SportsGoalDefenceDecision *out);

#endif
