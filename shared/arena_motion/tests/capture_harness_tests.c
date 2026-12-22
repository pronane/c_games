#include "capture_harness.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    AMSyncTraceWriter trace;
    float pos_x;
    int action_active;
    int frames_seen;
} DummyClient;

static int dummy_init(void *ctx, const AMCaptureConfig *cfg)
{
    DummyClient *c = (DummyClient *)ctx;
    memset(c, 0, sizeof *c);
    if (cfg->trace_path && *cfg->trace_path) {
        const char *exp =
            "{\"max_tick_gap\": 1, \"max_time_skew_s\": 0.0025, "
            "\"require_unique_sample_ids\": true, \"require_unique_sim_ticks\": true, "
            "\"min_pose_drawn_ratio\": 1.0, "
            "\"required_events\": [{\"event_type\": \"contact\", \"action\": \"bounce\", \"min_count\": 1, \"max_count\": 1}], "
            "\"contact_windows\": [{\"event_type\": \"contact\", \"action\": \"bounce\", \"joint\": \"right_wrist\", "
            "\"min_offset_s\": -0.02, \"max_offset_s\": 0.02, \"max_dist_m\": 0.1, \"require_sample_in_window\": true}]}";
        if (am_sync_trace_open(&c->trace, cfg->trace_path, cfg->client_id, cfg->scenario_id,
                               cfg->mode_id, cfg->fps, cfg->fps, exp) != 0 ||
            am_sync_trace_set_coordinate_spaces(&c->trace,
                "{\"actor_pos\":\"test_world\",\"prop_pos\":\"test_world\","
                "\"joints\":\"test_world\",\"units\":\"m\","
                "\"origin\":\"test_origin\",\"up_axis\":\"y\","
                "\"actor_pos_role\":\"simulation_root_transformed\","
                "\"prop_pos_role\":\"rendered_prop\","
                "\"joints_role\":\"rendered_bone_proxy\"}") != 0)
            return -1;
    }
    return 0;
}

static void dummy_input(void *ctx, int frame, AMCaptureInputFrame *out)
{
    (void)ctx;
    out->move_x = 1.0f;
    out->sprint = (frame >= 5 && frame <= 15) ? 1 : 0;
    out->secondary_btn = (frame == 10) ? 1 : 0;
}

static int dummy_step(void *ctx, int frame, const AMCaptureInputFrame *in, float dt)
{
    DummyClient *c = (DummyClient *)ctx;
    int ev = 0;
    c->frames_seen++;
    c->pos_x += in->move_x * (in->sprint ? 6.0f : 3.0f) * dt;
    if (in->secondary_btn) {
        c->action_active = 1;
        am_sync_trace_add_event(&c->trace, frame, (double)frame / 30.0,
                                "contact", "bounce", 0, 9, "{\"holder\": 9}");
        ev++;
    } else {
        c->action_active = 0;
    }
    return ev;
}

static int dummy_pose(void *ctx, int frame, int sim_tick, double sim_time)
{
    DummyClient *c = (DummyClient *)ctx;
    float ap[3] = { c->pos_x, 0.0f, 0.0f };
    float pp[3] = { c->pos_x + 0.25f, c->action_active ? 0.05f : 0.90f, 0.0f };
    char jbuf[128];
    (void)frame;
    snprintf(jbuf, sizeof jbuf, "{\"right_wrist\": [%.4f, %.4f, %.4f]}",
             c->pos_x + 0.25f, c->action_active ? 0.07f : 0.92f, 0.0f);
    am_sync_trace_add_sample(&c->trace, sim_tick, sim_time, 1, c->action_active ? 2 : 1,
                             (float)sim_time, ap, pp, jbuf);
    return 1;
}

static int dummy_eval(void *ctx, int frames_executed)
{
    DummyClient *c = (DummyClient *)ctx;
    am_sync_trace_close(&c->trace);
    return (frames_executed == 20 && c->frames_seen == 20) ? 0 : 1;
}

int main(void)
{
    AMCaptureConfig cfg;
    AMCaptureHooks hooks;
    AMCaptureStats stats;
    DummyClient client;
    FILE *mf;
    char buf[1024];
    size_t n;

    am_capture_config_init(&cfg, "test_client", "smoke_bounce", "default", 30, 20);
    /* Relative path: MinGW fopen does not see the MSYS /tmp mount. */
    cfg.artifact_dir = "build/am_c_harness_test";
    cfg.trace_path = "build/am_c_harness_test/trace.json";

    memset(&hooks, 0, sizeof hooks);
    hooks.init_scenario = dummy_init;
    hooks.input_for_frame = dummy_input;
    hooks.step_sim = dummy_step;
    hooks.capture_pose = dummy_pose;
    hooks.evaluate_acceptance = dummy_eval;
    hooks.user_ctx = &client;

    assert(am_capture_run(&cfg, &hooks, &stats) == 0);
    assert(stats.frames_executed == 20);
    assert(stats.sim_ticks == 20);
    assert(stats.pose_samples == 20);
    assert(stats.client_events_logged == 1);
    assert(stats.acceptance_passed == 1);

    mf = fopen("build/am_c_harness_test/capture_manifest.json", "rb");
    assert(mf != NULL);
    n = fread(buf, 1, sizeof buf - 1, mf);
    fclose(mf);
    buf[n] = '\0';
    assert(strstr(buf, "\"schema_version\": \"am-capture-manifest-v1\"") != NULL);
    assert(strstr(buf, "\"acceptance_passed\": true") != NULL);

    mf = fopen(cfg.trace_path, "rb");
    assert(mf != NULL);
    n = fread(buf, 1, sizeof buf - 1, mf);
    fclose(mf);
    buf[n] = '\0';
    assert(strstr(buf, "\"coordinate_spaces\": {\"actor_pos\":\"test_world\"") != NULL);
    assert(strstr(buf, "\"joints\":\"test_world\"") != NULL);

    printf("capture_harness_tests passed.\n");
    return 0;
}
