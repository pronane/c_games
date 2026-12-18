#include "motion_bridge.h"
#include <stddef.h>
#include <string.h>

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
    { GAME_ACT_DIVE,        8, 5, 0, 0.900f, 0.380f },
    /* Existing authored corpus clips, now exposed through the same contact API. */
    { GAME_ACT_SOLO,        9, 0, 1, 0.740f, AM_NO_CONTACT },
    { GAME_ACT_HOOK,       10, 4, 0, 0.800f, 0.320f },
    { GAME_ACT_BLOCK,      10, 4, 1, 0.800f, 0.320f },
    { GAME_ACT_FALL,       13, 5, 0, 1.600f, AM_NO_CONTACT }
};

static const HurlingClipMeta *find_meta(int action)
{
    size_t i;
    for (i = 0; i < sizeof(HURLING_CLIPS) / sizeof(HURLING_CLIPS[0]); i++) {
        if (HURLING_CLIPS[i].action == action) return &HURLING_CLIPS[i];
    }
    return &HURLING_CLIPS[0];
}

/* #920 runtime copy of the clip metadata: seeded from HURLING_CLIPS, then
 * overridden by validated sidecar values through hurling_motion_apply_meta. */
static HurlingClipMeta runtimeClips[sizeof(HURLING_CLIPS) / sizeof(HURLING_CLIPS[0])];
static int runtimeSeeded = 0;

static const HurlingClipMeta *meta_row(int action)
{
    size_t i;
    if (runtimeSeeded) {
        for (i = 0; i < sizeof runtimeClips / sizeof runtimeClips[0]; i++) {
            if (runtimeClips[i].action == action) return &runtimeClips[i];
        }
        return &runtimeClips[0];
    }
    return find_meta(action);
}

static void seed_db(HurlingMotionBridge *bridge, const HurlingClipMeta *rows, size_t n)
{
    size_t i;
    am_init(&bridge->db);
    for (i = 0; i < n; i++) {
        AMRow row = {0};
        const HurlingClipMeta *m = &rows[i];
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

void hurling_motion_apply_meta(HurlingMotionBridge *bridge, const HurlingMotionMeta *meta)
{
    size_t i;
    if (!bridge || !bridge->initialized) return;
    if (!runtimeSeeded) {
        memcpy(runtimeClips, HURLING_CLIPS, sizeof runtimeClips);
        runtimeSeeded = 1;
    }
    /* reset to the compiled-in fallback first (atomic per call) */
    memcpy(runtimeClips, HURLING_CLIPS, sizeof runtimeClips);
    if (meta && meta->valid) {
        for (i = 0; i < sizeof runtimeClips / sizeof runtimeClips[0]; i++) {
            HurlingClipMeta *m = &runtimeClips[i];
            int act = m->action;
            if (act < 0 || act >= GAME_ACT_COUNT || !meta->has_row[act]) continue;
            if (meta->contact_s[act] >= 0.0f) m->contact_s = meta->contact_s[act];
            m->duration_s = meta->end[act] - meta->start[act];
        }
    }
    seed_db(bridge, runtimeClips, sizeof runtimeClips / sizeof runtimeClips[0]);
}

void hurling_motion_init(HurlingMotionBridge *bridge)
{
    if (!bridge) return;
    memcpy(runtimeClips, HURLING_CLIPS, sizeof runtimeClips);
    runtimeSeeded = 1;
    seed_db(bridge, runtimeClips, sizeof runtimeClips / sizeof runtimeClips[0]);
}

int hurling_motion_query_action(const HurlingMotionBridge *bridge, int action,
                                float *out_contact_s)
{
    AMQuery q;
    int idx;
    if (!bridge || !bridge->initialized) return 0;
    am_query_init(&q);
    q.action = action;
    q.feature[23] = meta_row(action)->contact_s;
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
    const HurlingClipMeta *m = meta_row(action);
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

int hurling_motion_map_action_time(const HurlingMotionBridge *bridge, int action,
                                   float elapsed_s, float deadline_s,
                                   float clip_entry_s, float clip_contact_s,
                                   float clip_rate_after, float clip_end_s,
                                   float *out_clip_t)
{
    float registered_contact;
    if (!out_clip_t || !hurling_motion_query_action(bridge, action, &registered_contact)) return 0;
    (void)registered_contact; /* runtime clip contact is measured from the loaded GLB */
    return am_action_time(elapsed_s, deadline_s, clip_entry_s, clip_contact_s,
                          clip_rate_after, clip_end_s, out_clip_t);
}

void hurling_motion_pose_db_init(AMDatabase *db, int root_in_place)
{
    int i;
    if (!db) return;
    am_init(db);
    if (root_in_place) {
        /* No trajectory is present in these source clips. Match only observed
         * foot pose/velocity plus contact time; never synthesize root motion. */
        for (i = 8; i < 23; ++i) db->weight[i] = 0.0f;
    }
}

int hurling_motion_pose_db_add(AMDatabase *db, int clip, int category, int ball,
                               int action, float time_s,
                               const float feature[AM_DIMENSIONS])
{
    AMRow row;
    if (!feature) return 0;
    row.clip = clip;
    row.category = category;
    row.ball = ball;
    row.action = action;
    row.time = time_s;
    for (int i = 0; i < AM_DIMENSIONS; ++i) row.feature[i] = feature[i];
    return am_add(db, &row);
}

int hurling_motion_pose_db_finalize(AMDatabase *db)
{
    return am_finalize(db);
}

int hurling_motion_pose_db_search(const AMDatabase *db, int clip, int category,
                                  int ball, int action,
                                  const float feature[AM_DIMENSIONS],
                                  float *out_time_s)
{
    AMQuery query;
    int row;
    if (!db || !feature) return 0;
    am_query_init(&query);
    query.clip = clip;
    query.category = category;
    query.ball = ball;
    query.action = action;
    for (int i = 0; i < AM_DIMENSIONS; ++i) query.feature[i] = feature[i];
    row = am_search(db, &query);
    if (row < 0) return 0;
    if (out_time_s) *out_time_s = db->rows[row].time;
    return 1;
}
