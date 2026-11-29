#include "release_visual.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
int main(void)
{
    GAReleaseVisual state = {0};
    const float ball[3] = {10, 1, 5}, hand[3] = {10.5f, 1.1f, 5}; float out[3], far[3] = {99, 1, 5};
    assert(ga_visual_start(&state, ball, hand, .15f, 1.5f));
    ga_visual_position(&state, ball, .05f, 1, out);
    assert(fabsf(out[0]-hand[0]) < 1e-5f && ball[0] == 10); /* never alters simulation */
    ga_visual_position(&state, ball, .05f, 1, out);
    assert(out[0] > ball[0] && out[0] < hand[0]);
    ga_visual_position(&state, ball, .2f, 1, out);
    ga_visual_position(&state, ball, 0, 1, out); assert(out[0] == ball[0]);
    assert(ga_visual_start(&state, ball, hand, .15f, 1.5f));
    ga_visual_position(&state, ball, .05f, 0, out); assert(out[0] == ball[0] && !state.remaining);
    assert(!ga_visual_start(&state, ball, far, .15f, 1.5f));
    assert(!ga_visual_start(&state, ball, hand, 0, 1.5f));
    /* Post-callback ball simulation may have advanced before the first draw. */
    {
        float moved[3] = {10.4f, 1.2f, 5}, later[3] = {10.6f, 1.2f, 5}, bad[3] = {NAN, 0, 0};
        assert(ga_visual_start_pending(&state, hand, .15f, 1.5f));
        ga_visual_position(&state, moved, .05f, 1, out);
        assert(fabsf(out[0]-hand[0]) < 1e-5f && fabsf(out[1]-hand[1]) < 1e-5f);
        assert(moved[0] == 10.4f && !state.pending);
        ga_visual_position(&state, later, .05f, 1, out);
        assert(out[0] > moved[0] && out[0] < later[0] + .1f);
        ga_visual_position(&state, later, .1f, 1, out);
        ga_visual_position(&state, later, 0, 1, out); assert(out[0] == later[0]);
        assert(ga_visual_start_pending(&state, hand, .15f, .1f));
        ga_visual_position(&state, moved, .05f, 1, out); assert(out[0] == moved[0] && !state.remaining);
        assert(ga_visual_start_pending(&state, hand, .15f, 1.5f));
        ga_visual_position(&state, moved, .05f, 0, out); assert(out[0] == moved[0] && !state.pending);
        assert(!ga_visual_start_pending(&state, bad, .15f, 1.5f));
        assert(!ga_visual_start_pending(&state, hand, 0, 1.5f));
        assert(ga_visual_start_fresh(&state, hand, 1, .12f, .12f, .15f, 1.5f));
        assert(!ga_visual_start_fresh(&state, hand, 0, .01f, .12f, .15f, 1.5f) && !state.pending);
        assert(!ga_visual_start_fresh(&state, hand, 1, .121f, .12f, .15f, 1.5f));
        assert(!ga_visual_start_fresh(&state, hand, 1, -.01f, .12f, .15f, 1.5f));
        assert(!ga_visual_start_fresh(&state, hand, 1, NAN, .12f, .15f, 1.5f));
    }
    /* Compare fade at the same elapsed time at 30/60/120 updates per second. */
    {
        const int rates[] = {30, 60, 120};
        const float simulated[3] = {10.4f, 1.2f, 5};
        float sampled[3];
        for (int r = 0; r < 3; ++r) {
            int fps = rates[r];
            assert(ga_visual_start_fresh(&state, hand, 1, .01f, .12f, .15f, 1.5f));
            for (int frame = 0; frame <= fps / 10; ++frame)
                ga_visual_position(&state, simulated, 1.f / fps, 1, out);
            sampled[r] = out[0];
            for (int frame = 0; frame < fps / 5; ++frame)
                ga_visual_position(&state, simulated, 1.f / fps, 1, out);
            assert(!state.pending && state.remaining == 0 && fabsf(out[0]-simulated[0]) < 1e-5f);
        }
        assert(fabsf(sampled[0] - sampled[1]) < 1e-5f && fabsf(sampled[1] - sampled[2]) < 1e-5f);
    }
    puts("release visual tests passed"); return 0;
}
