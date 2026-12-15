#ifndef GAELIC_AI_ADAPTER_H
#define GAELIC_AI_ADAPTER_H

#include "game.h"

/* Shared AI intent adapter — language-agnostic core drives Gaelic positioning (#693, #782).
 * When game->tactical_ai is set, this replaces the cheap ai_support path with
 * shared/sports_core/ai_intent.h utilities (space, pressure, role, fatigue) and
 * contestQuota enforcement. No allocation, no game types in core, deterministic.
 * Returns number of players assigned an intent, or 0 on invalid / disabled. */
int ga_ai_update_shared(GameState *game, float delta_time);

#endif
