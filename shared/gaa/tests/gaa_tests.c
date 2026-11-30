#include "../gaa_common.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static void test_carry_steps_and_ring(void)
{
    int steps = 0;
    float step_t = 0.0f;
    assert(gaa_step_ring(steps, step_t) == GAA_RING_NONE);
    assert(!gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH * 2.0f, GAA_CARRY_STEPS));
    assert(steps == 2 && gaa_step_ring(steps, step_t) == GAA_RING_NORMAL);
    assert(!gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH, GAA_CARRY_STEPS));
    assert(steps == 3 && gaa_step_ring(steps, step_t) == GAA_RING_ORANGE);
    assert(!gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH, GAA_CARRY_STEPS));
    assert(steps == 4 && gaa_step_ring(steps, step_t) == GAA_RING_RED);
    assert(gaa_count_steps(&steps, &step_t, GAA_STEP_LENGTH, GAA_CARRY_STEPS) == 1);
}

static void test_rectangles_zones_and_tackle(void)
{
    assert(gaa_in_large_rectangle(0, 10.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(!gaa_in_large_rectangle(0, 15.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(gaa_in_small_rectangle(1, 137.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(!gaa_in_small_rectangle(1, 134.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(gaa_goal_chance_zone(0, 125.0f, GAA_PITCH_WIDTH * 0.5f));
    assert(!gaa_goal_chance_zone(0, 125.0f, 10.0f));

    assert(gaa_tackle_call(50.0f, 40.0f, 1.0f, 0.0f, 52.0f, 40.5f, -1.0f, 0.0f) == GAA_TACKLE_OK);
    assert(gaa_tackle_call(50.0f, 40.0f, 1.0f, 0.0f, 47.0f, 40.0f, 1.0f, 0.0f) == GAA_TACKLE_BEHIND);
    assert(gaa_tackle_call(50.0f, 40.0f, 1.0f, 0.0f, 49.0f, 41.5f, 1.0f, -0.2f) == GAA_TACKLE_SHOULDER);
}

static void test_cards_dissent_and_scoring(void)
{
    int y = 0, b = 0, off = 0, actual = 0, second = 0;
    float bin = 0.0f;
    gaa_apply_card_state(&y, &b, &off, &bin, GAA_SIN_BIN_SECONDS, GAA_CARD_YELLOW, &actual, &second);
    assert(actual == GAA_CARD_YELLOW && second == 0 && y == 1 && off == 0);
    gaa_apply_card_state(&y, &b, &off, &bin, GAA_SIN_BIN_SECONDS, GAA_CARD_BLACK, &actual, &second);
    assert(actual == GAA_CARD_RED && second == 1 && off == 2);

    assert(fabsf(gaa_dissent_advance_x(0, 100.0f) - (GAA_PITCH_LENGTH - GAA_CLEARANCE_RADIUS)) < 1e-4f);
    assert(fabsf(gaa_dissent_advance_x(1, 40.0f) - GAA_CLEARANCE_RADIUS) < 1e-4f);
    assert(gaa_total_score(2, 14) == 20);
    assert(gaa_team_name(0)[0] == 'N');
    assert(gaa_player_role(0)[0] == 'G');
    assert(gaa_player_role(7)[0] == 'M');
}

int main(void)
{
    test_carry_steps_and_ring();
    test_rectangles_zones_and_tackle();
    test_cards_dissent_and_scoring();
    puts("Shared GAA rules tests passed.");
    return 0;
}
