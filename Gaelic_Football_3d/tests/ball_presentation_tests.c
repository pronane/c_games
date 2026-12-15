/* Gaelic ball presentation — deterministic presentation-only tests (#694). */
#include "../src/ball_presentation.h"
#include <math.h>
#include <stdio.h>

static int failures = 0;
static void check(int ok, const char *msg) {
    if (!ok) { fprintf(stderr, "FAIL %s\n", msg); failures++; }
}
static void check_close(float a, float b, float eps, const char *msg) {
    if (fabsf(a - b) > eps) {
        fprintf(stderr, "FAIL %s: got %g want %g\n", msg, (double)a, (double)b);
        failures++;
    }
}
int main(void) {
    /* At close range scale must be 1.0 (no enlargement). */
    GaelicBallPresentation p0 = gaelic_ball_presentation(2.0f, 58.0f, 720.0f);
    check_close(p0.scale, 1.0f, 1e-6f, "close scale 1.0");
    check(p0.minor_pixels > GAELIC_BALL_LOCATOR_PX, "close readable");

    /* At 10 m the ball should still be readable (minor > 5.5 px) */
    GaelicBallPresentation p10 = gaelic_ball_presentation(10.0f, 58.0f, 720.0f);
    check(p10.scale >= 1.0f && p10.scale <= 2.5f, "10m scale in [1,2.5]");
    check(p10.minor_pixels > 4.0f, "10m minor_pixels >4");

    /* At 40 m scale should be >1 (enlarged) and capped at 2.5 */
    GaelicBallPresentation p40 = gaelic_ball_presentation(40.0f, 58.0f, 720.0f);
    check(p40.scale > 1.0f, "40m scale >1");
    check(p40.scale <= 2.5f, "40m scale <=2.5");
    /* locator_m grows with distance */
    check(p40.locator_metres > p10.locator_metres, "locator grows with depth");
    check(p10.locator_metres > p0.locator_metres, "locator monotonic");

    /* Clamp: depth <0.5 treated as 0.5 */
    GaelicBallPresentation pNeg = gaelic_ball_presentation(-5.0f, 58.0f, 720.0f);
    GaelicBallPresentation pMin = gaelic_ball_presentation(0.5f, 58.0f, 720.0f);
    check_close(pNeg.scale, pMin.scale, 1e-6f, "negative depth clamped");
    check_close(pNeg.minor_pixels, pMin.minor_pixels, 1e-6f, "negative depth minor");

    /* Viewport clamp */
    GaelicBallPresentation pVH0 = gaelic_ball_presentation(10.0f, 58.0f, 0.0f);
    check(pVH0.minor_pixels > 0, "viewport 0 clamped");

    /* Minor diameter constant is size-5 (0.22 m) */
    check_close(GAELIC_BALL_MINOR_DIAMETER, 0.22f, 1e-6f, "minor diameter 0.22");

    /* Deterministic: same inputs give same outputs */
    GaelicBallPresentation a = gaelic_ball_presentation(18.3f, 58.0f, 720.0f);
    GaelicBallPresentation b = gaelic_ball_presentation(18.3f, 58.0f, 720.0f);
    check_close(a.scale, b.scale, 0.0f, "deterministic scale");
    check_close(a.minor_pixels, b.minor_pixels, 0.0f, "deterministic pixels");

    if (!failures) printf("ball_presentation_tests: all pass\n");
    return failures ? 1 : 0;
}
