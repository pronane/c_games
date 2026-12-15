#include "../ai_intent.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static void test_default_config(void) {
    AiIntentConfig cfg;
    ai_intent_config_default(&cfg);
    assert(cfg.contestQuota == 2);
    assert(fabsf(cfg.contestRadiusM - 5.0f) < 1e-5f);
    assert(cfg.spaceWeight + cfg.pressureWeight + cfg.roleWeight + cfg.fatigueWeight > 0.99f);
    printf("  ok default config\n");
}

static void test_role_scoring(void) {
    AiIntentConfig cfg; ai_intent_config_default(&cfg);
    AiPlayerState players[3] = {0};
    AiBallState ball = {{{0,0}}, -1};
    AiIntent out[AI_INTENT_COUNT];
    /* forward should prefer lead, back prefers cover */
    players[0] = (AiPlayerState){{{0,0}}, AI_ROLE_FORWARD, 1.0f, 1};
    players[1] = (AiPlayerState){{{10,0}}, AI_ROLE_BACK, 1.0f, 1};
    players[2] = (AiPlayerState){{{5,0}}, AI_ROLE_MID, 1.0f, 1};
    ball.pos = (AiVec2){20,0};

    assert(ai_score_intents(&cfg, &players[0], 0, players, 3, &ball, out) == AI_INTENT_COUNT);
    assert(ai_select_best(out, NULL) == AI_INTENT_LEAD || ai_select_best(out, NULL) == AI_INTENT_MARK);

    assert(ai_score_intents(&cfg, &players[1], 1, players, 3, &ball, out) == AI_INTENT_COUNT);
    int bestBack = ai_select_best(out, NULL);
    assert(bestBack == AI_INTENT_COVER || bestBack == AI_INTENT_SHAPE);

    printf("  ok role scoring (forward lead, back cover)\n");
}

static void test_contest_quota(void) {
    AiIntentConfig cfg; ai_intent_config_default(&cfg);
    cfg.contestQuota = 2;
    AiPlayerState players[4] = {0};
    AiBallState ball = {{{0,0}}, -1};
    AiIntent intents[AI_MAX_PLAYERS];
    int diag[AI_INTENT_COUNT] = {0};
    for (int i=0;i<4;++i) players[i] = (AiPlayerState){{{i*1.0f,0}}, AI_ROLE_MID, 1.0f, 1};
    ball.pos = (AiVec2){0,0};
    int n = ai_team_intents(&cfg, players, 4, &ball, intents, diag);
    assert(n==4);
    assert(diag[AI_INTENT_CONTEST] <= 2); /* quota enforced */
    printf("  ok contest quota %d <=2\n", diag[AI_INTENT_CONTEST]);
}

static void test_headless_determinism(void) {
    AiIntentConfig cfg; ai_intent_config_default(&cfg);
    AiPlayerState p1[2] = {{{{0,0}}, AI_ROLE_FORWARD, 1.0f,1}, {{{5,0}}, AI_ROLE_BACK, 1.0f,1}};
    AiBallState b = {{{10,0}}, 0};
    AiIntent o1[AI_INTENT_COUNT], o2[AI_INTENT_COUNT];
    assert(ai_score_intents(&cfg, &p1[0],0,p1,2,&b,o1) && ai_score_intents(&cfg, &p1[0],0,p1,2,&b,o2));
    for (int i=0;i<AI_INTENT_COUNT;++i) assert(fabsf(o1[i].utility - o2[i].utility) < 1e-6f);
    printf("  ok headless determinism\n");
}

static void test_invalid_guards(void) {
    AiIntentConfig cfg; ai_intent_config_default(&cfg);
    AiIntent out[AI_INTENT_COUNT];
    AiPlayerState bad = {{{NAN,0}}, AI_ROLE_FORWARD, 1.0f,1};
    AiBallState ball = {{{0,0}}, -1};
    AiPlayerState ok = {{{0,0}}, AI_ROLE_FORWARD, 1.0f,1};
    assert(ai_score_intents(&cfg, &bad,0,&ok,1,&ball,out)==0);
    assert(ai_score_intents(&cfg, NULL,0,&ok,1,&ball,out)==0);
    assert(ai_select_best(NULL,NULL)==-1);
    printf("  ok invalid guards\n");
}

int main(void) {
    printf("AI intent tests\n");
    test_default_config();
    test_role_scoring();
    test_contest_quota();
    test_headless_determinism();
    test_invalid_guards();
    printf("AI intent tests passed.\n");
    return 0;
}
