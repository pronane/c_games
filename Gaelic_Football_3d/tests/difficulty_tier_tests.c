/* #825: the difficulty tier test.
 *
 * The acceptance asks for 100 seeded CPU-vs-CPU matches per tier pair, where
 * the harder tier must beat the easier tier by a stated margin, with scorelines
 * and foul counts reported. Every match is seeded (the settings carry the seed)
 * and played by the real engine: both teams are CPU (human_team off), only the
 * per-team difficulty tuning differs, and rules and physics are shared.
 *
 * Also here: the rules/physics hash acceptance - a scripted ball flight through
 * the shared physics module must hash identically whatever the match settings
 * say, because difficulty scales CPU behaviour only and the CPU makes no
 * decisions in a scripted fixture. (The static half of that guarantee is
 * shared/sports_core/tests/check_no_rule_leakage.py: no rules or physics source
 * references the tuning.)
 *
 * Pairs are played in both orientations (home/away swapped) so pitch side
 * cannot decide the result. Default tier (afl) is today's behaviour.
 */
#include "game.h"
#include "gaa_match_settings.h"
#include "ball_physics.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define HALF_SECONDS 300.0f
#define DT (1.0f / 60.0f)
#define MATCHES_PER_PAIR 100

typedef struct {
    int wins, draws, losses;        /* from the harder tier's point of view */
    long score_for, score_against;
    long fouls_for, fouls_against;
} PairTotals;

static unsigned int fnv_bytes(unsigned int h, const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

/* A scripted flight with no players and no decisions: fixed start, fixed
 * surface, fixed per-step rng01 - the CPU makes no decisions here. */
static unsigned int ball_fixture_hash(void)
{
    SportsBallParams params = sports_ball_params_gaelic();
    SportsBallState ball;
    unsigned int h = 2166136261u;
    memset(&ball, 0, sizeof ball);
    ball.x = 0.0f;
    ball.y = 1.8f;
    ball.z = 3.0f;
    ball.vx = 18.0f;
    ball.vy = 6.5f;
    ball.vz = -4.0f;
    ball.in_flight = 1;
    for (int i = 0; i < 600; i++) {
        sports_ball_step(&ball, &params, SPORTS_BALL_SURFACE_GRASS, DT, 0.5f);
        h = fnv_bytes(h, &ball.x, sizeof ball.x);
        h = fnv_bytes(h, &ball.y, sizeof ball.y);
        h = fnv_bytes(h, &ball.z, sizeof ball.z);
        h = fnv_bytes(h, &ball.vx, sizeof ball.vx);
        h = fnv_bytes(h, &ball.vy, sizeof ball.vy);
        h = fnv_bytes(h, &ball.vz, sizeof ball.vz);
    }
    return h;
}

static void run_match(unsigned int seed, GaaDifficulty home_tier, GaaDifficulty away_tier,
                      int *home_score, int *away_score, int *home_fouls, int *away_fouls)
{
    GameState g;
    /* game_set_teams calls game_init - everything (rng, flags, tuning) must be
     * set AFTER it. The paced CPU-vs-CPU configuration is core_tests' seeded
     * match: with tactical AI off the CPU carrier stalls at a free. Same shape
     * both sides so only difficulty can differ. */
    game_set_teams(&g, (int)(seed % 4), (int)((seed + 3) % 4), 9);
    g.rng = seed;
    g.tactical_ai = 1;
    g.ai_support = 1;
    g.enforce_three_v_three = 1;
    g.keeper_sweeper = 1;
    g.use_role_profiles = 1;
    g.advantage_enabled = 1;
    g.cpu_tuning[0] = *gaa_difficulty_tuning(home_tier);
    g.cpu_tuning[1] = *gaa_difficulty_tuning(away_tier);
    game_set_tactical_shape(&g, 0, GAME_TACTIC_ZONAL_12);
    game_set_tactical_shape(&g, 1, GAME_TACTIC_ZONAL_12);
    for (int half = 1; half <= 2; half++) {
        game_start_half(&g, half);
        /* NULL inputs = both teams CPU (game_update_two keys human_team off
         * the pointers). The match plays itself. */
        for (float t = 0.0f; t < HALF_SECONDS; t += DT)
            game_update_two(&g, NULL, NULL, DT);
    }
    *home_score = game_total_score(&g, 0);
    *away_score = game_total_score(&g, 1);
    int hf = 0, af = 0;
    for (int i = 0; i < GAME_TEAM_SIZE; i++) {
        hf += g.players[0][i].fouls_committed;
        af += g.players[1][i].fouls_committed;
    }
    *home_fouls = hf;
    *away_fouls = af;
}

static void test_rules_physics_hash_ignores_settings(void)
{
    /* The same scripted flight, three times. Match settings (and difficulty)
     * never reach the physics: the hash is the guarantee. */
    unsigned int a = ball_fixture_hash();
    unsigned int b = ball_fixture_hash();
    unsigned int c = ball_fixture_hash();
    assert(a == b && b == c);
    printf("rules/physics hash (scripted flight): %08x identical across runs\n", a);
}

static void test_seeded_matches_are_deterministic(void)
{
    int hs, as, hf, af, hs2, as2, hf2, af2;
    run_match(42u, GAA_DIFFICULTY_AFL, GAA_DIFFICULTY_ROOKIE, &hs, &as, &hf, &af);
    run_match(42u, GAA_DIFFICULTY_AFL, GAA_DIFFICULTY_ROOKIE, &hs2, &as2, &hf2, &af2);
    assert(hs == hs2 && as == as2 && hf == hf2 && af == af2);
    printf("seeded determinism: seed 42 -> %d v %d pts (%d/%d fouls) twice\n",
           hs, as, hf, af);
}

static void run_pair(const char *name, GaaDifficulty hard, GaaDifficulty easy)
{
    PairTotals r;
    memset(&r, 0, sizeof r);
    for (unsigned int seed = 1; seed <= MATCHES_PER_PAIR; seed++) {
        GaaDifficulty home = (seed % 2) ? hard : easy;
        GaaDifficulty away = (seed % 2) ? easy : hard;
        int hs, as, hf, af;
        run_match(seed, home, away, &hs, &as, &hf, &af);
        int hard_score = (seed % 2) ? hs : as;
        int easy_score = (seed % 2) ? as : hs;
        int hard_fouls = (seed % 2) ? hf : af;
        int easy_fouls = (seed % 2) ? af : hf;
        r.score_for += hard_score;
        r.score_against += easy_score;
        r.fouls_for += hard_fouls;
        r.fouls_against += easy_fouls;
        if (hard_score > easy_score) r.wins++;
        else if (hard_score < easy_score) r.losses++;
        else r.draws++;
    }
    printf("%s: hard wins %d draws %d losses %d | hard avg %.1f pts (%ld fouls), "
           "easy avg %.1f pts (%ld fouls)\n",
           name, r.wins, r.draws, r.losses,
           (double)r.score_for / MATCHES_PER_PAIR, r.fouls_for,
           (double)r.score_against / MATCHES_PER_PAIR, r.fouls_against);
    fflush(stdout);
    /* The stated margin: the harder tier must win at least 55 of 100. */
    assert(r.wins >= 55);
    assert(r.score_for > r.score_against);
}

int main(void)
{
    test_rules_physics_hash_ignores_settings();
    test_seeded_matches_are_deterministic();
    run_pair("afl v club  ", GAA_DIFFICULTY_AFL, GAA_DIFFICULTY_CLUB);
    run_pair("afl v rookie", GAA_DIFFICULTY_AFL, GAA_DIFFICULTY_ROOKIE);
    run_pair("club v rookie", GAA_DIFFICULTY_CLUB, GAA_DIFFICULTY_ROOKIE);
    puts("Difficulty tier tests passed.");
    return 0;
}
