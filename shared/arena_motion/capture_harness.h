#ifndef ARENA_MOTION_CAPTURE_HARNESS_H
#define ARENA_MOTION_CAPTURE_HARNESS_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AM_CAPTURE_SCHEMA_VERSION "am-capture-manifest-v1"
#define AM_SYNC_TRACE_SCHEMA_VERSION "am-sync-trace-v1"

typedef struct {
    int frame;
    float move_x;
    float move_z;
    int sprint;
    int pass_btn;
    int shoot_btn;
    int secondary_btn;
    int tackle_btn;
    int catch_btn;
    int camera_mode;
    int camera_side;
    int capture_frame;
} AMCaptureInputFrame;

typedef struct {
    int mode;
    int side;
    int hands_focus;
    int grip_review;
    int width;
    int height;
    int fps;
} AMCaptureCameraSpec;

typedef struct {
    const char *client_id;
    const char *scenario_id;
    const char *mode_id; /* "default" or "fallback" / "legacy" */
    int fps;
    int total_frames;
    const char *artifact_dir;
    const char *video_path;
    const char *trace_path;
    AMCaptureCameraSpec camera;
} AMCaptureConfig;

typedef struct {
    int frames_executed;
    int sim_ticks;
    int pose_samples;
    int client_events_logged;
    int acceptance_passed;
    float dt;
} AMCaptureStats;

typedef struct {
    int (*init_scenario)(void *user_ctx, const AMCaptureConfig *cfg);
    void (*input_for_frame)(void *user_ctx, int frame, AMCaptureInputFrame *out_input);
    int (*step_sim)(void *user_ctx, int frame, const AMCaptureInputFrame *input, float dt);
    int (*capture_pose)(void *user_ctx, int frame, int sim_tick, double sim_time);
    int (*evaluate_acceptance)(void *user_ctx, int frames_executed);
    void *user_ctx;
} AMCaptureHooks;

void am_capture_config_init(AMCaptureConfig *cfg,
                            const char *client_id,
                            const char *scenario_id,
                            const char *mode_id,
                            int fps,
                            int total_frames);

/* Execute deterministic real-input capture loop via client hooks.
 * Returns 0 on success (including acceptance_passed == 1), nonzero on error/failure. */
int am_capture_run(const AMCaptureConfig *cfg,
                   const AMCaptureHooks *hooks,
                   AMCaptureStats *out_stats);

/* Reusable POSIX ffmpeg RGBA pipe helpers for opt-in video capture. */
FILE *am_capture_open_video_pipe(const char *video_path, int width, int height, int fps);
int am_capture_write_rgba(FILE *pipe, const void *rgba_pixels, int width, int height);
int am_capture_close_video_pipe(FILE *pipe);

/* ---- Synchronized trace writer (am-sync-trace-v1) ------------------------- */
typedef struct {
    char *items[2048];
    int count;
} AMJsonLines;

typedef struct {
    char path[512];
    char client[64];
    char scenario[64];
    char mode[32];
    int sim_hz;
    int render_hz;
    char expectations_json[2048];
    char coordinate_spaces_json[512]; /* explicit shared frame and position-role metadata */
    AMJsonLines events;
    AMJsonLines samples;
    int next_event_id;
    int next_sample_id;
    int active;
} AMSyncTraceWriter;

int am_sync_trace_open(AMSyncTraceWriter *w,
                       const char *path,
                       const char *client,
                       const char *scenario,
                       const char *mode,
                       int sim_hz,
                       int render_hz,
                       const char *expectations_json);

/* Declare the shared coordinate frame, units, and position roles for actor_pos,
 * prop_pos and joints. Legacy writers may leave this unset; validators then
 * withhold geometric/contact eligibility rather than guessing position semantics. */
int am_sync_trace_set_coordinate_spaces(AMSyncTraceWriter *w,
                                        const char *coordinate_spaces_json);

int am_sync_trace_add_event(AMSyncTraceWriter *w,
                            int sim_tick,
                            double sim_time,
                            const char *event_type,
                            const char *action,
                            int team,
                            int player,
                            const char *meta_json);

int am_sync_trace_add_sample(AMSyncTraceWriter *w,
                             int sim_tick,
                             double sim_time,
                             int pose_drawn,
                             int clip,
                             double clip_time,
                             const float actor_pos[3],
                             const float prop_pos[3],
                             const char *joints_json);

int am_sync_trace_close(AMSyncTraceWriter *w);

#ifdef __cplusplus
}
#endif

#endif /* ARENA_MOTION_CAPTURE_HARNESS_H */
