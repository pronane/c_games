/*
 * ai_match_ab.c — #831 match-metrics A/B harness (Gaelic leg).
 *
 * Runs seeded fixed-step matches (all-CPU, zero inputs) in each tactical-AI
 * mode and collects the match metrics the outcome-trained variants are gated
 * on: possession ticks, scoring (goals/points/two-pointers), tackles and
 * turnovers won. The report is deterministic: run-to-run identity is asserted
 * in-test, and the exact report text is pinned against
 * tests/data/ai_match_ab.json (baseline lock — future outcome-trained models
 * must beat these measured numbers per AI_INTENT_ML.md, no quality claims
 * without that evidence).
 *
 * Usage: ai_match_ab [--write] [report.json]
 *   --write  regenerate the pinned golden (development only).
 */
#include "game.h"
#include "ai_adapter.h"
#include "ai_intent_ml.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MA_MODES 3
#define MA_TICKS 3600 /* 60 s of 60 Hz fixed step */

static int ma_matches = 4;
static unsigned ma_seed_base = 3822u;

typedef struct {
    long poss[2];
    long goals[2];
    long points[2];
    long twos[2];
    long tackles[2];
    long turnovers[2];
} MaStats;

static const char *const mode_names[MA_MODES] = { "rule", "learned", "hybrid" };

static void run_mode(AiMlModel *model, AiMlMode mode, MaStats *out)
{
    int m, t;
    memset(out, 0, sizeof *out);
    for (m = 0; m < ma_matches; ++m) {
        GameState game;
        int last_bt = -1, prev_event = 0;
        game_init(&game);
        game.rng = ma_seed_base + (unsigned)m * 7919u;
        game.team_selected[0] = 9;
        game.team_selected[1] = 10;
        game.selected_player = 9;
        game.tactical_ai = 1;
        ga_ai_matcher(mode == AI_ML_MODE_RULE ? NULL : model, mode);
        for (t = 0; t < MA_TICKS; ++t) {
            int bt = game.ball_team;
            game_update_two(&game, NULL, NULL, 1.0f / 60.0f); /* both sides CPU */
            bt = game.ball_team;
            if (bt == 0 || bt == 1) out->poss[bt]++;
            if ((last_bt == 0 || last_bt == 1) && (bt == 0 || bt == 1) && bt != last_bt)
                out->turnovers[bt]++;
            last_bt = bt;
            if (game.event == GAME_EVENT_TACKLE && prev_event != GAME_EVENT_TACKLE) {
                int team = game.event_team == 0 ? 0 : 1;
                out->tackles[team]++;
            }
            prev_event = game.event;
            /* #827 seeded cross-platform state hashes (stdout only - the
               pinned report and its goldens are untouched). */
            if (t == MA_TICKS / 2)
                printf("game_state_hash mode=%s match=%d tick=%d h=%08x\n",
                       mode_names[mode], m, t, (unsigned)game_state_hash(&game));
        }
        printf("game_state_hash mode=%s match=%d tick=%d h=%08x\n",
               mode_names[mode], m, t, (unsigned)game_state_hash(&game));
        out->goals[0] += game.team_goals[0];
        out->goals[1] += game.team_goals[1];
        out->points[0] += game.team_points[0];
        out->points[1] += game.team_points[1];
        out->twos[0] += game.team_two_pointers[0];
        out->twos[1] += game.team_two_pointers[1];
    }
    ga_ai_matcher(NULL, AI_ML_MODE_RULE);
}

static void render_json(const MaStats st[MA_MODES], char *buf, size_t cap)
{
    size_t n = 0;
    int i;
    n += (size_t)snprintf(buf + n, cap - n,
        "{\n  \"sport\": \"gaelic\",\n  \"seed_base\": %u,\n  \"matches\": %d,\n  \"ticks_per_match\": %d,\n  \"modes\": {\n",
        ma_seed_base, ma_matches, MA_TICKS);
    for (i = 0; i < MA_MODES; ++i) {
        n += (size_t)snprintf(buf + n, cap - n,
            "    \"%s\": {\"poss\": [%ld, %ld], \"goals\": [%ld, %ld], \"points\": [%ld, %ld], \"two_pointers\": [%ld, %ld], \"tackles\": [%ld, %ld], \"turnovers_won\": [%ld, %ld]}%s\n",
            mode_names[i],
            st[i].poss[0], st[i].poss[1], st[i].goals[0], st[i].goals[1],
            st[i].points[0], st[i].points[1], st[i].twos[0], st[i].twos[1],
            st[i].tackles[0], st[i].tackles[1], st[i].turnovers[0], st[i].turnovers[1],
            i + 1 < MA_MODES ? "," : "");
    }
    snprintf(buf + n, cap - n, "  }\n}\n");
}

/* #989 cross-platform comparison policy (documented): every header line and
 * every row - rule, learned AND hybrid - is byte-exact on every platform,
 * compiler and libm, and fails on drift. The hybrid confidence gate consumes
 * raw float features that used to include libm transcendentals (not
 * bit-portable across libc implementations); #989 replaced them with the
 * deterministic kernels am_expf/am_sinf/am_cosf in shared/arena_motion/
 * arena_motion.c, pinned bit-for-bit by shared/arena_motion/tests/
 * test_portable_math.c. No per-mode tolerance remains. Same seed, same
 * platform stays run-to-run identical. */

int main(int argc, char **argv)
{
    static const char *golden_path = "tests/data/ai_match_ab.json";
    AiMlModel model;
    MaStats st[MA_MODES], rerun[MA_MODES];
    static char report[4096], rerun_report[4096];
    int i, write_golden = 0, loaded;
    const char *out_path = golden_path;

    const char *model_path = "../shared/sports_core/models/tactical_v1.aai";
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--write")) write_golden = 1;
        else if (!strcmp(argv[i], "--model") && i + 1 < argc) model_path = argv[++i];
        else if (!strcmp(argv[i], "--matches") && i + 1 < argc) ma_matches = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed-base") && i + 1 < argc) ma_seed_base = (unsigned)atoi(argv[++i]);
        else out_path = argv[i];
    }
    if (ma_matches < 1 || ma_matches > 512) { fprintf(stderr, "bad --matches\n"); return 2; }
    loaded = ai_ml_load(model_path, &model);
    if (!loaded) {
        fprintf(stderr, "ai_match_ab: model load failed\n");
        return 2;
    }

    for (i = 0; i < MA_MODES; ++i) run_mode(&model, (AiMlMode)i, &st[i]);
    render_json(st, report, sizeof report);

    /* Determinism pin: identical mode runs give identical metrics. */
    for (i = 0; i < MA_MODES; ++i) run_mode(&model, (AiMlMode)i, &rerun[i]);
    render_json(rerun, rerun_report, sizeof rerun_report);
    if (strcmp(report, rerun_report) != 0) {
        fprintf(stderr, "ai_match_ab: FAIL run-to-run report differs\n");
        return 1;
    }

    if (write_golden) {
        FILE *f = fopen(out_path, "wb"); /* #827 byte-exact on every platform */
        if (!f) return 3;
        fputs(report, f);
        fclose(f);
        printf("ai_match_ab: wrote %s\n", out_path);
        return 0;
    }
    if (strcmp(model_path, "../shared/sports_core/models/tactical_v1.aai") != 0) {
        /* non-default model: report + determinism only (gate evidence) */
        fputs(report, stdout);
        return 0;
    }
    {
        FILE *f = fopen(out_path, "rb");
        char want[4096];
        size_t got;
        if (!f) {
            fprintf(stderr, "ai_match_ab: missing golden %s (run with --write first)\n", out_path);
            return 4;
        }
        got = fread(want, 1, sizeof want - 1, f);
        fclose(f);
        want[got] = 0;
        if (strcmp(report, want) != 0) {
            fprintf(stderr, "ai_match_ab: FAIL report differs from pinned golden (byte-exact since #989: portable transcendentals)\n--- got ---\n%s--- want ---\n%s", report, want);
            return 1;
        }
    }
    printf("ai_match_ab: all ok (report matches pinned golden, run-to-run identical)\n");
    return 0;
}
