/* pass_choice_lab.c - how the computer players' passing is learned and judged (#831). See src/pass_choice.h.
 *
 *   pass_choice_lab collect FIRST MATCHES OUT.bin     play, pick two passes in five at random, and write down each of those with
 *                                                     what it did to the score over the next 20 seconds
 *   pass_choice_lab duel FIRST MATCHES                one side learned, the other by the rules, swapping ends
 *
 * Then: python3 tools/train_pass_choice.py OUT.bin [...]   writes src/pass_choice_weights.h.
 * Everything comes from our own seeded matches: no footage, no one else's data. */
#define main possession_probe_main
#include "possession_probe.c"
#undef main
#include "pass_choice.h"

#define MATCH_TICKS 36000
#define LOOK_AHEAD (20 * 60)
#define MOST_PASSES 20000
#define EXPLORE 0.4f

typedef struct Row { int team, kind, tick; float feature[PASS_FEATURES]; } Row;
static Row rows[MOST_PASSES];
static int row_count, now, at_random[2];
static unsigned dice = 1;

static float roll(void)
{
    dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5;
    return (float)(dice >> 8) / 16777216.0f;
}

static int explore(const GameState *game, int team, int kind, const PassOption *options, int count, int chosen)
{
    (void)game; (void)team; (void)options;
    at_random[kind] = roll() < EXPLORE;
    return at_random[kind] ? (int)(roll() * (float)count) % count : chosen;
}

static void note(const GameState *game, int team, int kind, const PassOption *option)
{
    Row *row = &rows[row_count];
    (void)game;
    if (!at_random[kind] || row_count >= MOST_PASSES) return;
    row->team = team; row->kind = kind; row->tick = now;
    memcpy(row->feature, option->feature, sizeof row->feature);
    row_count++;
}

static int lead(const GameState *g, int team)
{
    return 3 * (g->team_goals[team] - g->team_goals[1 - team]) + g->team_points[team] - g->team_points[1 - team];
}

static void kick_off(GameState *g, unsigned seed)
{
    start(g, seed);
    g->cpu_tuning[0] = g->cpu_tuning[1] = *gaa_difficulty_tuning(2);
}

static int collect(int first, int matches, const char *path)
{
    static const PassChoiceProbe PROBE = { explore, note };
    static float score[MATCH_TICKS + 1];
    static GameState g;
    FILE *out = fopen(path, "wb");
    int m, i;
    long kept = 0;
    if (!out) { fprintf(stderr, "cannot write %s\n", path); return 1; }
    hurling_pass_probe = &PROBE;
    dice = (unsigned)first * 977u + 13u;
    for (m = first; m < first + matches; m++) {
        kick_off(&g, (unsigned)m * 7919u + 17u);
        row_count = 0;
        score[0] = 0.0f;
        for (now = 0; now < MATCH_TICKS; now++) {
            game_update_two(&g, NULL, NULL, TICK);
            score[now + 1] = (float)lead(&g, 0);
        }
        for (i = 0; i < row_count; i++) {
            float head[2];
            if (rows[i].tick + LOOK_AHEAD > MATCH_TICKS) continue;
            head[0] = (float)rows[i].kind;
            head[1] = (score[rows[i].tick + LOOK_AHEAD] - score[rows[i].tick]) * (rows[i].team ? -1.0f : 1.0f);
            fwrite(head, sizeof head, 1, out);
            fwrite(rows[i].feature, sizeof rows[i].feature, 1, out);
            kept++;
        }
    }
    printf("%d matches, %ld passes -> %s\n", matches, kept, path);
    return fclose(out) != 0;
}

static int duel(int first, int matches)
{
    static GameState g;
    int m, t, won = 0, lost = 0;
    long by = 0;
    for (m = first; m < first + matches; m++) {
        int side = m & 1, ahead;
        kick_off(&g, (unsigned)m * 7919u + 900005u);
        g.learned_passing = 1 << side;
        for (t = 0; t < MATCH_TICKS; t++) game_update_two(&g, NULL, NULL, TICK);
        ahead = lead(&g, side);
        won += ahead > 0; lost += ahead < 0; by += ahead;
    }
    printf("learned passing against the rules, %d matches: won %d, lost %d, drew %d; %.2f points better a match\n",
           matches, won, lost, matches - won - lost, (double)by / matches);
    return 0;
}

int main(int argc, char **argv)
{
    Stats unused = { 0 };
    live = &unused;
    if (argc == 5 && !strcmp(argv[1], "collect")) return collect(atoi(argv[2]), atoi(argv[3]), argv[4]);
    if (argc == 4 && !strcmp(argv[1], "duel")) return duel(atoi(argv[2]), atoi(argv[3]));
    fprintf(stderr, "usage: pass_choice_lab collect FIRST MATCHES OUT.bin | duel FIRST MATCHES\n");
    return 2;
}
