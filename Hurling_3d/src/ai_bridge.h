#ifndef HURLING_AI_BRIDGE_H
#define HURLING_AI_BRIDGE_H

/* #831 ML tactical AI bridge (Hurling). Registers the shared learned scorer
 * from ai_intent_ml.h and exposes it to the in-game tactical decisions.
 *
 * Mode semantics for Hurling (the game's legacy tactical AI is bespoke
 * heuristics, not the shared rule scorer):
 *   AI_ML_MODE_RULE     (default) legacy heuristics exactly — the scorer is
 *                       never consulted.
 *   AI_ML_MODE_LEARNED  the shared scorer (learned utilities) ranks candidates.
 *   AI_ML_MODE_HYBRID   the shared scorer with its rule-vs-learned confidence
 *                       gate.
 * With no model registered every mode behaves as RULE (fallback contract).
 */
#include "game.h"
#include "../../shared/sports_core/ai_intent_ml.h"

/* Current model input mapping, not a canonical GAA position map (#959).
 * Shared by runtime and outcome-data collection; valid indices are 0..14. */
AiRole hurling_ai_legacy_role(int idx);

void hurling_ai_matcher(const AiMlModel *model, AiMlMode mode);
int hurling_ai_active(void);

/* Score one player's tactical intents against the full on-field state.
 * Returns AI_INTENT_COUNT or 0 on invalid. */
int hurling_ai_score(const GameState *game, int team, int player,
                     AiIntent out[AI_INTENT_COUNT]);

#endif
