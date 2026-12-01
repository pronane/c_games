#ifndef GAA_PRESENTATION_H
#define GAA_PRESENTATION_H

/*
 * Renderer-agnostic C99 presentation ABI for Hurling 3D and Gaelic Football 3D.
 * Zero Raylib, OpenGL, Vulkan, or Godot headers — consumes only deterministic
 * simulation snapshots and tier/weather configs so any backend (Raylib GL 3.3,
 * Vulkan, OpenGL 4.6, or Godot 4 Forward+) can render identical gameplay state.
 */

#include "gaa_rules.h"
#include "gaa_render_tier.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define GAA_PRESENTATION_ABI_VERSION 1u

typedef enum GaaSportId {
    GAA_SPORT_HURLING = 0,
    GAA_SPORT_GAELIC_FOOTBALL = 1
} GaaSportId;

typedef struct GaaRenderPlayerSnapshot {
    float x;
    float z;
    float facing_x;
    float facing_z;
    float movement;
    float jump_time;
    int action;
    float action_time;
    float stamina;
    float grass_stain;
    int yellow;
    int black;
    int off;
    int selected;
    int has_ball;
} GaaRenderPlayerSnapshot;

typedef struct GaaRenderBallSnapshot {
    float x;
    float z;
    float height;
    float vx;
    float vz;
    float vy;
    int in_flight;
    int on_hurley;
} GaaRenderBallSnapshot;

typedef struct GaaRenderOfficialSnapshot {
    float x;
    float z;
    float facing_x;
    float facing_z;
    float movement;
    int signal;
    float signal_time;
    float signal_dir;
} GaaRenderOfficialSnapshot;

typedef struct GaaRenderCameraHint {
    float eye[3];
    float target[3];
    float fovy;
    int replay_dof;
} GaaRenderCameraHint;

typedef struct GaaRenderSnapshot {
    uint32_t abi_version;
    uint32_t struct_size;
    GaaSportId sport;
    float alpha;
    float match_clock;
    int half;
    int home_team;
    int away_team;
    int team_goals[2];
    int team_points[2];
    int team_two_pointers[2];
    int ball_team;
    int ball_player;
    int selected_player[2];
    int steps_carried;
    int step_ring;
    int restart_pending;
    int restart_type;
    float crowd_excitement;
    GaaWeatherMode weather;
    GaaRenderTier tier;
    GaaRenderPlayerSnapshot players[2][GAA_TEAM_SIZE];
    GaaRenderBallSnapshot ball;
    GaaRenderOfficialSnapshot referee;
    GaaRenderCameraHint camera;
} GaaRenderSnapshot;

typedef int (*GaaRenderFrameFn)(void *backend_ctx,
                                const GaaRenderSnapshot *snapshot,
                                const GaaRenderConfig *cfg);

typedef struct GaaPresentationBackend {
    uint32_t abi_version;
    const char *name;
    void *ctx;
    GaaRenderFrameFn render_frame;
} GaaPresentationBackend;

static inline void gaa_render_snapshot_init(GaaRenderSnapshot *snap,
                                            GaaSportId sport,
                                            float alpha,
                                            GaaWeatherMode weather,
                                            const GaaRenderConfig *cfg)
{
    if (!snap) return;
    memset(snap, 0, sizeof *snap);
    snap->abi_version = GAA_PRESENTATION_ABI_VERSION;
    snap->struct_size = (uint32_t)sizeof(GaaRenderSnapshot);
    snap->sport = sport;
    snap->alpha = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
    snap->ball_team = -1;
    snap->ball_player = -1;
    snap->selected_player[0] = -1;
    snap->selected_player[1] = -1;
    snap->weather = weather;
    snap->tier = cfg ? cfg->tier : GAA_RENDER_TIER_LAPTOP;
    snap->camera.eye[0] = 0.0f;
    snap->camera.eye[1] = 24.0f;
    snap->camera.eye[2] = 48.0f;
    snap->camera.fovy = 48.0f;
}

static inline int gaa_render_snapshot_valid(const GaaRenderSnapshot *snap)
{
    if (!snap) return 0;
    if (snap->abi_version != GAA_PRESENTATION_ABI_VERSION) return 0;
    if (snap->struct_size != (uint32_t)sizeof(GaaRenderSnapshot)) return 0;
    if (!isfinite(snap->alpha) || snap->alpha < 0.0f || snap->alpha > 1.0f) return 0;
    if (snap->sport != GAA_SPORT_HURLING && snap->sport != GAA_SPORT_GAELIC_FOOTBALL) return 0;
    return 1;
}

static inline int gaa_presentation_submit(const GaaPresentationBackend *backend,
                                          const GaaRenderSnapshot *snap,
                                          const GaaRenderConfig *cfg)
{
    if (!backend || !backend->render_frame) return 0;
    if (backend->abi_version != GAA_PRESENTATION_ABI_VERSION) return 0;
    if (!gaa_render_snapshot_valid(snap)) return 0;
    return backend->render_frame(backend->ctx, snap, cfg);
}

#endif
