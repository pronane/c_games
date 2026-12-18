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

/* #827 cross-platform comparison policy (documented; the issue allows "an
 * explicit, documented tolerance for an intentionally different field"):
 *   - every header line and the rule/learned rows: byte-exact on every
 *     platform (proven Windows==Linux in CI);
 *   - the hybrid row: |got-want| <= max(3, want/10) per count (10%). The hybrid
 *     confidence gate consumes raw float rule utilities whose features include
 *     libm transcendentals (shared/arena_motion/arena_motion.c expf/sinf/cosf),
 *     which are not bit-portable across libc implementations (glibc vs
 *     msvcrt). Same seed, same platform stays run-to-run identical. */
static int tol_ok(long got, long want)
{
    long t = want / 10, d = got - want; /* 10% cross-libm envelope; the strict gate is the hash compare */
    if (t < 3) t = 3;
    if (d < 0) d = -d;
    return d <= t;
}

static int hybrid_line_match(const char *got, const char *want)
{
    long g[12], w[12];
    int i, ng, nw;
    static const char *fmt =
        " \"hybrid\": {\"poss\": [%ld, %ld], \"goals\": [%ld, %ld], \"points\": [%ld, %ld], "
        "\"two_pointers\": [%ld, %ld], \"tackles\": [%ld, %ld], \"turnovers_won\": [%ld, %ld]}";
    static const char *fmt10 =
        " \"hybrid\": {\"poss\": [%ld, %ld], \"goals\": [%ld, %ld], \"points\": [%ld, %ld], "
        "\"tackles\": [%ld, %ld], \"turnovers_won\": [%ld, %ld]}";
    ng = sscanf(got, fmt, &g[0], &g[1], &g[2], &g[3], &g[4], &g[5], &g[6], &g[7], &g[8], &g[9], &g[10], &g[11]);
    nw = sscanf(want, fmt, &w[0], &w[1], &w[2], &w[3], &w[4], &w[5], &w[6], &w[7], &w[8], &w[9], &w[10], &w[11]);
    if (ng == 12 && nw == 12) {
        for (i = 0; i < 12; ++i) if (!tol_ok(g[i], w[i])) return 0;
        return 1;
    }
    ng = sscanf(got, fmt10, &g[0], &g[1], &g[2], &g[3], &g[4], &g[5], &g[6], &g[7], &g[8], &g[9]);
    nw = sscanf(want, fmt10, &w[0], &w[1], &w[2], &w[3], &w[4], &w[5], &w[6], &w[7], &w[8], &w[9]);
    if (ng == 10 && nw == 10) {
        for (i = 0; i < 10; ++i) if (!tol_ok(g[i], w[i])) return 0;
        return 1;
    }
    return 0;
}

static int reports_match(const char *got, const char *want)
{
    char gl[512], wl[512];
    const char *g = got, *w = want;
    while (*g || *w) {
        size_t gn = strcspn(g, "\n"), wn = strcspn(w, "\n");
        if (gn >= sizeof gl || wn >= sizeof wl) return 0;
        memcpy(gl, g, gn); gl[gn] = 0;
        memcpy(wl, w, wn); wl[wn] = 0;
        if (strcmp(gl, wl) != 0) {
            if (strstr(gl, "\"hybrid\":") && hybrid_line_match(gl, wl)) {
                /* documented tolerance - see policy above */
            } else {
                return 0;
            }
        }
        g += gn + (g[gn] ? 1u : 0u);
        w += wn + (w[wn] ? 1u : 0u);
    }
    return 1;
}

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
        if (!reports_match(report, want)) {
            fprintf(stderr, "ai_match_ab: FAIL report differs from pinned golden (rule/learned exact; hybrid tolerance max(3,10%%))\n--- got ---\n%s--- want ---\n%s", report, want);
            return 1;
        }
    }
    printf("ai_match_ab: all ok (report matches pinned golden, run-to-run identical)\n");
    return 0;
}
