#ifndef GAELIC_AI_ADAPTER_H
#define GAELIC_AI_ADAPTER_H

#include "game.h"
#include "../../shared/sports_core/ai_intent_ml.h"

/* Shared AI intent adapter — language-agnostic core drives Gaelic positioning (#693, #782).
 * When game->tactical_ai is set, this replaces the cheap ai_support path with
 * shared/sports_core/ai_intent.h utilities (space, pressure, role, fatigue) and
 * contestQuota enforcement. No allocation, no game types in core, deterministic.
 * Human-selected players and the carrier of a human team are never moved (#918);
 * CPU-controlled shirts, including a CPU selection and a CPU carrier, still are.
 * Returns number of players assigned an intent, or 0 on invalid / disabled. */
int ga_ai_update_shared(GameState *game, const int *chasers, float delta_time);

/* Current model input mapping, not a canonical GAA position map (#959).
 * Shared by runtime and outcome-data collection; valid indices are 0..14. */
AiRole ga_ai_legacy_role(int idx);

/* #831: register the shared learned tactical scorer (NULL model / RULE mode =
 * legacy ai_team_intents exactly). Set once from main.c startup. */
void ga_ai_matcher(const AiMlModel *model, AiMlMode mode);

#endif
