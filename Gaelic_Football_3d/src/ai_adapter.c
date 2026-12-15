#include "ai_adapter.h"
#include "../../shared/sports_core/ai_intent.h"
#include <string.h>
#include <math.h>

static AiRole ga_role_for_player(int team, int idx) {
    (void)team;
    if (idx == 0) return AI_ROLE_KEEPER;
    if (idx >= 1 && idx <= 3) return AI_ROLE_FORWARD;
    if (idx >= 12) return AI_ROLE_BACK;
    if (idx == 4 || idx == 5) return AI_ROLE_RUCK;
    return AI_ROLE_MID;
}

static int ga_game_ai_from_intent(AiIntentKind k) {
    switch (k) {
    case AI_INTENT_CONTEST: return GAME_AI_CONTEST_LOOSE;
    case AI_INTENT_SHORT: return GAME_AI_SUPPORT_CLOSE;
    case AI_INTENT_OUTLET: return GAME_AI_SUPPORT_DEEP;
    case AI_INTENT_LEAD: return GAME_AI_SUPPORT_DEEP;
    case AI_INTENT_COVER: return GAME_AI_MARK_GOALSIDE;
    case AI_INTENT_MARK: return GAME_AI_MARK_GOALSIDE;
    case AI_INTENT_SHAPE: return GAME_AI_FORMATION;
    default: return GAME_AI_NONE;
    }
}

int ga_ai_update_shared(GameState *game, float delta_time) {
    AiPlayerState all[AI_MAX_PLAYERS];
    AiBallState ball;
    AiIntentConfig cfg;
    AiIntent intents[AI_MAX_PLAYERS];
    int diag[AI_INTENT_COUNT] = {0};
    int n = 0, team, idx, assigned = 0;

    if (!game || !game->tactical_ai) return 0;
    if (delta_time < 0 || !isfinite(delta_time)) return 0;

    ai_intent_config_default(&cfg);
    cfg.contestQuota = 2;
    cfg.contestRadiusM = 5.0f;

    for (team = 0; team < 2; ++team) {
        for (idx = 0; idx < GAME_TEAM_SIZE; ++idx) {
            GamePlayer *p = &game->players[team][idx];
            if (n >= AI_MAX_PLAYERS) break;
            if (p->off) continue;
            all[n].pos.x = p->x;
            all[n].pos.z = p->z;
            all[n].role = ga_role_for_player(team, idx);
            all[n].stamina01 = 1.0f;
            all[n].onField = 1;
            n++;
        }
    }
    if (n == 0) return 0;

    ball.pos.x = game->ball.x;
    ball.pos.z = game->ball.z;
    ball.teamInPossession = game->ball_team;

    int onField = ai_team_intents(&cfg, all, n, &ball, intents, diag);
    if (onField <= 0) return 0;

    int flat = 0;
    for (team = 0; team < 2; ++team) {
        for (idx = 0; idx < GAME_TEAM_SIZE; ++idx) {
            GamePlayer *p = &game->players[team][idx];
            if (p->off) continue;
            if (flat >= n) break;
            AiIntentKind kind = intents[flat].kind;
            int gameIntent = ga_game_ai_from_intent(kind);
            if (kind == AI_INTENT_SHORT || kind == AI_INTENT_OUTLET || kind == AI_INTENT_LEAD
                || kind == AI_INTENT_COVER || kind == AI_INTENT_SHAPE || kind == AI_INTENT_MARK) {
                /* preserve legacy support when ai_support drove it (see core_tests) */
                if (p->ai_intent == GAME_AI_SUPPORT_CLOSE || p->ai_intent == GAME_AI_SUPPORT_DEEP) {
                    flat++;
                    continue;
                }
                float tx = intents[flat].target.x;
                float tz = intents[flat].target.z;
                float dx = tx - p->x, dz = tz - p->z;
                float d = sqrtf(dx*dx + dz*dz);
                if (d > 0.8f) {
                    float speed = d > 5.0f ? 8.2f : 5.8f;
                    float step = fminf(speed * delta_time, d);
                    p->facing_x = dx / d; p->facing_z = dz / d;
                    p->x += p->facing_x * step;
                    p->z += p->facing_z * step;
                    p->movement = fminf(step / (8.2f * delta_time), 1.0f);
                } else {
                    p->movement *= 0.5f;
                }
                p->ai_intent = gameIntent;
                assigned++;
            }
            flat++;
        }
    }
    (void)diag;
    return assigned;
}
