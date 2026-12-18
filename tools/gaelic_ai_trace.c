/* #989: cross-runner trace of the exact ai_match_ab setup; observational only.
 * Hash covers the fields in game_state_hash, not the complete simulation.
 * Run from Gaelic_Football_3d so the same model path is used as ai_match_ab.
 */
#include "game.h"
#include "ai_adapter.h"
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
    puts("mode,seed,tick,hash,ball_team,ball_player,ball_x,ball_z,ball_height,rng,event");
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
                printf("%s,%u,%d,%08" PRIx32 ",%d,%d,%a,%a,%a,%" PRIu32 ",%d\n",
                       names[m], seed, tick, game_state_hash(&game), game.ball_team,
                       game.ball_player, (double)game.ball.x, (double)game.ball.z,
                       (double)game.ball.height, (uint32_t)game.rng, (int)game.event);
            }
        }
    }
    ga_ai_matcher(NULL, AI_ML_MODE_RULE);
    return ferror(stdout) ? 1 : 0;
}
