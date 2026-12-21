/* Regression test for the observer's production-kernel replay.
 *
 * Include the diagnostic translation unit so the test exercises the exact
 * observer and its static probe state, rather than a copied implementation.
 * The linker wraps gaa_clearance_push with a deterministic sentinel: the old
 * duplicated-libm observer never calls it and therefore fails this test on
 * every host, even where libm and the portable kernel happen to agree.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gaa_kernel.h"

#define main gaelic_ai_trace_program_main
#include "gaelic_ai_trace.c"
#undef main

static int wrapper_calls;
static int wrapper_result;
static float wrapper_x, wrapper_z;

int __wrap_gaa_clearance_push(const GaaSportProfile *profile,
                              float cx, float cz, float px, float pz, float radius,
                              float *out_x, float *out_z)
{
    (void)profile; (void)cx; (void)cz; (void)px; (void)pz; (void)radius;
    ++wrapper_calls;
    *out_x = wrapper_x;
    *out_z = wrapper_z;
    return wrapper_result;
}

static int run_case(int actual_pushed, float actual_x, float actual_z,
                    int expected_replay)
{
    GameState game = {0};
    char line[4096];
    char *last, *end;
    long replay;
    probe_mode = AI_ML_MODE_HYBRID;
    probe_seed = 27579u;
    probe_tick = 1483;
    wrapper_calls = 0;
    clearance_log = tmpfile();
    if (!clearance_log) {
        perror("tmpfile");
        return 2;
    }
    ga_ai_clearance_observe(&game, 0, 9, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f,
                            actual_pushed, actual_x, actual_z);
    rewind(clearance_log);
    if (!fgets(line, sizeof line, clearance_log)) {
        fputs("missing clearance regression row\n", stderr);
        fclose(clearance_log);
        return 2;
    }
    fclose(clearance_log);
    last = strrchr(line, ',');
    if (!last) {
        fputs("malformed clearance regression row\n", stderr);
        return 2;
    }
    replay = strtol(last + 1, &end, 10);
    if (end == last + 1 || (*end != '\n' && *end != '\r' && *end != '\0')) {
        fputs("invalid clearance replay flag\n", stderr);
        return 2;
    }
    if (wrapper_calls != 1 || replay != expected_replay) {
        fprintf(stderr, "kernel replay regression: calls=%d replay=%ld expected=%d\n",
                wrapper_calls, replay, expected_replay);
        return 1;
    }
    return 0;
}

int main(void)
{
    int result;
    /* Matching pushed flag and coordinates must replay through the kernel. */
    wrapper_result = 1; wrapper_x = 111.0f; wrapper_z = 222.0f;
    result = run_case(1, 111.0f, 222.0f, 1);
    if (result) return result;
    /* A pushed-flag mismatch must remain visible, not be hard-coded to pass. */
    wrapper_result = 0; wrapper_x = 111.0f; wrapper_z = 222.0f;
    result = run_case(1, 111.0f, 222.0f, 0);
    if (result) return result;
    /* Coordinate mismatches must remain visible as well. */
    wrapper_result = 1; wrapper_x = 111.0f; wrapper_z = 222.0f;
    return run_case(1, 112.0f, 222.0f, 0);
}
