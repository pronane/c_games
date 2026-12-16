#ifndef SHARED_SIM_HASH_DUMP_H
#define SHARED_SIM_HASH_DUMP_H

/*
 * Headless seeded match for Linux/Windows hash parity (#827).
 * No window and no raylib. Include after the game's game.h.
 *
 * Printed lines are compared across platforms. The sim must be built with
 * -ffp-contract=off and without -ffast-math.
 */

#include "sports_contracts.h"

#include <stdio.h>
#include <string.h>

static void gaa_sim_hash_input(unsigned int *rng, GameInput *home, GameInput *away)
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

/* ticks <= 0 selects 180. The cap is one conformance minute (60 Hz * 60 s). */
static int gaa_dump_sim_hash(const char *sport, int ticks)
{
    GameState game;
    GameInput home, away;
    unsigned int input_rng = 0x827u;
    int tick;

    if (ticks < 1) ticks = 180;
    if (ticks > 60 * 60) ticks = 60 * 60;
    game_init(&game);
    game.rng = 0x827u;
    game.team_selected[0] = 9;
    game.team_selected[1] = 10;
    game.selected_player = 9;
    printf("game_state_hash %s schedule=sim-hash tick=0 hash=%08x\n",
           sport, (unsigned)game_state_hash(&game));
    for (tick = 1; tick <= ticks; tick++) {
        gaa_sim_hash_input(&input_rng, &home, &away);
        game_update_two(&game, &home, &away, SPORTS_FIXED_DT);
        if (tick % 60 == 0 || tick == ticks)
            printf("game_state_hash %s schedule=sim-hash tick=%d hash=%08x\n",
                   sport, tick, (unsigned)game_state_hash(&game));
    }
    fflush(stdout);
    return 0;
}

#endif
