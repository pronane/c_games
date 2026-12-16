#include "motion_bridge.h"
#include <stddef.h>

static const ALMModel *hLearned;
static AMMatchMode hMode = AM_MATCH_DATABASE;

void hurling_motion_matcher(const ALMModel *model, AMMatchMode mode)
{
    hLearned = model;
    hMode = mode;
}

typedef struct {
    int action;
    int clip_id;
    int category;
    int ball;
    float duration_s;
    float contact_s;
} HurlingClipMeta;

/* Aligned with Hurling_3d/assets/clips.json & shared/arena_motion/manifests/hurling.manifest.json. */
static const HurlingClipMeta HURLING_CLIPS[] = {
    { GAME_ACT_NONE,        0, 0, 0, 2.400f, AM_NO_CONTACT },
    { GAME_ACT_KICK,        1, 1, 1, 1.200f, 0.600f },
    { GAME_ACT_FREE_KICK,   2, 1, 0, 0.900f, 0.342f },
    { GAME_ACT_KICKOUT,     3, 1, 1, 1.700f, 1.326f },
    { GAME_ACT_GROUND_KICK, 2, 1, 0, 0.900f, 0.342f },
    { GAME_ACT_HANDPASS,    4, 2, 1, 0.800f, 0.360f },
    { GAME_ACT_PICKUP,      5, 3, 0, 1.000f, 0.400f },
    { GAME_ACT_TACKLE,      6, 4, 0, 0.800f, 0.320f },
    { GAME_ACT_CATCH,       7, 3, 0, 1.100f, 0.462f },
    { GAME_ACT_DIVE,        8, 5, 0, 0.900f, 0.380f }
};

static const HurlingClipMeta *find_meta(int action)
{
    size_t i;
    for (i = 0; i < sizeof(HURLING_CLIPS) / sizeof(HURLING_CLIPS[0]); i++) {
        if (HURLING_CLIPS[i].action == action) return &HURLING_CLIPS[i];
    }
    return &HURLING_CLIPS[0];
}

void hurling_motion_init(HurlingMotionBridge *bridge)
{
    size_t i;
    if (!bridge) return;
    am_init(&bridge->db);
    for (i = 0; i < sizeof(HURLING_CLIPS) / sizeof(HURLING_CLIPS[0]); i++) {
        AMRow row = {0};
        const HurlingClipMeta *m = &HURLING_CLIPS[i];
        row.clip = m->clip_id;
        row.category = m->category;
        row.ball = m->ball;
        row.action = m->action;
        row.time = m->contact_s < AM_NO_CONTACT ? m->contact_s : 0.0f;
        row.feature[23] = m->contact_s;
        am_add(&bridge->db, &row);
    }
    bridge->initialized = am_finalize(&bridge->db);
}

int hurling_motion_query_action(const HurlingMotionBridge *bridge, int action,
                                float *out_contact_s)
{
    AMQuery q;
    int idx;
    if (!bridge || !bridge->initialized) return 0;
    am_query_init(&q);
    q.action = action;
    q.feature[23] = find_meta(action)->contact_s;
    idx = am_search_ex(hLearned, hMode, &bridge->db, &q, NULL, NULL);
    if (idx < 0) return 0;
    if (out_contact_s) *out_contact_s = bridge->db.rows[idx].feature[23];
    return 1;
}

int hurling_motion_eval_clock(const HurlingMotionBridge *bridge, int action,
                              float prev_elapsed, float elapsed,
                              float deadline_s, float *out_clip_t,
                              int *out_step_events)
{
    const HurlingClipMeta *m = find_meta(action);
    float ct = 0.0f;
    if (!bridge || !bridge->initialized) return 0;
    if (m->contact_s >= AM_NO_CONTACT) {
        if (out_clip_t) *out_clip_t = elapsed;
        if (out_step_events) *out_step_events = 0;
        return 1;
    }
    if (!am_action_time(elapsed, deadline_s, 0.0f, m->contact_s, 1.0f, m->duration_s, &ct))
        return 0;
    if (out_clip_t) *out_clip_t = ct;
    if (out_step_events) {
        am_action_step_events(prev_elapsed, elapsed, deadline_s, m->duration_s, out_step_events);
    }
    return 1;
}
