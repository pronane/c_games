#include "motion_match.h"
#include <string.h>

static const ALMModel *mmLearned;
static AMMatchMode mmMode = AM_MATCH_DATABASE;

void mm_matcher(const ALMModel *model, AMMatchMode mode)
{
    mmLearned = model;
    mmMode = mode;
}

void mm_set_trajectory_matching(MMDatabase *db, int enabled)
{
    int i;
    if (!db) return;
    if (!enabled) {
        for (i = MM_DIMS; i < AM_DIMENSIONS; ++i) db->weight[i] = 0.0f;
        return;
    }
    db->weight[8] = db->weight[9] = .8f;
    db->weight[10] = .7f;
    for (i = 11; i < 17; ++i) db->weight[i] = 1.5f;
    for (i = 17; i < 23; ++i) db->weight[i] = 1.2f;
    db->weight[23] = 12.0f;
}

void mm_init(MMDatabase *db)
{
    am_init(db);
}
int mm_add(MMDatabase *db, int clip, float time, const float feature[MM_DIMS])
{
    AMRow row;
    if (!feature) return 0;
    memset(&row, 0, sizeof(row)); row.clip = clip; row.time = time;
    memcpy(row.feature, feature, MM_DIMS * sizeof(float));
    return am_add(db, &row);
}
int mm_add_trajectory(MMDatabase *db, int clip, float time, const float feature[AM_DIMENSIONS])
{
    AMRow row;
    if (!feature) return 0;
    memset(&row, 0, sizeof(row)); row.clip = clip; row.time = time;
    memcpy(row.feature, feature, AM_DIMENSIONS * sizeof(float));
    return am_add(db, &row);
}
int mm_finalize(MMDatabase *db) { return am_finalize(db); }
int mm_search(const MMDatabase *db, int clip, const float feature[MM_DIMS])
{
    AMQuery query;
    if (!feature || clip < 0) return -1;
    am_query_init(&query); query.clip = clip;
    memcpy(query.feature, feature, MM_DIMS * sizeof(float));
    return am_search_ex(mmLearned, mmMode, db, &query, NULL, NULL);
}
int mm_search_trajectory(const MMDatabase *db, int clip, const float feature[AM_DIMENSIONS])
{
    AMQuery query;
    if (!feature || clip < 0) return -1;
    am_query_init(&query); query.clip = clip;
    memcpy(query.feature, feature, AM_DIMENSIONS * sizeof(float));
    return am_search_ex(mmLearned, mmMode, db, &query, NULL, NULL);
}
