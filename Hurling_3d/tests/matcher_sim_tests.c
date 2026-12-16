/*
 * matcher_sim_tests.c — #831 per-sport integration contract (Hurling).
 *
 * The learned matcher is presentation-side: clip selection must never change
 * simulation state. These tests pin:
 *   1. identical per-tick game_state_hash streams across matcher modes, with
 *      and without a loaded model, while flipping modes every tick;
 *   2. bridge fallback parity (hurling_motion_query_action selects identical
 *      entries in every mode when no model is loaded).
 */
#include "game.h"
#include "motion_bridge.h"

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
    if (rng_f01() < kick_p * 0.5f) in->handpass = 1;
    if (rng_f01() < kick_p * 0.5f) in->solo = 1;
    if (rng_f01() < tackle_p) in->tackle = 1;
}

/* Run the seeded stream; optionally flip the matcher registration every tick. */
static void run_stream(uint32_t *hashes, int flip, const ALMModel *model, AMMatchMode mode)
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
    for (tick = 0; tick < TICKS; ++tick) {
        if (flip) {
            mode = (AMMatchMode)((mode + 1) % 3);
            hurling_motion_matcher(model, mode);
        }
        fill_input(&home, 0.012f, 0.018f);
        fill_input(&away, 0.018f, 0.012f);
        game_update_two(&game, &home, &away, 1.0f / 60.0f);
        hashes[tick] = game_state_hash(&game);
    }
    hurling_motion_matcher(NULL, AM_MATCH_DATABASE);
}

static void check_hash_streams(const ALMModel *model, const char *label)
{
    static uint32_t control[TICKS], varied[TICKS];
    int tick, diff = 0;
    run_stream(control, 0, NULL, AM_MATCH_DATABASE);
    run_stream(varied, 1, model, AM_MATCH_HYBRID);
    for (tick = 0; tick < TICKS; ++tick) if (control[tick] != varied[tick]) diff++;
    check(diff == 0, label);
}

/* bridge fallback: identical selections in every mode without a model */
static void check_bridge_fallback(void)
{
    HurlingMotionBridge bridge;
    AMMatchMode modes[3] = { AM_MATCH_DATABASE, AM_MATCH_LEARNED, AM_MATCH_HYBRID };
    int action, j;

    hurling_motion_init(&bridge);
    for (action = 1; action < GAME_ACT_COUNT; ++action) {
        int got[3] = {0, 0, 0};
        float contact[3] = {0.0f, 0.0f, 0.0f};
        for (j = 0; j < 3; ++j) {
            hurling_motion_matcher(NULL, modes[j]);
            got[j] = hurling_motion_query_action(&bridge, action, &contact[j]);
        }
        check(got[0] == got[1] && got[1] == got[2],
              "query_action fallback parity across modes");
        check(contact[0] == contact[1] && contact[1] == contact[2],
              "query_action contact parity across modes");
    }
    hurling_motion_matcher(NULL, AM_MATCH_DATABASE);
}

int main(void)
{
    ALMModel model;
    int loaded = am_match_load("../shared/arena_motion/models/gait_v1.amlm", &model);

    check_bridge_fallback();
    check_hash_streams(NULL, "sim hashes identical across modes (no model, flipping every tick)");
    if (loaded) {
        check_hash_streams(&model, "sim hashes identical across modes (real model loaded)");
    } else {
        printf("note: gait_v1.amlm not found from this cwd; model-attached checks skipped\n");
    }
    if (fails) { printf("matcher_sim_tests: %d failures\n", fails); return 1; }
    printf("matcher_sim_tests: all ok%s\n", loaded ? " (model loaded)" : "");
    return 0;
}
