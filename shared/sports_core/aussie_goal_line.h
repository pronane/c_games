#ifndef SHARED_AUSSIE_GOAL_LINE_H
#define SHARED_AUSSIE_GOAL_LINE_H

#include "goal_defence.h"

/*
 * Aussie Rules (AFL) goal-line / behind-line defender behaviour (#321).
 * No soccer goalkeeper mechanics: models goal-line spoil, pressure-driven
 * rushed behind vs deliberate-rush avoidance, and 9m goal-square kick-ins.
 */
void aussie_goal_line_decide(const SportsGoalTarget *target,
                             const SportsGoalDefenceInput *in,
                             SportsGoalDefenceDecision *out);

#endif
