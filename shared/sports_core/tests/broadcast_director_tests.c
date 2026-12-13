#include "../broadcast_director.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

/* #705: the direction policy is a decision table, so it is tested as one - which
 * event earns which shot, when a cut is refused, and when a cut may interrupt. */

static BcDirector fresh(void)
{
    BcDirector d;
    bc_director_init(&d);
    return d;
}

static void test_events_map_to_shots(void)
{
    assert(bc_shot_for_event(BC_EVENT_GOAL) == BC_SHOT_BEHIND_GOAL);
    assert(bc_shot_for_event(BC_EVENT_SCORE) == BC_SHOT_GOAL_LINE);
    assert(bc_shot_for_event(BC_EVENT_WIDE) == BC_SHOT_GOAL_LINE);
    assert(bc_shot_for_event(BC_EVENT_SAVE) == BC_SHOT_GOAL_LINE);
    assert(bc_shot_for_event(BC_EVENT_CARD) == BC_SHOT_REFEREE);
    assert(bc_shot_for_event(BC_EVENT_SET_PIECE) == BC_SHOT_WIDE);
    assert(bc_shot_for_event(BC_EVENT_CONTEST) == BC_SHOT_CLOSE);
    assert(bc_shot_for_event(BC_EVENT_NONE) == BC_SHOT_PLAY);
    /* Nothing asks for the play shot except the absence of an event. */
    for (int e = 0; e < BC_EVENT_COUNT; ++e) {
        if (e != BC_EVENT_NONE && e != BC_EVENT_GOAL)
            assert(bc_shot_for_event((BcEventKind)e) != BC_SHOT_PLAY);
    }
    /* Every shot has a name and a hold; a shot with no hold would cut for zero time. */
    for (int s = 0; s < BC_SHOT_COUNT; ++s) {
        assert(bc_shot_name((BcShot)s) != NULL);
        if (s != BC_SHOT_PLAY) assert(bc_hold_for_shot((BcShot)s) > 0.0f);
    }
    /* A goal outranks a card outranks a wide. */
    assert(bc_shot_priority(BC_SHOT_BEHIND_GOAL) > bc_shot_priority(BC_SHOT_REFEREE));
    assert(bc_shot_priority(BC_SHOT_REFEREE) > bc_shot_priority(BC_SHOT_GOAL_LINE));
    assert(bc_shot_priority(BC_SHOT_GOAL_LINE) > bc_shot_priority(BC_SHOT_WIDE));
}

static void test_a_goal_cuts_and_holds_then_hands_back(void)
{
    BcDirector d = fresh();
    assert(d.shot == BC_SHOT_PLAY);

    assert(bc_director_update(&d, BC_EVENT_GOAL, 0.0f, 1) == BC_SHOT_BEHIND_GOAL);
    assert(d.cuts == 1 && d.previous == BC_SHOT_PLAY);
    assert(fabsf(d.hold - 4.0f) < 1e-5f && fabsf(d.holdGiven - 4.0f) < 1e-5f);
    assert(d.sinceCut == 0.0f);

    /* Still on the shot one second in. */
    float t = 0.0f;
    while (t < 3.9f) { t += 1.0f / 60.0f; bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1); }
    assert(d.shot == BC_SHOT_BEHIND_GOAL);

    /* Held for its four seconds, then the game's camera has the picture back. */
    for (int i = 0; i < 30; ++i) bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    assert(d.shot == BC_SHOT_PLAY);
    assert(d.previous == BC_SHOT_BEHIND_GOAL);
    assert(d.cuts == 1);
}

static void test_two_events_in_a_row_do_not_pin_the_camera(void)
{
    BcDirector d = fresh();
    bc_director_update(&d, BC_EVENT_SCORE, 0.0f, 1);
    assert(d.shot == BC_SHOT_GOAL_LINE);
    /* A second score half a second later asks for the shot already on screen. */
    for (int i = 0; i < 30; ++i) bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    bc_director_update(&d, BC_EVENT_SCORE, 0.0f, 1);
    assert(d.shot == BC_SHOT_GOAL_LINE);
    assert(d.cuts == 1);
    assert(d.refused == 1);
    /* Hold has not been extended beyond the original three seconds. */
    assert(d.hold < 3.0f);
}

static void test_ordinary_cuts_observe_the_minimum_gap(void)
{
    BcDirector d = fresh();
    bc_director_update(&d, BC_EVENT_SCORE, 0.0f, 1);
    assert(d.shot == BC_SHOT_GOAL_LINE);

    /* One second into a goal-line shot, a free asks for the wide shot: lower priority
     * than what is on screen, so it is refused and the goal line keeps running. */
    for (int i = 0; i < 60; ++i) bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    bc_director_update(&d, BC_EVENT_SET_PIECE, 0.0f, 1);
    assert(d.shot == BC_SHOT_GOAL_LINE);
    assert(d.cuts == 1);
    assert(d.refused == 1);

    /* Once the cut is finished, the same event cuts normally. */
    for (int i = 0; i < 140; ++i) bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    assert(d.shot == BC_SHOT_PLAY);
    bc_director_update(&d, BC_EVENT_SET_PIECE, 0.0f, 1);
    assert(d.shot == BC_SHOT_WIDE);
    assert(d.cuts == 2);
}

static void test_the_interrupt_gap_protects_a_fresh_cut(void)
{
    /* Even a goal waits its turn: three tenths of a second after a cut the picture
     * has not been on screen long enough to be worth taking away. */
    BcDirector d = fresh();
    bc_director_update(&d, BC_EVENT_SET_PIECE, 0.0f, 1);
    for (int i = 0; i < 18; ++i) bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    bc_director_update(&d, BC_EVENT_GOAL, 0.0f, 1);
    assert(d.shot == BC_SHOT_WIDE);
    assert(d.cuts == 1 && d.refused == 1);

    /* A second later the same goal does interrupt. */
    for (int i = 0; i < 60; ++i) bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    bc_director_update(&d, BC_EVENT_GOAL, 0.0f, 1);
    assert(d.shot == BC_SHOT_BEHIND_GOAL && d.cuts == 2 && d.lastEvent == BC_EVENT_GOAL);
}

static void test_a_goal_interrupts_a_free_but_not_the_other_way(void)
{
    BcDirector d = fresh();
    bc_director_update(&d, BC_EVENT_SET_PIECE, 0.0f, 1);
    assert(d.shot == BC_SHOT_WIDE);
    /* One second in - past the interrupt gap, inside the ordinary gap. */
    for (int i = 0; i < 60; ++i) bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    bc_director_update(&d, BC_EVENT_GOAL, 0.0f, 1);
    assert(d.shot == BC_SHOT_BEHIND_GOAL);
    assert(d.cuts == 2);
    assert(d.previous == BC_SHOT_WIDE);
    assert(d.lastEvent == BC_EVENT_GOAL);

    /* And the reverse: a free does not take the picture off a goal. */
    BcDirector e = fresh();
    bc_director_update(&e, BC_EVENT_GOAL, 0.0f, 1);
    for (int i = 0; i < 60; ++i) bc_director_update(&e, BC_EVENT_NONE, 1.0f / 60.0f, 1);
    bc_director_update(&e, BC_EVENT_SET_PIECE, 0.0f, 1);
    assert(e.shot == BC_SHOT_BEHIND_GOAL);
    assert(e.cuts == 1);
    assert(e.refused == 1);
}

static void test_nothing_cuts_while_the_game_owns_the_camera(void)
{
    BcDirector d = fresh();
    for (int i = 0; i < 5; ++i) {
        bc_director_update(&d, BC_EVENT_GOAL, 0.0f, 0);
        bc_director_update(&d, BC_EVENT_NONE, 1.0f / 60.0f, 0);
    }
    assert(d.shot == BC_SHOT_PLAY);
    assert(d.cuts == 0);
    /* Refusals are not counted either: the game owned the camera, the director was
     * not asked the question. */
    assert(d.refused == 0);
    /* Once the game hands the camera back, the next event cuts. */
    bc_director_update(&d, BC_EVENT_GOAL, 0.0f, 1);
    assert(d.shot == BC_SHOT_BEHIND_GOAL && d.cuts == 1);
}

static void test_time_only_moves_forward(void)
{
    BcDirector d = fresh();
    bc_director_update(&d, BC_EVENT_GOAL, 0.0f, 1);
    float hold = d.hold;
    /* A negative dt (a clock that went backwards) is not a reason to un-hold a shot. */
    bc_director_update(&d, BC_EVENT_NONE, -5.0f, 1);
    assert(d.hold == hold);
    /* And a huge dt ends the cut rather than leaving a stale one on screen. */
    bc_director_update(&d, BC_EVENT_NONE, 100.0f, 1);
    assert(d.shot == BC_SHOT_PLAY);
    assert(d.hold == 0.0f);
}

static void test_a_long_run_keeps_its_bookkeeping(void)
{
    /* The director runs for a whole match: every cut is counted, no cut is shorter
     * than its hold, and the shot is always one of the list. */
    BcDirector d = fresh();
    unsigned eventCount = 0;
    for (int frame = 0; frame < 70 * 60; ++frame) {
        BcEventKind ev = BC_EVENT_NONE;
        if (frame % 97 == 0) {
            ev = (BcEventKind)(1 + (frame / 97) % (BC_EVENT_COUNT - 1));
            eventCount++;
        }
        BcShot before = d.shot;
        BcShot now = bc_director_update(&d, ev, 1.0f / 60.0f, 1);
        assert(now == d.shot);
        assert(now >= BC_SHOT_PLAY && now < BC_SHOT_COUNT);
        if (now != before && now != BC_SHOT_PLAY) {
            /* A new cut starts with its full hold. */
            assert(fabsf(d.hold - d.holdGiven) < 1e-4f);
            assert(d.sinceCut == 0.0f);
        }
    }
    assert(d.cuts + d.refused <= eventCount);
    assert(d.cuts > 0);
    printf("director run: %u events, %u cuts, %u refused\n", eventCount, d.cuts, d.refused);
}

int main(void)
{
    test_events_map_to_shots();
    test_a_goal_cuts_and_holds_then_hands_back();
    test_two_events_in_a_row_do_not_pin_the_camera();
    test_ordinary_cuts_observe_the_minimum_gap();
    test_the_interrupt_gap_protects_a_fresh_cut();
    test_a_goal_interrupts_a_free_but_not_the_other_way();
    test_nothing_cuts_while_the_game_owns_the_camera();
    test_time_only_moves_forward();
    test_a_long_run_keeps_its_bookkeeping();
    puts("Broadcast director tests passed.");
    return 0;
}
