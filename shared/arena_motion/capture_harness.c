#include "capture_harness.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define AM_MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define AM_MKDIR(p) mkdir(p, 0755)
extern FILE *popen(const char *cmd, const char *mode);
extern int pclose(FILE *stream);
#endif

static void am_ensure_parent_dir(const char *path)
{
    char buf[512];
    size_t i, len;
    if (!path || !*path) return;
    snprintf(buf, sizeof buf, "%s", path);
    len = strlen(buf);
    for (i = 1; i < len; i++) {
        if (buf[i] == '/' || buf[i] == '\\') {
            char ch = buf[i];
            buf[i] = '\0';
            (void)AM_MKDIR(buf);
            buf[i] = ch;
        }
    }
}

void am_capture_config_init(AMCaptureConfig *cfg,
                            const char *client_id,
                            const char *scenario_id,
                            const char *mode_id,
                            int fps,
                            int total_frames)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof *cfg);
    cfg->client_id = client_id ? client_id : "unknown";
    cfg->scenario_id = scenario_id ? scenario_id : "default";
    cfg->mode_id = mode_id ? mode_id : "default";
    cfg->fps = fps > 0 ? fps : 30;
    cfg->total_frames = total_frames > 0 ? total_frames : 150;
    cfg->camera.mode = 5;
    cfg->camera.side = 0;
    cfg->camera.hands_focus = 1;
    cfg->camera.grip_review = 1;
    cfg->camera.width = 1280;
    cfg->camera.height = 720;
    cfg->camera.fps = cfg->fps;
}

static int am_write_manifest(const AMCaptureConfig *cfg, const AMCaptureStats *stats)
{
    char mpath[512];
    FILE *fp;
    if (!cfg || !cfg->artifact_dir || !*cfg->artifact_dir || !stats) return 0;
    snprintf(mpath, sizeof mpath, "%s/capture_manifest.json", cfg->artifact_dir);
    am_ensure_parent_dir(mpath);
    fp = fopen(mpath, "wb");
    if (!fp) return -1;
    fprintf(fp,
            "{\n"
            "  \"schema_version\": \"%s\",\n"
            "  \"client\": \"%s\",\n"
            "  \"scenario\": \"%s\",\n"
            "  \"mode\": \"%s\",\n"
            "  \"fps\": %d,\n"
            "  \"total_frames\": %d,\n"
            "  \"frames_executed\": %d,\n"
            "  \"sim_ticks\": %d,\n"
            "  \"pose_samples\": %d,\n"
            "  \"client_events_logged\": %d,\n"
            "  \"acceptance_passed\": %s,\n"
            "  \"video_path\": \"%s\",\n"
            "  \"trace_path\": \"%s\",\n"
            "  \"camera\": {\n"
            "    \"mode\": %d,\n"
            "    \"side\": %d,\n"
            "    \"hands_focus\": %d,\n"
            "    \"grip_review\": %d,\n"
            "    \"width\": %d,\n"
            "    \"height\": %d\n"
            "  }\n"
            "}\n",
            AM_CAPTURE_SCHEMA_VERSION,
            cfg->client_id ? cfg->client_id : "",
            cfg->scenario_id ? cfg->scenario_id : "",
            cfg->mode_id ? cfg->mode_id : "default",
            cfg->fps,
            cfg->total_frames,
            stats->frames_executed,
            stats->sim_ticks,
            stats->pose_samples,
            stats->client_events_logged,
            stats->acceptance_passed ? "true" : "false",
            cfg->video_path ? cfg->video_path : "",
            cfg->trace_path ? cfg->trace_path : "",
            cfg->camera.mode,
            cfg->camera.side,
            cfg->camera.hands_focus,
            cfg->camera.grip_review,
            cfg->camera.width,
            cfg->camera.height);
    fclose(fp);
    return 0;
}

int am_capture_run(const AMCaptureConfig *cfg,
                   const AMCaptureHooks *hooks,
                   AMCaptureStats *out_stats)
{
    AMCaptureStats stats;
    int frame;
    if (!cfg || !hooks || cfg->fps <= 0 || cfg->total_frames <= 0) return -1;
    memset(&stats, 0, sizeof stats);
    stats.dt = 1.0f / (float)cfg->fps;

    if (hooks->init_scenario && hooks->init_scenario(hooks->user_ctx, cfg) != 0) {
        if (out_stats) *out_stats = stats;
        return -2;
    }

    for (frame = 1; frame <= cfg->total_frames; frame++) {
        AMCaptureInputFrame in;
        double sim_time = (double)(frame - 1) * (double)stats.dt;
        int sim_tick = frame - 1;
        memset(&in, 0, sizeof in);
        in.frame = frame;
        in.camera_mode = cfg->camera.mode;
        in.camera_side = cfg->camera.side;
        in.capture_frame = 1;
        if (hooks->input_for_frame) {
            hooks->input_for_frame(hooks->user_ctx, frame, &in);
        }
        if (hooks->step_sim) {
            int ev = hooks->step_sim(hooks->user_ctx, frame, &in, stats.dt);
            if (ev < 0) {
                if (out_stats) *out_stats = stats;
                (void)am_write_manifest(cfg, &stats);
                return -3;
            }
            stats.client_events_logged += ev;
        }
        stats.sim_ticks++;
        sim_tick = frame;
        sim_time = (double)frame * (double)stats.dt;
        if (hooks->capture_pose) {
            int ps = hooks->capture_pose(hooks->user_ctx, frame, sim_tick, sim_time);
            if (ps < 0) {
                if (out_stats) *out_stats = stats;
                (void)am_write_manifest(cfg, &stats);
                return -4;
            }
            stats.pose_samples += ps;
        }
        stats.frames_executed = frame;
    }

    if (hooks->evaluate_acceptance) {
        stats.acceptance_passed = hooks->evaluate_acceptance(hooks->user_ctx, stats.frames_executed) == 0 ? 1 : 0;
    } else {
        stats.acceptance_passed = 1;
    }

    if (am_write_manifest(cfg, &stats) != 0) {
        if (out_stats) *out_stats = stats;
        return -5;
    }
    if (out_stats) *out_stats = stats;
    return stats.acceptance_passed ? 0 : 1;
}

FILE *am_capture_open_video_pipe(const char *video_path, int width, int height, int fps)
{
#ifdef _WIN32
    (void)video_path; (void)width; (void)height; (void)fps;
    return NULL;
#else
    char cmd[768];
    if (!video_path || !*video_path || width <= 0 || height <= 0 || fps <= 0) return NULL;
    am_ensure_parent_dir(video_path);
    snprintf(cmd, sizeof cmd,
             "ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgba -s %dx%d -r %d -i - "
             "-vf scale=960:540 -c:v libx264 -pix_fmt yuv420p -movflags +faststart \"%s\"",
             width, height, fps, video_path);
    return popen(cmd, "w");
#endif
}

int am_capture_write_rgba(FILE *pipe, const void *rgba_pixels, int width, int height)
{
    size_t n;
    if (!pipe || !rgba_pixels || width <= 0 || height <= 0) return -1;
    n = (size_t)width * (size_t)height * 4u;
    return fwrite(rgba_pixels, 1, n, pipe) == n ? 0 : -1;
}

int am_capture_close_video_pipe(FILE *pipe)
{
#ifdef _WIN32
    (void)pipe;
    return 0;
#else
    if (!pipe) return 0;
    return pclose(pipe);
#endif
}

static void am_lines_free(AMJsonLines *l)
{
    int i;
    for (i = 0; i < l->count; i++) {
        free(l->items[i]);
        l->items[i] = NULL;
    }
    l->count = 0;
}

static int am_lines_push(AMJsonLines *l, const char *line)
{
    size_t len;
    char *cp;
    if (!l || !line || l->count >= (int)(sizeof l->items / sizeof l->items[0])) return -1;
    len = strlen(line);
    cp = (char *)malloc(len + 1);
    if (!cp) return -1;
    memcpy(cp, line, len + 1);
    l->items[l->count++] = cp;
    return 0;
}

int am_sync_trace_open(AMSyncTraceWriter *w,
                       const char *path,
                       const char *client,
                       const char *scenario,
                       const char *mode,
                       int sim_hz,
                       int render_hz,
                       const char *expectations_json)
{
    if (!w || !path || !*path) return -1;
    memset(w, 0, sizeof *w);
    snprintf(w->path, sizeof w->path, "%s", path);
    snprintf(w->client, sizeof w->client, "%s", client ? client : "unknown");
    snprintf(w->scenario, sizeof w->scenario, "%s", scenario ? scenario : "default");
    snprintf(w->mode, sizeof w->mode, "%s", mode ? mode : "default");
    w->sim_hz = sim_hz > 0 ? sim_hz : 30;
    w->render_hz = render_hz > 0 ? render_hz : w->sim_hz;
    snprintf(w->expectations_json, sizeof w->expectations_json, "%s",
             (expectations_json && *expectations_json) ? expectations_json : "{}");
    w->active = 1;
    return 0;
}

int am_sync_trace_set_coordinate_spaces(AMSyncTraceWriter *w,
                                        const char *coordinate_spaces_json)
{
    if (!w || !w->active || !coordinate_spaces_json || !*coordinate_spaces_json)
        return -1;
    if (strlen(coordinate_spaces_json) >= sizeof w->coordinate_spaces_json)
        return -1;
    snprintf(w->coordinate_spaces_json, sizeof w->coordinate_spaces_json, "%s",
             coordinate_spaces_json);
    return 0;
}

int am_sync_trace_add_event(AMSyncTraceWriter *w,
                            int sim_tick,
                            double sim_time,
                            const char *event_type,
                            const char *action,
                            int team,
                            int player,
                            const char *meta_json)
{
    char buf[1024];
    int eid;
    if (!w || !w->active) return -1;
    eid = w->next_event_id++;
    snprintf(buf, sizeof buf,
             "    {\"event_id\": %d, \"sim_tick\": %d, \"sim_time\": %.6f, "
             "\"event_type\": \"%s\", \"action\": \"%s\", "
             "\"actor\": {\"team\": %d, \"player\": %d}, \"meta\": %s}",
             eid, sim_tick, sim_time,
             event_type ? event_type : "event",
             action ? action : "none",
             team, player,
             (meta_json && *meta_json) ? meta_json : "{}");
    return am_lines_push(&w->events, buf);
}

int am_sync_trace_add_sample(AMSyncTraceWriter *w,
                             int sim_tick,
                             double sim_time,
                             int pose_drawn,
                             int clip,
                             double clip_time,
                             const float actor_pos[3],
                             const float prop_pos[3],
                             const char *joints_json)
{
    char buf[1536];
    int sid;
    float ax = actor_pos ? actor_pos[0] : 0.0f;
    float ay = actor_pos ? actor_pos[1] : 0.0f;
    float az = actor_pos ? actor_pos[2] : 0.0f;
    float px = prop_pos ? prop_pos[0] : 0.0f;
    float py = prop_pos ? prop_pos[1] : 0.0f;
    float pz = prop_pos ? prop_pos[2] : 0.0f;
    if (!w || !w->active) return -1;
    sid = w->next_sample_id++;
    snprintf(buf, sizeof buf,
             "    {\"sample_id\": %d, \"sim_tick\": %d, \"sim_time\": %.6f, "
             "\"pose_drawn\": %s, \"clip\": %d, \"clip_time\": %.6f, "
             "\"actor_pos\": [%.4f, %.4f, %.4f], \"prop_pos\": [%.4f, %.4f, %.4f], "
             "\"joints\": %s}",
             sid, sim_tick, sim_time,
             pose_drawn ? "true" : "false", clip, clip_time,
             ax, ay, az, px, py, pz,
             (joints_json && *joints_json) ? joints_json : "{}");
    return am_lines_push(&w->samples, buf);
}

int am_sync_trace_close(AMSyncTraceWriter *w)
{
    FILE *fp;
    int i;
    if (!w || !w->active) return 0;
    am_ensure_parent_dir(w->path);
    fp = fopen(w->path, "wb");
    if (!fp) {
        am_lines_free(&w->events);
        am_lines_free(&w->samples);
        w->active = 0;
        return -1;
    }
    fprintf(fp,
            "{\n"
            "  \"schema_version\": \"%s\",\n"
            "  \"client\": \"%s\",\n"
            "  \"scenario\": \"%s\",\n"
            "  \"mode\": \"%s\",\n"
            "  \"sim_hz\": %d,\n"
            "  \"render_hz\": %d,\n"
            "  \"coordinate_spaces\": %s,\n"
            "  \"expectations\": %s,\n"
            "  \"client_events\": [\n",
            AM_SYNC_TRACE_SCHEMA_VERSION,
            w->client, w->scenario, w->mode,
            w->sim_hz, w->render_hz,
            w->coordinate_spaces_json[0] ? w->coordinate_spaces_json : "null",
            w->expectations_json);
    for (i = 0; i < w->events.count; i++) {
        fprintf(fp, "%s%s\n", w->events.items[i], (i + 1 < w->events.count) ? "," : "");
    }
    fprintf(fp, "  ],\n  \"render_samples\": [\n");
    for (i = 0; i < w->samples.count; i++) {
        fprintf(fp, "%s%s\n", w->samples.items[i], (i + 1 < w->samples.count) ? "," : "");
    }
    fprintf(fp, "  ]\n}\n");
    fclose(fp);
    am_lines_free(&w->events);
    am_lines_free(&w->samples);
    w->active = 0;
    return 0;
}
