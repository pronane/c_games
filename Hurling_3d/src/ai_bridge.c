#include "ai_bridge.h"
#include <string.h>
#include <math.h>

static const AiMlModel *hAiModel;
static AiMlMode hAiMode = AI_ML_MODE_RULE;

void hurling_ai_matcher(const AiMlModel *model, AiMlMode mode)
{
    hAiModel = model;
    hAiMode = mode;
}

int hurling_ai_active(void)
{
    return hAiModel && hAiModel->valid && hAiMode != AI_ML_MODE_RULE;
}

/* Legacy model feature mapping; positional semantics are under review (#959).
 * Do not change independently of the outcome collector and model evaluation. */
AiRole hurling_ai_legacy_role(int idx)
{
    if (idx == 0) return AI_ROLE_KEEPER;
    if (idx >= 1 && idx <= 4) return AI_ROLE_FORWARD;
    if (idx >= 11) return AI_ROLE_BACK;
    if (idx == 5 || idx == 6) return AI_ROLE_RUCK;
    return AI_ROLE_MID;
}

#ifdef GAA_CORRECTED_ROLES
#include "../../shared/gaa/gaa_role_map.h"
AiRole hurling_ai_corrected_role(int idx) { return gaa_corrected_role_hurling(idx); }
#endif

int hurling_ai_score(const GameState *game, int team, int player,
                     AiIntent out[AI_INTENT_COUNT])
{
    AiPlayerState all[AI_MAX_PLAYERS];
    AiBallState ball;
    int n = 0, t, i, selfIdx = -1;

    if (!game || !out || team < 0 || team > 1 || player < 0 || player >= GAME_TEAM_SIZE) return 0;
    for (t = 0; t < 2; ++t) {
        for (i = 0; i < GAME_TEAM_SIZE; ++i) {
            const GamePlayer *p = &game->players[t][i];
            if (p->off) continue;
            if (n >= AI_MAX_PLAYERS) break;
            all[n].pos.x = p->x;
            all[n].pos.z = p->z;
#ifdef GAA_CORRECTED_ROLES
            all[n].role = hurling_ai_corrected_role(i);
#else
            all[n].role = hurling_ai_legacy_role(i);
#endif
            all[n].stamina01 = p->stamina >= 0.0f ? (p->stamina <= 1.0f ? p->stamina : 1.0f) : 0.0f;
            all[n].onField = 1;
            if (t == team && i == player) selfIdx = n;
            n++;
        }
    }
    if (selfIdx < 0 || n == 0) return 0;
    ball.pos.x = game->ball.x;
    ball.pos.z = game->ball.z;
    ball.teamInPossession = game->ball_team;
    return ai_score_intents_ex(hAiModel, hAiMode, NULL, &all[selfIdx], selfIdx,
                               all, n, &ball, out);
}
