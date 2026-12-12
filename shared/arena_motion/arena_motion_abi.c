#include "arena_motion_abi.h"
#include "arena_motion.h"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct AMXDatabase { AMDatabase core; };

uint32_t amx_abi_version(void) { return AMX_ABI_VERSION; }
uint32_t amx_feature_schema_version(void) { return AM_FEATURE_SCHEMA_VERSION; }
const char *amx_status_string(int32_t status)
{
    switch (status) {
        case AMX_OK: return "ok";
        case AMX_INVALID: return "invalid input";
        case AMX_NOT_READY: return "database not finalized";
        case AMX_NOT_FOUND: return "no matching row";
        case AMX_OUT_OF_RANGE: return "row index out of range";
        default: return "unknown status";
    }
}
AMXDatabase *amx_database_create(void)
{
    AMXDatabase *db;
    if (sizeof(float) != 4 || FLT_RADIX != 2 || FLT_MANT_DIG != 24 || INT_MAX < INT32_MAX ||
        AM_FEATURE_SCHEMA_VERSION != AMX_FEATURE_SCHEMA_VERSION || AM_DIMENSIONS != AMX_DIMENSIONS) return NULL;
    db = (AMXDatabase *)malloc(sizeof(*db));
    if (db) am_init(&db->core);
    return db;
}
void amx_database_destroy(AMXDatabase *db) { free(db); }
int32_t amx_database_add(AMXDatabase *db, int32_t clip, int32_t category,
                         int32_t ball, int32_t action, float time,
                         const float *features, uint32_t count)
{
    AMRow row;
    if (!db || !features || count != AMX_DIMENSIONS) return AMX_INVALID;
    memset(&row, 0, sizeof(row));
    row.clip = (int)clip; row.category = (int)category; row.ball = (int)ball;
    row.action = (int)action; row.time = time;
    memcpy(row.feature, features, sizeof(row.feature));
    return am_add(&db->core, &row) ? AMX_OK : AMX_INVALID;
}
int32_t amx_database_finalize(AMXDatabase *db)
{
    if (!db) return AMX_INVALID;
    return am_finalize(&db->core) ? AMX_OK : AMX_INVALID;
}
int32_t amx_database_search(const AMXDatabase *db, int32_t clip, int32_t category,
                            int32_t ball, int32_t action, const float *features,
                            uint32_t count, int32_t *out_index)
{
    AMQuery query; int i, result;
    if (!db || !features || !out_index || count != AMX_DIMENSIONS ||
        clip < AMX_ANY || category < AMX_ANY || ball < AMX_ANY || action < AMX_ANY) return AMX_INVALID;
    for (i = 0; i < AM_DIMENSIONS; ++i) if (!isfinite(features[i])) return AMX_INVALID;
    if (!db->core.ready) return AMX_NOT_READY;
    am_query_init(&query);
    query.clip = (int)clip; query.category = (int)category; query.ball = (int)ball; query.action = (int)action;
    memcpy(query.feature, features, sizeof(query.feature));
    result = am_search(&db->core, &query);
    if (result < 0) return AMX_NOT_FOUND;
    *out_index = (int32_t)result;
    return AMX_OK;
}
int32_t amx_database_get_row(const AMXDatabase *db, int32_t index, int32_t *clip,
                             int32_t *category, int32_t *ball, int32_t *action,
                             float *time, float *features, uint32_t count)
{
    const AMRow *r;
    if (!db || !clip || !category || !ball || !action || !time || !features || count != AMX_DIMENSIONS)
        return AMX_INVALID;
    if (index < 0 || index >= db->core.count) return AMX_OUT_OF_RANGE;
    r = &db->core.rows[index];
    *clip = (int32_t)r->clip; *category = (int32_t)r->category;
    *ball = (int32_t)r->ball; *action = (int32_t)r->action; *time = r->time;
    memcpy(features, r->feature, sizeof(r->feature));
    return AMX_OK;
}
int32_t amx_database_count(const AMXDatabase *db, int32_t *out_count)
{
    if (!db || !out_count) return AMX_INVALID;
    *out_count = (int32_t)db->core.count;
    return AMX_OK;
}
