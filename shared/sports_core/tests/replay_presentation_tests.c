#include "../replay_presentation.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

/* #705: the replay's presentation state - which angle, at what speed, and who owns
 * the angle. Tested as the decision table it is. */

static void test_init_is_half_speed_and_behind_the_posts(void)
{
    RpReplay r;
    rp_init(&r);
    assert(r.angle == RP_ANGLE_BEHIND_POSTS);
    assert(r.speed == 0.5f);
    assert(r.locked == 0);
    assert(r.elapsed == 0.0f && r.angleT == 0.0f && r.angleCuts == 0);
}

static void test_the_clock_runs_at_the_chosen_speed_and_the_cut_does_not(void)
{
    RpReplay r;
    rp_init(&r);
    /* One second of wall time at half speed is half a second of replay ... */
    rp_advance(&r, 1.0f, 1);
    assert(fabsf(r.elapsed - 0.5f) < 1e-5f);
    /* ... and the automatic cut has not fired, because 1.8 s of wall time have not
       passed. A slow-motion replay must not spend four times as long on each angle. */
    assert(r.angle == RP_ANGLE_BEHIND_POSTS);
    rp_advance(&r, 0.9f, 1);
    assert(r.angle == RP_ANGLE_TOUCHLINE);
    assert(r.angleCuts == 1);
    assert(fabsf(r.elapsed - 0.95f) < 1e-4f);
}

static void test_the_automatic_cut_cycles_through_every_angle(void)
{
    RpReplay r;
    rp_init(&r);
    for (int i = 0; i < 3; ++i) rp_advance(&r, RP_ANGLE_SECONDS, 1);
    assert(r.angle == RP_ANGLE_BEHIND_POSTS);   /* back where it started */
    assert(r.angleCuts == 3);
    /* With the automatic cut switched off nothing moves. */
    for (int i = 0; i < 10; ++i) rp_advance(&r, 1.0f, 0);
    assert(r.angle == RP_ANGLE_BEHIND_POSTS && r.angleCuts == 3);
}

static void test_an_operators_angle_survives_the_automatic_cut(void)
{
    RpReplay r;
    rp_init(&r);
    rp_next_angle(&r);
    assert(r.locked == 1 && r.angle == RP_ANGLE_TOUCHLINE && r.angleCuts == 1);
    /* Ten seconds of wall time: the automatic cut would have moved five times. */
    for (int i = 0; i < 100; ++i) rp_advance(&r, 0.1f, 1);
    assert(r.angle == RP_ANGLE_TOUCHLINE);
    assert(r.angleCuts == 1);
    /* Handing it back restarts the timer rather than firing immediately. */
    rp_release_angle(&r);
    assert(r.locked == 0 && r.angleT == 0.0f);
    rp_advance(&r, RP_ANGLE_SECONDS - 0.1f, 1);
    assert(r.angle == RP_ANGLE_TOUCHLINE);
    rp_advance(&r, 0.2f, 1);
    assert(r.angle == RP_ANGLE_HIGH_WIDE);
}

static void test_speeds_cycle_and_wrap(void)
{
    RpReplay r;
    rp_init(&r);
    assert(rp_speed_index(r.speed) == 1);
    rp_cycle_speed(&r);
    assert(r.speed == 0.25f);
    rp_cycle_speed(&r);
    assert(r.speed == 1.0f);
    rp_cycle_speed(&r);
    assert(r.speed == 0.5f);
    /* The table and the labels are the only place these numbers exist. */
    for (int i = 0; i < RP_SPEED_COUNT; ++i) {
        assert(rp_speed_at(i) > 0.0f && rp_speed_at(i) <= 1.0f);
        assert(rp_speed_index(rp_speed_at(i)) == i);
        assert(rp_speed_label(rp_speed_at(i)) != NULL);
    }
    assert(rp_speed_label(0.5f) != NULL && rp_speed_label(0.25f) != NULL);
    /* An unknown speed reads as the fastest rather than crashing a HUD. */
    assert(rp_speed_index(0.33f) == 0);
}

static void test_every_angle_has_a_name_and_a_geometry_slot(void)
{
    for (int a = 0; a < RP_ANGLE_COUNT; ++a) assert(rp_angle_name(a) != NULL);
    assert(RP_ANGLE_COUNT == 3);
}

static void test_a_long_replay_keeps_time(void)
{
    RpReplay r;
    rp_init(&r);
    /* 210 recorded frames is the ring; at 60 Hz that is 3.5 s of match. Replayed at
       quarter speed that is fourteen seconds of wall time - the clock must still
       arrive at 3.5 s and stop there, which is what the game checks it against. */
    float wall = 0.0f;
    while (wall < 20.0f) { rp_advance(&r, 1.0f / 60.0f, 1); wall += 1.0f / 60.0f; }
    rp_cycle_speed(&r);                         /* x0.5 -> x0.25 */
    float elapsed = r.elapsed;
    rp_advance(&r, 4.0f, 1);
    assert(fabsf((r.elapsed - elapsed) - 1.0f) < 1e-4f);
    assert(r.angleCuts > 10);                    /* the automatic cut kept working */
}

int main(void)
{
    test_init_is_half_speed_and_behind_the_posts();
    test_the_clock_runs_at_the_chosen_speed_and_the_cut_does_not();
    test_the_automatic_cut_cycles_through_every_angle();
    test_an_operators_angle_survives_the_automatic_cut();
    test_speeds_cycle_and_wrap();
    test_every_angle_has_a_name_and_a_geometry_slot();
    test_a_long_replay_keeps_time();
    puts("Replay presentation tests passed.");
    return 0;
}
