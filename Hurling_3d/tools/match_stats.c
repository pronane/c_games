/* match_stats.c - measures AI-v-AI matches the way the GAA measures real ones, and prints the two side by side.
 *
 *   match_stats [matches] [seconds a match] [first seed]
 *
 * The real figures and their sources are in REAL_MATCH_STATS.md.  Report only: nothing here is a gate.
 * Definitions follow the GAA Games Intelligence Unit's 2026 hurling report where it gives one:
 *   possession    one team's unbroken control, until a score, a wide, a dead ball for the other side or the other side has it
 *   turnover      a possession that ends without a shot
 *   placed ball   free, 65, penalty or sideline cut
 *   short puck-out  first touched inside the 45 m line; long: past the 65 m line (our reading; the report gives no distances)
 */
#define main possession_probe_main
#include "possession_probe.c"
#undef main

enum { OPEN_PLAY, PLACED };
typedef struct {
    int poss, shots[2], scored[2], goals, points, wides, passes[2], kept[2], frees;
    int po, po_len[3], po_won[3], po_poss[3], po_scored[3], src_po, src_turn;
    int zone_n[4], zone_ok[4];
    double metres[5], hsr[5], sprint[5], peak[5], minutes, live_s;
    long men[5];
} Real;

static int new_event(const GameState *g, const GameState *p, int e)
{
    return g->event == (GameEvent)e && (p->event != g->event || g->event_time > p->event_time + 0.05f);
}
static int line_of(int i) { return i < 1 ? -1 : i <= 3 ? 0 : i <= 6 ? 1 : i <= 8 ? 2 : i <= 11 ? 3 : 4; }

static void add_real(Real *to, const Real *from)
{
    int i;
    to->poss += from->poss;
    for (i = 0; i < 2; i++) {
        to->shots[i] += from->shots[i];
        to->scored[i] += from->scored[i];
        to->passes[i] += from->passes[i];
        to->kept[i] += from->kept[i];
    }
    to->goals += from->goals; to->points += from->points; to->wides += from->wides;
    to->frees += from->frees; to->po += from->po; to->src_po += from->src_po; to->src_turn += from->src_turn;
    for (i = 0; i < 3; i++) {
        to->po_len[i] += from->po_len[i]; to->po_won[i] += from->po_won[i];
        to->po_poss[i] += from->po_poss[i]; to->po_scored[i] += from->po_scored[i];
    }
    for (i = 0; i < 4; i++) { to->zone_n[i] += from->zone_n[i]; to->zone_ok[i] += from->zone_ok[i]; }
    for (i = 0; i < 5; i++) {
        to->metres[i] += from->metres[i]; to->hsr[i] += from->hsr[i]; to->sprint[i] += from->sprint[i];
        to->men[i] += from->men[i];
        if (from->peak[i] > to->peak[i]) to->peak[i] = from->peak[i];
    }
    to->live_s += from->live_s;
}

static int valid_commit(const char *commit)
{
    int i;
    if (!commit || strlen(commit) != 40) return 0;
    for (i = 0; i < 40; i++)
        if (!((commit[i] >= '0' && commit[i] <= '9') || (commit[i] >= 'a' && commit[i] <= 'f'))) return 0;
    return 1;
}

static void json_ratio(FILE *out, double numerator, double denominator)
{
    if (denominator > 0.0) fprintf(out, "%.9g", numerator / denominator);
    else fputs("null", out);
}

static void write_match_json(FILE *out, unsigned seed, int seconds, const Real *r)
{
    int i;
    double shots = r->shots[OPEN_PLAY] + r->shots[PLACED];
    double scores = r->goals + r->points;
    double puckouts = r->po_len[0] + r->po_len[1] + r->po_len[2];
    double passes = r->passes[0] + r->passes[1];
    fprintf(out, "{\"seed\":%u,\"seconds\":%d,\"values\":{", seed, seconds);
    fprintf(out, "\"possessions\":%d,\"shots\":%.0f,\"scores\":%.0f,\"goals\":%d,\"points\":%d,\"wides\":%d,", r->poss, shots, scores, r->goals, r->points, r->wides);
    fprintf(out, "\"shot_ending_possession_share\":"); json_ratio(out, shots, r->poss);
    fprintf(out, ",\"shot_conversion\":"); json_ratio(out, scores, shots);
    fprintf(out, ",\"open_play_shot_conversion\":"); json_ratio(out, r->scored[OPEN_PLAY], r->shots[OPEN_PLAY]);
    fprintf(out, ",\"placed_shot_conversion\":"); json_ratio(out, r->scored[PLACED], r->shots[PLACED]);
    fprintf(out, ",\"open_play_shot_share\":"); json_ratio(out, r->shots[OPEN_PLAY], shots);
    fprintf(out, ",\"passes_per_possession\":"); json_ratio(out, passes, r->poss);
    fprintf(out, ",\"hurley_pass_share\":"); json_ratio(out, r->passes[0], passes);
    fprintf(out, ",\"hurley_pass_completion\":"); json_ratio(out, r->kept[0], r->passes[0]);
    fprintf(out, ",\"hand_pass_completion\":"); json_ratio(out, r->kept[1], r->passes[1]);
    fprintf(out, ",\"free_awards_per_possession\":"); json_ratio(out, r->frees, r->poss);
    fprintf(out, ",\"puckout_retention\":"); json_ratio(out, r->po_won[0] + r->po_won[1] + r->po_won[2], puckouts);
    fprintf(out, ",\"puckout_share\":{\"short\":"); json_ratio(out, r->po_len[0], puckouts);
    fprintf(out, ",\"medium\":"); json_ratio(out, r->po_len[1], puckouts);
    fprintf(out, ",\"long\":"); json_ratio(out, r->po_len[2], puckouts);
    fprintf(out, "},\"puckout_retention_by_length\":{\"short\":"); json_ratio(out, r->po_won[0], r->po_len[0]);
    fprintf(out, ",\"medium\":"); json_ratio(out, r->po_won[1], r->po_len[1]);
    fprintf(out, ",\"long\":"); json_ratio(out, r->po_won[2], r->po_len[2]);
    fprintf(out, "},\"scores_from_puckout_share\":"); json_ratio(out, r->src_po, scores);
    fprintf(out, ",\"live_play_share\":"); json_ratio(out, r->live_s, seconds);
    fprintf(out, ",\"shot_conversion_by_distance_zone\":{");
    for (i = 0; i < 4; i++) {
        static const char *zone[] = { "under_25m", "25_to_45m", "45_to_65m", "over_65m" };
        if (i) fputc(',', out);
        fprintf(out, "\"%s\":", zone[i]); json_ratio(out, r->zone_ok[i], r->zone_n[i]);
    }
    fprintf(out, "},\"running_metres_per_player_minute_by_line\":{");
    for (i = 0; i < 5; i++) {
        static const char *line[] = { "full_backs", "half_backs", "midfield", "half_forwards", "full_forwards" };
        if (i) fputc(',', out);
        fprintf(out, "\"%s\":", line[i]); json_ratio(out, r->metres[i] * 3600.0, r->men[i]);
    }
    fprintf(out, "},\"high_speed_metres_per_player_minute_by_line\":{");
    for (i = 0; i < 5; i++) {
        static const char *line[] = { "full_backs", "half_backs", "midfield", "half_forwards", "full_forwards" };
        if (i) fputc(',', out);
        fprintf(out, "\"%s\":", line[i]); json_ratio(out, r->hsr[i] * 3600.0, r->men[i]);
    }
    fprintf(out, "},\"peak_speed_kmh_by_line\":{");
    for (i = 0; i < 5; i++) {
        static const char *line[] = { "full_backs", "half_backs", "midfield", "half_forwards", "full_forwards" };
        if (i) fputc(',', out);
        fprintf(out, "\"%s\":%.9g", line[i], r->peak[i] * 3.6);
    }
    fprintf(out, "},\"puckout_counts\":{\"total\":%.0f,\"short\":%d,\"medium\":%d,\"long\":%d},", puckouts, r->po_len[0], r->po_len[1], r->po_len[2]);
    fprintf(out, "\"frees\":%d,\"hurley_passes\":%d,\"hand_passes\":%d,\"scores_not_from_puckout\":%d,\"puckout_origin_scores\":%d", r->frees, r->passes[0], r->passes[1], r->src_turn, r->src_po);
    fprintf(out, "}}");
}

/* Is this strike at goal?  Fast enough for one, and its line crosses the end line near the posts. */
static int at_goal(const GameState *g, int team, int player, int action, float *dist)
{
    const GamePlayer *p = &g->players[team][player];
    float gx = team == 0 ? GAME_PITCH_LENGTH : 0.0f, dx = gx - p->x, z;
    *dist = hypotf(dx, p->z - GAME_PITCH_WIDTH * 0.5f);
    if (action == GAME_ACT_HANDPASS || action == GAME_ACT_KICKOUT || *dist > 100.0f) return 0;
    if (p->release_dx * dx <= 0.01f) return 0;
    z = p->z + p->release_dz / p->release_dx * dx;
    if (fabsf(z - GAME_PITCH_WIDTH * 0.5f) > 12.0f) return 0;
    if (*dist > 22.0f) {         /* a ball played in to a man near goal is a pass: a shot carries to the line */
        float s = *dist / fmaxf(p->release_speed, 1.0f);
        if (1.0f + p->release_lift * s - 0.5f * GAME_BALL_GRAVITY * s * s < 0.0f) return 0;
    }
    return action != GAME_ACT_KICK || p->release_speed >= 26.4f || *dist < 22.0f;
}

static struct { int team, player, action, seen, shot, placed; float dist; } rel;
static void released(GameState *g, int team, int player, int action, void *user)
{
    (void)user;
    rel.team = team; rel.player = player; rel.action = action; rel.seen = 1;
    rel.shot = at_goal(g, team, player, action, &rel.dist);
    rel.placed = action == GAME_ACT_FREE_KICK || (action == GAME_ACT_GROUND_KICK && g->restart_type == GAME_RESTART_SIDELINE);
}

static void match(unsigned seed, int seconds, Real *r)
{
    static GameState g, p;
    static Stats unused;
    int t, cur = -1, src = 0, len = 0, po = 0, po_team = 0, pass = -1, pass_team = 0, shot = 0, shot_kind = 0, zone = 0;
    float px[2][GAME_TEAM_SIZE], pz[2][GAME_TEAM_SIZE], ran[2][GAME_TEAM_SIZE] = { { 0 } };
    live = &unused;
    start(&g, seed);
    g.on_release = released;
    memset(&rel, 0, sizeof rel);
    memset(px, 0, sizeof px); memset(pz, 0, sizeof pz);
    for (t = 0; t < seconds * 60; t++) {
        int score, wide;
        p = g;
        rel.seen = 0;
        game_update_two(&g, NULL, NULL, TICK);
        if (!g.restart_pending) r->live_s += TICK;
        if (rel.seen) {
            if (rel.action == GAME_ACT_KICKOUT) { po = 1; po_team = rel.team; r->po++; cur = -1; shot = 0; pass = -1; }
            else if (rel.shot) {
                shot = 1; shot_kind = rel.placed ? PLACED : OPEN_PLAY; pass = -1;
                zone = rel.dist < 25 ? 0 : rel.dist < 45 ? 1 : rel.dist < 65 ? 2 : 3;
                r->shots[shot_kind]++;
                if (!rel.placed) r->zone_n[zone]++;
                if (cur != rel.team) { cur = rel.team; r->poss++; src = 0; }
            } else { pass = rel.action == GAME_ACT_HANDPASS; pass_team = rel.team; r->passes[pass]++; }
        }
        score = new_event(&g, &p, GAME_EVENT_GOAL) ? 3 : new_event(&g, &p, GAME_EVENT_POINT);
        wide = new_event(&g, &p, GAME_EVENT_WIDE);
        r->frees += g.restart_pending && !p.restart_pending && (g.restart_type == GAME_RESTART_FREE || g.restart_type == GAME_RESTART_PENALTY);
        r->wides += wide;
        if (score) {
            r->goals += score == 3; r->points += score == 1;
            if (shot) { r->scored[shot_kind]++; if (shot_kind == OPEN_PLAY) r->zone_ok[zone]++; }
            if (src == 1) { r->src_po++; if (len >= 0 && cur == po_team) r->po_scored[len]++; } else r->src_turn++;
        }
        if (score || wide) { cur = -1; shot = 0; pass = -1; src = 0; }
        if (g.ball_team >= 0 && !g.restart_pending) {
            if (pass >= 0) { r->kept[pass] += g.ball_team == pass_team; pass = -1; }
            if (po) {
                float d = fabsf(g.ball.x - (po_team == 0 ? 0.0f : GAME_PITCH_LENGTH));
                len = d < 45 ? 0 : d < 65 ? 1 : 2;
                r->po_len[len]++; r->po_won[len] += g.ball_team == po_team; r->po_poss[len] += g.ball_team == po_team;
                po = 0; src = 1; cur = g.ball_team; r->poss++; shot = 0;
            } else if (g.ball_team != cur) { cur = g.ball_team; r->poss++; src = 0; shot = 0; }
        }
        for (int k = 0; k < 2; k++) for (int i = 1; i < 15; i++) {       /* how far and how fast each line runs */
            const GamePlayer *m = &g.players[k][i];
            float d = hypotf(m->x - px[k][i], m->z - pz[k][i]), v = d / TICK;
            int l = line_of(i);
            px[k][i] = m->x; pz[k][i] = m->z;
            if (!t || m->off || v > 11.0f) continue;
            r->metres[l] += d; r->men[l]++;
            if (v >= 17 / 3.6f) r->hsr[l] += d;
            if (v >= 22 / 3.6f) r->sprint[l] += d;
            /* Top speed as a GPS vest has it, smoothed over a third of a second: a man set on his spot at a restart moves
             * further than he could run in one tick, and that is not running. */
            ran[k][i] += (v - ran[k][i]) * (TICK / 0.33f);
            if (ran[k][i] > r->peak[l]) r->peak[l] = ran[k][i];
        }
    }
}

int main(int argc, char **argv)
{
    int n = 100, sec = 600, i, positional = 0;
    unsigned seed = 424242u;
    const char *json_path = NULL, *commit = NULL;
    Real r = { 0 }, *rows;
    static const char *const LINE[] = { "full backs", "half backs", "midfield", "half forwards", "full forwards" };
    static const char *const ZONE[] = { "under 25 m", "25 to 45 m", "45 to 65 m", "past 65 m" };
    static const char *const PO[] = { "short", "medium", "long" };
    static const int REAL_RUN[] = { 101, 125, 123, 113, 98 };
    static const float REAL_PEAK[] = { 31.5f, 31.0f, 30.6f, 31.2f, 31.9f };
    double shots, sc, per, ps;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--json") && i + 1 < argc) json_path = argv[++i];
        else if (!strcmp(argv[i], "--commit") && i + 1 < argc) commit = argv[++i];
        else if (positional == 0) { n = atoi(argv[i]); positional++; }
        else if (positional == 1) { sec = atoi(argv[i]); positional++; }
        else if (positional == 2) { seed = (unsigned)strtoul(argv[i], NULL, 10); positional++; }
        else { fprintf(stderr, "usage: match_stats [matches] [seconds] [first-seed] [--json PATH --commit SHA]\n"); return 2; }
    }
    if (n < 1 || n > 10000 || sec < 1 || (json_path && !valid_commit(commit))) {
        fprintf(stderr, "match_stats: invalid match count, duration, or missing/invalid --commit for JSON report\n");
        return 2;
    }
    rows = (Real *)calloc((size_t)n, sizeof *rows);
    if (!rows) { fprintf(stderr, "match_stats: unable to allocate per-match results\n"); return 2; }
    for (i = 0; i < n; i++) {
        match(seed + (unsigned)i * 7919u, sec, &rows[i]);
        add_real(&r, &rows[i]);
    }
    if (json_path) {
        FILE *out = fopen(json_path, "w");
        if (!out) { fprintf(stderr, "match_stats: cannot open JSON output %s\n", json_path); free(rows); return 2; }
        fprintf(out, "{\n  \"schema\":\"arena-sport-match-stats-v1\",\n  \"sport\":\"hurling\",\n  \"source_commit\":\"%s\",\n  \"ruleset\":\"GAA_2026\",\n  \"configuration\":{\"mode\":\"ai-vs-ai\",\"action_timing\":\"possession_probe_timing_fixture\",\"seconds_per_match\":%d,\"seed_start\":%u,\"seed_stride\":7919,\"match_count\":%d},\n  \"tool\":{\"name\":\"Hurling_3d/tools/match_stats\",\"version\":\"0.1.0\",\"compiler\":\"%s\"},\n  \"matches\":[\n", commit, sec, seed, n, __VERSION__);
        for (i = 0; i < n; i++) {
            if (i) fputs(",\n", out);
            fputs("    ", out);
            write_match_json(out, seed + (unsigned)i * 7919u, sec, &rows[i]);
        }
        fprintf(out, "\n  ],\n  \"unmeasured_metrics\":[\"solo_lift_strike_event_mix\",\"hooks_and_blocks\",\"support_runs\",\"role_occupancy\",\"team_shape\",\"player_displacement_distribution\"]\n}\n");
        if (fclose(out) != 0) { fprintf(stderr, "match_stats: failed writing JSON output %s\n", json_path); free(rows); return 2; }
    }
    free(rows);
    shots = r.shots[0] + r.shots[1]; sc = r.goals + r.points; per = r.poss; ps = r.passes[0] + r.passes[1];
#define ROW(name, fmt, game, real) printf("%-46s " fmt "   real " real "\n", name, game)
    printf("%d matches of %d s\n", n, sec);
    ROW("goals a match", "%6.2f", (double)r.goals / n, "3.06 in 70 min");
    ROW("points a match", "%6.2f", (double)r.points / n, "about 42.6 in 70 min");
    ROW("possessions a match, both teams", "%6.1f", per / n, "145 in 70 min");
    ROW("share of possessions with a shot, %", "%6.1f", 100 * shots / per, "about 53");
    ROW("points per 10 possessions", "%6.2f", 10.0 * (3 * r.goals + r.points) / per, "3.58");
    ROW("goals, % of scores", "%6.1f", 100.0 * r.goals / sc, "about 6.7");
    ROW("shots that score, %", "%6.1f", 100.0 * sc / shots, "60.2");
    ROW("  open play, %", "%6.1f", 100.0 * r.scored[0] / r.shots[0], "54.9");
    ROW("  placed ball, %", "%6.1f", 100.0 * r.scored[1] / r.shots[1], "74.6");
    ROW("shots from open play, %", "%6.1f", 100.0 * r.shots[0] / shots, "73.5");
    ROW("passes per possession", "%6.2f", ps / per, "1.87");
    ROW("passes struck with the hurley, %", "%6.1f", 100.0 * r.passes[0] / ps, "63");
    ROW("  struck passes kept, %", "%6.1f", 100.0 * r.kept[0] / r.passes[0], "not given");
    ROW("  hand passes kept, %", "%6.1f", 100.0 * r.kept[1] / r.passes[1], "not given");
    ROW("possessions a free is given, %", "%6.1f", 100.0 * r.frees / per, "about 18");
    ROW("own puck-outs kept, %", "%6.1f", 100.0 * (r.po_won[0] + r.po_won[1] + r.po_won[2]) / (r.po_len[0] + r.po_len[1] + r.po_len[2]), "70.7");
    for (i = 0; i < 3; i++)
        printf("  %-7s %5.1f%% of puck-outs, kept %5.1f%%, scored from when kept %5.1f%%   real %s\n", PO[i], 100.0 * r.po_len[i] / r.po,
               100.0 * r.po_won[i] / (r.po_len[i] ? r.po_len[i] : 1), 100.0 * r.po_scored[i] / (r.po_poss[i] ? r.po_poss[i] : 1),
               i == 0 ? "36.4%, -, 24.2%" : i == 1 ? "8.2%, -, -" : "55.4%, 50.4%, 44.0%");
    ROW("scores that began with a puck-out, %", "%6.1f", 100.0 * r.src_po / sc, "47.5");
    ROW("ball in play, %", "%6.1f", 100.0 * r.live_s / ((double)n * sec), "not given");
    for (i = 0; i < 4; i++)
        printf("  open-play shots %-10s %5.1f%% of them, %5.1f%% score\n", ZONE[i], 100.0 * r.zone_n[i] / r.shots[0], 100.0 * r.zone_ok[i] / (r.zone_n[i] ? r.zone_n[i] : 1));
    for (i = 0; i < 5; i++) {
        double min = r.men[i] / 3600.0;
        printf("  %-14s %5.0f m a minute (real %d), %4.1f of it over 17 km/h, %4.1f over 22, top speed %.1f km/h (real %.1f)\n",
               LINE[i], r.metres[i] / min, REAL_RUN[i], r.hsr[i] / min, r.sprint[i] / min, r.peak[i] * 3.6, REAL_PEAK[i]);
    }
    return 0;
}
