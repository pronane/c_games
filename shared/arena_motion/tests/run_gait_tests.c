/* run_gait_tests.c - the running gait holds together at every speed a field sport uses. */
#include "../run_gait.h"

#include <stdio.h>

static int fails;
#define CHECK(ok, ...) do { if (!(ok)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    const float leg = 0.863f;
    float speed, last_cadence = 0.0f, last_lift = 0.0f;
    for (speed = 1.0f; speed <= 9.01f; speed += 0.25f) {
        ArenaGaitParams g = arena_gait_params(speed, leg);
        const int n = 2000;
        float slip = 0.0f, reach = 0.0f, lift = 0.0f, spread = 0.0f, jump = 0.0f;
        int i, both = 0, none = 0;
        ArenaGaitFoot last = arena_gait_foot(&g, (float)(n - 1) / (float)n);
        for (i = 0; i < n; i++) {
            float phase = (float)i / (float)n, dt = 1.0f / ((float)n * g.cadence);
            ArenaGaitFoot l = arena_gait_foot(&g, phase), r = arena_gait_foot(&g, phase + 0.5f);
            float hip = arena_gait_hip(&g, phase);
            float dist = sqrtf((hip - l.up) * (hip - l.up) + l.along * l.along);
            if (l.down && last.down) {      /* a planted foot must track the ground */
                float v = (l.along - last.along) * leg / dt + speed;
                if (fabsf(v) > slip) slip = fabsf(v);
            }
            if (fabsf(l.along - last.along) + fabsf(l.up - last.up) > jump) jump = fabsf(l.along - last.along) + fabsf(l.up - last.up);
            if (dist > reach) reach = dist;
            if (l.up > lift) lift = l.up;
            if (fabsf(l.along - r.along) > spread) spread = fabsf(l.along - r.along);
            both += l.down && r.down;
            none += !l.down && !r.down;
            CHECK(l.up >= 0.0f, "%.2f m/s: foot under the ground at phase %.3f", speed, phase);
            last = l;
        }
        CHECK(slip < 0.03f, "%.2f m/s: planted foot slides at %.3f m/s", speed, slip);
        CHECK(reach < 1.0f, "%.2f m/s: ankle %.3f leg lengths from the hip", speed, reach);
        CHECK(jump < 0.02f, "%.2f m/s: foot jumps %.3f leg lengths in one step of %d", speed, jump, n);
        CHECK(spread < 1.30f, "%.2f m/s: feet %.2f leg lengths apart is a lunge", speed, spread);
        CHECK(g.cadence > last_cadence, "%.2f m/s: step rate must rise with speed", speed);
        CHECK(lift >= last_lift - 0.001f, "%.2f m/s: heel recovery must not fall with speed", speed);
        if (speed <= 1.5f) CHECK(none == 0, "%.2f m/s: walking has no flight phase", speed);
        if (speed >= 3.0f) CHECK(both == 0 && none > n / 10, "%.2f m/s: running needs a flight phase", speed);
        last_cadence = g.cadence;
        last_lift = lift;
    }
    if (fails) return 1;
    printf("run_gait_tests: all ok, 1 to 9 m/s\n");
    return 0;
}
