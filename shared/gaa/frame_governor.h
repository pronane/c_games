/* frame_governor.h - rolling frame-time governor for Gaelic + Hurling (#828).
 *
 * Presentation-only: the governor observes frame times and steps a quality
 * ladder down/up with hysteresis. It never touches sim input, state or
 * timing; the sim-hash guard test proves governor on == off.
 *
 * Pure C, no raylib: unit-testable with synthetic frame streams. The games
 * feed frame_ms + a monotonic second clock, then apply the returned step to
 * their GaaRenderConfig (see gaa_governor_config_for_step).
 */
#ifndef FRAME_GOVERNOR_H
#define FRAME_GOVERNOR_H

#include "gaa_render_tier.h"

/* Quality ladder, ordered cheapest first. Steps are data, not code branches:
 * 0 base tier -> 1 shadow resolution halved -> 2 blob/planar shadows only ->
 * 3 crowd/LOD distance down -> 4 skin mode (game-side) -> 5 post off ->
 * 6 render scale down (floor). Games may cap the ladder (e.g. keep 6 for the
 * 30 fps Shield floor only). */
enum {
    FG_STEP_BASE = 0,
    FG_STEP_SHADOW_RES = 1,
    FG_STEP_BLOB_SHADOWS = 2,
    FG_STEP_CROWD_LOD = 3,
    FG_STEP_SKIN = 4,
    FG_STEP_POST_OFF = 5,
    FG_STEP_RENDER_SCALE = 6,
    FG_STEP_COUNT = 7
};

#define FG_WINDOW 120          /* rolling p95 window, frames */
#define FG_LOG_CAP 16          /* ring buffer of recent changes */

/* Thresholds: the 30 fps floor is 33.3 ms (acceptance: p95 <= 33.3 ms). */
#define FG_FLOOR_MS 33.3f
#define FG_UP_MS 22.0f
#define FG_DOWN_SUSTAIN_S 2.0f
#define FG_UP_SUSTAIN_S 15.0f
#define FG_COOLDOWN_S 10.0f    /* >= 10 s between any two changes (acceptance) */

typedef struct FgChange {
    double t;                  /* clock seconds */
    int from, to;
    const char *reason;
} FgChange;

typedef struct FrameGovernor {
    int enabled;               /* off switch (0 = never changes) */
    int pinned;                /* manual override */
    int pin_step;
    int step;                  /* current ladder step */
    int max_step;              /* ladder cap (<= FG_STEP_COUNT - 1) */
    float ema_ms;              /* exponential moving average */
    float window_ms[FG_WINDOW];
    int window_pos, window_fill;
    double last_change_t;
    double above_s, below_s;   /* sustained out-of-band timers */
    FgChange log[FG_LOG_CAP];
    int log_count;             /* total changes ever (ring holds the last 16) */
} FrameGovernor;

void fg_init(FrameGovernor *g, int max_step);          /* starts at step 0 */
void fg_set_enabled(FrameGovernor *g, int on);
void fg_pin(FrameGovernor *g, int step);               /* -1 = unpin */

/* Feed one frame. Returns 1 when the step changed this frame. now_s must be
 * monotonic seconds; frame_ms is the full frame time (dt * 1000). */
int fg_tick(FrameGovernor *g, float frame_ms, double now_s);

float fg_p95(const FrameGovernor *g);
const char *fg_step_name(int step);

/* Apply ladder step `step` to a copy of the base render config. Pure data
 * transform: base config is never modified. The skin step (4) changes no
 * config fields - the game chooses its faster skin mode there. */
void gaa_governor_config_for_step(const GaaRenderConfig *base, int step,
                                  GaaRenderConfig *out);

#endif
