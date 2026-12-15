/* frame_governor.c - #828 rolling frame-time governor (presentation only). */
#include "frame_governor.h"
#include <stdlib.h>
#include <string.h>

static int cmpf(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

float fg_p95(const FrameGovernor *g)
{
    if (g->window_fill <= 0) return 0.0f;
    float tmp[FG_WINDOW];
    memcpy(tmp, g->window_ms, (size_t)g->window_fill * sizeof(float));
    qsort(tmp, (size_t)g->window_fill, sizeof(float), cmpf);
    int idx = (int)((float)(g->window_fill - 1) * 0.95f + 0.5f);
    return tmp[idx];
}

const char *fg_step_name(int step)
{
    switch (step) {
    case FG_STEP_BASE: return "base";
    case FG_STEP_SHADOW_RES: return "shadow-res";
    case FG_STEP_BLOB_SHADOWS: return "blob-shadows";
    case FG_STEP_CROWD_LOD: return "crowd-lod";
    case FG_STEP_SKIN: return "skin";
    case FG_STEP_POST_OFF: return "post-off";
    case FG_STEP_RENDER_SCALE: return "render-scale";
    default: return "?";
    }
}

void fg_init(FrameGovernor *g, int max_step)
{
    memset(g, 0, sizeof *g);
    g->enabled = 1;
    g->max_step = max_step < 0 ? 0 : (max_step > FG_STEP_COUNT - 1 ? FG_STEP_COUNT - 1 : max_step);
    g->step = FG_STEP_BASE;
}

void fg_set_enabled(FrameGovernor *g, int on) { g->enabled = on ? 1 : 0; }

void fg_pin(FrameGovernor *g, int step)
{
    if (step < 0) { g->pinned = 0; return; }
    g->pinned = 1;
    g->pin_step = step > g->max_step ? g->max_step : step;
    g->step = g->pin_step;
}

static void record(FrameGovernor *g, double now, int from, int to, const char *why)
{
    FgChange *c = &g->log[g->log_count % FG_LOG_CAP];
    c->t = now; c->from = from; c->to = to; c->reason = why;
    g->log_count++;
    g->step = to;
    g->last_change_t = now;
    g->above_s = g->below_s = 0.0;
}

int fg_tick(FrameGovernor *g, float frame_ms, double now_s)
{
    double dt = (double)frame_ms / 1000.0;
    if (dt <= 0.0 || dt > 1.0) dt = 1.0 / 60.0;

    g->window_ms[g->window_pos] = frame_ms;
    g->window_pos = (g->window_pos + 1) % FG_WINDOW;
    if (g->window_fill < FG_WINDOW) g->window_fill++;
    if (g->ema_ms <= 0.0f) g->ema_ms = frame_ms;
    else g->ema_ms += (frame_ms - g->ema_ms) * 0.05f;

    if (!g->enabled || g->pinned) return 0;
    if (g->window_fill < FG_WINDOW / 4) return 0;          /* warm up */
    if (g->last_change_t > 0.0 && now_s - g->last_change_t < FG_COOLDOWN_S) return 0;

    float p95 = fg_p95(g);
    if (p95 > FG_FLOOR_MS) {
        g->above_s += dt; g->below_s = 0.0;
        if (g->above_s >= FG_DOWN_SUSTAIN_S && g->step < g->max_step) {
            record(g, now_s, g->step, g->step + 1, "p95 over floor");
            return 1;
        }
    } else if (p95 < FG_UP_MS) {
        g->below_s += dt; g->above_s = 0.0;
        if (g->below_s >= FG_UP_SUSTAIN_S && g->step > FG_STEP_BASE) {
            record(g, now_s, g->step, g->step - 1, "p95 with headroom");
            return 1;
        }
    } else {
        /* inside the hysteresis band: never move */
        g->above_s = 0.0; g->below_s = 0.0;
    }
    return 0;
}

/* ---- ladder application: cumulative overlay from the base config --------- */
void gaa_governor_config_for_step(const GaaRenderConfig *base, int step,
                                  GaaRenderConfig *out)
{
    *out = *base;
    if (step < 0) step = 0;
    if (step > FG_STEP_COUNT - 1) step = FG_STEP_COUNT - 1;
    for (int s = FG_STEP_SHADOW_RES; s <= step; s++) {
        switch (s) {
        case FG_STEP_SHADOW_RES:
            out->player_shadow_res /= 2;
            if (out->player_shadow_res < 256) out->player_shadow_res = 256;
            break;
        case FG_STEP_BLOB_SHADOWS:
            out->shadow_mode = 0;
            out->dynamic_player_shadows = 0;
            break;
        case FG_STEP_CROWD_LOD:
            out->crowd_stride += 1;
            if (out->crowd_stride < 2) out->crowd_stride = 2;
            out->lod1_dist *= 0.7f;
            out->lod2_dist *= 0.7f;
            out->pose_far_dist *= 0.7f;
            out->hair_cull_dist *= 0.7f;
            break;
        case FG_STEP_SKIN:
            break;   /* game-side: pick the faster skin mode */
        case FG_STEP_POST_OFF:
            out->bloom = 0; out->ssao = 0; out->fxaa = 0; out->sharpen = 0.0f;
            break;
        case FG_STEP_RENDER_SCALE:
            out->render_scale *= 0.85f;
            if (out->render_scale < 0.6f) out->render_scale = 0.6f;
            out->hdr_fbo = 0;
            break;
        default: break;
        }
    }
}
