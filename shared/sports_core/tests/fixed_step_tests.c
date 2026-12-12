#include "sports_sim_adapter.h"
#include "fixed_step_schedule.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int count_steps(int schedule)
{
    static float frames[SPORTS_SCHED_MAX_FRAMES];
    float acc = 0.0f;
    int n, i, ticks = 0;
    n = sports_frame_schedule(schedule, SPORTS_CONFORMANCE_TICKS, frames, SPORTS_SCHED_MAX_FRAMES);
    assert(n > 0);
    for (i = 0; i < n; i++) {
        SportsStepReport rep;
        int steps = sports_sim_frame(&acc, frames[i], 0, &rep);
        assert(rep.dropped_steps == 0);
        assert(steps == rep.steps);
        assert(steps >= 0 && steps <= SPORTS_MAX_CATCHUP_STEPS);
        ticks += steps;
    }
    assert(acc >= 0.0f && acc < SPORTS_FIXED_DT);
    return ticks;
}

static void test_schedules_cover_the_same_ticks(void)
{
    int id, reference = -1;
    for (id = 0; id < SPORTS_SCHED_COUNT; id++) {
        int ticks = count_steps(id);
        printf("fixed-step schedule %-9s ticks=%d dropped=0\n",
               sports_frame_schedule_name(id), ticks);
        if (reference < 0) reference = ticks;
        assert(ticks == reference);
        assert(ticks == SPORTS_CONFORMANCE_TICKS);
    }
}

static void test_overload_pause_and_bad_deltas(void)
{
    float acc = 0.0f;
    SportsStepReport rep;
    char line[192];
    int steps;

    steps = sports_sim_frame(&acc, 0.5f, 0, &rep);
    assert(steps == SPORTS_MAX_CATCHUP_STEPS);
    assert(rep.dropped_steps > 20);
    assert(rep.dropped_seconds > 0.3f);
    assert(acc >= 0.0f && acc < SPORTS_FIXED_DT);
    assert(sports_sim_overload_line(&rep, line, sizeof line) > 0);
    assert(strstr(line, "dropped") != NULL);
    printf("fixed-step overload: %s\n", line);

    /* The stall is gone. The next frame is one tick, not another catch-up. */
    steps = sports_sim_frame(&acc, SPORTS_FIXED_DT, 0, &rep);
    assert(steps == 1);
    assert(rep.dropped_steps == 0);
    assert(sports_sim_overload_line(&rep, line, sizeof line) == 0);

    acc = 0.01f;
    steps = sports_sim_frame(&acc, 0.5f, 1, &rep);
    assert(steps == 0);
    assert(rep.paused == 1);
    assert(rep.dropped_steps == 0);
    assert(acc == 0.01f);
    steps = sports_sim_frame(&acc, SPORTS_FIXED_DT, 0, &rep);
    assert(steps == 1);
    assert(rep.dropped_steps == 0);
    assert(acc < SPORTS_FIXED_DT);

    acc = 0.004f;
    assert(sports_sim_frame(&acc, 0.0f, 0, &rep) == 0 && acc == 0.004f);
    assert(sports_sim_frame(&acc, -0.2f, 0, &rep) == 0 && acc == 0.004f);
    assert(sports_sim_frame(&acc, NAN, 0, &rep) == 0 && acc == 0.004f);
    assert(sports_sim_frame(&acc, INFINITY, 0, &rep) == 0 && acc == 0.004f);
    acc = NAN;
    assert(sports_sim_frame(&acc, SPORTS_FIXED_DT, 0, &rep) == 0);
    assert(acc == 0.0f);
    assert(sports_sim_frame(NULL, 0.5f, 0, &rep) == 0);
}

int main(void)
{
    assert(SPORTS_FIXED_HZ == 60);
    assert(SPORTS_FIXED_DT == (1.0f / 60.0f));
    assert(SPORTS_MAX_CATCHUP_STEPS == 4);
    test_overload_pause_and_bad_deltas();
    test_schedules_cover_the_same_ticks();
    puts("fixed-step policy tests passed.");
    return 0;
}
