/*
 * ai_intent_ml_ab.c — #831 ML tactical AI, shared-engine A/B harness.
 *
 * Generates seeded synthetic player states (same distribution family as the
 * trainer's, independent seed) and measures the fixed-point model against the
 * C rule scorer — the numbers in shared/sports_core/AI_INTENT_ML.md come from
 * this file's output, not from trainer-side diagnostics.
 *
 * Metrics: winner agreement overall and per rule-margin bucket, utility MAE,
 * median CPU cost per state for rule vs learned scoring. Determinism: the run
 * is seeded and stateless; repeating it must reproduce the same JSON.
 *
 * Usage: ai_intent_ml_ab <model.aai> <out.json>
 */
#define _POSIX_C_SOURCE 199309L
#include "ai_intent_ml.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define N_STATES 5000
#define N_PLAYERS 12

static unsigned int rng_state;

static unsigned int rng_next(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}
static float rng_f01(void) { return (float)(rng_next() & 0xFFFFFF) / (float)0x1000000; }

static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

int main(int argc, char **argv)
{
    AiMlModel model;
    AiPlayerState players[N_PLAYERS];
    AiBallState ball;
    AiIntent rule[AI_INTENT_COUNT], learned[AI_INTENT_COUNT];
    const char *modelPath, *outPath;
    FILE *out;
    int s, i, k;
    int agree = 0, agreeHybrid = 0;
    int buckets = 5;
    static const double edge[6] = { 0.0, 0.01, 0.03, 0.05, 0.1, 1.0 };
    int bAgree[5] = {0}, bTotal[5] = {0};
    double absErr = 0.0;
    double *tRule, *tLearned;
    int tN = 0;

    if (argc < 3) {
        fprintf(stderr, "usage: %s <model.aai> <out.json>\n", argv[0]);
        return 2;
    }
    modelPath = argv[1];
    outPath = argv[2];
    if (!ai_ml_load(modelPath, &model)) {
        fprintf(stderr, "ai_intent_ml_ab: model missing/refused: %s\n", modelPath);
        return 1;
    }
    tRule = (double *)malloc(sizeof(double) * N_STATES);
    tLearned = (double *)malloc(sizeof(double) * N_STATES);
    if (!tRule || !tLearned) return 1;

    rng_state = 0x822A1u;
    for (s = 0; s < N_STATES; ++s) {
        int ruleBest, learnedBest;
        double sorted[AI_INTENT_COUNT], margin;
        double t0, t1, t2;

        for (i = 0; i < N_PLAYERS; ++i) {
            players[i].pos.x = (rng_f01() * 2.0f - 1.0f) * 60.0f;
            players[i].pos.z = (rng_f01() * 2.0f - 1.0f) * 40.0f;
            players[i].role = (AiRole)(i % AI_ROLE_COUNT);
            players[i].stamina01 = rng_f01();
            players[i].onField = 1;
        }
        ball.pos.x = (rng_f01() * 2.0f - 1.0f) * 55.0f;
        ball.pos.z = (rng_f01() * 2.0f - 1.0f) * 35.0f;
        ball.teamInPossession = (int)(rng_f01() * 3.0f) - 1;

        t0 = now_us();
        if (ai_score_intents(NULL, &players[0], 0, players, N_PLAYERS, &ball, rule) <= 0) continue;
        t1 = now_us();
        if (ai_score_intents_ex(&model, AI_ML_MODE_LEARNED, NULL, &players[0], 0, players, N_PLAYERS, &ball, learned) <= 0) continue;
        t2 = now_us();

        ruleBest = ai_select_best(rule, NULL);
        learnedBest = ai_select_best(learned, NULL);
        if (ruleBest < 0 || learnedBest < 0) continue;

        for (k = 0; k < AI_INTENT_COUNT; ++k) {
            sorted[k] = rule[k].utility;
            absErr += learned[k].utility > rule[k].utility
                          ? (double)(learned[k].utility - rule[k].utility)
                          : (double)(rule[k].utility - learned[k].utility);
        }
        qsort(sorted, AI_INTENT_COUNT, sizeof(double), cmp_double);
        margin = sorted[AI_INTENT_COUNT - 1] - sorted[AI_INTENT_COUNT - 2];
        for (k = 0; k < buckets; ++k) {
            if (margin >= edge[k] && margin < edge[k + 1]) {
                bTotal[k]++;
                if (ruleBest == learnedBest) bAgree[k]++;
                break;
            }
        }
        if (ruleBest == learnedBest) agree++;

        /* hybrid winner */
        {
            AiIntent hyb[AI_INTENT_COUNT];
            if (ai_score_intents_ex(&model, AI_ML_MODE_HYBRID, NULL, &players[0], 0, players, N_PLAYERS, &ball, hyb) > 0) {
                if (ai_select_best(hyb, NULL) == ruleBest) agreeHybrid++;
            }
        }

        tRule[tN] = t1 - t0;
        tLearned[tN] = t2 - t1;
        tN++;
    }

    out = fopen(outPath, "w");
    if (!out) { fprintf(stderr, "ai_intent_ml_ab: cannot write %s\n", outPath); return 1; }
    {
        double medR, medL;
        qsort(tRule, (size_t)tN, sizeof(double), cmp_double);
        qsort(tLearned, (size_t)tN, sizeof(double), cmp_double);
        medR = tN ? tRule[tN / 2] : 0.0;
        medL = tN ? tLearned[tN / 2] : 0.0;
        fprintf(out,
            "{\n"
            "  \"harness\": \"shared/sports_core/tests/ai_intent_ml_ab.c\",\n"
            "  \"seed\": \"0x822A1\",\n"
            "  \"states\": %d,\n"
            "  \"rule_winner_agreement_learned\": %.4f,\n"
            "  \"rule_winner_agreement_hybrid\": %.4f,\n"
            "  \"utility_mae\": %.5f,\n"
            "  \"margin_buckets\": [\n",
            tN,
            tN ? (double)agree / (double)tN : 0.0,
            tN ? (double)agreeHybrid / (double)tN : 0.0,
            tN > 0 ? absErr / (double)(tN * AI_INTENT_COUNT) : 0.0);
        for (k = 0; k < buckets; ++k) {
            fprintf(out,
                "    {\"margin\": \"[%.2f,%.2f)\", \"n\": %d, \"agreement\": %.4f }%s\n",
                edge[k], edge[k + 1], bTotal[k],
                bTotal[k] ? (double)bAgree[k] / (double)bTotal[k] : 0.0,
                k + 1 < buckets ? "," : "");
        }
        fprintf(out,
            "  ],\n"
            "  \"cpu_us_median_rule\": %.2f,\n"
            "  \"cpu_us_median_learned\": %.2f,\n"
            "  \"claims\": \"Equivalence baseline only (clone of the rule scorer). No tactical quality claim.\"\n"
            "}\n",
            medR, medL);
    }
    fclose(out);
    free(tRule);
    free(tLearned);
    printf("ai_intent_ml_ab: %d states -> %s\n", tN, outPath);
    return 0;
}
