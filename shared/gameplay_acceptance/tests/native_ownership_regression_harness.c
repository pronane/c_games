/* Compiled regressions for real planner ownership, not report filtering. */
#include "game.h"
#ifdef SPORT_GAELIC
#include "ai_adapter.h"
#endif
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void fail(const char *message, int team, int player)
{
    if (failures < 20)
        fprintf(stderr, "FAIL %s team=%d player=%d\n", message, team, player);
    failures++;
}

static void init_carrier_transition(GameState *game)
{
    game_init(game);
    game->tactical_ai = 1;
    game->ai_support = 1; /* Isolate the carrier planner from Gaelic's adapter. */
#ifdef SPORT_GAELIC
    game->enforce_three_v_three = 0;
#endif
    game->rng = 11;
    game->ball_team = 0;
    game->ball_player = 9;
    game->prev_ball_team = 0;
    game->prev_ball_player = 9;
    game->last_touch_team = 0;
#ifdef SPORT_GAELIC
    game->steps_carried = 3; /* Gaelic transitions before counting this step. */
#else
    game->steps_carried = GAME_CARRY_STEPS; /* Hurling counts, then solos at four. */
#endif
    game->step_time = 0.0f;
    game->players[0][9].action = GAME_ACT_NONE;
    game->players[0][9].x = 60.0f;
    game->players[0][9].z = 42.0f;
}

static void test_carrier_transition_is_one_composite_decision(void)
{
    GameState game;
    const TacticalPlayerObservation *observation;
    init_carrier_transition(&game);
    game_update_two(&game, NULL, NULL, 1.0f / 30.0f);
    observation = &game.players[0][9].tactical_observation;
    if (observation->decision_count != 1)
        fail("carry plus solo/bounce must record one composite decision", 0, 9);
    if (observation->movement_owners != TACTICAL_OWNER_CARRIER)
        fail("carry plus solo/bounce must retain only the carrier owner", 0, 9);
    if (observation->duplicate_decision_observations != 0)
        fail("composite branch must not be an identical duplicate callback", 0, 9);
    if (observation->target_status != TACTICAL_TARGET_OBSERVED ||
        observation->target_x != GAME_PITCH_LENGTH)
        fail("moving composite branch must retain its carry target", 0, 9);
    if (!observation->reason || !strstr(observation->reason, "carry toward scoring zone"))
        fail("composite reason must retain the carry waypoint", 0, 9);
#ifdef SPORT_GAELIC
    if (game.players[0][9].action != GAME_ACT_BOUNCE)
        fail("Gaelic transition must preserve the initial bounce action", 0, 9);
    if (!observation->intent || strcmp(observation->intent, "carry_solo_or_bounce") != 0)
        fail("Gaelic composite intent changed", 0, 9);
    if (!observation->reason || !strstr(observation->reason, "solo/bounce"))
        fail("Gaelic composite reason must retain the solo/bounce transition", 0, 9);
#else
    if (game.players[0][9].action != GAME_ACT_SOLO || !game.ball_on_hurley)
        fail("Hurling transition must preserve the solo action", 0, 9);
    if (!observation->intent || strcmp(observation->intent, "solo") != 0)
        fail("Hurling composite intent changed", 0, 9);
    if (!observation->reason || !strstr(observation->reason, "balance sliotar on hurley"))
        fail("Hurling composite reason must retain the solo transition", 0, 9);
#endif
}

static void test_composite_observation_conflict_remains_visible(void)
{
    TacticalPlayerObservation observation;
    memset(&observation, 0, sizeof observation);
    tactical_observation_reset(&observation, 9, 0.0f, 0.0f);
    tactical_observe_decision(&observation, 9, "formation", "independent formation",
                              TACTICAL_OWNER_FORMATION);
    tactical_observe_composite_decision(&observation, 9, "formation",
                                        "invalid composite without adapter decision",
                                        TACTICAL_OWNER_SHARED_AI);
    if (observation.decision_count != 2)
        fail("composite fallback hid a conflicting decision", -1, -1);
    if (observation.movement_owners !=
        (TACTICAL_OWNER_FORMATION | TACTICAL_OWNER_SHARED_AI))
        fail("composite fallback hid a conflicting owner", -1, -1);
}

#ifdef SPORT_GAELIC
static void test_adapter_marks_its_real_movement_writes(void)
{
    static const unsigned int seeds[] = {11, 42, 123};
    int shared = 0, formation = 0, formation_only = 0, composite = 0;
    size_t seed_index;
    for (seed_index = 0; seed_index < sizeof seeds / sizeof seeds[0]; ++seed_index) {
        GameState game;
        int team, player;
        game_init(&game);
        game.tactical_ai = 1;
        game.ai_support = 0;
        game.enforce_three_v_three = 1;
        game.rng = seeds[seed_index];
        /* Retain the long window: it exercises independent formation writers
         * as well as the adapter/formation duplicate-writer cases. */
        for (int tick = 0; tick < 600; ++tick) {
            game_update_two(&game, NULL, NULL, 1.0f / 30.0f);
            for (team = 0; team < 2; ++team) {
                for (player = 0; player < GAME_TEAM_SIZE; ++player) {
                    const GamePlayer *member = &game.players[team][player];
                    const TacticalPlayerObservation *observation = &member->tactical_observation;
                    if (member->off) continue;
                    if ((observation->movement_owners & TACTICAL_OWNER_SHARED_AI) &&
                        (observation->movement_owners & TACTICAL_OWNER_FORMATION))
                        fail("adapter and formation both own the same player", team, player);
                    if (observation->movement_owners & TACTICAL_OWNER_SHARED_AI) {
                        shared++;
                        if (!game_ai_handled(&game, team, player))
                            fail("adapter movement was not marked ai_handled", team, player);
                        if (observation->decision_count != 1)
                            fail("adapter composite must contain exactly one decision", team, player);
                        if (!observation->reason ||
                            !strstr(observation->reason, "composite shared adapter + formation"))
                            fail("adapter formation waypoint lacks an explicit composite reason",
                                 team, player);
                    }
                    if (observation->movement_owners & TACTICAL_OWNER_FORMATION)
                        formation++;
                    if (observation->reason &&
                        strstr(observation->reason, "shared tactical adapter + formation composite")) {
                        composite++;
                        if (observation->decision_count != 1)
                            fail("adapter/formation composite did not record exactly one decision", team, player);
                        if (observation->movement_owners != TACTICAL_OWNER_SHARED_AI)
                            fail("adapter/formation composite did not retain one explicit owner", team, player);
                        /* The mark records the adapter's real write; formation
                         * remains eligible only through the explicit composite. */
                    }
                }
            }
        }
    }

    /* Keep independent formation coverage explicit: in the tactical fixture
     * the exact composite aggregates adapter and formation into one owner, so
     * a formation-only control must prove that the formation path still runs. */
    {
        GameState control;
        int tick, team, player;
        game_init(&control);
        control.tactical_ai = 0;
        control.ai_support = 0;
        control.enforce_three_v_three = 1;
        control.rng = 11;
        for (tick = 0; tick < 120; ++tick) {
            game_update_two(&control, NULL, NULL, 1.0f / 30.0f);
            for (team = 0; team < 2; ++team) {
                for (player = 0; player < GAME_TEAM_SIZE; ++player) {
                    const GamePlayer *member = &control.players[team][player];
                    const TacticalPlayerObservation *observation = &member->tactical_observation;
                    if (member->off) continue;
                    if (observation->movement_owners & TACTICAL_OWNER_SHARED_AI)
                        fail("formation-only control recorded shared_ai", team, player);
                    if (observation->movement_owners & TACTICAL_OWNER_FORMATION) {
                        formation++;
                        formation_only++;
                    }
                }
            }
        }
    }
    if (shared == 0) fail("adapter regression fixture did not exercise shared_ai", -1, -1);
    if (formation == 0) fail("adapter fix suppressed every formation writer", -1, -1);
    if (formation_only == 0) fail("formation-only control did not exercise formation", -1, -1);
    if (composite == 0) fail("adapter fixture did not exercise the exact composite", -1, -1);
    if (composite != shared)
        fail("adapter writes were not all preserved by the formation composite", -1, -1);
    printf("adapter ownership coverage shared_ai=%d formation=%d formation_only=%d composite=%d\n",
           shared, formation, formation_only, composite);
}

static void test_adapter_marks_reset_with_game_init(void)
{
    GameState game;
    int team, player, handled = 0, assigned;
    game_init(&game);
    game.tactical_ai = 1;
    game.ai_support = 0;
    game.human_team[0] = 0;
    game.human_team[1] = 0;
    assigned = ga_ai_update_shared(&game, NULL, 1.0f / 60.0f);
    if (assigned <= 0) fail("initial direct adapter call made no assignment", -1, -1);
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player)
            handled += game_ai_handled(&game, team, player) != 0;
    if (handled == 0) fail("direct adapter call did not mark its players", -1, -1);

    /* Direct users can reinitialize the same object without a full CPU tick.
     * No planner mark may leak into that fresh game's first adapter call. */
    game_init(&game);
    game.tactical_ai = 1;
    game.ai_support = 0;
    game.human_team[0] = 0;
    game.human_team[1] = 0;
    for (team = 0; team < 2; ++team)
        for (player = 0; player < GAME_TEAM_SIZE; ++player)
            if (game_ai_handled(&game, team, player))
                fail("game_init retained a previous game's planner mark", team, player);
    assigned = ga_ai_update_shared(&game, NULL, 1.0f / 60.0f);
    if (assigned <= 0) fail("fresh game's direct adapter call made no assignment", -1, -1);
}
#endif

int main(void)
{
    test_carrier_transition_is_one_composite_decision();
    test_composite_observation_conflict_remains_visible();
#ifdef SPORT_GAELIC
    test_adapter_marks_its_real_movement_writes();
    test_adapter_marks_reset_with_game_init();
#endif
    if (failures) {
        fprintf(stderr, "native ownership regressions failed=%d\n", failures);
        return 1;
    }
    puts("native_ownership_regression_ok carrier_decisions=1");
    return 0;
}
