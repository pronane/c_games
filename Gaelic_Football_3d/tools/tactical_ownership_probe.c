/* #948: seeded, headless ownership diagnostics; not a gameplay quality gate.
 * Run: make tactical-ownership-probe && ./tactical_ownership_probe
 * One CSV row per seed. A displacement is the net change over a whole tick;
 * collisions and other systems can contribute, not just the tactical adapter.
 * Compare the same seeds, build flags and revision when testing a candidate.
 */
#include "game.h"
#include <math.h>
#include <stdio.h>

int main(void)
{
    puts("seed,home_score,away_score,free_awards,home_possession_ticks,away_possession_ticks,"
         "pickup_starts,pickup_active_ticks,pickup_moved_ticks,tackle_active_ticks,"
         "tackle_moved_ticks,spacing_samples,mean_nearest_m");
    for (unsigned int seed = 1; seed <= 20; ++seed) {
        GameState game;
        int starts = 0, pickup_ticks = 0, pickup_moved = 0;
        int tackle_ticks = 0, tackle_moved = 0, samples = 0, possession[2] = {0, 0};
        double nearest = 0.0;
        game_init(&game);
        game_apply_canonical_action_timing();
        game.rng = seed;
        game.ai_support = 0;
        game.tactical_ai = 1;
        game.enforce_three_v_three = 1;
        for (int tick = 0; tick < 180 * 60; ++tick) {
            int pt = game.pickup_team, pp = game.pickup_player;
            int tackling[2][GAME_TEAM_SIZE];
            float x[2][GAME_TEAM_SIZE], z[2][GAME_TEAM_SIZE];
            for (int t = 0; t < 2; ++t) {
                for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
                    GamePlayer *p = &game.players[t][i];
                    tackling[t][i] = p->action == GAME_ACT_TACKLE;
                    x[t][i] = p->x;
                    z[t][i] = p->z;
                }
            }
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            if (pt < 0 && game.pickup_team >= 0) ++starts;
            if (pt >= 0 && pt < 2 && pp >= 0 && pp < GAME_TEAM_SIZE &&
                game.pickup_team == pt && game.pickup_player == pp) {
                ++pickup_ticks;
                if (hypotf(game.players[pt][pp].x - x[pt][pp],
                           game.players[pt][pp].z - z[pt][pp]) > 1e-5f) ++pickup_moved;
            }
            for (int t = 0; t < 2; ++t) {
                for (int i = 0; i < GAME_TEAM_SIZE; ++i) {
                    GamePlayer *p = &game.players[t][i];
                    if (!tackling[t][i] || p->action != GAME_ACT_TACKLE) continue;
                    ++tackle_ticks;
                    if (hypotf(p->x - x[t][i], p->z - z[t][i]) > 1e-5f) ++tackle_moved;
                }
            }
            if (game.ball_team >= 0 && game.ball_team < 2) ++possession[game.ball_team];
            if (tick % 30 == 0 && !game.restart_pending) {
                GameSpacingTelemetry spacing;
                game_measure_spacing(&game, &spacing);
                ++samples;
                nearest += spacing.mean_nearest_neighbour_m;
            }
        }
        printf("%u,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.6f\n", seed,
               game_total_score(&game, 0), game_total_score(&game, 1), game.fouls,
               possession[0], possession[1], starts, pickup_ticks, pickup_moved,
               tackle_ticks, tackle_moved, samples, samples ? nearest / samples : 0.0);
    }
    return 0;
}
