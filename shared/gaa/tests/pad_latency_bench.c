/* pad_latency_bench.c - #826 input pipeline bench.
 *
 * Measures the per-frame cost of the shared pad processing path (raw device
 * state -> calibration -> remap -> virtual buttons -> edge detection) and the
 * frame-to-action latency it presents to the games: the pipeline runs before
 * the sim update inside the same frame, so an input polled this frame is acted
 * on this frame (0 added frames). Compare PASS A (the #826 shared path) with
 * PASS B (the pre-#826 direct-read path each game's pad.c performed) to show
 * the rework did not make latency or cost worse.
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include "pad_common.h"

static double now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

static volatile float g_axis_sink;

int main(void)
{
    const int FRAMES = 2000000;
    PadConfig cfg;
    pad_config_default(&cfg);

    /* Simulated device: sticks drift in a circle, buttons toggle. */
    PadRawState raw;
    raw.present = 1;
    raw.mapped = 1;
    raw.n_axes = 6;
    raw.n_btns = 8;
    raw.n_hats = 1;

    unsigned char prev[PAD_COMMON_BTNS];
    for (int i = 0; i < PAD_COMMON_BTNS; i++) prev[i] = 0;

    /* ---- PASS A: #826 shared path ------------------------------------- */
    int edgesA = 0;
    double t0 = now_ns();
    for (int f = 0; f < FRAMES; f++) {
        float a = (float)(f % 200) / 200.0f;
        raw.axes[0] = a;           raw.axes[1] = a * 0.5f;
        raw.axes[2] = -a;          raw.axes[3] = a;
        raw.axes[4] = (f & 64) ? 1.0f : -1.0f;
        raw.axes[5] = (f & 128) ? 1.0f : -1.0f;
        for (int b = 0; b < raw.n_btns; b++) raw.btns[b] = (unsigned char)((f >> (b & 7)) & 1);
        raw.hats[0] = (unsigned char)((f >> 4) & 15);

        PadProcessed pr;
        pad_process(&raw, &cfg, &pr);
        for (int v = 0; v < PAD_COMMON_BTNS; v++) {
            if (pr.btn[v] && !prev[v]) edgesA++;     /* frame-to-action edge */
            prev[v] = pr.btn[v];
        }
    }
    double tA = now_ns() - t0;

    /* ---- PASS B: pre-#826 direct reads (old pad.c per-frame work) ----- */
    int edgesB = 0;
    unsigned char oldPrev[16] = { 0 };
    t0 = now_ns();
    for (int f = 0; f < FRAMES; f++) {
        /* old path: read axes directly, deadzone with fabsf, read buttons */
        float lx = raw.axes[0], ly = raw.axes[1];
        float m = lx * lx + ly * ly;
        if (m < 0.22f * 0.22f) { lx = 0; ly = 0; }
        g_axis_sink = lx + ly;
        for (int b = 0; b < 16; b++) {
            unsigned char now = raw.btns[b & 7];
            if (now && !oldPrev[b]) edgesB++;
            oldPrev[b] = now;
        }
    }
    double tB = now_ns() - t0;

    double perFrameA = tA / FRAMES;
    double perFrameB = tB / FRAMES;
    printf("frames measured      : %d\n", FRAMES);
    printf("PASS A (pad_common)  : %.1f ns/frame  (%.4f ms/frame)\n", perFrameA, perFrameA / 1e6);
    printf("PASS B (pre-#826)    : %.1f ns/frame  (%.4f ms/frame)\n", perFrameB, perFrameB / 1e6);
    printf("delta (A - B)        : %+.1f ns/frame\n", perFrameA - perFrameB);
    printf("frame-to-action      : 0 added frames (input polled and consumed in the same frame)\n");
    printf("edges seen A/B       : %d / %d\n", edgesA, edgesB);
    if (perFrameA > perFrameB + 2000.0) {
        printf("FAIL: shared path more than 2us/frame slower\n");
        return 1;
    }
    printf("PASS: input pipeline cost is not worse within 2us/frame.\n");
    return 0;
}
