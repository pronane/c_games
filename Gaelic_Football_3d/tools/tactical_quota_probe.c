/* #964: observational counterfactual, not a gameplay or team-fairness gate.
 * For each adapter call, compare actual shared contest selections with the
 * same physical players in reversed team-block order. The counterfactual is
 * never applied to the game. Actual chasers are handled separately: these
 * selections are NOT live contests won or proof of match advantage.
 * stdout: per-seed match summaries and aggregated selection counts (CSV).
 */
#include "game.h"
#include "ai_adapter.h"
#include <stdio.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    long calls, raw[2], final[2], demoted[2], both_raw, over, final_over;
    long swap_changed, swap_final[2], errors;
} QuotaCounts;
static QuotaCounts stats;

#ifdef GA_AI_QUOTA_PROBE
void ga_quota_observe(const AiMlModel *model, AiMlMode mode, const AiIntentConfig *cfg,
                      const AiPlayerState *all, int n, int home_count,
                      const AiBallState *ball, const AiIntent *intents)
{
    AiPlayerState swapped[AI_MAX_PLAYERS];
    AiIntent alt[AI_MAX_PLAYERS];
    int diag[AI_INTENT_COUNT], raw[2] = {0, 0}, final[2] = {0, 0}, differs = 0;
    ++stats.calls;
    for (int j = 0; j < n; ++j) {
        AiIntent scored[AI_INTENT_COUNT];
        int team = j < home_count ? 0 : 1;
        int k = team == 0 ? n - home_count + j : j - home_count;
        int nscored = ai_score_intents_ex(model, mode, cfg, &all[j], j, all, n, ball, scored);
        if (nscored <= 0) { ++stats.errors; return; }
        int contest = ai_select_best(scored, NULL) == AI_INTENT_CONTEST;
        int after = intents[j].kind == AI_INTENT_CONTEST;
        raw[team] += contest;
        final[team] += after;
        stats.demoted[team] += contest && !after;
        swapped[k] = all[j];
    }
    for (int t = 0; t < 2; ++t) { stats.raw[t] += raw[t]; stats.final[t] += final[t]; }
    stats.both_raw += raw[0] && raw[1];
    stats.over += raw[0] + raw[1] > cfg->contestQuota;
    stats.final_over += final[0] + final[1] > cfg->contestQuota;
    if (ai_team_intents_ex(model, mode, cfg, swapped, n, ball, alt, diag) != n) {
        ++stats.errors;
        return;
    }
    for (int j = 0; j < n; ++j) {
        int team = j < home_count ? 0 : 1;
        int k = team == 0 ? n - home_count + j : j - home_count;
        int after = alt[k].kind == AI_INTENT_CONTEST;
        stats.swap_final[team] += after;
        differs |= after != (intents[j].kind == AI_INTENT_CONTEST);
    }
    stats.swap_changed += differs;
}
#endif

static int positive_count(const char *text, int limit)
{
    char *end;
    long value = strtol(text, &end, 10);
    if (!*text || *end || value < 1 || value > limit) return 0;
    return (int)value;
}

int main(int argc, char **argv)
{
    AiMlModel model;
    AiMlMode mode;
    int seeds, ticks;
    if (argc != 5 || (strcmp(argv[1], "rule") && strcmp(argv[1], "learned") && strcmp(argv[1], "hybrid"))) {
        fprintf(stderr, "usage: %s rule|learned|hybrid model.aai seeds ticks\n", argv[0]);
        return 2;
    }
    seeds = positive_count(argv[3], 1000);
    ticks = positive_count(argv[4], 1000000);
    if (!seeds || !ticks) return 2;
    mode = strcmp(argv[1], "rule") == 0 ? AI_ML_MODE_RULE :
           strcmp(argv[1], "learned") == 0 ? AI_ML_MODE_LEARNED : AI_ML_MODE_HYBRID;
    if (mode != AI_ML_MODE_RULE) {
        if (!ai_ml_load(argv[2], &model)) { fprintf(stderr, "model load failed\n"); return 2; }
        ga_ai_matcher(&model, mode);
    }
    puts("seed,home_score,away_score,free_awards,home_possession,away_possession,rolling_state_hash,calls,raw_home,raw_away,final_home,final_away,demoted_home,demoted_away,both_raw,over_quota,final_over_quota,swapped_changed,swapped_home,swapped_away");
    for (int seed = 1; seed <= seeds; ++seed) {
        GameState game;
        uint64_t rolling = UINT64_C(14695981039346656037);
        int possession[2] = {0, 0};
        memset(&stats, 0, sizeof stats);
        game_init(&game);
        game_apply_canonical_action_timing();
        game.rng = (unsigned)seed;
        game.ai_support = 0;
        game.tactical_ai = 1;
        game.enforce_three_v_three = 1;
        for (int tick = 0; tick < ticks; ++tick) {
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f);
            if (game.ball_team >= 0 && game.ball_team < 2) ++possession[game.ball_team];
            rolling = (rolling ^ game_state_hash(&game)) * UINT64_C(1099511628211);
        }
        if (stats.errors) { fprintf(stderr, "diagnostic scoring failed\n"); return 1; }
        printf("%d,%d,%d,%d,%d,%d,%016" PRIx64 ",%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld\n",
               seed, game_total_score(&game, 0), game_total_score(&game, 1), game.fouls,
               possession[0], possession[1], rolling, stats.calls, stats.raw[0], stats.raw[1],
               stats.final[0], stats.final[1], stats.demoted[0], stats.demoted[1],
               stats.both_raw, stats.over, stats.final_over, stats.swap_changed,
               stats.swap_final[0], stats.swap_final[1]);
    }
    return 0;
}
