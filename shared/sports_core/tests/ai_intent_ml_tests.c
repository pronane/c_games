/*
 * ai_intent_ml_tests.c — #831 ML tactical AI, shared-engine contract tests.
 *
 * Pins: the fallback contract (NULL model = legacy ai_score_intents bit-
 * identical in every mode, contest quota included), RULE mode bit-identity
 * with a model loaded, the .aai format/licence gates, hand-computed fixed-
 * point inference goldens (ReLU6, floor-shifts, output clamp), the hybrid
 * confidence gate, and deterministic repeat selection.
 */
#include "ai_intent_ml.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;

static void check(int cond, const char *what)
{
    if (!cond) { printf("FAIL: %s\n", what); fails++; }
}

static void fill_state(AiPlayerState *p, float x, float z, AiRole role, float stamina)
{
    p->pos.x = x; p->pos.z = z;
    p->role = role;
    p->stamina01 = stamina;
    p->onField = 1;
}

static int same_intents(const AiIntent *a, const AiIntent *b, int n)
{
    int i;
    for (i = 0; i < n; ++i) {
        if (a[i].kind != b[i].kind) return 0;
        if (memcmp(&a[i].target, &b[i].target, sizeof(a[i].target)) != 0) return 0;
        if (memcmp(&a[i].utility, &b[i].utility, sizeof(a[i].utility)) != 0) return 0;
        if (memcmp(&a[i].uSpace, &b[i].uSpace, sizeof(a[i].uSpace)) != 0) return 0;
        if (memcmp(&a[i].uPressure, &b[i].uPressure, sizeof(a[i].uPressure)) != 0) return 0;
        if (memcmp(&a[i].uRole, &b[i].uRole, sizeof(a[i].uRole)) != 0) return 0;
        if (memcmp(&a[i].uFatigue, &b[i].uFatigue, sizeof(a[i].uFatigue)) != 0) return 0;
    }
    return 1;
}

static void make_squad(AiPlayerState *players, int n)
{
    int i;
    for (i = 0; i < n; ++i) {
        float x = -30.0f + 6.5f * (float)i;
        float z = -20.0f + 4.0f * (float)(i % 7);
        AiRole role = (AiRole)(i % AI_ROLE_COUNT);
        fill_state(&players[i], x, z, role, 0.4f + 0.06f * (float)(i % 9));
    }
}

/* ---- fallback + mode identity ---- */

static void check_fallback_parity(void)
{
    AiPlayerState players[12];
    AiBallState ball;
    AiIntent rule[AI_INTENT_COUNT], got[AI_INTENT_COUNT];
    AiIntent ruleTeam[AI_MAX_PLAYERS], gotTeam[AI_MAX_PLAYERS];
    int diagRule[AI_INTENT_COUNT], diagGot[AI_INTENT_COUNT];
    AiMlMode modes[3] = { AI_ML_MODE_RULE, AI_ML_MODE_LEARNED, AI_ML_MODE_HYBRID };
    int m, i;

    make_squad(players, 12);
    ball.pos.x = 3.0f; ball.pos.z = 1.5f;
    ball.teamInPossession = 0;

    check(ai_score_intents(NULL, &players[0], 0, players, 12, &ball, rule) == AI_INTENT_COUNT,
          "rule scoring works");
    for (m = 0; m < 3; ++m) {
        check(ai_score_intents_ex(NULL, modes[m], NULL, &players[0], 0, players, 12, &ball, got) == AI_INTENT_COUNT,
              "ex scoring works with NULL model");
        check(same_intents(rule, got, AI_INTENT_COUNT),
              "NULL model: per-player scoring bit-identical in every mode");
    }

    memset(ruleTeam, 0, sizeof ruleTeam);
    check(ai_team_intents(NULL, players, 12, &ball, ruleTeam, diagRule) > 0, "rule team works");
    for (m = 0; m < 3; ++m) {
        int n;
        memset(gotTeam, 0, sizeof gotTeam);
        n = ai_team_intents_ex(NULL, modes[m], NULL, players, 12, &ball, gotTeam, diagGot);
        check(n > 0 && same_intents(ruleTeam, gotTeam, AI_MAX_PLAYERS), "NULL model: team identical");
        for (i = 0; i < AI_INTENT_COUNT; ++i) check(diagRule[i] == diagGot[i], "NULL model: diagnostics identical");
    }

    /* RULE mode with a real model loaded stays bit-identical */
    {
        AiMlModel model;
        check(ai_ml_load("../shared/sports_core/models/tactical_v1.aai", &model), "model loads");
        check(ai_score_intents_ex(&model, AI_ML_MODE_RULE, NULL, &players[0], 0, players, 12, &ball, got) == AI_INTENT_COUNT,
              "RULE mode works with model");
        check(same_intents(rule, got, AI_INTENT_COUNT), "RULE mode bit-identical with model loaded");
        memset(gotTeam, 0, sizeof gotTeam);
        check(ai_team_intents_ex(&model, AI_ML_MODE_RULE, NULL, players, 12, &ball, gotTeam, diagGot) > 0
              && same_intents(ruleTeam, gotTeam, AI_MAX_PLAYERS), "RULE team bit-identical with model loaded");
    }
}

/* Optional outputs must not switch quota processing off (#964). */
static void check_optional_team_outputs(void)
{
    AiPlayerState players[4];
    AiBallState ball = {{0.0f, 0.0f}, -1};
    AiIntentConfig cfg;
    AiMlModel model;
    AiMlMode modes[] = {AI_ML_MODE_RULE, AI_ML_MODE_LEARNED, AI_ML_MODE_HYBRID};
    int diag[AI_INTENT_COUNT], diagOnly[AI_INTENT_COUNT];
    AiIntent withDiag[AI_MAX_PLAYERS], withoutDiag[AI_MAX_PLAYERS];
    ai_intent_config_default(&cfg);
    cfg.contestQuota = 1;
    memset(&model, 0, sizeof model);
    model.valid = 1;
    model.b2[AI_INTENT_CONTEST] = (int32_t)(0.70 * 1073741824.0);
    model.b2[AI_INTENT_SHORT] = (int32_t)(0.65 * 1073741824.0);
    for (int i = 0; i < 4; ++i) fill_state(&players[i], (float)i, 0.0f, AI_ROLE_RUCK, 1.0f);
    check(ai_team_intents(&cfg, players, 4, &ball, withDiag, diag) == 4,
          "rule team with both outputs");
    check(ai_team_intents(&cfg, players, 4, &ball, withoutDiag, NULL) == 4 &&
          same_intents(withDiag, withoutDiag, 4), "rule team ignores diagnostic output presence");
    check(ai_team_intents(NULL, players, 4, &ball, withDiag, diag) == 4 &&
          ai_team_intents(NULL, players, 4, &ball, withoutDiag, NULL) == 4 &&
          same_intents(withDiag, withoutDiag, 4), "NULL config preserves output parity");
    {
        AiIntentConfig defaultCfg;
        ai_intent_config_default(&defaultCfg);
        check(ai_team_intents(NULL, players, 4, &ball, withDiag, diag) == 4 &&
              ai_team_intents(&defaultCfg, players, 4, &ball, withoutDiag, diagOnly) == 4 &&
              same_intents(withDiag, withoutDiag, 4) && memcmp(diag, diagOnly, sizeof diag) == 0,
              "NULL config uses the default quota");
    }
    {
        AiIntentConfig strong = cfg;
        strong.spaceWeight = strong.pressureWeight = strong.fatigueWeight = 0.0f;
        strong.roleWeight = 1.0f;
        check(ai_team_intents(&strong, players, 4, &ball, withDiag, diag) == 4 &&
              ai_team_intents(&strong, players, 4, &ball, NULL, diagOnly) == 4 &&
              diag[AI_INTENT_CONTEST] == 4 && memcmp(diag, diagOnly, sizeof diag) == 0,
              "diagnostic-only selection respects strong contest utility");
    }
    players[3].onField = 0;
    check(ai_team_intents(&cfg, players, 4, &ball, withDiag, diag) == 3 &&
          ai_team_intents(&cfg, players, 4, &ball, NULL, diagOnly) == 3 &&
          memcmp(diag, diagOnly, sizeof diag) == 0, "inactive player diagnostic parity");
    players[3].onField = 1;
    for (int m = 0; m < 3; ++m) {
        memset(withDiag, 0, sizeof withDiag);
        memset(withoutDiag, 0, sizeof withoutDiag);
        check(ai_team_intents_ex(&model, modes[m], &cfg, players, 4, &ball, withDiag, diag) == 4,
              "team selection with both outputs");
        check(diag[AI_INTENT_CONTEST] == 1, "fixture exercises contest demotion");
        check(ai_team_intents_ex(&model, modes[m], &cfg, players, 4, &ball, withoutDiag, NULL) == 4,
              "team selection without diagnostics");
        check(same_intents(withDiag, withoutDiag, 4), "diagnostics do not change intents");
        check(ai_team_intents_ex(&model, modes[m], &cfg, players, 4, &ball, NULL, diagOnly) == 4,
              "diagnostic-only team selection");
        check(memcmp(diag, diagOnly, sizeof diag) == 0, "intent output does not change diagnostics");
        check(ai_team_intents_ex(&model, modes[m], &cfg, players, 4, &ball, NULL, NULL) == 4,
              "team selection with neither optional output");
        players[0].stamina01 = NAN;
        withDiag[0].kind = AI_INTENT_CONTEST;
        check(ai_team_intents_ex(&model, modes[m], &cfg, players, 4, &ball, withDiag, diag) == 3 &&
              diag[AI_INTENT_CONTEST] == 1 && withDiag[0].kind == AI_INTENT_CONTEST,
              "invalid on-field player is not selected or demoted");
        check(ai_team_intents_ex(&model, modes[m], &cfg, players, 4, &ball, NULL, diagOnly) == 3 &&
              memcmp(diag, diagOnly, sizeof diag) == 0, "invalid player diagnostic parity");
        players[0].stamina01 = 1.0f;
    }
}

/* ---- .aai format + licence gates (temp files) ---- */

static unsigned char real_model[4096];
static size_t real_len = 0;

static int load_buf_as(const unsigned char *buf, size_t len, const char *path)
{
    AiMlModel model;
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f) return 0;
    fwrite(buf, 1, len, f);
    fclose(f);
    ok = ai_ml_load(path, &model);
    remove(path);
    return ok;
}

static void check_gates(void)
{
    unsigned char buf[4096];
    FILE *f = fopen("../shared/sports_core/models/tactical_v1.aai", "rb");
    check(f != NULL, "model file present");
    if (!f) return;
    real_len = fread(real_model, 1, sizeof real_model, f);
    fclose(f);
    check(real_len > 16, "model file non-trivial");
    check(load_buf_as(real_model, real_len, "tmp_aai_ok.aai"), "pristine model loads");

    memcpy(buf, real_model, real_len);
    buf[0] ^= 0xFF;
    check(!load_buf_as(buf, real_len, "tmp_aai_m.aai"), "bad magic refused");
    memcpy(buf, real_model, real_len);
    buf[4] = 2;
    check(!load_buf_as(buf, real_len, "tmp_aai_v.aai"), "bad version refused");
    memcpy(buf, real_model, real_len);
    buf[8] = 11;
    check(!load_buf_as(buf, real_len, "tmp_aai_d.aai"), "bad in_dims refused");
    memcpy(buf, real_model, real_len);
    buf[12] = 7;
    check(!load_buf_as(buf, real_len, "tmp_aai_h.aai"), "bad hidden refused");
    check(!load_buf_as(real_model, real_len / 2, "tmp_aai_t.aai"), "truncated body refused");

    /* provenance record: after header(16) + W1(16*12*4) + b1(16*4) + W2(7*16*4) + b2(7*4) + sha(32) */
    {
        size_t prov = 16 + 16 * 12 * 4 + 16 * 4 + 7 * 16 * 4 + 7 * 4;
        memcpy(buf, real_model, real_len);
        buf[prov + 32 + 64 + 256] = 'P'; /* training_licence first byte */
        check(!load_buf_as(buf, real_len, "tmp_aai_l.aai"), "uncleared licence refused");
        memcpy(buf, real_model, real_len);
        buf[prov + 32] = 0; /* trainer first byte */
        check(!load_buf_as(buf, real_len, "tmp_aai_tr.aai"), "empty trainer refused");
    }
}

/* ---- fixed-point inference goldens ---- */

static void check_infer_goldens(void)
{
    AiMlModel model;
    int32_t x[AAI_IN_DIMS], y[AAI_OUT_DIMS];
    int i;

    memset(&model, 0, sizeof model);
    model.valid = 1;
    /* All values exact integer maths (see ai_ml_infer):
     * x[0] = 32767; hidden 0: W1[0][0] = 1.0 -> h0 = floor(32768*32767/2^15) = 32767
     * hidden 1: W1[1][0] = 7.0 -> z>>15 = 7*32768-3 = 229373 -> ReLU6 clamp -> h1 = 196608
     * hidden 2: b1 = -1.0 -> h2 = 0 (ReLU) */
    model.W1[0 * AAI_IN_DIMS + 0] = 1 << 15;
    model.W1[1 * AAI_IN_DIMS + 0] = 7 * (1 << 15);
    model.b1[2] = (int32_t)(-1 * 1073741824LL);
    /* y0 = 1.0*h0 = 32767; y1 = 2.0*h1 = 393216 -> clamp 32768;
     * y2 = 0.5*h0 -> floor(16384*32767/2^15) = 16383; y3 = 0.25*h0 -> 8191;
     * y4 = b2 = -1.0 -> clamp 0 */
    model.W2[0 * AAI_HIDDEN + 0] = 1 << 15;
    model.W2[1 * AAI_HIDDEN + 1] = 2 << 15;
    model.W2[2 * AAI_HIDDEN + 0] = 1 << 14;
    model.W2[3 * AAI_HIDDEN + 0] = 1 << 13;
    model.b2[4] = (int32_t)(-1 * 1073741824LL);

    for (i = 0; i < AAI_IN_DIMS; ++i) x[i] = 0;
    x[0] = 32767;
    ai_ml_infer(&model, x, y);
    check(y[0] == 32767, "golden: 1.0*h0 exact");
    check(y[1] == 32768, "golden: saturated h1 output clamps at 32768");
    check(y[2] == 16383, "golden: 0.5*h0 floor-shift exact");
    check(y[3] == 8191, "golden: 0.25*h0 floor-shift exact");
    check(y[4] == 0, "golden: negative output clamps at 0");
    check(y[5] == 0 && y[6] == 0, "golden: zero rows produce zero");

    /* ReLU6 saturation is on: h1 clamped at 6*32768 */
    {
        int32_t y2[AAI_OUT_DIMS];
        ai_ml_infer(&model, x, y2);
        check(memcmp(y, y2, sizeof y) == 0, "inference repeat is bit-identical");
    }
}

/* ---- learned + hybrid selection ---- */

static void check_modes(void)
{
    AiMlModel model;
    AiPlayerState players[12];
    AiBallState ball;
    AiIntent rule[AI_INTENT_COUNT], learned[AI_INTENT_COUNT], hybrid[AI_INTENT_COUNT];
    int ruleBest, challenger;

    make_squad(players, 12);
    ball.pos.x = 3.0f; ball.pos.z = 1.5f;
    ball.teamInPossession = 0;

    check(ai_score_intents(NULL, &players[0], 0, players, 12, &ball, rule) == AI_INTENT_COUNT, "rule ok");
    ruleBest = ai_select_best(rule, NULL);
    challenger = (ruleBest + 1) % AI_INTENT_COUNT;

    /* Constant-output model (W2 = 0, b2 = Q30 utilities): learned utilities are
     * input-independent, so margins are directly controlled. */
    memset(&model, 0, sizeof model);
    model.valid = 1;
    model.b2[challenger] = (int32_t)(0.90 * 1073741824.0);
    model.b2[ruleBest] = (int32_t)(0.20 * 1073741824.0);

    check(ai_score_intents_ex(&model, AI_ML_MODE_LEARNED, NULL, &players[0], 0, players, 12, &ball, learned) == AI_INTENT_COUNT,
          "learned ok");
    check(ai_select_best(learned, NULL) == challenger, "model winner is the boosted intent");
    check(learned[challenger].utility == (float)((int32_t)(0.90 * 1073741824.0) >> 15) / 32768.0f,
          "learned utility equals model output");

    /* Hybrid, wide margin (0.90 - 0.20 = 0.70 >= 0.05): override sticks. */
    check(ai_score_intents_ex(&model, AI_ML_MODE_HYBRID, NULL, &players[0], 0, players, 12, &ball, hybrid) == AI_INTENT_COUNT,
          "hybrid ok");
    check(ai_select_best(hybrid, NULL) == challenger, "hybrid keeps confident override");

    /* Hybrid, narrow margin (0.51 - 0.50 = 0.01 < 0.05): revert to rule. */
    model.b2[challenger] = (int32_t)(0.51 * 1073741824.0);
    model.b2[ruleBest] = (int32_t)(0.50 * 1073741824.0);
    check(ai_score_intents_ex(&model, AI_ML_MODE_HYBRID, NULL, &players[0], 0, players, 12, &ball, hybrid) == AI_INTENT_COUNT,
          "hybrid narrow ok");
    check(same_intents(rule, hybrid, AI_INTENT_COUNT), "narrow override reverts to rule utilities");
}

int main(void)
{
    check_fallback_parity();
    check_optional_team_outputs();
    check_gates();
    check_infer_goldens();
    check_modes();
    if (fails) { printf("ai_intent_ml_tests: %d failures\n", fails); return 1; }
    printf("ai_intent_ml_tests: all ok\n");
    return 0;
}
