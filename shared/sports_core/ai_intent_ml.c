#include "ai_intent_ml.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- .aai parsing helpers (little-endian, mirrors learned_match.c) ---- */

static uint32_t aai_u32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int32_t aai_i32(const unsigned char *p)
{
    return (int32_t)aai_u32(p);
}

int ai_ml_load(const char *path, AiMlModel *model)
{
    FILE *f;
    unsigned char head[16], *body;
    size_t got, i;
    int ok = 1;
    const size_t body_len =
        (size_t)AAI_HIDDEN * AAI_IN_DIMS * 4 + (size_t)AAI_HIDDEN * 4 +
        (size_t)AAI_OUT_DIMS * AAI_HIDDEN * 4 + (size_t)AAI_OUT_DIMS * 4 +
        32 + 64 + 256 + 128 + 32;

    if (!model) return 0;
    memset(model, 0, sizeof(*model));
    if (!path) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fread(head, 1, sizeof head, f) != sizeof head) { fclose(f); return 0; }
    if (aai_u32(head) != AAI_MAGIC || aai_u32(head + 4) != AAI_VERSION ||
        aai_u32(head + 8) != AAI_IN_DIMS || aai_u32(head + 12) != AAI_HIDDEN) {
        fclose(f); return 0;
    }
    body = (unsigned char *)malloc(body_len);
    if (!body) { fclose(f); return 0; }
    got = fread(body, 1, body_len, f);
    fclose(f);
    if (got != body_len) { free(body); return 0; }

    {
        const unsigned char *p = body;
        for (i = 0; i < (size_t)AAI_HIDDEN * AAI_IN_DIMS; ++i) model->W1[i] = aai_i32(p + i * 4);
        p += (size_t)AAI_HIDDEN * AAI_IN_DIMS * 4;
        for (i = 0; i < (size_t)AAI_HIDDEN; ++i) model->b1[i] = aai_i32(p + i * 4);
        p += (size_t)AAI_HIDDEN * 4;
        for (i = 0; i < (size_t)AAI_OUT_DIMS * AAI_HIDDEN; ++i) model->W2[i] = aai_i32(p + i * 4);
        p += (size_t)AAI_OUT_DIMS * AAI_HIDDEN * 4;
        for (i = 0; i < (size_t)AAI_OUT_DIMS; ++i) model->b2[i] = aai_i32(p + i * 4);
        p += (size_t)AAI_OUT_DIMS * 4;
        memcpy(model->weights_sha256, p, 32); p += 32;
        memcpy(model->trainer, p, 64); model->trainer[63] = 0; p += 64;
        memcpy(model->training_data, p, 256); model->training_data[255] = 0; p += 256;
        memcpy(model->training_licence, p, 128); model->training_licence[127] = 0; p += 128;
        memcpy(model->created_utc, p, 32); model->created_utc[31] = 0;
    }
    free(body);
    /* licence gate: only models trained on cleared data may load (#831) */
    if (strncmp(model->training_licence, "CLEARED:", 8) != 0) ok = 0;
    if (model->trainer[0] == 0) ok = 0;
    if (!ok) { memset(model, 0, sizeof(*model)); return 0; }
    model->valid = 1;
    return 1;
}

/* ---- fixed-point inference ---- */

void ai_ml_infer(const AiMlModel *model, const int32_t x_q15[AAI_IN_DIMS],
                 int32_t util_q15[AAI_OUT_DIMS])
{
    int32_t h[AAI_HIDDEN];
    int i, k;
    if (!model || !model->valid || !x_q15 || !util_q15) return;
    for (i = 0; i < AAI_HIDDEN; ++i) {
        int64_t z = (int64_t)model->b1[i]; /* Q30 */
        int32_t hv;
        for (k = 0; k < AAI_IN_DIMS; ++k) z += (int64_t)model->W1[i * AAI_IN_DIMS + k] * x_q15[k];
        hv = (int32_t)(z >> 15); /* Q30 -> Q15 */
        if (hv < 0) hv = 0;                      /* ReLU */
        if (hv > 6 * 32768) hv = 6 * 32768;      /* ...6 */
        h[i] = hv;
    }
    for (i = 0; i < AAI_OUT_DIMS; ++i) {
        int64_t z = (int64_t)model->b2[i]; /* Q30 */
        int32_t d;
        for (k = 0; k < AAI_HIDDEN; ++k) z += (int64_t)model->W2[i * AAI_HIDDEN + k] * h[k];
        d = (int32_t)(z >> 15); /* Q30 -> Q15 */
        if (d > 32768) d = 32768;
        if (d < 0) d = 0;
        util_q15[i] = d;
    }
}

/* ---- feature extraction (see AAI feature order in the header) ---- */

static float aai_clamp1(float v)
{
    if (!isfinite(v)) return 0.0f;
    if (v < -1.0f) return -1.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

void ai_ml_features(const AiPlayerState *self, int selfIdx,
                    const AiPlayerState *allPlayers, int playerCount,
                    const AiBallState *ball, int32_t x_q15[AAI_IN_DIMS])
{
    float distBall, nearestTeam = 1e9f;
    int i;
    for (i = 0; i < AAI_IN_DIMS; ++i) x_q15[i] = 0;
    if (!self || !allPlayers || !ball || !x_q15) return;
    if (selfIdx < 0 || selfIdx >= playerCount || playerCount <= 0 || playerCount > AI_MAX_PLAYERS) return;

    distBall = sqrtf((self->pos.x - ball->pos.x) * (self->pos.x - ball->pos.x) +
                     (self->pos.z - ball->pos.z) * (self->pos.z - ball->pos.z));
    for (i = 0; i < playerCount; ++i) {
        if (i != selfIdx && allPlayers[i].onField && isfinite(allPlayers[i].pos.x) && isfinite(allPlayers[i].pos.z)) {
            float dx = self->pos.x - allPlayers[i].pos.x;
            float dz = self->pos.z - allPlayers[i].pos.z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < nearestTeam) nearestTeam = d;
        }
    }
    if (!isfinite(nearestTeam) || nearestTeam > 1e8f) nearestTeam = 8.0f;

    x_q15[0] = (int32_t)lroundf(aai_clamp1(self->stamina01 >= 0.0f ? (self->stamina01 <= 1.0f ? self->stamina01 : 1.0f) : 0.0f) * 32767.0f);
    x_q15[1] = (int32_t)lroundf(aai_clamp1(distBall / 50.0f) * 32767.0f);
    x_q15[2] = (int32_t)lroundf(aai_clamp1(nearestTeam / 8.0f) * 32767.0f);
    if (self->role >= AI_ROLE_FORWARD && self->role <= AI_ROLE_KEEPER) x_q15[3 + self->role] = 32767;
    x_q15[8] = ball->teamInPossession >= 0 ? 32767 : 0;
    x_q15[9] = ball->teamInPossession == -1 ? 32767 : 0;
    x_q15[10] = (int32_t)lroundf(aai_clamp1((ball->pos.x - self->pos.x) / 50.0f) * 32767.0f);
    x_q15[11] = (int32_t)lroundf(aai_clamp1((ball->pos.z - self->pos.z) / 50.0f) * 32767.0f);
}

/* ---- mode-aware scoring ---- */

int ai_score_intents_ex(const AiMlModel *model, AiMlMode mode,
                        const AiIntentConfig *cfg,
                        const AiPlayerState *self, int selfIdx,
                        const AiPlayerState *allPlayers, int playerCount,
                        const AiBallState *ball,
                        AiIntent out[AI_INTENT_COUNT])
{
    float ruleU[AI_INTENT_COUNT];
    int32_t x_q15[AAI_IN_DIMS], util_q15[AAI_OUT_DIMS];
    int n, i, ruleBest, newBest;

    n = ai_score_intents(cfg, self, selfIdx, allPlayers, playerCount, ball, out);
    if (n <= 0) return n;
    if (!model || !model->valid || mode == AI_ML_MODE_RULE) return n;

    for (i = 0; i < AI_INTENT_COUNT; ++i) ruleU[i] = out[i].utility;
    ruleBest = ai_select_best(out, NULL); /* epsilon ties -> lower enum */

    ai_ml_features(self, selfIdx, allPlayers, playerCount, ball, x_q15);
    ai_ml_infer(model, x_q15, util_q15);
    for (i = 0; i < AI_INTENT_COUNT; ++i) {
        out[i].utility = (float)util_q15[i] / 32768.0f;
    }
    newBest = ai_select_best(out, NULL);

    if (mode == AI_ML_MODE_HYBRID && newBest != ruleBest) {
        /* Conservative assist: keep the learned utilities only when the new
         * winner clears the rule winner by the confidence margin; otherwise
         * fall back to the rule utilities for this decision. */
        if (out[newBest].utility - out[ruleBest].utility < (float)AAI_HYBRID_MARGIN_MILLI / 1000.0f) {
            for (i = 0; i < AI_INTENT_COUNT; ++i) out[i].utility = ruleU[i];
        }
    }
    return n;
}

int ai_team_intents_ex(const AiMlModel *model, AiMlMode mode,
                       const AiIntentConfig *cfg,
                       const AiPlayerState *players, int playerCount,
                       const AiBallState *ball,
                       AiIntent outIntents[AI_MAX_PLAYERS],
                       int outDiagnostics[AI_INTENT_COUNT])
{
    AiIntent tmp[AI_INTENT_COUNT];
    int i, onField = 0;

    if (!players || !ball || playerCount <= 0 || playerCount > AI_MAX_PLAYERS) return 0;
    /* RULE mode (or no model) is exactly the legacy team helper, contest
     * quota included — the fallback contract. */
    if (!model || !model->valid || mode == AI_ML_MODE_RULE) {
        return ai_team_intents(cfg, players, playerCount, ball, outIntents, outDiagnostics);
    }
    int localDiag[AI_INTENT_COUNT] = {0};
    int *diag = outDiagnostics ? outDiagnostics : localDiag;
    int contestCount = 0;
    AiIntentConfig defCfg;
    int quota;
    if (outDiagnostics) for (i = 0; i < AI_INTENT_COUNT; ++i) outDiagnostics[i] = 0;
    else for (i = 0; i < AI_INTENT_COUNT; ++i) localDiag[i] = 0;
    for (i = 0; i < playerCount; ++i) {
        int best;
        if (!players[i].onField) continue;
        if (!ai_score_intents_ex(model, mode, cfg, &players[i], i, players, playerCount, ball, tmp)) continue;
        best = ai_select_best(tmp, outIntents ? &outIntents[i] : NULL);
        if (best >= 0) {
            diag[best]++;
            if (best == AI_INTENT_CONTEST) contestCount++;
            onField++;
        }
    }
    /* contest quota demotion, mirroring ai_team_intents but re-scored through
     * the selected mode — also fixed for #964 optional-output case */
    if (!cfg) { ai_intent_config_default(&defCfg); cfg = &defCfg; }
    quota = cfg->contestQuota;
    if (contestCount > quota) {
        int excess = contestCount - quota;
        for (i = 0; i < playerCount && excess > 0; ++i) if (players[i].onField) {
            int isContest = 0;
            float uContest = 0.0f;
            if (outIntents) {
                if (outIntents[i].kind != AI_INTENT_CONTEST) continue;
                uContest = outIntents[i].utility;
                isContest = 1;
            } else {
                if (diag[AI_INTENT_CONTEST] <= quota) break;
                isContest = 1;
                uContest = 0.70f;
            }
            if (isContest) {
                AiIntent all[AI_INTENT_COUNT];
                if (ai_score_intents_ex(model, mode, cfg, &players[i], i, players, playerCount, ball, all)) {
                    float uShort = all[AI_INTENT_SHORT].utility;
                    if (uContest < 0.75f || uShort > uContest - 0.10f) {
                        if (outIntents) outIntents[i] = all[AI_INTENT_SHORT];
                        diag[AI_INTENT_CONTEST]--;
                        diag[AI_INTENT_SHORT]++;
                        contestCount--;
                        excess--;
                    }
                } else if (!outIntents) {
                    diag[AI_INTENT_CONTEST]--;
                    diag[AI_INTENT_SHORT]++;
                    contestCount--;
                    excess--;
                }
            }
        }
    }
    return onField;
}
