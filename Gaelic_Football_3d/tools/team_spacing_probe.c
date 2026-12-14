/* Three fixed 45-second CPU-v-CPU runs, sampled at 2 Hz during live play.
 * Intent tags and spacing are diagnostics, not proof of good play or visual
 * acceptance. Run: make team-spacing-probe && ./team_spacing_probe
 */
#include "game.h"
#include <stdio.h>

int main(void)
{
    static const unsigned seeds[] = {11, 42, 123};
    for (int k = 0; k < 3; ++k) {
        GameState game;
        GameSpacingTelemetry spacing;
        int samples = 0, within5 = 0, close = 0, deep = 0, selected_active = 0;
        double nearest = 0.0;
        game_init(&game);
        game.rng = seeds[k];
        game.ai_support = 1;
        game.tactical_ai = 1;
        game.enforce_three_v_three = 1;
        game_apply_canonical_action_timing();
        for (int i = 0; i < 45 * 30; ++i) {
            game_update_two(&game, NULL, NULL, 1.0f / 30.0f);
            if (i % 15 != 0 || game.restart_pending) continue;
            game_measure_spacing(&game, &spacing);
            ++samples;
            within5 += spacing.players_within_5m_of_ball;
            nearest += spacing.mean_nearest_neighbour_m;
            for (int team = 0; team < 2; ++team) {
                for (int player = 1; player < GAME_TEAM_SIZE; ++player) {
                    int intent = game.players[team][player].ai_intent;
                    if (intent == GAME_AI_SUPPORT_CLOSE) ++close;
                    if (intent == GAME_AI_SUPPORT_DEEP) ++deep;
                }
            }
            if (game.selected_player >= 0 && game.selected_player < GAME_TEAM_SIZE) {
                int intent = game.players[0][game.selected_player].ai_intent;
                if (intent == GAME_AI_SUPPORT_CLOSE || intent == GAME_AI_SUPPORT_DEEP ||
                    intent == GAME_AI_PRESS_CARRIER || intent == GAME_AI_CONTEST_LOOSE ||
                    intent == GAME_AI_MARK_GOALSIDE) ++selected_active;
            }
        }
        if (!samples) return 1;
        printf("seed=%u samples=%d within5=%.3f nearest=%.3f close=%.3f deep=%.3f "
               "home_selected_active=%d\n", seeds[k], samples, (double)within5 / samples,
               nearest / samples, (double)close / samples, (double)deep / samples, selected_active);
    }
    return 0;
}
