/* Compiled observation-lifecycle boundary contract for both native sports. */
#include "game.h"
#include "sports_sim_adapter.h"
#include <stdio.h>
#include <string.h>

static int observations_are_finalized(const GameState *game)
{
    int team, player;
    for (team = 0; team < 2; ++team) {
        for (player = 0; player < GAME_TEAM_SIZE; ++player) {
            const TacticalPlayerObservation *observation =
                &game->players[team][player].tactical_observation;
            if (!observation->enabled ||
                observation->movement_observation_status == TACTICAL_MOVEMENT_OBSERVATION_PENDING ||
                observation->movement_observation_status == TACTICAL_MOVEMENT_OBSERVATION_DISABLED)
                return 0;
        }
    }
    return 1;
}

static int expect_unchanged(const GameState *game, const unsigned char *before,
                            const char *entry_point, float delta_time)
{
    if (memcmp(before, game, sizeof *game) == 0) return 1;
    fprintf(stderr, "%s changed whole state for nonpositive delta_time %.9g\n",
            entry_point, (double)delta_time);
    return 0;
}

static int expect_fixed_frame_unchanged(const GameState *game,
                                        const unsigned char *players_before,
                                        size_t players_bytes,
                                        unsigned int tick_before,
                                        const float *accumulator,
                                        float accumulator_before,
                                        float delta_time)
{
    if (game->tactical_tick == tick_before && *accumulator == accumulator_before &&
        memcmp(players_before, game->players, players_bytes) == 0) return 1;
    fprintf(stderr, "game_step_fixed changed tick/player/accumulator state for %.9g\n",
            (double)delta_time);
    return 0;
}

int main(void)
{
    GameState game;
    GameInput input = { 0 };
    unsigned char before[sizeof(GameState)];
    unsigned char players_before[sizeof game.players];
    float accumulator = 0.0f;
    float accumulator_before;
    unsigned int tick_before;
    int steps;

    game_init(&game);
    game_set_tactical_observations_enabled(&game, 1);
    game_update_two(&game, NULL, NULL, 1.0f / 30.0f);
    if (game.tactical_tick != 1 || !observations_are_finalized(&game)) {
        fputs("game_update_two left a started tick unfinalized\n", stderr);
        return 1;
    }

    /* No nonpositive call may start a tick or alter even observation bytes. */
    memcpy(before, &game, sizeof before);
    game_update_two(&game, NULL, NULL, 0.0f);
    if (!expect_unchanged(&game, before, "game_update_two", 0.0f)) return 2;
    game_update_two(&game, NULL, NULL, -0.25f);
    if (!expect_unchanged(&game, before, "game_update_two", -0.25f)) return 3;
    game_update(&game, input, 0.0f);
    if (!expect_unchanged(&game, before, "game_update", 0.0f)) return 4;
    game_update(&game, input, -0.25f);
    if (!expect_unchanged(&game, before, "game_update", -0.25f)) return 5;
    /* The driver may update its own diagnostic counters.  It must not run a
     * simulation tick or change player/movement/observation bytes or the accumulator. */
    memcpy(players_before, game.players, sizeof players_before);
    tick_before = game.tactical_tick;
    accumulator_before = accumulator;
    steps = game_step_fixed(&game, NULL, NULL, 0.0f, &accumulator);
    if (steps != 0 || !expect_fixed_frame_unchanged(&game, players_before,
            sizeof players_before, tick_before, &accumulator, accumulator_before, 0.0f)) return 6;
    accumulator_before = accumulator;
    steps = game_step_fixed(&game, NULL, NULL, -0.25f, &accumulator);
    if (steps != 0 || !expect_fixed_frame_unchanged(&game, players_before,
            sizeof players_before, tick_before, &accumulator, accumulator_before, -0.25f)) return 7;

    game_update(&game, input, 1.0f / 30.0f);
    if (game.tactical_tick != 2 || !observations_are_finalized(&game)) {
        fputs("game_update left a started tick unfinalized\n", stderr);
        return 8;
    }
    steps = game_step_fixed(&game, NULL, NULL, SPORTS_FIXED_DT, &accumulator);
    if (steps != 1 || game.tactical_tick != 3 || !observations_are_finalized(&game)) {
        fputs("game_step_fixed left a started tick unfinalized\n", stderr);
        return 9;
    }

    printf("native_tick_lifecycle_ok tactical_tick=%u fixed_steps=%d\n",
           game.tactical_tick, steps);
    return 0;
}
