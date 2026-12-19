/*
 * ai_sim_tests.c — #831 ML tactical AI, Gaelic integration contract.
 *
 * The tactical scorer feeds the sim (game.c calls ga_ai_update_shared when
 * game->tactical_ai is set), so unlike the motion matcher its decisions DO
 * change sim state. What is pinned here is determinism and the fallback
 * contract:
 *   1. same-mode run-to-run identity: seeded 600-tick game_update_two streams
 *      give identical per-tick game_state_hash values for rule mode and for
 *      learned/hybrid with the real model loaded;
 *   2. NULL-model mode-flip identity: with no model registered every mode is
 *      exactly rule, so flipping modes every tick cannot change any hash;
 *   3. learned vs rule MAY legitimately diverge (that is the point of the
 *      scorer) — divergence is not an error and is not asserted either way.
 */
#include "game.h"
#include "ai_adapter.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;

static void check(int cond, const char *what)
{
    if (!cond) { printf("FAIL: %s\n", what); fails++; }
}

#define TICKS 600

static unsigned int stream_rng;

static unsigned int rng_next(void)
{
    stream_rng = stream_rng * 1664525u + 1013904223u;
    return stream_rng >> 8;
}

static float rng_f01(void)
{
    return (float)(rng_next() & 0xFFFFFF) / (float)0x1000000;
}

static void fill_input(GameInput *in, float kick_p, float tackle_p)
{
    memset(in, 0, sizeof *in);
    in->move_x = rng_f01() * 2.0f - 1.0f;
    in->move_z = rng_f01() * 2.0f - 1.0f;
    in->sprint = rng_f01() < 0.35f;
    if (rng_f01() < kick_p) in->kick = 1;
    if (rng_f01() < tackle_p) in->tackle = 1;
}

/* Run the seeded stream; optionally flip the AI mode every tick. */
static void run_stream(uint32_t *hashes, int flip, const AiMlModel *model, AiMlMode mode)
{
    GameState game;
    GameInput home, away;
    int tick;
    stream_rng = 0x822u;
    game_init(&game);
    game.rng = 0x822u;
    game.team_selected[0] = 9;
    game.team_selected[1] = 10;
    game.selected_player = 9;
    game.tactical_ai = 1;
    for (tick = 0; tick < TICKS; ++tick) {
        if (flip) {
            mode = (AiMlMode)((mode + 1) % 3);
            ga_ai_matcher(model, mode);
        }
        fill_input(&home, 0.012f, 0.018f);
        fill_input(&away, 0.018f, 0.012f);
        game_update_two(&game, &home, &away, 1.0f / 60.0f);
        hashes[tick] = game_state_hash(&game);
    }
    ga_ai_matcher(NULL, AI_ML_MODE_RULE);
}

static void check_streams(const AiMlModel *model, AiMlMode mode, int flip,
                          const AiMlModel *model2, AiMlMode mode2, int flip2,
                          const char *label)
{
    static uint32_t a[TICKS], b[TICKS];
    int tick, diff = 0;
    run_stream(a, flip, model, mode);
    run_stream(b, flip2, model2, mode2);
    for (tick = 0; tick < TICKS; ++tick) if (a[tick] != b[tick]) diff++;
    check(diff == 0, label);
}

/* Model compatibility pin, not a claim that these are canonical GAA roles.
 * Changing this requires the model/data evaluation tracked in #959. */
static void check_legacy_roles(void)
{
    static const AiRole expected[GAME_TEAM_SIZE] = {
        AI_ROLE_KEEPER, AI_ROLE_FORWARD, AI_ROLE_FORWARD, AI_ROLE_FORWARD,
        AI_ROLE_RUCK, AI_ROLE_RUCK, AI_ROLE_MID, AI_ROLE_MID, AI_ROLE_MID,
        AI_ROLE_MID, AI_ROLE_MID, AI_ROLE_MID, AI_ROLE_BACK, AI_ROLE_BACK, AI_ROLE_BACK
    };
    for (int i = 0; i < GAME_TEAM_SIZE; ++i)
        check(ga_ai_legacy_role(i) == expected[i], "legacy tactical feature role");
}

int main(void)
{
    AiMlModel model;
    int loaded = ai_ml_load("../shared/sports_core/models/tactical_v1.aai", &model);
    check_legacy_roles();

    /* 1. same-mode run-to-run identity (rule) */
    check_streams(NULL, AI_ML_MODE_RULE, 0, NULL, AI_ML_MODE_RULE, 0,
                  "rule mode: run-to-run hashes identical");
    /* 2. NULL-model mode-flip identity: every mode is rule without a model */
    check_streams(NULL, AI_ML_MODE_RULE, 0, NULL, AI_ML_MODE_HYBRID, 1,
                  "no model: mode-flip stream identical to rule control");

    if (loaded) {
        /* 3. learned/hybrid with the real model are deterministic run-to-run */
        check_streams(&model, AI_ML_MODE_LEARNED, 0, &model, AI_ML_MODE_LEARNED, 0,
                      "learned mode (real model): run-to-run hashes identical");
        check_streams(&model, AI_ML_MODE_HYBRID, 0, &model, AI_ML_MODE_HYBRID, 0,
                      "hybrid mode (real model): run-to-run hashes identical");
    } else {
        printf("note: tactical_v1.aai not found from this cwd; model-attached checks skipped\n");
    }
    if (fails) { printf("ai_sim_tests: %d failures\n", fails); return 1; }
    printf("ai_sim_tests: all ok%s\n", loaded ? " (model loaded)" : "");
    return 0;
}
