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
        {   /* a loose ankle: the toe points back behind him, never into the grass, and never jumps */
            float was = 0.0f, most = 0.0f, step = 0.0f;
            for (i = 1; i <= n; i++) {
                float phase = (float)i / (float)n;
                ArenaGaitFoot f = arena_gait_foot(&g, phase);
                float hip = arena_gait_hip(&g, phase), dist = sqrtf((hip - f.up) * (hip - f.up) + f.along * f.along);
                float shin = acosf(fminf(dist, 1.0f)) - atan2f(f.along, hip - f.up);        /* two even bones */
                float room = (0.085f + f.up * leg) / 0.20f, pitch = arena_gait_loose_pitch(&g, phase, shin, room);
                CHECK(pitch >= f.pitch - 1e-5f, "%.2f m/s: a loose ankle lifts the toe at %.3f", speed, phase);
                if (f.down) CHECK(fabsf(pitch - f.pitch) < 1e-5f, "%.2f m/s: a loose ankle moves a planted foot", speed);
                if (pitch > f.pitch + 0.01f) CHECK(sinf(fminf(pitch, 1.5708f)) <= room + 1e-3f, "%.2f m/s: toe in the grass at %.3f", speed, phase);
                if (!f.down && pitch - shin > most) most = pitch - shin;
                if (fabsf(pitch - f.pitch - was) > step) step = fabsf(pitch - f.pitch - was);      /* what it adds */
                was = pitch - f.pitch;
            }
            CHECK(step < 0.02f, "%.2f m/s: the loose foot jumps %.3f", speed, step);
            if (speed >= 3.0f) CHECK(most > 0.35f, "%.2f m/s: the trailing foot stays square to the shin (%.2f)", speed, most);
        }
        last_cadence = g.cadence;
        last_lift = lift;
    }
    if (fails) return 1;
    printf("run_gait_tests: all ok, 1 to 9 m/s\n");
    return 0;
}
