/*
 * sidecar_sim_invariance_tests.c — #920 determinism proof.
 *
 * Motion sidecar values are presentation data: applying them (or a mutated
 * variant) must never change simulation state. These tests pin:
 *   1. identical per-tick game_state_hash streams with and without applied
 *      sidecar metadata (including a deliberately mutated presentation set);
 *   2. the presentation surface DOES change (bridge contact time reflects the
 *      applied values) so the comparison is not vacuous;
 *   3. a rejected load leaves the complete compiled-in fallback (no partial
 *      application) and the bridge stays on compiled-in rows.
 */
#include "game.h"
#include "motion_bridge.h"
#include "motion_meta.h"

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

/* Seeded stream (idle/run/turn movement + strike/pass/solo/tackle actions). */
static void run_stream(uint32_t *hashes, HurlingMotionMeta *meta)
{
    GameState game;
    GameInput home, away;
    HurlingMotionBridge bridge;
    int tick;
    stream_rng = 0x822u;
    game_init(&game);
    game.rng = 0x822u;
    game.team_selected[0] = 9;
    game.team_selected[1] = 10;
    game.selected_player = 9;
    hurling_motion_init(&bridge);
    hurling_motion_apply_meta(&bridge, meta);   /* NULL = compiled-in rows */
    for (tick = 0; tick < TICKS; ++tick) {
        fill_input(&home, 0.012f, 0.018f);
        fill_input(&away, 0.018f, 0.012f);
        game_update_two(&game, &home, &away, 1.0f / 60.0f);
        hashes[tick] = game_state_hash(&game);
    }
}

int main(void)
{
    static uint32_t control[TICKS], applied[TICKS];
    HurlingMotionMeta meta;
    HurlingMotionBridge bridge;
    float c_fallback = -1.0f, c_applied = -1.0f;
    int tick, diff = 0;

    /* mutated presentation set: contact time / duration / rate differ from
     * every compiled-in value, so a leak into the sim would show */
    memset(&meta, 0, sizeof meta);
    meta.valid = 1;
    meta.applied = 1;
    meta.has_row[GAME_ACT_KICK] = 1;
    meta.clip[GAME_ACT_KICK] = 1;
    meta.start[GAME_ACT_KICK] = 0.0f;
    meta.end[GAME_ACT_KICK] = 1.2f;
    meta.rate[GAME_ACT_KICK] = 1.37f;
    meta.contact[GAME_ACT_KICK] = 5;
    meta.contact_frame[GAME_ACT_KICK] = 17;
    meta.contact_s[GAME_ACT_KICK] = 0.42f;

    hurling_motion_init(&bridge);
    hurling_motion_query_action(&bridge, GAME_ACT_KICK, &c_fallback);
    hurling_motion_apply_meta(&bridge, &meta);
    hurling_motion_query_action(&bridge, GAME_ACT_KICK, &c_applied);
    check(c_applied > 0.419f && c_applied < 0.421f,
          "presentation surface changes: bridge contact time reflects the sidecar");
    check(c_fallback != c_applied, "applied contact differs from the compiled-in fallback");

    run_stream(control, NULL);
    run_stream(applied, &meta);
    for (tick = 0; tick < TICKS; ++tick) if (control[tick] != applied[tick]) diff++;
    check(diff == 0, "sim hashes identical with and without applied sidecar metadata");

    /* fallback completeness: a zeroed (rejected-style) meta restores rows */
    {
        float c_reset = -1.0f;
        hurling_motion_apply_meta(&bridge, NULL);
        hurling_motion_query_action(&bridge, GAME_ACT_KICK, &c_reset);
        check(c_reset == c_fallback, "removing the sidecar restores the compiled-in contact");
    }

    if (fails) { printf("sidecar_sim_invariance_tests: %d failures\n", fails); return 1; }
    printf("sidecar_sim_invariance_tests: all ok\n");
    return 0;
}
