#ifndef SHARED_AI_INTENT_ML_H
#define SHARED_AI_INTENT_ML_H

/* Learned tactical scoring for the shared AI intent layer (#831, ML tactical
 * AI programme). Plain C99, no external ML runtime: a small fixed-point MLP
 * scores the 7 intents of ai_intent.h. tactical_v1 is trained to reproduce the
 * rule scorer (equivalence baseline, measured in tests/data/ai_ab_report.json);
 * outcome-trained successors improve on it with measured A/B evidence.
 *
 * Modes (mirror the matcher's am_search_ex discipline):
 *   AI_ML_MODE_RULE     — legacy ai_score_intents exactly (default; no model).
 *   AI_ML_MODE_LEARNED  — utility = model output (Q15 -> 0..1).
 *   AI_ML_MODE_HYBRID   — learned utilities, but a winner that differs from the
 *                         rule winner is reverted to the rule utilities unless
 *                         the model's own utilities rank it at least the
 *                         confidence margin (0.05) above the intent the rule
 *                         picked.
 *
 * With a NULL model every mode behaves exactly as RULE (the fallback
 * contract, pinned by tests).
 *
 * Model format ".aai" ("AAI1", little-endian):
 *   header  u32 x4 { magic 0x31494141 "AAI1", version 1, in_dims 12, hidden 16 }
 *   body    i32 W1[hidden * in_dims]   (Q15)
 *           i32 b1[hidden]             (Q30)
 *           i32 W2[out * hidden]       (Q15)
 *           i32 b2[out]                (Q30)
 *           weights_sha256[32] trainer[64] training_data[256]
 *           training_licence[128] created_utc[32]
 * Licence gate: training_licence must start "CLEARED:" and trainer must be
 * non-empty, or the model refuses to load (#831 licence gate, as .amlm).
 *
 * Inference is integer fixed-point (Q15 features/outputs, Q30 biases, int64
 * accumulation, ReLU6 hidden clamp) so it is bit-stable across compilers and
 * platforms. Determinism is pinned by tests.
 */

#include "ai_intent.h"
#include <stdint.h>

#define AAI_MAGIC   0x31494141u   /* "AAI1" little-endian */
#define AAI_VERSION 1u
#define AAI_IN_DIMS 12
#define AAI_HIDDEN  16
#define AAI_OUT_DIMS AI_INTENT_COUNT

/* Feature order (computed by ai_score_intents_ex, exported for tests):
 *  0 stamina01                       6 role one-hot: ruck
 *  1 clamp01(distBall/50)            7 role one-hot: keeper
 *  2 clamp01(nearestTeam/8)          8 teamInPossession >= 0
 *  3 role one-hot: forward           9 teamInPossession == -1 (loose)
 *  4 role one-hot: mid              10 clamp((ballX-selfX)/50, -1, 1)
 *  5 role one-hot: back             11 clamp((ballZ-selfZ)/50, -1, 1)
 */
#define AAI_HYBRID_MARGIN_MILLI 50   /* hybrid override margin: 0.050 utility */

typedef struct AiMlModel {
    int valid;
    int32_t W1[AAI_HIDDEN * AAI_IN_DIMS];
    int32_t b1[AAI_HIDDEN];
    int32_t W2[AAI_OUT_DIMS * AAI_HIDDEN];
    int32_t b2[AAI_OUT_DIMS];
    unsigned char weights_sha256[32];
    char trainer[64];
    char training_data[256];
    char training_licence[128];
    char created_utc[32];
} AiMlModel;

typedef enum AiMlMode {
    AI_ML_MODE_RULE = 0,
    AI_ML_MODE_LEARNED = 1,
    AI_ML_MODE_HYBRID = 2
} AiMlMode;

/* Load a ".aai" model. Returns 1 on success, 0 on any mismatch or
 * licence refusal (model is zeroed on failure). */
int ai_ml_load(const char *path, AiMlModel *model);

/* Fixed-point inference: x_q15[AAI_IN_DIMS] in Q15 -> util_q15[AAI_OUT_DIMS]
 * in Q15 (one per intent kind, 0..32768 = utility 0..1). Pure, deterministic,
 * no allocation. */
void ai_ml_infer(const AiMlModel *model, const int32_t x_q15[AAI_IN_DIMS],
                 int32_t util_q15[AAI_OUT_DIMS]);

/* Features of one player state in Q15 (see AAI feature order). */
void ai_ml_features(const AiPlayerState *self, int selfIdx,
                    const AiPlayerState *allPlayers, int playerCount,
                    const AiBallState *ball, int32_t x_q15[AAI_IN_DIMS]);

/* Score all intents for one player through the selected mode. Semantics as in
 * the header comment; with model == NULL this is exactly ai_score_intents. */
int ai_score_intents_ex(const AiMlModel *model, AiMlMode mode,
                        const AiIntentConfig *cfg,
                        const AiPlayerState *self, int selfIdx,
                        const AiPlayerState *allPlayers, int playerCount,
                        const AiBallState *ball,
                        AiIntent out[AI_INTENT_COUNT]);

/* Team-level helper mirroring ai_team_intents through the selected mode. */
int ai_team_intents_ex(const AiMlModel *model, AiMlMode mode,
                       const AiIntentConfig *cfg,
                       const AiPlayerState *players, int playerCount,
                       const AiBallState *ball,
                       AiIntent outIntents[AI_MAX_PLAYERS],
                       int outDiagnostics[AI_INTENT_COUNT]);

#endif
