/* frame_governor_tests.c - #828 governor policy + ladder tests. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../frame_governor.h"

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; \
    printf("  FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Feed `secs` of frames at `ms` per frame, counting step changes and the
 * minimum gap (seconds) between consecutive changes. */
static void run_stream(FrameGovernor *g, float ms, double secs, double *t,
                       int *changes, double *min_gap)
{
    long n = (long)(secs * 1000.0 / ms);
    for (long i = 0; i < n; i++) {
        double before = g->step;
        if (fg_tick(g, ms, *t)) {
            (*changes)++;
            if (g->last_change_t > 0.0) {
                /* gap since previous change: last_change_t just moved; use log */
            }
            (void)before;
        }
        /* gap audit from the log ring */
        if (g->log_count >= 2) {
            int cur = (g->log_count - 1) % FG_LOG_CAP;
            int prv = (g->log_count - 2) % FG_LOG_CAP;
            double gap = g->log[cur].t - g->log[prv].t;
            if (gap < *min_gap) *min_gap = gap;
        }
        *t += ms / 1000.0;
    }
}

int main(void)
{
    /* 1. steady in-band scene: zero changes (anti-oscillation) */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE);
        double t = 0, mg = 1e9; int ch = 0;
        run_stream(&g, 30.0f, 300.0, &t, &ch, &mg);
        printf("steady 30ms/5min: %d changes (want 0)\n", ch);
        CHECK(ch == 0, "steady scene changed tier %d times", ch);
        CHECK(g.step == FG_STEP_BASE, "steady scene left base step %d", g.step);
    }

    /* 2. slow steady scene: steps down to the floor, >= 10 s between changes */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE);
        double t = 0, mg = 1e9; int ch = 0;
        run_stream(&g, 50.0f, 600.0, &t, &ch, &mg);
        printf("slow 50ms/10min: %d changes, min gap %.1fs, step %d\n", ch, mg, g.step);
        CHECK(g.step == FG_STEP_RENDER_SCALE, "overload did not reach floor (step %d)", g.step);
        CHECK(mg >= FG_COOLDOWN_S - 0.01, "min gap %.2fs violates the 10s cooldown", mg);
        CHECK(ch <= 60, "too many changes (%d) in 10 min", ch);
    }

    /* 3. recovery: back up to base once there is headroom */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE);
        double t = 0, mg = 1e9; int ch = 0;
        run_stream(&g, 50.0f, 300.0, &t, &ch, &mg);   /* down to floor */
        CHECK(g.step == FG_STEP_RENDER_SCALE, "setup: expected floor, got %d", g.step);
        run_stream(&g, 10.0f, 300.0, &t, &ch, &mg);   /* now fast */
        printf("recovery 10ms/5min: step %d (want 0), total changes %d\n", g.step, ch);
        CHECK(g.step == FG_STEP_BASE, "fast scene did not recover (step %d)", g.step);
        CHECK(mg >= FG_COOLDOWN_S - 0.01, "recovery gaps %.2fs violate cooldown", mg);
    }

    /* 4. hysteresis: once settled over the floor, a 32ms scene never moves */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE);
        double t = 0, mg = 1e9; int ch = 0;
        run_stream(&g, 34.0f, 120.0, &t, &ch, &mg);   /* over floor: settle at floor */
        CHECK(g.step == FG_STEP_RENDER_SCALE, "34ms did not reach floor (step %d)", g.step);
        int chBefore = ch;
        run_stream(&g, 32.0f, 600.0, &t, &ch, &mg);   /* inside band */
        printf("hysteresis: step %d, %d extra changes in 10min at 32ms (want 0)\n",
               g.step, ch - chBefore);
        CHECK(ch == chBefore, "band stream changed tier %d times", ch - chBefore);
        CHECK(g.step == FG_STEP_RENDER_SCALE, "band stream moved step to %d", g.step);
    }

    /* 5. off switch */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE); fg_set_enabled(&g, 0);
        double t = 0, mg = 1e9; int ch = 0;
        run_stream(&g, 60.0f, 300.0, &t, &ch, &mg);
        CHECK(ch == 0 && g.step == FG_STEP_BASE, "disabled governor moved (%d, step %d)", ch, g.step);
    }

    /* 6. manual pin */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE); fg_pin(&g, FG_STEP_CROWD_LOD);
        double t = 0, mg = 1e9; int ch = 0;
        run_stream(&g, 60.0f, 300.0, &t, &ch, &mg);
        CHECK(ch == 0 && g.step == FG_STEP_CROWD_LOD, "pinned governor moved (%d, step %d)", ch, g.step);
    }

    /* 7. change log records everything */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE);
        double t = 0, mg = 1e9; int ch = 0;
        run_stream(&g, 50.0f, 300.0, &t, &ch, &mg);
        CHECK(g.log_count == ch, "log_count %d != changes %d", g.log_count, ch);
        CHECK(g.log_count > 0 && g.log[(g.log_count - 1) % FG_LOG_CAP].reason != NULL,
              "change log missing entries");
    }

    /* 8. pseudo-random churn: the 10 s cooldown holds regardless of stream */
    {
        FrameGovernor g; fg_init(&g, FG_STEP_RENDER_SCALE);
        double t = 0, mg = 1e9; unsigned seed = 12345;
        long n = 300 * 60;   /* 5 min at ~60fps */
        for (long i = 0; i < n; i++) {
            seed = seed * 1103515245u + 12345u;
            float ms = 18.0f + (float)((seed >> 16) & 255) * 0.12f;  /* 18..48ms */
            if (fg_tick(&g, ms, t) && g.log_count >= 2) {
                int cur = (g.log_count - 1) % FG_LOG_CAP;
                int prv = (g.log_count - 2) % FG_LOG_CAP;
                double gap = g.log[cur].t - g.log[prv].t;
                if (gap < mg) mg = gap;
            }
            t += ms / 1000.0;
        }
        printf("churn 5min: %d changes, min gap %.1fs\n", g.log_count, mg);
        CHECK(g.log_count == 0 || mg >= FG_COOLDOWN_S - 0.01,
              "churn min gap %.2fs violates cooldown", mg);
    }

    /* 9. ladder application is a pure overlay */
    {
        GaaRenderConfig base = gaa_render_config_for_tier(GAA_RENDER_TIER_BROADCAST);
        GaaRenderConfig out;
        gaa_governor_config_for_step(&base, FG_STEP_BLOB_SHADOWS, &out);
        CHECK(out.shadow_mode == 0 && out.dynamic_player_shadows == 0,
              "blob step did not disable mapped shadows");
        CHECK(base.shadow_mode == 2 && base.dynamic_player_shadows == 1,
              "base config was modified");
        gaa_governor_config_for_step(&base, FG_STEP_POST_OFF, &out);
        CHECK(out.bloom == 0 && out.ssao == 0 && out.fxaa == 0, "post-off step kept effects");
        CHECK(out.player_shadow_res == 2048, "shadow-res step wrong (%d)", out.player_shadow_res);
        gaa_governor_config_for_step(&base, FG_STEP_RENDER_SCALE, &out);
        CHECK(out.render_scale < base.render_scale && out.render_scale >= 0.6f,
              "render-scale step wrong (%.2f)", out.render_scale);
        gaa_governor_config_for_step(&base, FG_STEP_SKIN, &out);
        CHECK(out.bloom == base.bloom, "skin step must not touch config");
    }

    if (fails) { printf("Frame governor tests FAILED (%d checks)\n", fails); return 1; }
    printf("Frame governor tests passed.\n");
    return 0;
}
