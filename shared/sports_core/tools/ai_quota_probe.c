/* #964: observational contest-intent diagnostic, not a live match or quality gate.
 * From the repository root:
 *   cc -std=c99 -O2 -Wall -Wextra -Werror -Ishared/sports_core \
 *      shared/sports_core/tools/ai_quota_probe.c shared/sports_core/ai_intent.c \
 *      shared/sports_core/ai_intent_ml.c -lm -o /tmp/ai-quota-probe
 *   /tmp/ai-quota-probe shared/sports_core/models/tactical_v1.aai
 * Both groups are deliberately flattened: no team identity exists in this API.
 * Swapping groups tests input-order effects, not live match team advantage.
 */
#include "ai_intent_ml.h"
#include <stdio.h>
#include <string.h>

static int run(const AiMlModel *model, AiMlMode mode, const char *name,
               int swap, int strong)
{
    AiPlayerState players[6];
    AiBallState ball = {{0, 0}, -1};
    AiIntent intents[AI_MAX_PLAYERS];
    AiIntentConfig cfg;
    int diagnostics[AI_INTENT_COUNT], only[AI_INTENT_COUNT];
    memset(players, 0, sizeof players);
    ai_intent_config_default(&cfg);
    cfg.contestQuota = 2;
    if (strong) {
        cfg.roleWeight = 1.0f;
        cfg.spaceWeight = cfg.pressureWeight = cfg.fatigueWeight = 0.0f;
    }
    for (int i = 0; i < 6; ++i) {
        int physical = (i + 3 * swap) % 6;
        players[i].pos.x = (float)(physical < 3 ? physical - 3 : physical - 2);
        players[i].role = AI_ROLE_RUCK;
        players[i].stamina01 = 1.0f;
        players[i].onField = 1;
    }
    if (ai_team_intents_ex(model, mode, &cfg, players, 6, &ball, intents, diagnostics) != 6 ||
        ai_team_intents_ex(model, mode, &cfg, players, 6, &ball, NULL, only) != 6 ||
        memcmp(diagnostics, only, sizeof diagnostics) != 0) {
        fprintf(stderr, "selection failed or optional-output diagnostics disagree\n");
        return 0;
    }
    printf("%s,%s,%d,%d", name, strong ? "strong_role" : "default", swap,
           diagnostics[AI_INTENT_CONTEST]);
    for (int physical = 0; physical < 6; ++physical) {
        int i = (physical + 3 * swap) % 6;
        printf(",%d", intents[i].kind == AI_INTENT_CONTEST);
    }
    putchar('\n');
    return 1;
}

int main(int argc, char **argv)
{
    AiMlModel model;
    if (argc != 2 || !ai_ml_load(argv[1], &model)) {
        fprintf(stderr, "usage: %s path/to/tactical_model.aai\n", argv[0]);
        return 1;
    }
    puts("mode,weights,swap,contests,x-3,x-2,x-1,x1,x2,x3");
    for (int mode = AI_ML_MODE_RULE; mode <= AI_ML_MODE_HYBRID; ++mode) {
        const char *name = mode == AI_ML_MODE_RULE ? "rule" :
                           mode == AI_ML_MODE_LEARNED ? "learned" : "hybrid";
        for (int strong = 0; strong <= 1; ++strong)
            for (int swap = 0; swap <= 1; ++swap)
                if (!run(&model, (AiMlMode)mode, name, swap, strong)) return 1;
    }
    return 0;
}
