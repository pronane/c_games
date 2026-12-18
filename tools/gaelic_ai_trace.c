/* #989: cross-runner trace of the exact ai_match_ab setup; observational only.
 * Hash covers the fields in game_state_hash, not the complete simulation.
 * Run from Gaelic_Football_3d so the same model path is used as ai_match_ab.
 */
#include "game.h"
#include "ai_adapter.h"
#include "gaa_netplay.h"
#include <inttypes.h>
#include <stdio.h>

int main(void)
{
    static const char *const names[] = {"rule", "learned", "hybrid"};
    AiMlModel model;
    if (!ai_ml_load("../shared/sports_core/models/tactical_v1.aai", &model)) {
        fputs("model load failed\n", stderr);
        return 1;
    }
    puts("mode,seed,tick,hash,ball_team,ball_player,ball_x,ball_z,ball_height,rng,event,players");
    for (int m = 0; m < 3; ++m) {
        for (int match = 0; match < 4; ++match) {
            GameState game;
            unsigned seed = 3822u + (unsigned)match * 7919u;
            game_init(&game);
            game.rng = seed;
            game.team_selected[0] = 9;
            game.team_selected[1] = 10;
            game.selected_player = 9;
            game.tactical_ai = 1;
            ga_ai_matcher(m == AI_ML_MODE_RULE ? NULL : &model, (AiMlMode)m);
            for (int tick = 1; tick <= 3600; ++tick) {
                game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
                printf("%s,%u,%d,%08" PRIx32 ",%d,%d,%a,%a,%a,%" PRIu32 ",%d,",
                       names[m], seed, tick, game_state_hash(&game), game.ball_team,
                       game.ball_player, (double)game.ball.x, (double)game.ball.z,
                       (double)game.ball.height, (uint32_t)game.rng, (int)game.event);
                /* Same quantised fields as game_state_hash, grouped per player.
                 * These fingerprints are diagnostic and may collide too. */
                for (int team = 0; team < 2; ++team) {
                    for (int player = 0; player < GAME_TEAM_SIZE; ++player) {
                        const GamePlayer *p = &game.players[team][player];
                        uint32_t h = 2166136261u;
                        h = gaa_fnv_f32(h, p->x);
                        h = gaa_fnv_f32(h, p->z);
                        h = gaa_fnv_f32(h, p->facing_x);
                        h = gaa_fnv_f32(h, p->facing_z);
                        h = gaa_fnv_f32(h, p->stamina);
                        h = gaa_fnv_i32(h, p->action);
                        h = gaa_fnv_f32(h, p->action_time);
                        h = gaa_fnv_i32(h, p->off);
                        printf("%08" PRIx32, h);
                    }
                }
                putchar('\n');
            }
        }
    }
    ga_ai_matcher(NULL, AI_ML_MODE_RULE);
    return ferror(stdout) ? 1 : 0;
}
