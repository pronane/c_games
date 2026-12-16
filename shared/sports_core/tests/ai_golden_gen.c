/*
 * ai_golden_gen.c — #831 cross-language golden fixture generator (dev tool).
 * Dumps deterministic (features -> utilities) pairs through the C reference
 * scorer (ai_ml_features + ai_score_intents_ex) as JSON; the TypeScript port
 * (aussies_rules_3d/src/sim/ai_intent_ml.ts) is pinned to reproduce every
 * value exactly. Usage: ai_golden_gen <out.json> [model.aai]
 */
#include "ai_intent_ml.h"
#include "ai_intent.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define GN_PLAYERS 6
#define GN_STATES 64

static unsigned long s_rng;
static unsigned int g_next(void)
{
    s_rng = s_rng * 1664525u + 1013904223u;
    return (unsigned int)(s_rng >> 8);
}
static float g_f01(void)
{
    return (float)(g_next() & 0xFFFFFF) / (float)0x1000000;
}

int main(int argc, char **argv)
{
    AiMlModel model;
    const char *out_path = argc > 1 ? argv[1] : "ai_golden.json";
    const char *model_path = argc > 2 ? argv[2] : "../shared/sports_core/models/tactical_v1.aai";
    FILE *f;
    int i, k, first = 1;
    if (!ai_ml_load(model_path, &model)) {
        fprintf(stderr, "model load failed: %s\n", model_path);
        return 2;
    }
    f = fopen(out_path, "w");
    if (!f) return 3;
    fputs("{\n  \"states\": [\n", f);
    s_rng = 0x822A1u;
    for (i = 0; i < GN_STATES; ++i) {
        AiPlayerState all[GN_PLAYERS];
        AiBallState ball;
        int32_t feats[AAI_IN_DIMS];
        float distBall, nearestTeam = 1e9f;
        int j;
        AiIntent rule[AI_INTENT_COUNT], learned[AI_INTENT_COUNT], hybrid[AI_INTENT_COUNT];
        int selfIdx = (int)(g_next() % GN_PLAYERS);
        for (k = 0; k < GN_PLAYERS; ++k) {
            all[k].pos.x = g_f01() * 160.0f - 80.0f;
            all[k].pos.z = g_f01() * 110.0f - 55.0f;
            all[k].role = (AiRole)(g_next() % 5);
            all[k].stamina01 = g_f01();
            all[k].onField = 1;
        }
        ball.pos.x = g_f01() * 160.0f - 80.0f;
        ball.pos.z = g_f01() * 110.0f - 55.0f;
        ball.teamInPossession = (int)(g_next() % 3) - 1;
        distBall = sqrtf((all[selfIdx].pos.x - ball.pos.x) * (all[selfIdx].pos.x - ball.pos.x) +
                         (all[selfIdx].pos.z - ball.pos.z) * (all[selfIdx].pos.z - ball.pos.z));
        for (j = 0; j < GN_PLAYERS; ++j) if (j != selfIdx) {
            float dx = all[selfIdx].pos.x - all[j].pos.x, dz = all[selfIdx].pos.z - all[j].pos.z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < nearestTeam) nearestTeam = d;
        }
        ai_ml_features(&all[selfIdx], selfIdx, all, GN_PLAYERS, &ball, feats);
        ai_score_intents_ex(NULL, AI_ML_MODE_RULE, NULL, &all[selfIdx], selfIdx, all, GN_PLAYERS, &ball, rule);
        ai_score_intents_ex(&model, AI_ML_MODE_LEARNED, NULL, &all[selfIdx], selfIdx, all, GN_PLAYERS, &ball, learned);
        ai_score_intents_ex(&model, AI_ML_MODE_HYBRID, NULL, &all[selfIdx], selfIdx, all, GN_PLAYERS, &ball, hybrid);
        fprintf(f, "%s\n    {\"f\": [%d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d], \"ctx\": [%d, %.17g, %.17g, %.17g], \"rule\": [%.17g, %.17g, %.17g, %.17g, %.17g, %.17g, %.17g], \"learned\": [%.17g, %.17g, %.17g, %.17g, %.17g, %.17g, %.17g], \"hybrid\": [%.17g, %.17g, %.17g, %.17g, %.17g, %.17g, %.17g]}",
                first ? "" : ",",
                feats[0], feats[1], feats[2], feats[3], feats[4], feats[5], feats[6], feats[7], feats[8], feats[9], feats[10], feats[11],
                (int)all[selfIdx].role, all[selfIdx].stamina01, distBall, nearestTeam,
                rule[0].utility, rule[1].utility, rule[2].utility, rule[3].utility, rule[4].utility, rule[5].utility, rule[6].utility,
                learned[0].utility, learned[1].utility, learned[2].utility, learned[3].utility, learned[4].utility, learned[5].utility, learned[6].utility,
                hybrid[0].utility, hybrid[1].utility, hybrid[2].utility, hybrid[3].utility, hybrid[4].utility, hybrid[5].utility, hybrid[6].utility);
        first = 0;
    }
    fputs("\n  ]\n}\n", f);
    fclose(f);
    printf("ai_golden_gen: wrote %s\n", out_path);
    return 0;
}
