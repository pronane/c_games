/*
 * matcher_sim_tests.c — #831 per-sport integration contract (Gaelic).
 *
 * The learned matcher is presentation-side: gait/action entry selection must
 * never change simulation state. These tests pin:
 *   1. identical per-tick game_state_hash streams across matcher modes, with
 *      and without a loaded model, while flipping modes every tick;
 *   2. adapter fallback parity (mm_search / ga_action_begin select identical
 *      entries in every mode when no model is loaded);
 *   3. a real model loads through the game adapters and still cannot change
 *      any sim hash.
 */
#include "game.h"
#include "motion_match.h"
#include "action_motion.h"

#include <math.h>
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
            mm_matcher(model, mode);
            ga_action_matcher(model, mode);
        }
        fill_input(&home, 0.012f, 0.018f);
        fill_input(&away, 0.018f, 0.012f);
        game_update_two(&game, &home, &away, 1.0f / 60.0f);
        hashes[tick] = game_state_hash(&game);
    }
    mm_matcher(NULL, AM_MATCH_DATABASE);
    ga_action_matcher(NULL, AM_MATCH_DATABASE);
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

/* adapter-level fallback: identical selections in every mode without a model */
static void check_adapter_fallback(void)
{
    MMDatabase db;
    AMRow r;
    float feat[AM_DIMENSIONS];
    int i, got[3];
    AMMatchMode modes[3] = { AM_MATCH_DATABASE, AM_MATCH_LEARNED, AM_MATCH_HYBRID };

    mm_init(&db);
    memset(&r, 0, sizeof r);
    for (i = 0; i < 3; ++i) {
        int k;
        r.clip = i;
        r.time = 0.1f * (float)i;
        for (k = 0; k < MM_DIMS; ++k) r.feature[k] = 0.05f * (float)(i * 3 + k);
        check(am_add(&db, &r), "mm row added");
    }
    check(mm_finalize(&db), "mm finalize");
    memset(feat, 0, sizeof feat);
    for (i = 0; i < MM_DIMS; ++i) feat[i] = 0.05f * (float)(3 + i);
    for (i = 0; i < 3; ++i) {
        mm_matcher(NULL, modes[i]);
        got[i] = mm_search(&db, 1, feat);
    }
    check(got[0] == 1 && got[1] == got[0] && got[2] == got[0],
          "mm_search fallback parity across modes");
    mm_matcher(NULL, AM_MATCH_DATABASE);

    /* action matcher: same entry chosen in every mode without a model */
    {
        AMDatabase adb;
        GAActionMeta meta;
        GAActionState s[3];
        float feet[8];
        int j, k;
        ga_action_db_init(&adb);
        meta.action = GAME_ACT_KICK;
        meta.clip = 3;
        meta.limb = GA_LIMB_FOOT_R;
        meta.start = 0.0f; meta.contact = 0.5f; meta.end = 1.0f; meta.rate = 1.0f;
        for (j = 0; j < 3; ++j) {
            int k;
            for (k = 0; k < 8; ++k) feet[k] = 0.04f * (float)(j * 2 + k);
            check(ga_action_add(&adb, &meta, 0.1f * (float)j, feet), "action row added");
        }
        check(am_finalize(&adb), "action db finalize");
        for (k = 0; k < 8; ++k) feet[k] = 0.04f * (float)(2 + k);
        for (j = 0; j < 3; ++j) {
            ga_action_matcher(NULL, modes[j]);
            check(ga_action_begin(&s[j], &adb, &meta, 0.0f, 0.45f, feet, NULL),
                  "ga_action_begin accepts in every mode");
        }
        check(s[0].entry == s[1].entry && s[1].entry == s[2].entry,
              "ga_action_begin fallback parity across modes");
        ga_action_matcher(NULL, AM_MATCH_DATABASE);
    }
}

int main(void)
{
    ALMModel model;
    int loaded = am_match_load("../shared/arena_motion/models/gait_v1.amlm", &model);

    check_adapter_fallback();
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
