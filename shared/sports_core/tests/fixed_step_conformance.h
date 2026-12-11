#ifndef SHARED_FIXED_STEP_CONFORMANCE_H
#define SHARED_FIXED_STEP_CONFORMANCE_H

/*
 * Included by Gaelic and Hurling core_tests.c after game.h.
 * One 60 s seeded input stream, hashed per tick at five frame schedules.
 */

#include "fixed_step_schedule.h"
#include "sports_sim_adapter.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static void conformance_input(unsigned int *rng, GameInput *home, GameInput *away)
{
    memset(home, 0, sizeof *home);
    memset(away, 0, sizeof *away);
    home->move_x = sports_rng_f01(rng) * 2.0f - 1.0f;
    home->move_z = sports_rng_f01(rng) * 2.0f - 1.0f;
    away->move_x = sports_rng_f01(rng) * 2.0f - 1.0f;
    away->move_z = sports_rng_f01(rng) * 2.0f - 1.0f;
    home->sprint = sports_rng_f01(rng) < 0.35f;
    away->sprint = sports_rng_f01(rng) < 0.25f;
    if (sports_rng_f01(rng) < 0.012f) home->kick = 1;
    if (sports_rng_f01(rng) < 0.018f) away->tackle = 1;
}

static void conformance_run(const char *sport, int schedule, uint32_t *hashes)
{
    static float frames[SPORTS_SCHED_MAX_FRAMES];
    GameState game;
    GameInput home, away;
    float acc = 0.0f;
    unsigned int input_rng = 0x822u;
    int nframes, f, tick = 0;

    nframes = sports_frame_schedule(schedule, SPORTS_CONFORMANCE_TICKS, frames, SPORTS_SCHED_MAX_FRAMES);
    assert(nframes > 0);
    game_init(&game);
    game.rng = 0x822u;
    game.team_selected[0] = 9;
    game.team_selected[1] = 10;
    game.selected_player = 9;

    for (f = 0; f < nframes; f++) {
        SportsStepReport rep;
        int steps, s;
        steps = sports_sim_frame(&acc, frames[f], 0, &rep);
        assert(rep.dropped_steps == 0);
        for (s = 0; s < steps; s++) {
            conformance_input(&input_rng, &home, &away);
            game_update_two(&game, &home, &away, SPORTS_FIXED_DT);
            assert(tick < SPORTS_CONFORMANCE_TICKS);
            hashes[tick] = game_state_hash(&game);
            /* Stable lines for the Linux/Windows compare. The timing printf below is not. */
            if ((tick + 1) % 600 == 0)
                printf("game_state_hash %s schedule=%s tick=%d hash=%08x\n",
                       sport, sports_frame_schedule_name(schedule), tick + 1,
                       (unsigned)hashes[tick]);
            tick++;
        }
    }
    assert(tick == SPORTS_CONFORMANCE_TICKS);
    assert(acc >= 0.0f && acc < SPORTS_FIXED_DT);
}

static void test_sports_fixed_step_conformance(const char *sport)
{
    static uint32_t reference[SPORTS_CONFORMANCE_TICKS];
    static uint32_t got[SPORTS_CONFORMANCE_TICKS];
    GameState game;
    GameInput in = {0};
    float acc;
    char line[192];
    SportsStepReport rep;
    clock_t t0;
    int id, tick, steps;
    uint32_t paused_hash;

    /* 500 ms stall: 4 ticks, the rest dropped and recorded, then no spiral. */
    acc = 0.0f;
    in.move_x = 1.0f;
    game_init(&game);
    steps = game_step_fixed(&game, &in, &in, 0.5f, &acc);
    assert(steps == SPORTS_MAX_CATCHUP_STEPS);
    assert(game.sim_last_dropped_steps > 20);
    assert(game.sim_dropped_steps == game.sim_last_dropped_steps);
    assert(game.sim_dropped_seconds > 0.3f);
    assert(acc >= 0.0f && acc < SPORTS_FIXED_DT);
    rep.steps = steps;
    rep.dropped_steps = game.sim_last_dropped_steps;
    rep.dropped_seconds = game.sim_dropped_seconds;
    rep.paused = 0;
    rep.accumulator = acc;
    assert(sports_sim_overload_line(&rep, line, sizeof line) > 0);
    assert(strstr(line, "dropped") != NULL);
    printf("%s overload: %s\n", sport, line);
    steps = game_step_fixed(&game, &in, &in, SPORTS_FIXED_DT, &acc);
    assert(steps == 1);
    assert(game.sim_last_dropped_steps == 0);

    /* Pause discards a 500 ms delta. Resume is one tick. */
    game_init(&game);
    acc = 0.01f;
    game.sim_paused = 1;
    paused_hash = game_state_hash(&game);
    steps = game_step_fixed(&game, &in, &in, 0.5f, &acc);
    assert(steps == 0);
    assert(acc == 0.01f);
    assert(game_state_hash(&game) == paused_hash);
    game.sim_paused = 0;
    steps = game_step_fixed(&game, &in, &in, SPORTS_FIXED_DT, &acc);
    assert(steps == 1);
    assert(game.sim_last_dropped_steps == 0);

    acc = 0.004f;
    assert(game_step_fixed(&game, &in, &in, NAN, &acc) == 0);
    assert(acc == 0.004f);

    t0 = clock();
    conformance_run(sport, SPORTS_SCHED_60, reference);
    for (id = 0; id < SPORTS_SCHED_COUNT; id++) {
        if (id == SPORTS_SCHED_60) continue;
        conformance_run(sport, id, got);
        for (tick = 0; tick < SPORTS_CONFORMANCE_TICKS; tick++) {
            if (got[tick] != reference[tick]) {
                printf("%s fixed-step divergence at tick %d schedule %s hash %08x vs 60fps %08x\n",
                       sport, tick, sports_frame_schedule_name(id), got[tick], reference[tick]);
                assert(got[tick] == reference[tick]);
            }
        }
        printf("%s fixed-step %-9s hash %08x matches 60fps (%d ticks)\n",
               sport, sports_frame_schedule_name(id), got[SPORTS_CONFORMANCE_TICKS - 1],
               SPORTS_CONFORMANCE_TICKS);
    }
    printf("%s fixed-step 60fps     hash %08x (%d ticks, %.2fs)\n",
           sport, reference[SPORTS_CONFORMANCE_TICKS - 1], SPORTS_CONFORMANCE_TICKS,
           (double)(clock() - t0) / (double)CLOCKS_PER_SEC);
}

#endif
