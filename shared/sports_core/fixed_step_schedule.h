#ifndef SHARED_FIXED_STEP_SCHEDULE_H
#define SHARED_FIXED_STEP_SCHEDULE_H

#include "sports_contracts.h"

/*
 * Frame-delta schedules for the #822 render-rate checks.
 * Each schedule covers exactly `ticks` steps of SPORTS_FIXED_DT and stays
 * inside SPORTS_MAX_CATCHUP_STEPS, so sports_sim_frame drops nothing.
 * 120 Hz is the longest: two frames per tick.
 */

#define SPORTS_CONFORMANCE_TICKS (60 * SPORTS_FIXED_HZ)
#define SPORTS_SCHED_MAX_FRAMES (SPORTS_CONFORMANCE_TICKS * 2)

enum {
    SPORTS_SCHED_30 = 0,
    SPORTS_SCHED_60,
    SPORTS_SCHED_120,
    SPORTS_SCHED_UNCAPPED,
    SPORTS_SCHED_JITTER,
    SPORTS_SCHED_COUNT
};

static int sports_sched_push(float *out, int n, int cap, int tick_multiple)
{
    int i;
    float dt = 0.0f;
    if (!out || tick_multiple <= 0 || tick_multiple > SPORTS_MAX_CATCHUP_STEPS || n >= cap)
        return -1;
    for (i = 0; i < tick_multiple; i++) dt += SPORTS_FIXED_DT;
    out[n] = dt;
    return n + 1;
}

static int sports_frame_schedule(int id, int ticks, float *out, int cap)
{
    int n = 0;
    int i;
    if (!out || ticks <= 0 || cap <= 0) return -1;

    if (id == SPORTS_SCHED_60) {
        for (i = 0; i < ticks; i++) {
            n = sports_sched_push(out, n, cap, 1);
            if (n < 0) return -1;
        }
        return n;
    }
    if (id == SPORTS_SCHED_30) {
        if (ticks % 2) return -1;
        for (i = 0; i < ticks; i += 2) {
            n = sports_sched_push(out, n, cap, 2);
            if (n < 0) return -1;
        }
        return n;
    }
    if (id == SPORTS_SCHED_120) {
        for (i = 0; i < ticks; i++) {
            if (n + 2 > cap) return -1;
            out[n++] = SPORTS_FIXED_DT * 0.5f;
            out[n++] = SPORTS_FIXED_DT * 0.5f;
        }
        return n;
    }
    if (id == SPORTS_SCHED_UNCAPPED) {
        /* No 1/30 or 0.1 s pre-clamp. Includes a 4-tick frame (the cap). */
        static const int pattern[] = { 4, 1, 2, 3, 2, 1, 3 };
        const int plen = (int)(sizeof pattern / sizeof pattern[0]);
        const int sum = 16;
        int cycle, k;
        if (ticks % sum) return -1;
        for (cycle = 0; cycle < ticks / sum; cycle++) {
            for (k = 0; k < plen; k++) {
                n = sports_sched_push(out, n, cap, pattern[k]);
                if (n < 0) return -1;
            }
        }
        return n;
    }
    if (id == SPORTS_SCHED_JITTER) {
        /* Pairs sum to 2 ticks. The positive half steps once and leaves the
         * jitter as the remainder; the negative half brings the accumulator
         * back onto a tick boundary. */
        static const float jitter[] = { 0.001f, 0.0005f, 0.0015f, 0.0008f };
        const int jlen = (int)(sizeof jitter / sizeof jitter[0]);
        if (ticks % 2) return -1;
        for (i = 0; i < ticks / 2; i++) {
            float j = jitter[i % jlen];
            if (n + 2 > cap) return -1;
            out[n++] = SPORTS_FIXED_DT + j;
            out[n++] = SPORTS_FIXED_DT - j;
        }
        return n;
    }
    return -1;
}

static const char *sports_frame_schedule_name(int id)
{
    switch (id) {
    case SPORTS_SCHED_30: return "30fps";
    case SPORTS_SCHED_60: return "60fps";
    case SPORTS_SCHED_120: return "120fps";
    case SPORTS_SCHED_UNCAPPED: return "uncapped";
    case SPORTS_SCHED_JITTER: return "jitter";
    default: return "unknown";
    }
}

#endif
